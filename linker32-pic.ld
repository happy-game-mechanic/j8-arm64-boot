ENTRY(_start)

SECTIONS
{
    /* Link-time reference only; the PIC payload may run elsewhere. */
    . = 0x80008000;
    __image_start = .;

    .text : ALIGN(16) {
        KEEP(*(.text.boot))
        *(.text .text.*)
    }

    .rodata : ALIGN(16) {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(16) {
        *(.data .data.*)
    }

    /*
     * The first, temporary stack is file-backed. It lets the FDT
     * preflight run before BSS or the normal stack is touched.
     */
    .validation_stack : ALIGN(16) {
        __validation_stack_bottom = .;
        . += 0x4000;
        __validation_stack_top = .;
    }
    __payload_file_end = .;

    .bss (NOLOAD) : ALIGN(16) {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        __bss_end = .;
    }

    . = ALIGN(16);
    __stack_bottom = .;
    . += 0x4000;
    __stack_top = .;

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
