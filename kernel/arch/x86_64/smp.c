/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Application-processor startup (INIT/SIPI) and SMP boot self-test.
 *
 * The bootstrap CPU copies the low trampoline blob to physical 0x8000 and
 * maps that reserved page RX (read-only executable); parameters live in the
 * reserved RW/NX page at 0x9000. Each MADT-registered AP gets a guarded PMM
 * stack, its own GDT/TSS/IST1 table, an INIT IPI, a SIPI for vector 0x08,
 * and up to two SIPI attempts. The AP executes the trampoline, enters long
 * mode with the kernel PML4, loads the shared IDT, installs its own GDT/TSS
 * (TR selector 0x28) and GS-based CpuState, enables its own FPU/AVX/SMEP/SMAP
 * state, its own SYSCALL MSRs, calibrates its own LAPIC timer against the
 * global 100 Hz system tick, starts its own periodic timer (vector 32) at the
 * measured rate, marks its own slot online, and enters the scheduler idle
 * loop. Idle APs pull READY ring-3 tasks from the shared run queue; kernel
 * tasks (shell, idle, kworker) stay on the bootstrap CPU. Vector 48 delivers
 * fixed-delivery IPIs to every other online CPU for TLB shootdowns after
 * shared kernel guard-page changes and for the cross-CPU spinlock contention
 * self-test. Vector 49 is a reschedule IPI: scheduler wake paths send it to
 * idle APs so they pull new READY user tasks at once instead of waiting for
 * their next timer tick. Vector 50 is a synchronous call-function IPI: an
 * initiator runs a short callback on one other or every other online CPU in
 * interrupt context and waits for completion. The global system tick counter
 * is still driven by the bootstrap CPU only; AP timers provide per-CPU slices
 * and wake idle APs.
 */
#include "kernel.h"
#include "io.h"

#define AP_TRAMPOLINE_ADDR       0x8000ULL
#define AP_TRAMPOLINE_VECTOR     0x08u
#define AP_PARAM_ADDR            0x9000ULL
#define AP_TEMP_GDT_ADDR         0x9100ULL
#define AP_STACK_PAGES           4u
#define AP_STACK_REGION_PAGES    (AP_STACK_PAGES + 1u)
#define AP_FIRST_SIPI_TICKS      40u
#define AP_ONLINE_TIMEOUT_TICKS  100u
#define AP_TIMER_TIMEOUT_TICKS   50u
#define AP_TIMER_WAIT_TICKS      2u
#define AP_IPI_ACK_SPIN          200000000ULL

/* Parameter offsets in the 0x9000 page, shared with ap_trampoline.S. */
#define AP_PARAM_CR3             0x00u
#define AP_PARAM_STACK_TOP       0x08u
#define AP_PARAM_CPU_ID          0x10u
#define AP_PARAM_EFER_OR         0x14u
#define AP_PARAM_ENTRY           0x18u
#define AP_PARAM_GDTR            0x20u
#define AP_PARAM_GDTR_BASE       (AP_PARAM_GDTR + 2u)

extern const u8 ap_trampoline_blob_start[];
extern const u8 ap_trampoline_blob_end[];

static u64 g_ap_stack_region[PERCPU_MAX_CPUS];
static int g_ap_trampoline_ready;
static Spinlock g_ipi_lock = SPINLOCK_INIT;
static volatile u64 g_ipi_seq;
static volatile u64 g_ipi_va;
static volatile u32 g_ipi_stress_iters;
static Spinlock g_call_lock = SPINLOCK_INIT;
static volatile u64 g_call_seq;
static volatile SmpCallFn g_call_fn;
static void *volatile g_call_arg;

static void ap_write_bytes(u64 addr, const void *src, size_t len) {
    volatile u8 *dst = (volatile u8 *)(uintptr_t)addr;
    const u8 *s = (const u8 *)src;

    while (len-- > 0u) {
        *dst++ = *s++;
    }
}

