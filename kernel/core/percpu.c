/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Per-CPU state for SMP. The bootstrap CPU and started application
 * processors install a per-CPU area in IA32_GS_BASE; the first field is a
 * self pointer, so GS-relative code can find the current CpuState without a
 * global CPU index.
 *
 * MADT-listed CPUs get offline slots at boot. smp.c starts them with
 * INIT/SIPI; each AP installs its own GS pointer, its own TSS (TR 0x28) and
 * guarded IST1 stack, runs its own LAPIC timer, and marks its slot online
 * before entering the scheduler idle loop. Each CPU records its current task
 * slot, its syscall kernel-stack top (read by syscall_entry.S through GS),
 * user/kernel dispatch counts, and last dispatched pid/task slot. The kernel
 * reserves the GS base; user-mode GS/TLS is not supported.
 */
#include "kernel.h"
#include "io.h"

#define MSR_GS_BASE 0xC0000101u

_Static_assert(__builtin_offsetof(CpuState, self) == 0u, "GS self offset");
_Static_assert(__builtin_offsetof(CpuState, syscall_kstack_top) == 16u,
               "syscall kstack offset (syscall_entry.S)");
_Static_assert(__builtin_offsetof(CpuState, syscall_tmp_rsp) == 24u,
               "syscall tmp rsp offset (syscall_entry.S)");
_Static_assert(sizeof(CpuState) == 192u, "CpuState stride");

static CpuState g_cpus[PERCPU_MAX_CPUS] __attribute__((aligned(64)));
static u64 g_idle_stack_top[PERCPU_MAX_CPUS];

void percpu_init_bsp(u64 kernel_stack_top) {
    CpuState *c = &g_cpus[0];
    u16 tr = 0u;

    memset(g_cpus, 0, sizeof(g_cpus));
    c->self = (u64)(uintptr_t)c;
    c->kernel_stack_top = kernel_stack_top;
    c->syscall_kstack_top = kernel_stack_top;
    c->current_slot = 0u;
    c->last_kernel_slot = (u64)PERCPU_SLOT_NONE;
    g_idle_stack_top[0] = kernel_stack_top;
    c->cpu_id = 0u;
    c->apic_id = (u32)cpu_initial_apic_id();
    c->present = 1u;
    c->online = 1u;
    __asm__ volatile("str %0" : "=r"(tr));
    c->tss_selector = (u32)tr;
    write_msr(MSR_GS_BASE, (u64)(uintptr_t)c);
}

CpuState *percpu_current(void) {
    CpuState *self;
    __asm__ volatile("movq %%gs:0, %0" : "=r"(self));
    return self;
}

u32 percpu_current_id(void) {
    return percpu_current()->cpu_id;
}

CpuState *percpu_state(u32 cpu_id) {
    if (cpu_id >= PERCPU_MAX_CPUS || !g_cpus[cpu_id].present) return (CpuState *)0;
    return &g_cpus[cpu_id];
}

int percpu_find_cpu(u32 apic_id) {
    u32 i;
    if (apic_id > 255u) return -1;
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        if (g_cpus[i].present && g_cpus[i].apic_id == apic_id) return (int)i;
    }
    return -1;
}

int percpu_prepare_cpu(u32 apic_id) {
    u32 i;

    if (apic_id > 255u) return -1;
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        if (g_cpus[i].present && g_cpus[i].apic_id == apic_id) return (int)i;
    }
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        if (!g_cpus[i].present) {
            memset(&g_cpus[i], 0, sizeof(g_cpus[i]));
            g_cpus[i].self = (u64)(uintptr_t)&g_cpus[i];
            g_cpus[i].cpu_id = i;
            g_cpus[i].apic_id = apic_id;
            g_cpus[i].present = 1u;
            g_cpus[i].online = 0u;
            return (int)i;
        }
    }
    return -1;
}

int percpu_mark_online(u32 cpu_id) {
    if (cpu_id >= PERCPU_MAX_CPUS || !g_cpus[cpu_id].present) return -1;
    __atomic_store_n(&g_cpus[cpu_id].online, 1u, __ATOMIC_RELEASE);
    return 0;
}

