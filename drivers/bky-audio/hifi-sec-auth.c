/* SPDX-License-Identifier: GPL-2.0-only */
#include "hifi-sec-auth.h"

static void wipe(void *memory,size_t bytes)
{
    volatile uint8_t *p=memory;
    while(bytes--)*p++=0;
}
static int same(const void *left,const void *right,size_t bytes)
{
    const uint8_t *a=left,*b=right;
    while(bytes--)if(*a++!=*b++)return 0;
    return 1;
}
static const struct bky_auth_uuid sec_auth_uuid={
    UINT32_C(0x2f4a54a1),0x2b3d,0x4ec7,{0x91,0x4e,0xc4,0xf7,0x70,0x90,0x5f,0x7a}};
static const struct bky_auth_image_id image_id={"fw_hifi","hifi"};

void bky_sec_auth_init(struct bky_auth_loader *loader)
{
    if(loader)wipe(loader,sizeof(*loader));
}

int bky_sec_auth_operation_valid(enum bky_auth_command command,
    const struct bky_auth_operation *o)
{
    uint32_t types;
    if(!o || o->started!=1 || o->cancel || !o->p[0].buffer ||
       o->p[0].bytes!=sizeof(image_id) ||
       !same(o->p[0].buffer,&image_id,sizeof(image_id)))return 0;
    switch(command) {
    case BKY_AUTH_INIT:case BKY_AUTH_FINAL:types=0x0005;break;
    case BKY_AUTH_CERT:types=0x0055;break;
    case BKY_AUTH_DATA:types=0x0155;break;
    case BKY_AUTH_VERIFY:types=0x0075;break;
    default:return 0;
    }
    if(o->types!=types)return 0;
    for(unsigned i=0;i<4;i++) {
        unsigned t=(types>>(4u*i))&15u;
        if(!t && (o->p[i].buffer || o->p[i].bytes || o->p[i].a || o->p[i].b))return 0;
        if((t==5 || t==7) && (!o->p[i].buffer || o->p[i].a || o->p[i].b))return 0;
        if(t==1 && (o->p[i].buffer || o->p[i].bytes))return 0;
    }
    if(command==BKY_AUTH_CERT && o->p[1].bytes!=BKY_AUTH_CERT_BYTES)return 0;
    if(command==BKY_AUTH_VERIFY && o->p[1].bytes!=BKY_AUTH_RESULT_BYTES)return 0;
    if(command==BKY_AUTH_DATA && (o->p[1].bytes!=BKY_AUTH_CHUNK_BYTES ||
       o->p[2].a>=BKY_AUTH_DATA_BYTES || o->p[2].a%BKY_AUTH_CHUNK_BYTES ||
       o->p[2].b!=BKY_AUTH_DATA_BYTES))return 0;
    return 1;
}

static enum bky_auth_status invoke(struct bky_auth_loader *l,
    const struct bky_auth_ops *ops,uint64_t generation,
    enum bky_auth_command command,struct bky_auth_operation *operation)
{
    if(!bky_sec_auth_operation_valid(command,operation))return BKY_AUTH_ARGUMENT;
    if(!ops->owner_current(ops->context,generation))return BKY_AUTH_NOT_READY;
    l->report.secure=ops->invoke(ops->context,command,operation);
    if(l->report.secure.code)return BKY_AUTH_TEE_ERROR;
    if(!ops->owner_current(ops->context,generation))return BKY_AUTH_NOT_READY;
    return BKY_AUTH_OK;
}

static enum bky_auth_status read_image(const struct bky_auth_ops *ops,
    uint64_t generation,uint64_t offset,uint8_t *scratch,size_t bytes)
{
    size_t actual=0;
    if(!ops->owner_current(ops->context,generation))return BKY_AUTH_NOT_READY;
    wipe(scratch,BKY_AUTH_CHUNK_BYTES);
    if(ops->read(ops->context,offset,scratch,bytes,&actual)!=0 || actual!=bytes)
        return BKY_AUTH_IO_ERROR;
    return BKY_AUTH_OK;
}

static struct bky_auth_operation operation(uint32_t types)
{
    struct bky_auth_operation o={0};
    o.types=types;o.started=1;
    /* Descriptor uses a const source by contract; platform must copy it and
     * never modify input buffers. No pointer is sent directly to secure world. */
    o.p[0].buffer=(void *)&image_id;o.p[0].bytes=sizeof(image_id);
    return o;
}

