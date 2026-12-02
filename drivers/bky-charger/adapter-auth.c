/* SPDX-License-Identifier: GPL-2.0-only */
#include "adapter-auth.h"

static void erase(void *p,size_t n)
{volatile uint8_t *b=p;while(n--)*b++=0;}

enum bky_adapter_auth_result bky_adapter_auth_verify(
    const struct bky_adapter_auth_io *io,const uint8_t *transcript,size_t length)
{
    uint8_t message[48]={0},digest[32]={0};
    enum bky_adapter_auth_result result=BKY_AUTH_UNAVAILABLE;
    if(!io || !transcript || length!=33)return BKY_AUTH_ARGUMENT;
    if(!io->key || !io->sha256 || (transcript[32]!=2 && transcript[32]!=3))
        return BKY_AUTH_UNAVAILABLE;
    if(io->key(io->context,transcript[32],message+8)<=0)goto done;
    for(unsigned i=0;i<8;i++) {
        message[i]=transcript[i];message[i+40]=transcript[i+8];
    }
    if(io->sha256(io->context,message,sizeof(message),digest)<=0) {
        result=BKY_AUTH_CRYPTO;goto done;
    }
    unsigned mismatch=0;
    for(unsigned i=0;i<16;i++)mismatch|=(unsigned)(digest[i]^transcript[i+16]);
    result=mismatch?BKY_AUTH_MISMATCH:BKY_AUTH_OK;
done:
    erase(message,sizeof(message));erase(digest,sizeof(digest));return result;
}

int bky_adapter_auth_callback(void *context,const uint8_t *transcript,size_t length)
{return bky_adapter_auth_verify(context,transcript,length)==BKY_AUTH_OK;}
