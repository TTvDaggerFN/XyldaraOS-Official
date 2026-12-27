/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Native ring-3 test payload layout. The kernel maps this image read-only
 * and executable at YEE_USER_BASE; it must not contain writable data. */
OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

YEE_USER_BASE = 0x0000008000000000;

SECTIONS
{
    . = YEE_USER_BASE;

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }

    .rodata : ALIGN(16)
    {
        *(.rodata .rodata.*)
    }

    .data : { *(.data .data.*) }
    ASSERT(SIZEOF(.data) == 0, "user demo must not contain writable .data")

    .bss : { *(.bss .bss.*) *(COMMON) }
    ASSERT(SIZEOF(.bss) == 0, "user demo must not contain .bss")

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
