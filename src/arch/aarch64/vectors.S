.section .text.vectors, "ax"
.balign 2048
.global aarch64_exception_vectors
.type aarch64_exception_vectors, %object
aarch64_exception_vectors:

.macro VECTOR_SLOT target
    b \target
    .balign 128
.endm

    VECTOR_SLOT aarch64_vector_0
    VECTOR_SLOT aarch64_vector_1
    VECTOR_SLOT aarch64_vector_2
    VECTOR_SLOT aarch64_vector_3
    VECTOR_SLOT aarch64_vector_4
    VECTOR_SLOT aarch64_vector_5
    VECTOR_SLOT aarch64_vector_6
    VECTOR_SLOT aarch64_vector_7
    VECTOR_SLOT aarch64_vector_8
    VECTOR_SLOT aarch64_vector_9
    VECTOR_SLOT aarch64_vector_10
    VECTOR_SLOT aarch64_vector_11
    VECTOR_SLOT aarch64_vector_12
    VECTOR_SLOT aarch64_vector_13
    VECTOR_SLOT aarch64_vector_14
    VECTOR_SLOT aarch64_vector_15

.size aarch64_exception_vectors, . - aarch64_exception_vectors

.equ FRAME_SIZE, 304
.equ FRAME_SP, 248
.equ FRAME_PC, 256
.equ FRAME_STATE, 264
.equ FRAME_SYNDROME, 272
.equ FRAME_FAULT_ADDRESS, 280
.equ FRAME_VECTOR, 288

.macro EXCEPTION_STUB number
.type aarch64_vector_\number, %function
aarch64_vector_\number:
    sub sp, sp, #FRAME_SIZE
    stp x0, x1, [sp, #0]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    str x30, [sp, #240]

    mrs x1, spsr_el1
    and x2, x1, #0xf
    cbnz x2, 1f
    mrs x0, sp_el0
    b 2f
1:
    add x0, sp, #FRAME_SIZE
2:
    str x0, [sp, #FRAME_SP]
    mrs x0, elr_el1
    str x0, [sp, #FRAME_PC]
    str x1, [sp, #FRAME_STATE]
    mrs x0, esr_el1
    str x0, [sp, #FRAME_SYNDROME]
    mrs x0, far_el1
    str x0, [sp, #FRAME_FAULT_ADDRESS]
    mov x0, #\number
    str x0, [sp, #FRAME_VECTOR]

    mov x0, sp
    bl aarch64_exception_dispatch

    ldr x0, [sp, #FRAME_PC]
    msr elr_el1, x0
    ldr x1, [sp, #FRAME_STATE]
    msr spsr_el1, x1
    and x2, x1, #0xf
    cbnz x2, 3f
    ldr x0, [sp, #FRAME_SP]
    msr sp_el0, x0

    // A syscall or timer interrupt may have selected another task. Keep x30
    // as the old frame base while moving SP_EL1 to that task's kernel stack,
    // then restore x30 last. The next lower-EL exception will therefore enter
    // on the correct stack without sacrificing a user register as scratch.
    mov x30, sp
    mrs x16, tpidr_el1
    ldr x16, [x16, #16]
    mov sp, x16
    ldp x0, x1, [x30, #0]
    ldp x2, x3, [x30, #16]
    ldp x4, x5, [x30, #32]
    ldp x6, x7, [x30, #48]
    ldp x8, x9, [x30, #64]
    ldp x10, x11, [x30, #80]
    ldp x12, x13, [x30, #96]
    ldp x14, x15, [x30, #112]
    ldp x16, x17, [x30, #128]
    ldp x18, x19, [x30, #144]
    ldp x20, x21, [x30, #160]
    ldp x22, x23, [x30, #176]
    ldp x24, x25, [x30, #192]
    ldp x26, x27, [x30, #208]
    ldp x28, x29, [x30, #224]
    ldr x30, [x30, #240]
    eret
3:
    ldp x0, x1, [sp, #0]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x19, [sp, #144]
    ldp x20, x21, [sp, #160]
    ldp x22, x23, [sp, #176]
    ldp x24, x25, [sp, #192]
    ldp x26, x27, [sp, #208]
    ldp x28, x29, [sp, #224]
    ldr x30, [sp, #240]
    add sp, sp, #FRAME_SIZE
    eret
.size aarch64_vector_\number, . - aarch64_vector_\number
.endm

EXCEPTION_STUB 0
EXCEPTION_STUB 1
EXCEPTION_STUB 2
EXCEPTION_STUB 3
EXCEPTION_STUB 4
EXCEPTION_STUB 5
EXCEPTION_STUB 6
EXCEPTION_STUB 7
EXCEPTION_STUB 8
EXCEPTION_STUB 9
EXCEPTION_STUB 10
EXCEPTION_STUB 11
EXCEPTION_STUB 12
EXCEPTION_STUB 13
EXCEPTION_STUB 14
EXCEPTION_STUB 15

// Bootstrap validation helper. Seed every integer register with a distinct
// value before taking a synchronous exception; the C dispatcher validates the
// saved frame, then this function restores its ABI-preserved registers.
.global aarch64_exception_round_trip_probe
.type aarch64_exception_round_trip_probe, %function
aarch64_exception_round_trip_probe:
    sub sp, sp, #96
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]

    mov x0, #0x100
    mov x1, #0x101
    mov x2, #0x102
    mov x3, #0x103
    mov x4, #0x104
    mov x5, #0x105
    mov x6, #0x106
    mov x7, #0x107
    mov x8, #0x108
    mov x9, #0x109
    mov x10, #0x10a
    mov x11, #0x10b
    mov x12, #0x10c
    mov x13, #0x10d
    mov x14, #0x10e
    mov x15, #0x10f
    mov x16, #0x110
    mov x17, #0x111
    mov x18, #0x112
    mov x19, #0x113
    mov x20, #0x114
    mov x21, #0x115
    mov x22, #0x116
    mov x23, #0x117
    mov x24, #0x118
    mov x25, #0x119
    mov x26, #0x11a
    mov x27, #0x11b
    mov x28, #0x11c
    mov x29, #0x11d
    mov x30, #0x11e
    brk #0x4e55

    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #96
    ret
.size aarch64_exception_round_trip_probe, . - aarch64_exception_round_trip_probe

// Bootstrap-only validation helper. Enter EL0t, issue an SVC with the native
// Neutrino AArch64 register convention, and let the bootstrap dispatcher
// return to the EL1 continuation below.
.pushsection .text.svc_probe, "ax"
.balign 4096
.global aarch64_svc_round_trip_probe
.type aarch64_svc_round_trip_probe, %function
aarch64_svc_round_trip_probe:
    sub sp, sp, #16
    stp x29, x30, [sp]
    msr sp_el0, x0
    adr x30, 1f
    adr x9, 0f
    msr elr_el1, x9
    msr spsr_el1, xzr
    mov x0, #0x501
    mov x1, #0x502
    mov x2, #0x503
    mov x3, #0x504
    mov x4, #0x505
    mov x5, #0x506
    mov x6, #0x507
    mov x7, #0x508
    mov x8, #0x55
    eret
0:
    svc #0x4e53
    brk #0
1:
    ldp x29, x30, [sp]
    add sp, sp, #16
    ret
.size aarch64_svc_round_trip_probe, . - aarch64_svc_round_trip_probe
.popsection
