/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS x86-64 GDT and TSS (0.2.0).
 * Layout:
 *   0x00 null
 *   0x08 ring-0 code        (SYSCALL loads this)
 *   0x10 ring-0 data        (SYSCALL loads this)
 *   0x18 ring-3 data        (SYSRET loads base+8, RPL 3)
 *   0x20 ring-3 code        (SYSRET loads base+16, RPL 3)
 *   0x28 16-byte TSS descriptor
 * STAR[63:48] = 0x10 gives SYSRET SS=0x1B and CS=0x23.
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

static u64 g_gdt[7] __attribute__((aligned(16)));
static Tss g_tss __attribute__((aligned(16)));
/* Page-aligned IST1 region: first 4 KiB is an unmapped guard page, second
 * 4 KiB is the double-fault IST stack. */
static u8 g_ist1_region[8192] __attribute__((aligned(4096)));

static void tss_set_descriptor(int index, u64 base, u32 limit) {
    u64 low = 0;

    low |= (u64)(limit & 0xFFFFu);
    low |= (base & 0xFFFFFFULL) << 16;
    low |= 0x89ULL << 40; /* present, DPL 0, 64-bit available TSS */
    low |= ((u64)(limit >> 16) & 0xFULL) << 48;
    low |= ((base >> 24) & 0xFFULL) << 56;
    g_gdt[index] = low;
    g_gdt[index + 1] = (base >> 32) & 0xFFFFFFFFULL;
}

/* Load the shared kernel GDT on an application processor. APs do not load
 * the BSP TSS; ring-3 and IST setup stay on the bootstrap CPU for now. */
void gdt_init_ap(void) {
    GdtPtr ptr;

    ptr.limit = (u16)(sizeof(g_gdt) - 1u);
    ptr.base = (u64)(uintptr_t)&g_gdt[0];
    gdt_load(&ptr);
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
    tss_set_descriptor(5, (u64)(uintptr_t)&g_tss, (u32)(sizeof(g_tss) - 1u));

    gdt_init_ap();
    __asm__ volatile("ltr %0" : : "r"(selector));
}

void tss_set_rsp0(u64 rsp) {
    g_tss.rsp0 = rsp;
}

u64 gdt_ist_guard_va(void) {
    return (u64)(uintptr_t)&g_ist1_region[0];
}
