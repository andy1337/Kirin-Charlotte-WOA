# BKY HUFS Windows bring-up

## v79: protected normal Windows writes verified

The `--partition-policy` build now passes normal Windows `WriteFile`, real
SYNCHRONIZE CACHE, full-block readback and restoration of the original block.
Its identity is `HISI PUBLIC-TEST-ONLY SCSI Disk Device`; the native serial
is provided separately in VPD80. Evidence and limits are recorded in
`artifacts/session3/ufs-protected-v79/result.json` and
`docs/WINDOWS-UFS-PARTITION-POLICY.md`.

UEFI reads `\\EFI\\BKY\\UfsPolicy.bin` before Windows and publishes a frozen
BKPT ACPI table. The miniport requires this table and copies it into private
memory. It serves GPT reads from that snapshot and rejects all GPT writes.
Only explicitly listed partition GUIDs and exact bounds are writable;
the tested configuration lists super alone. All other partitions have the
GPT read-only attribute and a separate driver write guard. Current behavior
is limited to one 4096-byte request at a time; system-disk installation,
power management and stress validation remain unfinished.

The sections below describe the earlier diagnostic and read-only modes.

`BkyUfs.sys` is a board-specific ARM64 Storport diagnostic miniport for
`ACPI\BKY0003`. It is not a working Windows system-disk driver yet.

The first implementation maps only the actual `FA500000/80000` host bank.
ACPI `_STA` reads the inherited SYSCTRL clock/reset bits before exposing the
device; it does not change them or duplicate the touch driver's assigned
SYSCTRL resource. `_CCA=0` does not assert hardware DMA coherence. No interrupt
is claimed in this polling prototype.

Default builds only snapshot the controller. Explicit `--read-probe` builds
also allocate 12 KiB of physically contiguous, noncached Windows-owned memory
inside the previously tested `D0200000..D41FFFFF` DMA window. The controller
must have the exact known CAP/version, HCE/link ready, interrupts disabled,
empty transfer/task/core queues, and the original loader list stopped by
UEFI ExitBootServices. If any ownership condition differs, no request is sent.

The bounded PASSIVE_LEVEL probe sends NOP, LUN3 READ CAPACITY(16), then one
4 KiB READ(10) of GPT LBA1. Capacity must match 125014016 blocks of4096 bytes.
The GPT block's whole-block CRC32 is compared with the original recovery
sample `80a75bc9`. Only slot0 is used; the prototype does not infer the other
slots' 32/48-byte vendor descriptor stride. Each successful operation restores
the stopped loader list. Timeouts stop further submissions and retain DMA
memory; there is no reset, doorbell clear, link operation or command retry.

Default and `--read-probe` builds return NO_DEVICE for normal SRBs. They expose
no disk/LUN and generate no media writes. The optional read-only disk build is
described below. Restart/removal, power management, interrupts,
multi-queue I/O, writable storage and boot-disk support remain future work.
This distinction prevents a diagnostic pass from being mistaken for a usable
installation target.

Storport-owned `PORT_CONFIGURATION_INFORMATION` flags for physical-address
translation, tagged queues, multiple requests per LUN, scatter/gather and
bus-master DMA are preserved as initialized; clearing the required flags makes
the real target Storport reject FindAdapter with `0xC0000182`. The v72 firmware
resource description also carries the measured shared level-high UFS GIC SPI
resource (DT interrupt 134, GSI 166), while hardware interrupt delivery remains
disabled and transactions are polled.

Build:

```sh
python3 tools/build-bky-ufs.py --read-probe --output artifacts/ufs-toolchain/NEW
python3 tools/prepare-bky-ufs-media.py --driver-build artifacts/ufs-toolchain/NEW --output artifacts/winpe/NEW
```

Builders access host files only and preserve original Windows binaries/BCD
and the v70 native touch binding. The development package uses the existing
trusted code-signing leaf, normal catalog validation and exact ACPI binding.
It requires firmware containing the new device node. See
`docs/WINDOWS-UFS-BRINGUP.md` for current live results and evidence.

v72 has passed all three probes on the tablet, with DMA at D41FD000, exact
512057409536-byte capacity and matching GPT CRC80a75bc9. The subsequent v73
`--read-only-disk` option enables a local read-only OS LUN0 presentation of
physical LUN3 only after these checks pass again. It changes neither capacity
nor GPT. The displayed INQUIRY vendor/product identify this adapter presentation,
not an invented physical manufacturer/serial/WWN. Other physical LUNs remain
hidden. Reads are limited to one 4096-byte block with a single outstanding
slot, completed via nonblocking polling in the Storport timer callback.
StorPortDeviceBusy/Ready freezes and resumes the LUN queue around each read;
standard INQUIRY does not advertise tagged-command queuing. The single-channel
half-duplex contract serializes StartIo/Timer/ResetBus. MODE
SENSE reports write-protect; any write/data-out command is rejected before
submission. Local enumeration never forwards arbitrary SCSI CDBs. DMA is
pinned for the entire boot; no removal/restart/power or install-target claim.

The corrected v76 build has passed real Windows disk API acceptance:
PhysicalDrive0, 512057409536 bytes, 4096-byte sectors, 86 GPT partitions,
ERROR_WRITE_PROTECT from the writable query, and LBA0/1/2/16/255 CRC matches
on two passes. Adapter and disk PnP nodes are Started. Evidence is
`artifacts/session3/bydj-ufs-readonly-v76/result.json`. This verifies read-only
WinPE access; writable and boot-critical storage remain unfinished. v76 also
removes SRB field access after RequestComplete; its trace/revision labels
still say 73, so identify the binary by the saved build manifest and hashes.

```sh
python3 tools/build-bky-ufs.py --read-only-disk --output artifacts/ufs-toolchain/NEW_RO
python3 tools/build-bky-ufs-check.py --output artifacts/ufs-toolchain/NEW_CHECK
```

The scratch diagnostic adds a separate, explicitly selected write test while
keeping normal disk SRBs read-only:

```sh
python3 tools/build-bky-ufs.py --scratch-write-test --output artifacts/ufs-toolchain/NEW_WRITE
python3 tools/build-bky-ufs.py --scratch-verify-only --output artifacts/ufs-toolchain/NEW_VERIFY
```

Both modes first read physical LBA4 and validate its exact saved CRC, super's
GPT name and bounds. The write mode can issue only one fixed 4096-byte
WRITE(10), to physical LUN3 LBA592896 (1GiB+16MiB into authorized super,
beyond the PE staging prefix), with a compiled diagnostic pattern. It then
sends SYNCHRONIZE CACHE(10) and reads back all4096 bytes. A second write in
the same boot is refused. The verify mode issues no media writes and checks
the existing pattern independently. Ordinary write/data-out SRBs still fail
with write protection. These commands do not implement a writable system disk.

v77 has passed the actual write, flush and complete readback, CRC0a8a2996;
independent recovery and v78 verification results are recorded separately in
the run artifacts. Packet direction values and the no-data cache-flush
command were checked against the supplied Huawei driver source. Flush and
FUA background: https://docs.kernel.org/block/writeback_cache_control.html.
