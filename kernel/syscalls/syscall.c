/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS system call dispatcher (0.2.0).
 * SyscallFrame is built by kernel/syscalls/syscall_entry.S.
 * Interrupts are disabled on entry. Handlers must validate everything that
 * comes from user mode before touching it.
 */
#include "kernel.h"
#include "io.h"

typedef struct {
    u64 r15, r14, r13, r12, rbp, rbx;
    u64 rax;                 /* syscall number in, return value out */
    u64 r8, r9;
    u64 rdi, rsi, rdx, r10;  /* arguments */
    u64 rcx, r11;            /* user RIP and RFLAGS for SYSRET */
    u64 user_rsp;
} SyscallFrame;

/* Referenced by syscall_entry.S. */
volatile u64 g_syscall_kstack_top;
volatile u64 g_syscall_tmp_rsp;

#define SYSCALL_WRITE_MAX 256u

void syscall_set_kstack_top(u64 top) {
    g_syscall_kstack_top = top;
}

void syscall_init(void) {
    if (!cpu_has_syscall()) {
        kprintf("[SYSCALL] CPU does not report SYSCALL/SYSRET support\n");
        return;
    }
    /* EFER.SCE (bit 0); NXE (bit 11) was enabled by cpu_detect. */
    write_msr(YEE_MSR_EFER, read_msr(YEE_MSR_EFER) | 1ULL);
    /* SYSCALL: CS=0x08, SS=0x10. SYSRET: SS=0x1B, CS=0x23. */
    write_msr(YEE_MSR_STAR, (0x0010ULL << 48) | (0x0008ULL << 32));
    write_msr(YEE_MSR_LSTAR, (u64)(uintptr_t)&syscall_entry);
    /* Clear IF, TF, DF and AC on entry; SYSRET restores RFLAGS from R11. */
    write_msr(YEE_MSR_FMASK, 0x0000000000040700ULL);
}

static long sys_write(long fd, u64 user_ptr, u64 len) {
    char buf[SYSCALL_WRITE_MAX];
    u64 i;

    if (fd != 1 && fd != 2) return -1;
    if (len == 0u) return 0;
    if (len > (u64)SYSCALL_WRITE_MAX) return -1;
    if (!vmm_user_range_ok(sched_current_pml4(), user_ptr, len, 0)) return -1;

    /* The user page tables are active, so validated user addresses can be
     * copied directly. No SMAP yet; see documentation/SECURITY.md. */
    memcpy(buf, (const void *)(uintptr_t)user_ptr, (size_t)len);
    for (i = 0; i < len; i++) {
        serial_putc(buf[i]);
    }
    return (long)len;
}

void syscall_dispatch(SyscallFrame *f) {
    long result = -1;

    switch (f->rax) {
    case YEE_SYS_EXIT:
        sched_exit_current((int)f->rdi); /* does not return */
        result = -1;
        break;
    case YEE_SYS_WRITE:
        result = sys_write((long)f->rdi, f->rsi, f->rdx);
        break;
    case YEE_SYS_YIELD:
        sched_yield();
        result = 0;
        break;
    case YEE_SYS_GETPID:
        result = (long)sched_current_pid();
        break;
    case YEE_SYS_TICKS:
        result = (long)pit_ticks();
        break;
    default:
        kprintf("[SYSCALL] pid=%llu unknown syscall %llu\n",
                (unsigned long long)sched_current_pid(), (unsigned long long)f->rax);
        result = -1;
        break;
    }
    f->rax = (u64)result;
}
