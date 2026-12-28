/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Local APIC timer and I/O APIC keyboard routing. The LAPIC timer is
 * calibrated on the bootstrap CPU against five PIT ticks while the legacy
 * PIC is still active. If calibration or IOAPIC setup fails, the PIC/PIT
 * path stays in control. Each started AP calibrates its own LAPIC timer
 * against the 100 Hz system tick and starts its periodic timer with the rate
 * it measured (apic_ap_start()).
 */
#include "kernel.h"
#include "io.h"

#define MSR_IA32_APIC_BASE       0x1Bu
#define LAPIC_REG_ID             0x020u
#define LAPIC_REG_VERSION        0x030u
#define LAPIC_REG_TPR            0x080u
#define LAPIC_REG_EOI            0x0B0u
#define LAPIC_REG_SVR            0x0F0u
#define LAPIC_REG_LVT_TIMER      0x320u
#define LAPIC_REG_LVT_LINT0      0x350u
#define LAPIC_REG_LVT_LINT1      0x360u
#define LAPIC_REG_LVT_ERROR      0x370u
#define LAPIC_REG_TIMER_INIT     0x380u
#define LAPIC_REG_TIMER_CURRENT  0x390u
#define LAPIC_REG_DIVIDE         0x3E0u
#define LAPIC_REG_ICR_LOW        0x300u
#define LAPIC_REG_ICR_HIGH       0x310u
#define LAPIC_ICR_DELIVERY_STATUS (1u << 12)
#define LAPIC_ICR_INIT_ASSERT    0x00004500u /* INIT, level assert, edge */
#define LAPIC_ICR_STARTUP        0x00000600u /* STARTUP; low byte is vector */

#define LAPIC_LVT_MASKED         (1u << 16)
#define LAPIC_LVT_PERIODIC       (1u << 17)
#define LAPIC_LVT_EXTINT         (7u << 8)
#define LAPIC_TIMER_VECTOR       32u
#define LAPIC_SPURIOUS_VECTOR    47u
#define LAPIC_DIVIDE_BY_16       0x003u
#define LAPIC_CALIBRATION_COUNT  0xFFFFFFFFu
#define AP_CALIBRATION_TICKS     10u
#define AP_CALIBRATION_SPIN      200000000ULL

#define IOAPIC_REG_ID            0x00u
#define IOAPIC_REG_VERSION       0x01u
#define IOAPIC_REG_REDTBL        0x10u
#define IOAPIC_KEYBOARD_VECTOR   33u
#define IOAPIC_MOUSE_VECTOR      34u
#define IOAPIC_MAX_ENTRIES       240u

static int g_lapic_started;
static int g_apic_mode;
static u64 g_lapic_base;
static u8 g_lapic_id;
static u64 g_ioapic_base;
static u8 g_ioapic_id;
static u32 g_ioapic_entries;
static u32 g_keyboard_gsi;
static u32 g_mouse_gsi;
static u32 g_timer_per_tick;
static u64 g_calibration_counts;
static u32 g_calibration_pit_ticks;

static u32 mmio_read32(u64 addr) {
    return *(volatile u32 *)(uintptr_t)addr;
}

static void mmio_write32(u64 addr, u32 value) {
    *(volatile u32 *)(uintptr_t)addr = value;
    __asm__ volatile("" ::: "memory");
}

static u32 lapic_read(u32 offset) {
    return mmio_read32(g_lapic_base + (u64)offset);
}

static void lapic_write(u32 offset, u32 value) {
    mmio_write32(g_lapic_base + (u64)offset, value);
}

static u32 ioapic_read_at(u64 base, u32 reg) {
    mmio_write32(base, reg);
    (void)mmio_read32(base);
    return mmio_read32(base + 0x10u);
}

static void ioapic_write_at(u64 base, u32 reg, u32 value) {
    mmio_write32(base, reg);
    (void)mmio_read32(base);
    mmio_write32(base + 0x10u, value);
}

static void ioapic_mask_all_at(u64 base, u32 entries) {
    u32 i;

    for (i = 0; i < entries; i++) {
        ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * i, 1u << 16);
        ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * i + 1u, 0u);
    }
}

