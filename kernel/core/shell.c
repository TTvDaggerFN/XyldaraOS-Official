/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* YeeYeeOS phase-1 kernel diagnostic shell (interactive, serial mirrored). */
#include "kernel.h"
#include "io.h"
#include "../../shared/yee_format.h"

#define SHELL_INPUT_MAX 118

static void cmd_help(void) {
    klog("COMMANDS:");
    klog("  help    - show this command list");
    klog("  about   - system identity and version");
    klog("  status  - boot flags and subsystem status");
    klog("  mem     - physical memory diagnostics");
    klog("  heap    - kernel heap diagnostics");
    klog("  cpu     - CPU vendor, brand and long mode");
    klog("  apic    - show ACPI MADT, LAPIC timer and IOAPIC status");
    klog("  percpu  - show per-CPU state (slots, IRQ/timer counts, TSS/IST1)");
    klog("  hw      - hardware inventory (CPU, RAM, framebuffer, PCI)");
    klog("  fb      - framebuffer information");
    klog("  ticks   - timer ticks and approximated uptime");
    klog("  clear   - clear the kernel console log");
    klog("  echo    - print text (echo <text>)");
    klog("  reboot  - request a platform reset");
    klog("  halt    - stop the CPU");
    klog("  user    - run ring-3 scheduler demo");
    klog("  sched   - show scheduler tasks, priorities and per-CPU stats");
    klog("  hardening - show kernel W^X and stack guard status");
    klog("  stress  - run sustained cross-CPU lock, allocator, and TLB stress (QA)");
    klog("  ktasks  - run kernel task AP dispatch QA (kworker on APs)");
    klog("  callipi - run synchronous cross-CPU call-function IPI QA");
    klog("  desktop - open software compositor/window-manager preview (0.4.0; desktop [accel=off|burst|linear])");
    klog("  fault   - inject a kernel fault (QA: fault <stack|ist|kstack|text|rodata|nx|canary>)");
    klog("  panic   - trigger UD2 diagnostic (QA only)");
}

static void cmd_about(void) {
    klog("YeeYeeOS 0.3.0 Developer Preview");
    klog("Codename: Down South");
    klog("Architecture: x86-64, UEFI, original YeeYee kernel");
    klog("Kernel: modular monolithic, ring-3 processes and timer scheduler");
    klog("Built different. Built independent. Built to last.");
}

static void cmd_status(void) {
    u32 f = g_bootinfo.boot_flags;
    klog("BOOT FLAGS: 0x%x", (unsigned)f);
    klog("  framebuffer=%s config=%s kernel=%s",
         (f & YEE_BF_FRAMEBUFFER) ? "yes" : "no",
         (f & YEE_BF_CONFIG) ? "yes" : "no",
         (f & YEE_BF_KERNEL) ? "yes" : "no");
    klog("  memmap=%s rsdp=%s exited_bs=%s",
         (f & YEE_BF_MEMMAP) ? "yes" : "no",
         (f & YEE_BF_RSDP) ? "yes" : "no",
         (f & YEE_BF_EXITED_BS) ? "yes" : "no");
    klog("  pmm_test=%s heap_test=%s interrupts=%s",
         (f & YEE_BF_PMM_TEST) ? "pass" : "fail",
         (f & YEE_BF_HEAP_TEST) ? "pass" : "fail",
         (f & YEE_BF_INTERRUPTS) ? "active" : "inactive");
    klog("  heap_used=%llu bytes in %llu blocks",
         (unsigned long long)kheap_used(), (unsigned long long)kheap_alloc_count());
    klog("  ticks=%llu at %llu Hz",
         (unsigned long long)pit_ticks(), (unsigned long long)pit_hz());
    klog("  interrupts: mode=%s timer=%s",
         apic_mode_active() ? "apic" : "pic", apic_timer_source());
    klog("  cpu: %u online of %u per-CPU slot(s)",
         (unsigned)percpu_online_count(), (unsigned)percpu_present_count());
}

static void cmd_mem(void) {
    u64 usable = pmm_usable_bytes();
    u64 tracked = pmm_tracked_pages();
    u64 free_pages = pmm_free_pages_count();
    klog("MEMORY DIAGNOSTICS");
    klog("tracked low-4GiB RAM: %llu MB (%llu pages)",
         (unsigned long long)(usable >> 20), (unsigned long long)tracked);
    klog("free pages: %llu (%llu MB); used pages: %llu",
         (unsigned long long)free_pages, (unsigned long long)((free_pages << 12) >> 20),
         (unsigned long long)(tracked - free_pages));
    klog("kernel image: 0x%llx + 0x%llx",
         (unsigned long long)g_bootinfo.kernel_phys_base,
         (unsigned long long)g_bootinfo.kernel_size);
    klog("framebuffer: 0x%llx + 0x%llx",
         (unsigned long long)g_bootinfo.fb_base, (unsigned long long)g_bootinfo.fb_size);
    klog("uefi map: %u entries, stride %llu bytes",
         (unsigned)g_bootinfo.memmap_entry_count,
         (unsigned long long)g_bootinfo.memmap_desc_size);
    klog("cr3: 0x%llx; identity map: 4 GiB",
         (unsigned long long)vmm_cr3());
}

