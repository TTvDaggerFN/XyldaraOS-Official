/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Phase-1 x86-64 paging bootstrap.
 * Builds a private 4-level page table hierarchy and identity-maps the first
 * 4 GiB with 2 MiB pages. This lets the kernel replace the firmware page
 * tables before the physical page allocator starts handing out memory.
 */
#include "kernel.h"

#define VMM_IDENTITY_GIB 4ULL
#define VMM_PD_TABLES    VMM_IDENTITY_GIB /* one 512-entry PD per GiB */

static u64 g_pml4[512] __attribute__((aligned(4096)));
static u64 g_pdpt[512] __attribute__((aligned(4096)));
static u64 g_pd[VMM_PD_TABLES][512] __attribute__((aligned(4096)));

static inline u64 read_cr3(void) {
    u64 value;
    __asm__ volatile("mov %%cr3, %0" : "=r"(value));
    return value;
}

static inline void write_cr3(u64 value) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(value) : "memory");
}

int vmm_init_identity(void) {
    u64 i, j;
    u64 first_2m = 0x00000000ULL;
    u64 pml4_phys = (u64)(uintptr_t)&g_pml4[0];
    u64 pdpt_phys = (u64)(uintptr_t)&g_pdpt[0];

    memset(g_pml4, 0, sizeof(g_pml4));
    memset(g_pdpt, 0, sizeof(g_pdpt));
    memset(g_pd, 0, sizeof(g_pd));

    g_pml4[0] = pdpt_phys | 0x03ULL; /* present, writable */
    for (i = 0; i < VMM_IDENTITY_GIB; i++) {
        g_pdpt[i] = (u64)(uintptr_t)&g_pd[i][0] | 0x03ULL;
        for (j = 0; j < 512ULL; j++) {
            u64 phys = first_2m + ((i * 512ULL + j) * 0x200000ULL);
            /* present, writable, 2 MiB page. NX and cache attributes are phase 2. */
            g_pd[i][j] = phys | 0x83ULL;
        }
    }

    write_cr3(pml4_phys);
    return 0;
}

u64 vmm_cr3(void) {
    return read_cr3();
}

u64 vmm_identity_bytes(void) {
    return VMM_IDENTITY_GIB * 1024ULL * 1024ULL * 1024ULL;
}
