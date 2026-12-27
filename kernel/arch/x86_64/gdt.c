/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* YeeYeeOS kernel GDT. User selectors are reserved for the future ring-3 work. */
#include "kernel.h"

typedef struct PACKED {
    u16 limit;
    u64 base;
} GdtPtr;

static u64 g_gdt[5] __attribute__((aligned(16)));

void gdt_init(void) {
    GdtPtr ptr;

    g_gdt[0] = 0x0000000000000000ULL; /* null */
    g_gdt[1] = 0x00AF9A000000FFFFULL; /* 0x08: ring-0 code, long mode */
    g_gdt[2] = 0x00CF92000000FFFFULL; /* 0x10: ring-0 data */
    g_gdt[3] = 0x00AFFA000000FFFFULL; /* 0x18: ring-3 code (reserved) */
    g_gdt[4] = 0x00CFF2000000FFFFULL; /* 0x20: ring-3 data (reserved) */

    ptr.limit = (u16)(sizeof(g_gdt) - 1u);
    ptr.base = (u64)(uintptr_t)&g_gdt[0];
    gdt_load(&ptr);
}
