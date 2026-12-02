# BKY battery work

The real HI6421V900 gauge is reachable through SPMI channel2, **SID9**.
`pmic@0` is a node name, not SID0. v164-r3/r4 firmware successfully read
model0x36, voltage24 at0x403a and current24 at0x4037. Native Linux recovery
reported65%, roughly4.00V and27°C on the earlier reference capture.

`hi6421v900-codec.c` ports the vendor V900 electrical and integrated-counter conversion into
portable integer code with explicit calibration and resistance. It preserves
native division/offset/sign order and rejects invalid or unbounded parameters.
It does not read hardware or select assumed calibration. The test extracts
the actual vendor conversion functions and compares both implementations.
The counter path preserves the native 40-bit arithmetic, division order and
charge/discharge timer correction. It reports net discharged microamp-hours;
it does not equate that value with remaining capacity. The tests compare
20,005 electrical and 20,000 counter/calibration cases against native code.
The saved OCV scalar conversion also matches the native implementation for all
65,536 register encodings, including the separate bit15 flag. A successful
conversion does not establish that the saved OCV is recent or valid for SOC.

`hi6421v900-snapshot.c` provides a fixed-list telemetry reader through a
serialized, bounded byte-read adapter. It checks all upper bytes around a
low-byte read, including middle-byte carries, and rejects an OCV reference
change across acquisition. It never resets a counter or writes a PMIC
register. Failure leaves the caller's output untouched. Transaction failures,
changing counters, OCV changes and retry bounds have host coverage. The actual
hardware adapter is installed and verified as part of battery001 below.

The **v165 battery001 Windows miniclass is installed and hardware-validated**.
The user confirmed the battery icon and percentage. Native Windows API and
battery IOCTL samples report44%, real voltage/current and changing capacity;
the sampled PC-USB connection is online but net discharging. Positive charging
and unplug/replug transitions remain untested. Evidence:
`artifacts/platform-v165/battery-native-api-result.json`.
`bky-battery.c` binds only ACPI BKY0007, maps the declared
SPMI resource, serializes coherent snapshots and publishes standard BatteryClass
status with five-second notifications. `hi6421v900-spmi.c` restricts the bus to
SID9/channel2 and a fixed telemetry allowlist; its only controller write starts
a read. A timed-out controller is latched unavailable. D0 exit stops and drains
polling before resource removal. Unsupported IOCTLs complete immediately.

`battery-model.c` ports the original OCV interpolation and coulomb baseline.
`tools/extract-bky-battery-model.py` extracts both native10000mAh tables from the
captured DTB, with its SHA256 checked. BCYCAE matches native28C FCC9994mAh, while
the alternate BITCDE table gives9979mAh. This is model-selection evidence, not a
pack-SN read. Native4019mV OCV predicts remaining capacity within about3mAh of
the two recorded native OCV/CC/FCC baselines. The old saved SOC byte is unused.

SOC is an **estimate**: live NTC temperature, native UUC/smoothing and dynamic
learned FCC are not implemented. FCC currently uses the saved OCV reference
temperature; the driver never presents it as current battery temperature.
Invalid references/counters give unknown capacity. Capacity/rate are explicitly
relative uAh/uA; no assumed nominal voltage creates fictional mWh figures.
External power follows the documented VBUS bit; charging/discharging follows
measured current with a20mA idle band. USB presence alone never means charging.
There is **no charging controller or new thermal policy**.
Do not modify charger voltage/current limits or disable its watchdog to make
an icon appear. Retain the source battery model and thermal constraints.

Board design resistance is1000microohms. The actual native NV handoff was read
at physical0x10940000 during early servicing PE: voltage gain1000000/offset0,
current gain971732/offset0. The learned FCC tables and Qmax fields were zero;
do not invent learned values. The NV page is unavailable to late installed
Windows KD and must not be repeatedly probed there. Native signed current must
be mapped to Windows semantics only after
actual charging/discharging comparisons.

## Candidate 0.0.2.0: remaining runtime and health provenance

`battery-runtime.c` estimates remaining runtime from a thirty-second integrated
net discharge window, then smooths subsequent windows. It uses real uAh/uA
measurements and 64-bit arithmetic. A failed sample, idle/charging current,
external-power transition, excessive sampling gap or D0 entry resets history.
The default estimate remains unknown until a valid window is available and
expires if sampling stops. `BatteryEstimatedTime` also supports an explicit
negative AtRate in the same relative units per hour. A positive or unknown
rate returns unknown. This is projected runtime under observed load, not a
guaranteed shutdown deadline or chemical lifetime measurement.

The extended native observer records `GetSystemPowerStatus.BatteryLifeTime`,
direct BatteryClass estimated time (including a specified500mA relative rate),
cycle count and optional temperature. It writes a bounded per-user report at
`%LOCALAPPDATA%\BKYBattery\BatteryStatus.txt`; the last of24samples remains after
it exits. The report explicitly identifies modeled full capacity and unknown
measured health/calendar life. It makes no device or power-state changes.

**Health limitation:** the audited native NV `real_fcc[]` table is empty and
Qmax learning data are zero. Native `coul_nv.c:get_fcc_temp_info()` explicitly
rejects an empty learned table. The native model FCC divided by design capacity
is a model-reference ratio, not a measured wear percentage. CycleCount0 is
returned as unsupported because Windows does not yet persistently accumulate
cycles; the separately recorded native baseline of0 must not be described as a
live counter. No reliable remaining years or future cycle count are available.
Actual health requires valid capacity learning and a validated charge/discharge
observation; do not substitute a presumed100% reading.

Candidate002 has host ASan/UBSan coverage for a known integrated load, explicit
rate, overflow bounds, stale data, power transitions and counter resets. Its
ARM64 driver, signature, maintenance WIM and unchanged kernel/BCD/UFS/touch
checks pass. Hardware installation/verification is still pending eRecovery.
