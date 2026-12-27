/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * SMP spinlocks (test-and-set) with owner diagnostics and IRQ-safe forms.
 * Locks store the owning logical CPU ID. The IRQ-safe form disables local
 * interrupts before acquiring the lock so an interrupt handler cannot
 * deadlock on a lock held by the interrupted kernel path. The probe counters
 * are atomic because IPI handlers on several CPUs update them during the
 * cross-CPU contention self-test.
 */
#include "kernel.h"
#include "io.h"

static Spinlock *volatile g_probe_lock;
static volatile u64 g_probe_checks;
static volatile u64 g_probe_busy;
static volatile u64 g_probe_acquired;

static void cpu_relax(void) {
    __asm__ volatile("pause" ::: "memory");
}

static int atomic_test_and_set(volatile u32 *word) {
    u32 old;
    __asm__ volatile("xchgl %0, %1"
                     : "=r"(old), "+m"(*word)
                     : "0"(1u)
                     : "memory");
    return old != 0u;
}

void spinlock_init(Spinlock *lock) {
    if (lock == (Spinlock *)0) return;
    lock->locked = 0u;
    lock->owner = SPINLOCK_NO_OWNER;
    __asm__ volatile("" ::: "memory");
}

void spin_lock(Spinlock *lock) {
    while (atomic_test_and_set(&lock->locked)) {
        while (lock->locked != 0u) {
            cpu_relax();
        }
    }
    lock->owner = percpu_current_id();
    __asm__ volatile("" ::: "memory");
}

int spin_trylock(Spinlock *lock) {
    if (atomic_test_and_set(&lock->locked)) return 0;
    lock->owner = percpu_current_id();
    __asm__ volatile("" ::: "memory");
    return 1;
}

void spin_unlock(Spinlock *lock) {
    lock->owner = SPINLOCK_NO_OWNER;
    __asm__ volatile("" ::: "memory");
    lock->locked = 0u;
    __asm__ volatile("" ::: "memory");
}

u64 spin_lock_irqsave(Spinlock *lock) {
    u64 flags = irq_save();
    spin_lock(lock);
    return flags;
}

void spin_unlock_irqrestore(Spinlock *lock, u64 flags) {
    spin_unlock(lock);
    irq_restore(flags);
}

/* Called from the timer IRQ path and from the cross-CPU IPI handler. When a
 * self-test arms the probe lock, trylock observes whether the lock is held. */
void spinlock_irq_probe(void) {
    Spinlock *lock = g_probe_lock;
    if (lock == (Spinlock *)0) return;
    __atomic_fetch_add(&g_probe_checks, 1ULL, __ATOMIC_RELAXED);
    if (spin_trylock(lock)) {
        __atomic_fetch_add(&g_probe_acquired, 1ULL, __ATOMIC_RELAXED);
        spin_unlock(lock);
    } else {
        __atomic_fetch_add(&g_probe_busy, 1ULL, __ATOMIC_RELAXED);
    }
}

