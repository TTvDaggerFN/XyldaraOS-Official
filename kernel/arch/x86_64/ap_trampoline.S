/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * AP startup trampoline, linked at physical 0x8000 and copied there by smp.c.
 * A SIPI with vector 0x08 starts an application processor in real mode at
 * 0x8000:0000. Parameters live in the writable low page at 0x9000:
 *   0x9000  u64  kernel PML4 physical address
 *   0x9008  u64  AP stack top
 *   0x9010  u32  logical CPU slot id
 *   0x9014  u32  EFER bits to OR (LME, and NXE when supported)
 *   0x9018  u64  kernel ap_entry64 address
 *   0x9020  u16  temporary GDT limit (6-byte 32-bit lgdt image starts here)
 *   0x9022  u64  temporary GDT base (0x9100)
 * The temporary GDT at 0x9100 has 0x08 = flat 32-bit code, 0x10 = flat data,
 * 0x18 = flat 64-bit code. The kernel entry then loads the real kernel GDT,
 * IDT, and GS-based per-CPU state.
 */
.section .text
.code16
.global ap_trampoline_start
ap_trampoline_start:
    cli
    cld
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7000, %sp
    lgdtl 0x9020
    movl %cr0, %eax
    orl $0x00000001, %eax
    movl %eax, %cr0
    ljmp $0x08, $ap_pm32

.code32
ap_pm32:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $0x7000, %esp
    movl %cr4, %eax
    orl $0x00000020, %eax      /* CR4.PAE */
    movl %eax, %cr4
    movl 0x9000, %eax          /* kernel PML4 physical address */
    movl %eax, %cr3
    movl $0xC0000080, %ecx     /* IA32_EFER */
    rdmsr
    orl 0x9014, %eax           /* LME, and NXE when supported */
    wrmsr
    movl %cr0, %eax
    orl $0x80010000, %eax      /* CR0.PG + CR0.WP */
    movl %eax, %cr0
    ljmp $0x18, $ap_long64

.code64
ap_long64:
    movq 0x9008, %rsp
    xorq %rbp, %rbp
    movl 0x9010, %edi
    movq 0x9008, %rsi
    movq 0x9018, %rax
    jmp *%rax

.global ap_trampoline_end
ap_trampoline_end:
