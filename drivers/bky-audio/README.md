# BKY audio port

Development components, not an installed Windows audio endpoint.

The actual running DT/config selects ASP codecless/analog-less HiFi PCM.
DA_COMBINE and SLIMbus are disabled for this board. Stock recovery detected six
model `01-02` amplifiers with register3=`0x0c74`. The original ODM
`BKY_chip_model.xml` resolves `01-02` to **TFA9874**. Do not use the alternative
TAS2562 XMLs merely because they occur in the same stock filesystem.

| Logical PA | Controller | Slave |
|---|---|---|
| 0 | FF88C000 / I2C3 | 35 |
| 1 | FF88C000 / I2C3 | 34 |
| 2 | FF88D000 / I2C4 | 35 |
| 3 | FF88D000 / I2C4 | 34 |
| 4 | FF88D000 / I2C4 | 37 |
| 5 | FF88D000 / I2C4 | 36 |

Addresses are hexadecimal. Board selection requires the actual revision,
controller, slave and logical id to match; no alternative-model fallback.

`hifi-pcm.c` implements the original PCM message ABI. In TRIGGER/SET_BUF,
the wire address is an **offset from native playback buffer0**, despite the
vendor header calling it a physical address. Its reserved memory/coherency
must be established by the platform adapter before streaming. Range-aware
encoders validate a direction-specific assignment while preserving that common
wire base, including the 32-bit end-of-range boundary.

`hifi-stream.c` adds a fail-closed render/capture stream state machine over the
native OPEN/TRIGGER/SET_BUF/PERIOD_ELAPSED/STOP/CLOSE messages. It intentionally
admits only the source-derived normal PCM profile: render device 0 at 48 kHz,
stereo, S24_LE left-aligned in 32-bit slots; capture device 0 at 48 kHz,
stereo, S16_LE. Both use two 10 ms periods. The current device-tree/config
layout resolves buffer0 to `0x2f1e4000`, with render region `0x7800` bytes and
capture region beginning at `0x2f1eb800` with `0x30c00` bytes. These are
reserved DSP addresses, not host pointers; no access is safe until the Windows
platform adapter has proven the mapping, cache/coherency and ownership.
Period callbacks are where that adapter copies ACX packets to/from the shared
region. Late, malformed, dropped or out-of-order periods fault the stream;
the state may be cleared only after the platform independently confirms DSP
quiescence.

`hifi-mailbox-ring.c/.h` models the original shared audio mailbox ring without
resetting or initializing DSP-owned memory. For the live
`CONFIG_HIFI_IPC_3660` + `CONFIG_HIFI_MEMORY_21M` source configuration, the
mailbox starts at offset `0x412c00` in the `0x2f080000` reserved HiFi region.
The vendor `mb_head` is 40 bytes (not 32); ACPU→HiFi and HiFi→ACPU headers are
at offsets 80 and 120, data starts at offset 1200, and the queues are 0x1800
bytes each. Leading and trailing guard words leave a 0x17f0-byte ring. The
code validates guards/indices and performs bounded wraparound copies. The
offset is source-derived, not read from live physical memory; the module is
only tested against synthetic memory and has no hardware IPC path yet.

`hiipcv230-notify.c/.h` models the source-derived BOY register sequence for
the dedicated audio mailbox channels: TX unlock/occupy, two-word queue
notification and RX data copy before interrupt clear/ACK. It takes I/O
callbacks from an eventual single Windows controller owner. The sequence is
tested with a synthetic register trace; no MMIO mapping, ACPI interrupt,
controller ownership or DSP-ready implementation is connected yet.

`smartpa-tables.c` is generated from all six original per-chip TFA9874 XMLs:
60 scenes, 678 nodes. The local XML CONTROL_MASK is **0x01 in every file**;
the filename/runtime logical id chooses the physical chip. It is not a global
six-PA mask. `smartpa-sequence.c` preserves native successful operation order,
read/modify/write masking, write-elision and delays. For RXORW, the node VALUE
is the **source register address**: read source, XOR MASK, write INDEX.
On I/O error this port stops the sequence; the route supervisor must recover
with mute/power policy, rather than continuing into an unmute operation.

