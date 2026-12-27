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
static Spinlock g_vmm_lock = SPINLOCK_INIT;

extern u8 __text_start[], __text_end[];
extern u8 __rodata_start[], __rodata_end[];
extern u8 __data_start[], __data_end[];
extern u8 __bss_region_start[], __bss_end[];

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

/* Physical address of the kernel PML4 (the shared identity-map root). */
u64 vmm_kernel_pml4_phys(void) {
    return (u64)(uintptr_t)&g_pml4[0];
}

u64 vmm_identity_bytes(void) {
    return VMM_IDENTITY_GIB * 1024ULL * 1024ULL * 1024ULL;
}

static u64 page_down(u64 addr) {
    return addr & ~(YEE_PAGE_SIZE - 1ULL);
}

static u64 page_up(u64 addr) {
    return (addr + YEE_PAGE_SIZE - 1ULL) & ~(YEE_PAGE_SIZE - 1ULL);
}

/* Split one identity-map 2 MiB leaf into a 512-entry 4 KiB page table.
 * Existing splits are left unchanged. The caller reloads CR3 after edits. */
static int split_2m(u64 i3, u64 i2, u64 fill_flags) {
    u64 entry = g_pd[i3][i2];
    u64 page;
    u64 *pt;
    u64 base;
    u64 j;

    if ((entry & YEE_PTE_PRESENT) == 0u) return -1;
    if ((entry & YEE_PTE_PS) == 0u) return 0;
    page = pmm_alloc_page();
    if (page == 0u) return -1;
    pt = (u64 *)(uintptr_t)page;
    base = (i3 << 30) | (i2 << 21);
    for (j = 0; j < 512ULL; j++) {
        pt[j] = (base + (j << 12)) | (fill_flags & ~PTE_ADDR_MASK);
    }
    g_pd[i3][i2] = page | YEE_PTE_PRESENT | YEE_PTE_WRITE;
    return 0;
}

static u64 *identity_pt_entry(u64 va) {
    u64 e = g_pml4[0];
    u64 *pdpt, *pd, *pt;

    if ((e & YEE_PTE_PRESENT) == 0u) return (u64 *)0;
    pdpt = table_from_entry(e);
    e = pdpt[(va >> 30) & 0x1FFULL];
    if ((e & YEE_PTE_PRESENT) == 0u) return (u64 *)0;
    pd = table_from_entry(e);
    e = pd[(va >> 21) & 0x1FFULL];
    if ((e & (YEE_PTE_PRESENT | YEE_PTE_PS)) != YEE_PTE_PRESENT) return (u64 *)0;
    pt = table_from_entry(e);
    return &pt[(va >> 12) & 0x1FFULL];
}

/* Return the identity-map leaf flags for va (4 KiB PTE, or 2 MiB PDE flags). */
u64 vmm_identity_flags(u64 va) {
    u64 e = g_pml4[0];
    u64 *pdpt, *pd, *pt;

    if (va >= vmm_identity_bytes()) return 0u;
    if ((e & YEE_PTE_PRESENT) == 0u) return 0u;
    pdpt = table_from_entry(e);
    e = pdpt[(va >> 30) & 0x1FFULL];
    if ((e & YEE_PTE_PRESENT) == 0u) return 0u;
    pd = table_from_entry(e);
    e = pd[(va >> 21) & 0x1FFULL];
    if ((e & YEE_PTE_PRESENT) == 0u) return 0u;
    if ((e & YEE_PTE_PS) != 0u) return e;
    pt = table_from_entry(e);
    return pt[(va >> 12) & 0x1FFULL];
}

int vmm_identity_mapped(u64 va) {
    return (vmm_identity_flags(va) & YEE_PTE_PRESENT) != 0u;
}

/* Remove one 4 KiB identity page from the shared supervisor map. The physical
 * page stays owned by its owner (static BSS or PMM allocation). */
int vmm_guard_page(u64 va) {
    u64 nx = cpu_nx_active() ? YEE_PTE_NX : 0u;
    u64 i3, i2;
    u64 *pte;
    u64 flags;

    if ((va & (YEE_PAGE_SIZE - 1ULL)) != 0u || va >= vmm_identity_bytes()) return -1;
    flags = spin_lock_irqsave(&g_vmm_lock);
    i3 = (va >> 30) & 0x1FFULL;
    i2 = (va >> 21) & 0x1FFULL;
    if ((g_pd[i3][i2] & YEE_PTE_PRESENT) == 0u) {
        spin_unlock_irqrestore(&g_vmm_lock, flags);
        return -1;
    }
    if ((g_pd[i3][i2] & YEE_PTE_PS) != 0u) {
        if (split_2m(i3, i2, YEE_PTE_PRESENT | YEE_PTE_WRITE | nx) != 0) {
            spin_unlock_irqrestore(&g_vmm_lock, flags);
            return -1;
        }
        write_cr3(read_cr3());
    }
    pte = identity_pt_entry(va);
    if (pte == (u64 *)0) {
        spin_unlock_irqrestore(&g_vmm_lock, flags);
        return -1;
    }
    *pte = 0u;
    invlpg(va);
    /* Flush the stale translation on every online CPU sharing this map. */
    smp_tlb_shootdown(va);
    spin_unlock_irqrestore(&g_vmm_lock, flags);
    return 0;
}

