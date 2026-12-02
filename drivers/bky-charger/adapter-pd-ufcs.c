/* SPDX-License-Identifier: GPL-2.0-only */
/* Source: Huawei pd_tcpm.h, hwufcs packet/capability/request operations.
 * Explicit lengths, full-width arithmetic and caller-provided ceilings. */
#include "adapter-pd-ufcs.h"
#include "pd-native.h"
#include "ufcs-native.h"
#define P(n) BKY_NATIVE_##n
#define U(n) BKY_HWUFCS_##n
static unsigned smaller(unsigned a,unsigned b) {return a<b?a:b;}
static uint64_t be64(const uint8_t *v)
{uint64_t x=0;for(unsigned i=0;i<8;i++)x=(x<<8)|v[i];return x;}
static void put64(uint8_t *v,uint64_t x)
{for(unsigned i=0;i<8;i++)v[7-i]=(uint8_t)(x>>(i*8));}
int bky_pd_fixed_request(const uint32_t *pdo,size_t count,unsigned max_mv,unsigned max_ma,
    unsigned max_mw,struct bky_pd_request *out)
{
    if(!pdo || !out || !count || count>7 || max_mv<5000 || !max_ma || !max_mw ||
       P(PDO_TYPE)(pdo[0])!=P(PDO_TYPE_FIXED) || P(PDO_FIXED_EXTRACT_VOLT)(pdo[0])!=5000 ||
       !P(PDO_FIXED_EXTRACT_CURR)(pdo[0]))return 0;
    struct bky_pd_request best={0};uint64_t best_power=0;
    for(size_t i=0;i<count;i++) {
        if(P(PDO_TYPE)(pdo[i])!=P(PDO_TYPE_FIXED))continue;
        unsigned mv=P(PDO_FIXED_EXTRACT_VOLT)(pdo[i]),ma=P(PDO_FIXED_EXTRACT_CURR)(pdo[i]);
        if((mv!=5000 && mv!=9000) || mv>max_mv || !ma)continue;
        ma=smaller(ma,smaller(max_ma,2000));
        ma=smaller(ma,(unsigned)((uint64_t)max_mw*1000/mv));ma-=ma%10;
        if(!ma)continue;
        uint64_t power=(uint64_t)mv*ma;
        /* Equal power retains the lower voltage for less conversion loss. */
        if(power>best_power || (power==best_power && mv<best.mv)) {
            best=(struct bky_pd_request){P(RDO_FIXED)((unsigned)i+1,ma,ma,P(RDO_NO_SUSPEND)|P(RDO_COMM_CAP)),mv,ma,(uint8_t)(i+1)};
            best_power=power;
        }
    }
    if(!best.position)return 0;
    *out=best;return 1;
}
uint16_t bky_pd_sink_header(unsigned type,unsigned revision,unsigned id,unsigned count)
{
    if(type>31 || revision>2 || id>7 || count>7)return 0;
    return (uint16_t)P(PD_HEADER_SOP)(type,revision,0,0,id,count);
}
static int ufcs_header_valid(const struct bky_ufcs_packet *p)
{
    return p && p->type<U(MSG_TYPE_END) && p->version<=U(MSG_PROT_VERSION) &&
        p->number<U(MSG_MAX_COUNTER) && p->address>=U(DEV_ADDRESS_SOURCE) &&
        p->address<=U(DEV_ADDRESS_CABLE_ELECTRONIC_LABEL);
}
int bky_ufcs_pack(const struct bky_ufcs_packet *p,uint8_t *out,size_t size,size_t *length)
{
    if(!ufcs_header_valid(p) || !out || !length || p->length>sizeof(p->data))return 0;
    unsigned header=p->type|(p->version<<U(HDR_SHIFT_PROT_VERSION))|
        (p->number<<U(HDR_SHIFT_MSG_NUMBER))|(p->address<<U(HDR_SHIFT_DEV_ADDRESS));
    size_t offset=0,total;
    if(p->type==U(MSG_TYPE_CONTROL)) {
        if(p->length || p->command>=U(CTL_MSG_END))return 0;
        total=3;
    } else if(p->type==U(MSG_TYPE_DATA)) {
        if(!p->command || p->command>255)return 0;
        offset=4;total=offset+p->length;
    } else {
        if(p->command>U(VDR_MASK_MSG_CMD) || p->vdm_type>=U(VDM_TYPE_END) || p->length>249)return 0;
        offset=7;total=offset+p->length;
    }
    if(!p->version && (p->type!=U(MSG_TYPE_CONTROL) || p->command!=U(CTL_MSG_PING) || p->number))return 0;
    if(size<total)return 0;
    out[0]=(uint8_t)(header>>8);out[1]=(uint8_t)header;
    if(p->type==U(MSG_TYPE_VENDOR_DEFINED)) {
        unsigned cmd=p->command|(p->vdm_type<<U(VDR_SHIFT_MSG_CMD_TYPE));
        out[2]=(uint8_t)(p->vendor>>8);out[3]=(uint8_t)p->vendor;out[4]=(uint8_t)(p->length+2);
        out[5]=(uint8_t)(cmd>>8);out[6]=(uint8_t)cmd;
    } else {out[2]=(uint8_t)p->command;if(p->type==U(MSG_TYPE_DATA))out[3]=(uint8_t)p->length;}
    if(offset)for(unsigned i=0;i<p->length;i++)out[offset+i]=p->data[i];
    *length=total;return 1;
}
int bky_ufcs_unpack(const uint8_t *in,size_t length,struct bky_ufcs_packet *out)
{
    if(!in || !out || length<3 || length>256)return 0;
    unsigned header=((unsigned)in[0]<<8)|in[1];
    struct bky_ufcs_packet p={0};
    p.type=(header>>U(HDR_SHIFT_MSG_TYPE))&U(HDR_MASK_MSG_TYPE);
    p.version=(header>>U(HDR_SHIFT_PROT_VERSION))&U(HDR_MASK_PROT_VERSION);
    p.number=(header>>U(HDR_SHIFT_MSG_NUMBER))&U(HDR_MASK_MSG_NUMBER);
    p.address=(header>>U(HDR_SHIFT_DEV_ADDRESS))&U(HDR_MASK_DEV_ADDRESS);
    if(!ufcs_header_valid(&p))return 0;
    size_t offset=0;
    if(p.type==U(MSG_TYPE_CONTROL)) {if(length!=3 || in[2]>=U(CTL_MSG_END))return 0;p.command=in[2];}
    else if(p.type==U(MSG_TYPE_DATA)) {
        if(length<4 || !in[2])return 0;
        p.command=in[2];p.length=in[3];offset=4;
    } else {
        if(length<7 || in[4]<2)return 0;
        p.vendor=(uint16_t)(((unsigned)in[2]<<8)|in[3]);p.length=(uint16_t)(in[4]-2);
        unsigned cmd=((unsigned)in[5]<<8)|in[6];
        p.command=cmd&U(VDR_MASK_MSG_CMD);p.vdm_type=(cmd>>U(VDR_SHIFT_MSG_CMD_TYPE))&U(VDR_MASK_MSG_CMD_TYPE);
        if(p.vdm_type>=U(VDM_TYPE_END))return 0;
        offset=7;
    }
    if(offset) {
        if(p.length>sizeof(p.data) || offset+p.length!=length)return 0;
        for(unsigned i=0;i<p.length;i++)p.data[i]=in[offset+i];
    }
    if(!p.version && (p.type!=U(MSG_TYPE_CONTROL) || p.command!=U(CTL_MSG_PING) || p.number))return 0;
    *out=p;return 1;
}
int bky_ufcs_capabilities(const uint8_t *bytes,size_t length,struct bky_ufcs_capability *out,size_t space,size_t *count)
{
    if(!bytes || !out || !count || !length || length%8 || length/8>15 || length/8>space)return 0;
    struct bky_ufcs_capability caps[15];unsigned modes=0;
    for(size_t i=0;i<length/8;i++) {
        uint64_t x=be64(bytes+i*8);struct bky_ufcs_capability *c=caps+i;
        c->min_ma=(unsigned)(x>>U(CAP_SHIFT_MIN_CURR)&U(CAP_MASK_MIN_CURR))*U(CAP_UNIT_CURR);
        c->max_ma=(unsigned)(x>>U(CAP_SHIFT_MAX_CURR)&U(CAP_MASK_MAX_CURR))*U(CAP_UNIT_CURR);
        c->min_mv=(unsigned)(x>>U(CAP_SHIFT_MIN_VOLT)&U(CAP_MASK_MIN_VOLT))*U(CAP_UNIT_VOLT);
        c->max_mv=(unsigned)(x>>U(CAP_SHIFT_MAX_VOLT)&U(CAP_MASK_MAX_VOLT))*U(CAP_UNIT_VOLT);
        c->step_mv=((unsigned)(x>>U(CAP_SHIFT_VOLT_STEP)&U(CAP_MASK_VOLT_STEP))+1)*U(CAP_UNIT_VOLT);
        c->step_ma=((unsigned)(x>>U(CAP_SHIFT_CURR_STEP)&U(CAP_MASK_CURR_STEP))+1)*U(CAP_UNIT_CURR);
        c->mode=(uint8_t)(x>>U(CAP_SHIFT_OUTPUT_MODE)&U(CAP_MASK_OUTPUT_MODE));
        if(!c->mode || (modes&(1U<<c->mode)) || !c->min_mv || c->min_mv>c->max_mv ||
            !c->min_ma || c->min_ma>c->max_ma)return 0;
        modes|=1U<<c->mode;
    }
    for(size_t i=0;i<length/8;i++)out[i]=caps[i];
    *count=length/8;return 1;
}
int bky_ufcs_request(const struct bky_ufcs_capability *c,unsigned mv,unsigned ma,uint8_t bytes[8])
{
    if(!c || !bytes || !c->mode || c->mode>15 || !c->step_mv || !c->step_ma ||
       c->min_mv>c->max_mv || c->min_ma>c->max_ma || mv<c->min_mv || mv>c->max_mv ||
       ma<c->min_ma || ma>c->max_ma || mv%U(REQ_UNIT_OUTPUT_VOLT) || ma%U(REQ_UNIT_OUTPUT_CURR) ||
       (mv-c->min_mv)%c->step_mv || (ma-c->min_ma)%c->step_ma || mv/10>65535 || ma/10>65535)return 0;
    uint64_t x=(uint64_t)ma/U(REQ_UNIT_OUTPUT_CURR)|
        ((uint64_t)(mv/U(REQ_UNIT_OUTPUT_VOLT))<<U(REQ_SHIFT_OUTPUT_VOLT))|
        ((uint64_t)c->mode<<U(REQ_SHIFT_OUTPUT_MODE));
    put64(bytes,x);return 1;
}
int bky_ufcs_source_info(const uint8_t *v,size_t length,struct bky_ufcs_source_info *out)
{
    if(!v || !out || length!=8)return 0;
    uint64_t x=be64(v);
    *out=(struct bky_ufcs_source_info){
        (unsigned)(x>>U(SOURCE_INFO_SHIFT_OUTPUT_VOLT)&U(SOURCE_INFO_MASK_OUTPUT_VOLT))*U(SOURCE_INFO_UNIT_VOLT),
        (unsigned)(x>>U(SOURCE_INFO_SHIFT_OUTPUT_CURR)&U(SOURCE_INFO_MASK_OUTPUT_CURR))*U(SOURCE_INFO_UNIT_CURR),
        (int)(x>>U(SOURCE_INFO_SHIFT_PORT_TEMP)&U(SOURCE_INFO_MASK_PORT_TEMP))-U(SOURCE_INFO_TEMP_BASE),
        (int)(x>>U(SOURCE_INFO_SHIFT_DEV_TEMP)&U(SOURCE_INFO_MASK_DEV_TEMP))-U(SOURCE_INFO_TEMP_BASE)};
    return 1;
}
