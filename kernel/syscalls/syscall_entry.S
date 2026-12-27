/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
 * SYSCALL entry and SYSRET exit for YeeYeeOS 0.3.0.
 * STAR gives kernel CS=0x08/SS=0x10 and user CS=0x23/SS=0x1B.
 * FMASK clears IF, DF, TF and AC on entry. Interrupts stay off during the
 * handler; a handler may switch tasks (yield/exit/sleep/block) and resume
 * here later. syscall_ret_frame is also the entry point for fork() children
 * and exec() returns, with RSP pointing at a SyscallFrame.
 *
 * The kernel stack top and user-RSP scratch slot live in the per-CPU CpuState
 * reached through IA32_GS_BASE (offsets match kernel.h). This lets several
 * CPUs run SYSCALL handlers at the same time.
 */
.code64
.section .text

.global syscall_entry
.type syscall_entry, @function
syscall_entry:
    movq %rsp, %gs:24             /* CpuState.syscall_tmp_rsp */
    movq %gs:16, %rsp             /* CpuState.syscall_kstack_top */
    /* Frame layout matches SyscallFrame in kernel/include/kernel.h. */
    pushq %gs:24                  /* user RSP */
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

/* First run of a fork() child: the scheduler lock is held across the context
 * switch, so the child releases it before returning to ring 3. */
.global syscall_ret_first
.type syscall_ret_first, @function
syscall_ret_first:
    call sched_release_sched_lock
    jmp syscall_ret_frame
.size syscall_ret_first, .-syscall_ret_first

.section .note.GNU-stack,"",@progbits
