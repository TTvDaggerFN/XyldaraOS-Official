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
static int g_has_sse;
static int g_fpu_active;
static int g_has_smep;
static int g_has_smap;
static int g_smep_active;
static int g_smap_active;
static int g_has_xsave;
static int g_xsave_active;
static int g_has_avx;
static int g_avx_active;
static int g_has_apic;
static u8 g_initial_apic_id;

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

/* Read the executing CPU's local APIC ID through CPUID leaf 1. Used by AP
 * bring-up to check that GS points at the slot for the physical CPU. */
u8 cpu_current_apic_id(void) {
    u32 a = 1u, b = 0u, c = 0u, d = 0u;

    cpuid(1u, 0u, &a, &b, &c, &d);
    return (u8)((b >> 24) & 0xFFu);
}

/* Apply the BSP-verified feature state to the calling CPU. CR0, CR4, XCR0
 * and EFER are per-CPU, so started APs call this before their first XSAVE or
 * ring-3 entry. */
static void cpu_enable_local_features(void) {
    u64 cr0 = read_cr0();
    u64 cr4 = read_cr4();

    /* Clear EM/TS and set MP so x87/SSE instructions and FXSAVE work; keep WP. */
    cr0 &= ~((1ULL << 2) | (1ULL << 3));
    cr0 |= (1ULL << 1) | (1ULL << 16);
    write_cr0(cr0);

    if (g_nx_active) {
        write_msr(YEE_MSR_EFER, read_msr(YEE_MSR_EFER) | (1ULL << 11));
    }
    if (g_fpu_active) {
        cr4 |= (1ULL << 9) | (1ULL << 10); /* OSFXSR, OSXMMEXCPT */
    }
    if (g_xsave_active) {
        cr4 |= (1ULL << 18); /* OSXSAVE */
    }
    if (g_smep_active) {
        cr4 |= (1ULL << 20); /* SMEP */
    }
    if (g_smap_active) {
        cr4 |= (1ULL << 21); /* SMAP */
    }
    write_cr4(cr4);
    if (g_xsave_active) {
        xsetbv(0u, 0x7ULL);
    }
    if (g_fpu_active) {
        u32 mxcsr = 0x1F80u;
        __asm__ volatile("fninit" ::: "memory");
        __asm__ volatile("ldmxcsr %0" : : "m"(mxcsr));
    }
}

void cpu_enable_ap_features(void) {
    cpu_enable_local_features();
}

void cpu_detect(void) {
    u32 a, b, c, d;
    u32 max_basic;
    u32 max_ext;

    cpuid(0u, 0u, &a, &b, &c, &d);
    max_basic = a;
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

    /* Enable NX in EFER before any page table uses the NX bit. CR0.WP is
     * always set so supervisor writes obey read-only pages for kernel W^X. */
    write_cr0(read_cr0() | (1ULL << 16));
    if (g_has_nx) {
        write_msr(YEE_MSR_EFER, read_msr(YEE_MSR_EFER) | (1ULL << 11));
        g_nx_active = 1;
    }

    /* CPU state and isolation features: FXSR/SSE for per-task FPU state,
     * XSAVE/AVX for YMM state when CPUID leaf 1/0xD allow it, SMEP to block
     * kernel execution of user pages, and SMAP to block supervisor data access
     * to user pages unless stac/clac opens a window. */
    g_has_sse = 0;
    g_has_smep = 0;
    g_has_smap = 0;
    g_has_xsave = 0;
    g_xsave_active = 0;
    g_has_avx = 0;
    g_avx_active = 0;
    g_has_apic = 0;
    g_initial_apic_id = 0;
    {
        u32 leaf1_ecx = 0;

        if (max_basic >= 1u) {
            cpuid(1u, 0u, &a, &b, &c, &d);
            leaf1_ecx = c;
            g_has_sse = (int)((d >> 25) & 1u);
            g_has_apic = (int)((d >> 9) & 1u);
            g_initial_apic_id = (u8)((b >> 24) & 0xFFu);
            if ((d & ((1u << 24) | (1u << 25))) == ((1u << 24) | (1u << 25))) {
                g_fpu_active = 1;
            }
        }
        if (g_fpu_active && max_basic >= 0xDu &&
            (leaf1_ecx & (1u << 26)) != 0u && (leaf1_ecx & (1u << 28)) != 0u) {
            cpuid(0xDu, 0u, &a, &b, &c, &d);
            if ((a & 0x7u) == 0x7u) { /* XCR0 supports x87, SSE and AVX */
                g_has_xsave = 1;
                g_has_avx = 1;
            }
        }
    }
    if (max_basic >= 7u) {
        cpuid(7u, 0u, &a, &b, &c, &d);
        g_has_smep = (int)((b >> 7) & 1u);
        g_has_smap = (int)((b >> 20) & 1u);
    }

    /* Decide which optional features this boot will use, then enable them on
     * the bootstrap CPU. APs apply the same decisions through
     * cpu_enable_ap_features(). */
    if (g_has_smep) g_smep_active = 1;
    if (g_has_smap) g_smap_active = 1;
    if (g_has_xsave) {
        /* Probe XCR0 support for x87, SSE and AVX on the bootstrap CPU. */
        u64 cr4 = read_cr4() | (1ULL << 18);
        write_cr4(cr4);
        xsetbv(0u, 0x7ULL);
        if ((xgetbv(0u) & 0x7ULL) == 0x7ULL) {
            g_xsave_active = 1;
            g_avx_active = 1;
        }
    }
    if (g_fpu_active && !g_has_sse) g_fpu_active = 0;
    cpu_enable_local_features();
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

int cpu_has_sse(void) {
    return g_has_sse;
}

int cpu_fpu_active(void) {
    return g_fpu_active;
}

int cpu_has_smep(void) {
    return g_has_smep;
}

int cpu_has_smap(void) {
    return g_has_smap;
}

int cpu_smep_active(void) {
    return g_smep_active;
}

int cpu_smap_active(void) {
    return g_smap_active;
}

int cpu_has_xsave(void) {
    return g_has_xsave;
}

int cpu_xsave_active(void) {
    return g_xsave_active;
}

int cpu_has_avx(void) {
    return g_has_avx;
}

int cpu_avx_active(void) {
    return g_avx_active;
}

int cpu_has_apic(void) {
    return g_has_apic;
}

u8 cpu_initial_apic_id(void) {
    return g_initial_apic_id;
}