static void ap_write_u16(u64 addr, u16 value) {
    ap_write_bytes(addr, &value, sizeof(value));
}

static void ap_write_u32(u64 addr, u32 value) {
    ap_write_bytes(addr, &value, sizeof(value));
}

static void ap_write_u64(u64 addr, u64 value) {
    ap_write_bytes(addr, &value, sizeof(value));
}

/* Wait for the 100 Hz tick counter to advance. Interrupts should be enabled
 * on the BSP here; hlt wakes on the next timer IRQ. */
static void ap_wait_ticks(u64 ticks) {
    u64 start = pit_ticks();
    u64 spin = 0;

    while (pit_ticks() - start < ticks) {
        if ((read_rflags() & (1ULL << 9)) != 0ULL) {
            hlt();
        } else {
            __asm__ volatile("pause");
            if (++spin > 2000000000ULL) break;
        }
    }
}

/* Poll the AP's slot until the AP itself stores online=1. */
static int ap_wait_online(CpuState *slot, u64 timeout_ticks) {
    u64 start = pit_ticks();

    while (pit_ticks() - start < timeout_ticks) {
        if (__atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u) return 1;
        if ((read_rflags() & (1ULL << 9)) != 0ULL) {
            hlt();
        } else {
            __asm__ volatile("pause");
        }
    }
    return __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u;
}

/* Wait until the AP's own LAPIC timer has delivered timer IRQs to its idle
 * loop. The BSP keeps running its own timer and scheduler meanwhile. */
static int ap_wait_ap_timer(CpuState *slot, u64 ticks, u64 timeout_ticks) {
    u64 start = pit_ticks();

    while (pit_ticks() - start < timeout_ticks) {
        if (__atomic_load_n(&slot->timer_ticks, __ATOMIC_ACQUIRE) >= ticks &&
            __atomic_load_n(&slot->irq_count, __ATOMIC_ACQUIRE) >= ticks) {
            return 1;
        }
        if ((read_rflags() & (1ULL << 9)) != 0ULL) {
            hlt();
        } else {
            __asm__ volatile("pause");
        }
    }
    return __atomic_load_n(&slot->timer_ticks, __ATOMIC_ACQUIRE) >= ticks &&
           __atomic_load_n(&slot->irq_count, __ATOMIC_ACQUIRE) >= ticks;
}

