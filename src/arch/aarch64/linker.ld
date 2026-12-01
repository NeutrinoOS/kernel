OUTPUT_FORMAT(elf64-littleaarch64)
OUTPUT_ARCH(aarch64)
ENTRY(kernel_main)

PHDRS
{
    limine_requests PT_LOAD FLAGS(4);
    text PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    /* With a 48-bit VA, upper-half addresses must sign-extend bit 47. */
    . = 0xffffffff80000000;

    .limine_requests : {
        KEEP(*(.limine_requests_start))
        KEEP(*(.limine_requests))
        KEEP(*(.limine_requests_end))
    } :limine_requests

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .text : {
        PROVIDE(kernel_text_start = .);
        *(.text .text.*)
        PROVIDE(kernel_text_end = .);
    } :text

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .rodata : {
        PROVIDE(kernel_rodata_start = .);
        *(.rodata .rodata.*)
        . = ALIGN(8);
        PROVIDE(__kernel_modules_start = .);
        KEEP(*(.kernel_modules .kernel_modules.*))
        PROVIDE(__kernel_modules_end = .);
        PROVIDE(kernel_rodata_end = .);
    } :rodata

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .data : {
        PROVIDE(kernel_data_start = .);
        *(.data .data.*)
    } :data

    .bss (NOLOAD) : {
        *(.bss .bss.*)
        *(COMMON)
        PROVIDE(kernel_data_end = .);
    } :data

    /DISCARD/ : { *(.eh_frame*) *(.note .note.*) }

    KERNEL_VIRT_BASE = 0xffffffff80000000;
    KERNEL_START = KERNEL_VIRT_BASE;
    KERNEL_END = .;
    KERNEL_SIZE = KERNEL_END - KERNEL_START;
    PROVIDE(kernel_virt_base = KERNEL_VIRT_BASE);
    PROVIDE(kernel_start = KERNEL_START);
    PROVIDE(kernel_end = KERNEL_END);
    PROVIDE(kernel_size = KERNEL_SIZE);
}