int spinlock_self_test(void) {
    Spinlock lock = SPINLOCK_INIT;
    u64 flags;
    u64 spin;
    u64 busy;
    u64 acquired;
    u64 checks;
    u64 if_mask = 1ULL << 9;

    if (lock.locked != 0u || lock.owner != SPINLOCK_NO_OWNER) return 0;

    spin_lock(&lock);
    if (lock.locked != 1u || lock.owner != percpu_current_id()) {
        spin_unlock(&lock);
        return 0;
    }
    if (spin_trylock(&lock) != 0) {
        spin_unlock(&lock);
        return 0;
    }
    spin_unlock(&lock);
    if (lock.locked != 0u || lock.owner != SPINLOCK_NO_OWNER) return 0;

    if (spin_trylock(&lock) != 1) return 0;
    if (lock.owner != percpu_current_id()) {
        spin_unlock(&lock);
        return 0;
    }
    spin_unlock(&lock);

    /* This test runs with interrupts enabled after the timer is online. */
    if ((read_rflags() & if_mask) == 0u) return 0;
    flags = spin_lock_irqsave(&lock);
    if ((read_rflags() & if_mask) != 0u || lock.locked != 1u ||
        lock.owner != percpu_current_id()) {
        spin_unlock_irqrestore(&lock, flags);
        return 0;
    }
    if (spin_trylock(&lock) != 0) {
        spin_unlock_irqrestore(&lock, flags);
        return 0;
    }
    spin_unlock_irqrestore(&lock, flags);
    if ((read_rflags() & if_mask) == 0u || lock.locked != 0u ||
        lock.owner != SPINLOCK_NO_OWNER) {
        return 0;
    }

    /* Real IRQ contention on one CPU. Phase 1: hold the lock until a timer
     * IRQ probe fails to acquire it, then disarm probes while still holding
     * the lock so the counters are stable. Phase 2: release the lock, arm
     * probes again, and wait for a timer IRQ probe to acquire it. */
    __atomic_store_n(&g_probe_checks, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_probe_busy, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_probe_acquired, 0ULL, __ATOMIC_RELAXED);
    spin_lock(&lock);
    g_probe_lock = &lock;
    __asm__ volatile("" ::: "memory");
    for (spin = 0; spin < 100000000ULL &&
         __atomic_load_n(&g_probe_busy, __ATOMIC_ACQUIRE) == 0u; spin++) {
        cpu_relax();
    }
    g_probe_lock = (Spinlock *)0;
    __asm__ volatile("" ::: "memory");
    busy = __atomic_load_n(&g_probe_busy, __ATOMIC_ACQUIRE);
    spin_unlock(&lock);

    g_probe_lock = &lock;
    __asm__ volatile("" ::: "memory");
    for (spin = 0; spin < 100000000ULL &&
         __atomic_load_n(&g_probe_acquired, __ATOMIC_ACQUIRE) == 0u; spin++) {
        cpu_relax();
    }
    g_probe_lock = (Spinlock *)0;
    __asm__ volatile("" ::: "memory");
    acquired = __atomic_load_n(&g_probe_acquired, __ATOMIC_ACQUIRE);
    checks = __atomic_load_n(&g_probe_checks, __ATOMIC_ACQUIRE);

    if (spin_trylock(&lock) != 1) return 0;
    spin_unlock(&lock);
    if (busy == 0u || acquired == 0u) return 0;
    if (checks != busy + acquired) return 0;
    kprintf("YEEYEEOS_SPINLOCK_CONTENTION busy=%llu acquired=%llu checks=%llu\n",
            (unsigned long long)busy, (unsigned long long)acquired,
            (unsigned long long)checks);
    return 1;
}

/* Cross-CPU contention self-test. With bootstrap interrupts disabled (so the
 * BSP timer probe cannot run), hold the probe lock and send an IPI barrier.
 * Every AP's vector 48 handler runs the probe and must fail trylock. Release
 * the lock, send a second barrier, and every AP must then acquire it. */
int spinlock_xcpu_self_test(void) {
    Spinlock lock = SPINLOCK_INIT;
    u32 aps = smp_online_ap_count();
    u64 flags;
    u64 busy = 0u;
    u64 acquired = 0u;
    u64 checks = 0u;
    u64 checks2 = 0u;
    int ok = 1;

    if (aps == 0u) return 1;
    flags = irq_save();
    __atomic_store_n(&g_probe_checks, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_probe_busy, 0ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_probe_acquired, 0ULL, __ATOMIC_RELAXED);
    spin_lock(&lock);
    g_probe_lock = &lock;
    __asm__ volatile("" ::: "memory");
    if (smp_ipi_barrier() != 0) ok = 0;
    busy = __atomic_load_n(&g_probe_busy, __ATOMIC_ACQUIRE);
    checks = __atomic_load_n(&g_probe_checks, __ATOMIC_ACQUIRE);
    spin_unlock(&lock);
    if (ok && smp_ipi_barrier() != 0) ok = 0;
    acquired = __atomic_load_n(&g_probe_acquired, __ATOMIC_ACQUIRE);
    checks2 = __atomic_load_n(&g_probe_checks, __ATOMIC_ACQUIRE);
    g_probe_lock = (Spinlock *)0;
    __asm__ volatile("" ::: "memory");
    if (ok) {
        ok = (busy >= (u64)aps && acquired >= (u64)aps &&
              checks == busy && checks2 == busy + acquired);
    }
    if (ok) {
        kprintf("YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=%llu acquired=%llu checks=%llu cpus=%u\n",
                (unsigned long long)busy, (unsigned long long)acquired,
                (unsigned long long)checks2, (unsigned)(aps + 1u));
    } else {
        kprintf("YEEYEEOS_SPINLOCK_XCPU_CONTENTION result=FAIL busy=%llu acquired=%llu checks=%llu cpus=%u\n",
                (unsigned long long)busy, (unsigned long long)acquired,
                (unsigned long long)checks2, (unsigned)(aps + 1u));
    }
    irq_restore(flags);
    return ok;
}
