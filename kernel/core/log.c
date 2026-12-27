/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Kernel log ring displayed by the UI and mirrored to COM1. */
#include "kernel.h"
#include "../../shared/yee_format.h"

#define LOG_CAPACITY 96
#define LOG_LINE_MAX 140

static char g_lines[LOG_CAPACITY][LOG_LINE_MAX];
static int g_start;
static int g_count;

void klog(const char *fmt, ...) {
    char buf[LOG_LINE_MAX];
    va_list ap;
    int len;
    int slot;

    va_start(ap, fmt);
    yee_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    len = (int)yee_strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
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
}

int log_count(void) {
    return g_count;
}

const char *log_line_at(int index) {
    if (index < 0 || index >= g_count) return "";
    return g_lines[(g_start + index) % LOG_CAPACITY];
}

void log_clear(void) {
    g_start = 0;
    g_count = 0;
}
