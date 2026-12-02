// SPDX-License-Identifier: BSD-2-Clause-Patent
// Call before platform initialization, with x4 pointing at 112 owned bytes.
// No stack, MMIO, SMC/HVC, or counter reads. x0..x3 and x30 are preserved.
// Clobbers x5/x6. Caller must enter at non-secure EL1 or EL2 with IRQs masked.
// This records evidence; it does not establish a memory or boot contract.
.text
.balign 4
.global BkyCaptureEntry
.type BkyCaptureEntry, %function
BkyCaptureEntry:
  str xzr, [x4]
  stp x0, x1, [x4, #16]
  stp x2, x3, [x4, #32]
  adr x5, BkyCaptureEntry
  str x5, [x4, #48]
  mrs x5, CurrentEL
  str x5, [x4, #56]
  mrs x6, mpidr_el1
  str x6, [x4, #64]
  mrs x6, daif
  str x6, [x4, #72]
  cmp x5, #4
  b.eq 1f
  cmp x5, #8
  b.ne 3f
  mrs x6, sctlr_el2
  b 2f
1:
  mrs x6, sctlr_el1
2:
  str x6, [x4, #80]
  mrs x6, cntfrq_el0
  str x6, [x4, #88]
  mrs x6, id_aa64mmfr0_el1
  str x6, [x4, #96]
  mov x6, #1
  str x6, [x4, #104]
  mov x6, #112
  str x6, [x4, #8]
  // Publish magic last; little-endian bytes are BKYENTRY.
  movz x6, #0x4b42
  movk x6, #0x4559, lsl #16
  movk x6, #0x544e, lsl #32
  movk x6, #0x5952, lsl #48
  dmb sy
  str x6, [x4]
  ret
3:
  // Unsupported exception level: leave an explicitly invalid record.
  str xzr, [x4]
  ret
.size BkyCaptureEntry, .-BkyCaptureEntry
