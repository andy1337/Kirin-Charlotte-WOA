# BKY touch bring-up

The current source is v164 **experimental multi-contact0.0.2.2**:
`touch-tracker.c` assigns stable IDs to up to ten separated matrix components;
`touch-report.h` defines a 64-byte parallel report, per-finger liftoff, and scan
time. The polling request is 20ms; this does not establish a 50Hz hardware rate.
Version0.0.2.0 was installed through native servicing PE/DISM, and the user
confirmed real multi-finger operation, with broken-up dragging remaining.
Version0.0.2.1 added time-aware tracking and an8ms high-resolution timer;
the user rejected it because dragging remained broken and idle phantom touches
appeared. Do not describe that version as a successful continuity fix.
Version0.0.2.2 restores the original20ms/default timer, retains precise monotonic
timestamps and the tracker changes, and records the latest32 raw frames in a
bounded RAM ring for read-only KD inspection. Actual gesture acceptance is
pending. The continuity tracker passes923178 ASan/UBSan checks; real single-finger
fixtures and synthetic multi-contact decoder regressions also pass. These tests
did not detect the0.0.2.1 idle problem and do not establish real gesture quality.
Nearby fingers can merge in the observed matrix;
pen, robust palm rejection and independent full-panel calibration are absent.
See [current platform work](../../handoff/PLATFORM-v164.md) for evidence and next
steps. The single-finger history below describes the installed baseline.

The previously deployed code includes an **experimental single-finger matrix detector**, a
bounded portable SPI FIFO pump, and a new KMDF/VHF Windows source driver.
The driver defaults to diagnostics only; native Windows SPI acquisition has
been verified. The user physically confirmed v67 single-contact Windows touch
works perfectly;101down/100up events and85500frames/errors0 were saved.
Multitouch and pen remain unsupported.

BYDJ28000 now receives real Windows window input with the unchanged source
driver: v70 logged36 pointer-down/36 pointer-up messages,550 raw HID reports
and36 promoted clicks. Keep BYDJ's complete inbox hidvhf/MsHidKmdf binding.
The fallback installer described below is for the stripped official PE;
forcing it on BYDJ rebuilds the already-functional subtree and loses the RIM
attachment. `tools/prepare-bky-bydj-media.py` now retains native binding.
The user has physically confirmed v70 desktop touch operation is normal
(“触摸操作正常”). This verifies single-contact UI operation; multitouch,
pen, full-panel calibration and suspend remain unvalidated.

UEFI v58 has read a real 5103-byte frame directly from the tablet's SPI3 in
23.247ms, with CRC32 `a07bae69`, restored controls and a released hardware lock.
The binary at `artifacts/touch/uefi-v58-frame.bin` decodes as idle, matrix noise
-105..151. This verifies direct SPI transport and an idle frame, not touch
coordinates, sustained acquisition, Windows PnP or VHF delivery.

`bky-touch.c` is a board-specific polling driver, not a generic SPB/GPIO port.
It matches v59's `ACPI\\BKY0002`, maps exactly seven supplied resources, inherits
power/reset/pinmux/source clocks, and preserves controller controls/CS per read.
v62 reached DeviceNodeStarted and read at least1000 valid full frames with no
logged transfer errors. The default build logs raw frame headers and decoder status. The explicit
`--experimental-input` build adds inferred one-contact VHF reports; it must not
be described as calibrated multitouch or pen support. For the current target
result read `handoff/STATE.json` and `docs/WINPE-TOUCH-BRINGUP.md`.

Build a new diagnostic SYS without device access:

```sh
python3 tools/build-bky-touch-log.py
python3 tools/build-bky-vhf-bind.py
python3 tools/build-bky-touch.py --output NEW_BUILD_DIR
python3 tools/prepare-bky-touch-media.py --driver-build NEW_BUILD_DIR --output NEW_MEDIA_DIR
```

The toolchain uses the locally provided Microsoft SDK/WDK and KMDF1.33 libraries.
Media staging adds a separately signed development driver and official ARM64
catalog tools to RAM WinPE; it preserves the Microsoft baseline BCD and files.
It does not flash anything. The initial native PnP/KMDF/VHF source load and
sustained SPI frame test passed in v62. The source driver is a relocatable
kernel DLL (`/dll /driver`), not a user executable; the builder checks this.

