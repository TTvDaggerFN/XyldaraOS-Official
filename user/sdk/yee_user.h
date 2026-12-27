/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Minimal YeeYeeOS user runtime (0.3.0).
 * Header-only syscall wrappers for freestanding static programs. Programs
 * define _start(void), are linked at YEE_USER_BASE with user/linker.ld, and
 * contain no writable data or BSS (use stack buffers or brk()).
 */
#ifndef YEE_USER_H
#define YEE_USER_H

#include <stdint.h>
#include "yee_syscall.h"

static inline long yee_syscall(long n, long a, long b, long c, long d) {
    long ret;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long yee_write(long fd, const void *buf, unsigned long len) {
    return yee_syscall(YEE_SYS_WRITE, fd, (long)(uintptr_t)buf, (long)len, 0);
}
static inline long yee_read(long fd, void *buf, unsigned long len) {
    return yee_syscall(YEE_SYS_READ, fd, (long)(uintptr_t)buf, (long)len, 0);
}
static inline long yee_close(long fd) {
    return yee_syscall(YEE_SYS_CLOSE, fd, 0, 0, 0);
}
static inline long yee_getpid(void) {
    return yee_syscall(YEE_SYS_GETPID, 0, 0, 0, 0);
}
static inline long yee_sleep(unsigned long ticks) {
    return yee_syscall(YEE_SYS_SLEEP, (long)ticks, 0, 0, 0);
}
static inline long yee_brk(uintptr_t addr) {
    return yee_syscall(YEE_SYS_BRK, (long)addr, 0, 0, 0);
}
static inline long yee_pipe(int fds[2]) {
    return yee_syscall(YEE_SYS_PIPE, (long)(uintptr_t)fds, 0, 0, 0);
}
static inline long yee_msg_send(long key, const void *buf, unsigned long len) {
    return yee_syscall(YEE_SYS_MSG_SEND, key, (long)(uintptr_t)buf, (long)len, 0);
}
static inline long yee_msg_recv(long key, void *buf, unsigned long len) {
    return yee_syscall(YEE_SYS_MSG_RECV, key, (long)(uintptr_t)buf, (long)len, 0);
}
static inline void yee_exit(int status) {
    (void)yee_syscall(YEE_SYS_EXIT, status, 0, 0, 0);
    for (;;) { }
}

#endif /* YEE_USER_H */
