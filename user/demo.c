/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Ring-3 demo workload for YeeYeeOS 0.3.0.
 * No libc and no writable globals: the kernel maps this image RX and gives it
 * a separate RW/NX stack. PIDs 1 and 2 exercise timer preemption, SSE/AVX
 * preservation, and yield. PID 1 also forks, execs the ELF64 child program,
 * uses a pipe and a message queue, and reaps the child with waitpid. PID 3
 * writes to its RX code page and PID 4 jumps to its NX stack (both must fault
 * alone). PID 5 blocks in read(0, ...) until keyboard input arrives. PID 6
 * checks setprio, brk, and sleep.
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
    char buf[112];
    char *p = buf;
    p = append_text(p, "YEEYEEOS_USER pid=");
    p = append_dec(p, pid);
    p = append_text(p, suffix);
    sys_call(YEE_SYS_WRITE, 1, (long)(uintptr_t)buf, (long)(p - buf));
}

static void write_read_ok(long pid, const char *line, long len) {
    char buf[128];
    char *p = buf;
    long i;
    p = append_text(p, "YEEYEEOS_USER pid=");
    p = append_dec(p, pid);
    p = append_text(p, " read=ok line=");
    for (i = 0; i < len; i++) *p++ = line[i];
    *p++ = '\n';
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

static void sse_set(unsigned long a, unsigned long b) {
    __asm__ volatile("movq %0, %%xmm0\n\tmovq %1, %%xmm1"
                     :
                     : "r"(a), "r"(b)
                     : "memory");
}

static int sse_check(unsigned long a, unsigned long b) {
    unsigned long x, y;
    __asm__ volatile("movq %%xmm0, %0\n\tmovq %%xmm1, %1"
                     : "=r"(x), "=r"(y)
                     :
                     : "memory");
    return x == a && y == b;
}

static int user_avx_available(void) {
    unsigned int eax = 1u, ebx, ecx, edx;
    unsigned int xlo, xhi;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if ((ecx & ((1u << 26) | (1u << 27) | (1u << 28))) !=
        ((1u << 26) | (1u << 27) | (1u << 28))) {
        return 0;
    }
    __asm__ volatile("xgetbv" : "=a"(xlo), "=d"(xhi) : "c"(0u));
    return xhi == 0u && (xlo & 0x6u) == 0x6u;
}

/* Use YMM2 so the SSE check can keep using XMM0/XMM1. */
static void avx_set(const unsigned long *v) {
    __asm__ volatile("vmovdqu (%0), %%ymm2" : : "r"(v) : "memory");
}

static int avx_check(const unsigned long *v) {
    unsigned long out[4] = {0, 0, 0, 0};
    __asm__ volatile("vmovdqu %%ymm2, (%0)" : : "r"(out) : "memory");
    return out[0] == v[0] && out[1] == v[1] && out[2] == v[2] && out[3] == v[3];
}

static void busy_wait(unsigned long rounds) {
    for (volatile unsigned long i = 0; i < rounds; i++) {
        __asm__ volatile("pause");
    }
}

static int bytes_equal(const char *a, const char *b, long n) {
    long i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

/* PID 1: pipe + fork + exec + message queue + waitpid. */
static void lifecycle_check(long pid) {
    int fds[2];
    long p = sys_call(YEE_SYS_PIPE, (long)(uintptr_t)fds, 0, 0);
    long child;
    char pbuf[32];
    char mbuf[32];
    int status = 0;
    long n, m, w;

    if (p != 0) {
        write_msg(pid, " pipe=fail\n");
        return;
    }
    child = sys_call(YEE_SYS_FORK, 0, 0, 0);
    if (child == 0) {
        /* Child: sleep briefly so the parent reaches its empty-pipe read and
         * blocks deterministically before the pipe data is produced. */
        sys_call(YEE_SYS_SLEEP, 2, 0, 0);
        /* Child: close the pipe read end, replace the image, keep fd 4. */
        sys_call(YEE_SYS_CLOSE, fds[0], 0, 0);
        sys_call(YEE_SYS_EXEC, 1, 0, 0);
        write_msg(pid, " exec=fail\n");
        sys_call(YEE_SYS_EXIT, 1, 0, 0);
    }
    if (child < 0) {
        write_msg(pid, " fork=fail\n");
        sys_call(YEE_SYS_CLOSE, fds[0], 0, 0);
        sys_call(YEE_SYS_CLOSE, fds[1], 0, 0);
        return;
    }
    write_msg(pid, " fork=ok\n");
    sys_call(YEE_SYS_CLOSE, fds[1], 0, 0); /* parent keeps the read end */

    n = sys_call(YEE_SYS_READ, fds[0], (long)(uintptr_t)pbuf, 16);
    if (n == 10 && bytes_equal(pbuf, "hello-pipe", 10)) {
        write_msg(pid, " pipe=ok\n");
    } else {
        write_msg(pid, " pipe=fail\n");
    }
    m = sys_call(YEE_SYS_MSG_RECV, 1, (long)(uintptr_t)mbuf, 16);
    if (m == 9 && bytes_equal(mbuf, "hello-msg", 9)) {
        write_msg(pid, " msg=ok\n");
    } else {
        write_msg(pid, " msg=fail\n");
    }
    w = sys_call(YEE_SYS_WAITPID, child, (long)(uintptr_t)&status, 0);
    if (w == child && status == 7) {
        write_msg(pid, " waitpid=ok status=7\n");
    } else {
        write_msg(pid, " waitpid=fail\n");
    }
    sys_call(YEE_SYS_CLOSE, fds[0], 0, 0);
}

/* PID 6: setprio, brk heap growth + guard rejection, and tick sleep. */
static void lifecycle_single(long pid) {
    long base = sys_call(YEE_SYS_BRK, 0, 0, 0);
    long grown = base;
    int brk_ok = 0;
    int guard_ok = 0;
    int prio_ok = 0;
    int sleep_ok = 0;
    long t0, t1;

    if (base > 0) {
        grown = sys_call(YEE_SYS_BRK, base + 4096, 0, 0);
        if (grown == base + 4096) {
            volatile unsigned char *p = (volatile unsigned char *)(uintptr_t)base;
            p[0] = 0x5A;
            p[4095] = 0xA5;
            if (p[0] == 0x5A && p[4095] == 0xA5) brk_ok = 1;
        }
        if (sys_call(YEE_SYS_BRK, 0x100000L, 0, 0) == grown) guard_ok = 1;
    }
    if (sys_call(YEE_SYS_SETPRIO, 8, 0, 0) == 0 &&
        sys_call(YEE_SYS_SETPRIO, 0, 0, 0) < 0) {
        prio_ok = 1;
    }
    t0 = sys_call(YEE_SYS_TICKS, 0, 0, 0);
    sys_call(YEE_SYS_SLEEP, 5, 0, 0);
    t1 = sys_call(YEE_SYS_TICKS, 0, 0, 0);
    if (t1 - t0 >= 5) sleep_ok = 1;

    write_msg(pid, brk_ok ? " brk=ok\n" : " brk=fail\n");
    if (guard_ok) write_msg(pid, " brkguard=rejected\n");
    write_msg(pid, prio_ok ? " prio=ok\n" : " prio=fail\n");
    write_msg(pid, sleep_ok ? " sleep=ok\n" : " sleep=fail\n");
    write_msg(pid, " exit\n");
    sys_call(YEE_SYS_EXIT, 0, 0, 0);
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
    } else if (pid == 5) {
        char line[32];
        long n = 0;
        write_msg(pid, " read-wait\n");
        while (n < (long)sizeof(line) - 1) {
            long got = sys_call(YEE_SYS_READ, 0, (long)(uintptr_t)&line[n], 1);
            if (got <= 0) {
                write_msg(pid, " read=error\n");
                for (;;) sys_call(YEE_SYS_EXIT, 1, 0, 0);
            }
            if (line[n] == '\n' || line[n] == '\r') break;
            n += got;
        }
        line[n] = '\0';
        write_read_ok(pid, line, n);
        sys_call(YEE_SYS_EXIT, 0, 0, 0);
    } else if (pid == 6) {
        lifecycle_single(pid);
    } else {
        long step;
        unsigned long sse_a = (pid == 1) ? 0x1111222233334444UL : 0x5555666677778888UL;
        unsigned long sse_b = (pid == 1) ? 0xAAAABBBBCCCCDDDDUL : 0xEEEEFFFF00001111UL;
        unsigned long avx_v[4];
        int sse_ok = 1;
        int avx_ok = 1;
        int have_avx = user_avx_available();

        /* Distinct 256-bit YMM2 values for the two healthy processes. */
        avx_v[0] = (pid == 1) ? 0x0123456789ABCDEFUL : 0xFEDCBA9876543210UL;
        avx_v[1] = (pid == 1) ? 0x1111222233334444UL : 0x5555666677778888UL;
        avx_v[2] = (pid == 1) ? 0xAAAABBBBCCCCDDDDUL : 0xEEEEFFFF00001111UL;
        avx_v[3] = (pid == 1) ? 0x0F1E2D3C4B5A6978UL : 0x8796A5B4C3D2E1F0UL;

        if (pid == 1) {
            long badp = sys_call(YEE_SYS_WRITE, 1, 0x100000L, 8);
            long badn = sys_call(99, 0, 0, 0);
            long badr = sys_call(YEE_SYS_READ, 0, 0x100000L, 4);
            long badfd = sys_call(YEE_SYS_WRITE, 9, (long)(uintptr_t)"x", 1);
            lifecycle_check(pid);
            if (badp < 0) write_msg(pid, " badptr=rejected\n");
            if (badn < 0) write_msg(pid, " badcall=rejected\n");
            if (badr < 0) write_msg(pid, " badread=rejected\n");
            if (badfd < 0) write_msg(pid, " badfd=rejected\n");
        }
        for (step = 0; step < 5; step++) {
            /* Hold distinct XMM/YMM values across timer preemption and yield. */
            sse_set(sse_a, sse_b);
            if (have_avx) avx_set(avx_v);
            busy_wait(4000000UL);
            if (pid == 2 && step == 2) {
                sys_call(YEE_SYS_YIELD, 0, 0, 0);
            }
            if (!sse_check(sse_a, sse_b)) sse_ok = 0;
            if (have_avx && !avx_check(avx_v)) avx_ok = 0;
            write_step(pid, step);
        }
        write_msg(pid, sse_ok ? " sse=ok\n" : " sse=corrupt\n");
        write_msg(pid, have_avx ? (avx_ok ? " avx=ok\n" : " avx=corrupt\n") : " avx=skip\n");
        write_msg(pid, " exit\n");
        sys_call(YEE_SYS_EXIT, 0, 0, 0);
    }

    for (;;) {
        sys_call(YEE_SYS_EXIT, 1, 0, 0);
    }
}
