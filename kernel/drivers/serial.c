/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* COM1 16550-compatible serial output for kernel diagnostics. A spinlock
 * serializes whole lines from the bootstrap CPU and from APs running ring-3
 * tasks, so syscall output and kernel log lines do not interleave. */
#include "kernel.h"
#include "io.h"
#include "../../shared/yee_format.h"

static Spinlock g_serial_lock = SPINLOCK_INIT;

void serial_init(void) {
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}

static void serial_putc_raw(char c) {
    int guard = 100000;
    while ((inb(0x3F8 + 5) & 0x20u) == 0u && guard-- > 0) {
        __asm__ volatile("pause");
    }
    outb(0x3F8, (u8)c);
}

void serial_putc(char c) {
    u64 flags = spin_lock_irqsave(&g_serial_lock);
    serial_putc_raw(c);
    spin_unlock_irqrestore(&g_serial_lock, flags);
}

void serial_write_buf(const u8 *buf, u64 len) {
    u64 i;
    u64 flags;

    if (buf == (const u8 *)0) return;
    flags = spin_lock_irqsave(&g_serial_lock);
    for (i = 0; i < len; i++) {
        serial_putc_raw((char)buf[i]);
    }
    spin_unlock_irqrestore(&g_serial_lock, flags);
}

void serial_write(const char *s) {
    u64 flags;

    if (s == (const char *)0) return;
    flags = spin_lock_irqsave(&g_serial_lock);
    while (*s != '\0') serial_putc_raw(*s++);
    spin_unlock_irqrestore(&g_serial_lock, flags);
}

void kprintf(const char *fmt, ...) {
    char buf[768];
    va_list ap;
    va_start(ap, fmt);
    yee_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    serial_write_buf((const u8 *)buf, (u64)strlen(buf));
}
