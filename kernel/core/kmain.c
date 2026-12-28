/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS kernel entry in C. Copies the boot handoff, installs the kernel's
 * own page tables and core subsystems, then starts the interactive shell.
 */
#include "kernel.h"
#include "io.h"
#include "../../shared/yee_format.h"

#define MEMMAP_COPY_CAPACITY 65536u

BootInfo g_bootinfo;
static u8 g_memmap_copy[MEMMAP_COPY_CAPACITY] __attribute__((aligned(16)));

static void init_failure(const char *what) {
    kprintf("[KERNEL] FATAL: %s\n", what);
    kprintf("YEEYEEOS_KERNEL_INIT_FAILED reason=%s\n", what);
    for (;;) {
        cli();
        hlt();
    }
}

void kernel_main(BootInfo *raw) {
    int i;
    int pmm_test = 0;
    int heap_test = 0;
    int smp_ok = 0;
    BootInfo tmp;

    serial_init();
    kprintf("\n[KERNEL] YeeYeeOS 0.3.0 (Down South) kernel starting\n");

    if (raw == (BootInfo *)0) {
        init_failure("BootInfo pointer is null");
    }
    memcpy(&tmp, raw, sizeof(tmp));
    if (tmp.magic != YEE_BOOTINFO_MAGIC || tmp.version != YEE_BOOTINFO_VERSION ||
        tmp.size != sizeof(BootInfo)) {
        kprintf("[KERNEL] BootInfo magic=0x%llx version=%u size=%u expected=%u\n",
                (unsigned long long)tmp.magic, (unsigned)tmp.version,
                (unsigned)tmp.size, (unsigned)sizeof(BootInfo));
        init_failure("Invalid BootInfo from bootloader");
    }
    if (tmp.memmap_addr == 0u || tmp.memmap_size == 0u ||
        tmp.memmap_desc_size < 40u || tmp.memmap_size > MEMMAP_COPY_CAPACITY) {
        init_failure("Missing or oversized UEFI memory map");
    }
    g_bootinfo = tmp;
    memcpy(g_memmap_copy, (const void *)(uintptr_t)tmp.memmap_addr, (size_t)tmp.memmap_size);
    g_bootinfo.memmap_addr = (u64)(uintptr_t)&g_memmap_copy[0];

    if (g_bootinfo.fb_base + g_bootinfo.fb_size > vmm_identity_bytes() ||
        g_bootinfo.fb_base + g_bootinfo.fb_size < g_bootinfo.fb_base) {
        init_failure("Framebuffer is outside the phase-1 4 GiB identity map");
    }

    kprintf("[KERNEL] BootInfo copied (%u bytes); memory map %u entries of %llu bytes\n",
            (unsigned)g_bootinfo.size, (unsigned)g_bootinfo.memmap_entry_count,
            (unsigned long long)g_bootinfo.memmap_desc_size);

    vmm_init_identity();
    kprintf("[KERNEL] Private 4 GiB identity page tables active; CR3=0x%llx\n",
            (unsigned long long)vmm_cr3());

    cpu_detect();
    kprintf("[KERNEL] CPU: %s / %s\n", cpu_vendor(), cpu_brand());
    kprintf("YEEYEEOS_CPU_STATE fpu=%s sse=%s smep=%s smap=%s avx=%s\n",
            cpu_xsave_active() ? "xsave" : (cpu_fpu_active() ? "fxsave" : "none"),
            (cpu_fpu_active() && cpu_has_sse()) ? "on" : "off",
            cpu_smep_active() ? "on" : "off",
            cpu_smap_active() ? "on" : "off",
            cpu_avx_active() ? "on" : "off");
    kprintf("[KERNEL] CPU isolation: XSAVE=%s FXSAVE=%s AVX=%s SMEP=%s SMAP=%s\n",
            cpu_xsave_active() ? "on" : "off",
            cpu_fpu_active() ? "on" : "off",
            cpu_avx_active() ? "on" : "off",
            cpu_smep_active() ? "on" : "off",
            cpu_smap_active() ? "on" : "off");

    pci_init();
    kprintf("[KERNEL] PCI: %d device(s) discovered%s\n", pci_device_count(),
            pci_was_truncated() ? " (scan limit reached)" : "");

    if (fb_init(&g_bootinfo) != 0) {
        init_failure("Framebuffer initialisation failed");
    }
    kprintf("[KERNEL] Framebuffer %ux%u, pitch %u, format %u\n",
            (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height,
            (unsigned)g_bootinfo.fb_pitch, (unsigned)g_bootinfo.fb_format);

    gdt_init();
    idt_init();
    percpu_init_bsp((u64)(uintptr_t)&kernel_stack_top[0]);
    kprintf("[KERNEL] GDT and IDT installed; per-CPU GS base ready\n");

    pmm_init(&g_bootinfo);
    if (pmm_free_pages_count() == 0u) {
        init_failure("No usable physical memory found");
    }
    kprintf("[KERNEL] PMM: %llu MiB tracked, %llu pages tracked, %llu free\n",
            (unsigned long long)(pmm_usable_bytes() >> 20),
            (unsigned long long)pmm_tracked_pages(),
            (unsigned long long)pmm_free_pages_count());
    pmm_test = pmm_self_test();
    if (pmm_test) g_bootinfo.boot_flags |= YEE_BF_PMM_TEST;
    kprintf("[KERNEL] PMM alloc/write/free self-test: %s\n", pmm_test ? "PASS" : "FAIL");
    hw_emit_serial_inventory();

    hardening_init();
    acpi_init();
    percpu_register_madt_cpus();

    kheap_init();
    heap_test = kheap_self_test();
    if (heap_test) g_bootinfo.boot_flags |= YEE_BF_HEAP_TEST;
    kprintf("[KERNEL] Kernel heap: %llu KiB, self-test: %s\n",
            (unsigned long long)(kheap_capacity() >> 10), heap_test ? "PASS" : "FAIL");

    ipc_init();
    sched_init();
    {
        int hard_ok = hardening_self_test();
        kprintf("[KERNEL] Hardening self-test (W^X + stack guards): %s\n",
                hard_ok ? "PASS" : "FAIL");
        kprintf("YEEYEEOS_HARDENING_SELFTEST result=%s\n", hard_ok ? "PASS" : "FAIL");
        if (!hard_ok) init_failure("Kernel hardening self-test failed");
    }
    kprintf("[KERNEL] TSS/IST, syscall MSRs and scheduler ready (syscall=%s nx=%s)\n",
            cpu_has_syscall() ? "yes" : "no", cpu_nx_active() ? "yes" : "no");
    kprintf("[KERNEL] Stack canary: active (global guard, stack-protector-strong)\n");
    {
        int elf_ok = elf64_self_test();
        int prio_ok = sched_priority_self_test();
        kprintf("[KERNEL] ELF64 loader self-test: %s\n", elf_ok ? "PASS" : "FAIL");
        kprintf("[KERNEL] Scheduler priority aging self-test: %s\n", prio_ok ? "PASS" : "FAIL");
    }
    kprintf("[KERNEL] IPC ready: pipes and message queues; kworker + idle tasks\n");

    pic_remap();
    pit_init();
    keyboard_init();
    mouse_init();
    {
        int calibrating = 0;
        int ticks_ok = 0;

        if (acpi_madt_ready() && apic_timer_calibrate_start() == 0) {
            calibrating = 1;
        } else if (acpi_madt_ready()) {
            kprintf("[KERNEL] LAPIC start failed; using PIC/PIT fallback\n");
        }
        interrupts_enable();
        if (calibrating) {
            u64 start_ticks = pit_ticks();
            u64 elapsed_ticks;
            u64 flags;
            int lapic_running = 0;

            for (i = 0; i < 20000 && pit_ticks() < start_ticks + 5u; i++) {
                hlt();
            }
            elapsed_ticks = pit_ticks() - start_ticks;
            flags = irq_save();
            if (elapsed_ticks >= 5u &&
                apic_timer_calibrate_finish(elapsed_ticks) == 0) {
                u64 base_ticks = pit_ticks();
                u64 spin;
                irq_restore(flags);
                /* Busy-wait with interrupts enabled: a broken LAPIC timer
                 * cannot hang hlt with the legacy PIC already masked. */
                for (spin = 0; spin < 400000000ULL &&
                     pit_ticks() < base_ticks + 3u; spin++) {
                    __asm__ volatile("pause");
                }
                if (pit_ticks() >= base_ticks + 3u) {
                    lapic_running = 1;
                } else {
                    interrupts_disable();
                    apic_fallback_to_pic();
                    kprintf("[KERNEL] LAPIC timer timeout; using PIC/PIT fallback\n");
                    interrupts_enable();
                }
            } else {
                apic_timer_abort();
                irq_restore(flags);
                kprintf("[KERNEL] LAPIC calibration failed; using PIC/PIT fallback\n");
            }
            ticks_ok = lapic_running;
        }
        if (!ticks_ok) {
            u64 wait_start = pit_ticks();
            for (i = 0; i < 20000 && pit_ticks() < wait_start + 3u; i++) {
                hlt();
            }
            ticks_ok = pit_ticks() >= wait_start + 3u;
        }
        if (ticks_ok) {
            g_bootinfo.boot_flags |= YEE_BF_INTERRUPTS;
        }
        if (apic_mode_active()) {
            percpu_record_timer_calibration(0u, apic_timer_per_tick(),
                                            apic_timer_calibration_counts(),
                                            apic_timer_calibration_ticks());
        }
        kprintf("[KERNEL] Timer source: %s; timer ticks after IRQ test: %llu\n",
                apic_timer_source(), (unsigned long long)pit_ticks());
        apic_print_boot_status();
    }
    {
        int percpu_ok = percpu_self_test();
        int spinlock_ok = spinlock_self_test();
        kprintf("[KERNEL] Per-CPU state self-test: %s\n", percpu_ok ? "PASS" : "FAIL");
        kprintf("YEEYEEOS_PERCPU_SELFTEST result=%s\n", percpu_ok ? "PASS" : "FAIL");
        kprintf("[KERNEL] Spinlock self-test (trylock, irqsave, timer-IRQ contention): %s\n",
                spinlock_ok ? "PASS" : "FAIL");
        kprintf("YEEYEEOS_SPINLOCK_SELFTEST result=%s\n", spinlock_ok ? "PASS" : "FAIL");
        if (!percpu_ok || !spinlock_ok) init_failure("SMP groundwork self-test failed");
    }
    smp_ok = smp_start_aps();
    kprintf("[KERNEL] AP startup self-test: %s\n", smp_ok ? "PASS" : "FAIL");
    if (!smp_ok) init_failure("AP startup self-test failed");

    klog("YEEYEEOS 0.3.0 // DOWN SOUTH");
    klog("[OK] BootInfo copied: %u bytes", (unsigned)g_bootinfo.size);
    klog("[OK] Private page tables: 4 GiB identity");
    klog("[OK] UEFI framebuffer %ux%u", (unsigned)g_bootinfo.fb_width,
         (unsigned)g_bootinfo.fb_height);
    klog("[OK] GDT + IDT installed");
    klog("[OK] Physical memory: %llu MB tracked", (unsigned long long)(pmm_usable_bytes() >> 20));
    klog("[%s] PMM alloc/write/free self-test", pmm_test ? "OK" : "FAIL");
    klog("[%s] Kernel heap %u KB self-test", heap_test ? "OK" : "FAIL",
         (unsigned)(kheap_capacity() >> 10));
    klog("[OK] Ring-3, syscalls and scheduler ready");
    klog("[OK] Kernel stack canary active");
    klog("[OK] Kernel W^X and stack guard pages active");
    klog("[%s] SMP: %u online of %u CPU(s); spinlocks ready",
         smp_ok ? "OK" : "FAIL", (unsigned)percpu_online_count(),
         (unsigned)percpu_present_count());
    klog("[%s] %s %llu Hz timer", (g_bootinfo.boot_flags & YEE_BF_INTERRUPTS) ? "OK" : "FAIL",
         apic_mode_active() ? "LAPIC timer + IOAPIC" : "PIC + PIT",
         (unsigned long long)pit_hz());
    klog("[OK] PS/2 keyboard IRQ online (%s)",
         apic_mode_active() ? "IOAPIC GSI1" : "PIC IRQ1");
    klog("[%s] PS/2 mouse %s", mouse_is_enabled() ? "OK" : "--",
         mouse_is_enabled() ?
         (apic_mode_active() ? "IRQ12 online (IOAPIC GSI12 -> vector 34)" :
                               "IRQ12 online (PIC IRQ12 -> vector 44)") :
         "not detected");
    kprintf("YEEYEEOS_MOUSE detected=%d protocol=%s\n", mouse_is_enabled(),
            mouse_protocol_name());
    klog("[OK] PCI inventory: %d device(s)", pci_device_count());
    klog("[%s] ACPI RSDP at 0x%llx", (g_bootinfo.boot_flags & YEE_BF_RSDP) ? "OK" : "--",
         (unsigned long long)g_bootinfo.rsdp_addr);
    klog("[%s] ACPI MADT: %u CPU(s), %u IOAPIC(s); LAPIC 0x%llx",
         acpi_madt_ready() ? "OK" : "--", (unsigned)acpi_info()->enabled_cpus,
         (unsigned)acpi_info()->ioapic_count,
         (unsigned long long)acpi_info()->local_apic_base);
    if (g_bootinfo.cmdline[0] != '\0') {
        klog("[OK] Command line: %s", g_bootinfo.cmdline);
    }
    klog("Type 'help' and press Enter.");

    ui_ready();
    kprintf("YEEYEEOS_BOOT_OK version=%s codename=%s arch=x86-64 mode=%ux%u ticks=%llu\n",
            YEE_VERSION_STRING, "Down_South", (unsigned)g_bootinfo.fb_width,
            (unsigned)g_bootinfo.fb_height, (unsigned long long)pit_ticks());
    shell_run();
}
