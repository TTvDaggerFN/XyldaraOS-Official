/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* SYSCALL entry and SYSRET exit for YeeYeeOS 0.3.0.
 * STAR gives kernel CS=0x08/SS=0x10 and user CS=0x23/SS=0x1B.
 * FMASK clears IF, DF, TF and AC on entry. Interrupts stay off during the
 * handler; a handler may switch tasks (yield/exit/sleep/block) and resume
 * here later. syscall_ret_frame is also the entry point for fork() children
 * and exec() returns, with RSP pointing at a SyscallFrame. */
.code64
.section .text

.global syscall_entry
.type syscall_entry, @function
syscall_entry:
    movq %rsp, g_syscall_tmp_rsp(%rip)
    movq g_syscall_kstack_top(%rip), %rsp
    /* Frame layout matches SyscallFrame in kernel/include/kernel.h. */
    pushq g_syscall_tmp_rsp(%rip) /* user RSP */
    pushq %r11                    /* user RFLAGS (SYSRET restores R11) */
    pushq %rcx                    /* user RIP (SYSRET restores RCX) */
    pushq %r10
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %r9
    pushq %r8
    pushq %rax                    /* syscall number */
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    /* 16 pushes: RSP is 16-byte aligned before the call. */
    movq %rsp, %rdi
    call syscall_dispatch
    /* syscall_dispatch writes the result into frame->rax. */
.global syscall_ret_frame
.type syscall_ret_frame, @function
syscall_ret_frame:
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    popq %rax                     /* return value */
    popq %r8
    popq %r9
    popq %rdi
    popq %rsi
    popq %rdx
    popq %r10
    popq %rcx                     /* user RIP */
    popq %r11                     /* user RFLAGS */
    popq %rsp                     /* user RSP */
    sysretq
.size syscall_entry, .-syscall_entry
.size syscall_ret_frame, .-syscall_ret_frame

.section .note.GNU-stack,"",@progbits