static void lapic_stop_timer(void) {
    if (g_lapic_base == 0u) return;
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_LVT_MASKED | LAPIC_TIMER_VECTOR);
    lapic_write(LAPIC_REG_TIMER_INIT, 0u);
}

static void lapic_software_off(void) {
    lapic_stop_timer();
    if (g_lapic_base != 0u) {
        /* Keep LINT0 in ExtINT mode so legacy PIC interrupts still reach the
         * CPU during calibration and after a fallback to PIC/PIT. */
        lapic_write(LAPIC_REG_LVT_LINT0, LAPIC_LVT_EXTINT);
        lapic_write(LAPIC_REG_LVT_LINT1, LAPIC_LVT_MASKED);
        lapic_write(LAPIC_REG_LVT_ERROR, LAPIC_LVT_MASKED);
    }
    g_lapic_started = 0;
}

static int lapic_enable(void) {
    const AcpiInfo *acpi = acpi_info();
    u64 base;
    u64 msr;
    u64 desired;
    u32 version;
    u8 id;

    if (!acpi_madt_ready() || !cpu_has_apic()) return -1;
    base = acpi->local_apic_base;
    if (base == 0u || (base & 0xFFFULL) != 0u ||
        base + YEE_PAGE_SIZE > vmm_identity_bytes()) {
        return -1;
    }

    msr = read_msr(MSR_IA32_APIC_BASE);
    desired = (msr & ~0x0000000FFFFFF000ULL) | (base & 0x0000000FFFFFF000ULL);
    desired |= (1ULL << 11);   /* APIC global enable */
    desired &= ~(1ULL << 10);  /* use xAPIC MMIO, not x2APIC */
    if (desired != msr) {
        write_msr(MSR_IA32_APIC_BASE, desired);
    }

    g_lapic_base = base;
    version = lapic_read(LAPIC_REG_VERSION);
    if ((version & 0xFFu) < 0x10u) {
        g_lapic_base = 0u;
        return -1;
    }
    id = (u8)((lapic_read(LAPIC_REG_ID) >> 24) & 0xFFu);
    if (id != cpu_initial_apic_id()) {
        g_lapic_base = 0u;
        return -1;
    }
    g_lapic_id = id;

    lapic_write(LAPIC_REG_TPR, 0u);
    lapic_write(LAPIC_REG_SVR, 0x100u | LAPIC_SPURIOUS_VECTOR);
    lapic_write(LAPIC_REG_EOI, 0u);
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_LVT_MASKED | LAPIC_TIMER_VECTOR);
    lapic_write(LAPIC_REG_LVT_LINT0, LAPIC_LVT_EXTINT);
    lapic_write(LAPIC_REG_LVT_LINT1, LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_LVT_ERROR, LAPIC_LVT_MASKED);
    g_lapic_started = 1;
    return 0;
}

static u32 ioapic_redtbl_low(u32 vector, u16 flags) {
    u32 low = vector;

    if ((flags & 0x3u) == 0x3u) {
        low |= 1u << 13; /* active-low polarity */
    }
    if (((flags >> 2) & 0x3u) == 0x3u) {
        low |= 1u << 15; /* level-triggered */
    }
    return low;
}

/* Route legacy IRQ1 (keyboard) to vector 33 and IRQ12 (PS/2 mouse) to
 * vector 34 through the IOAPIC that owns both GSIs. */
