// SPDX-License-Identifier: GPL-2.0-only
/* OCV interpolation adapted from Huawei coul_private_interface.c.
 * The vendor division order and interpolation-before-temperature order matter.
 * The board table has fixed 29 rows and 6 columns. */
#include <stddef.h>
#include "battery-model.h"
#include "battery-model-data.h"
#define TENTH 10
#define PERMILLAGE 1000
#define SOC_FULL 100
#define coul_core_err(...) ((void)0)
#define coul_core_info(...) ((void)0)
#define clamp_val(v, lo, hi) ((v)<(lo)?(lo):((v)>(hi)?(hi):(v)))
static int coul_is_between(int left, int right, int value)
{
	if ((left >= right) && (left >= value) && (value >= right))
		return 1;
	if ((left <= right) && (left <= value) && (value <= right))
		return 1;

	return 0;
}

static int coul_linear_interpolate(int y0, int x0, int y1, int x1, int x)
{
	if ((y0 == y1) || (x == x0))
		return y0;
	if ((x1 == x0) || (x == x1))
		return y1;

	return y0 + ((y1 - y0) * (x - x0) / (x1 - x0));
}

static int calc_pc_by_ocv_not_exceed_bound(
	const struct bky_battery_model *lut, int batt_temp, int ocv, int j, int rows)
{
	int i, pcj, pcj_minus_one, pc;

	pcj_minus_one = 0;
	pcj = 0;
	for (i = 0; i < rows - 1; i++) {
		if ((pcj == 0) &&
			coul_is_between(lut->ocv_mv[i][j], lut->ocv_mv[i + 1][j], ocv))
			pcj = coul_linear_interpolate(
				lut->percent[i] * PERMILLAGE, lut->ocv_mv[i][j],
				lut->percent[(int)(i + 1)] * PERMILLAGE,
				lut->ocv_mv[i + 1][j], ocv);

		if ((pcj_minus_one == 0) &&
			coul_is_between(lut->ocv_mv[i][j - 1], lut->ocv_mv[i + 1][j - 1], ocv))
			pcj_minus_one = coul_linear_interpolate(
				lut->percent[i] * PERMILLAGE, lut->ocv_mv[i][j - 1],
				lut->percent[(int)(i + 1)] * PERMILLAGE,
				lut->ocv_mv[i + 1][j - 1], ocv);

		if (pcj && pcj_minus_one) {
			pc = coul_linear_interpolate(pcj_minus_one, lut->temperatures_c[j - 1],
				pcj, lut->temperatures_c[j], batt_temp);
			return pc;
		}
	}

	if (pcj)
		return pcj;

	if (pcj_minus_one)
		return pcj_minus_one;

	coul_core_err("%d ocv wasn't found for temp %d in the LUT returning 100%%\n",
		ocv, batt_temp);
	return PERMILLAGE * SOC_FULL;
}

static int calc_pc_between_temps(const struct bky_battery_model *lut,
	int batt_temp, int ocv, int j)
{
	int pcj, pcj_minus_one, pc, rows;

	rows = 29;
	pcj_minus_one = 0;
	pcj = 0;
	if (ocv >= lut->ocv_mv[0][j]) {
		pcj = coul_linear_interpolate(lut->percent[0] * PERMILLAGE,
			lut->ocv_mv[0][j], lut->percent[1] * PERMILLAGE,
			lut->ocv_mv[1][j], ocv);
		pcj_minus_one = coul_linear_interpolate(lut->percent[0] * PERMILLAGE,
			lut->ocv_mv[0][j - 1], lut->percent[1] * PERMILLAGE,
			lut->ocv_mv[1][j - 1], ocv);
		if (pcj && pcj_minus_one) {
			pc = coul_linear_interpolate(pcj_minus_one, lut->temperatures_c[j - 1],
				pcj, lut->temperatures_c[j], batt_temp);
			return pc;
		}
		if (pcj)
			return pcj;

		if (pcj_minus_one)
			return pcj_minus_one;
	}

	if (ocv <= lut->ocv_mv[rows - 1][j - 1])
		return lut->percent[rows - 1] * PERMILLAGE;

	return calc_pc_by_ocv_not_exceed_bound(lut, batt_temp, ocv, j, rows);
}

static int calc_pc_by_ocv(const struct bky_battery_model *lut, int ocv,
	int i, int j)
{
	int pc;

	if ((ocv == lut->ocv_mv[i][j]) || (i == 0))
		return lut->percent[i] * PERMILLAGE;
	pc = coul_linear_interpolate(lut->percent[i] * PERMILLAGE, lut->ocv_mv[i][j],
		lut->percent[i - 1] * PERMILLAGE, lut->ocv_mv[i - 1][j], ocv);
	return pc;
}

