/* SPDX-License-Identifier: GPL-2.0-only
 * Original MP15 inbound layout and this board's wifi_cfg. PIO only; no host
 * DMA buffers are advertised. Firmware and calibration remain chip-volatile.
 */
#ifndef BKY_PCIE_HI1105_FIRMWARE_H
#define BKY_PCIE_HI1105_FIRMWARE_H
#include "pcie-jun-apb.h"
struct bky_wifi_region {unsigned target,bytes;};
static const struct bky_wifi_region bky_wifi_regions[]={
    {0x00000000,0xc0000},{0x20018000,0x68000},{0x60000000,0x100000},
    {0x40000000,0x108000},{0x80000000,0x150000},{0x80200000,0x110000},
    {0x48000000,0x2000},{0x50000000,0x10000}
};
struct bky_wifi_firmware {
    const unsigned char *itcm,*exception,*calibration;
    unsigned itcm_bytes,exception_bytes,calibration_bytes;
    void *context;
    void (*write16)(void *,unsigned,unsigned);
    void (*progress)(void *,unsigned,unsigned);
    unsigned retain;
    /* This board's B_SYS-only UART loader deferred the three W_SYS writes
     * from the original combined boot script until PCIe makes W_SYS live. */
    unsigned deferred_wcpu_setup;
};
static int bky_wifi_translate(unsigned,unsigned,unsigned *);
#include "pcie-hi1105-message.h"
struct bky_wifi_result {
    unsigned stage,bytes_written,bytes_verified,shared_before,shared_address;
    unsigned wait_ms,ready,shared[16],restored,mismatches;
    struct bky_wifi_message_result message;
    unsigned retained,deferred_wcpu_setup;
};
static int bky_wifi_translate(unsigned address,unsigned bytes,unsigned *host)
{
    unsigned offset=0;
    if(!bytes)return 0;
    for(unsigned i=0;i<8;i++) {
        unsigned size=bky_wifi_regions[i].bytes,target=bky_wifi_regions[i].target;
        if(address>=target && bytes<=size && address-target<=size-bytes) {
            *host=0xf8800000+offset+address-target;return 1;
        }
        offset+=size;
    }
    return 0;
}
static int bky_wifi_copy(const struct bky_pcie_apb_io *io,const struct bky_wifi_firmware *fw,
                         struct bky_wifi_result *r,unsigned target,
                         const unsigned char *data,unsigned bytes)
{
    unsigned host;
    if(!data || (target&3) || (bytes&3) || !bky_wifi_translate(target,bytes,&host))return -61;
    for(unsigned i=0;i<bytes;i+=4) {
        unsigned v=(unsigned)data[i]|((unsigned)data[i+1]<<8)|
            ((unsigned)data[i+2]<<16)|((unsigned)data[i+3]<<24);
        io->write(io->context,host+i,v);r->bytes_written+=4;
        if((i&0xffff)==0 && fw->progress)fw->progress(fw->context,r->stage,r->bytes_written);
    }
    // Verify the complete payload before executing it, not only its ends.
    for(unsigned i=0;i<bytes;i+=4) {
        unsigned v=(unsigned)data[i]|((unsigned)data[i+1]<<8)|
            ((unsigned)data[i+2]<<16)|((unsigned)data[i+3]<<24);
        if(io->read(io->context,host+i)!=v)return -62;
        r->bytes_verified+=4;
    }
    return 0;
}
static int bky_wifi_firmware_run(const struct bky_pcie_apb_io *io,
                                const struct bky_wifi_firmware *fw,struct bky_wifi_result *r)
{
    unsigned saved[8][7],offset=0,changed=0,host,shared_reg,quit_reg;
    int result=0;
    *r=(struct bky_wifi_result){0};
    if(!fw || !fw->write16 || fw->itcm_bytes!=523304 ||
       fw->exception_bytes!=415696 || fw->calibration_bytes<72 ||
       !fw->itcm || !fw->exception || !fw->calibration)return -60;
    if((io->read(io->context,0xf8400004)&7)!=2 ||
       (io->read(io->context,0xee0a3400)&0x8020)!=0x8020)return -60;
    r->stage=1;
    for(unsigned i=0;i<8;i++) {
        unsigned base=0xf9000100+i*0x200;
        for(unsigned n=0;n<7;n++)saved[i][n]=io->read(io->context,base+4*n);
        if(saved[i][0]==~0u || saved[i][1]==~0u){result=-63;goto restore;}
        changed=i+1;
        io->write(io->context,base+4,0);io->write(io->context,base,0);
        io->write(io->context,base+8,0xf8800000+offset);io->write(io->context,base+12,0);
        io->write(io->context,base+16,0xf8800000+offset+bky_wifi_regions[i].bytes-1);
        io->write(io->context,base+20,bky_wifi_regions[i].target);io->write(io->context,base+24,0);
        io->write(io->context,base+4,0x80000000);
        if(!(io->read(io->context,base+4)&0x80000000)){result=-63;goto restore;}
        offset+=bky_wifi_regions[i].bytes;
    }
    r->stage=2;
    if(!bky_wifi_translate(0x50002120,2,&host)){result=-61;goto restore;}
    fw->write16(fw->context,host,0x7700); // original wifi_cfg CLDO0 voltage
    r->stage=3;
    result=bky_wifi_copy(io,fw,r,0x40000,fw->itcm,fw->itcm_bytes);if(result)goto restore;
    r->stage=4;
    result=bky_wifi_copy(io,fw,r,0x2001a800,fw->exception,fw->exception_bytes);if(result)goto restore;
    r->stage=5;
    result=bky_wifi_copy(io,fw,r,0xb7fb0,fw->calibration,16);if(result)goto restore;
    result=bky_wifi_copy(io,fw,r,0xb7fc0,fw->calibration+16,56);if(result)goto restore;
    if(!bky_wifi_translate(0x500022a8,2,&host) ||
       !bky_wifi_translate(0x400072e4,4,&shared_reg) ||
       !bky_wifi_translate(0x50000204,4,&quit_reg)){result=-61;goto restore;}
    r->shared_before=io->read(io->context,shared_reg);
    fw->write16(fw->context,host,0xffff); // native W1C wake event
    r->stage=6;
    if(fw->deferred_wcpu_setup) {
        /* Exact original bfgx_and_wifi_cfg sequence, after both RAM loads
         * and before QUIT. B_SYS-only bootstrap cannot access these while
         * W_SYS is off; do not silently omit them from the combined boot.
         * Keep native 16-bit accesses and the original f -> 5 ordering. */
        static const unsigned setup[][2]={
            {0x40040020,0xf},{0x40040020,0x5},{0x40041040,0x7f}
        };
        for(unsigned n=0;n<3;n++) {
            unsigned address;
            if(!bky_wifi_translate(setup[n][0],2,&address)){result=-61;goto restore;}
            fw->write16(fw->context,address,setup[n][1]);
            r->deferred_wcpu_setup++;
        }
        if(fw->progress)fw->progress(fw->context,6,r->deferred_wcpu_setup);
    }
    if(fw->progress)fw->progress(fw->context,r->stage,r->shared_before);
    io->write(io->context,quit_reg,0x7070); // native PCIe QUIT handshake
    io->delay_us(io->context,10000);
    r->stage=7;
    for(unsigned ms=0;ms<10000;ms++) {
        r->wait_ms=ms;r->shared_address=io->read(io->context,shared_reg);
        if(r->shared_address && !(r->shared_address&3) &&
           bky_wifi_translate(r->shared_address,sizeof(r->shared),&host)) {
            for(unsigned i=0;i<16;i++)r->shared[i]=io->read(io->context,host+4*i);
            unsigned ring_host;
            if(r->shared[0] && !(r->shared[0]&3) && bky_wifi_translate(r->shared[0],4,&ring_host)) {
                r->ready=1;r->stage=8;break;
            }
        }
        if(r->shared_address==~0u){result=-64;goto restore;}
        if((ms%1000)==0 && fw->progress)fw->progress(fw->context,r->stage,ms);
        io->delay_us(io->context,1000);
    }
    if(!r->ready)result=-65;
    else {
        r->stage=9;
        result=bky_wifi_host_ready(io,fw,r->shared[0],&r->message);
        if(!result)r->stage=10;
        if(!result && fw->retain){r->retained=1;return BKY_PCIE_RETAINED;}
    }
restore:
    // Restore all iATU regions while outer PIO session still owns MEM decode.
    while(changed) {
        unsigned i=--changed,base=0xf9000100+i*0x200;
        io->write(io->context,base+4,0);
        for(unsigned n=0;n<7;n++)if(n!=1)io->write(io->context,base+4*n,saved[i][n]);
        io->write(io->context,base+4,saved[i][1]);
        for(unsigned n=0;n<7;n++)if(io->read(io->context,base+4*n)!=saved[i][n])r->mismatches++;
    }
    r->restored=r->mismatches==0;
    return r->restored?result:-25;
}
#endif
