/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* COM1 16550-compatible serial output for kernel diagnostics. */
#include "kernel.h"
#include "io.h"
#include "../../shared/yee_format.h"

void serial_init(void) {
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}

void serial_putc(char c) {
    int guard = 100000;
    while ((inb(0x3F8 + 5) & 0x20u) == 0u && guard-- > 0) {
        __asm__ volatile("pause");
    }
    outb(0x3F8, (u8)c);
}

void serial_write(const char *s) {
    while (*s != '\0') serial_putc(*s++);
}

void kprintf(const char *fmt, ...) {
    char buf[768];
    va_list ap;
    va_start(ap, fmt);
    yee_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    serial_write(buf);
}