static int ap_prepare_trampoline(void) {
    const u64 gdt[4] = {
        0x0000000000000000ULL, /* null */
        0x00CF9A000000FFFFULL, /* 0x08: flat 32-bit code */
        0x00CF92000000FFFFULL, /* 0x10: flat data */
        0x00AF9A000000FFFFULL  /* 0x18: flat 64-bit code */
    };
    size_t size;
    u64 flags;
    u32 i;

    if (g_ap_trampoline_ready) return 0;
    if (AP_TRAMPOLINE_ADDR < YEE_PAGE_SIZE ||
        AP_TRAMPOLINE_ADDR + YEE_PAGE_SIZE > 0x100000ULL) {
        return -1;
    }
    size = (size_t)(ap_trampoline_blob_end - ap_trampoline_blob_start);
    if (size == 0u || size > YEE_PAGE_SIZE) return -1;

    memset((void *)(uintptr_t)AP_TRAMPOLINE_ADDR, 0, YEE_PAGE_SIZE);
    memcpy((void *)(uintptr_t)AP_TRAMPOLINE_ADDR, ap_trampoline_blob_start, size);
    if (vmm_make_identity_rx(AP_TRAMPOLINE_ADDR) != 0) return -1;
    flags = vmm_identity_flags(AP_TRAMPOLINE_ADDR);
    if ((flags & YEE_PTE_PRESENT) == 0u || (flags & YEE_PTE_WRITE) != 0u ||
        (cpu_nx_active() && (flags & YEE_PTE_NX) != 0u)) {
        return -1;
    }

    memset((void *)(uintptr_t)AP_PARAM_ADDR, 0, YEE_PAGE_SIZE);
    flags = vmm_identity_flags(AP_PARAM_ADDR);
    if ((flags & YEE_PTE_PRESENT) == 0u || (flags & YEE_PTE_WRITE) == 0u ||
        (cpu_nx_active() && (flags & YEE_PTE_NX) == 0u)) {
        return -1;
    }

    for (i = 0; i < 4u; i++) {
        ap_write_u64(AP_TEMP_GDT_ADDR + (u64)i * 8ULL, gdt[i]);
    }
    ap_write_u16(AP_PARAM_ADDR + AP_PARAM_GDTR, 0x001Fu);
    ap_write_u64(AP_PARAM_ADDR + AP_PARAM_GDTR_BASE, AP_TEMP_GDT_ADDR);
    ap_write_u64(AP_PARAM_ADDR + AP_PARAM_CR3, vmm_kernel_pml4_phys());
    ap_write_u32(AP_PARAM_ADDR + AP_PARAM_EFER_OR,
                 (1u << 8) | (cpu_nx_active() ? (1u << 11) : 0u));
    ap_write_u64(AP_PARAM_ADDR + AP_PARAM_ENTRY, (u64)(uintptr_t)&ap_entry64);
    __asm__ volatile("" ::: "memory");

    kprintf("YEEYEEOS_AP_TRAMPOLINE addr=0x%x param=0x%x vector=0x%02x size=%u\n",
            (unsigned)AP_TRAMPOLINE_ADDR, (unsigned)AP_PARAM_ADDR,
            (unsigned)AP_TRAMPOLINE_VECTOR, (unsigned)size);
    g_ap_trampoline_ready = 1;
    return 0;
}

