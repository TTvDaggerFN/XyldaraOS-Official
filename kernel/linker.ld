/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* YeeYeeOS kernel physical/virtual link layout for phase 1 (identity map). */
OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

KERNEL_BASE = 0x100000;

SECTIONS
{
    . = KERNEL_BASE;
    __kernel_start = .;

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }

    .rodata : ALIGN(4096)
    {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(4096)
    {
        *(.data .data.*)
    }

    __bss_start = .;
    .bss : ALIGN(4096)
    {
        *(COMMON)
        *(.bss .bss.*)
    }
    __bss_end = .;

    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