void percpu_mark_offline(u32 cpu_id) {
    if (cpu_id == 0u || cpu_id >= PERCPU_MAX_CPUS || !g_cpus[cpu_id].present) return;
    __atomic_store_n(&g_cpus[cpu_id].online, 0u, __ATOMIC_RELEASE);
}

int percpu_release_cpu(u32 cpu_id) {
    if (cpu_id == 0u || cpu_id >= PERCPU_MAX_CPUS || !g_cpus[cpu_id].present ||
        g_cpus[cpu_id].online) {
        return -1;
    }
    memset(&g_cpus[cpu_id], 0, sizeof(g_cpus[cpu_id]));
    return 0;
}

u32 percpu_present_count(void) {
    u32 i, count = 0u;
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        if (g_cpus[i].present) count++;
    }
    return count;
}

u32 percpu_online_count(void) {
    u32 i, count = 0u;
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        if (g_cpus[i].present &&
            __atomic_load_n(&g_cpus[i].online, __ATOMIC_ACQUIRE) != 0u) {
            count++;
        }
    }
    return count;
}

void percpu_register_madt_cpus(void) {
    const AcpiInfo *acpi = acpi_info();
    u32 i;

    if (!acpi->madt_found) return;
    for (i = 0; i < acpi->stored_cpus; i++) {
        (void)percpu_prepare_cpu((u32)acpi->lapic_ids[i]);
    }
}

/* Called by an application processor on its own stack after the low
 * trampoline enters long mode and the AP loads its own GDT/TSS. Verifies the
 * GS self pointer and APIC ID, records its TSS selector (TR loaded with its
 * own TSS), then marks the slot online. */
int percpu_init_ap(u32 cpu_id, u64 kernel_stack_top, u32 tss_selector) {
    CpuState *c;

    if (cpu_id == 0u || cpu_id >= PERCPU_MAX_CPUS) return -1;
    if (kernel_stack_top == 0u || (kernel_stack_top & 0xFu) != 0u) return -1;
    if ((tss_selector & 0xFFFFu) != 0x28u) return -1;
    c = &g_cpus[cpu_id];
    if (!c->present || c->self != (u64)(uintptr_t)c) return -1;
    if (__atomic_load_n(&c->online, __ATOMIC_ACQUIRE) != 0u) return -1;
    if ((u32)cpu_current_apic_id() != c->apic_id) return -1;
    write_msr(MSR_GS_BASE, (u64)(uintptr_t)c);
    if (percpu_current() != c) return -1;
    if (percpu_current_id() != cpu_id) return -1;
    c->kernel_stack_top = kernel_stack_top;
    c->syscall_kstack_top = kernel_stack_top;
    c->current_slot = PERCPU_SLOT_NONE;
    c->last_kernel_slot = (u64)PERCPU_SLOT_NONE;
    g_idle_stack_top[cpu_id] = kernel_stack_top;
    c->tss_selector = tss_selector & 0xFFFFu;
    __asm__ volatile("" ::: "memory");
    __atomic_store_n(&c->online, 1u, __ATOMIC_RELEASE);
    return 0;
}

void percpu_set_kernel_stack(u64 top) {
    CpuState *c = percpu_current();
    c->kernel_stack_top = top;
    c->syscall_kstack_top = top;
}

void percpu_set_current_slot(int slot) {
    CpuState *c = percpu_current();
    c->current_slot = (slot < 0) ? (u64)PERCPU_SLOT_NONE : (u64)(u32)slot;
}

int percpu_current_slot(void) {
    u64 slot = percpu_current()->current_slot;
    return (slot == (u64)PERCPU_SLOT_NONE) ? -1 : (int)slot;
}

u64 percpu_idle_stack_top(u32 cpu_id) {
    if (cpu_id >= PERCPU_MAX_CPUS) return 0u;
    return g_idle_stack_top[cpu_id];
}

void percpu_note_irq(void) {
    CpuState *c = percpu_current();
    __atomic_fetch_add(&c->irq_count, 1ULL, __ATOMIC_RELAXED);
}

/* Store the LAPIC calibration measured by this CPU (BSP from PIT ticks, APs
 * from the shared 100 Hz system tick) before the slot is used by a timer. */
