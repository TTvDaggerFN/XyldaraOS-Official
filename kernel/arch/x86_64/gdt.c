/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS x86-64 GDT and TSS (0.2.0, per-AP TSS/IST1 in 0.3.0).
 * Layout:
 *   0x00 null
 *   0x08 ring-0 code        (SYSCALL loads this)
 *   0x10 ring-0 data        (SYSCALL loads this)
 *   0x18 ring-3 data        (SYSRET loads base+8, RPL 3)
 *   0x20 ring-3 code        (SYSRET loads base+16, RPL 3)
 *   0x28 16-byte TSS descriptor
 * STAR[63:48] = 0x10 gives SYSRET SS=0x1B and CS=0x23.
 *
 * The bootstrap CPU uses g_gdt/g_tss. Each application processor gets its
 * own GDT copy (same code/data selectors), its own TSS, and its own 4 KiB
 * IST1 double-fault stack with an unmapped 4 KiB guard page below it. The
 * BSP prepares the AP table before INIT/SIPI; the AP loads it and runs LTR.
 */
#include "kernel.h"

typedef struct PACKED {
    u16 limit;
    u64 base;
} GdtPtr;

typedef struct PACKED {
    u32 reserved0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 reserved1;
    u64 ist[7];
    u64 reserved2;
    u16 reserved3;
    u16 iomap_base;
} Tss;

/* TSS plus padding so each array entry stays 16-byte aligned. */
typedef struct __attribute__((aligned(16))) {
    Tss tss;
    u8 pad[8];
} ApTss;

#define IST1_REGION_BYTES 8192u

static u64 g_gdt[7] __attribute__((aligned(16)));
static Tss g_tss __attribute__((aligned(16)));
/* Page-aligned IST1 region: first 4 KiB is an unmapped guard page, second
 * 4 KiB is the double-fault IST stack. */
static u8 g_ist1_region[IST1_REGION_BYTES] __attribute__((aligned(4096)));

static u64 g_ap_gdt[PERCPU_MAX_CPUS][8] __attribute__((aligned(16)));
static ApTss g_ap_tss[PERCPU_MAX_CPUS];
static u8 g_ap_ist1_region[PERCPU_MAX_CPUS][IST1_REGION_BYTES]
    __attribute__((aligned(4096)));
static u8 g_ap_ist_ready[PERCPU_MAX_CPUS];

static void tss_set_descriptor_in(u64 *table, int index, u64 base, u32 limit) {
    u64 low = 0;

    low |= (u64)(limit & 0xFFFFu);
    low |= (base & 0xFFFFFFULL) << 16;
    low |= 0x89ULL << 40; /* present, DPL 0, 64-bit available TSS */
    low |= ((u64)(limit >> 16) & 0xFULL) << 48;
    low |= ((base >> 24) & 0xFFULL) << 56;
    table[index] = low;
    table[index + 1] = (base >> 32) & 0xFFFFFFFFULL;
}

/* Load the shared kernel GDT (bootstrap CPU selectors only; no LTR). */
void gdt_init_ap(void) {
    GdtPtr ptr;

    ptr.limit = (u16)(sizeof(g_gdt) - 1u);
    ptr.base = (u64)(uintptr_t)&g_gdt[0];
    gdt_load(&ptr);
}

/* Prepare an application processor's GDT, its own TSS, and its guarded IST1
 * stack. Runs on the BSP before INIT/SIPI; the guard page is unmapped before
 * the AP can use the table. */
int gdt_prepare_ap(u32 cpu_id, u64 stack_top) {
    u64 *gdt;
    Tss *tss;
    u8 *ist;

    if (cpu_id == 0u || cpu_id >= PERCPU_MAX_CPUS) return -1;
    if (stack_top == 0u || (stack_top & 0xFu) != 0u) return -1;
    if (g_ap_ist_ready[cpu_id]) return -1;

    gdt = &g_ap_gdt[cpu_id][0];
    tss = &g_ap_tss[cpu_id].tss;
    ist = &g_ap_ist1_region[cpu_id][0];

    memset(gdt, 0, 8u * sizeof(u64));
    memset(tss, 0, sizeof(*tss));
    gdt[1] = 0x00AF9A000000FFFFULL; /* 0x08: ring-0 code, long mode */
    gdt[2] = 0x00CF92000000FFFFULL; /* 0x10: ring-0 data */
    gdt[3] = 0x00CFF2000000FFFFULL; /* 0x18: ring-3 data */
    gdt[4] = 0x00AFFA000000FFFFULL; /* 0x20: ring-3 code */
    tss->rsp0 = stack_top;
    tss->ist[0] = (u64)(uintptr_t)(ist + IST1_REGION_BYTES);
    tss->iomap_base = (u16)sizeof(*tss);
    tss_set_descriptor_in(gdt, 5, (u64)(uintptr_t)tss, (u32)(sizeof(*tss) - 1u));

    if (vmm_guard_page((u64)(uintptr_t)ist) != 0) return -1;
    if (vmm_identity_mapped((u64)(uintptr_t)ist)) return -1;
    if (!vmm_identity_mapped((u64)(uintptr_t)(ist + YEE_PAGE_SIZE))) return -1;
    __asm__ volatile("" ::: "memory");
    g_ap_ist_ready[cpu_id] = 1u;
    return 0;
}

