/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* x86-64 CPU identification through CPUID. */
#include "kernel.h"
#include "io.h"

static char g_vendor[13] __attribute__((aligned(4)));
static char g_brand[49] __attribute__((aligned(4)));
static int g_long_mode;
static int g_has_nx;
static int g_has_syscall;
static int g_nx_active;

static void cpuid(u32 leaf, u32 subleaf, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile("cpuid"
                     : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                     : "a"(leaf), "c"(subleaf));
}

static void trim_trailing(char *s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\0')) {
        s[--n] = '\0';
    }
}

void cpu_detect(void) {
    u32 a, b, c, d;
    u32 max_ext;

    cpuid(0u, 0u, &a, &b, &c, &d);
    ((u32 *)g_vendor)[0] = b;
    ((u32 *)g_vendor)[1] = d;
    ((u32 *)g_vendor)[2] = c;
    g_vendor[12] = '\0';

    g_brand[0] = '\0';
    cpuid(0x80000000u, 0u, &a, &b, &c, &d);
    max_ext = a;
    if (max_ext >= 0x80000004u) {
        ((u32 *)g_brand)[0] = 0;
        cpuid(0x80000002u, 0u, &a, &b, &c, &d);
        ((u32 *)g_brand)[0] = a;
        ((u32 *)g_brand)[1] = b;
        ((u32 *)g_brand)[2] = c;
        ((u32 *)g_brand)[3] = d;
        cpuid(0x80000003u, 0u, &a, &b, &c, &d);
        ((u32 *)g_brand)[4] = a;
        ((u32 *)g_brand)[5] = b;
        ((u32 *)g_brand)[6] = c;
        ((u32 *)g_brand)[7] = d;
        cpuid(0x80000004u, 0u, &a, &b, &c, &d);
        ((u32 *)g_brand)[8] = a;
        ((u32 *)g_brand)[9] = b;
        ((u32 *)g_brand)[10] = c;
        ((u32 *)g_brand)[11] = d;
        g_brand[48] = '\0';
        {
            char *p = g_brand;
            while (*p == ' ') p++;
            if (p != g_brand) {
                memmove(g_brand, p, strlen(p) + 1u);
            }
        }
        trim_trailing(g_brand);
    }
    if (g_brand[0] == '\0') {
        strncpy(g_brand, "Unknown x86-64 processor", sizeof(g_brand));
    }

    g_long_mode = 0;
    g_has_nx = 0;
    g_has_syscall = 0;
    if (max_ext >= 0x80000001u) {
        cpuid(0x80000001u, 0u, &a, &b, &c, &d);
        g_long_mode = (int)((d >> 29) & 1u);
        g_has_syscall = (int)((d >> 11) & 1u);
        g_has_nx = (int)((d >> 20) & 1u);
    }

    /* Enable NX in EFER before any user page table uses the NX bit. Also set
     * CR0.WP so supervisor writes respect read-only page permissions. */
    if (g_has_nx) {
        write_msr(YEE_MSR_EFER, read_msr(YEE_MSR_EFER) | (1ULL << 11));
        write_cr0(read_cr0() | (1ULL << 16));
        g_nx_active = 1;
    }
}

const char *cpu_vendor(void) {
    return g_vendor;
}

const char *cpu_brand(void) {
    return g_brand;
}

int cpu_has_long_mode(void) {
    return g_long_mode;
}

int cpu_has_nx(void) {
    return g_has_nx;
}

int cpu_has_syscall(void) {
    return g_has_syscall;
}

int cpu_nx_active(void) {
    return g_nx_active;
}