The official Setup PE's hidvhf.inf cannot resolve its missing MsHidKmdf.inf
DriverStore dependency. Our source therefore publishes the private
`BKY\\NB1_TOUCH_VHF` identity. The separately signed `BkyVhf.inf` associates
only that identity with the existing Microsoft-signed mshidkmdf.sys, without
replacing a Microsoft INF or binary. VHF also supplies its generic identity
first, and Windows initially selects the incomplete inbox package by rank.
`BkyVhfBind.exe` uses the documented exact-HWID installer with INSTALLFLAG_FORCE
to select our signed package; this retains normal signature checks. Its native
result and actual HID collection startup must be checked before testing touch.
v67 has verified helper success0, source/function/collection DeviceNodeStarted,
and the actual loaded Microsoft HID pair. The user subsequently confirmed v67
touch works perfectly; DeviceNodeStarted alone would not prove that result.

`nb1-experimental.c` has no OS, allocation or floating point dependencies and
compiles to ARM64 Windows COFF. The caller supplies the workspace (about 12 KiB;
do not allocate it on a Windows kernel stack). It examines exactly 5103-byte
frames of the observed W417B12700 matrix-producing types. The inferred sensor
matrix starts at byte 6: 40 rows of 60 little-endian samples, centered on 32768.
An eight-neighbor threshold detector produces one candidate centroid; multiple
components and overly broad areas are reported as ambiguous. No contact IDs,
pen, calibration, hysteresis or palm rejection are implemented.

The current private fixture has 878 raw frames and 27 accepted factory contact
reports, covering two small touch areas. Associations use the nearest earlier
raw arrival, not a recovered firmware frame ID. Twenty-four of 25 single-contact
samples yield a candidate (mean error 19.39 pixels; maximum 28.66); both release
samples yield no contact. The weak final contact is missed. These samples do
not establish full-panel calibration or robust touch support; input remains an
explicit experiment, gated behind native transport and HID startup verification.

Build and score from the workspace root:

```sh
gcc -O2 -Wall -Wextra -Werror -shared -fPIC drivers/bky-touch/nb1-experimental.c -o artifacts/touch-toolchain/nb1-experimental/nb1-experimental.so
clang --target=aarch64-pc-windows-msvc -ffreestanding -fno-stack-protector -O2 -Wall -Wextra -Werror -c drivers/bky-touch/nb1-experimental.c -o artifacts/touch-toolchain/nb1-experimental/nb1-experimental-arm64.obj
python3 tools/score-bky-nb1-experimental.py artifacts/touch/bky-touch-fast-20261109-c artifacts/touch/bky-touch-fast-20261109-c-analysis/reports.jsonl --library artifacts/touch-toolchain/nb1-experimental/nb1-experimental.so --output NEW_SCORE.json
```

The next hardware task is to obtain Windows-side SPI3 samples with clocks,
pinmux, CS, reset and hardware-lock ownership defined. A read-only KD physical
read of SPI3 at `0xfb21f000` returned `bad physical address`; this is a limitation
of that read attempt and does **not** establish that SPI or its clock is broken.
A mapped controller driver or firmware diagnostic is required. The inspected
official PE includes `vhf.sys`, `hidclass.sys`, `hidparse.sys`, `SpbCx.sys` and
`msgpioclx.sys`; it lacks the Kirin controller/function drivers.

The common THP node requests 12 MHz, but the selected `novatech` child overrides
the maximum to **21 MHz**, with 1000 ns CS-high and 200 ns CS-low delays.
`touch_driver_init()` parses that child. The actual controller divisor and wire
frequency have not been measured; do not treat the common 12 MHz setting as the
runtime value.

The report ABI decoder and ptrace collector are in `tools/analyze-bky-thp-capture.py`
and `tools/bky-thp-trace.c`. The collector observes the existing daemon's ioctls;
it never issues controller ioctls or writes tracee memory. It briefly stops
threads and can affect timing. Its blocking wait avoids a previous millisecond
poll delay; signal/timeout cleanup detaches without killing the daemon. Output
is restricted to a fresh RAM directory, bounded duration/frame count/bytes.

For Windows HID requirements see Microsoft's [touchscreen collections](https://learn.microsoft.com/en-us/windows-hardware/design/component-guidelines/touchscreen-required-hid-top-level-collections)
and [Virtual HID Framework](https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/virtual-hid-framework--vhf-).
