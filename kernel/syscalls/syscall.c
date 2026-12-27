/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS system call dispatcher (0.3.0).
 * SyscallFrame is built by kernel/syscalls/syscall_entry.S and declared in
 * kernel.h. Interrupts are disabled on entry. Handlers validate every user
 * pointer and length before touching user memory or blocking. Syscalls can
 * run concurrently on every online CPU; file-descriptor and IPC state is
 * serialized by the scheduler lock.
 */
#include "kernel.h"
#include "io.h"

#define SYSCALL_IO_MAX 256u
#define SYSCALL_MSG_MAX 64u
#define SYSCALL_SLEEP_MAX 60000ULL

extern u8 yee_child_elf_start[];
extern u8 yee_child_elf_end[];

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

static void close_fd_local(int fd) {
    FdSlot slot;
    u64 flags = sched_lock_irqsave();
    if (sched_fd_take_current(fd, &slot) == 0 &&
        (slot.type == FD_PIPE_READ || slot.type == FD_PIPE_WRITE)) {
        ipc_fd_release_locked(slot.type, slot.pipe_id);
    }
    sched_unlock_irqrestore(flags);
}

static long sys_write(long fd, u64 user_ptr, u64 len) {
    u8 buf[SYSCALL_IO_MAX];
    FdSlot slot;
    u64 flags;
    int rc;

    if (len > (u64)SYSCALL_IO_MAX) return -1;
    flags = sched_lock_irqsave();
    rc = sched_fd_get_current((int)fd, &slot);
    sched_unlock_irqrestore(flags);
    if (rc != 0) return -1;
    if (len == 0u) return 0;
    if (slot.type != FD_CONSOLE_OUT && slot.type != FD_PIPE_WRITE) return -1;
    if (copy_from_user(buf, user_ptr, (size_t)len) != 0) return -1;
    if (slot.type == FD_CONSOLE_OUT) {
        serial_write_buf(buf, len);
        return (long)len;
    }
    return ipc_pipe_write(slot.pipe_id, buf, len);
}

/* read(fd, buf, len): console input or pipe read. Console blocks until at
 * least one byte is queued, then returns up to len queued bytes. Pipes return
 * as soon as data is available (or 0 after the last writer closes). */
static long sys_read(long fd, u64 user_ptr, u64 len) {
    u8 buf[SYSCALL_IO_MAX];
    FdSlot slot;
    u64 n = 0;
    long got;
    int c;
    u64 flags;
    u64 lflags;

    if (len == 0u) return 0;
    if (len > (u64)SYSCALL_IO_MAX) return -1;
    flags = sched_lock_irqsave();
    if (sched_fd_get_current((int)fd, &slot) != 0) {
        sched_unlock_irqrestore(flags);
        return -1;
    }
    sched_unlock_irqrestore(flags);
    if (slot.type != FD_CONSOLE_IN && slot.type != FD_PIPE_READ) return -1;
    if (!vmm_user_range_ok(sched_current_pml4(), user_ptr, len, 1)) return -1;

    if (slot.type == FD_PIPE_READ) {
        got = ipc_pipe_read(slot.pipe_id, buf, len);
        if (got <= 0) return got;
        if (copy_to_user(user_ptr, buf, (size_t)got) != 0) return -1;
        return got;
    }

    for (;;) {
        u64 lflags = sched_lock_irqsave();
        c = keyboard_getchar_locked();
        if (c >= 0) {
            sched_unlock_irqrestore(lflags);
            buf[n++] = (u8)c;
            break;
        }
        /* Mark blocked and switch atomically with the queue check; returns
         * with the scheduler lock released after this task is woken. */
        sched_block_console_locked();
        irq_restore(lflags);
    }
    lflags = sched_lock_irqsave();
    while (n < len) {
        c = keyboard_getchar_locked();
        if (c < 0) break;
        buf[n++] = (u8)c;
    }
    sched_unlock_irqrestore(lflags);
    if (copy_to_user(user_ptr, buf, (size_t)n) != 0) return -1;
    return (long)n;
}

static long sys_pipe(u64 user_ptr) {
    int fds[2];
    long packed;

    if (!vmm_user_range_ok(sched_current_pml4(), user_ptr, sizeof(fds), 1)) return -1;
    packed = ipc_pipe_current();
    if (packed < 0) return -1;
    fds[0] = (int)((u64)packed >> 32);
    fds[1] = (int)((u64)packed & 0xFFFFFFFFu);
    if (copy_to_user(user_ptr, fds, sizeof(fds)) != 0) {
        close_fd_local(fds[0]);
        close_fd_local(fds[1]);
        return -1;
    }
    return 0;
}

