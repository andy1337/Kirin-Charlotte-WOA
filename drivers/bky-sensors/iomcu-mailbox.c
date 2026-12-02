// SPDX-License-Identifier: GPL-2.0-only
/* Source: Huawei ipc_mailbox_dev.c unlock/occupy/hw_send/receive/refresh.
 * Native WFE is replaced by bounded polling. Only channels0/1 are addressed. */
#include "iomcu-mailbox.h"
static int valid(const struct bky_mailbox_io *io)
{return io && io->read && io->write && io->barrier && io->delay_us;}
static enum bky_mailbox_result unlock(const struct bky_mailbox_io *io)
{
    for(unsigned i=0;i<3;i++) {
        io->write(io->context,0xa00,0x1acce551);
        uint32_t lock=io->read(io->context,0xa00);
        if(!lock)return BKY_MAILBOX_OK;
        if(lock==UINT32_MAX)return BKY_MAILBOX_UNAVAILABLE;
        io->delay_us(io->context,10);
    }
    return BKY_MAILBOX_LOCKED;
}
enum bky_mailbox_result bky_iomcu_mailbox_send(const struct bky_mailbox_io *io,
    const uint32_t *words,size_t count,int automatic)
{
    if(!valid(io) || !words || !count || count>8 || (automatic!=0 && automatic!=1))
        return BKY_MAILBOX_ARGUMENT;
    uint32_t mode=io->read(io->context,0x10);
    if(mode==UINT32_MAX)return BKY_MAILBOX_UNAVAILABLE;
    if(!(mode&0x10))return BKY_MAILBOX_BUSY;
    enum bky_mailbox_result r=unlock(io);
    if(r!=BKY_MAILBOX_OK)return r;
    unsigned owned=0;
    for(unsigned i=0;i<10;i++) {
        mode=io->read(io->context,0x10);
        if(mode==UINT32_MAX)return BKY_MAILBOX_UNAVAILABLE;
        if(mode&0x10) {
            io->write(io->context,0,2);
            uint32_t source=io->read(io->context,0);
            if(source==2) {owned=1;break;}
            if(source==UINT32_MAX)return BKY_MAILBOX_UNAVAILABLE;
        }
        io->delay_us(io->context,1);
    }
    if(!owned)return BKY_MAILBOX_BUSY;
    io->write(io->context,0x14,UINT32_MAX);
    io->write(io->context,0x14,UINT32_MAX&~(automatic?1U:3U));
    io->write(io->context,4,1);
    io->write(io->context,0x10,automatic?1:0);
    /* Native writes len words. Zero padding prevents stale tail data from a
     * previous transfer being mistaken for this shorter message. */
    for(unsigned i=0;i<8;i++)io->write(io->context,0x20+i*4,i<count?words[i]:0);
    io->barrier(io->context);
    io->write(io->context,0x1c,2);
    return BKY_MAILBOX_OK;
}
enum bky_mailbox_result bky_iomcu_mailbox_receive(const struct bky_mailbox_io *io,
    uint32_t words[8])
{
    if(!valid(io) || !words)return BKY_MAILBOX_ARGUMENT;
    uint32_t mode=io->read(io->context,0x50),dest=io->read(io->context,0x4c);
    uint32_t mask=io->read(io->context,0x54);
    if(mode==UINT32_MAX || dest==UINT32_MAX || mask==UINT32_MAX)return BKY_MAILBOX_UNAVAILABLE;
    if(!(mode&0x40) || dest!=2 || (mask&2))return BKY_MAILBOX_NOT_OURS;
    for(unsigned i=0;i<8;i++)words[i]=io->read(io->context,0x60+i*4);
    io->barrier(io->context);
    /* Data registers are acknowledgement storage only after local copy. */
    for(unsigned i=0;i<8;i++)io->write(io->context,0x60+i*4,0);
    /* Board rproc_src_id=<1 1>: native OR of both source-id bits is2,
     * not src|dest=3. Never clear/ack the sensorhub's interrupt bit. */
    uint32_t todo=2U&~mask;
    io->write(io->context,0x58,todo);
    if(!(mode&1))io->write(io->context,0x5c,todo);
    return BKY_MAILBOX_OK;
}
enum bky_mailbox_result bky_iomcu_mailbox_complete(const struct bky_mailbox_io *io)
{
    if(!valid(io))return BKY_MAILBOX_ARGUMENT;
    uint32_t mode=io->read(io->context,0x10),source=io->read(io->context,0);
    if(mode==UINT32_MAX || source==UINT32_MAX)return BKY_MAILBOX_UNAVAILABLE;
    if(source!=2)return BKY_MAILBOX_OWNER_LOST;
    if(!(mode&0x80))return BKY_MAILBOX_BUSY;
    /* Native refresh masks all then re-writes source to release the channel. */
    io->write(io->context,0x14,UINT32_MAX);
    io->write(io->context,0,2);
    io->barrier(io->context);
    return BKY_MAILBOX_OK;
}