The caller owns I2C serialization, passive execution, reset/mute/power,
verified HiFi firmware/IPC/route, and speaker protection/calibration. These
components do not execute MMIO, load DSP firmware, reset a PA, start playback
or expose an arbitrary register interface by themselves. Stock source loads
the DSP through a TEE secure-authentication path (`dsp_load_ca.c`); Windows
currently has neither that trusted loader nor ACPI-described DSP mailbox,
interrupt and shared-memory resources. Thus this repository contains a
  source-checked PCM, stream and synthetic shared-ring components, not yet an
  functional ACX driver or usable speaker/microphone endpoint. A diagnostic
  ARM64 SYS/INF and a staged BKY0009 AML now live in
  `artifacts/platform-v180/audio-windows-package-r4/`; the AML has not been
  installed in UEFI and the SYS still only validates resources. The actual
  Windows ACX RT circuits, HiIPCV230 send/IRQ acknowledgement and shared-IRQ
  demultiplexing, ACPI resource ownership, trusted DSP firmware lifecycle and
  real low-volume playback/capture test remain pending. Do not expose endpoints
  or touch the PA until those gates are implemented and verified.

When adding the ACX RT adapter, allocate its one- or two-packet buffers as
system memory with handle-bound lifetime, then copy bounded periods between
those buffers and the separate reserved DSP window. Report packet completion
through ACX only after the corresponding DSP period completes. Do not map the
DSP physical range directly as an application packet buffer. The initial two
10 ms packet profile is chosen to match the native PCM ring; timing and QPC
reporting still need implementation against the real mailbox interrupt path.

Provenance and comparison evidence:

- `artifacts/platform-v167/platform-features.json`
- `artifacts/platform-v167/stock-platform/manifest.json`
- `artifacts/platform-v167/smartpa-tables.json`
- `tests/test_bky_smartpa_port.py` compares every generated XML node and
  6,000 successful sequence traces against the actual vendor node executor.
- `tests/test_bky_platform_batch.py` compares PCM messages against the actual
  vendor wire structs and offset/bounds behavior, and runs render/capture
  period-ring, stop-confirmation, fail-closed state and synthetic mailbox-ring
  guard/wraparound tests.
- `artifacts/platform-v177/audio-source-audit/running-erecovery-live.dtb` is
  the current read-only DTB capture; its SHA256 is recorded in
  `handoff/AUDIO-DRIVER-v177.md`.

Rebuild tables with `tools/generate-bky-smartpa-tables.py`; do not edit gain or
tuning values manually. Build the shared ARM64 development library with
`tools/build-bky-platform-core.py`. Build the diagnostic Windows package with
`tools/build-bky-audio-driver.py --output <new-directory>` and cross-check it
against the captured device tree with `tools/audit-bky-audio-stage.py <build>`.
Hardware playback and recording have not yet been tested.

## RX dispatch increment (2026-11-13, staged)

The user reports installation of the resource diagnostic succeeded. Device
Started/D0 and resource logs have not yet been independently collected.

`hifi-dispatch.c/.h` connects the single shared RX ring consumer to the existing
render/capture state machines. It uses a caller-owned scratch buffer and bounded
message budget, routes by native mailcode/device/direction, forwards non-PCM
users to the controller owner, and never replays a consumed record after callback
failure. STOP confirmations are delivered only to the selected STOPPING stream.
Period messages outside RUNNING and duplicate STOP confirmations are counted and
ignored. This prevents cross-stream state corruption; it is not a late-message
or DSP generation/freshness proof. Caller must serialize all state transitions.

No hardware mapping, IRQ connection, DSP load, PA write or ACX endpoint is added.
The existing byte-wise shared index access is a MODEL-ONLY limitation: aligned
atomic 32-bit access, acquire/release semantics, cache/coherency and ownership
remain prerequisites for live use. Sequence/timestamp freshness is not enforced
by this module. Do not infer live safety from synthetic ring tests.

Staged source/patch and read-only Windows status collector are in
`artifacts/audio-dispatch-20261113-r1/`; the root-owned production source was not
overwritten. Existing installed Windows SYS/INF is unchanged.