void percpu_record_timer_calibration(u32 cpu_id, u32 per_tick, u32 counts,
                                     u32 ticks) {
    CpuState *c;

    if (cpu_id >= PERCPU_MAX_CPUS || !g_cpus[cpu_id].present) return;
    if (per_tick == 0u || counts == 0u || ticks == 0u) return;
    c = &g_cpus[cpu_id];
    c->timer_per_tick = per_tick;
    c->timer_calib_counts = counts;
    c->timer_calib_ticks = ticks;
    __asm__ volatile("" ::: "memory");
    __atomic_store_n(&c->timer_calib_ok, 1u, __ATOMIC_RELEASE);
}

void percpu_note_timer_tick(void) {
    CpuState *c = percpu_current();
    __atomic_fetch_add(&c->timer_ticks, 1ULL, __ATOMIC_RELAXED);
}

void percpu_note_context_switch(u64 next_stack_top) {
    CpuState *c = percpu_current();
    __atomic_fetch_add(&c->context_switches, 1ULL, __ATOMIC_RELAXED);
    c->kernel_stack_top = next_stack_top;
    c->syscall_kstack_top = next_stack_top;
}

void percpu_note_user_dispatch(u64 pid) {
    CpuState *c = percpu_current();
    c->user_dispatches++;
    c->last_pid = pid;
}

void percpu_note_kernel_dispatch(u32 slot) {
    CpuState *c = percpu_current();
    __atomic_fetch_add(&c->kernel_dispatches, 1ULL, __ATOMIC_RELAXED);
    c->last_kernel_slot = (u64)slot;
}

