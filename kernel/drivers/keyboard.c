/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* PS/2 keyboard driver (IRQ1, scan code set 1, US layout). */
#include "kernel.h"
#include "io.h"

#define KBD_QUEUE_SIZE 128

static volatile char g_queue[KBD_QUEUE_SIZE];
static volatile unsigned g_head;
static volatile unsigned g_tail;
static int g_shift;
static int g_caps;
static int g_extended;

static const char g_map[128] = {
    [0x01] = 27, /* Escape */
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5',
    [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0',
    [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l',
    [0x27] = ';', [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x39] = ' '
};

static const char g_shift_map[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
    [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
    [0x0C] = '_', [0x0D] = '+', [0x1A] = '{', [0x1B] = '}', [0x27] = ':',
    [0x28] = '"', [0x29] = '~', [0x2B] = '|', [0x33] = '<', [0x34] = '>',
    [0x35] = '?'
};

/* Queue state and console-waiter wakeups share the scheduler lock, so a
 * character cannot arrive between an empty check and a task blocking. */
static void keyboard_push(char c) {
    unsigned next = (g_head + 1u) % KBD_QUEUE_SIZE;
    if (next == g_tail) return;
    g_queue[g_head] = c;
    g_head = next;
    sched_console_input_locked();
}

static void handle_scancode(u8 code) {
    int release;
    u8 key;
    char c;

    if (code == 0xE0u) {
        g_extended = 1;
        return;
    }
    if (g_extended) {
        g_extended = 0;
        if (code == 0x1Cu) { /* keypad Enter */
            keyboard_push('\n');
        }
        return;
    }
    release = (code & 0x80u) != 0u;
    key = (u8)(code & 0x7Fu);

    if (key == 0x2Au || key == 0x36u) {
        g_shift = release ? 0 : 1;
        return;
    }
    if (release) return;
    if (key == 0x3Au) {
        g_caps = !g_caps;
        return;
    }
    if (key == 0x1Du) { /* left Ctrl: not used by shell */ return; }

    c = g_map[key];
    if (g_shift) {
        char shifted = g_shift_map[key];
        if (shifted != 0) {
            c = shifted;
        }
    }
    if (c >= 'a' && c <= 'z') {
        if (g_shift ^ g_caps) {
            c = (char)(c - 'a' + 'A');
        }
    }
    if (c != 0) {
        keyboard_push(c);
    }
}

void keyboard_init(void) {
    int guard = 64;
    g_head = 0;
    g_tail = 0;
    g_shift = 0;
    g_caps = 0;
    g_extended = 0;
    while ((inb(0x64) & 0x01u) != 0u && guard-- > 0) {
        (void)inb(0x60);
    }
}

void keyboard_irq(void) {
    int guard = 32;
    u64 flags = sched_lock_irqsave();

    while ((inb(0x64) & 0x01u) != 0u && guard-- > 0) {
        u8 code = inb(0x60);
        handle_scancode(code);
    }
    sched_unlock_irqrestore(flags);
}

/* Caller holds the scheduler lock. */
int keyboard_has_input_locked(void) {
    return g_head != g_tail;
}

/* Caller holds the scheduler lock. */
int keyboard_getchar_locked(void) {
    char c;
    if (g_head == g_tail) return -1;
    c = g_queue[g_tail];
    g_tail = (g_tail + 1u) % KBD_QUEUE_SIZE;
    return (int)(unsigned char)c;
}

int keyboard_getchar(void) {
    u64 flags = sched_lock_irqsave();
    int c = keyboard_getchar_locked();
    sched_unlock_irqrestore(flags);
    return c;
}