static int ap_start_one(u32 cpu_id, u64 timeout_ticks) {
    CpuState *slot = percpu_state(cpu_id);
    u64 region;
    u64 stack_top;
    u64 guard;
    u64 irqs;
    u64 ticks;
    u64 switches;
    u32 per_tick;
    u32 cal_counts;
    u32 cal_ticks;
    u32 cal_ok;

    if (slot == (CpuState *)0 || cpu_id == 0u || !slot->present ||
        __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u) {
        return -1;
    }
    if (slot->apic_id > 255u || g_ap_stack_region[cpu_id] != 0u) return -1;

    region = pmm_alloc_pages(AP_STACK_REGION_PAGES);
    if (region == 0u) return -1;
    memset((void *)(uintptr_t)region, 0, AP_STACK_REGION_PAGES * YEE_PAGE_SIZE);
    if (vmm_guard_page(region) != 0) {
        pmm_free_pages(region, AP_STACK_REGION_PAGES);
        return -1;
    }
    guard = region;
    stack_top = region + AP_STACK_REGION_PAGES * YEE_PAGE_SIZE;
    if (vmm_identity_mapped(guard) ||
        !vmm_identity_mapped(stack_top - YEE_PAGE_SIZE)) {
        return -1;
    }
    g_ap_stack_region[cpu_id] = region;

    /* Per-AP GDT/TSS with its own guarded IST1 stack, unmapped before SIPI. */
    if (gdt_prepare_ap(cpu_id, stack_top) != 0) return -1;
    if (gdt_ap_ist_guard_va(cpu_id) == 0u ||
        vmm_identity_mapped(gdt_ap_ist_guard_va(cpu_id)) ||
        !vmm_identity_mapped(gdt_ist_top_va(cpu_id) - YEE_PAGE_SIZE)) {
        return -1;
    }

    ap_write_u64(AP_PARAM_ADDR + AP_PARAM_STACK_TOP, stack_top);
    ap_write_u32(AP_PARAM_ADDR + AP_PARAM_CPU_ID, cpu_id);
    __asm__ volatile("" ::: "memory");

    if (apic_send_init_ipi(slot->apic_id) != 0) return -1;
    ap_wait_ticks(2u);

    if (apic_send_sipi(slot->apic_id, AP_TRAMPOLINE_VECTOR) != 0) return -1;
    if (!ap_wait_online(slot, AP_FIRST_SIPI_TICKS)) {
        if (apic_send_sipi(slot->apic_id, AP_TRAMPOLINE_VECTOR) != 0) return -1;
        if (!ap_wait_online(slot, timeout_ticks)) return -1;
    }

    if (slot->kernel_stack_top != stack_top) return -1;
    if (__atomic_load_n(&slot->tss_selector, __ATOMIC_ACQUIRE) != 0x28u) return -1;
    if (__atomic_load_n(&slot->context_switches, __ATOMIC_ACQUIRE) != 0u) return -1;
    if (vmm_identity_mapped(guard)) return -1;
    if (!ap_wait_ap_timer(slot, AP_TIMER_WAIT_TICKS, AP_TIMER_TIMEOUT_TICKS)) {
        return -1;
    }
    if (__atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) return -1;
    if (__atomic_load_n(&slot->context_switches, __ATOMIC_ACQUIRE) != 0u) return -1;
    if (__atomic_load_n(&slot->kernel_stack_top, __ATOMIC_ACQUIRE) != stack_top) {
        return -1;
    }

    irqs = __atomic_load_n(&slot->irq_count, __ATOMIC_RELAXED);
    ticks = __atomic_load_n(&slot->timer_ticks, __ATOMIC_RELAXED);
    switches = __atomic_load_n(&slot->context_switches, __ATOMIC_RELAXED);
    per_tick = __atomic_load_n(&slot->timer_per_tick, __ATOMIC_RELAXED);
    cal_counts = __atomic_load_n(&slot->timer_calib_counts, __ATOMIC_RELAXED);
    cal_ticks = __atomic_load_n(&slot->timer_calib_ticks, __ATOMIC_RELAXED);
    cal_ok = __atomic_load_n(&slot->timer_calib_ok, __ATOMIC_ACQUIRE);
    if (cal_ok != 1u || per_tick == 0u || cal_counts == 0u || cal_ticks == 0u) {
        return -1;
    }
    kprintf("YEEYEEOS_AP_ONLINE cpu=%u apic=%u stack_top=0x%llx guard=unmapped online_by=ap tss=0x%x ist1=0x%llx ist1_guard=unmapped timer=32 hz=%llu per_tick=%u\n",
            (unsigned)cpu_id, (unsigned)slot->apic_id,
            (unsigned long long)slot->kernel_stack_top,
            (unsigned)slot->tss_selector,
            (unsigned long long)gdt_ist_top_va(cpu_id),
            (unsigned long long)pit_hz(), (unsigned)per_tick);
    kprintf("YEEYEEOS_AP_CALIBRATION cpu=%u per_tick=%u counts=%u ticks=%u bsp_per_tick=%u\n",
            (unsigned)cpu_id, (unsigned)per_tick, (unsigned)cal_counts,
            (unsigned)cal_ticks, (unsigned)apic_timer_per_tick());
    kprintf("YEEYEEOS_AP_TIMER cpu=%u vector=32 hz=%llu irqs=%llu timer_ticks=%llu switches=%llu per_tick=%u\n",
            (unsigned)cpu_id, (unsigned long long)pit_hz(),
            (unsigned long long)irqs, (unsigned long long)ticks,
            (unsigned long long)switches, (unsigned)per_tick);
    return 0;
}

u32 smp_online_ap_count(void) {
    u32 i, count = 0u;

    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        if (slot != (CpuState *)0 &&
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u) {
            count++;
        }
    }
    return count;
}

/* Publish one IPI request (sequence number and address for invlpg), send a
 * fixed IPI to every other online CPU, and wait until each target acknowledges
 * the sequence. Any online CPU can issue a shootdown. The lock is taken with
 * trylock while interrupts are enabled, so a CPU waiting for another CPU's
 * shootdown can still answer that CPU's IPI instead of deadlocking. */
