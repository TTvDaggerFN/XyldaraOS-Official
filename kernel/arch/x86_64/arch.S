/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* YeeYeeOS x86-64 assembly entry, GDT loader, and IDT loader. */
.code64
.section .text.entry, "ax"
.global _start
.type _start, @function
_start:
    cli
    movq %rdi, %r12              /* preserve BootInfo pointer across BSS clear */
    leaq kernel_stack_top(%rip), %rsp
    andq $-16, %rsp

    /* Clear the kernel BSS. The UEFI loader zeroes file-backed bytes only. */
    leaq __bss_start(%rip), %rdi
    leaq __bss_end(%rip), %rcx
    subq %rdi, %rcx
    xorl %eax, %eax
    rep stosb

    movq %r12, %rdi
    call kernel_main

.Lhalt:
    cli
    hlt
    jmp .Lhalt
.size _start, .-_start

.section .text, "ax"
.global gdt_load
.type gdt_load, @function
/* void gdt_load(void *gdtr) -- rdi points to a 10-byte GDTR image. */
gdt_load:
    lgdt (%rdi)
    pushq $0x08
    leaq .Lgdt_reload(%rip), %rax
    pushq %rax
    lretq
.Lgdt_reload:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ret
.size gdt_load, .-gdt_load

.global idt_load
.type idt_load, @function
/* void idt_load(void *idtr) */
idt_load:
    lidt (%rdi)
    ret
.size idt_load, .-idt_load

.section .bss
.align 16
.global kernel_stack_bottom
kernel_stack_bottom:
    .skip 65536
.global kernel_stack_top
kernel_stack_top:

.section .note.GNU-stack,"",@progbits