static int configure_ioapic_inputs(u64 *base_out, u8 *id_out,
                                   u32 *entries_out, u32 *kb_gsi_out,
                                   u32 *mouse_gsi_out) {
    u32 kb_gsi = 1u;
    u32 mouse_gsi = 12u;
    u16 kb_flags = 0u;
    u16 mouse_flags = 0u;
    u64 base = 0u;
    u64 mouse_base = 0u;
    u8 id = 0u;
    u8 mouse_id = 0u;
    u32 base_gsi = 0u;
    u32 mouse_base_gsi = 0u;
    u32 version;
    u32 entries;
    u32 kb_pin;
    u32 mouse_pin;
    u32 i;

    if (acpi_irq_route(1, &kb_gsi, &kb_flags) != 0) return -1;
    if (acpi_ioapic_for_gsi(kb_gsi, &base, &id, &base_gsi) != 0) return -1;
    if (base == 0u || (base & 0xFFFULL) != 0u ||
        base + 0x100u > vmm_identity_bytes() || kb_gsi < base_gsi) {
        return -1;
    }

    version = ioapic_read_at(base, IOAPIC_REG_VERSION);
    entries = ((version >> 16) & 0xFFu) + 1u;
    if (entries < 1u || entries > IOAPIC_MAX_ENTRIES) return -1;
    kb_pin = kb_gsi - base_gsi;
    if (kb_pin >= entries) return -1;

    if (acpi_irq_route(12, &mouse_gsi, &mouse_flags) != 0) return -1;
    if (acpi_ioapic_for_gsi(mouse_gsi, &mouse_base, &mouse_id, &mouse_base_gsi) != 0) {
        return -1;
    }
    if (mouse_base != base || mouse_gsi < base_gsi) return -1;
    mouse_pin = mouse_gsi - base_gsi;
    if (mouse_pin >= entries || mouse_pin == kb_pin) return -1;

    ioapic_mask_all_at(base, entries);
    ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * kb_pin + 1u,
                    ((u32)g_lapic_id) << 24);
    ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * kb_pin,
                    ioapic_redtbl_low(IOAPIC_KEYBOARD_VECTOR, kb_flags));
    ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * mouse_pin + 1u,
                    ((u32)g_lapic_id) << 24);
    ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * mouse_pin,
                    ioapic_redtbl_low(IOAPIC_MOUSE_VECTOR, mouse_flags));

    if ((ioapic_read_at(base, IOAPIC_REG_REDTBL + 2u * kb_pin) & 0xFFu) !=
            IOAPIC_KEYBOARD_VECTOR ||
        (ioapic_read_at(base, IOAPIC_REG_REDTBL + 2u * mouse_pin) & 0xFFu) !=
            IOAPIC_MOUSE_VECTOR) {
        for (i = 0; i < entries; i++) {
            ioapic_write_at(base, IOAPIC_REG_REDTBL + 2u * i, 1u << 16);
        }
        return -1;
    }

    *base_out = base;
    *id_out = id;
    *entries_out = entries;
    *kb_gsi_out = kb_gsi;
    *mouse_gsi_out = mouse_gsi;
    return 0;
}

int apic_timer_calibrate_start(void) {
    if (g_apic_mode || g_lapic_started) return -1;
    if (lapic_enable() != 0) return -1;

    /* One-shot, unmasked, maximum count: no interrupt can arrive in 50 ms. */
    lapic_write(LAPIC_REG_DIVIDE, LAPIC_DIVIDE_BY_16);
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR);
    lapic_write(LAPIC_REG_TIMER_INIT, LAPIC_CALIBRATION_COUNT);
    return 0;
}

int apic_timer_calibrate_finish(u64 pit_elapsed_ticks) {
    u32 current;
    u64 counts;
    u64 per_tick;

    if (!g_lapic_started || g_apic_mode) return -1;

    current = lapic_read(LAPIC_REG_TIMER_CURRENT);
    lapic_stop_timer();
    if (pit_elapsed_ticks == 0u) {
        lapic_software_off();
        return -1;
    }

    counts = (u64)LAPIC_CALIBRATION_COUNT - (u64)current;
    g_calibration_counts = counts;
    g_calibration_pit_ticks = (u32)pit_elapsed_ticks;
    per_tick = counts / pit_elapsed_ticks;
    if (current == 0u || counts == 0u || per_tick < 1000u ||
        per_tick > 0xFFFFFFFFULL) {
        lapic_software_off();
        return -1;
    }

    {
        u64 io_base = 0u;
        u8 io_id = 0u;
        u32 kb_gsi = 0u;
        u32 mouse_gsi = 0u;
        u32 io_entries = 0u;

        if (configure_ioapic_inputs(&io_base, &io_id, &io_entries, &kb_gsi,
                                    &mouse_gsi) != 0) {
            lapic_software_off();
            return -1;
        }
        g_ioapic_base = io_base;
        g_ioapic_id = io_id;
        g_keyboard_gsi = kb_gsi;
        g_mouse_gsi = mouse_gsi;
        g_ioapic_entries = io_entries;
    }

    pic_mask_all();
    g_timer_per_tick = (u32)per_tick;
    g_apic_mode = 1;
    lapic_write(LAPIC_REG_DIVIDE, LAPIC_DIVIDE_BY_16);
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_LVT_PERIODIC);
    lapic_write(LAPIC_REG_TIMER_INIT, g_timer_per_tick);
    return 0;
}

