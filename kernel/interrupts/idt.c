/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Interrupt descriptor table, 8259 PIC remap and IRQ dispatch. */
#include "kernel.h"
#include "io.h"

typedef struct PACKED {
    u16 offset_low;
    u16 selector;
    u8 ist;
    u8 type_attr;
    u16 offset_mid;
    u32 offset_high;
    u32 zero;
} IdtEntry;

typedef struct PACKED {
    u16 limit;
    u64 base;
} Idtr;

static IdtEntry g_idt[256] __attribute__((aligned(16)));
static Idtr g_idtr;

static void idt_set_gate(int vector, u64 handler, u8 ist) {
    g_idt[vector].offset_low = (u16)(handler & 0xFFFFu);
    g_idt[vector].selector = 0x08u;
    g_idt[vector].ist = ist;
    g_idt[vector].type_attr = 0x8Eu; /* present, ring 0, 64-bit interrupt gate */
    g_idt[vector].offset_mid = (u16)((handler >> 16) & 0xFFFFu);
    g_idt[vector].offset_high = (u32)((handler >> 32) & 0xFFFFFFFFu);
    g_idt[vector].zero = 0u;
}

void idt_init(void) {
    const u64 *stubs = (const u64 *)(uintptr_t)&isr_stub_table;
    int i;

    memset(g_idt, 0, sizeof(g_idt));
    for (i = 0; i < 51; i++) {
        /* Double fault uses IST1 so a bad kernel stack cannot hide the panic. */
        idt_set_gate(i, stubs[i], (u8)(i == 8 ? 1 : 0));
    }
    g_idtr.limit = (u16)(sizeof(g_idt) - 1u);
    g_idtr.base = (u64)(uintptr_t)&g_idt[0];
    idt_load(&g_idtr);
}

void idt_init_ap(void) {
    idt_load(&g_idtr);
}

void interrupts_enable(void) {
    sti();
}

void interrupts_disable(void) {
    cli();
}

void pic_remap(void) {
    /* ICW1: start cascaded initialisation. */
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    /* ICW2: vector offsets 32 and 40. */
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    /* ICW3: slave on IRQ2, master cascade identity 2. */
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    /* ICW4: 8086 mode. */
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    /* Mask all except IRQ0 (PIT), IRQ1 (keyboard), IRQ2 (cascade), and
     * IRQ12 (PS/2 mouse on the slave PIC). */
    outb(0x21, 0xF8); io_wait();
    outb(0xA1, 0xEF); io_wait();
}

void pic_mask_all(void) {
    outb(0x21, 0xFF); io_wait();
    outb(0xA1, 0xFF); io_wait();
}

void pic_send_eoi(u8 irq) {
    if (irq >= 8u) {
        outb(0xA0, 0x20);
    }
    outb(0x20, 0x20);
}

void isr_dispatch(Registers *regs) {
    u64 vector = regs->vector;

    if (vector == SMP_IPI_VECTOR) {
        smp_ipi_irq();
        return;
    }
    if (vector == SMP_RESCHED_VECTOR) {
        smp_resched_irq();
        return;
    }
    if (vector == SMP_CALL_VECTOR) {
        smp_call_irq();
        return;
    }
    if (vector < 32u) {
        /* Exceptions from ring 3 kill only the current user process. */
        if ((regs->cs & 3u) == 3u) {
            sched_user_fault(regs);
        }
        panic_exception(regs);
    }
    if (vector < 48u) {
        u8 irq = (u8)(vector - 32u);
        u32 cpu = percpu_current_id();
        percpu_note_irq();
        if (apic_mode_active()) {
            if (irq == 0u) {
                percpu_note_timer_tick();
                if (cpu == 0u) {
                    spinlock_irq_probe();
                    timer_tick();
                    apic_send_eoi();
                } else {
                    apic_send_eoi();
                }
                /* Every CPU slices its own ring-3 task; only the bootstrap
                 * CPU advances sleepers and priority aging (global tick). */
                sched_timer_irq(regs);
            } else if (irq == 1u) {
                if (cpu == 0u) keyboard_irq();
                apic_send_eoi();
            } else if (irq == 2u) {
                /* Vector 34 carries the IOAPIC route for PS/2 mouse IRQ12. */
                if (cpu == 0u) mouse_irq();
                apic_send_eoi();
            } else if (irq != 15u) {
                /* Vector 47 is the LAPIC spurious vector; it needs no EOI. */
                apic_send_eoi();
            }
            return;
        }
        if (cpu != 0u) {
            /* APs stay disabled without APIC mode; acknowledge and return. */
            pic_send_eoi(irq);
            return;
        }
        if (irq == 0u) {
            spinlock_irq_probe();
            percpu_note_timer_tick();
            pit_irq();
        } else if (irq == 1u) {
            keyboard_irq();
        } else if (irq == 12u) {
            mouse_irq();
        }
        pic_send_eoi(irq);
        if (irq == 0u) {
            sched_timer_irq(regs);
        }
    }
}
