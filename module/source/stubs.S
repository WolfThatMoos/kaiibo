// SPDX-License-Identifier: GPL-2.0-only
// One stub per hooked function. A stub saves every register that can carry an
// argument, reports the call, and then either
//  - branches to the real function with the registers and stack exactly as the
//    game set them (functions whose signature is unknown),
//  - calls it, reports its result, and returns that result untouched (known
//    functions, which take at most eight integer arguments and no stack ones), or
//  - returns the answer that npHookEnter gave, without calling it.
#ifdef __APPLE__
#define SYM(x) _##x
#define HIDE(x) .private_extern SYM(x)
#else
#define SYM(x) x
#define HIDE(x) .hidden SYM(x)
#endif

#define FRAME 0x100

    .text
    .align 4
    .globl SYM(npStubs)
    HIDE(npStubs)
SYM(npStubs):
    .set index, 0
    .rept 64
    hint #34            // bti c
    movz w17, #index
    b npStubCommon
    nop
    .set index, index + 1
    .endr

    .align 4
npStubCommon:
    sub sp, sp, #FRAME
    stp x29, x30, [sp, #0x00]
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x8, x17, [sp, #0x50]
    stp q0, q1, [sp, #0x60]
    stp q2, q3, [sp, #0x80]
    stp q4, q5, [sp, #0xa0]
    stp q6, q7, [sp, #0xc0]

    // u64 npHookEnter(u32 index, const u64* args, NpOutcome* out)
    mov w0, w17
    add x1, sp, #0x10
    add x2, sp, #0xe0
    bl SYM(npHookEnter)
    mov x16, x0

    ldr w9, [sp, #0xe0]         // NpOutcome::mode
    cmp w9, #2
    b.eq 2f
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldr x8, [sp, #0x50]
    ldp q0, q1, [sp, #0x60]
    ldp q2, q3, [sp, #0x80]
    ldp q4, q5, [sp, #0xa0]
    ldp q6, q7, [sp, #0xc0]
    cbnz w9, 1f

    ldp x29, x30, [sp, #0x00]
    add sp, sp, #FRAME
    br x16

1:  blr x16
    mov w3, #0
    b 3f
2:  ldr x0, [sp, #0xe8]         // NpOutcome::result
    mov x1, xzr
    mov w3, #1
3:  stp x0, x1, [sp, #0xe0]
    // void npHookLeave(u32 index, const u64* args, u64 result, bool answered)
    mov x2, x0
    ldr w0, [sp, #0x58]
    add x1, sp, #0x10
    bl SYM(npHookLeave)
    ldp x0, x1, [sp, #0xe0]
    ldp x29, x30, [sp, #0x00]
    add sp, sp, #FRAME
    ret

#ifndef __APPLE__
    .section .note.GNU-stack, "", %progbits
#endif
