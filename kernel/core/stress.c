/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Sustained cross-CPU stress self-test (0.3.0 QA).
 *
 * The shell `stress` command drives several rounds of real work on every
 * online CPU. During each round the bootstrap CPU broadcasts a vector 48 IPI
 * whose handlers run the stress worker before acknowledging the IPI sequence;
 * the bootstrap CPU runs the same worker while it holds the IPI request lock.
 * Each worker iteration takes a shared spinlock, allocates/writes/verifies/
 * frees a physical page through the PMM lock, and allocates/writes/verifies/
 * frees 64 bytes through the kernel heap lock. After every round the driver
 * guards and unguards a dedicated scratch page, which exercises the VMM guard
 * lock and sends TLB shootdown IPIs to every other CPU. All work is bounded
 * and all allocations are returned before the command reports its result.
 */
#include "kernel.h"
#include "io.h"

#define STRESS_ROUNDS       32u
#define STRESS_ITERS        24u
#define STRESS_GUARD_CYCLES 2u

static Spinlock g_stress_lock = SPINLOCK_INIT;
static volatile u64 g_stress_lock_ops;
static volatile u64 g_stress_pmm_ops;
static volatile u64 g_stress_heap_ops;
static volatile u64 g_stress_fail;

static void stress_fail(void) {
    __atomic_fetch_add(&g_stress_fail, 1ULL, __ATOMIC_RELAXED);
}

void smp_stress_worker(u32 iters) {
    u32 cpu = percpu_current_id();
    u32 i;

    for (i = 0u; i < iters; i++) {
        u64 flags = spin_lock_irqsave(&g_stress_lock);
        __atomic_fetch_add(&g_stress_lock_ops, 1ULL, __ATOMIC_RELAXED);
        spin_unlock_irqrestore(&g_stress_lock, flags);

        {
            u64 page = pmm_alloc_page();
            if (page == 0u) {
                stress_fail();
            } else {
                volatile u8 *p = (volatile u8 *)(uintptr_t)page;
                u8 a = (u8)(0x5Au ^ (u8)cpu);
                u8 b = (u8)(i ^ 0xA5u);
                int ok = 1;
                p[0] = a;
                p[YEE_PAGE_SIZE - 1u] = b;
                __asm__ volatile("" ::: "memory");
                if (p[0] != a || p[YEE_PAGE_SIZE - 1u] != b) ok = 0;
                pmm_free_page(page);
                if (ok) {
                    __atomic_fetch_add(&g_stress_pmm_ops, 1ULL, __ATOMIC_RELAXED);
                } else {
                    stress_fail();
                }
            }
        }

        {
            u8 *mem = (u8 *)kmalloc(64u);
            if (mem == (u8 *)0) {
                stress_fail();
            } else {
                u32 j;
                int ok = 1;
                for (j = 0u; j < 64u; j++) {
                    mem[j] = (u8)(cpu * 16u + i + j);
                }
                __asm__ volatile("" ::: "memory");
                for (j = 0u; j < 64u; j++) {
                    if (mem[j] != (u8)(cpu * 16u + i + j)) ok = 0;
                }
                kfree(mem);
                if (ok) {
                    __atomic_fetch_add(&g_stress_heap_ops, 1ULL, __ATOMIC_RELAXED);
                } else {
                    stress_fail();
                }
            }
        }
    }
}

int smp_stress_test(void) {
    u32 workers = percpu_online_count();
    u32 aps = smp_online_ap_count();
    u64 expected = (u64)workers * (u64)STRESS_ROUNDS * (u64)STRESS_ITERS;
    u64 guard_expected = (u64)STRESS_ROUNDS * (u64)STRESS_GUARD_CYCLES * 2ULL;
    u64 flags;
    u64 scratch;
    u64 guard_ops = 0u;
    int guarded = 0;
    int ok = 1;
    u32 i, g;

    if (workers == 0u || aps + 1u != workers) ok = 0;
    flags = irq_save();
    __atomic_store_n(&g_stress_lock_ops, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stress_pmm_ops, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stress_heap_ops, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_stress_fail, 0ULL, __ATOMIC_RELAXED);

    scratch = ok ? pmm_alloc_page() : 0u;
    if (ok && scratch == 0u) ok = 0;

    for (i = 0u; ok && i < STRESS_ROUNDS; i++) {
        if (smp_stress_ipi_all(STRESS_ITERS) != 0) {
            ok = 0;
            break;
        }
        for (g = 0u; ok && g < STRESS_GUARD_CYCLES; g++) {
            if (vmm_guard_page(scratch) != 0) {
                ok = 0;
                break;
            }
            guarded = 1;
            guard_ops++;
            if (vmm_unguard_page(scratch) != 0) {
                ok = 0;
                break;
            }
            guarded = 0;
            guard_ops++;
        }
    }

    if (scratch != 0u) {
        if (guarded) (void)vmm_unguard_page(scratch);
        pmm_free_page(scratch);
    }

    {
        u64 lock_ops = __atomic_load_n(&g_stress_lock_ops, __ATOMIC_ACQUIRE);
        u64 pmm_ops = __atomic_load_n(&g_stress_pmm_ops, __ATOMIC_ACQUIRE);
        u64 heap_ops = __atomic_load_n(&g_stress_heap_ops, __ATOMIC_ACQUIRE);
        u64 failures = __atomic_load_n(&g_stress_fail, __ATOMIC_ACQUIRE);

        if (lock_ops != expected || pmm_ops != expected ||
            heap_ops != expected || guard_ops != guard_expected ||
            failures != 0u) {
            ok = 0;
        }
        kprintf("YEEYEEOS_SMP_STRESS result=%s cpus=%u rounds=%u lock_ops=%llu pmm_ops=%llu heap_ops=%llu guard_ops=%llu fail=%llu\n",
                ok ? "PASS" : "FAIL", (unsigned)workers,
                (unsigned)STRESS_ROUNDS, (unsigned long long)lock_ops,
                (unsigned long long)pmm_ops, (unsigned long long)heap_ops,
                (unsigned long long)guard_ops, (unsigned long long)failures);
    }
    irq_restore(flags);
    return ok;
}
