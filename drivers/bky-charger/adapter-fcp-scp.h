/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_ADAPTER_FCP_SCP_H
#define BKY_ADAPTER_FCP_SCP_H
#include <stddef.h>
#include <stdint.h>
/* read(0x7e,1) may return this ONLY for a verified clean protocol NACK;
 * the binding uses bky_accp_probe_type, not a timeout/error-to-NACK mapping. */
#define BKY_ADAPTER_READ_NACK (-2)
/* Adapter-register operations, not HI6526 chip addresses. The platform binds
 * these to the single owned ACCP engine. Positive callback results mean success.
 * All callbacks must be bounded and supervise source/NTC/watchdogs. */
struct bky_adapter_io {
    void *context;
    int (*read)(void *,uint8_t,uint8_t *,size_t);
    int (*write)(void *,uint8_t,const uint8_t *,size_t);
    int (*service)(void *);
    int (*random)(void *,uint8_t *,size_t);
    /* Original SCP authentication uses a userspace verification provider.
     * No provider means unavailable, never authenticated. No transcript logs. */
    int (*verify)(void *,const uint8_t *,size_t);
};
enum bky_adapter_result {BKY_ADAPTER_OK,BKY_ADAPTER_ARGUMENT,BKY_ADAPTER_IO,
    BKY_ADAPTER_VERIFY,BKY_ADAPTER_CAPABILITY,BKY_ADAPTER_AUTH_UNAVAILABLE,
    BKY_ADAPTER_AUTH_FAILED,BKY_ADAPTER_CANCELLED,BKY_ADAPTER_KEY_RELEASE};
enum bky_scp_mode {BKY_SCP_LVC=1,BKY_SCP_SC=2};
struct bky_fcp_caps {
    uint32_t voltage_mv[3],power_mw;
    uint8_t vendor_id,count,valid;
};
struct bky_scp_caps {
    uint32_t min_mv,max_mv,min_ma,max_ma,max_power_mw,current_error_ma;
    uint16_t vendor_id,module_id,serial,firmware;
    uint8_t chip_id,hardware,adapter_code,factory_id,modes,port,undetachable,valid,legacy_type;
};
struct bky_scp_status {
    uint32_t voltage_mv,current_ma,current_set_ma;
    uint8_t control[2],status[3],power_drop,inside_c,port_c,leakage;
};
struct bky_scp_point {uint32_t mv,ma;};
unsigned bky_scp_decode_decimal(uint8_t);
unsigned bky_scp_decode_power_mw(uint8_t,uint8_t);
unsigned bky_scp_drop_current(unsigned,uint8_t);
enum bky_adapter_result bky_fcp_capabilities(const struct bky_adapter_io *,struct bky_fcp_caps *);
/* Configures the ADAPTER only. Charger OVP/UVP, input limits, measured VBUS
 * verification and mode transition remain mandatory caller responsibilities. */
enum bky_adapter_result bky_fcp_voltage(const struct bky_adapter_io *,const struct bky_fcp_caps *,unsigned);
enum bky_adapter_result bky_fcp_status(const struct bky_adapter_io *,uint8_t *);
enum bky_adapter_result bky_scp_capabilities(const struct bky_adapter_io *,struct bky_scp_caps *);
enum bky_adapter_result bky_scp_status(const struct bky_adapter_io *,unsigned,struct bky_scp_status *);
enum bky_adapter_result bky_scp_voltage(const struct bky_adapter_io *,const struct bky_scp_caps *,unsigned);
/* Native single-byte current request includes adapter accuracy. Returns the
 * actual programmed request; callers must enforce cable and protection ceilings. */
enum bky_adapter_result bky_scp_current(const struct bky_adapter_io *,const struct bky_scp_caps *,unsigned,unsigned *);
enum bky_adapter_result bky_scp_boundaries(const struct bky_adapter_io *,unsigned,unsigned);
enum bky_adapter_result bky_scp_watchdog(const struct bky_adapter_io *,unsigned milliseconds);
enum bky_adapter_result bky_scp_control(const struct bky_adapter_io *,int mode,int enable);
enum bky_adapter_result bky_scp_usbpd(const struct bky_adapter_io *,int enable);
enum bky_adapter_result bky_scp_power_curve(const struct bky_adapter_io *,struct bky_scp_point *,size_t,size_t *);
/* Caller serializes the entire auth transaction with ALL adapter operations:
 * encrypted register bank aliases voltage/current/control registers. */
enum bky_adapter_result bky_scp_authenticate(const struct bky_adapter_io *,unsigned key_index);
#endif
