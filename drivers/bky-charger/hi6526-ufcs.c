/* SPDX-License-Identifier: GPL-2.0-only */
/* Native hisi_ufcs_drv.c V510 sequence, explicit failure/ownership handling.
 * This portable unit does not own Windows resources or activate by itself. */
#include "hi6526-ufcs.h"
#include "ufcs-chip-native.h"
#include "accp-native.h"
#define N(n) BKY_UFCS_CHIP_##n
static const uint16_t saved_regs[]={N(reg_ufcs_irq_mask_0),N(reg_ufcs_irq_mask_1),
    N(reg_ufcs_ctrl_en_reg_1),N(reg_sc_msg_anck_tmpl_dat0),N(reg_sc_msg_anck_tmpl_dat1),
    N(UFCS_DA_RESERVE_REG),N(reg_sc_frame_idle_cnt_cfg),N(reg_sc_m0_baud_delta),
    N(reg_sc_hreset_th),N(reg_sc_auto_baud_en),N(reg_sc_baud_cfg),N(reg_fcp_detect_ctrl)};
static int arguments(struct bky_ufcs *s,const struct bky_accp_io *io)
{return s && io && io->acquire && io->release && io->read && io->write && io->now_us && io->delay_us && io->service;}
static int alive(struct bky_ufcs *s,const struct bky_accp_io *io)
{
    uint64_t now=io->now_us(io->context);
    if(now<s->start_us || now>=s->deadline_us) {s->result=BKY_UFCS_TIMEOUT;return 0;}
    if(io->service(io->context)<=0) {s->result=BKY_UFCS_CANCELLED;return 0;}
    return 1;
}
static int rd(struct bky_ufcs *s,const struct bky_accp_io *io,uint16_t reg,uint8_t *v)
{
    if(!alive(s,io))return 0;
    s->reads++;
    if(io->read(io->context,reg,v)<=0) {s->result=BKY_UFCS_IO;return 0;}
    return alive(s,io);
}
static int wr(struct bky_ufcs *s,const struct bky_accp_io *io,uint16_t reg,uint8_t v)
{
    if(!alive(s,io))return 0;
    s->writes++;
    if(io->write(io->context,reg,v)<=0) {s->result=BKY_UFCS_IO;return 0;}
    return alive(s,io);
}
static int checked(struct bky_ufcs *s,const struct bky_accp_io *io,uint16_t reg,uint8_t v)
{
    uint8_t actual;
    if(!wr(s,io,reg,v) || !rd(s,io,reg,&actual))return 0;
    if(actual!=v) {s->result=BKY_UFCS_VERIFY;return 0;}
    return 1;
}
static int wait(struct bky_ufcs *s,const struct bky_accp_io *io,unsigned us)
{
    while(us) {if(!alive(s,io))return 0;unsigned n=us>1000?1000:us;io->delay_us(io->context,n);us-=n;}
    return alive(s,io);
}
static void begin(struct bky_ufcs *s,const struct bky_accp_io *io,unsigned window)
{s->start_us=io->now_us(io->context);s->deadline_us=s->start_us+window;s->result=BKY_UFCS_OK;}
static int link_status(struct bky_ufcs *s,const struct bky_accp_io *io)
{
    uint8_t uv,en;
    if(!rd(s,io,N(reg_irq_vusb_uv_flag),&uv) || !rd(s,io,N(reg_sc_ufcs_en),&en))return 0;
    if((uv&4) || en!=1) {s->result=BKY_UFCS_LINK_FAULT;return 0;}
    if(!rd(s,io,N(reg_ufcs_irq_flg_0),s->irq) || !rd(s,io,N(reg_ufcs_irq_flg_1),s->irq+1))return 0;
    unsigned flags=s->irq[0]|((unsigned)s->irq[1]<<8);
    if(flags&(N(IRQ_UFCS_WD_TMR)|N(IRQ_UFCS_HW_RST)|N(IRQ_UFCS_RX_ACK_ERR)|N(IRQ_UFCS_SDR_TMR)|
        N(IRQ_UFCS_ACK_TMR)|N(IRQ_UFCS_RER_OVER)|N(IRQ_UFCS_HK_FAIL))) {s->result=BKY_UFCS_LINK_FAULT;return 0;}
    return 1;
}
enum bky_ufcs_result bky_ufcs_detect(struct bky_ufcs *s,const struct bky_accp_io *io)
{
    uint8_t value,det,accp,request,send;
    if(!arguments(s,io))return BKY_UFCS_ARGUMENT;
    if(s->owned || s->ready || io->acquire(io->context)<=0)return s->result=BKY_UFCS_OWNER;
    begin(s,io,1000000);s->saved_count=0;s->off_verified=0;
    if(!rd(s,io,N(reg_sc_ufcs_en),&value) || !rd(s,io,N(reg_fcp_detect_ctrl),&det) ||
       !rd(s,io,BKY_ACCP_CHG_FCP_CTRL_REG,&accp) || !rd(s,io,N(reg_sc_read_rx_req),&request) ||
       !rd(s,io,N(reg_sc_send_start),&send))goto out;
    /* Never take over an inherited active engine, including FCP comparison. */
    if(value || request || send || (det&12) || (accp&13)) {s->result=BKY_UFCS_OWNER;goto out;}
    for(unsigned i=0;i<sizeof(saved_regs)/sizeof(saved_regs[0]);i++) {
        if(!rd(s,io,saved_regs[i],s->saved+i))goto out;
        s->saved_count++;
    }
    s->owned=1; /* before the first possibly completed write */
    if(!checked(s,io,N(reg_fcp_detect_ctrl),(uint8_t)(det&~8U)) ||
       !checked(s,io,N(reg_ufcs_irq_mask_0),0xec) || !checked(s,io,N(reg_ufcs_irq_mask_1),0xff) ||
       !checked(s,io,N(reg_ufcs_ctrl_en_reg_1),(uint8_t)(s->saved[2]|N(SC_HW_CRC_NE_MSK)|N(UFCS_RX_ANCK_WR_MASK))) ||
       !checked(s,io,N(reg_sc_msg_anck_tmpl_dat0),0x20) || !checked(s,io,N(reg_sc_msg_anck_tmpl_dat1),0x08) ||
       !checked(s,io,N(UFCS_DA_RESERVE_REG),0x80) || !checked(s,io,N(reg_sc_frame_idle_cnt_cfg),N(UFCS_DRAME_IDLE_CNT5)) ||
       !checked(s,io,N(reg_sc_m0_baud_delta),N(UFCS_BAUD_RATE_DELTA7)) ||
       !checked(s,io,N(reg_sc_hreset_th),(uint8_t)((s->saved[8]&~N(SC_HRESET_TH_MASK))|(2U<<N(SC_HRESET_TH_SHIFT)))) ||
       !checked(s,io,N(reg_sc_auto_baud_en),(uint8_t)(s->saved[9]|1)))goto out;
    /* Only this exclusively owned UFCS engine's dedicated status is W1C. */
    if(!rd(s,io,N(reg_ufcs_irq_flg_0),s->irq) || !rd(s,io,N(reg_ufcs_irq_flg_1),s->irq+1))goto out;
    if(!wr(s,io,N(reg_ufcs_irq_flg_0),s->irq[0]) || !wr(s,io,N(reg_ufcs_irq_flg_1),s->irq[1]) ||
       !checked(s,io,N(reg_sc_ufcs_en),1))goto out;
    for(unsigned i=0;i<10;i++) {
        if(!wait(s,io,10000) || !rd(s,io,N(reg_ufcs_irq_flg_1),&value))goto out;
        if(value && !wr(s,io,N(reg_ufcs_irq_flg_1),value))goto out;
        if(value&N(HK_FAIL)) {s->result=BKY_UFCS_HANDSHAKE;goto out;}
        if(value&N(HK_SUCC)) {s->ready=1;goto out;}
    }
    s->result=BKY_UFCS_HANDSHAKE;
out:
    io->release(io->context);return s->result;
}
enum bky_ufcs_result bky_ufcs_transmit(struct bky_ufcs *s,const struct bky_accp_io *io,const uint8_t *v,size_t length)
{
    if(!arguments(s,io) || !v || length<3 || length>N(BUFF_LEN_MAX))return BKY_UFCS_ARGUMENT;
    if(!s->owned || !s->ready)return BKY_UFCS_NOT_READY;
    if(io->acquire(io->context)<=0)return BKY_UFCS_OWNER;
    begin(s,io,300000);s->tx_may_have_reached=0;
    if(!link_status(s,io))goto out;
    /* Preserve a pending received frame; do not clear its RX_END before TX. */
    if(!wr(s,io,N(reg_ufcs_irq_flg_0),(uint8_t)(s->irq[0]&~N(IRQ_UFCS_RX_END))) ||
       !wr(s,io,N(reg_ufcs_irq_flg_1),s->irq[1]) ||
       !checked(s,io,N(reg_ufcs_tx_msg_len),(uint8_t)(length+1)))goto out;
    for(unsigned i=0;i<length;i++)if(!wr(s,io,(uint16_t)(N(reg_tx_ram_data)+i),v[i]))goto out;
    s->tx_may_have_reached=1;
    if(!wr(s,io,N(reg_sc_send_start),1))goto out;
    unsigned observed=0;
    for(unsigned i=0;i<N(WAIT_ACK_RETRY);i++) {
        if(!wait(s,io,1000) || !link_status(s,io))goto out;
        observed|=s->irq[0]|((unsigned)s->irq[1]<<8);
        if(!wr(s,io,N(reg_ufcs_irq_flg_0),(uint8_t)(s->irq[0]&~N(IRQ_UFCS_RX_END))) ||
           !wr(s,io,N(reg_ufcs_irq_flg_1),s->irq[1]))goto out;
        if((observed&(N(IRQ_UFCS_TX_END)|N(IRQ_UFCS_RX_ACK_OK)))==(N(IRQ_UFCS_TX_END)|N(IRQ_UFCS_RX_ACK_OK))) {
            s->tx_may_have_reached=0;s->transmitted++;goto out;
        }
    }
    s->result=BKY_UFCS_TIMEOUT;
out:
    if(s->result!=BKY_UFCS_OK)s->ready=0;
    io->release(io->context);return s->result;
}
static enum bky_ufcs_result receive(struct bky_ufcs *s,const struct bky_accp_io *io,uint8_t *out,size_t size,size_t *length,unsigned polls)
{
    if(!arguments(s,io) || !out || !length)return BKY_UFCS_ARGUMENT;
    if(!s->owned || !s->ready)return BKY_UFCS_NOT_READY;
    if(io->acquire(io->context)<=0)return BKY_UFCS_OWNER;
    uint8_t data[64],n=0,status=0;unsigned i;
    begin(s,io,250000);
    for(i=0;i<polls;i++) {
        if(!link_status(s,io))goto done;
        if(s->irq[0]&N(IRQ_UFCS_RX_END))break;
        if(i+1<polls && !wait(s,io,1000))goto done;
    }
    if(i==polls) {s->result=BKY_UFCS_NOT_READY;goto done;}
    s->rx_request=1;
    if(!wr(s,io,N(reg_sc_read_rx_req),1))goto done;
    for(i=0;i<10;i++) {
        if(!rd(s,io,N(reg_ufcs_rx_status_ro),&status))goto done;
        if(status&N(RO_UFCS_RX_READ_ACK))break;
        if(!wait(s,io,100))goto done;
    }
    if(i==10) {s->result=BKY_UFCS_TIMEOUT;goto done;}
    if(!rd(s,io,N(reg_ufcs_rx_msg_len),&n))goto done;
    if(n<3 || n>sizeof(data) || n>size) {s->result=BKY_UFCS_RX_INVALID;goto done;}
    for(i=0;i<n;i++)if(!rd(s,io,(uint16_t)(N(reg_rx_ram_data)+i),data+i))goto done;
    if(!rd(s,io,N(reg_ufcs_pkg_type),&s->package_status))goto done;
    if((s->package_status&64) || (data[0]&N(SINK_ADDR_MASK))!=64) {s->result=BKY_UFCS_RX_INVALID;goto done;}
done:
    if(s->rx_request) {
        uint8_t value;
        /* Always relinquish the RX-RAM request, including after cancellation. */
        int ok=io->write(io->context,N(reg_sc_read_rx_req),0)>0;
        if(io->read(io->context,N(reg_sc_read_rx_req),&value)<=0 || value)ok=0;
        if(ok)s->rx_request=0;else s->result=BKY_UFCS_CLEANUP;
        if(io->write(io->context,N(reg_ufcs_irq_flg_0),N(IRQ_UFCS_RX_END))<=0)s->result=BKY_UFCS_IO;
    }
    if(s->result==BKY_UFCS_OK) {for(i=0;i<n;i++)out[i]=data[i];*length=n;s->received++;}
    else if(s->result!=BKY_UFCS_NOT_READY)s->ready=0;
    io->release(io->context);return s->result;
}
enum bky_ufcs_result bky_ufcs_receive(struct bky_ufcs *s,const struct bky_accp_io *io,uint8_t *out,size_t size,size_t *length)
{return receive(s,io,out,size,length,N(WAIT_ACK_RETRY));}
enum bky_ufcs_result bky_ufcs_try_receive(struct bky_ufcs *s,const struct bky_accp_io *io,uint8_t *out,size_t size,size_t *length)
{return receive(s,io,out,size,length,1);}
enum bky_ufcs_result bky_ufcs_cable_reset(struct bky_ufcs *s,const struct bky_accp_io *io)
{
    if(!arguments(s,io))return BKY_UFCS_ARGUMENT;
    if(!s->owned || !s->ready)return BKY_UFCS_NOT_READY;
    if(io->acquire(io->context)<=0)return BKY_UFCS_OWNER;
    begin(s,io,100000);uint8_t v;
    if(link_status(s,io) && rd(s,io,N(reg_sc_send_cable_rst),&v))
        (void)wr(s,io,N(reg_sc_send_cable_rst),(uint8_t)(v|N(SC_HREST_CABLE_MSK)));
    /* Self-clearing cable reset pulse, never replay after uncertain I/O. */
    if(s->result!=BKY_UFCS_OK)s->ready=0;
    io->release(io->context);return s->result;
}
enum bky_ufcs_result bky_ufcs_release(struct bky_ufcs *s,const struct bky_accp_io *io)
{
    if(!arguments(s,io))return BKY_UFCS_ARGUMENT;
    if(!s->owned || io->acquire(io->context)<=0)return s->result=BKY_UFCS_OWNER;
    int ok=1;uint8_t v;s->ready=0;s->off_verified=0;
    const uint16_t stop[]={N(reg_sc_send_start),N(reg_sc_read_rx_req),N(reg_sc_ufcs_en)};
    for(unsigned i=0;i<3;i++) {
        if(io->write(io->context,stop[i],0)<=0)ok=0;
        if(io->read(io->context,stop[i],&v)<=0 || v)ok=0;
    }
    /* Restore only saved configuration after disabling our engine. Do not
     * write analog charging controls, protection masks or inherited engines. */
    for(unsigned i=0;ok && i<s->saved_count;i++) {
        if(io->write(io->context,saved_regs[i],s->saved[i])<=0)ok=0;
        if(io->read(io->context,saved_regs[i],&v)<=0 || v!=s->saved[i])ok=0;
    }
    if(ok) {s->owned=0;s->off_verified=1;s->rx_request=0;}
    s->result=ok?BKY_UFCS_OK:BKY_UFCS_CLEANUP;io->release(io->context);return s->result;
}