static void cmd_heap(void) {
    klog("KERNEL HEAP");
    klog("capacity: %llu KB", (unsigned long long)(kheap_capacity() >> 10));
    klog("used: %llu KB in %llu blocks",
         (unsigned long long)(kheap_used() >> 10), (unsigned long long)kheap_alloc_count());
}

static void cmd_cpu(void) {
    klog("CPU INFORMATION");
    klog("vendor: %s", cpu_vendor());
    klog("brand: %s", cpu_brand());
    klog("long mode: %s", cpu_has_long_mode() ? "yes" : "no");
    klog("FPU state: %s", cpu_xsave_active() ? "XSAVE+AVX (x87/SSE/YMM)" :
         (cpu_fpu_active() ? "FXSAVE (x87/SSE)" : "inactive"));
    klog("AVX: %s", cpu_avx_active() ? "active" : (cpu_has_avx() ? "supported, off" : "not supported"));
    klog("SMEP: %s", cpu_smep_active() ? "active" : (cpu_has_smep() ? "supported, off" : "not supported"));
    klog("SMAP: %s", cpu_smap_active() ? "active" : (cpu_has_smap() ? "supported, off" : "not supported"));
    klog("SMP: %u online of %u CPU(s), per-CPU slots with GS state",
         (unsigned)percpu_online_count(), (unsigned)percpu_present_count());
}

static void cmd_hw(void) {
    hw_print_report();
    hw_emit_serial_inventory();
}

