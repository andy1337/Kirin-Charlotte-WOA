/* SPDX-License-Identifier: MIT
 * BKY Hi1105 UART boot-ROM diagnostic, not a firmware loader.
 * Board resources: actual BKY DT; clock-char-cs.c; gpio_hiv500.c;
 * board.c and the BFGX_UART_DOWNLOAD_SUPPORT branch of board_mp13.c.
 * Changes only this radio's GPIO pins, UART clock/pins and PMU32KB bit.
 * Resources are restored unless the session explicitly retains a validated
 * running controller for Windows. No flash or DMA.
 */
#ifndef BKY_HI1105_BOARD_H
#define BKY_HI1105_BOARD_H
#include "uart-v500-pio.h"

struct bky_radio_rom_result;
enum { BKY_RADIO_SESSION_RETAIN = 2 };
struct bky_radio_board_io {
    void *context;
    unsigned (*read)(void *, unsigned);
    void (*write)(void *, unsigned, unsigned);
    int (*pmu_read)(void *, unsigned char *);
    int (*pmu_write)(void *, unsigned char);
    void (*delay)(void *, unsigned);
    int (*rom_session)(void *, const struct bky_uart_io *, struct bky_radio_rom_result *);
};
struct bky_radio_rom_result {
    unsigned stage, clock_hz, baud_register, uart_config, uart_status;
    unsigned gpio_before, gpio_powered, gpio_after, mux_before, mux_after;
    unsigned uart_config_after, sent, received, tx_idle, restored, retained;
    int session_result;
    unsigned char pmu_before, pmu_after, response[256];
    int uart_result;
};

static unsigned bky_radio_uart_read(void *context, unsigned offset)
{
    const struct bky_radio_board_io *io=context;
    return io->read(io->context,0xff881000u+offset);
}
static void bky_radio_uart_write(void *context, unsigned offset, unsigned value)
{
    const struct bky_radio_board_io *io=context;
    io->write(io->context,0xff881000u+offset,value);
}

/* Stages: 0 guard, 1 saved, 2 PMU clock, 3 board power, 4 UART clock/pins,
 * 5 UART configured, 6 VERSION sent, 7 receive complete, 8 restored.
 * A zero return means transport completed and state restoration passed;
 * received==0 still means NO chip response, never a working Bluetooth radio.
 */
