# Kirin bring-up work in progress

This package is an initial BKY logging component, not a bootable platform.

BkyLogRingLib uses caller-owned reserved RAM. SEC must initialize it exactly once;
later SerialPortLib instances and the CDC driver must attach to the same region.
The platform must first select and reserve a verified RAM range, map it consistently,
and serialize all calls on the boot CPU with interrupt reentry prevented. This
library has no internal locking, cache maintenance, USB callbacks or allocations.
It must not be used by secondary CPUs or at runtime without additional design.

The ring overwrites the oldest bytes rather than blocking firmware boot. Written
is a monotonic 64-bit byte counter. Writes are rejected before counter overflow.
BkyLogPeek copies a snapshot without advancing the read cursor past returned bytes;
if overwritten data is detected it moves the supplied cursor to the oldest retained
byte and returns a per-call loss count. The USB consumer should pass temporary
cursor/loss variables and commit the cursor plus returned length only after a
successful USB transfer. Failure may cause repeated bytes after reconnect; it must
never discard unsent bytes merely because a transfer was submitted.

No shared physical address has been selected and no SEC/boot platform is ready.
BkySerialPortLib and BkyCdcDxe now implement ring-backed serial output and a USB
Function IO CDC adapter. Standard/class requests, deferred EP0 status and log
transfer callbacks have host tests; actual enumeration remains unverified.
BkyFfaLib, BkyUsbRegLib and BkySpmiLib provide tested transport/register
foundations, not a completed PHY sequence. See workspace docs/USB-BRINGUP.md
and docs/USB-CLOCKS.md for evidence and remaining integration.

BkyUsbClockLib, BkyUsb2PhyLib and BkyComboPhyLib now implement the initial
captured clock and USB-only PHY sequences. They require verified ownership,
secure setup, mappings and cable orientation from the future platform. Their
host and AArch64-on-TWRP software tests use modeled MMIO, not live PHY access.
See docs/COMBO-PHY.md and docs/DEVICE-TESTS.md in the workspace.

LoggingSmoke.dsc builds AArch64 libraries and the DXE driver. Default log PCDs
are zero. The BKY_COMPILE_TRANSPORT fixture retains full transport code with
synthetic nonzero addresses solely for link validation: NEVER run that artifact
on hardware. Neither mode creates a bootable firmware FD.

From the workspace root, run tools/check-logging.sh. The tests cover ring wrap,
loss reporting, retry cursors, invalid headers and counter overflow; a pseudoterminal
test checks byte-exact host capture and output-file overwrite protection.
tools/capture-cdc.py requires an explicit tty path and does not probe other serial
devices. It will be usable on hardware only after the gadget actually enumerates.
