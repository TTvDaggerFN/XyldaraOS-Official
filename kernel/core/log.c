/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Kernel log ring displayed by the UI and mirrored to COM1. The log lock
 * protects the ring; it is taken before the serial lock (log -> serial). */
#include "kernel.h"
#include "../../shared/yee_format.h"

#define LOG_CAPACITY 96
#define LOG_LINE_MAX 140

static char g_lines[LOG_CAPACITY][LOG_LINE_MAX];
static int g_start;
static int g_count;
static Spinlock g_log_lock = SPINLOCK_INIT;

void klog(const char *fmt, ...) {
    char buf[LOG_LINE_MAX];
    va_list ap;
    int len;
    int slot;
    u64 flags;

    va_start(ap, fmt);
    yee_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    len = (int)yee_strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
    flags = spin_lock_irqsave(&g_log_lock);
    if (g_count < LOG_CAPACITY) {
        slot = (g_start + g_count) % LOG_CAPACITY;
        g_count++;
    } else {
        slot = g_start;
        g_start = (g_start + 1) % LOG_CAPACITY;
    }
    strncpy(g_lines[slot], buf, LOG_LINE_MAX - 1u);
    g_lines[slot][LOG_LINE_MAX - 1] = '\0';
    kprintf("%s\n", g_lines[slot]);
    spin_unlock_irqrestore(&g_log_lock, flags);
}

int log_count(void) {
    u64 flags = spin_lock_irqsave(&g_log_lock);
    int count = g_count;
    spin_unlock_irqrestore(&g_log_lock, flags);
    return count;
}

const char *log_line_at(int index) {
    if (index < 0) return "";
    /* The returned pointer stays valid: entries are only overwritten by later
     * klog calls, which the console redraw path serializes. */
    if (index >= g_count) return "";
    return g_lines[(g_start + index) % LOG_CAPACITY];
}

void log_clear(void) {
    u64 flags = spin_lock_irqsave(&g_log_lock);
    g_start = 0;
    g_count = 0;
    spin_unlock_irqrestore(&g_log_lock, flags);
}
