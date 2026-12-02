/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BKY_I2C_V400_TRANSFER_H
#define BKY_I2C_V400_TRANSFER_H
#include <stddef.h>
#include <stdint.h>
#include "hi6526-i2c-plan.h"
#include "hl7139-i2c-plan.h"
#include "hi6526-path-plan.h"
/* Host/OS-independent PIO state machine. Platform owner supplies a mapped,
 * clocked, pinned, initialized exclusive I2C6 controller, an IRQ handler and
 * a bounded deadline; holds its bus lock across both transfers. No DMA or
 * hidden reset/recovery. Callbacks themselves execute the register accesses.
 * This unit is NOT part of the read-only BKY0008 observation driver. */
struct bky_i2c_io {
    void *context;
    uint32_t (*read)(void *context,uint32_t offset);
    void (*write)(void *context,uint32_t offset,uint32_t value);
};
enum bky_i2c_result {
    BKY_I2C_IDLE,BKY_I2C_PENDING,BKY_I2C_DONE,BKY_I2C_ARGUMENT,
    BKY_I2C_UNAVAILABLE,BKY_I2C_NOT_READY,BKY_I2C_TRANSFER_ERROR,
    BKY_I2C_SHORT_READ,BKY_I2C_TIMEOUT
};
struct bky_i2c_transfer {
    struct bky_i2c_io io;
    struct bky_hi6526_i2c_plan plan;
    uint8_t data[32],received,phase,faulted,owned;
    uint32_t error_source;
    enum bky_i2c_result result;
};
int bky_i2c_transfer_init(struct bky_i2c_transfer *t,const struct bky_i2c_io *io);
enum bky_i2c_result bky_i2c_transfer_start(struct bky_i2c_transfer *t,uint16_t reg,size_t bytes);
/* Only the separate fixed ADC read/write plan is admitted here. */
enum bky_i2c_result bky_i2c_transfer_adc_start(struct bky_i2c_transfer *t,
    uint16_t reg,int write,uint8_t value);
enum bky_i2c_result bky_i2c_transfer_charge_start(struct bky_i2c_transfer *t,
    uint16_t reg,int write,uint8_t value);
enum bky_i2c_result bky_i2c_transfer_protocol_start(struct bky_i2c_transfer *,
    enum bky_hi6526_protocol_engine,uint16_t reg,int write,const uint8_t *,size_t);
/* Single-phase auxiliary access; event=1 admits only a dedicated one-byte
 * event-owner read. No writes to auxiliary protocol, reset or efuse windows. */
enum bky_i2c_result bky_i2c_transfer_hl7139_start(struct bky_i2c_transfer *,
    uint8_t reg,int write,uint8_t value,size_t bytes,int event);
enum bky_i2c_result bky_i2c_transfer_path_start(struct bky_i2c_transfer *,uint16_t reg,int write,uint8_t value);
enum bky_i2c_result bky_i2c_transfer_irq(struct bky_i2c_transfer *t);
/* Deadline expiration masks this controller's IRQs and latches the error.
 * No subsequent transfer until platform stops/revalidates/reinitializes it. */
enum bky_i2c_result bky_i2c_transfer_timeout(struct bky_i2c_transfer *t);
int bky_i2c_transfer_copy(const struct bky_i2c_transfer *t,uint8_t *out,size_t bytes);
#endif
