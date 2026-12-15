ENTRY(_start)
PHDRS
{
    image PT_LOAD FLAGS(7);
}
SECTIONS
{
    . = 0x81000000;
    .text : { *(.text*) } :image
    .rodata : { *(.rodata*) } :image
    .data : { *(.data*) } :image
    .bss : { *(.bss*) *(COMMON) } :image
}
