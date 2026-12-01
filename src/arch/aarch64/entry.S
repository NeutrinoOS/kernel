.section .bss
.balign 16
.global aarch64_bootstrap_stack
aarch64_bootstrap_stack:
    .skip 0x8000
.global aarch64_bootstrap_stack_top
aarch64_bootstrap_stack_top:

.section .text
.balign 4
.global kernel_main
.type kernel_main, %function
kernel_main:
    adrp x9, aarch64_bootstrap_stack_top
    add x9, x9, :lo12:aarch64_bootstrap_stack_top

    // A firmware-less QEMU loader may begin at EL2. Establish the execution
    // environment expected by the kernel and return into EL1h. Limine enters
    // at EL1 and therefore takes the direct path below.
    mrs x10, CurrentEL
    cmp x10, #0x8
    b.ne 1f

    mov x10, #(1 << 31)          // HCR_EL2.RW: EL1 is AArch64.
    msr hcr_el2, x10
    mov x10, #3                  // Permit EL1 physical/virtual counter access.
    msr cnthctl_el2, x10
    msr cntvoff_el2, xzr
    msr sp_el1, x9

    // Required RES1 bits with MMU and caches initially disabled.
    movz x10, #0x0800
    movk x10, #0x30d0, lsl #16
    msr sctlr_el1, x10

    adr x10, 1f
    msr elr_el2, x10
    mov x10, #0x3c5             // Mask DAIF and return to EL1h.
    msr spsr_el2, x10
    isb
    eret

1:
    // Firmware may enter EL1t. Kernel code and lower-EL exception entry must
    // use SP_EL1 before SP_EL0 is assigned to a user stack.
    msr spsel, #1
    mov sp, x9
    mov x29, xzr
    mov x30, xzr
    bl kernel_core_main
2:
    msr daifset, #0xf
    wfi
    b 2b
.size kernel_main, . - kernel_main
