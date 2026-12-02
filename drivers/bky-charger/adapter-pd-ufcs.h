/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ADAPTER_PD_UFCS_H
#define BKY_ADAPTER_PD_UFCS_H
#include <stdint.h>
#include <stddef.h>
/* Pure wire/capability codecs. No registers, transmission or power activation. */
struct bky_pd_request {uint32_t rdo,mv,ma;uint8_t position;};
/* Board advertises fixed 5V/2A and 9V/2A sink PDOs. Select an exact voltage
 * intersection with the source, and cap by independently qualified cable,
 * board and thermal budgets. APDO/variable requests are not advertised. */
int bky_pd_fixed_request(const uint32_t *,size_t,unsigned max_mv,unsigned max_ma,
    unsigned max_mw,struct bky_pd_request *);
uint16_t bky_pd_sink_header(unsigned type,unsigned revision,unsigned id,unsigned count);
struct bky_ufcs_packet {
    uint8_t type,version,number,address,vdm_type;
    uint16_t vendor,command,length;
    uint8_t data[252];
};
struct bky_ufcs_capability {uint32_t min_ma,max_ma,min_mv,max_mv,step_mv,step_ma;uint8_t mode;};
struct bky_ufcs_source_info {uint32_t mv,ma;int port_c,device_c;};
int bky_ufcs_pack(const struct bky_ufcs_packet *,uint8_t *,size_t,size_t *);
int bky_ufcs_unpack(const uint8_t *,size_t,struct bky_ufcs_packet *);
int bky_ufcs_capabilities(const uint8_t *,size_t,struct bky_ufcs_capability *,size_t,size_t *);
int bky_ufcs_request(const struct bky_ufcs_capability *,unsigned mv,unsigned ma,uint8_t[8]);
int bky_ufcs_source_info(const uint8_t *,size_t,struct bky_ufcs_source_info *);
#endif
