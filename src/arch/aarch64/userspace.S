.section .text
.align 4

.global aarch64_userspace_enter_frame
.type aarch64_userspace_enter_frame, %function
aarch64_userspace_enter_frame:
    mov x29, x0

    ldr x9, [x29, #248]
    msr sp_el0, x9
    ldr x9, [x29, #256]
    msr elr_el1, x9
    ldr x9, [x29, #264]
    msr spsr_el1, x9

    // Exceptions from EL0 use SP_EL1 directly. Start this task with its own
    // kernel stack so the lower-EL vector never lands on the scheduler's or a
    // previously-running task's stack.
    mrs x9, tpidr_el1
    ldr x9, [x9, #16]
    mov sp, x9

    ldp x0, x1, [x29, #0]
    ldp x2, x3, [x29, #16]
    ldp x4, x5, [x29, #32]
    ldp x6, x7, [x29, #48]
    ldp x8, x9, [x29, #64]
    ldp x10, x11, [x29, #80]
    ldp x12, x13, [x29, #96]
    ldp x14, x15, [x29, #112]
    ldp x16, x17, [x29, #128]
    ldp x18, x19, [x29, #144]
    ldp x20, x21, [x29, #160]
    ldp x22, x23, [x29, #176]
    ldp x24, x25, [x29, #192]
    ldp x26, x27, [x29, #208]
    ldr x28, [x29, #224]
    ldr x30, [x29, #240]
    ldr x29, [x29, #232]
    eret
.size aarch64_userspace_enter_frame, . - aarch64_userspace_enter_frame
