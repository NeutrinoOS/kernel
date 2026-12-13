.section .text
// Limine enters APs at EL1 with its own translation tables and stack. Mask
// interrupts before replacing SP_EL1 or the tables, and never return to Limine.
.balign 4
.global aarch64_smp_entry
.type aarch64_smp_entry, %function
aarch64_smp_entry:
    msr daifset, #0xf
    ldr x0, [x0, #32]           // limine_mp_info.extra_argument -> percpu::Cpu
    cbz x0, 4f
    add x9, x0, #32             // Cpu.bootstrap_stack
    add x9, x9, #0x4000
    msr spsel, #1
    mov sp, x9
    mov x29, xzr
    mov x30, xzr
    b aarch64_smp_run
4:
    wfi
    b 4b
.size aarch64_smp_entry, . - aarch64_smp_entry
