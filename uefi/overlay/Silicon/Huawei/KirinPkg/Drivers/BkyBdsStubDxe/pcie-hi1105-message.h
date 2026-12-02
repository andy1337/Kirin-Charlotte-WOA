/* SPDX-License-Identifier: GPL-2.0-only
 * MP15 native 32-byte message rings. Control messages use chip-local PIO;
 * never publish host DMA addresses or enable bus mastering here.
 */
#ifndef BKY_PCIE_HI1105_MESSAGE_H
#define BKY_PCIE_HI1105_MESSAGE_H
struct bky_wifi_message_result {
    unsigned rings[88],messages[16],count,sent,ack,wait_ms;
};
static int bky_wifi_message_ring(const unsigned *ring,unsigned *host)
{
    unsigned size=ring[4],rd=ring[2],wr=ring[3];
    if(size<4 || size>4096 || (size&(size-1)) ||
       (ring[5]&0xffff)!=4 || (ring[5]>>16)!=2 || ring[7] ||
       ((rd|wr)&3) || wr-rd>size || !ring[6])return -66;
    return bky_wifi_translate(ring[6],size,host)?0:-66;
}
static int bky_wifi_host_ready(const struct bky_pcie_apb_io *io,
                               const struct bky_wifi_firmware *fw,unsigned ring_address,
                               struct bky_wifi_message_result *r)
{
    unsigned table,h2d,d2h,doorbell,hwr,drd,dsize,hsize;
    *r=(struct bky_wifi_message_result){0};
    if(!bky_wifi_translate(ring_address,sizeof(r->rings),&table) ||
       !bky_wifi_translate(0x400072d4,4,&doorbell))return -66;
    for(unsigned i=0;i<88;i++)r->rings[i]=io->read(io->context,table+4*i);
    unsigned *d=r->rings+3*8,*h=r->rings+4*8;
    if(bky_wifi_message_ring(h,&h2d) || bky_wifi_message_ring(d,&d2h))return -66;
    hwr=h[3];drd=d[2];hsize=h[4];dsize=d[4];
    if(hwr-h[2]>=hsize)return -67;
    if(fw->progress)fw->progress(fw->context,9,17);
    io->write(io->context,h2d+(hwr&(hsize-1)),17); // HOST_READY
    io->write(io->context,table+4*32+12,hwr+4);
    if(io->read(io->context,table+4*32+12)!=hwr+4)return -69;
    io->write(io->context,doorbell,0x10); // native EDMA H2D message trigger
    r->sent=1;
    for(unsigned ms=0;ms<2000;ms++) {
        unsigned wr=io->read(io->context,table+3*32+12);
        r->wait_ms=ms;
        if((wr&3) || wr-drd>dsize)return -69;
        while(wr!=drd && r->count<16) {
            unsigned message=io->read(io->context,d2h+(drd&(dsize-1)));
            r->messages[r->count++]=message;drd+=4;
            io->write(io->context,table+3*32+8,drd);
            if(io->read(io->context,table+3*32+8)!=drd)return -69;
            if(message==17){r->ack=1;return 0;} // HOST_READY_ACK
        }
        if(r->count==16)return -68;
        if((ms%1000)==0 && fw->progress)fw->progress(fw->context,10,ms);
        io->delay_us(io->context,1000);
    }
    return -68;
}
#endif
