/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * x86-64 paging (0.2.0).
 * Kernel: private 4-level tables that identity-map the first 4 GiB with 2 MiB
 * supervisor pages. User address spaces add 4 KiB user mappings at 512 GiB
 * (PML4 index 1) while sharing the supervisor-only low kernel mapping.
 */
#include "kernel.h"
#include "io.h"

#define VMM_IDENTITY_GIB 4ULL
#define VMM_PD_TABLES    VMM_IDENTITY_GIB /* one 512-entry PD per GiB */
#define PTE_ADDR_MASK    0x000FFFFFFFFFF000ULL

static u64 g_pml4[512] __attribute__((aligned(4096)));
static u64 g_pdpt[512] __attribute__((aligned(4096)));
static u64 g_pd[VMM_PD_TABLES][512] __attribute__((aligned(4096)));

static u64 *table_from_entry(u64 entry) {
    return (u64 *)(uintptr_t)(entry & PTE_ADDR_MASK);
}

int vmm_init_identity(void) {
    u64 i, j;
    u64 pml4_phys = (u64)(uintptr_t)&g_pml4[0];
    u64 pdpt_phys = (u64)(uintptr_t)&g_pdpt[0];

    memset(g_pml4, 0, sizeof(g_pml4));
    memset(g_pdpt, 0, sizeof(g_pdpt));
    memset(g_pd, 0, sizeof(g_pd));

    g_pml4[0] = pdpt_phys | 0x03ULL; /* present, writable, supervisor only */
    for (i = 0; i < VMM_IDENTITY_GIB; i++) {
        g_pdpt[i] = (u64)(uintptr_t)&g_pd[i][0] | 0x03ULL;
        for (j = 0; j < 512ULL; j++) {
            u64 phys = (i * 512ULL + j) * 0x200000ULL;
            /* present, writable, 2 MiB page, supervisor (U/S = 0). */
            g_pd[i][j] = phys | 0x83ULL;
        }
    }

    write_cr3(pml4_phys);
    return 0;
}

u64 vmm_current_cr3(void) {
    return read_cr3();
}

void vmm_load_cr3(u64 cr3) {
    write_cr3(cr3);
}

u64 vmm_cr3(void) {
    return read_cr3();
}

u64 vmm_identity_bytes(void) {
    return VMM_IDENTITY_GIB * 1024ULL * 1024ULL * 1024ULL;
}

static int alloc_table(u64 *entry) {
    u64 page = pmm_alloc_page();
    if (page == 0u) return -1;
    memset((void *)(uintptr_t)page, 0, YEE_PAGE_SIZE);
    *entry = page | YEE_PTE_PRESENT | YEE_PTE_WRITE | YEE_PTE_USER;
    return 0;
}

int vmm_unmap_page(u64 *pml4, u64 va) {
    u64 i4 = (va >> 39) & 0x1FFULL;
    u64 i3 = (va >> 30) & 0x1FFULL;
    u64 i2 = (va >> 21) & 0x1FFULL;
    u64 i1 = (va >> 12) & 0x1FFULL;
    u64 *pdpt, *pd, *pt;
    u64 e;

    if ((va & 0xFFFULL) != 0u || i4 == 0u) return -1;
    e = pml4[i4];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return -1;
    pdpt = table_from_entry(e);
    e = pdpt[i3];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return -1;
    pd = table_from_entry(e);
    e = pd[i2];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return -1;
    pt = table_from_entry(e);
    e = pt[i1];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return -1;
    pt[i1] = 0u;
    invlpg(va);
    pmm_free_page(e & PTE_ADDR_MASK);
    return 0;
}