void apic_timer_abort(void) {
    if (g_apic_mode) return;
    lapic_software_off();
}

void apic_fallback_to_pic(void) {
    g_apic_mode = 0;
    lapic_software_off();
    if (g_ioapic_base != 0u && g_ioapic_entries > 0u) {
        ioapic_mask_all_at(g_ioapic_base, g_ioapic_entries);
    }
    g_ioapic_base = 0u;
    g_ioapic_id = 0u;
    g_ioapic_entries = 0u;
    g_keyboard_gsi = 0u;
    g_mouse_gsi = 0u;
    g_timer_per_tick = 0u;
    pic_remap();
}

int apic_mode_active(void) {
    return g_apic_mode;
}

void apic_send_eoi(void) {
    if (g_lapic_base != 0u) {
        lapic_write(LAPIC_REG_EOI, 0u);
    }
}

static int lapic_wait_idle(void) {
    u32 spin;

    for (spin = 0u; spin < 1000000u; spin++) {
        if ((lapic_read(LAPIC_REG_ICR_LOW) & LAPIC_ICR_DELIVERY_STATUS) == 0u) {
            return 0;
        }
        __asm__ volatile("pause");
    }
    return -1;
}

static int lapic_send_ipi(u32 apic_id, u32 icr_low) {
    if (!g_apic_mode || g_lapic_base == 0u || apic_id > 255u) return -1;
    if (lapic_wait_idle() != 0) return -1;
    lapic_write(LAPIC_REG_ICR_HIGH, (apic_id & 0xFFu) << 24);
    lapic_write(LAPIC_REG_ICR_LOW, icr_low);
    return lapic_wait_idle();
}

int apic_send_init_ipi(u32 apic_id) {
    return lapic_send_ipi(apic_id, LAPIC_ICR_INIT_ASSERT);
}

int apic_send_sipi(u32 apic_id, u8 vector) {
    return lapic_send_ipi(apic_id, LAPIC_ICR_STARTUP | (u32)vector);
}

/* Fixed-delivery physical IPI to one CPU. Vectors below 48 are reserved for
 * exceptions, PIC/IOAPIC IRQs, and the LAPIC timer/keyboard; 48, 49, and 50
 * are the SMP shootdown/barrier, reschedule, and call-function IPI vectors. */
int apic_send_ipi(u32 apic_id, u8 vector) {
    if (vector < 48u) return -1;
    return lapic_send_ipi(apic_id, (u32)vector);
}

/* Enable the calling application processor's own LAPIC, calibrate its timer
 * against the global 100 Hz system tick, and start its periodic timer on
 * vector 32 at the rate this AP measured. The count runs one-shot from the
 * maximum value across AP_CALIBRATION_TICKS tick edges. Runs with interrupts
 * disabled; pending timer interrupts are delivered after the AP does STI. */
