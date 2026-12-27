/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Checked user/kernel copy helpers (post-0.2.0 CPU-state hardening).
 * Every range is validated against the current process page tables before
 * touching it. When SMAP is active, stac/clac open a short AC window around
 * the copy so supervisor code can read or write user pages safely.
 */
#include "kernel.h"

static int user_range_ok(u64 user_ptr, size_t len, int write) {
    if (user_ptr > UINT64_MAX - (u64)len) return 0;
    return vmm_user_range_ok(sched_current_pml4(), user_ptr, (u64)len, write);
}

int copy_from_user(void *dst, u64 user_src, size_t len) {
    int smap;

    if (len == 0u) return 0;
    if (dst == (void *)0 || !user_range_ok(user_src, len, 0)) return -1;
    smap = cpu_smap_active();
    if (smap) __asm__ volatile("stac" ::: "memory");
    memcpy(dst, (const void *)(uintptr_t)user_src, len);
    if (smap) __asm__ volatile("clac" ::: "memory");
    return 0;
}

int copy_to_user(u64 user_dst, const void *src, size_t len) {
    int smap;

    if (len == 0u) return 0;
    if (src == (const void *)0 || !user_range_ok(user_dst, len, 1)) return -1;
    smap = cpu_smap_active();
    if (smap) __asm__ volatile("stac" ::: "memory");
    memcpy((void *)(uintptr_t)user_dst, src, len);
    if (smap) __asm__ volatile("clac" ::: "memory");
    return 0;
}