static int smp_ipi_wait_all_work(u64 va, u32 stress_iters) {
    u32 cur = percpu_current_id();
    u32 i;
    u64 flags = irq_save();
    u64 seq;
    u64 spin;

    while (!spin_trylock(&g_ipi_lock)) {
        sti();
        __asm__ volatile("pause" ::: "memory");
        cli();
    }
    seq = __atomic_add_fetch(&g_ipi_seq, 1ULL, __ATOMIC_SEQ_CST);

    __atomic_store_n(&g_ipi_va, va, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_ipi_stress_iters, stress_iters, __ATOMIC_SEQ_CST);
    __asm__ volatile("" ::: "memory");
    for (i = 0u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot;
        if (i == cur) continue;
        slot = percpu_state(i);
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        if (apic_send_ipi(slot->apic_id, SMP_IPI_VECTOR) != 0) {
            __atomic_store_n(&g_ipi_stress_iters, 0u, __ATOMIC_SEQ_CST);
            spin_unlock(&g_ipi_lock);
            irq_restore(flags);
            return -1;
        }
    }
    /* Run the same work on the issuing CPU while the target CPUs execute it
     * in their vector 48 handlers. The IPI lock stays held until all ack. */
    if (stress_iters != 0u) {
        smp_stress_worker(stress_iters);
    }
    for (i = 0u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot;
        int acked = 0;
        if (i == cur) continue;
        slot = percpu_state(i);
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        for (spin = 0u; spin < AP_IPI_ACK_SPIN; spin++) {
            if (__atomic_load_n(&slot->tlb_seq, __ATOMIC_ACQUIRE) >= seq) {
                acked = 1;
                break;
            }
            __asm__ volatile("pause");
        }
        if (!acked) {
            __atomic_store_n(&g_ipi_stress_iters, 0u, __ATOMIC_SEQ_CST);
            spin_unlock(&g_ipi_lock);
            irq_restore(flags);
            return -1;
        }
    }
    __atomic_store_n(&g_ipi_stress_iters, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&percpu_current()->tlb_seq, seq, __ATOMIC_RELEASE);
    spin_unlock(&g_ipi_lock);
    irq_restore(flags);
    return 0;
}

static int smp_ipi_wait_all(u64 va) {
    return smp_ipi_wait_all_work(va, 0u);
}

int smp_stress_ipi_all(u32 iters) {
    if (smp_online_ap_count() == 0u) {
        smp_stress_worker(iters);
        return 0;
    }
    return smp_ipi_wait_all_work((u64)(uintptr_t)&g_ipi_seq, iters);
}

int smp_ipi_barrier(void) {
    if (smp_online_ap_count() == 0u) return 0;
    return smp_ipi_wait_all(0ULL);
}

void smp_tlb_shootdown(u64 va) {
    if (!apic_mode_active() || smp_online_ap_count() == 0u) return;
    if (smp_ipi_wait_all(va) != 0) {
        panic("TLB shootdown timeout");
    }
}

/* Vector 48 handler on every CPU. Each IPI carries one TLB invalidation
 * request: invalidate the address, run the spinlock probe when armed by the
 * cross-CPU contention self-test, increment the per-CPU IPI count,
 * acknowledge the sequence number, and send this CPU's LAPIC EOI. */
void smp_ipi_irq(void) {
    CpuState *c = percpu_current();
    u64 seq = __atomic_load_n(&g_ipi_seq, __ATOMIC_ACQUIRE);
    u64 va = __atomic_load_n(&g_ipi_va, __ATOMIC_ACQUIRE);
    u32 stress_iters = __atomic_load_n(&g_ipi_stress_iters, __ATOMIC_ACQUIRE);

    invlpg(va);
    spinlock_irq_probe();
    if (stress_iters != 0u) smp_stress_worker(stress_iters);
    __atomic_fetch_add(&c->ipi_count, 1ULL, __ATOMIC_RELAXED);
    __atomic_store_n(&c->tlb_seq, seq, __ATOMIC_RELEASE);
    apic_send_eoi();
}

