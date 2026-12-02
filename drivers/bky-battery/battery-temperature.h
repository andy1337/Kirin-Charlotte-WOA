// SPDX-License-Identifier: GPL-2.0-only
#ifndef BKY_BATTERY_TEMPERATURE_H
#define BKY_BATTERY_TEMPERATURE_H
#include "hi6421v900-snapshot.h"
/* Native HI6421V900 SOH/NTC conversion. Returns native integer-C precision
 * expressed as deci-C. Open/short/out-of-table codes leave output untouched. */
int bky_battery_ntc_deci_c(uint16_t adc, int32_t *temperature);
/* Independent optional reading: battery capacity acquisition does not depend
 * on it. Fixed read-only TBAT and SOH_EN registers, bounded coherency retry. */
enum bky_gauge_read_result bky_battery_temperature_read(
    const struct bky_gauge_bus *bus, uint16_t *adc, int32_t *temperature);
#endif