static void cmd_fb(void) {
    klog("FRAMEBUFFER");
    klog("base=0x%llx size=0x%llx", (unsigned long long)g_bootinfo.fb_base,
         (unsigned long long)g_bootinfo.fb_size);
    klog("mode=%ux%u pitch=%u bpp=%u format=%u",
         (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height,
         (unsigned)g_bootinfo.fb_pitch, (unsigned)g_bootinfo.fb_bpp,
         (unsigned)g_bootinfo.fb_format);
}

static void cmd_ticks(void) {
    u64 ticks = pit_ticks();
    u64 hz = pit_hz() != 0u ? pit_hz() : 100u;
    klog("ticks=%llu hz=%llu uptime=%llu.%llu s",
         (unsigned long long)ticks, (unsigned long long)hz,
         (unsigned long long)(ticks / hz),
         (unsigned long long)((ticks * 10ULL / hz) % 10ULL));
}

extern u8 yee_user_app_start[];
extern u8 yee_user_app_end[];

static void cmd_user(void) {
    u64 image_size = (u64)(uintptr_t)yee_user_app_end - (u64)(uintptr_t)yee_user_app_start;
    int p1, p2, p3, p4, p5, p6;

    /* Keep APs from picking the first process until all six PIDs exist, so
     * the demo's role-by-PID mapping stays deterministic on every CPU. */
    sched_begin_user_batch();
    p1 = sched_spawn_user("user-a", yee_user_app_start, image_size);
    p2 = sched_spawn_user("user-b", yee_user_app_start, image_size);
    p3 = sched_spawn_user("user-fault", yee_user_app_start, image_size);
    p4 = sched_spawn_user("user-nx", yee_user_app_start, image_size);
    p5 = sched_spawn_user("user-read", yee_user_app_start, image_size);
    p6 = sched_spawn_user("user-life", yee_user_app_start, image_size);
    sched_end_user_batch();
    if (p1 < 0 || p2 < 0 || p3 < 0 || p4 < 0 || p5 < 0 || p6 < 0) {
        klog("USER DEMO: spawn failed (%d,%d,%d,%d,%d,%d)", p1, p2, p3, p4, p5, p6);
        return;
    }
    kprintf("YEEYEEOS_PROC_DEMO_START image=%llu bytes pids=%d,%d,%d,%d,%d,%d\n",
            (unsigned long long)image_size, p1, p2, p3, p4, p5, p6);
    klog("USER DEMO: 6 ring-3 processes running");
    sched_wait_users();
    sched_reap_zombies();
    klog("USER DEMO: done spawned=%llu exited=%llu faults=%llu",
         (unsigned long long)sched_spawned_total(),
         (unsigned long long)sched_exited_total(),
         (unsigned long long)sched_fault_total());
    kprintf("YEEYEEOS_PROC_DONE spawned=%llu exited=%llu faults=%llu free_pages=%llu\n",
            (unsigned long long)sched_spawned_total(),
            (unsigned long long)sched_exited_total(),
            (unsigned long long)sched_fault_total(),
            (unsigned long long)pmm_free_pages_count());
}

static void cmd_desktop(const char *arg) {
    int ok;

    klog("DESKTOP PREVIEW: mouse, wheel lists, side history, accel curves, TAB focus, WASD move, ESC exit");
    klog("  accel curves: desktop accel=off|burst|linear (default burst); C cycles inside the preview");
    ok = desktop_run_preview(arg);
    ui_ready();
    klog("DESKTOP: %s", ok ? "PASS" : "FAIL");
}

static void execute_command(char *line) {
    char *cmd = line;
    char *arg;
    char *p;

    while (*cmd == ' ' || *cmd == '\t') cmd++;
    if (*cmd == '\0') return;
    arg = cmd;
    while (*arg != '\0' && *arg != ' ' && *arg != '\t') arg++;
    while (*arg == ' ' || *arg == '\t') *arg++ = '\0';
    while (*arg == ' ' || *arg == '\t') arg++;
    /* Trim trailing spaces. */
    p = cmd + strlen(cmd);
    while (p > cmd && (p[-1] == ' ' || p[-1] == '\t')) *--p = '\0';
    p = arg + strlen(arg);
    while (p > arg && (p[-1] == ' ' || p[-1] == '\t')) *--p = '\0';

    if (strcmp(cmd, "help") == 0) {
        cmd_help();
    } else if (strcmp(cmd, "about") == 0) {
        cmd_about();
    } else if (strcmp(cmd, "status") == 0) {
        cmd_status();
    } else if (strcmp(cmd, "mem") == 0) {
        cmd_mem();
    } else if (strcmp(cmd, "heap") == 0) {
        cmd_heap();
    } else if (strcmp(cmd, "cpu") == 0) {
        cmd_cpu();
    } else if (strcmp(cmd, "apic") == 0) {
        apic_print_status();
    } else if (strcmp(cmd, "percpu") == 0) {
        percpu_print_status();
    } else if (strcmp(cmd, "hw") == 0) {
        cmd_hw();
    } else if (strcmp(cmd, "fb") == 0) {
        cmd_fb();
    } else if (strcmp(cmd, "ticks") == 0) {
        cmd_ticks();
    } else if (strcmp(cmd, "clear") == 0) {
        log_clear();
    } else if (strcmp(cmd, "echo") == 0) {
        klog("%s", arg);
    } else if (strcmp(cmd, "reboot") == 0) {
        klog("Platform reset requested.");
        kprintf("YEEYEEOS_REBOOT\n");
        outb(0xCF9, 0x02);
        outb(0xCF9, 0x06);
        for (;;) {
            cli();
            hlt();
        }
    } else if (strcmp(cmd, "halt") == 0) {
        klog("System halted. Power cycle to continue.");
        kprintf("YEEYEEOS_HALTED\n");
        ui_redraw_console();
        for (;;) {
            cli();
            hlt();
        }
    } else if (strcmp(cmd, "user") == 0) {
        cmd_user();
    } else if (strcmp(cmd, "sched") == 0) {
        sched_print_tasks();
    } else if (strcmp(cmd, "hardening") == 0) {
        hardening_print();
    } else if (strcmp(cmd, "stress") == 0) {
        klog("SMP STRESS: %s", smp_stress_test() ? "PASS" : "FAIL");
    } else if (strcmp(cmd, "ktasks") == 0) {
        klog("AP KTASK: %s", sched_ap_kernel_test() ? "PASS" : "FAIL");
    } else if (strcmp(cmd, "callipi") == 0) {
        klog("SMP CALLIPI: %s", smp_call_ipi_test() ? "PASS" : "FAIL");
    } else if (strcmp(cmd, "desktop") == 0) {
        cmd_desktop(arg);
    } else if (strcmp(cmd, "fault") == 0) {
        hardening_fault(arg);
    } else if (strcmp(cmd, "panic") == 0) {
        klog("QA diagnostic: executing UD2 (exception #6) now.");
        __asm__ volatile("ud2");
        __builtin_unreachable();
    } else {
        klog("Unknown command: %s", cmd);
        klog("Type 'help' for the command list.");
    }
}

void shell_run(void) {
    char input[SHELL_INPUT_MAX + 1];
    int len = 0;

    input[0] = '\0';
    ui_set_input(input, 1);

    for (;;) {
        int c = keyboard_getchar();
        if (c < 0) {
            ui_update_clock();
            sched_shell_idle();
            continue;
        }
        if (c == '\n') {
            input[len] = '\0';
            klog("yee> %s", input);
            execute_command(input);
            len = 0;
            input[0] = '\0';
            ui_redraw_console();
            ui_set_input(input, 1);
        } else if (c == '\b') {
            if (len > 0) {
                input[--len] = '\0';
                ui_set_input(input, 1);
            }
        } else if (c >= 32 && c < 127 && len < SHELL_INPUT_MAX) {
            input[len++] = (char)c;
            input[len] = '\0';
            ui_set_input(input, 1);
        }
    }
}
