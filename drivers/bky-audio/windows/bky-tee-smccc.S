/* SPDX-License-Identifier: GPL-2.0-only */
/* Dormant AArch64 SMCCC register thunk. NEVER called by diagnostic DriverEntry,
 * PnP/D0 or a user IOCTL. This is only a mechanism, not permission to call EL3.
 * Windows platform owner must validate NS EL1/EL2 conduit, hypervisor policy,
 * endpoint identity and existing secure-world ownership before binding it.
 * Keep x18 untouched (Windows platform register). x19/x20 preserve pointers
 * across a conforming SMCCC call; save them and LR with Windows unwind info.
 * request/response are eight uint32 words for the active vendor FF-A32 ABI. */
.text
.p2align 2
.globl BkyTeeSmccc32Thunk
.def BkyTeeSmccc32Thunk;
.scl 2;
.type 32;
.endef
.seh_proc BkyTeeSmccc32Thunk
BkyTeeSmccc32Thunk:
    stp x19, x20, [sp, #-32]!
    .seh_save_regp_x x19, 32
    str x30, [sp, #16]
    .seh_save_reg x30, 16
    .seh_endprologue
    mov x19, x0
    mov x20, x1
    ldp w0, w1, [x19, #0]
    ldp w2, w3, [x19, #8]
    ldp w4, w5, [x19, #16]
    ldp w6, w7, [x19, #24]
    smc #0
    stp w0, w1, [x20, #0]
    stp w2, w3, [x20, #8]
    stp w4, w5, [x20, #16]
    stp w6, w7, [x20, #24]
    .seh_startepilogue
    ldr x30, [sp, #16]
    .seh_save_reg x30, 16
    ldp x19, x20, [sp], #32
    .seh_save_regp_x x19, 32
    .seh_endepilogue
    ret
.seh_endproc
