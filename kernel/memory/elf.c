/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Strict static ELF64 loader for YeeYeeOS ring-3 programs (0.3.0).
 * Accepts only little-endian x86-64 ET_EXEC files whose PT_LOAD segments fit
 * the 64 KiB user image window, have congruent file/virtual offsets, do not
 * overlap, and resolve the entry point inside an executable segment.
 */
#include "kernel.h"

#define ELF_HEADER_BYTES 64u
#define ELF_PHDR_BYTES   56u
#define ELF_PT_LOAD      1u
#define ELF_PF_X         0x1u
#define ELF_PF_W         0x2u
#define ELF_PF_R         0x4u
#define ELF_MAX_PHDRS    8u
#define ELF_MAX_LOAD_PAGES 16u

typedef struct PACKED {
    u8 ident[16];
    u16 type;
    u16 machine;
    u32 version;
    u64 entry;
    u64 phoff;
    u64 shoff;
    u32 flags;
    u16 ehsize;
    u16 phentsize;
    u16 phnum;
    u16 shentsize;
    u16 shnum;
    u16 shstrndx;
} Elf64Header;

typedef struct PACKED {
    u32 type;
    u32 flags;
    u64 offset;
    u64 vaddr;
    u64 paddr;
    u64 filesz;
    u64 memsz;
    u64 align;
} Elf64Phdr;

static int header_validate(const u8 *data, u64 size, Elf64Header *out) {
    Elf64Header h;
    u64 table_end;

    if (data == (const u8 *)0 || size < (u64)sizeof(Elf64Header)) return -1;
    memcpy(&h, data, sizeof(h));
    if (h.ident[0] != 0x7Fu || h.ident[1] != 'E' || h.ident[2] != 'L' || h.ident[3] != 'F') return -1;
    if (h.ident[4] != 2u || h.ident[5] != 1u || h.ident[6] != 1u) return -1; /* 64-bit, LE, v1 */
    if (h.type != 2u || h.machine != 62u || h.version != 1u) return -1;    /* ET_EXEC, x86-64 */
    if (h.ehsize != (u16)sizeof(Elf64Header) || h.phentsize != (u16)sizeof(Elf64Phdr)) return -1;
    if (h.phnum == 0u || h.phnum > ELF_MAX_PHDRS) return -1;
    if (h.phoff > size || h.phoff > UINT64_MAX - (u64)h.phnum * (u64)sizeof(Elf64Phdr)) return -1;
    table_end = h.phoff + (u64)h.phnum * (u64)sizeof(Elf64Phdr);
    if (table_end > size) return -1;
    if (h.entry == 0u) return -1;
    if (out != (Elf64Header *)0) *out = h;
    return 0;
}

static int range_overlap(u64 a_start, u64 a_end, u64 b_start, u64 b_end) {
    return a_start < b_end && b_start < a_end;
}

/* Validate and map an ELF64 image into a fresh user address space with an
 * RW/NX stack. On success writes the page-table root and entry point. */