/* Load the calling AP's own GDT and TSS. Returns the loaded TR selector
 * (0x28) on success, or -1 if the table was not prepared or LTR failed. */
int gdt_ap_install(u32 cpu_id) {
    GdtPtr ptr;
    u16 selector = 0x28u;
    u16 tr = 0u;

    if (cpu_id == 0u || cpu_id >= PERCPU_MAX_CPUS || !g_ap_ist_ready[cpu_id]) {
        return -1;
    }
    ptr.limit = (u16)(sizeof(g_ap_gdt[cpu_id]) - 1u);
    ptr.base = (u64)(uintptr_t)&g_ap_gdt[cpu_id][0];
    gdt_load(&ptr);
    __asm__ volatile("ltr %0" : : "rm"(selector));
    __asm__ volatile("str %0" : "=r"(tr));
    if (tr != 0x28u) return -1;
    return (int)tr;
}

void gdt_init(void) {
    u16 selector = 0x28u;

    memset(&g_tss, 0, sizeof(g_tss));
    g_tss.ist[0] = (u64)(uintptr_t)&g_ist1_region[0] + sizeof(g_ist1_region);
    g_tss.iomap_base = (u16)sizeof(g_tss);

    g_gdt[0] = 0x0000000000000000ULL; /* null */
    g_gdt[1] = 0x00AF9A000000FFFFULL; /* 0x08: ring-0 code, long mode */
    g_gdt[2] = 0x00CF92000000FFFFULL; /* 0x10: ring-0 data */
    g_gdt[3] = 0x00CFF2000000FFFFULL; /* 0x18: ring-3 data */
    g_gdt[4] = 0x00AFFA000000FFFFULL; /* 0x20: ring-3 code */
    tss_set_descriptor_in(g_gdt, 5, (u64)(uintptr_t)&g_tss,
                          (u32)(sizeof(g_tss) - 1u));

    gdt_init_ap();
    __asm__ volatile("ltr %0" : : "rm"(selector));
}

void tss_set_rsp0(u64 rsp) {
    g_tss.rsp0 = rsp;
}

/* Update the ring-0 stack pointer in the calling CPU's TSS. Each CPU has its
 * own TSS, so a context switch on an AP must update that AP's TSS.rsp0. */
void gdt_set_rsp0_cpu(u32 cpu_id, u64 rsp) {
    if (cpu_id == 0u) {
        g_tss.rsp0 = rsp;
    } else if (cpu_id < PERCPU_MAX_CPUS) {
        g_ap_tss[cpu_id].tss.rsp0 = rsp;
    }
}

u64 gdt_ist_guard_va(void) {
    return (u64)(uintptr_t)&g_ist1_region[0];
}

u64 gdt_ap_ist_guard_va(u32 cpu_id) {
    if (cpu_id == 0u || cpu_id >= PERCPU_MAX_CPUS) return 0u;
    return (u64)(uintptr_t)&g_ap_ist1_region[cpu_id][0];
}

u64 gdt_ist_top_va(u32 cpu_id) {
    if (cpu_id == 0u) {
        return (u64)(uintptr_t)&g_ist1_region[0] + sizeof(g_ist1_region);
    }
    if (cpu_id >= PERCPU_MAX_CPUS) return 0u;
    return (u64)(uintptr_t)&g_ap_ist1_region[cpu_id][0] +
           sizeof(g_ap_ist1_region[cpu_id]);
}

int gdt_ap_ist_guards_ok(void) {
    u32 i;

    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        if (!g_ap_ist_ready[i]) continue;
        if (vmm_identity_mapped(gdt_ap_ist_guard_va(i))) return 0;
        if (!vmm_identity_mapped(gdt_ist_top_va(i) - YEE_PAGE_SIZE)) return 0;
    }
    return 1;
}
