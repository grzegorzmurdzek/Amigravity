ENTRY(_start)
SECTIONS
{
    .text 0x0 : {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }
    .rodata : {
        *(.rodata .rodata.*)
    }
    .data : {
        *(.data .data.*)
    }
    .bss : {
        *(.bss .bss.* COMMON)
    }
}
