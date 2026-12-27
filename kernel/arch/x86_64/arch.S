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

    /* Initialize the global stack canary before the first C frame exists. */
    rdtsc
    shlq $32, %rdx
    orq %rax, %rdx
    movabsq $0x9E3779B97F4A7C15, %rax
    xorq %rax, %rdx
    testb $0xFF, %dl
    jne .Lcanary_ok
    orb $0x5A, %dl
.Lcanary_ok:
    movq %rdx, __stack_chk_guard(%rip)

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

.global ap_entry64
.type ap_entry64, @function
/* rdi = logical CPU id, rsi = AP stack top; entered from the low trampoline. */
ap_entry64:
    xorq %rbp, %rbp
    call ap_entry_c
.Lap_entry_park:
    cli
    hlt
    jmp .Lap_entry_park
.size ap_entry64, .-ap_entry64

.section .bss
.align 4096
.global kernel_stack_guard
kernel_stack_guard:
    .skip 4096
.global kernel_stack_bottom
kernel_stack_bottom:
    .skip 65536
.global kernel_stack_top
kernel_stack_top:

.section .note.GNU-stack,"",@progbits