/* Send a fixed-delivery reschedule IPI to every other online CPU that waits
 * in its per-CPU idle loop. Called with the scheduler lock held: a CPU sets
 * or clears idle_waiting under the same lock, so it either sees READY work
 * itself or has this IPI pending before it halts. Sends are fire-and-forget;
 * the handler does not take the scheduler lock and does not wait for an ack. */
void smp_resched_ipi_idle_aps(void) {
    u32 cur = percpu_current_id();
    u32 i;

    if (!apic_mode_active()) return;
    for (i = 0u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot;
        if (i == cur) continue;
        slot = percpu_state(i);
        if (slot == (CpuState *)0) continue;
        if (__atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) continue;
        if (__atomic_load_n(&slot->idle_waiting, __ATOMIC_ACQUIRE) == 0u) continue;
        /* Best effort: on failure the AP still wakes on its next timer tick. */
        (void)apic_send_ipi(slot->apic_id, SMP_RESCHED_VECTOR);
    }
}

/* Vector 49 handler. It counts the IPI, notes whether it arrived while this
 * CPU was waiting in its idle loop, sends LAPIC EOI, and returns to the idle
 * loop, which pulls READY user tasks at once instead of waiting for the next
 * timer tick. It takes no locks and does no context switch itself. */
void smp_resched_irq(void) {
    CpuState *c = percpu_current();

    __atomic_fetch_add(&c->resched_ipis, 1u, __ATOMIC_RELAXED);
    if (__atomic_load_n(&c->idle_waiting, __ATOMIC_ACQUIRE) != 0u) {
        __atomic_fetch_add(&c->resched_wakes, 1u, __ATOMIC_RELAXED);
    }
    apic_send_eoi();
}

/* Vector 50 handler on a target CPU. The initiator serializes requests under
 * g_call_lock and keeps the callback/argument stable until every target has
 * acknowledged, so the handler can run the callback without taking a lock.
 * Callbacks run in interrupt context (interrupts disabled), must be short and
 * non-blocking, and must not call smp_call_function_* or wait on a lock held
 * by the initiator. */
void smp_call_irq(void) {
    CpuState *c = percpu_current();
    u64 seq = __atomic_load_n(&g_call_seq, __ATOMIC_ACQUIRE);
    SmpCallFn fn = __atomic_load_n(&g_call_fn, __ATOMIC_ACQUIRE);
    void *arg = __atomic_load_n(&g_call_arg, __ATOMIC_ACQUIRE);
    u64 old = __atomic_load_n(&c->call_seq, __ATOMIC_RELAXED);

    __atomic_fetch_add(&c->call_ipis, 1ULL, __ATOMIC_RELAXED);
    if (seq > old) {
        if (fn != (SmpCallFn)0) fn(arg);
        __atomic_store_n(&c->call_seq, seq, __ATOMIC_RELEASE);
    }
    apic_send_eoi();
}

/* Synchronous call-function IPI to one other online CPU or (only_cpu ==
 * PERCPU_MAX_CPUS) every other online CPU. Returns 0 after all targets ran
 * the callback, -1 for invalid arguments/targets or IPI send failure. A
 * target acknowledgement timeout panics so no stale callback remains active
 * when a later request reuses the shared callback slot. */
