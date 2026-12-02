# BKY native RGBA display-only derivative

Host-only implementation, 2026-11-09. Derived from official Microsoft KMDOD
commit d49bb7d72f3651952b2b6e4ad28d14fe2247eb69. See LICENSE (MS-PL),
UPSTREAM-MANIFEST.json and retained Microsoft notices. Local additions are also
MS-PL. No device access, KD access, DPU/register writes, firmware changes,
media integration, driver installation or target tests were performed.

## Build handoff

The complete derivative KMDOD project is in KMDOD/. With the parent's working
ARM64 SDK/WDK build environment:

    msbuild KMDOD/KMDOD.sln /p:Configuration=Debug /p:Platform=ARM64 /p:BkyNativeRgba=true

The opt-in property defines BKY_NATIVE_RGBA only for ARM64. Without it, native
conversion is disabled and upstream BGRX behavior is retained. Source include
and project filename cases were normalized to the actual upstream files for
case-sensitive cross-build hosts. No SYS compile/link is claimed here: the
parent owns SDK/WDK completion and actual device binding. INF now matches ONLY ACPI\BKY0001 on ARM64. It never matches ROOT BasicDisplay, PCI or generic graphics classes. CheckHardware validates the PDO hardware-ID MULTI_SZ. This remains an integration-test package, not a production driver.
Compile opt-in is a platform policy selection, NOT hardware identification.

## Implemented behavior

* BLT_INFO.NativeRgba is private destination metadata. Every BLT_INFO initializer
  is zero-initialized; present and SystemDisplayWrite destinations opt in via
  BkyNativeRgbaEnabled(), while Windows sources retain upstream A8R8G8B8/BGRA byte order; their alpha/reserved byte is ignored for native output.
* Actual BltBits dispatcher routes native 32-bit identity and rotated presents
  through bky_native_color.hxx. It validates both surfaces and every rectangle
  before writing; rejected batches have no partial writes. Invalid native
  sources are rejected to prevent double swaps. Existing void DDI helper
  interface logs rejected blits; it does not propagate a new NTSTATUS.
* Output bytes are R,G,B,0xFF regardless of source X. Bounds/offset arithmetic
  uses widened coordinates; pitch*height overflow is checked. Caller must map
  at least pitch*height bytes and keep source/destination distinct.
* Physical destination dimensions are carried separately from logical source
  dimensions for quarter-turn rotations. Both dirty and move destination
  rectangles continue to be copied from the full Windows source image.
* BlackOutScreen fills visible pixels 00,00,00,FF rather than zero alpha. Row
  padding is not touched. No scratch allocation or MMIO is needed.
* Native startup requires acquired POST PA 0x34380000, mode 2800x1840, pitch11200, 32bpp and computed span 20,608,000 bytes (0x013A7400). Other PAs are rejected. Acquisition status/tuple and rejection are logged with BKYDOD prefix.
  Source mode commit requires matching 2800x1840 (or swapped for quarter-turn),
  the upstream display-only A8R8G8B8 source format and identity scaling. Present requires four-byte Windows pixels.
* Source MDL mapping accounts for padded source pitch and checked size instead
  of upstream's width*height*bytes assumption.

The parent's proven framebuffer PA/ownership is acquired through the original
DxgkCbAcquirePostDisplayOwnership path, not hardcoded here. Binding, permanent
reservation, mapping/cache/coherency and scanout/power lifetime remain parent's
integration responsibilities. No invented register or DACC scene submission is
introduced. Native RGBA contract is intentionally private; no replacement of
cdd.dll, IddCx, or Windows source-format advertisement is attempted.

## Host tests

    bash drivers/bky-display/tests/run.sh

The harness compiles the actual derivative bltfuncs.cxx using a host-only WDK
ABI shim, then executes under AddressSanitizer and UndefinedBehaviorSanitizer.
The tested kernel-independent conversion is the same header called by driver
code; tests do not reimplement the converter. The independent coordinate oracle
checks all 16 source/destination rotation combinations with asymmetric pixels,
source-X=0, padded independent pitches, partial rectangles, guards and unchanged
source. Tests reject negative/out-of-range/reversed rectangles, overflowing
logical offsets, short destination pitch, non32-bit destination and native
source; they verify whole-batch rejection, opaque blackout with unchanged
padding/guards, system-display negative source offsets and legacy BGRX copying.
Host shim substitutes C++ try/catch only for compilation; it does not test
Windows SEH, MDL, IRQL or display lifecycle behavior.

## Review boundaries

The original sample's demonstration sync/async scheduling, fake progress
notifications, unsupported sleep behavior and broad INF remain; no claim is
made that these are production-ready. The CPU converter does not synchronize
with vblank and can tear, as a direct inherited framebuffer path can. Early
bootmgr/winload rendering precedes this driver's ownership and is unaffected.
Review actual ARM64 compile diagnostics and present/lifecycle contracts before
integration. Host buffer tests establish pixel packing/addressing, not a
functional installed display driver.

## Preload review fixes

StartDevice accepts only a trusted OS TranslatedResourceList with Count==1,
PartialResourceList.Count==1 and the unique descriptor of CmResourceTypeMemory.
That descriptor must cover [0x34380000,0x35727400). Pointer/range arithmetic
is checked, and structure access is SEH-guarded. There is no resource length
API: sizeof(CM_RESOURCE_LIST) describes the fixed structure under this contract,
not proof of arbitrary external buffer length. Missing, multiple or other-type
resources fail closed before ownership acquisition. No IoGetDeviceProperty
query is used to invent a translated-list length. The general byte-bounded
parser remains available for offline tests and is invoked only after the
production single-record contract has passed.

First native test now enumerates ONLY 2800x1840/stride11200; source-mode checks,
commit and path validation require identity scaling/rotation. Rotation capability
is disabled and unpinned support masks expose identity only. The old sample mode
loop is unreachable when BKY_NATIVE_RGBA is enabled. Shared rotated conversion
code remains tested but is not advertised for this test. Resource parser tests
run with ASan/UBSan alongside color tests; their host struct shim exercises
parser logic, not a substitute for a full WDK ABI compile.

## Final corrected build verification

The corrected single-resource contract source compiled all seven actual KMDOD
translation units and linked successfully with parent-staged SDK/WDK headers
and ARM64 libraries, using clang-cl/lld-link and BKY_NATIVE_RGBA=1.
Artifact: build-final-review/bky-display.sys; source hashes, SYS SHA256,
commands and per-unit/link logs are retained in that directory. This supersedes
earlier notes that no full SYS had been built. It is unsigned and uninstalled;
parent owns packaging/signing/ACPI/firmware integration. No further source
expansion is planned for this handoff.
