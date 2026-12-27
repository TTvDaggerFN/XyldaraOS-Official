/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Kernel W^X, stack guard status, and QA fault-injection commands (0.3.0). */
#include "kernel.h"
#include "io.h"

extern u8 __text_start[], __text_end[];
extern u8 __rodata_start[], __rodata_end[];
extern u8 __data_start[], __data_end[];
extern u8 __bss_region_start[], __bss_end[];

/* Kernel BSS buffer used by the NX execution fault probe. */
static u8 g_nx_probe[16] __attribute__((aligned(16)));
static volatile u8 g_canary_probe_sink;

static int guard_is_unmapped(u64 va) {
    return !vmm_identity_mapped(va);
}

static int text_is_rx(void) {
    u64 f = vmm_identity_flags((u64)(uintptr_t)__text_start);
    return (f & YEE_PTE_PRESENT) != 0u && (f & YEE_PTE_WRITE) == 0u &&
           (f & YEE_PTE_NX) == 0u;
}

static int rodata_is_readonly_nx(void) {
    u64 f = vmm_identity_flags((u64)(uintptr_t)__rodata_start);
    if ((f & YEE_PTE_PRESENT) == 0u || (f & YEE_PTE_WRITE) != 0u) return 0;
    return !cpu_nx_active() || (f & YEE_PTE_NX) != 0u;
}

static int data_is_rw_nx(void) {
    u64 f = vmm_identity_flags((u64)(uintptr_t)__data_start);
    if ((f & YEE_PTE_PRESENT) == 0u || (f & YEE_PTE_WRITE) == 0u) return 0;
    return !cpu_nx_active() || (f & YEE_PTE_NX) != 0u;
}

void hardening_init(void) {
    if (vmm_harden_kernel_image() != 0) panic("kernel W^X mapping failed");
    if (vmm_guard_page((u64)(uintptr_t)kernel_stack_guard) != 0) {
        panic("shell stack guard setup failed");
    }
    if (vmm_guard_page(gdt_ist_guard_va()) != 0) {
        panic("IST stack guard setup failed");
    }
    kprintf("[KERNEL] Kernel W^X active: text=RX rodata=R-NX data=RW-NX; shell + IST stack guards unmapped\n");
}

int hardening_self_test(void) {
    int ok = 1;

    if (!guard_is_unmapped((u64)(uintptr_t)kernel_stack_guard)) ok = 0;
    if (!guard_is_unmapped(gdt_ist_guard_va())) ok = 0;
    if (!vmm_identity_mapped((u64)(uintptr_t)&kernel_stack_bottom[0])) ok = 0;
    if (!text_is_rx() || !rodata_is_readonly_nx() || !data_is_rw_nx()) ok = 0;
    if (!sched_kstack_guards_self_test()) ok = 0;
    if (!gdt_ap_ist_guards_ok()) ok = 0;
    return ok;
}

void hardening_print(void) {
    int shell_unmapped = guard_is_unmapped((u64)(uintptr_t)kernel_stack_guard);
    int ist_unmapped = guard_is_unmapped(gdt_ist_guard_va());
    int sched_guards = sched_kstack_guards_self_test();
    int ap_ist_guards = gdt_ap_ist_guards_ok();
    int wx_ok = text_is_rx() && rodata_is_readonly_nx() && data_is_rw_nx();
    int ok = shell_unmapped && ist_unmapped && sched_guards && ap_ist_guards && wx_ok;

    klog("KERNEL HARDENING");
    klog("  W^X: text=%s rodata=%s data=%s nx=%s",
         text_is_rx() ? "RX" : "BAD",
         rodata_is_readonly_nx() ? "R-NX" : "BAD",
         data_is_rw_nx() ? "RW-NX" : "BAD",
         cpu_nx_active() ? "active" : "off");
    klog("  shell stack guard: %s", shell_unmapped ? "unmapped" : "MAPPED");
    klog("  IST1 stack guard: %s", ist_unmapped ? "unmapped" : "MAPPED");
    klog("  idle/kworker/user kernel-stack guards: %s",
         sched_guards ? "unmapped" : "BAD");
    klog("  AP IST1 stack guards: %s",
         ap_ist_guards ? "unmapped" : "BAD");
    kprintf("YEEYEEOS_HARDENING wx text=%s rodata=%s data=%s nx=%s\n",
            text_is_rx() ? "RX" : "BAD",
            rodata_is_readonly_nx() ? "R-NX" : "BAD",
            data_is_rw_nx() ? "RW-NX" : "BAD",
            cpu_nx_active() ? "active" : "off");
    kprintf("YEEYEEOS_HARDENING stack_guards shell=%s ist=%s idle_kworker_user=%s ap_ist1=%s\n",
            shell_unmapped ? "unmapped" : "mapped",
            ist_unmapped ? "unmapped" : "mapped",
            sched_guards ? "unmapped" : "bad",
            ap_ist_guards ? "unmapped" : "bad");
    kprintf("YEEYEEOS_HARDENING_DONE result=%s\n", ok ? "PASS" : "FAIL");
}

