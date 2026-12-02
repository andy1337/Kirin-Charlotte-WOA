/* SPDX-License-Identifier: GPL-2.0-only
 * One bounded native HCC START_LOOP / DATA / STOP diagnostic. Caller must
 * already own the connected SID14/SSID0 translated pool. No radio scan/TX.
 * Packet buffers remain reserved until reset after their addresses are exposed.
 */
#ifndef BKY_PCIE_HI1105_HCC_PROBE_H
#define BKY_PCIE_HI1105_HCC_PROBE_H
#include "pcie-jun-apb.h"
#define BKY_HCC_RX_COUNT 128u
#define BKY_HCC_RX_START 0x10000u
struct bky_hcc_io {
    struct bky_pcie_apb_io reg;
    void (*sync)(void *,void *,unsigned);
    /* Optional read-only performance clock; absent in portable models. */
    unsigned long long (*counter)(void *);
};
struct bky_hcc_result {
    unsigned stage,published,bme_enabled,bme_restored,tx_rd,tx_wr,rx_rd;
    unsigned loop_received,stop_received,wait_ms,packets,guard_ok,rx_count;
    unsigned gerror,event_prod,headers[BKY_HCC_RX_COUNT],rc_command,ep_command;
};
static unsigned bky_hcc_u16(const volatile unsigned char *p)
{return (unsigned)p[0]|((unsigned)p[1]<<8);}
static unsigned bky_hcc_pattern(unsigned i)
{return (0x42u+37u*i) & 255u;}
static void bky_hcc_packet(volatile unsigned char *p,unsigned subtype,unsigned seq,unsigned bytes)
{
    for(unsigned i=0;i<128;i++)p[i]=0;
    p[0]=(unsigned char)(0x20|subtype);p[1]=(unsigned char)seq;p[2]=59;
    p[3]=(unsigned char)(bytes<<4);p[4]=(unsigned char)(bytes>>4);
}
static int bky_hcc_ring(const struct bky_hcc_io *io,unsigned table,unsigned index,
                         unsigned item,unsigned shift,unsigned *base,unsigned *rd,unsigned *wr,unsigned *size)
{
    unsigned a=table+index*32;
    *rd=io->reg.read(io->reg.context,a+8);*wr=io->reg.read(io->reg.context,a+12);
    *size=io->reg.read(io->reg.context,a+16);
    unsigned format=io->reg.read(io->reg.context,a+20),target=io->reg.read(io->reg.context,a+24);
    if(*size<item || *size>4096 || (*size&(*size-1)) || ((*rd|*wr)&(item-1)) ||
       *wr-*rd>*size || format!=(item|(shift<<16)) || io->reg.read(io->reg.context,a+28) ||
       !bky_wifi_translate(target,*size,base))return -120;
    return 0;
}
static int bky_hcc_send(const struct bky_hcc_io *io,unsigned table,unsigned base,
                         unsigned size,unsigned iova,unsigned bytes,struct bky_hcc_result *r)
{
    unsigned rd=io->reg.read(io->reg.context,table+2*32+8),wr=r->tx_wr;
    if((rd&15) || wr-rd>size-16)return -121;
    unsigned at=base+(wr&(size-1));
    io->reg.write(io->reg.context,at,bytes);
    io->reg.write(io->reg.context,at+4,0x4321);
    io->reg.write(io->reg.context,at+8,iova);
    io->reg.write(io->reg.context,at+12,0);
    r->tx_wr=wr+16;r->published=1;
    io->reg.write(io->reg.context,table+2*32+12,r->tx_wr);
    if(io->reg.read(io->reg.context,table+2*32+12)!=r->tx_wr)return -121;
    unsigned doorbell;if(!bky_wifi_translate(0x400072d4,4,&doorbell))return -120;
    io->reg.write(io->reg.context,doorbell,0x20);
    return 0;
}
static int bky_hcc_scan(const struct bky_hcc_io *io,unsigned char *pool,struct bky_hcc_result *r)
{
    for(unsigned n=0;n<r->rx_count;n++) {
        volatile unsigned char *p=pool+BKY_HCC_RX_START+n*4096;
        io->sync(io->reg.context,(void *)p,4096);
        if(p[0]==0xa5)continue;
        unsigned header=(unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);
        if(!r->headers[n]){r->headers[n]=header;r->packets++;}
        unsigned len=bky_hcc_u16(p+3)>>4,at=5u+p[2]+((p[3]>>2)&3);
        if(at>64 || len>1560 || at+len>1624)continue;
        if((p[0]&0xff)==0x21 && len==32) {
            unsigned good=1;for(unsigned i=0;i<32;i++)if(p[at+i]!=bky_hcc_pattern(i))good=0;
            if(good)r->loop_received=1;
        }
        if(p[0]==0x20 && len>=4 && bky_hcc_u16(p+at)==3)r->stop_received=1;
    }
    return 0;
}
static int bky_hcc_probe(const struct bky_hcc_io *io,unsigned char *pool,
                          unsigned pool_bytes,unsigned iova,struct bky_hcc_result *r)
{
    unsigned sharedreg,shared,host,table,rx,tx,rr,rw,rs,tr,tw,ts;
    volatile unsigned char *memory=pool;
    int result=0;*r=(struct bky_hcc_result){0};
    if(!pool || pool_bytes!=0x100000 || iova!=0x80000000 || !io || !io->sync)return -120;
    /* The hardware domain must be live, isolated, and free of errors. */
    if(io->reg.read(io->reg.context,0xee200024)!=13 ||
       (io->reg.read(io->reg.context,0xee080004)&3)!=3 ||
       io->reg.read(io->reg.context,0xee264610)!=0x1000e00 ||
       io->reg.read(io->reg.context,0xee264614)!=0x1000e00)return -120;
    r->rc_command=io->reg.read(io->reg.context,0xf8000004)&0xffff;
    r->ep_command=io->reg.read(io->reg.context,0xf8400004)&0xffff;
    if((r->rc_command&7)!=2 || (r->ep_command&7)!=2)return -120;
    if(!bky_wifi_translate(0x400072e4,4,&sharedreg))return -120;
    shared=io->reg.read(io->reg.context,sharedreg);
    if(!shared || (shared&3) || !bky_wifi_translate(shared,4,&host) ||
       !bky_wifi_translate(io->reg.read(io->reg.context,host),352,&table))return -120;
    if(bky_hcc_ring(io,table,0,8,3,&rx,&rr,&rw,&rs) ||
       bky_hcc_ring(io,table,2,16,4,&tx,&tr,&tw,&ts) ||
       rr!=rw || tr!=tw || rs<64 || ts<48)return -120;
    r->rx_count=rs/8;if(r->rx_count>BKY_HCC_RX_COUNT)r->rx_count=BKY_HCC_RX_COUNT;
    r->stage=1;r->tx_wr=tw;
    /* The inherited Windows mapping can be Device memory. Every access to
     * its packed byte buffers must remain a byte access: ordinary memset
     * loops may become unaligned SIMD stores, which Device memory rejects.
     * Volatile reads also observe new DMA data on every scan. */
    for(unsigned i=0;i<pool_bytes;i++)memory[i]=0xa5;
    /* Native normal-start command length: 4-byte command + 24-byte statistics. */
    bky_hcc_packet(memory,0,1,28);memory[64]=2;memory[66]=28;
    bky_hcc_packet(pool+4096,1,2,32);
    for(unsigned i=0;i<32;i++)memory[4096+64+i]=(unsigned char)bky_hcc_pattern(i);
    bky_hcc_packet(memory+8192,0,3,28);memory[8192+64]=3;memory[8192+66]=28;
    io->sync(io->reg.context,pool,pool_bytes);
    for(unsigned n=0;n<r->rx_count;n++) {
        unsigned at=rx+((rw+n*8)&(rs-1));
        io->reg.write(io->reg.context,at,iova+BKY_HCC_RX_START+n*4096);
        io->reg.write(io->reg.context,at+4,0);
    }
    r->published=1;io->reg.write(io->reg.context,table+12,rw+r->rx_count*8);
    if(io->reg.read(io->reg.context,table+12)!=rw+r->rx_count*8)return -121;
    /* Upper status half is zero: never replay W1C PCI status bits. */
    io->reg.write(io->reg.context,0xf8000004,r->rc_command|4);
    io->reg.write(io->reg.context,0xf8400004,r->ep_command|4);r->bme_enabled=1;
    if((io->reg.read(io->reg.context,0xf8000004)&7)!=6 ||
       (io->reg.read(io->reg.context,0xf8400004)&7)!=6){result=-122;goto stop;}
    r->stage=2;result=bky_hcc_send(io,table,tx,ts,iova,28,r);if(result)goto stop;
    io->reg.delay_us(io->reg.context,50000);
    r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
    r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
    if(r->gerror || r->event_prod){result=-125;goto stop;}
    r->stage=3;result=bky_hcc_send(io,table,tx,ts,iova+4096,32,r);if(result)goto stop;
    for(unsigned ms=0;ms<2000;ms++) {
        r->wait_ms=ms;bky_hcc_scan(io,pool,r);
        r->gerror=io->reg.read(io->reg.context,0xee200060)^io->reg.read(io->reg.context,0xee200064);
        r->event_prod=io->reg.read(io->reg.context,0xee2100a8);
        if(r->gerror || r->event_prod){result=-125;goto stop;}
        if(r->loop_received)break;
        io->reg.delay_us(io->reg.context,1000);
    }
    r->stage=4;result=bky_hcc_send(io,table,tx,ts,iova+8192,28,r);if(result)goto stop;
    for(unsigned ms=0;ms<500;ms++) {
        bky_hcc_scan(io,pool,r);if(r->stop_received)break;
        io->reg.delay_us(io->reg.context,1000);
    }
    result=r->loop_received?0:-123;
stop:
    /* Quiesce the producer before the caller disconnects the TBU or queues. */
    io->reg.write(io->reg.context,0xf8400004,r->ep_command);
    io->reg.write(io->reg.context,0xf8000004,r->rc_command);
    r->bme_restored=(io->reg.read(io->reg.context,0xf8400004)&0xffff)==r->ep_command &&
      (io->reg.read(io->reg.context,0xf8000004)&0xffff)==r->rc_command;
    if(!r->bme_restored)return -124;
    io->reg.delay_us(io->reg.context,10000);
    r->tx_rd=io->reg.read(io->reg.context,table+2*32+8);r->rx_rd=io->reg.read(io->reg.context,table+8);
    io->sync(io->reg.context,pool,pool_bytes);r->guard_ok=1;
    for(unsigned i=0;i<pool_bytes;i++) {
        unsigned rxpage=i>=BKY_HCC_RX_START && i<BKY_HCC_RX_START+r->rx_count*4096;
        if((i<3*4096 && (i&4095)<128) ||
           (rxpage && ((i-BKY_HCC_RX_START)&4095)<1624))continue;
        if(memory[i]!=0xa5){r->guard_ok=0;break;}
    }
    if(!r->guard_ok)return -126;
    return result;
}
#endif
