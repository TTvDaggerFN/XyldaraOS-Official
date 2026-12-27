/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * SMP spinlock groundwork (test-and-set, single bootstrap CPU today).
 * Locks store the owning logical CPU ID for diagnostics. The IRQ-safe form
 * disables local interrupts before acquiring the lock so an interrupt handler
 * cannot deadlock on a lock held by the interrupted kernel path.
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

/* Called from the timer IRQ path. When a self-test arms the probe lock,
 * trylock observes whether the interrupted kernel context still holds it. */
void spinlock_irq_probe(void) {
    Spinlock *lock = g_probe_lock;
    if (lock == (Spinlock *)0) return;
    g_probe_checks++;
    if (spin_trylock(lock)) {
        g_probe_acquired++;
        spin_unlock(lock);
    } else {
        g_probe_busy++;
    }
}

int spinlock_self_test(void) {
    Spinlock lock = SPINLOCK_INIT;
    u64 flags;
    u64 spin;
    u64 busy;
    u64 acquired;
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

    /* Real IRQ contention on one CPU: hold the lock with interrupts enabled
     * until a timer IRQ runs the probe (trylock must fail), then release and
     * wait for a later timer IRQ probe to acquire it. */
    g_probe_checks = 0;
    g_probe_busy = 0;
    g_probe_acquired = 0;
    spin_lock(&lock);
    g_probe_lock = &lock;
    for (spin = 0; spin < 100000000ULL && g_probe_busy == 0u; spin++) {
        cpu_relax();
    }
    busy = g_probe_busy;
    spin_unlock(&lock);
    for (spin = 0; spin < 100000000ULL && g_probe_acquired == 0u; spin++) {
        cpu_relax();
    }
    g_probe_lock = (Spinlock *)0;
    acquired = g_probe_acquired;

    if (spin_trylock(&lock) != 1) return 0;
    spin_unlock(&lock);
    if (busy == 0u || acquired == 0u) return 0;
    if (g_probe_checks != g_probe_busy + g_probe_acquired) return 0;
    kprintf("YEEYEEOS_SPINLOCK_CONTENTION busy=%llu acquired=%llu checks=%llu\n",
            (unsigned long long)g_probe_busy,
            (unsigned long long)g_probe_acquired,
            (unsigned long long)g_probe_checks);
    return 1;
}