static int bky_radio_rom_probe(const struct bky_radio_board_io *io,
                               struct bky_radio_rom_result *r)
{
    const unsigned gpio = 0xff806000u, uart = 0xff881000u, crg = 0xffb85000u;
    const unsigned pins[] = {5, 10, 15}; /* BFGX, TCXO strap, CHIP */
    const unsigned pads[] = {0x8c, 0xa0, 0xb4, 0x9c, 0xa4, 0xa8};
    const unsigned uart_pads[] = {0x9c, 0xa0, 0xa4, 0xa8};
    unsigned mux[6], iomux[6], conf[4], ctrl[3], regs[5];
    const unsigned offsets[] = {0, 4, 8, 0x1c, 0x28};
    unsigned gate, parent, done, iteration, value, clock_changed = 0;
    unsigned power_changed = 0, uart_changed = 0, pmu_changed = 0;
    unsigned char pmu, command[64] = {'V','E','R','S','I','O','N',' '};
    struct bky_uart_io uio;
    int status = -1;
    if (!io || !io->read || !io->write || !io->pmu_read || !io->pmu_write ||
        !io->delay || !r) return -1;
    *r = (struct bky_radio_rom_result){0};
    gate = io->read(io->context, crg + 0x28);
    if (!(gate & 0x4000) || (io->read(io->context, crg + 0x80) & 0x4000) ||
        !(io->read(io->context, crg + 0xf8) & 0x400)) return 1;
    r->gpio_before = io->read(io->context, gpio + 0xdc);
    /* Don't power-cycle firmware retained from a previous owner. */
    if (r->gpio_before == ~0u || (r->gpio_before & ((1u<<5)|(1u<<15)))) return 1;
    r->uart_config = io->read(io->context, uart + 0x28);
    r->uart_status = io->read(io->context, uart + 0x14);
    if (r->uart_config == ~0u || r->uart_status == ~0u ||
        (r->uart_config & 0x60) || (r->uart_status & 3) ||
        (r->uart_status & 0x14) != 0x14 ||
        (io->read(io->context, uart + 0x20) & 0x78)) return 1;
    for (unsigned i=0;i<6;i++) {
        mux[i] = io->read(io->context, 0xff801000u + pads[i]);
        iomux[i] = io->read(io->context, 0xff800000u + pads[i]);
    }
    for (unsigned i=0;i<4;i++) conf[i] = io->read(io->context, 0xff801800u+uart_pads[i]);
    for (unsigned i=0;i<3;i++) ctrl[i] = io->read(io->context, gpio+8+4*pins[i]);
    for (unsigned i=0;i<5;i++) regs[i] = io->read(io->context, uart+offsets[i]);
    r->mux_before = io->read(io->context, crg+0xac);
    parent = io->read(io->context, crg+0xf4);
    r->clock_hz = 334233600u / (((io->read(io->context,crg+0xb0)>>12)&15)+1);
    if (bky_uart_baud_register(r->clock_hz,2000000,&r->baud_register,&value)) return 1;
    if (io->pmu_read(io->context,&r->pmu_before)) return -2;
    r->stage=1;
    pmu_changed=1;
    if (io->pmu_write(io->context,r->pmu_before|1)) { status=-2; goto restore; }
    if (io->pmu_read(io->context,&pmu) || !(pmu&1)) { status=-2; goto restore; }
    r->stage=2;
    power_changed=1;
    /* Set only the three named GPIOs; adjacent touch/PMIC pins are untouched. */
    for (unsigned i=0;i<3;i++) {
        io->write(io->context,0xff801000u+pads[i],mux[i]&~7u);
        io->write(io->context,0xff800000u+pads[i],iomux[i]&~7u);
        io->write(io->context,gpio+4,(1u<<(pins[i]+16)) | (pins[i]==10 ? (1u<<10):0));
        io->write(io->context,gpio+8+4*pins[i],0x00100010);
    }
    io->delay(io->context,10000);
    io->write(io->context,gpio+4,0x80008000u); /* CHIP on */
    io->delay(io->context,20000);
    io->write(io->context,gpio+4,0x00200020u); /* BFGX on */
    io->delay(io->context,20000);
    r->gpio_powered=io->read(io->context,gpio+0xdc);
    r->stage=3;
    uart_changed=1;
    io->write(io->context,uart+0x1c,0x7ff);
    io->write(io->context,uart+0x28,0xffff0000);
    clock_changed=1;
    io->write(io->context,crg+0xf4,0x08000800); /* UARTH parent gate */
    io->write(io->context,crg+0xac,0x00100010); /* SPLL/5/UARTH divisor */
    io->delay(io->context,1);
    if (!(io->read(io->context,crg+0xac)&0x10)) { status=-3; goto restore; }
    for (unsigned i=0;i<4;i++) {
        unsigned k=i==0?3:i==1?1:i==2?4:5;
        io->write(io->context,0xff801000u+uart_pads[i],(mux[k]&~7u)|1);
        io->write(io->context,0xff800000u+uart_pads[i],(iomux[k]&~7u)|1);
        io->write(io->context,0xff801800u+uart_pads[i],(conf[i]&~0x73u)|0x20u|(i==1?0u:1u));
    }
    r->stage=4;
    /* Adapt address callbacks without a second hardware owner. */
    uio.context=(void *)io;
    /* Callbacks are supplied below; C functions cannot capture uart base. */
    uio.read=bky_radio_uart_read;
    uio.write=bky_radio_uart_write;
    r->uart_result=bky_uart_configure(&uio,r->clock_hz,2000000);
    if (r->uart_result) { status=-4; goto restore; }
    r->stage=5;
    for (iteration=0;iteration<1000 && r->sent<sizeof(command);iteration++) {
        r->uart_result=bky_uart_transmit(&uio,command+r->sent,sizeof(command)-r->sent,64,&done);
        r->sent+=done;
        if (r->uart_result) { status=-5; goto restore; }
        io->delay(io->context,100);
    }
    if (r->sent!=sizeof(command)) { status=-5; goto restore; }
    r->stage=6;
    /* Wait for the wire, not just FIFO acceptance. At 2 Mbps 64 bytes <1 ms. */
    for(iteration=0;iteration<1000;iteration++) {
        value=io->read(io->context,uart+0x14);
        if ((value&5)==4) { r->tx_idle=1; break; }
        io->delay(io->context,100);
    }
    for(iteration=0;iteration<5000 && r->received<sizeof(r->response);iteration++) {
        r->uart_result=bky_uart_receive(&uio,r->response+r->received,sizeof(r->response)-r->received,64,&done);
        r->received+=done;
        if (r->uart_result) { status=-6; goto restore; }
        io->delay(io->context,100);
    }
    r->stage=7;
    status=0;
    if (io->rom_session && r->received) {
        r->session_result=io->rom_session(io->context,&uio,r);
        if(r->session_result==BKY_RADIO_SESSION_RETAIN) {
            r->retained=1;r->stage=9;
            r->gpio_after=io->read(io->context,gpio+0xdc);
            r->mux_after=io->read(io->context,crg+0xac);
            r->uart_config_after=io->read(io->context,uart+0x28);
            io->pmu_read(io->context,&r->pmu_after);
            return 0;
        }
        if(r->session_result)status=-8;
    }
restore:
    /* Radio off before restoring its strapped TCXO pin to UART/input mode. */
    if (power_changed) {
        io->write(io->context,gpio+4,0x00200000);
        io->delay(io->context,10000);
        io->write(io->context,gpio+4,0x80000000u);
        io->delay(io->context,10000);
    }
    if (uart_changed) io->write(io->context,uart+0x28,0xffff0000);
    if (clock_changed) {
        io->write(io->context,crg+0xac,0x00100000|(r->mux_before&0x10));
        io->write(io->context,crg+0xf4,0x08000000|(parent&0x800));
    }
    if (power_changed) {
        for(unsigned i=0;i<3;i++) {
            io->write(io->context,gpio+4,(1u<<(pins[i]+16))|(r->gpio_before&(1u<<pins[i])));
            io->write(io->context,gpio+8+4*pins[i],0x00100000|(ctrl[i]&0x10));
        }
        for(unsigned i=0;i<6;i++) {
            io->write(io->context,0xff801000u+pads[i],mux[i]);
            io->write(io->context,0xff800000u+pads[i],iomux[i]);
        }
    }
    if (uart_changed) {
        for(unsigned i=0;i<4;i++) io->write(io->context,0xff801800u+uart_pads[i],conf[i]);
        for(unsigned i=0;i<4;i++) io->write(io->context,uart+offsets[i],regs[i]);
        io->write(io->context,uart+0x28,0xffff0000|(regs[4]&0xffff));
    }
    if (pmu_changed && (!io->pmu_read(io->context,&pmu)))
        if (io->pmu_write(io->context,(pmu&~1u)|(r->pmu_before&1))) status=-7;
    r->gpio_after=io->read(io->context,gpio+0xdc);
    r->mux_after=io->read(io->context,crg+0xac);
    r->uart_config_after=io->read(io->context,uart+0x28);
    r->restored=(!io->pmu_read(io->context,&r->pmu_after)) &&
        ((r->pmu_after^r->pmu_before)&1)==0 &&
        ((r->gpio_after^r->gpio_before)&((1u<<5)|(1u<<15)))==0 &&
        ((r->mux_after^r->mux_before)&0x10)==0 &&
        r->uart_config_after==r->uart_config;
    for(unsigned i=0;i<6;i++)
        if(io->read(io->context,0xff801000u+pads[i])!=mux[i] ||
           io->read(io->context,0xff800000u+pads[i])!=iomux[i]) r->restored=0;
    if (!r->restored) return -7;
    if (!status) r->stage=8;
    return status;
}
#endif
