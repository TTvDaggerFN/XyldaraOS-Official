/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Standalone link script for the low-memory AP startup trampoline. */
OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(ap_trampoline_start)

SECTIONS
{
    . = 0x8000;
    .text : { *(.text) }
    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
    }
}
