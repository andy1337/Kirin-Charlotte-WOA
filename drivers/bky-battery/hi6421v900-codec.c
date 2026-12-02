// SPDX-License-Identifier: GPL-2.0-only
// Based on Huawei's hi6xxx_coul.c electrical conversion formulae.
// Copyright (c) Huawei Technologies Co., Ltd. 2015-2020. All rights reserved.
// Portable V900 path only; no PMIC configuration or Linux dependencies.
#include "hi6421v900-codec.h"

static int64_t magnitude24(uint32_t raw)
{
    return (raw & 0x800000U) ? (0x1000000U - raw) : raw;
}

static int current_calibration_valid(const struct bky_gauge_calibration *c)
{
    return c && c->current_gain_ppm>0 && c->current_gain_ppm<=2000000 &&
        c->current_offset_ua>=-1000000 && c->current_offset_ua<=1000000 &&
        c->sense_uohm>=100 && c->sense_uohm<=100000;
}

static int voltage_calibration_valid(const struct bky_gauge_calibration *c)
{
    return c && c->voltage_gain_ppm>0 && c->voltage_gain_ppm<=2000000 &&
        c->voltage_offset_uv>=-1000000 && c->voltage_offset_uv<=1000000;
}

int bky_hi6421v900_ocv_uv(uint32_t raw,
    const struct bky_gauge_calibration *c, int32_t *out)
{
    if (!out || raw>0xffff || !voltage_calibration_valid(c)) return 0;
    int64_t value=(int64_t)(raw & 0x7fff)*13*c->voltage_gain_ppm/65536;
    *out=(int32_t)(value+c->voltage_offset_uv);
    return 1;
}

static int64_t counter_uah(uint64_t raw,
    const struct bky_gauge_calibration *c)
{
    int64_t value=(int64_t)raw*10763*10/(c->sense_uohm/100);
    value/=10000000;
    value=value*c->current_gain_ppm/1000000;
    return value/2;
}

int bky_hi6421v900_counter_uah(const struct bky_gauge_counters *raw,
    const struct bky_gauge_calibration *c, int64_t *out)
{
    int64_t incoming,outgoing;
    if (!raw || !out || !current_calibration_valid(c) ||
        raw->out40>0xffffffffffULL || raw->in40>0xffffffffffULL) return 0;
    incoming=counter_uah(raw->in40,c);
    outgoing=counter_uah(raw->out40,c);
    incoming-=(int64_t)raw->charge_seconds*c->current_offset_ua/3600;
    outgoing+=(int64_t)raw->discharge_seconds*c->current_offset_ua/3600;
    *out=outgoing-incoming;
    return 1;
}

int bky_hi6421v900_decode(uint32_t voltage24, uint32_t current24,
    const struct bky_gauge_calibration *c, struct bky_gauge_electrical *output)
{
    int64_t voltage,current;
    if (!current_calibration_valid(c) || !voltage_calibration_valid(c) || !output || voltage24>0xffffffU || current24>0xffffffU ||
        // The native implementation wraps the minimum signed24 magnitude.
        // Treat it as invalid telemetry instead of silently reporting zero.
        voltage24==0x800000U || current24==0x800000U) return 0;
    voltage=magnitude24(voltage24)*13*c->voltage_gain_ppm/16777216;
    voltage+=c->voltage_offset_uv;
    if (voltage24 & 0x800000U) voltage=-voltage;
    // Keep each integer division in native order; V900 has the V800 /2
    // scale, unlike V700. Apply offset before /2 and final sign, as native.
    current=magnitude24(current24)*130000;
    current=current*1000/c->sense_uohm;
    current=current*1000/8388608;
    current=current*c->current_gain_ppm/1000000;
    current+=c->current_offset_ua;
    current/=2;
    if (current24 & 0x800000U) current=-current;
    output->voltage_uv=(int32_t)voltage;
    output->current_ua=(int32_t)current;
    return 1;
}
