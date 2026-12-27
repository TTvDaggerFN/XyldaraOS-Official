/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Scheduler context switch and first entry into ring 3. */
.code64
.section .text

.global context_switch
.type context_switch, @function
/* void context_switch(u64 *old_rsp_slot, u64 new_rsp)
 * Saves callee-saved registers and RSP into *old_rsp_slot, loads new_rsp,
 * restores the new task's callee-saved registers, and returns into that task. */
context_switch:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
.size context_switch, .-context_switch

.global task_start_asm
.type task_start_asm, @function
/* Entered through context_switch's "ret" for a brand-new user task. The
 * scheduler lock is held across the switch, so release it before entering
 * ring 3. */
task_start_asm:
    xorl %ebp, %ebp
    call sched_release_sched_lock
    call sched_enter_first
    ud2
.size task_start_asm, .-task_start_asm

.global user_enter
.type user_enter, @function
/* void user_enter(u64 rip, u64 user_rsp)
 * Drops to ring 3 with IF=1. Never returns. */
user_enter:
    cli
    pushq $0x1B                  /* user data selector (0x18 | RPL 3) */
    pushq %rsi                   /* user RSP */
    pushq $0x202                 /* RFLAGS: IF=1, reserved bit 1 */
    pushq $0x23                  /* user code selector (0x20 | RPL 3) */
    pushq %rdi                   /* user RIP */
    xorl %eax, %eax
    xorl %ebx, %ebx
    xorl %ecx, %ecx
    xorl %edx, %edx
    xorl %esi, %esi
    xorl %edi, %edi
    xorl %ebp, %ebp
    xorl %r8d, %r8d
    xorl %r9d, %r9d
    xorl %r10d, %r10d
    xorl %r11d, %r11d
    xorl %r12d, %r12d
    xorl %r13d, %r13d
    xorl %r14d, %r14d
    xorl %r15d, %r15d
    iretq
.size user_enter, .-user_enter

.section .note.GNU-stack,"",@progbits
