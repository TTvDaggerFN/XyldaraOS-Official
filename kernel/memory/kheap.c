/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Small first-fit kernel heap for phase 1. The heap owns a fixed run of
 * pages from the physical allocator and coalesces adjacent free blocks.
 * All heap operations take the leaf heap spinlock, so the heap is safe once
 * application processors start running tasks.
 */
#include "kernel.h"

#define KHEAP_PAGES 32u
#define KHEAP_BLOCK_MAGIC 0x5945454845415031ULL /* "YEEHEAP1" */

typedef struct KHeapBlock {
    u64 magic;
    u64 size;                    /* payload bytes */
    struct KHeapBlock *next;
    u32 used;
    u32 reserved;
} KHeapBlock;

static KHeapBlock *g_head;
static u64 g_heap_base;
static u64 g_capacity;
static Spinlock g_kheap_lock = SPINLOCK_INIT;

static u64 align16(u64 value) {
    return (value + 15ULL) & ~15ULL;
}

void kheap_init(void) {
    u64 base = pmm_alloc_pages(KHEAP_PAGES);
    g_head = (KHeapBlock *)0;
    g_heap_base = base;
    g_capacity = 0;

    if (base == 0u) return;
    g_capacity = KHEAP_PAGES * YEE_PAGE_SIZE;
    g_head = (KHeapBlock *)(uintptr_t)base;
    g_head->magic = KHEAP_BLOCK_MAGIC;
    g_head->size = g_capacity - sizeof(KHeapBlock);
    g_head->next = (KHeapBlock *)0;
    g_head->used = 0u;
    g_head->reserved = 0u;
}

void *kmalloc(size_t size) {
    KHeapBlock *block;
    u64 need;
    void *result = (void *)0;
    u64 flags;

    if (size == 0u || g_head == (KHeapBlock *)0) return (void *)0;
    need = align16((u64)size);
    if (need < (u64)size) return (void *)0;

    flags = spin_lock_irqsave(&g_kheap_lock);
    for (block = g_head; block != (KHeapBlock *)0; block = block->next) {
        if (block->used == 0u && block->size >= need) {
            /* Split if the remainder can hold a header plus a 16-byte payload. */
            if (block->size >= need + sizeof(KHeapBlock) + 16ULL) {
                KHeapBlock *split = (KHeapBlock *)((u8 *)(block + 1) + need);
                split->magic = KHEAP_BLOCK_MAGIC;
                split->size = block->size - need - sizeof(KHeapBlock);
                split->next = block->next;
                split->used = 0u;
                split->reserved = 0u;
                block->size = need;
                block->next = split;
            }
            block->used = 1u;
            result = (void *)(block + 1);
            break;
        }
    }
    spin_unlock_irqrestore(&g_kheap_lock, flags);
    return result;
}

void kfree(void *ptr) {
    KHeapBlock *block;
    u64 addr;
    u64 flags;

    if (ptr == (void *)0 || g_head == (KHeapBlock *)0) return;
    addr = (u64)(uintptr_t)ptr;
    if (addr < g_heap_base + sizeof(KHeapBlock) || addr >= g_heap_base + g_capacity) return;

    flags = spin_lock_irqsave(&g_kheap_lock);
    for (block = g_head; block != (KHeapBlock *)0; block = block->next) {
        if ((void *)(block + 1) == ptr) {
            if (block->magic != KHEAP_BLOCK_MAGIC || block->used == 0u) break;
            block->used = 0u;
            /* Coalesce forward through adjacent free blocks. */
            while (block->next != (KHeapBlock *)0 && block->next->used == 0u) {
                KHeapBlock *next = block->next;
                block->size += sizeof(KHeapBlock) + next->size;
                block->next = next->next;
            }
            break;
        }
    }
    spin_unlock_irqrestore(&g_kheap_lock, flags);
}

u64 kheap_capacity(void) {
    return g_capacity;
}

u64 kheap_used(void) {
    KHeapBlock *block;
    u64 used = 0;
    u64 flags = spin_lock_irqsave(&g_kheap_lock);
    for (block = g_head; block != (KHeapBlock *)0; block = block->next) {
        if (block->used != 0u) used += block->size;
    }
    spin_unlock_irqrestore(&g_kheap_lock, flags);
    return used;
}

u64 kheap_alloc_count(void) {
    KHeapBlock *block;
    u64 count = 0;
    u64 flags = spin_lock_irqsave(&g_kheap_lock);
    for (block = g_head; block != (KHeapBlock *)0; block = block->next) {
        if (block->used != 0u) count++;
    }
    spin_unlock_irqrestore(&g_kheap_lock, flags);
    return count;
}

int kheap_self_test(void) {
    u8 *a = (u8 *)kmalloc(64u);
    u8 *b = (u8 *)kmalloc(128u);
    u8 *c;
    int i;
    int ok = 1;

    if (a == (u8 *)0 || b == (u8 *)0 || a == b) return 0;
    for (i = 0; i < 64; i++) a[i] = (u8)(0x30 + i);
    for (i = 0; i < 128; i++) b[i] = (u8)(0x90 - i);
    for (i = 0; i < 64; i++) if (a[i] != (u8)(0x30 + i)) ok = 0;
    for (i = 0; i < 128; i++) if (b[i] != (u8)(0x90 - i)) ok = 0;

    kfree(a);
    c = (u8 *)kmalloc(48u);
    if (c != a) ok = 0; /* first-fit should reuse the freed block */
    if (c != (u8 *)0) {
        for (i = 0; i < 48; i++) c[i] = (u8)i;
        for (i = 0; i < 48; i++) if (c[i] != (u8)i) ok = 0;
    }
    if (b != (u8 *)0) kfree(b);
    if (c != (u8 *)0) kfree(c);
    if (kheap_used() != 0u) ok = 0;
    return ok;
}