int apic_ap_start(u32 *per_tick_out, u32 *counts_out, u32 *ticks_out) {
    u64 base;
    u64 msr;
    u64 desired;
    u64 now;
    u64 start;
    u64 elapsed;
    u64 counts;
    u64 per_tick;
    u64 spin;
    u32 current;
    u8 id;

    if (per_tick_out == (u32 *)0 || counts_out == (u32 *)0 ||
        ticks_out == (u32 *)0) {
        return -1;
    }
    *per_tick_out = 0u;
    *counts_out = 0u;
    *ticks_out = 0u;
    if (!g_apic_mode || g_lapic_base == 0u || g_timer_per_tick == 0u) return -1;
    base = g_lapic_base;
    msr = read_msr(MSR_IA32_APIC_BASE);
    desired = (msr & ~0x0000000FFFFFF000ULL) | (base & 0x0000000FFFFFF000ULL);
    desired |= (1ULL << 11);   /* APIC global enable */
    desired &= ~(1ULL << 10);  /* use xAPIC MMIO, not x2APIC */
    if (desired != msr) {
        write_msr(MSR_IA32_APIC_BASE, desired);
    }

    id = (u8)((lapic_read(LAPIC_REG_ID) >> 24) & 0xFFu);
    if (id != cpu_current_apic_id()) return -1;

    lapic_write(LAPIC_REG_TPR, 0u);
    lapic_write(LAPIC_REG_EOI, 0u);
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_LVT_MASKED | LAPIC_TIMER_VECTOR);
    lapic_write(LAPIC_REG_LVT_LINT0, LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_LVT_LINT1, LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_LVT_ERROR, LAPIC_LVT_MASKED);
    lapic_write(LAPIC_REG_SVR, 0x100u | LAPIC_SPURIOUS_VECTOR);
    lapic_write(LAPIC_REG_DIVIDE, LAPIC_DIVIDE_BY_16);
    lapic_write(LAPIC_REG_TIMER_INIT, 0u);

    /* Align the measurement with a system tick edge, then count for
     * AP_CALIBRATION_TICKS tick edges on this AP's own LAPIC. */
    now = pit_ticks_peek();
    for (spin = 0u; spin < AP_CALIBRATION_SPIN; spin++) {
        if (now != pit_ticks_peek()) break;
        __asm__ volatile("pause");
    }
    if (now == pit_ticks_peek()) return -1;
    start = pit_ticks_peek();
    lapic_write(LAPIC_REG_DIVIDE, LAPIC_DIVIDE_BY_16);
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR);
    lapic_write(LAPIC_REG_TIMER_INIT, LAPIC_CALIBRATION_COUNT);
    for (spin = 0u; spin < AP_CALIBRATION_SPIN; spin++) {
        if (pit_ticks_peek() - start >= AP_CALIBRATION_TICKS) break;
        __asm__ volatile("pause");
    }
    elapsed = pit_ticks_peek() - start;
    current = lapic_read(LAPIC_REG_TIMER_CURRENT);
    lapic_stop_timer();
    if (elapsed < AP_CALIBRATION_TICKS || current == 0u) return -1;

    counts = (u64)LAPIC_CALIBRATION_COUNT - (u64)current;
    per_tick = counts / elapsed;
    if (counts == 0u || per_tick < 1000u || per_tick > 0xFFFFFFFFULL) {
        return -1;
    }

    lapic_write(LAPIC_REG_DIVIDE, LAPIC_DIVIDE_BY_16);
    lapic_write(LAPIC_REG_LVT_TIMER, LAPIC_TIMER_VECTOR | LAPIC_LVT_PERIODIC);
    lapic_write(LAPIC_REG_TIMER_INIT, (u32)per_tick);
    *per_tick_out = (u32)per_tick;
    *counts_out = (u32)counts;
    *ticks_out = (u32)elapsed;
    return 0;
}

const char *apic_timer_source(void) {
    return g_apic_mode ? "lapic" : "pit";
}

u64 apic_lapic_base(void) {
    return g_apic_mode ? g_lapic_base : 0u;
}

u64 apic_ioapic_base(void) {
    return g_apic_mode ? g_ioapic_base : 0u;
}

u32 apic_timer_per_tick(void) {
    return g_apic_mode ? g_timer_per_tick : 0u;
}

u32 apic_timer_calibration_counts(void) {
    return g_apic_mode ? (u32)g_calibration_counts : 0u;
}

u32 apic_timer_calibration_ticks(void) {
    return g_apic_mode ? g_calibration_pit_ticks : 0u;
}

