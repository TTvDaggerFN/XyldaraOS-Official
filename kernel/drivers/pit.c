/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* 8253/8254 programmable interval timer on IRQ0. */
#include "kernel.h"
#include "io.h"

#define PIT_BASE_HZ 1193182u
#define PIT_TARGET_HZ 100u

static volatile u64 g_ticks;
static Spinlock g_tick_lock = SPINLOCK_INIT;
static u64 g_hz = PIT_TARGET_HZ;

void pit_init(void) {
    u16 divisor = (u16)(PIT_BASE_HZ / PIT_TARGET_HZ);
    u64 flags = spin_lock_irqsave(&g_tick_lock);

    g_ticks = 0;
    spin_unlock_irqrestore(&g_tick_lock, flags);
    outb(0x43, 0x36); /* channel 0, lobyte/hibyte, mode 3, binary */
    outb(0x40, (u8)(divisor & 0xFFu));
    outb(0x40, (u8)(divisor >> 8));
}

void timer_tick(void) {
    u64 flags = spin_lock_irqsave(&g_tick_lock);
    __atomic_store_n(&g_ticks, g_ticks + 1ULL, __ATOMIC_RELEASE);
    spin_unlock_irqrestore(&g_tick_lock, flags);
}

void pit_irq(void) {
    timer_tick();
}

u64 pit_ticks(void) {
    u64 flags = spin_lock_irqsave(&g_tick_lock);
    u64 ticks = g_ticks;
    spin_unlock_irqrestore(&g_tick_lock, flags);
    return ticks;
}

/* Lock-free read for an AP calibrating before its GS-based CpuState exists. */
u64 pit_ticks_peek(void) {
    return __atomic_load_n(&g_ticks, __ATOMIC_ACQUIRE);
}

u64 pit_hz(void) {
    return g_hz;
}
