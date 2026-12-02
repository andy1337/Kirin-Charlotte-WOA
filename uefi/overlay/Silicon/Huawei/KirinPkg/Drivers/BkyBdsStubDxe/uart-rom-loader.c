/* SPDX-License-Identifier: MIT */
#include "uart-rom-loader.h"
#define POLLS 10000u
#define PAUSE 100u
static int valid(const struct bky_rom_io *io) {
    return io && io->uart.read && io->uart.write && io->delay_us;
}
unsigned short bky_rom_crc16(const unsigned char *data,unsigned length) {
    unsigned crc=0;
    for(unsigned i=0;i<length;i++) {
        crc^=(unsigned)data[i]<<8;
        for(unsigned bit=0;bit<8;bit++) crc=((crc<<1)^((crc&0x8000)?0x1021:0))&0xffff;
    }
    return (unsigned short)crc;
}
static int send(const struct bky_rom_io *io,const unsigned char *data,unsigned length) {
    unsigned offset=0,done;
    for(unsigned i=0;i<POLLS && offset<length;i++) {
        int s=bky_uart_transmit(&io->uart,data+offset,length-offset,64,&done);
        offset+=done;if(s)return s;
        if(offset<length)io->delay_us(io->clock_context,PAUSE);
    }
    if(offset!=length)return BKY_ROM_TIMEOUT;
    for(unsigned i=0;i<POLLS;i++) {
        unsigned stat=io->uart.read(io->uart.context,0x14);
        if((stat&5)==4)return 0;
        io->delay_us(io->clock_context,PAUSE);
    }
    return BKY_ROM_TIMEOUT;
}
int bky_rom_command(const struct bky_rom_io *io,const char *command) {
    unsigned length=0;
    if(!valid(io)||!command)return BKY_ROM_ARGUMENT;
    while(length<128 && command[length]) {
        if(command[length]<32 || command[length]>126)return BKY_ROM_ARGUMENT;
        length++;
    }
    if(!length||length==128||command[length-1]!=' ')return BKY_ROM_ARGUMENT;
    return send(io,(const unsigned char *)command,length);
}
int bky_rom_read(const struct bky_rom_io *io,unsigned char *out,unsigned length) {
    unsigned offset=0,done;
    if(!valid(io)||!out||!length||length>4096)return BKY_ROM_ARGUMENT;
    for(unsigned i=0;i<POLLS && offset<length;i++) {
        int s=bky_uart_receive(&io->uart,out+offset,length-offset,64,&done);
        offset+=done;if(s)return s;
        if(offset<length)io->delay_us(io->clock_context,PAUSE);
    }
    return offset==length?0:BKY_ROM_TIMEOUT;
}
int bky_rom_wait(const struct bky_rom_io *io,unsigned char expected) {
    unsigned char byte;
    int s=bky_rom_read(io,&byte,1);
    if(s)return s;
    return byte==expected?0:BKY_ROM_PROTOCOL;
}
int bky_rom_download(const struct bky_rom_io *io,const unsigned char *data,
                     unsigned length,unsigned *acknowledged_bytes) {
    unsigned char packet[1029],sequence=1,end=4;
    if(acknowledged_bytes)*acknowledged_bytes=0;
    if(!valid(io)||!data||!length||length>0x400000||!acknowledged_bytes)return BKY_ROM_ARGUMENT;
    while(*acknowledged_bytes<length) {
        unsigned remain=length-*acknowledged_bytes,n=remain<1024?remain:1024;
        packet[0]=1;packet[1]=sequence;packet[2]=(unsigned char)~sequence;
        for(unsigned i=0;i<1024;i++)packet[3+i]=i<n?data[*acknowledged_bytes+i]:0;
        unsigned short crc=bky_rom_crc16(packet+3,1024);
        packet[1027]=(unsigned char)(crc>>8);packet[1028]=(unsigned char)crc;
        int status=BKY_ROM_TIMEOUT;
        for(unsigned retry=0;retry<3;retry++) {
            status=send(io,packet,sizeof(packet));
            if(status)return status;
            status=bky_rom_wait(io,6);
            if(!status)break;
            if(status!=BKY_ROM_PROTOCOL && status!=BKY_ROM_TIMEOUT)return status;
        }
        if(status)return status;
        *acknowledged_bytes+=n;sequence++;
        if(io->progress)io->progress(io->clock_context,*acknowledged_bytes,length);
    }
    int status=send(io,&end,1);
    if(!status)status=bky_rom_wait(io,6);
    if(!status)status=bky_rom_wait(io,'G');
    return status;
}
