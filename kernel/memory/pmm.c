/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Physical page allocator backed by the UEFI memory map.
 * Tracks the low 4 GiB with one bit per 4 KiB page. Higher RAM is reported
 * only through the boot map and is not yet allocatable in phase 1.
 */
#include "kernel.h"

#define MAX_TRACKED_PAGES (1048576ULL)           /* 4 GiB at 4 KiB pages */
#define BITMAP_BYTES      (MAX_TRACKED_PAGES / 8ULL)
#define LOW_RESERVED_END  0x100000ULL            /* first 1 MiB */

typedef struct PACKED {
    u32 type;
    u32 pad;
    u64 phys;
    u64 virt;
    u64 pages;
    u64 attributes;
} EfiDesc;

static u8 g_bitmap[BITMAP_BYTES] __attribute__((aligned(16)));
static u64 g_max_page;
static u64 g_tracked_pages;
static u64 g_free_pages;
static u64 g_usable_bytes_low;
static u64 g_reserved_kernel_start;
static u64 g_reserved_kernel_end;
static u64 g_reserved_fb_start;
static u64 g_reserved_fb_end;
static Spinlock g_pmm_lock = SPINLOCK_INIT;

static inline int bit_test(u64 page) {
    return (int)((g_bitmap[page >> 3] >> (page & 7u)) & 1u);
}

static inline void bit_set(u64 page) {
    g_bitmap[page >> 3] |= (u8)(1u << (page & 7u));
}

static inline void bit_clear(u64 page) {
    g_bitmap[page >> 3] &= (u8)~(u8)(1u << (page & 7u));
}

static int usable_type(u32 type) {
    return (type >= 1u && type <= 4u) || type == 7u;
}

/* Mark a range as used. Only pages that were free are removed from the count. */
static void reserve_range(u64 start, u64 end) {
    u64 first, last, page;

    if (end <= start) return;
    first = start >> 12;
    last = (end + YEE_PAGE_SIZE - 1ULL) >> 12;
    if (first >= g_max_page) return;
    if (last > g_max_page) last = g_max_page;
    for (page = first; page < last; page++) {
        if (!bit_test(page)) {
            bit_set(page);
            if (g_free_pages > 0u) g_free_pages--;
        }
    }
}

static int is_static_reserved(u64 addr) {
    if (addr < LOW_RESERVED_END) return 1;
    if (addr >= g_reserved_kernel_start && addr < g_reserved_kernel_end) return 1;
    if (addr >= g_reserved_fb_start && addr < g_reserved_fb_end) return 1;
    return 0;
}

void pmm_init(BootInfo *bi) {
    u64 count, i;
    u64 desc_size;
    const u8 *map;

    memset(g_bitmap, 0xFF, sizeof(g_bitmap));
    g_max_page = 0;
    g_tracked_pages = 0;
    g_free_pages = 0;
    g_usable_bytes_low = 0;
    g_reserved_kernel_start = bi->kernel_phys_base;
    g_reserved_kernel_end = bi->kernel_phys_base + bi->kernel_size;
    g_reserved_fb_start = bi->fb_base;
    g_reserved_fb_end = bi->fb_base + bi->fb_size;

    if (bi->memmap_desc_size < 40u || bi->memmap_addr == 0u) {
        return;
    }
    desc_size = bi->memmap_desc_size;
    count = bi->memmap_size / desc_size;
    map = (const u8 *)(uintptr_t)bi->memmap_addr;

    for (i = 0; i < count; i++) {
        EfiDesc d;
        u64 start_page, end_page, usable_pages, p;
        memset(&d, 0, sizeof(d));
        memcpy(&d, map + i * desc_size, sizeof(d));
        if (!usable_type(d.type)) continue;
        if (d.pages == 0u) continue;
        if (d.phys + d.pages * YEE_PAGE_SIZE < d.phys) continue;

        start_page = d.phys >> 12;
        end_page = (d.phys + d.pages * YEE_PAGE_SIZE) >> 12;
        if (start_page >= MAX_TRACKED_PAGES) continue;
        if (end_page > MAX_TRACKED_PAGES) end_page = MAX_TRACKED_PAGES;
        if (end_page <= start_page) continue;

        usable_pages = end_page - start_page;
        for (p = start_page; p < end_page; p++) {
            bit_clear(p);
        }
        g_free_pages += usable_pages;
        g_tracked_pages += usable_pages;
        g_usable_bytes_low += usable_pages * YEE_PAGE_SIZE;
        if (end_page > g_max_page) g_max_page = end_page;
    }

    /* Never allocate over firmware low memory, the kernel, or the framebuffer. */
    reserve_range(0u, LOW_RESERVED_END);
    reserve_range(g_reserved_kernel_start, g_reserved_kernel_end);
    if (bi->fb_size != 0u) {
        reserve_range(g_reserved_fb_start, g_reserved_fb_end);
    }
}