static int smp_call_targets(u32 only_cpu, SmpCallFn fn, void *arg) {
    u32 cur = percpu_current_id();
    u32 targets[PERCPU_MAX_CPUS];
    u32 ntargets = 0u;
    u32 sent = 0u;
    u32 i;
    u64 flags;
    u64 seq;
    int failed = 0;

    if (fn == (SmpCallFn)0) return -1;
    if (!apic_mode_active()) return -1;
    if (only_cpu != PERCPU_MAX_CPUS) {
        CpuState *slot;
        if (only_cpu >= PERCPU_MAX_CPUS || only_cpu == cur) return -1;
        slot = percpu_state(only_cpu);
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            return -1;
        }
    }

    flags = irq_save();
    while (!spin_trylock(&g_call_lock)) {
        sti();
        __asm__ volatile("pause" ::: "memory");
        cli();
    }
    for (i = 0u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot;
        if (i == cur) continue;
        if (only_cpu != PERCPU_MAX_CPUS && i != only_cpu) continue;
        slot = percpu_state(i);
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        targets[ntargets++] = i;
    }
    if (ntargets == 0u) {
        spin_unlock(&g_call_lock);
        irq_restore(flags);
        return (only_cpu == PERCPU_MAX_CPUS) ? 0 : -1;
    }

    seq = __atomic_load_n(&g_call_seq, __ATOMIC_RELAXED) + 1ULL;
    __atomic_store_n(&g_call_fn, fn, __ATOMIC_RELEASE);
    __atomic_store_n(&g_call_arg, arg, __ATOMIC_RELEASE);
    __atomic_store_n(&g_call_seq, seq, __ATOMIC_RELEASE);
    __asm__ volatile("" ::: "memory");

    for (i = 0u; i < ntargets; i++) {
        CpuState *slot = percpu_state(targets[i]);
        if (slot == (CpuState *)0 ||
            apic_send_ipi(slot->apic_id, SMP_CALL_VECTOR) != 0) {
            failed = 1;
            break;
        }
        sent++;
    }
    for (i = 0u; i < sent; i++) {
        CpuState *slot = percpu_state(targets[i]);
        u64 spin;
        int acked = 0;
        for (spin = 0u; spin < AP_IPI_ACK_SPIN; spin++) {
            if (__atomic_load_n(&slot->call_seq, __ATOMIC_ACQUIRE) >= seq) {
                acked = 1;
                break;
            }
            __asm__ volatile("pause" ::: "memory");
        }
        if (!acked) {
            panic("Call IPI timeout");
        }
    }
    __atomic_store_n(&g_call_fn, (SmpCallFn)0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_call_arg, (void *)0, __ATOMIC_RELEASE);
    spin_unlock(&g_call_lock);
    irq_restore(flags);
    return failed ? -1 : 0;
}

int smp_call_function_all(SmpCallFn fn, void *arg) {
    return smp_call_targets(PERCPU_MAX_CPUS, fn, arg);
}

int smp_call_function_cpu(u32 cpu_id, SmpCallFn fn, void *arg) {
    if (cpu_id >= PERCPU_MAX_CPUS) return -1;
    return smp_call_targets(cpu_id, fn, arg);
}

/* Send one IPI barrier to every AP and verify that each AP incremented its own
 * IPI counter, acknowledged the same sequence, and recorded it locally. */
static int smp_ipi_self_test(u32 aps) {
    u64 before[PERCPU_MAX_CPUS];
    u32 i, acked = 0u;
    u64 ipis = 0u, seq;
    int ok = 1;

    if (aps == 0u) {
        kprintf("YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=1 acked=0 ipis=0\n");
        return 1;
    }
    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        before[i] = 0u;
        if (slot != (CpuState *)0 &&
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u) {
            before[i] = __atomic_load_n(&slot->ipi_count, __ATOMIC_ACQUIRE);
        }
    }
    if (smp_ipi_wait_all((u64)(uintptr_t)&g_ipi_seq) != 0) ok = 0;
    seq = __atomic_load_n(&g_ipi_seq, __ATOMIC_ACQUIRE);
    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        u64 now;
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        now = __atomic_load_n(&slot->ipi_count, __ATOMIC_ACQUIRE);
        if (now > before[i]) {
            acked++;
            ipis += now - before[i];
        } else {
            ok = 0;
        }
        if (__atomic_load_n(&slot->tlb_seq, __ATOMIC_ACQUIRE) != seq) ok = 0;
    }
    if (acked != aps || ipis != (u64)aps) ok = 0;
    if (__atomic_load_n(&percpu_current()->tlb_seq, __ATOMIC_ACQUIRE) != seq) {
        ok = 0;
    }
    kprintf("YEEYEEOS_SMP_IPI_SELFTEST result=%s cpus=%u acked=%u ipis=%llu seq=%llu\n",
            ok ? "PASS" : "FAIL", (unsigned)percpu_online_count(),
            (unsigned)acked, (unsigned long long)ipis, (unsigned long long)seq);
    return ok;
}