enum bky_auth_status bky_sec_auth_load(struct bky_auth_loader *l,
    const struct bky_auth_ops *ops,uint64_t generation,uint64_t image_bytes,
    uint8_t *scratch,size_t scratch_bytes)
{
    struct bky_auth_operation o;
    enum bky_auth_status status=BKY_AUTH_OK;
    unsigned initialized=0,opened=0;
    uint32_t root_id=0;
    char package[]="sec_auth";
    if(!l)return BKY_AUTH_ARGUMENT;
    if(l->state==BKY_AUTH_ACTIVE)return BKY_AUTH_BUSY;
    if(l->state!=BKY_AUTH_IDLE)return BKY_AUTH_NOT_READY;
    if(!ops || !ops->read || !ops->initialize || !ops->open || !ops->invoke ||
       !ops->close || !ops->finalize || !ops->owner_current || !generation ||
       !scratch || scratch_bytes<BKY_AUTH_CHUNK_BYTES ||
       image_bytes<(uint64_t)BKY_AUTH_CERT_BYTES+BKY_AUTH_DATA_BYTES)
        return BKY_AUTH_ARGUMENT;
    l->state=BKY_AUTH_ACTIVE;wipe(&l->report,sizeof(l->report));
    l->report.stage=BKY_AUTH_STAGE_CONTEXT;
    if(!ops->owner_current(ops->context,generation)) {
        status=BKY_AUTH_NOT_READY;goto cleanup;
    }
    l->report.secure=ops->initialize(ops->context);
    if(l->report.secure.code) {status=BKY_AUTH_TEE_ERROR;goto cleanup;}
    initialized=1;
    l->report.stage=BKY_AUTH_STAGE_OPEN;
    if(!ops->owner_current(ops->context,generation)) {
        status=BKY_AUTH_NOT_READY;goto cleanup;
    }
    o=(struct bky_auth_operation){0};o.types=0x5500;o.started=1;
    o.p[2].buffer=&root_id;o.p[2].bytes=sizeof(root_id);
    o.p[3].buffer=package;o.p[3].bytes=sizeof(package);
    l->report.secure=ops->open(ops->context,&sec_auth_uuid,7,&o);
    if(l->report.secure.code) {status=BKY_AUTH_TEE_ERROR;goto cleanup;}
    opened=1;
    l->report.stage=BKY_AUTH_STAGE_INIT;o=operation(0x0005);
    status=invoke(l,ops,generation,BKY_AUTH_INIT,&o);
    if(status!=BKY_AUTH_OK)goto cleanup;
    l->report.stage=BKY_AUTH_STAGE_CERT;
    status=read_image(ops,generation,0,scratch,BKY_AUTH_CERT_BYTES);
    if(status!=BKY_AUTH_OK)goto cleanup;
    o=operation(0x0055);o.p[1].buffer=scratch;o.p[1].bytes=BKY_AUTH_CERT_BYTES;
    status=invoke(l,ops,generation,BKY_AUTH_CERT,&o);
    wipe(scratch,BKY_AUTH_CHUNK_BYTES);
    if(status!=BKY_AUTH_OK)goto cleanup;
    l->report.stage=BKY_AUTH_STAGE_DATA;
    for(uint32_t offset=0;offset<BKY_AUTH_DATA_BYTES;offset+=BKY_AUTH_CHUNK_BYTES) {
        status=read_image(ops,generation,(uint64_t)BKY_AUTH_CERT_BYTES+offset,
            scratch,BKY_AUTH_CHUNK_BYTES);
        if(status!=BKY_AUTH_OK)goto cleanup;
        o=operation(0x0155);o.p[1].buffer=scratch;o.p[1].bytes=BKY_AUTH_CHUNK_BYTES;
        o.p[2].a=offset;o.p[2].b=BKY_AUTH_DATA_BYTES;
        status=invoke(l,ops,generation,BKY_AUTH_DATA,&o);
        wipe(scratch,BKY_AUTH_CHUNK_BYTES);
        if(status!=BKY_AUTH_OK)goto cleanup;
        l->report.submitted_bytes+=BKY_AUTH_CHUNK_BYTES;l->report.chunks++;
    }
    l->report.stage=BKY_AUTH_STAGE_VERIFY;o=operation(0x0075);
    o.p[1].buffer=l->report.metadata;o.p[1].bytes=BKY_AUTH_RESULT_BYTES;
    status=invoke(l,ops,generation,BKY_AUTH_VERIFY,&o);
    if(status!=BKY_AUTH_OK)goto cleanup;
    if(o.p[1].bytes!=BKY_AUTH_RESULT_BYTES) {status=BKY_AUTH_RESPONSE;goto cleanup;}
    /* cert_item is an untagged integer/octet union. Preserve raw metadata:
     * no invented mandatory-item list or universal octet-length check. */
    l->report.stage=BKY_AUTH_STAGE_FINAL;o=operation(0x0005);
    status=invoke(l,ops,generation,BKY_AUTH_FINAL,&o);
    if(status!=BKY_AUTH_OK)goto cleanup;
    l->report.stage=BKY_AUTH_STAGE_DONE;l->report.transaction_complete=1;
cleanup:
    /* Vendor failure path closes/finalizes; FINAL is success-path only.
     * Platform cleanup must remain valid even after owner generation changes. */
    if(opened)ops->close(ops->context);
    if(initialized)ops->finalize(ops->context);
    wipe(scratch,BKY_AUTH_CHUNK_BYTES);
    if(status!=BKY_AUTH_OK)wipe(l->report.metadata,sizeof(l->report.metadata));
    l->state=status==BKY_AUTH_OK ? BKY_AUTH_AUTHENTICATED : BKY_AUTH_FAILED;
    return status;
}