u64 pmm_alloc_pages(u64 count) {
    u64 page = 1u;
    u64 flags = spin_lock_irqsave(&g_pmm_lock);

    if (count == 0u || count > g_max_page || count > g_free_pages) {
        spin_unlock_irqrestore(&g_pmm_lock, flags);
        return 0u;
    }

    while (page + count <= g_max_page) {
        u64 run = 0;
        while (run < count && page + run < g_max_page && !bit_test(page + run)) {
            run++;
        }
        if (run == count) {
            u64 i;
            for (i = 0; i < count; i++) {
                bit_set(page + i);
            }
            g_free_pages -= count;
            spin_unlock_irqrestore(&g_pmm_lock, flags);
            return page * YEE_PAGE_SIZE;
        }
        page += run + 1u;
    }
    spin_unlock_irqrestore(&g_pmm_lock, flags);
    return 0u;
}

u64 pmm_alloc_page(void) {
    return pmm_alloc_pages(1u);
}

void pmm_free_pages(u64 addr, u64 count) {
    u64 first, i;
    u64 flags;

    if (count == 0u || (addr & (YEE_PAGE_SIZE - 1ULL)) != 0u) return;
    flags = spin_lock_irqsave(&g_pmm_lock);
    first = addr >> 12;
    if (first == 0u || first >= g_max_page || first + count > g_max_page) {
        spin_unlock_irqrestore(&g_pmm_lock, flags);
        return;
    }

    for (i = 0; i < count; i++) {
        u64 page = first + i;
        u64 page_addr = page * YEE_PAGE_SIZE;
        if (is_static_reserved(page_addr)) continue;
        if (bit_test(page)) {
            bit_clear(page);
            g_free_pages++;
        }
    }
    spin_unlock_irqrestore(&g_pmm_lock, flags);
}

void pmm_free_page(u64 addr) {
    pmm_free_pages(addr, 1u);
}

u64 pmm_free_pages_count(void) {
    u64 flags = spin_lock_irqsave(&g_pmm_lock);
    u64 count = g_free_pages;
    spin_unlock_irqrestore(&g_pmm_lock, flags);
    return count;
}

u64 pmm_tracked_pages(void) {
    u64 flags = spin_lock_irqsave(&g_pmm_lock);
    u64 count = g_tracked_pages;
    spin_unlock_irqrestore(&g_pmm_lock, flags);
    return count;
}

u64 pmm_usable_bytes(void) {
    return g_usable_bytes_low;
}

u64 pmm_peak_physical(void) {
    return g_max_page * YEE_PAGE_SIZE;
}

int pmm_self_test(void) {
    u64 page = pmm_alloc_page();
    u64 again;
    volatile u8 *mem;
    int i;
    int ok = 1;

    if (page == 0u || (page & (YEE_PAGE_SIZE - 1ULL)) != 0u) return 0;
    mem = (volatile u8 *)(uintptr_t)page;
    for (i = 0; i < 256; i++) {
        mem[i] = (u8)(i ^ 0xA5);
    }
    for (i = 0; i < 256; i++) {
        if (mem[i] != (u8)(i ^ 0xA5)) {
            ok = 0;
            break;
        }
    }
    pmm_free_page(page);
    again = pmm_alloc_page();
    if (again != page) ok = 0;
    if (again != 0u) pmm_free_page(again);
    return ok;
}