static int coul_coul_interpolate_pc_high_precision(const struct bky_battery_model *lut,
	int batt_temp, int ocv)
{
	int i, j, pc, rows;

	/* batt_temp is in tenths of degC - convert it to degC for lookups */
	batt_temp = batt_temp / TENTH;
	if (lut == NULL) {
		coul_core_info("NULL point in [%s]\n", __func__);
		return PERMILLAGE * SOC_FULL;
	}
	if ((29 < 1) || (6 < 1)) {
		coul_core_info("rows:%d, cols:%d are small in [%s]\n",
			29, 6, __func__);
		return PERMILLAGE * SOC_FULL;
	}

	rows = 29;
	batt_temp = clamp_val(batt_temp, lut->temperatures_c[0], lut->temperatures_c[6 - 1]);
	for (j = 0; j < 6; j++) {
		if (batt_temp <= lut->temperatures_c[j])
			break;
	}
	if ((batt_temp == lut->temperatures_c[j]) || (j == 0)) {
		/* found an exact match for temp in the table */
		if (ocv >= lut->ocv_mv[0][j]) {
			pc = coul_linear_interpolate(lut->percent[1] * PERMILLAGE,
				lut->ocv_mv[1][j], lut->percent[0] * PERMILLAGE,
				lut->ocv_mv[0][j], ocv);
			return pc;
		}

		if (ocv <= lut->ocv_mv[rows - 1][j])
			return lut->percent[rows - 1] * PERMILLAGE;
		for (i = 0; i < rows; i++) {
			if (ocv >= lut->ocv_mv[i][j])
				return calc_pc_by_ocv(lut, ocv, i, j);
		}
	}

	/* batt_temp is within temperature for column j-1 and j */
	return calc_pc_between_temps(lut, batt_temp, ocv, j);
}


static const struct bky_battery_model *Model(unsigned model)
{
    return model == 0 ? &BkyBatteryModel0 : model == 1 ? &BkyBatteryModel1 : NULL;
}
int bky_battery_ocv_permille(unsigned model, int temperature, int ocv)
{
    const struct bky_battery_model *m = Model(model);
    int pc;
    if (!m || temperature < -400 || temperature > 850 || ocv < 2500 || ocv > 4700)
        return -1;
    pc = coul_coul_interpolate_pc_high_precision(m, temperature, ocv) / 100;
    return pc < 0 ? 0 : pc > 1000 ? 1000 : pc;
}
static int Interpolate(const int *x, const int *y, unsigned count, int v)
{
    unsigned i;
    if (v <= x[0]) return y[0];
    for (i = 1; i < count; ++i)
        if (v <= x[i]) return coul_linear_interpolate(y[i-1], x[i-1], y[i], x[i], v);
    return y[count-1];
}
int bky_battery_fcc_mah(unsigned model, int temperature, int cycles)
{
    const struct bky_battery_model *m = Model(model);
    int fcc, factor;
    if (!m || temperature < -400 || temperature > 850 || cycles < 0 || cycles > 10000)
        return -1;
    fcc = Interpolate(m->temperatures_c, m->fcc_mah, 6, temperature / 10);
    factor = Interpolate(m->cycle_x, m->cycle_y, 11, cycles);
    return fcc * factor / 100;
}
int bky_battery_estimate(const struct bky_gauge_snapshot *s,
    const struct bky_gauge_calibration *cal, unsigned model, int cycles,
    struct bky_battery_estimate *output)
{
    struct bky_battery_estimate e = {0};
    struct bky_gauge_electrical electrical;
    int pc, full, ocv;
    int64_t remaining;
    if (!s || !output || s->version != 0x36 || s->saved_ocv16 == 0xabcd ||
        !bky_hi6421v900_decode(s->voltage24, s->current24, cal, &electrical) ||
        !bky_hi6421v900_ocv_uv(s->saved_ocv16, cal, &ocv) ||
        !bky_hi6421v900_counter_uah(&s->counters, cal, &e.net_discharge_uah)) return 0;
    if (electrical.voltage_uv < 2500000 || electrical.voltage_uv > 4700000 ||
        electrical.current_ua < -20000000 || electrical.current_ua > 20000000 ||
        ocv < 2800000 || ocv > 4600000) return 0;
    pc = bky_battery_ocv_permille(model, s->saved_ocv_temperature, ocv / 1000);
    full = bky_battery_fcc_mah(model, s->saved_ocv_temperature, cycles);
    if (pc < 0 || full < 1000 || full > 20000) return 0;
    /* Original calc_rm_chg_uah: (fcc_uah/1000)*pc, then subtract CC.
     * Reference temperature is used until live NTC acquisition is supported.
     * Do not interpret a missing reference or huge counter as an empty pack. */
    remaining = (int64_t)full * pc - e.net_discharge_uah;
    e.full_uah = (uint32_t)full * 1000;
    if (remaining < -(int64_t)e.full_uah / 20 ||
        remaining > (int64_t)e.full_uah * 105 / 100) return 0;
    e.remaining_uah = remaining < 0 ? 0 : remaining > e.full_uah ? e.full_uah : (uint32_t)remaining;
    e.permille = (uint32_t)(((uint64_t)e.remaining_uah * 1000 + e.full_uah / 2) / e.full_uah);
    e.voltage_uv = electrical.voltage_uv;
    e.native_current_ua = electrical.current_ua;
    e.reference_temperature_deci_c = s->saved_ocv_temperature;
    e.external_power = (uint8_t)((s->status0 >> 1) & 1);
    *output = e;
    return 1;
}