u64 vmm_clone_user_address_space(u64 *src) {
    u64 *dst;
    u64 i4, i3, i2, i1;

    if (src == (u64 *)0) return 0u;
    dst = vmm_create_user_address_space();
    if (dst == (u64 *)0) return 0u;
    for (i4 = 1; i4 < 512ULL; i4++) {
        u64 e4 = src[i4];
        u64 *pdpt;
        if ((e4 & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) continue;
        pdpt = table_from_entry(e4);
        for (i3 = 0; i3 < 512ULL; i3++) {
            u64 e3 = pdpt[i3];
            u64 *pd;
            if ((e3 & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) continue;
            if ((e3 & YEE_PTE_PS) != 0u) continue;
            pd = table_from_entry(e3);
            for (i2 = 0; i2 < 512ULL; i2++) {
                u64 e2 = pd[i2];
                u64 *pt;
                if ((e2 & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) continue;
                if ((e2 & YEE_PTE_PS) != 0u) continue;
                pt = table_from_entry(e2);
                for (i1 = 0; i1 < 512ULL; i1++) {
                    u64 leaf = pt[i1];
                    u64 pa, copy;
                    u64 va = (i4 << 39) | (i3 << 30) | (i2 << 21) | (i1 << 12);
                    if ((leaf & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) continue;
                    pa = leaf & PTE_ADDR_MASK;
                    copy = pmm_alloc_page();
                    if (copy == 0u) goto fail;
                    memcpy((void *)(uintptr_t)copy, (const void *)(uintptr_t)pa, YEE_PAGE_SIZE);
                    if (vmm_map_page(dst, va, copy, leaf & ~PTE_ADDR_MASK) != 0) {
                        pmm_free_page(copy);
                        goto fail;
                    }
                }
            }
        }
    }
    return (u64)(uintptr_t)dst;

fail:
    vmm_destroy_user_address_space(dst);
    return 0u;
}

int vmm_map_page(u64 *pml4, u64 va, u64 pa, u64 flags) {
    u64 i4 = (va >> 39) & 0x1FFULL;
    u64 i3 = (va >> 30) & 0x1FFULL;
    u64 i2 = (va >> 21) & 0x1FFULL;
    u64 i1 = (va >> 12) & 0x1FFULL;
    u64 *pdpt, *pd, *pt;

    if ((va & 0xFFFULL) != 0u || (pa & 0xFFFULL) != 0u) return -1;
    if (i4 == 0u) return -1; /* PML4[0] is the supervisor kernel map */
    if (!cpu_nx_active()) flags &= ~YEE_PTE_NX;

    if ((pml4[i4] & YEE_PTE_PRESENT) == 0u) {
        if (alloc_table(&pml4[i4]) != 0) return -1;
    }
    pdpt = table_from_entry(pml4[i4]);
    if ((pdpt[i3] & YEE_PTE_PRESENT) == 0u) {
        if (alloc_table(&pdpt[i3]) != 0) return -1;
    }
    pd = table_from_entry(pdpt[i3]);
    if ((pd[i2] & YEE_PTE_PRESENT) == 0u) {
        if (alloc_table(&pd[i2]) != 0) return -1;
    }
    pt = table_from_entry(pd[i2]);
    if ((pt[i1] & YEE_PTE_PRESENT) != 0u) return -1; /* no overwrite */

    pt[i1] = (pa & PTE_ADDR_MASK) | (flags & ~PTE_ADDR_MASK) |
             YEE_PTE_PRESENT | YEE_PTE_USER;
    return 0;
}

static u64 walk_leaf(u64 *pml4, u64 va) {
    u64 e;
    u64 *pdpt, *pd, *pt;

    e = pml4[(va >> 39) & 0x1FFULL];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return 0u;
    pdpt = table_from_entry(e);
    e = pdpt[(va >> 30) & 0x1FFULL];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return 0u;
    if ((e & YEE_PTE_PS) != 0u) return 0u;
    pd = table_from_entry(e);
    e = pd[(va >> 21) & 0x1FFULL];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return 0u;
    if ((e & YEE_PTE_PS) != 0u) return 0u;
    pt = table_from_entry(e);
    e = pt[(va >> 12) & 0x1FFULL];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_USER)) != (YEE_PTE_PRESENT | YEE_PTE_USER)) return 0u;
    return e;
}

int vmm_user_range_ok(u64 *pml4, u64 va, u64 len, int write) {
    u64 end, page;

    if (pml4 == (u64 *)0) return 0;
    if (len == 0u) return 1;
    if (va > UINT64_MAX - len) return 0;
    end = va + len;
    if (va < YEE_USER_BASE || end > YEE_USER_BASE + YEE_USER_REGION_SIZE || end <= va) return 0;

    for (page = va & ~0xFFFULL; page < end; page += 0x1000ULL) {
        u64 leaf = walk_leaf(pml4, page);
        if (leaf == 0u) return 0;
        if (write && (leaf & YEE_PTE_WRITE) == 0u) return 0;
        if (page + 0x1000ULL < page) return 0;
    }
    return 1;
}

u64 *vmm_create_user_address_space(void) {
    u64 page = pmm_alloc_page();
    u64 *pml4;

    if (page == 0u) return (u64 *)0;
    pml4 = (u64 *)(uintptr_t)page;
    memset(pml4, 0, YEE_PAGE_SIZE);
    pml4[0] = g_pml4[0]; /* share the supervisor-only low kernel identity map */
    return pml4;
}

void vmm_destroy_user_address_space(u64 *pml4) {
    u64 i4, i3, i2, i1;

    if (pml4 == (u64 *)0) return;
    for (i4 = 1; i4 < 512ULL; i4++) {
        u64 e4 = pml4[i4];
        u64 *pdpt;
        if ((e4 & YEE_PTE_PRESENT) == 0u) continue;
        pdpt = table_from_entry(e4);
        for (i3 = 0; i3 < 512ULL; i3++) {
            u64 e3 = pdpt[i3];
            u64 *pd;
            if ((e3 & YEE_PTE_PRESENT) == 0u) continue;
            pd = table_from_entry(e3);
            for (i2 = 0; i2 < 512ULL; i2++) {
                u64 e2 = pd[i2];
                u64 *pt;
                if ((e2 & YEE_PTE_PRESENT) == 0u) continue;
                pt = table_from_entry(e2);
                for (i1 = 0; i1 < 512ULL; i1++) {
                    if ((pt[i1] & YEE_PTE_PRESENT) != 0u) {
                        pmm_free_page(pt[i1] & PTE_ADDR_MASK);
                    }
                }
                pmm_free_page(e2 & PTE_ADDR_MASK);
            }
            pmm_free_page(e3 & PTE_ADDR_MASK);
        }
        pmm_free_page(e4 & PTE_ADDR_MASK);
    }
    pmm_free_page((u64)(uintptr_t)pml4);
}