static long sys_close(long fd) {
    FdSlot slot;
    u64 flags;

    if (fd < 3 || fd >= YEE_FD_MAX) return -1;
    flags = sched_lock_irqsave();
    if (sched_fd_take_current((int)fd, &slot) != 0) {
        sched_unlock_irqrestore(flags);
        return -1;
    }
    if (slot.type == FD_PIPE_READ || slot.type == FD_PIPE_WRITE) {
        ipc_fd_release_locked(slot.type, slot.pipe_id);
    }
    sched_unlock_irqrestore(flags);
    return 0;
}

static long sys_exec(SyscallFrame *f, long program_id) {
    u64 entry = 0, rsp = 0, size;
    const u8 *elf;
    long r;

    if (program_id != 1) return -1;
    elf = yee_child_elf_start;
    size = (u64)(uintptr_t)yee_child_elf_end - (u64)(uintptr_t)yee_child_elf_start;
    r = sched_exec_current(elf, size, &entry, &rsp);
    if (r < 0) return -1;
    f->rcx = entry;
    f->user_rsp = rsp;
    return 0;
}

static long sys_waitpid(long pid, u64 status_ptr, long options) {
    int status = 0;
    long r;

    if (options != 0) return -1;
    if (status_ptr != 0u &&
        !vmm_user_range_ok(sched_current_pml4(), status_ptr, sizeof(status), 1)) {
        return -1;
    }
    r = sched_waitpid_current(pid, &status);
    if (r < 0) return -1;
    if (status_ptr != 0u && copy_to_user(status_ptr, &status, sizeof(status)) != 0) return -1;
    return r;
}

static long sys_msg_send(long key, u64 user_ptr, u64 len) {
    u8 buf[SYSCALL_MSG_MAX];
    if (len == 0u || len > (u64)SYSCALL_MSG_MAX) return -1;
    if (copy_from_user(buf, user_ptr, (size_t)len) != 0) return -1;
    return ipc_msg_send(key, buf, len);
}

static long sys_msg_recv(long key, u64 user_ptr, u64 len) {
    u8 buf[SYSCALL_MSG_MAX];
    long r;
    if (len == 0u || len > (u64)SYSCALL_MSG_MAX) return -1;
    if (!vmm_user_range_ok(sched_current_pml4(), user_ptr, len, 1)) return -1;
    r = ipc_msg_recv(key, buf, len);
    if (r <= 0) return r;
    if (copy_to_user(user_ptr, buf, (size_t)r) != 0) return -1;
    return r;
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
    case YEE_SYS_READ:
        result = sys_read((long)f->rdi, f->rsi, f->rdx);
        break;
    case YEE_SYS_SETPRIO:
        result = sched_setprio_current((int)f->rdi);
        break;
    case YEE_SYS_SLEEP:
        if (f->rdi > SYSCALL_SLEEP_MAX) {
            result = -1;
        } else {
            if (f->rdi == 0u) sched_yield();
            else sched_sleep_ticks(f->rdi);
            result = 0;
        }
        break;
    case YEE_SYS_FORK:
        result = sched_fork_current(f);
        break;
    case YEE_SYS_EXEC:
        result = sys_exec(f, (long)f->rdi);
        break;
    case YEE_SYS_WAITPID:
        result = sys_waitpid((long)f->rdi, f->rsi, (long)f->rdx);
        break;
    case YEE_SYS_BRK:
        result = (long)sched_brk_current(f->rdi);
        break;
    case YEE_SYS_PIPE:
        result = sys_pipe(f->rdi);
        break;
    case YEE_SYS_CLOSE:
        result = sys_close((long)f->rdi);
        break;
    case YEE_SYS_MSG_SEND:
        result = sys_msg_send((long)f->rdi, f->rsi, f->rdx);
        break;
    case YEE_SYS_MSG_RECV:
        result = sys_msg_recv((long)f->rdi, f->rsi, f->rdx);
        break;
    default:
        kprintf("[SYSCALL] pid=%llu unknown syscall %llu\n",
                (unsigned long long)sched_current_pid(), (unsigned long long)f->rax);
        result = -1;
        break;
    }
    f->rax = (u64)result;
}