int smp_start_aps(void) {
    u32 present = percpu_present_count();
    u32 online = percpu_online_count();
    u32 started = 0u;
    u32 timed = 0u;
    u32 i;
    int needs_aps = 0;
    int ok = 1;

    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        if (slot != (CpuState *)0 &&
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            needs_aps = 1;
            break;
        }
    }

    if (needs_aps) {
        if (!apic_mode_active()) {
            kprintf("YEEYEEOS_SMP_SELFTEST result=FAIL present=%u online=%u aps_started=0 reason=no_apic\n",
                    (unsigned)present, (unsigned)online);
            return 0;
        }
        if (ap_prepare_trampoline() != 0) ok = 0;
        if (ok) {
            for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
                CpuState *slot = percpu_state(i);
                if (slot == (CpuState *)0 ||
                    __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u) {
                    continue;
                }
                if (ap_start_one(i, AP_ONLINE_TIMEOUT_TICKS) != 0) {
                    ok = 0;
                    break;
                }
                started++;
            }
        }
    }

    present = percpu_present_count();
    online = percpu_online_count();
    if (online != present) ok = 0;
    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        if (slot == (CpuState *)0) continue;
        if (__atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            ok = 0;
            continue;
        }
        if (__atomic_load_n(&slot->timer_ticks, __ATOMIC_ACQUIRE) == 0u) {
            ok = 0;
        } else {
            timed++;
        }
    }
    if (ok) {
        if (!smp_ipi_self_test(smp_online_ap_count())) ok = 0;
    }
    if (ok) {
        if (smp_online_ap_count() > 0u) {
            if (!spinlock_xcpu_self_test()) ok = 0;
        } else {
            kprintf("YEEYEEOS_SPINLOCK_XCPU_CONTENTION cpus=1 skipped=1\n");
        }
    }
    kprintf("YEEYEEOS_SMP_SELFTEST result=%s present=%u online=%u aps_started=%u ap_timers=%u\n",
            ok ? "PASS" : "FAIL", (unsigned)present, (unsigned)online,
            (unsigned)started, (unsigned)timed);
    return ok;
}

/* C entry for each application processor. Runs on the AP's own stack after
 * the low trampoline enters long mode with the kernel PML4 and temp GDT. */
void ap_entry_c(u32 cpu_id, u64 stack_top) {
    int tss;
    u32 per_tick = 0u;
    u32 cal_counts = 0u;
    u32 cal_ticks = 0u;

    gdt_init_ap();
    idt_init_ap();
    tss = gdt_ap_install(cpu_id);
    if (tss < 0) goto park;
    cpu_enable_ap_features();
    if (apic_ap_start(&per_tick, &cal_counts, &cal_ticks) != 0) goto park;
    syscall_init();
    if (percpu_init_ap(cpu_id, stack_top, (u32)tss) != 0) goto park;
    percpu_record_timer_calibration(cpu_id, per_tick, cal_counts, cal_ticks);

    /* Enter the scheduler idle loop; no later return. */
    sched_ap_start();

park:
    cli();
    for (;;) {
        hlt();
    }
}