void percpu_print_status(void) {
    u32 i;
    u32 present = percpu_present_count();
    u32 online = percpu_online_count();
    u64 gs_base = read_msr(MSR_GS_BASE);

    klog("PER-CPU STATE (%u online of %u slots)", (unsigned)online, (unsigned)present);
    klog("  slots: present=%u online=%u max=%u; GS base=0x%llx",
         (unsigned)present, (unsigned)online, (unsigned)PERCPU_MAX_CPUS,
         (unsigned long long)gs_base);
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        CpuState *c = &g_cpus[i];
        u64 guard;
        u64 irqs;
        u64 switches;
        u64 timer_ticks;
        u64 ipis;
        u64 tlb_seq;
        u32 resched_ipis;
        u32 resched_wakes;
        u32 timer_per_tick;
        u32 timer_calib_counts;
        u32 timer_calib_ticks;
        u32 timer_calib_ok;
        u64 kernel_dispatches;
        u64 last_kernel_slot;
        u64 call_ipis;
        u64 call_seq;
        int guard_unmapped;

        if (!c->present) continue;
        guard = (i == 0u) ? gdt_ist_guard_va() : gdt_ap_ist_guard_va((u32)i);
        guard_unmapped = guard != 0u && !vmm_identity_mapped(guard);
        irqs = __atomic_load_n(&c->irq_count, __ATOMIC_RELAXED);
        switches = __atomic_load_n(&c->context_switches, __ATOMIC_RELAXED);
        timer_ticks = __atomic_load_n(&c->timer_ticks, __ATOMIC_RELAXED);
        ipis = __atomic_load_n(&c->ipi_count, __ATOMIC_RELAXED);
        tlb_seq = __atomic_load_n(&c->tlb_seq, __ATOMIC_ACQUIRE);
        resched_ipis = __atomic_load_n(&c->resched_ipis, __ATOMIC_RELAXED);
        resched_wakes = __atomic_load_n(&c->resched_wakes, __ATOMIC_RELAXED);
        timer_per_tick = __atomic_load_n(&c->timer_per_tick, __ATOMIC_RELAXED);
        timer_calib_counts = __atomic_load_n(&c->timer_calib_counts, __ATOMIC_RELAXED);
        timer_calib_ticks = __atomic_load_n(&c->timer_calib_ticks, __ATOMIC_RELAXED);
        timer_calib_ok = __atomic_load_n(&c->timer_calib_ok, __ATOMIC_ACQUIRE);
        kernel_dispatches = __atomic_load_n(&c->kernel_dispatches, __ATOMIC_RELAXED);
        last_kernel_slot = __atomic_load_n(&c->last_kernel_slot, __ATOMIC_RELAXED);
        call_ipis = __atomic_load_n(&c->call_ipis, __ATOMIC_RELAXED);
        call_seq = __atomic_load_n(&c->call_seq, __ATOMIC_ACQUIRE);
        klog("  cpu%u: apic_id=%u online=%s stack_top=0x%llx irqs=%llu switches=%llu timer_ticks=%llu tss=0x%x ist1=0x%llx ist1_guard=%s",
             (unsigned)i, (unsigned)c->apic_id, c->online ? "yes" : "no",
             (unsigned long long)c->kernel_stack_top,
             (unsigned long long)irqs, (unsigned long long)switches,
             (unsigned long long)timer_ticks, (unsigned)c->tss_selector,
             (unsigned long long)gdt_ist_top_va(i),
             guard_unmapped ? "unmapped" : "mapped");
        klog("    cpu%u: ipis=%llu tlb_seq=%llu resched_ipis=%u resched_wakes=%u kdisp=%llu kslot=%llu call_ipis=%llu call_seq=%llu",
             (unsigned)i, (unsigned long long)ipis, (unsigned long long)tlb_seq,
             (unsigned)resched_ipis, (unsigned)resched_wakes,
             (unsigned long long)kernel_dispatches,
             (unsigned long long)last_kernel_slot,
             (unsigned long long)call_ipis, (unsigned long long)call_seq);
        klog("    cpu%u: timer_per_tick=%u timer_calib_ticks=%u timer_calib_counts=%u timer_calib_ok=%u",
             (unsigned)i, (unsigned)timer_per_tick, (unsigned)timer_calib_ticks,
             (unsigned)timer_calib_counts, (unsigned)timer_calib_ok);
    }
    kprintf("YEEYEEOS_PERCPU present=%u online=%u max=%u gs_base=0x%llx current=%u\n",
            (unsigned)present, (unsigned)online, (unsigned)PERCPU_MAX_CPUS,
            (unsigned long long)gs_base, (unsigned)percpu_current()->cpu_id);
    for (i = 0; i < PERCPU_MAX_CPUS; i++) {
        CpuState *c = &g_cpus[i];
        u64 guard;
        u64 irqs;
        u64 switches;
        u64 timer_ticks;
        u64 ipis;
        u64 tlb_seq;
        u32 resched_ipis;
        u32 resched_wakes;
        u32 timer_per_tick;
        u32 timer_calib_counts;
        u32 timer_calib_ticks;
        u32 timer_calib_ok;
        u64 kernel_dispatches;
        u64 last_kernel_slot;
        u64 call_ipis;
        u64 call_seq;
        int guard_unmapped;

        if (!c->present) continue;
        guard = (i == 0u) ? gdt_ist_guard_va() : gdt_ap_ist_guard_va((u32)i);
        guard_unmapped = guard != 0u && !vmm_identity_mapped(guard);
        irqs = __atomic_load_n(&c->irq_count, __ATOMIC_RELAXED);
        switches = __atomic_load_n(&c->context_switches, __ATOMIC_RELAXED);
        timer_ticks = __atomic_load_n(&c->timer_ticks, __ATOMIC_RELAXED);
        ipis = __atomic_load_n(&c->ipi_count, __ATOMIC_RELAXED);
        tlb_seq = __atomic_load_n(&c->tlb_seq, __ATOMIC_ACQUIRE);
        resched_ipis = __atomic_load_n(&c->resched_ipis, __ATOMIC_RELAXED);
        resched_wakes = __atomic_load_n(&c->resched_wakes, __ATOMIC_RELAXED);
        timer_per_tick = __atomic_load_n(&c->timer_per_tick, __ATOMIC_RELAXED);
        timer_calib_counts = __atomic_load_n(&c->timer_calib_counts, __ATOMIC_RELAXED);
        timer_calib_ticks = __atomic_load_n(&c->timer_calib_ticks, __ATOMIC_RELAXED);
        timer_calib_ok = __atomic_load_n(&c->timer_calib_ok, __ATOMIC_ACQUIRE);
        kernel_dispatches = __atomic_load_n(&c->kernel_dispatches, __ATOMIC_RELAXED);
        last_kernel_slot = __atomic_load_n(&c->last_kernel_slot, __ATOMIC_RELAXED);
        call_ipis = __atomic_load_n(&c->call_ipis, __ATOMIC_RELAXED);
        call_seq = __atomic_load_n(&c->call_seq, __ATOMIC_ACQUIRE);
        kprintf("YEEYEEOS_PERCPU_CPU id=%u apic=%u online=%u stack_top=0x%llx irqs=%llu switches=%llu timer_ticks=%llu tss=0x%x ist1=0x%llx ist1_guard=%s ipis=%llu tlb_seq=%llu resched_ipis=%u resched_wakes=%u timer_per_tick=%u timer_calib_ticks=%u timer_calib_counts=%u timer_calib_ok=%u kernel_dispatches=%llu last_kernel_slot=%llu call_ipis=%llu call_seq=%llu\n",
                (unsigned)i, (unsigned)c->apic_id, (unsigned)(c->online ? 1u : 0u),
                (unsigned long long)c->kernel_stack_top,
                (unsigned long long)irqs, (unsigned long long)switches,
                (unsigned long long)timer_ticks, (unsigned)c->tss_selector,
                (unsigned long long)gdt_ist_top_va(i),
                guard_unmapped ? "unmapped" : "mapped",
                (unsigned long long)ipis, (unsigned long long)tlb_seq,
                (unsigned)resched_ipis, (unsigned)resched_wakes,
                (unsigned)timer_per_tick, (unsigned)timer_calib_ticks,
                (unsigned)timer_calib_counts, (unsigned)timer_calib_ok,
                (unsigned long long)kernel_dispatches,
                (unsigned long long)last_kernel_slot,
                (unsigned long long)call_ipis,
                (unsigned long long)call_seq);
    }
}

