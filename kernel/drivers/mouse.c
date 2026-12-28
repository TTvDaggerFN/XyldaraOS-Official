/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * PS/2 auxiliary-port mouse driver (IRQ12, standard 3-byte stream packets).
 * The 8042 controller is programmed with the keyboard port disabled while
 * probing: the configuration byte enables the aux interrupt and clock, and
 * the mouse is reset to defaults and set to stream mode. Each completed
 * packet becomes one relative MouseEvent with screen-oriented deltas and
 * buttons in PS/2 order: bit 0 left, bit 1 right, bit 2 middle.
 */
#include "kernel.h"
#include "io.h"

#define PS2_DATA_PORT   0x60
#define PS2_CMD_PORT    0x64
#define PS2_STAT_OBF    0x01u
#define PS2_STAT_IBF    0x02u
#define PS2_STAT_AUX    0x20u
#define PS2_DEV_ACK     0xFAu

#define MOUSE_QUEUE_SIZE 32
#define PS2_SPIN_LIMIT   200000

static Spinlock g_mouse_lock = SPINLOCK_INIT;
static MouseEvent g_queue[MOUSE_QUEUE_SIZE];
static volatile unsigned g_head;
static volatile unsigned g_tail;
static u8 g_packet[3];
static int g_packet_len;
static int g_enabled;
static volatile u64 g_irq_bytes;

static int ps2_wait_write(void) {
    int i;

    for (i = 0; i < PS2_SPIN_LIMIT; i++) {
        if ((inb(PS2_CMD_PORT) & PS2_STAT_IBF) == 0u) return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

static int ps2_wait_read(void) {
    int i;

    for (i = 0; i < PS2_SPIN_LIMIT; i++) {
        if ((inb(PS2_CMD_PORT) & PS2_STAT_OBF) != 0u) return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

static int ps2_write_command(u8 cmd) {
    if (ps2_wait_write() != 0) return -1;
    outb(PS2_CMD_PORT, cmd);
    return 0;
}

static int ps2_write_data(u8 data) {
    if (ps2_wait_write() != 0) return -1;
    outb(PS2_DATA_PORT, data);
    return 0;
}

static int ps2_read_data(u8 *out) {
    if (ps2_wait_read() != 0) return -1;
    *out = inb(PS2_DATA_PORT);
    return 0;
}

static void ps2_drain_output(void) {
    int guard = 64;

    while (guard-- > 0 && (inb(PS2_CMD_PORT) & PS2_STAT_OBF) != 0u) {
        (void)inb(PS2_DATA_PORT);
    }
}

static int mouse_send_command(u8 cmd) {
    u8 ack = 0u;

    if (ps2_write_command(0xD4u) != 0) return -1; /* next byte to aux port */
    if (ps2_write_data(cmd) != 0) return -1;
    if (ps2_read_data(&ack) != 0) return -1;
    return (ack == PS2_DEV_ACK) ? 0 : -1;
}

/* Caller holds g_mouse_lock. */
static void mouse_queue_locked(int dx, int dy, u8 buttons) {
    unsigned next = (g_head + 1u) % MOUSE_QUEUE_SIZE;

    if (next == g_tail) return;
    g_queue[g_head].dx = dx;
    g_queue[g_head].dy = dy;
    g_queue[g_head].buttons = buttons;
    g_head = next;
}

/* Standard 3-byte PS/2 packet. Byte 0 holds overflow bits, the 9-bit X/Y
 * sign bits, the sync bit (3), and buttons (bit 0 left, bit 1 right, bit 2
 * middle). Byte 1 is the X delta, byte 2 the Y delta; positive Y is up, so
 * the event delta is negated for screen coordinates. */
static void mouse_handle_byte_locked(u8 b) {
    u8 flags;
    int dx, dy;

    if (g_packet_len == 0) {
        if ((b & 0x08u) == 0u) return; /* resync */
        g_packet[0] = b;
        g_packet_len = 1;
        return;
    }
    g_packet[g_packet_len++] = b;
    if (g_packet_len < 3) return;
    g_packet_len = 0;

    flags = g_packet[0];
    if ((flags & 0xC0u) != 0u) return; /* X/Y overflow: drop the packet */
    dx = (int)g_packet[1];
    dy = (int)g_packet[2];
    if ((flags & 0x10u) != 0u) dx -= 256;
    if ((flags & 0x20u) != 0u) dy -= 256;
    mouse_queue_locked(dx, -dy, (u8)(flags & 0x07u));
}

int mouse_init(void) {
    u8 cfg = 0u;

    spinlock_init(&g_mouse_lock);
    g_head = 0u;
    g_tail = 0u;
    g_packet_len = 0;
    g_enabled = 0;
    g_irq_bytes = 0u;

    ps2_drain_output();
    if (ps2_write_command(0xADu) != 0) return -1; /* disable keyboard port */
    if (ps2_write_command(0xA7u) != 0) return -1; /* disable aux port */
    ps2_drain_output();

    if (ps2_write_command(0x20u) != 0 || ps2_read_data(&cfg) != 0) goto fail;
    cfg |= 0x02u;      /* enable IRQ12 */
    cfg &= (u8)~0x20u; /* enable aux clock */
    if (ps2_write_command(0x60u) != 0 || ps2_write_data(cfg) != 0) goto fail;
    if (ps2_write_command(0xA8u) != 0) goto fail; /* enable aux port */

    if (mouse_send_command(0xF6u) != 0) goto fail; /* set defaults */
    if (mouse_send_command(0xF4u) != 0) goto fail; /* enable data reporting */

    (void)ps2_write_command(0xAEu); /* re-enable keyboard port */
    ps2_drain_output();
    g_enabled = 1;
    return 0;

fail:
    (void)ps2_write_command(0xAEu);
    ps2_drain_output();
    g_enabled = 0;
    return -1;
}

void mouse_irq(void) {
    int guard = 64;
    u64 flags = spin_lock_irqsave(&g_mouse_lock);

    while (guard-- > 0) {
        u8 st = inb(PS2_CMD_PORT);
        if ((st & (PS2_STAT_OBF | PS2_STAT_AUX)) !=
            (PS2_STAT_OBF | PS2_STAT_AUX)) {
            break;
        }
        {
            u8 b = inb(PS2_DATA_PORT);
            g_irq_bytes++;
            if (g_enabled) mouse_handle_byte_locked(b);
        }
    }
    spin_unlock_irqrestore(&g_mouse_lock, flags);
}

int mouse_get_event(MouseEvent *out) {
    u64 flags;
    int ok = 0;

    if (out == (MouseEvent *)0) return 0;
    flags = spin_lock_irqsave(&g_mouse_lock);
    if (g_head != g_tail) {
        *out = g_queue[g_tail];
        g_tail = (g_tail + 1u) % MOUSE_QUEUE_SIZE;
        ok = 1;
    }
    spin_unlock_irqrestore(&g_mouse_lock, flags);
    return ok;
}

void mouse_flush_events(void) {
    u64 flags = spin_lock_irqsave(&g_mouse_lock);

    g_tail = g_head;
    g_packet_len = 0;
    spin_unlock_irqrestore(&g_mouse_lock, flags);
}

int mouse_is_enabled(void) {
    return g_enabled;
}
