/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * PS/2 auxiliary-port mouse driver (IRQ12). The 8042 controller is programmed
 * with the keyboard port disabled while probing: the configuration byte
 * enables the aux interrupt and clock, and the mouse is reset to defaults.
 * The driver then runs the IntelliMouse sample-rate sequences and reads the
 * device type: 4 selects IntelliMouse Explorer (4-byte packets with a wheel
 * and 4th/5th side buttons), 3 selects IntelliMouse (4-byte packets with a
 * wheel), and anything else falls back to standard 3-byte packets. Each
 * completed packet becomes one relative MouseEvent with screen-oriented
 * deltas, a wheel delta (positive = wheel up), and buttons: bit 0 left,
 * bit 1 right, bit 2 middle, bit 3 side (4th), bit 4 extra (5th).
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

#define MOUSE_TYPE_STANDARD 0
#define MOUSE_TYPE_IMPS     3 /* IntelliMouse: wheel */
#define MOUSE_TYPE_IMEX     4 /* IntelliMouse Explorer: wheel + 5 buttons */

static Spinlock g_mouse_lock = SPINLOCK_INIT;
static MouseEvent g_queue[MOUSE_QUEUE_SIZE];
static volatile unsigned g_head;
static volatile unsigned g_tail;
static u8 g_packet[4];
static int g_packet_len;
static int g_packet_size;
static int g_mouse_type;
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

/* Set sample rate (0xF3 <rate>): the command and the value each get an ACK,
 * and both bytes must be prefixed with 0xD4 to reach the aux port. */
static int mouse_set_rate(u8 rate) {
    u8 ack = 0u;

    if (mouse_send_command(0xF3u) != 0) return -1;
    if (ps2_write_command(0xD4u) != 0) return -1; /* value goes to aux port */
    if (ps2_write_data(rate) != 0) return -1;
    if (ps2_read_data(&ack) != 0) return -1;
    return (ack == PS2_DEV_ACK) ? 0 : -1;
}

/* Read the device type (0xF2): the command ACK is consumed by
 * mouse_send_command(); the next byte is the device ID. */
static int mouse_get_type(u8 *type) {
    if (mouse_send_command(0xF2u) != 0) return -1;
    if (ps2_read_data(type) != 0) return -1;
    return 0;
}

/* Caller holds g_mouse_lock. */
static void mouse_queue_locked(int dx, int dy, int wheel, u8 buttons) {
    unsigned next = (g_head + 1u) % MOUSE_QUEUE_SIZE;

    if (next == g_tail) return;
    g_queue[g_head].dx = dx;
    g_queue[g_head].dy = dy;
    g_queue[g_head].wheel = wheel;
    g_queue[g_head].buttons = buttons;
    g_head = next;
}

/* Standard packet header/bytes shared by 3-byte and 4-byte packets. Byte 0
 * holds overflow bits, the 9-bit X/Y sign bits, the sync bit (3), and the
 * left/right/middle buttons (bits 0-2). Byte 1 is the X delta, byte 2 the Y
 * delta; positive Y is up, so the event delta is negated for screen
 * coordinates. IntelliMouse packets add byte 3: for IMPS/2 it is a signed
 * 8-bit wheel delta; for IMEX the low nibble is a signed 4-bit wheel delta,
 * bit 4 is the 4th (side) button, and bit 5 is the 5th (extra) button. The
 * wheel sign is inverted so positive means wheel up (away from the user). */
static void mouse_handle_byte_locked(u8 b) {
    u8 flags;
    u8 buttons;
    int dx, dy, wheel = 0;

    if (g_packet_len == 0) {
        if ((b & 0x08u) == 0u) return; /* resync */
        g_packet[0] = b;
        g_packet_len = 1;
        return;
    }
    g_packet[g_packet_len++] = b;
    if (g_packet_len < g_packet_size) return;
    g_packet_len = 0;

    flags = g_packet[0];
    if ((flags & 0xC0u) != 0u) return; /* X/Y overflow: drop the packet */
    dx = (int)g_packet[1];
    dy = (int)g_packet[2];
    if ((flags & 0x10u) != 0u) dx -= 256;
    if ((flags & 0x20u) != 0u) dy -= 256;
    buttons = (u8)(flags & 0x07u);

    if (g_mouse_type == MOUSE_TYPE_IMEX) {
        u8 z = g_packet[3];
        int dz;

        if ((z & 0xC0u) == 0u) {
            dz = (int)(z & 0x0Fu);
            if ((dz & 0x08) != 0) dz -= 16;
            wheel = -dz;
            if ((z & 0x10u) != 0u) buttons |= MOUSE_BUTTON_SIDE;
            if ((z & 0x20u) != 0u) buttons |= MOUSE_BUTTON_EXTRA;
        } else if ((z & 0x80u) != 0u && (z & 0x40u) == 0u) {
            /* IntelliMouse Explorer 4.0 vertical wheel: 6-bit signed value. */
            dz = (int)(z & 0x3Fu);
            if ((dz & 0x20) != 0) dz -= 64;
            wheel = -dz;
        }
        /* 0x40-only bytes are horizontal scroll on tilt-wheel mice: ignored. */
    } else if (g_mouse_type == MOUSE_TYPE_IMPS) {
        int dz = (int)g_packet[3];
        if ((dz & 0x80) != 0) dz -= 256;
        wheel = -dz;
    }
    mouse_queue_locked(dx, -dy, wheel, buttons);
}

int mouse_init(void) {
    u8 cfg = 0u;
    u8 type = 0u;

    spinlock_init(&g_mouse_lock);
    g_head = 0u;
    g_tail = 0u;
    g_packet_len = 0;
    g_packet_size = 3;
    g_mouse_type = MOUSE_TYPE_STANDARD;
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

    /* IntelliMouse Explorer magic knock: sample rates 200, 200, 80. */
    if (mouse_set_rate(200u) == 0 && mouse_set_rate(200u) == 0 &&
        mouse_set_rate(80u) == 0 && mouse_get_type(&type) == 0 &&
        type == MOUSE_TYPE_IMEX) {
        g_mouse_type = MOUSE_TYPE_IMEX;
    } else if (mouse_set_rate(200u) == 0 && mouse_set_rate(100u) == 0 &&
               mouse_set_rate(80u) == 0 && mouse_get_type(&type) == 0 &&
               type == MOUSE_TYPE_IMPS) {
        g_mouse_type = MOUSE_TYPE_IMPS;
    }
    if (g_mouse_type != MOUSE_TYPE_STANDARD) g_packet_size = 4;
    (void)mouse_set_rate(100u); /* restore the default report rate */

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

const char *mouse_protocol_name(void) {
    if (g_mouse_type == MOUSE_TYPE_IMEX) return "imex";
    if (g_mouse_type == MOUSE_TYPE_IMPS) return "imps";
    return "standard";
}