int percpu_self_test(void) {
    CpuState *cur = percpu_current();
    u64 gs_base = read_msr(MSR_GS_BASE);
    u32 base_present = percpu_present_count();
    u32 base_online = percpu_online_count();
    int fake;
    CpuState *fs;

    if (cur != &g_cpus[0]) return 0;
    if (cur->self != (u64)(uintptr_t)cur) return 0;
    if (gs_base != (u64)(uintptr_t)cur) return 0;
    if (cur->cpu_id != 0u || !cur->present || !cur->online) return 0;
    if (cur->apic_id != (u32)cpu_initial_apic_id()) return 0;
    if (cur->kernel_stack_top == 0u) return 0;
    if (cur->syscall_kstack_top != cur->kernel_stack_top) return 0;
    if (cur->current_slot != 0u) return 0;
    if (percpu_idle_stack_top(0u) != cur->kernel_stack_top) return 0;
    if (cur->tss_selector != 0x28u) return 0;
    if (apic_mode_active()) {
        if (__atomic_load_n(&cur->timer_calib_ok, __ATOMIC_ACQUIRE) != 1u) return 0;
        if (cur->timer_per_tick == 0u ||
            cur->timer_per_tick != apic_timer_per_tick()) return 0;
        if (cur->timer_calib_ticks == 0u || cur->timer_calib_counts == 0u) return 0;
    }
    if (percpu_find_cpu(cur->apic_id) != 0) return 0;
    if (base_online < 1u || base_present < 1u) return 0;

    /* Re-preparing the BSP's APIC ID must return the existing slot. */
    if (percpu_prepare_cpu(cur->apic_id) != 0) return 0;
    if (percpu_present_count() != base_present) return 0;

    if (base_present < PERCPU_MAX_CPUS && percpu_find_cpu(0xFEu) < 0) {
        fake = percpu_prepare_cpu(0xFEu);
        if (fake <= 0) return 0;
        if (percpu_find_cpu(0xFEu) != fake) return 0;
        if (percpu_present_count() != base_present + 1u) return 0;
        if (percpu_online_count() != base_online) return 0;
        fs = percpu_state((u32)fake);
        if (fs == (CpuState *)0) return 0;
        if (fs->self != (u64)(uintptr_t)fs || fs->cpu_id != (u32)fake ||
            fs->apic_id != 0xFEu || fs->online) {
            return 0;
        }
        if (percpu_mark_online((u32)fake) != 0) return 0;
        if (percpu_online_count() != base_online + 1u || !fs->online) return 0;
        percpu_mark_offline((u32)fake);
        if (percpu_online_count() != base_online || fs->online) return 0;
        if (percpu_release_cpu((u32)fake) != 0) return 0;
        if (percpu_find_cpu(0xFEu) != -1) return 0;
        if (percpu_present_count() != base_present) return 0;
    }
    return 1;
}