/* Restore the normal supervisor RW/NX identity mapping for a page that was a
 * guard page. Dynamic kernel-stack guards use this before PMM free/reuse. */
int vmm_unguard_page(u64 va) {
    u64 nx = cpu_nx_active() ? YEE_PTE_NX : 0u;
    u64 *pte;
    u64 flags;

    if ((va & (YEE_PAGE_SIZE - 1ULL)) != 0u || va >= vmm_identity_bytes()) return -1;
    flags = spin_lock_irqsave(&g_vmm_lock);
    pte = identity_pt_entry(va);
    if (pte == (u64 *)0) {
        spin_unlock_irqrestore(&g_vmm_lock, flags);
        return -1;
    }
    *pte = page_down(va) | YEE_PTE_PRESENT | YEE_PTE_WRITE | nx;
    invlpg(va);
    smp_tlb_shootdown(va);
    spin_unlock_irqrestore(&g_vmm_lock, flags);
    return 0;
}

/* Map one reserved identity page as supervisor RX (read-only executable).
 * Used only for the low AP startup trampoline page; never creates a W+X
 * mapping. */
int vmm_make_identity_rx(u64 va) {
    u64 *pte;
    u64 flags;

    if ((va & (YEE_PAGE_SIZE - 1ULL)) != 0u || va >= vmm_identity_bytes()) return -1;
    flags = spin_lock_irqsave(&g_vmm_lock);
    pte = identity_pt_entry(va);
    if (pte == (u64 *)0) {
        spin_unlock_irqrestore(&g_vmm_lock, flags);
        return -1;
    }
    *pte = page_down(va) | YEE_PTE_PRESENT;
    invlpg(va);
    spin_unlock_irqrestore(&g_vmm_lock, flags);
    return 0;
}

/* Enforce kernel W^X over the whole 4 GiB identity map. Text is RX, rodata is
 * read-only NX, and kernel data/BSS plus all other supervisor RAM is RW/NX.
 * All 2 MiB leaves are split so no writable executable alias remains. */
int vmm_harden_kernel_image(void) {
    u64 nx = cpu_nx_active() ? YEE_PTE_NX : 0u;
    u64 default_flags = YEE_PTE_PRESENT | YEE_PTE_WRITE | nx;
    u64 text_lo = page_down((u64)(uintptr_t)__text_start);
    u64 text_hi = page_up((u64)(uintptr_t)__text_end);
    u64 ro_lo = page_down((u64)(uintptr_t)__rodata_start);
    u64 ro_hi = page_up((u64)(uintptr_t)__rodata_end);
    u64 data_lo = page_down((u64)(uintptr_t)__data_start);
    u64 data_hi = page_up((u64)(uintptr_t)__data_end);
    u64 bss_lo = page_down((u64)(uintptr_t)__bss_region_start);
    u64 bss_hi = page_up((u64)(uintptr_t)__bss_end);
    u64 i3, i2;
    u64 flags;

    if (text_lo >= bss_hi || bss_hi > vmm_identity_bytes()) return -1;
    flags = spin_lock_irqsave(&g_vmm_lock);

    /* Split all 2048 2 MiB identity regions. Regions touching the kernel image
     * start executable+write so the running text stays valid until the final
     * permission pass; all other regions become RW/NX immediately. */
    for (i3 = 0; i3 < VMM_PD_TABLES; i3++) {
        for (i2 = 0; i2 < 512ULL; i2++) {
            u64 base = (i3 << 30) | (i2 << 21);
            int image = (base < bss_hi && base + 0x200000ULL > text_lo);
            u64 fill = image ? (YEE_PTE_PRESENT | YEE_PTE_WRITE) : default_flags;
            if (split_2m(i3, i2, fill) != 0) {
                spin_unlock_irqrestore(&g_vmm_lock, flags);
                return -1;
            }
        }
    }

    /* Apply per-page permissions to every region that overlaps the image. */
    for (i3 = 0; i3 < VMM_PD_TABLES; i3++) {
        for (i2 = 0; i2 < 512ULL; i2++) {
            u64 base = (i3 << 30) | (i2 << 21);
            u64 *pt;
            u64 j;
            if (!(base < bss_hi && base + 0x200000ULL > text_lo)) continue;
            pt = table_from_entry(g_pd[i3][i2]);
            for (j = 0; j < 512ULL; j++) {
                u64 va = base + (j << 12);
                u64 flags;
                if (va >= text_lo && va < text_hi) {
                    flags = YEE_PTE_PRESENT; /* RX */
                } else if (va >= ro_lo && va < ro_hi) {
                    flags = YEE_PTE_PRESENT | nx; /* read-only, NX */
                } else if (va >= data_lo && va < data_hi) {
                    flags = YEE_PTE_PRESENT | YEE_PTE_WRITE | nx; /* RW, NX */
                } else if (va >= bss_lo && va < bss_hi) {
                    flags = YEE_PTE_PRESENT | YEE_PTE_WRITE | nx; /* RW, NX */
                } else {
                    flags = default_flags; /* low memory, padding, free RAM */
                }
                pt[j] = va | flags;
            }
        }
    }
    write_cr3(read_cr3());
    spin_unlock_irqrestore(&g_vmm_lock, flags);
    return 0;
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
