/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Kernel panic and CPU exception reporting. */
#include "kernel.h"
#include "io.h"
#include "../../shared/yee_format.h"

static const char *const g_exception_names[32] = {
    "DIVIDE ERROR", "DEBUG", "NON-MASKABLE INTERRUPT", "BREAKPOINT",
    "OVERFLOW", "BOUND RANGE EXCEEDED", "INVALID OPCODE", "DEVICE NOT AVAILABLE",
    "DOUBLE FAULT", "COPROCESSOR SEGMENT OVERRUN", "INVALID TSS", "SEGMENT NOT PRESENT",
    "STACK-SEGMENT FAULT", "GENERAL PROTECTION FAULT", "PAGE FAULT", "RESERVED (15)",
    "X87 FLOATING-POINT", "ALIGNMENT CHECK", "MACHINE CHECK", "SIMD FLOATING-POINT",
    "VIRTUALIZATION", "CONTROL PROTECTION", "RESERVED (22)", "RESERVED (23)",
    "RESERVED (24)", "RESERVED (25)", "RESERVED (26)", "RESERVED (27)",
    "HYPERVISOR INJECTION", "VMM COMMUNICATION", "SECURITY", "RESERVED (31)"
};

void panic_exception(Registers *regs) {
    char l1[96];
    char l2[96];
    char l3[96];
    u32 vec = (u32)(regs->vector & 0xFFFFFFFFu);
    const char *name = (vec < 32u) ? g_exception_names[vec] : "UNKNOWN EXCEPTION";

    interrupts_disable();

    if (vec == 14u) {
        yee_format(l1, sizeof(l1), "CR2 0x%llx  ERROR 0x%llx",
                   (unsigned long long)read_cr2(), (unsigned long long)regs->error_code);
    } else {
        yee_format(l1, sizeof(l1), "ERROR CODE 0x%llx  CS 0x%llx",
                   (unsigned long long)regs->error_code, (unsigned long long)regs->cs);
    }
    yee_format(l2, sizeof(l2), "RIP 0x%llx  RFLAGS 0x%llx",
               (unsigned long long)regs->rip, (unsigned long long)regs->rflags);
    yee_format(l3, sizeof(l3), "RAX 0x%llx  RBX 0x%llx  RCX 0x%llx",
               (unsigned long long)regs->rax, (unsigned long long)regs->rbx,
               (unsigned long long)regs->rcx);

    kprintf("\n=== YEEYEEOS KERNEL PANIC ===\n");
    kprintf("YEEYEEOS_KERNEL_PANIC vector=%u name=%s rip=0x%llx error=0x%llx\n",
            (unsigned)vec, name, (unsigned long long)regs->rip,
            (unsigned long long)regs->error_code);
    kprintf("YEEYEEOS_KERNEL_PANIC_DETAIL %s\n", l1);
    kprintf("YEEYEEOS_KERNEL_PANIC_DETAIL %s\n", l2);
    kprintf("YEEYEEOS_KERNEL_PANIC_DETAIL %s\n", l3);

    ui_panic_screen("KERNEL PANIC", name, l1, l2, l3);
    for (;;) {
        cli();
        hlt();
    }
}

void panic(const char *reason) {
    char l1[96];
    interrupts_disable();
    yee_format(l1, sizeof(l1), "REASON: %s", reason);
    kprintf("\n=== YEEYEEOS KERNEL PANIC ===\n");
    kprintf("YEEYEEOS_KERNEL_PANIC vector=software name=%s\n", reason);
    kprintf("YEEYEEOS_KERNEL_PANIC_DETAIL %s\n", l1);
    ui_panic_screen("KERNEL PANIC", "SOFTWARE STOP", l1, "SYSTEM STATE DUMPED TO COM1", "");
    for (;;) {
        cli();
        hlt();
    }
}