static void fault_write_guard(const char *name, u64 addr) {
    kprintf("YEEYEEOS_FAULT_INJECT case=%s addr=0x%llx\n", name,
            (unsigned long long)addr);
    *(volatile u8 *)(uintptr_t)addr = 0x5A;
    kprintf("YEEYEEOS_FAULT_INJECT_RESULT case=%s survived=1\n", name);
}

static void fault_nx_data(void) {
    typedef void (*probe_fn)(void);
    probe_fn fn;

    g_nx_probe[0] = 0xC3; /* ret: valid code bytes on a non-executable page */
    kprintf("YEEYEEOS_FAULT_INJECT case=nx_data addr=0x%llx\n",
            (unsigned long long)(uintptr_t)&g_nx_probe[0]);
    __asm__ volatile("" ::: "memory");
    fn = (probe_fn)(uintptr_t)&g_nx_probe[0];
    fn();
    kprintf("YEEYEEOS_FAULT_INJECT_RESULT case=nx_data survived=1\n");
}

/* Real local-buffer overflow: -fstack-protector-strong places the canary
 * immediately above buf; 32 bytes overwrite it and trigger __stack_chk_fail
 * before the function can return. */
__attribute__((noinline))
static void canary_overflow_probe(u64 bytes) {
    volatile u8 buf[16];
    u64 i;

    /* Keep the count opaque so the optimizer cannot fold the overflow into
     * undefined behavior and remove the loop. */
    __asm__ volatile("" : "+r"(bytes));
    for (i = 0; i < bytes; i++) {
        buf[i] = (u8)(0xA5u ^ (u8)i);
    }
    g_canary_probe_sink = buf[0];
}

static void fault_canary(void) {
    kprintf("YEEYEEOS_FAULT_INJECT case=canary\n");
    canary_overflow_probe(32u);
    kprintf("YEEYEEOS_FAULT_INJECT_RESULT case=canary survived=1\n");
}

void hardening_fault(const char *name) {
    if (name == (const char *)0 || name[0] == '\0') {
        klog("Usage: fault <stack|ist|kstack|text|rodata|nx|canary>");
        return;
    }
    if (strcmp(name, "stack") == 0) {
        fault_write_guard("stack_guard", (u64)(uintptr_t)kernel_stack_guard);
    } else if (strcmp(name, "ist") == 0) {
        fault_write_guard("ist_guard", gdt_ist_guard_va());
    } else if (strcmp(name, "kstack") == 0) {
        sched_fault_inject_kstack_guard();
    } else if (strcmp(name, "text") == 0) {
        fault_write_guard("text_write", (u64)(uintptr_t)__text_start);
    } else if (strcmp(name, "rodata") == 0) {
        fault_write_guard("rodata_write", (u64)(uintptr_t)__rodata_start);
    } else if (strcmp(name, "nx") == 0) {
        fault_nx_data();
    } else if (strcmp(name, "canary") == 0) {
        fault_canary();
    } else {
        klog("Unknown fault case: %s", name);
    }
}
