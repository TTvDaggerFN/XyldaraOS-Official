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
 * (TR selector 0x28) and GS-based CpuState, enables its own LAPIC periodic
 * timer (vector 32, calibrated 100 Hz), marks its own slot online, and then
 * idles with interrupts enabled. The scheduler and system tick remain
 * single-CPU on the bootstrap CPU; APs never run scheduler tasks.
 */
#include "kernel.h"
#include "io.h"

#define AP_TRAMPOLINE_ADDR       0x8000ULL
#define AP_TRAMPOLINE_VECTOR     0x08u
#define AP_PARAM_ADDR            0x9000ULL
#define AP_TEMP_GDT_ADDR         0x9100ULL
#define AP_STACK_PAGES           4u
#define AP_STACK_REGION_PAGES    (AP_STACK_PAGES + 1u)
#define AP_FIRST_SIPI_TICKS      20u
#define AP_ONLINE_TIMEOUT_TICKS  100u
#define AP_TIMER_TIMEOUT_TICKS   50u
#define AP_TIMER_WAIT_TICKS      2u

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
    kprintf("YEEYEEOS_AP_ONLINE cpu=%u apic=%u stack_top=0x%llx guard=unmapped online_by=ap tss=0x%x ist1=0x%llx ist1_guard=unmapped timer=32 hz=%llu\n",
            (unsigned)cpu_id, (unsigned)slot->apic_id,
            (unsigned long long)slot->kernel_stack_top,
            (unsigned)slot->tss_selector,
            (unsigned long long)gdt_ist_top_va(cpu_id),
            (unsigned long long)pit_hz());
    kprintf("YEEYEEOS_AP_TIMER cpu=%u vector=32 hz=%llu irqs=%llu timer_ticks=%llu switches=%llu\n",
            (unsigned)cpu_id, (unsigned long long)pit_hz(),
            (unsigned long long)irqs, (unsigned long long)ticks,
            (unsigned long long)switches);
    return 0;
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
    kprintf("YEEYEEOS_SMP_SELFTEST result=%s present=%u online=%u aps_started=%u ap_timers=%u\n",
            ok ? "PASS" : "FAIL", (unsigned)present, (unsigned)online,
            (unsigned)started, (unsigned)timed);
    return ok;
}

/* C entry for each application processor. Runs on the AP's own stack after
 * the low trampoline enters long mode with the kernel PML4 and temp GDT. */
void ap_entry_c(u32 cpu_id, u64 stack_top) {
    int tss;

    gdt_init_ap();
    idt_init_ap();
    tss = gdt_ap_install(cpu_id);
    if (tss < 0) goto park;
    if (apic_ap_start() != 0) goto park;
    if (percpu_init_ap(cpu_id, stack_top, (u32)tss) != 0) goto park;

    /* Idle with interrupts enabled; the per-AP LAPIC timer wakes this loop
     * and its IRQ handler sends EOI. No scheduler or system tick here. */
    for (;;) {
        sti();
        hlt();
    }

park:
    cli();
    for (;;) {
        hlt();
    }
}