int elf64_load_user_image(const u8 *data, u64 size, u64 **pml4_out, u64 *entry_out) {
    Elf64Header h;
    u64 page_starts[ELF_MAX_LOAD_PAGES];
    u64 page_counts[ELF_MAX_LOAD_PAGES];
    int page_segments = 0;
    int load_count = 0;
    int entry_ok = 0;
    u32 i;
    u64 *pml4 = (u64 *)0;

    if (header_validate(data, size, &h) != 0) return -1;
    if (pml4_out == (u64 **)0 || entry_out == (u64 *)0) return -1;

    /* First pass: validate every PT_LOAD and page ownership. */
    for (i = 0; i < (u32)h.phnum; i++) {
        Elf64Phdr p;
        u64 start, end, npages;
        int k;

        memcpy(&p, data + h.phoff + (u64)i * (u64)sizeof(Elf64Phdr), sizeof(p));
        if (p.type != ELF_PT_LOAD) continue;
        if (p.memsz == 0u || p.filesz > p.memsz) return -1;
        if ((p.flags & ~(ELF_PF_R | ELF_PF_W | ELF_PF_X)) != 0u) return -1;
        if (p.flags == 0u) return -1;
        if (p.offset > size || p.filesz > size - p.offset) return -1;
        if (p.vaddr < YEE_USER_BASE || p.memsz > YEE_USER_IMAGE_MAX) return -1;
        if (p.vaddr > YEE_USER_HEAP_START || p.memsz > YEE_USER_HEAP_START - p.vaddr) return -1;
        if ((p.vaddr & 0xFFFULL) != (p.offset & 0xFFFULL)) return -1;
        start = p.vaddr & ~0xFFFULL;
        end = (p.vaddr + p.memsz + 0xFFFULL) & ~0xFFFULL;
        if (end <= start || end > YEE_USER_HEAP_START) return -1;
        npages = (end - start) >> 12;
        if (npages == 0u || npages > (u64)ELF_MAX_LOAD_PAGES ||
            page_segments >= (int)ELF_MAX_LOAD_PAGES) return -1;
        for (k = 0; k < page_segments; k++) {
            u64 k_start = page_starts[k];
            u64 k_end = k_start + page_counts[k] * 0x1000ULL;
            if (range_overlap(start, end, k_start, k_end)) return -1;
        }
        page_starts[page_segments] = start;
        page_counts[page_segments] = npages;
        page_segments++;
        if ((p.flags & ELF_PF_X) != 0u && h.entry >= p.vaddr &&
            h.entry < p.vaddr + p.memsz) {
            entry_ok = 1;
        }
        load_count++;
    }
    if (load_count == 0 || !entry_ok) return -1;

    pml4 = vmm_create_user_address_space();
    if (pml4 == (u64 *)0) return -1;

    /* Second pass: allocate, copy, zero-fill, and map each segment page. */
    for (i = 0; i < (u32)h.phnum; i++) {
        Elf64Phdr p;
        u64 j;
        memcpy(&p, data + h.phoff + (u64)i * (u64)sizeof(Elf64Phdr), sizeof(p));
        if (p.type != ELF_PT_LOAD) continue;
        for (j = 0; j < ((p.vaddr & 0xFFFULL) + p.memsz + 0xFFFULL) / 0x1000ULL; j++) {
            u64 page_va = (p.vaddr & ~0xFFFULL) + (j << 12);
            u64 page_pa = pmm_alloc_page();
            u8 *dst;
            u64 copy_lo = page_va > p.vaddr ? page_va : p.vaddr;
            u64 file_end = p.vaddr + p.filesz;
            u64 page_end = page_va + 0x1000ULL;
            u64 copy_hi = page_end < file_end ? page_end : file_end;
            u64 flags = YEE_PTE_USER;
            if ((p.flags & ELF_PF_X) == 0u) flags |= YEE_PTE_NX;
            if ((p.flags & ELF_PF_W) != 0u) flags |= YEE_PTE_WRITE;

            if (page_pa == 0u) goto fail;
            dst = (u8 *)(uintptr_t)page_pa;
            memset(dst, 0, YEE_PAGE_SIZE);
            if (copy_hi > copy_lo) {
                memcpy(dst + (copy_lo - page_va),
                       data + p.offset + (copy_lo - p.vaddr),
                       (size_t)(copy_hi - copy_lo));
            }
            if (vmm_map_page(pml4, page_va, page_pa, flags) != 0) {
                pmm_free_page(page_pa);
                goto fail;
            }
        }
    }

    /* User stack: four RW/NX pages, with one unmapped guard page below. */
    {
        u64 page = pmm_alloc_pages(YEE_USER_STACK_PAGES);
        u64 j;
        if (page == 0u) goto fail;
        memset((void *)(uintptr_t)page, 0, (size_t)YEE_USER_STACK_BYTES);
        for (j = 0; j < YEE_USER_STACK_PAGES; j++) {
            u64 va = YEE_USER_STACK_TOP - YEE_USER_STACK_BYTES + (j << 12);
            if (vmm_map_page(pml4, va, page + (j << 12),
                             YEE_PTE_USER | YEE_PTE_WRITE | YEE_PTE_NX) != 0) {
                pmm_free_pages(page, YEE_USER_STACK_PAGES);
                goto fail;
            }
        }
    }

    *pml4_out = pml4;
    *entry_out = h.entry;
    return 0;

fail:
    vmm_destroy_user_address_space(pml4);
    return -1;
}

/* Deterministic malformed-header checks for QA. Does not map anything. */
int elf64_self_test(void) {
    u8 buf[ELF_HEADER_BYTES + ELF_PHDR_BYTES];
    Elf64Header h;
    int ok = 1;

    memset(&h, 0, sizeof(h));
    h.ident[0] = 0x7Fu; h.ident[1] = 'E'; h.ident[2] = 'L'; h.ident[3] = 'F';
    h.ident[4] = 2u; h.ident[5] = 1u; h.ident[6] = 1u;
    h.type = 2u; h.machine = 62u; h.version = 1u;
    h.entry = YEE_USER_BASE;
    h.ehsize = (u16)sizeof(Elf64Header);
    h.phentsize = (u16)sizeof(Elf64Phdr);
    h.phnum = 1u;
    h.phoff = ELF_HEADER_BYTES;
    memset(buf, 0, sizeof(buf));
    memcpy(buf, &h, sizeof(h));
    if (header_validate(buf, sizeof(buf), (Elf64Header *)0) != 0) ok = 0; /* valid header */
    if (header_validate(buf, sizeof(buf) - 1u, (Elf64Header *)0) == 0) ok = 0; /* truncated phdr */

    h.ident[0] = 'X';
    memcpy(buf, &h, sizeof(h));
    if (header_validate(buf, sizeof(buf), (Elf64Header *)0) == 0) ok = 0;
    h.ident[0] = 0x7Fu;
    h.machine = 3u;
    memcpy(buf, &h, sizeof(h));
    if (header_validate(buf, sizeof(buf), (Elf64Header *)0) == 0) ok = 0;
    h.machine = 62u;
    h.phnum = ELF_MAX_PHDRS + 1u;
    memcpy(buf, &h, sizeof(h));
    if (header_validate(buf, sizeof(buf), (Elf64Header *)0) == 0) ok = 0;
    h.phnum = 1u;
    h.ident[4] = 1u;
    memcpy(buf, &h, sizeof(h));
    if (header_validate(buf, sizeof(buf), (Elf64Header *)0) == 0) ok = 0;
    return ok;
}