u32 apic_keyboard_gsi(void) {
    return g_apic_mode ? g_keyboard_gsi : 0u;
}

u32 apic_mouse_gsi(void) {
    return g_apic_mode ? g_mouse_gsi : 0u;
}

void apic_print_status(void) {
    const AcpiInfo *acpi = acpi_info();

    klog("INTERRUPT CONTROLLER");
    if (acpi->madt_found) {
        klog("  ACPI MADT: 0x%llx; %u enabled CPU(s), %u IOAPIC(s), %u override(s)",
             (unsigned long long)acpi->madt_addr,
             (unsigned)acpi->enabled_cpus, (unsigned)acpi->ioapic_count,
             (unsigned)acpi->override_count);
        klog("  root table: %s at 0x%llx; LAPIC base 0x%llx",
             acpi->root_is_xsdt ? "XSDT" : "RSDT",
             (unsigned long long)acpi->root_addr,
             (unsigned long long)acpi->local_apic_base);
        if (acpi->ioapic_count > 0u) {
            klog("  IOAPIC0: id=%u base=0x%llx gsi_base=%u",
                 (unsigned)acpi->ioapics[0].id,
                 (unsigned long long)acpi->ioapics[0].base,
                 (unsigned)acpi->ioapics[0].gsi_base);
        }
    } else {
        klog("  ACPI MADT: not available (RSDP 0x%llx)",
             (unsigned long long)acpi->rsdp_addr);
    }
    if (g_apic_mode) {
        klog("  mode: LAPIC timer + IOAPIC keyboard (8259 PIC masked)");
        klog("  timer: LAPIC periodic %llu Hz, vector 32, %u counts/tick",
             (unsigned long long)pit_hz(), (unsigned)g_timer_per_tick);
        klog("  calibration: %llu LAPIC counts over %u PIT ticks",
             (unsigned long long)g_calibration_counts,
             (unsigned)g_calibration_pit_ticks);
        klog("  keyboard: IOAPIC GSI %u -> vector 33; LAPIC id=%u base=0x%llx",
             (unsigned)g_keyboard_gsi, (unsigned)g_lapic_id,
             (unsigned long long)g_lapic_base);
        klog("  mouse: IOAPIC GSI %u -> vector 34 (PS/2 aux)",
             (unsigned)g_mouse_gsi);
    } else {
        klog("  mode: 8259 PIC + PIT fallback");
        klog("  timer: PIT IRQ0 %llu Hz, vector 32",
             (unsigned long long)pit_hz());
        klog("  keyboard: PIC IRQ1, vector 33");
        klog("  mouse: PIC IRQ12, vector 44 (PS/2 aux)");
    }
    kprintf("YEEYEEOS_APIC mode=%s timer=%s hz=%llu vector=32 keyboard_gsi=%u keyboard_vector=33 lapic=0x%llx lapic_id=%u ioapic=0x%llx ioapic_id=%u per_tick=%u mouse_gsi=%u mouse_vector=34\n",
            g_apic_mode ? "apic" : "pic",
            apic_timer_source(),
            (unsigned long long)pit_hz(),
            (unsigned)g_apic_mode ? g_keyboard_gsi : 0u,
            (unsigned long long)apic_lapic_base(),
            (unsigned)g_lapic_id,
            (unsigned long long)apic_ioapic_base(),
            (unsigned)g_ioapic_id,
            (unsigned)g_timer_per_tick,
            (unsigned)g_apic_mode ? g_mouse_gsi : 0u);
}

void apic_print_boot_status(void) {
    kprintf("YEEYEEOS_INTERRUPTS mode=%s timer=%s hz=%llu vector=32 keyboard_gsi=%u keyboard_vector=33 lapic=0x%llx ioapic=0x%llx mouse_gsi=%u mouse_vector=34\n",
            g_apic_mode ? "apic" : "pic",
            apic_timer_source(),
            (unsigned long long)pit_hz(),
            (unsigned)apic_keyboard_gsi(),
            (unsigned long long)apic_lapic_base(),
            (unsigned long long)apic_ioapic_base(),
            (unsigned)apic_mouse_gsi());
}
