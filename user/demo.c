/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Ring-3 demo workload for YeeYeeOS 0.2.0.
 * It has no libc and no writable globals: the kernel maps this image RX and
 * gives it a separate RW/NX stack. PIDs 1 and 2 exercise timer preemption and
 * the write/yield/getpid syscalls. PID 3 writes to its read-only code page and
 * PID 4 jumps to its NX stack; both faults must kill only that process.
 */
#include <stdint.h>
#include "yee_syscall.h"

static long sys_call(long n, long a, long b, long c) {
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(n), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return ret;
}

static char *append_text(char *p, const char *s) {
    while (*s != '\0') *p++ = *s++;
    return p;
}

static char *append_dec(char *p, long v) {
    char tmp[24];
    int n = 0;
    if (v == 0) {
        *p++ = '0';
        return p;
    }
    if (v < 0) {
        *p++ = '-';
        v = -v;
    }
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) *p++ = tmp[--n];
    return p;
}

static void write_msg(long pid, const char *suffix) {
    char buf[96];
    char *p = buf;
    p = append_text(p, "YEEYEEOS_USER pid=");
    p = append_dec(p, pid);
    p = append_text(p, suffix);
    sys_call(YEE_SYS_WRITE, 1, (long)(uintptr_t)buf, (long)(p - buf));
}

static void write_step(long pid, long step) {
    char buf[112];
    char *p = buf;
    long tick = sys_call(YEE_SYS_TICKS, 0, 0, 0);
    p = append_text(p, "YEEYEEOS_USER pid=");
    p = append_dec(p, pid);
    p = append_text(p, " step=");
    p = append_dec(p, step);
    p = append_text(p, " tick=");
    p = append_dec(p, tick);
    *p++ = '\n';
    sys_call(YEE_SYS_WRITE, 1, (long)(uintptr_t)buf, (long)(p - buf));
}

static void busy_wait(unsigned long rounds) {
    for (volatile unsigned long i = 0; i < rounds; i++) {
        __asm__ volatile("pause");
    }
}

void *memset(void *dst, int value, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    while (n-- > 0) *d++ = (unsigned char)value;
    return dst;
}

void *memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n-- > 0) *d++ = *s++;
    return dst;
}

__attribute__((section(".text.entry")))
void _start(void) {
    long pid = sys_call(YEE_SYS_GETPID, 0, 0, 0);

    if (pid == 3) {
        volatile unsigned long *code = (volatile unsigned long *)(uintptr_t)&_start;
        write_msg(pid, " fault-test\n");
        *code = 0xdeadbeefUL; /* write to RX code page: must fault */
        write_msg(pid, " fault-test-survived\n");
    } else if (pid == 4) {
        volatile unsigned char code[16];
        void (*volatile fn)(void);
        write_msg(pid, " nx-test\n");
        code[0] = 0xC3; /* ret */
        fn = (void (*)(void))(uintptr_t)code;
        fn(); /* execute from NX stack: must fault */
        write_msg(pid, " nx-test-survived\n");
    } else {
        long step;
        if (pid == 1) {
            long badp = sys_call(YEE_SYS_WRITE, 1, 0x100000L, 8);
            long badn = sys_call(99, 0, 0, 0);
            if (badp < 0) write_msg(pid, " badptr=rejected\n");
            if (badn < 0) write_msg(pid, " badcall=rejected\n");
        }
        for (step = 0; step < 5; step++) {
            busy_wait(4000000UL);
            if (pid == 2 && step == 2) {
                sys_call(YEE_SYS_YIELD, 0, 0, 0);
            }
            write_step(pid, step);
        }
        write_msg(pid, " exit\n");
        sys_call(YEE_SYS_EXIT, 0, 0, 0);
    }

    for (;;) {
        sys_call(YEE_SYS_EXIT, 1, 0, 0);
    }
}
