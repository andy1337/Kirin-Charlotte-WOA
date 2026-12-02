// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// BKY BootShim: adapter between the Huawei Android bootloader and the Mu FD.
//
// The bootloader decompresses the gzip payload stored as the boot partition's
// kernel and enters the result with x0 = device DTB pointer, MMU off, one boot
// CPU and an unknown exception level. This shim:
//   1. records the raw handoff with the stackless BkyCaptureEntry collector,
//   2. copies the Mu FD to its fixed load address with memmove semantics and
//      explicit cache maintenance (the generic BootShim blind copy is not
//      overlap-safe and never cleans its writes, which SecEntry's FD range
//      invalidate would then discard),
//   3. refuses to copy when the FD would overwrite the running shim code,
//   4. branches to the SEC entry at FD_BASE.
//
// Evidence contract (KirinPkg.dec / bky.dsc): PcdBkyEntryEvidenceBase holds
// BKY_BOOT_ENTRY at +0x000 and BKY_SHIM_STATUS at +0x800.
//
// All build constants come from the Makefile and must match the platform DSC.
// Literal pools are intentionally avoided: every constant is loaded with an
// explicit movz/movk sequence so the emitted code ends exactly at _Payload.

#ifndef FD_BASE
#define FD_BASE 0xD0000000
#endif
#ifndef FD_SIZE
#define FD_SIZE 0x200000
#endif
#ifndef EVIDENCE_BASE
#define EVIDENCE_BASE 0xD4240000
#endif

#define BKY_SHIM_STATUS_CODE_CONFLICT 3

// Load any 64-bit constant without a literal pool (4 instructions always).
.macro MOV64IMM reg, imm
  movz  \reg, #((\imm) & 0xFFFF)
  movk  \reg, #(((\imm) >> 16) & 0xFFFF), lsl #16
  movk  \reg, #(((\imm) >> 32) & 0xFFFF), lsl #32
  movk  \reg, #(((\imm) >> 48) & 0xFFFF), lsl #48
.endm

// Load the "BKYSHIM1" signature without a literal pool (little-endian
// SIGNATURE_64 ('B','K','Y','S','H','I','M','1') = 0x314D494853594B42).
.macro MOVSHIMMAGIC reg
  movz  \reg, #(0x4B42)
  movk  \reg, #(0x5359), lsl #16
  movk  \reg, #(0x4948), lsl #32
  movk  \reg, #(0x314D), lsl #48
.endm

.text
.balign 4

.global _Head
_Head:
  nop
  b     _Start

  /* ARM64 Image header replicating the original BKY kernel fields:
     text_offset = 0 and flags = 0xA are byte-identical to the stock Image
     this bootloader accepts. image_size is patched to the final file size
     by the build script. */
  .quad 0x0000000000000000          /* 0x08 text_offset */
_ImgSize:
  .quad 0x0000000000000000          /* 0x10 image_size (patched at build) */
  .quad 0x000000000000000A          /* 0x18 flags */
  .quad 0x0000000000000000          /* 0x20 */
  .quad 0x0000000000000000          /* 0x28 */
  .quad 0x0000000000000000          /* 0x30 */
  .ascii "ARM\x64"                  /* 0x38 magic */
  .long 0x00000000                  /* 0x3C res5 */

  /* The stackless handoff collector is included textually into this single
     .text section (never executed except through the bl below). Keeping one
     object guarantees _Payload lands exactly at the end of the emitted
     binary, where the build script appends the Mu FD. Linking the collector
     as a separate object would push foreign code past _Payload and shift the
     FD copy source. */
  .include "../Boot/CaptureEntry.S"

_Start:
  /* Record the raw bootloader handoff before anything is touched. The
     collector preserves x0..x3/x30 and clobbers only x5/x6/NZCV. */
  MOV64IMM  x4, EVIDENCE_BASE
  bl        BkyCaptureEntry
  msr       daifset, #0xf
  adr       x1, _Payload
  mov       x4, x1                  /* original payload address */
  adr       x12, _Head              /* load address */
  MOV64IMM  x13, EVIDENCE_BASE
  MOV64IMM  x2, FD_BASE
  MOV64IMM  x3, FD_SIZE
  add       x15, x2, x3             /* FD end */

  /* Halt when the FD destination overlaps the running shim code. */
  mov       x9, #0x1000
  add       x10, x12, x9
  cmp       x10, x2
  b.ls      _NoCodeConflict
  cmp       x12, x15
  b.hs      _NoCodeConflict
  add       x11, x13, #0x800
  MOVSHIMMAGIC x9
  str       x9, [x11]
  mov       x10, #3                 /* BKY_SHIM_STATUS_CODE_CONFLICT */
  str       x10, [x11, #8]
  str       x12, [x11, #16]
  str       x4, [x11, #24]
  dsb       sy
_ConflictWfi:
  wfi
  b         _ConflictWfi

_NoCodeConflict:
  cmp       x1, x2
  b.ne      _CopyFd
  mov       x14, #2                 /* BKY_SHIM_STATUS_IN_PLACE */
  b         _FlushFd

_CopyFd:
  /* Drop stale destination lines before overwriting them. */
  bic       x9, x2, #63
_InvalDst:
  dc        ivac, x9
  add       x9, x9, #64
  cmp       x9, x15
  b.lo      _InvalDst
  dsb       sy

  cmp       x2, x1
  b.hs      _CopyBackward

_CopyForward:
  ldp       x9, x10, [x1], #16
  stp       x9, x10, [x2], #16
  subs      x3, x3, #16
  b.ne      _CopyForward
  mov       x14, #1                 /* BKY_SHIM_STATUS_COPIED */
  b         _FlushFd

_CopyBackward:
  add       x1, x1, x3
  add       x2, x2, x3
_CopyBackwardLoop:
  sub       x1, x1, #16
  sub       x2, x2, #16
  ldp       x9, x10, [x1]
  stp       x9, x10, [x2]
  subs      x3, x3, #16
  b.ne      _CopyBackwardLoop
  mov       x14, #1                 /* BKY_SHIM_STATUS_COPIED */

_FlushFd:
  /* Clean the copied bytes to the point of coherence, then invalidate the
     instruction cache over the FD so SecEntry's invalidate cannot discard
     dirty lines and the fetched instructions match memory. */
  MOV64IMM  x2, FD_BASE
  MOV64IMM  x3, FD_SIZE
  add       x15, x2, x3
  bic       x9, x2, #63
_CleanDst:
  dc        cvac, x9
  add       x9, x9, #64
  cmp       x9, x15
  b.lo      _CleanDst
  dsb       sy
  bic       x9, x2, #63
_IcacheDst:
  ic        ivau, x9
  add       x9, x9, #64
  cmp       x9, x15
  b.lo      _IcacheDst
  dsb       sy
  isb

_Publish:
  add       x11, x13, #0x800
  MOVSHIMMAGIC x9
  str       x9, [x11]
  str       x14, [x11, #8]
  str       x12, [x11, #16]
  str       x4, [x11, #24]
  dsb       sy

  MOV64IMM  x5, FD_BASE
  br        x5

_Dead:
  b         _Dead

.balign 4
_Payload:
