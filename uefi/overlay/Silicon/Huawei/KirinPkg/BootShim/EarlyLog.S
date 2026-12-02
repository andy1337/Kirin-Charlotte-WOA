// SPDX-License-Identifier: BSD-2-Clause-Patent
// Stackless, bounded append before FD copy. Preserve x0..x4 and x18..x30.
// Conservative subset: skip wrapped/overlapping streams rather than move or
// reset loader-owned data. No allocation, MMU, USB, SMC or storage access.
#ifndef EARLY_LOG_BASE
#define EARLY_LOG_BASE 0x10900000
#endif
#define EARLY_LOG_SIZE 0x40000
.balign 4
BkyShimEarlyLog:
  MOV64IMM x5, EARLY_LOG_BASE
  ldr w6, [x5]
  movz w7, #0x5a5a
  movk w7, #0x5a5a, lsl #16
  cmp w6, w7
  b.eq .Learly_magic_ok
  movz w7, #0x4244
  movk w7, #0x4347, lsl #16
  cmp w6, w7
  b.ne .Learly_return
.Learly_magic_ok:
  ldp w6, w7, [x5, #4]  // previous start/end
  ldp w8, w9, [x5, #12] // current start/end
  mov w10, #EARLY_LOG_SIZE
  cmp w6, #20
  b.lo .Learly_return
  cmp w7, w6
  b.lo .Learly_return
  cmp w7, w10
  b.hs .Learly_return
  cmp w8, #20
  b.lo .Learly_return
  cmp w9, w8
  b.lo .Learly_return
  cmp w9, w10
  b.hs .Learly_return
  sub w10, w10, #1 // retain final sentinel
  cmp w6, w7
  b.eq .Learly_space // empty previous stream
  cmp w8, w9
  b.eq .Learly_check_end // empty current stream
  cmp w8, w7
  b.hs .Learly_check_end
  cmp w6, w9
  b.lo .Learly_return // overlap
.Learly_check_end:
  cmp w9, w7
  b.hs .Learly_space // append after previous stream
  cmp w9, w6
  b.hi .Learly_return // append pointer inside previous stream
  mov w10, w6 // stop before previous stream
.Learly_space:
  adr x11, .Learly_message
  mov w12, #(.Learly_message_end - .Learly_message)
  sub w13, w10, w9
  cmp w13, w12
  b.lo .Learly_return // publish entire marker or nothing
  add x14, x5, x9
  mov x15, x14
.Learly_copy:
  ldrb w16, [x11], #1
  strb w16, [x15], #1
  subs w12, w12, #1
  b.ne .Learly_copy
  // Same 64-byte maintenance granule as the existing FD-copy shim.
  bic x14, x14, #63
.Learly_clean:
  dc cvac, x14
  add x14, x14, #64
  cmp x14, x15
  b.lo .Learly_clean
  dsb sy
  sub x15, x15, x5
  str w15, [x5, #16]
  dc cvac, x5
  dsb sy
.Learly_return:
  ret
.Learly_message:
  .ascii "\nBKY SHIM: pre-FD [diag-v9]\n"
.Learly_message_end:
.balign 4
