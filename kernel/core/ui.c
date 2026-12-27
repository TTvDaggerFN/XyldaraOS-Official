/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS phase-1 kernel console UI. It uses the framebuffer directly and
 * follows the matte black / charcoal / electric green / metallic gold palette.
 * This is a kernel console, not YeeYee Desktop; the desktop is phase 4 work.
 */
#include "kernel.h"
#include "../../shared/yeedraw.h"
#include "../../shared/yee_format.h"

typedef struct {
    int w, h;
    int margin;
    int top_h;
    int content_y;
    int content_bottom;
    int left_x, left_y, left_w, left_h;
    int right_x, right_y, right_w, right_h;
    int log_top, log_bottom, log_x, log_w;
    int prompt_y, prompt_h;
    int left_scale;
    int stats_y;
    int clock_y;
} UiLayout;

typedef struct {
    const char *ptr;
    int len;
    u32 color;
} WrapSeg;

static YeeScreen *g_s;
static UiLayout g_l;
static char g_input[128];
static int g_input_cursor = 1;
static u64 g_clock_deci = (u64)-1;

static uint32_t ui_rgb(u32 packed) {
    return packed;
}

static void layout_compute(void) {
    UiLayout *l = &g_l;
    int gap = 18;
    l->w = (int)g_bootinfo.fb_width;
    l->h = (int)g_bootinfo.fb_height;
    l->margin = 24;
    l->top_h = 56;
    l->content_y = 80;
    l->content_bottom = l->h - 52;
    l->left_x = l->margin;
    l->left_y = l->content_y;
    l->left_h = l->content_bottom - l->content_y;
    l->left_w = (l->w * 38) / 100;
    if (l->left_w < 290) l->left_w = 290;
    if (l->left_w > 430) l->left_w = 430;
    l->right_x = l->left_x + l->left_w + gap;
    l->right_y = l->content_y;
    l->right_w = l->w - l->margin - l->right_x;
    l->right_h = l->left_h;
    l->log_x = l->right_x + 20;
    l->log_w = l->right_w - 40;
    l->log_top = l->right_y + 52;
    l->prompt_h = 34;
    l->prompt_y = l->right_y + l->right_h - 12 - l->prompt_h;
    l->log_bottom = l->prompt_y - 12;
    l->left_scale = (l->w >= 960) ? 2 : 1;
    l->stats_y = l->left_y + 58 + 8 * ((l->left_scale == 2) ? 26 : 20) + 18;
    l->clock_y = l->left_y + l->left_h - 22;
}

static void copy_clipped(char *dst, unsigned long cap, const char *src) {
    unsigned long i = 0;
    if (cap == 0u) return;
    while (src[i] != '\0' && i + 1u < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void draw_background_and_frame(void) {
    YeeScreen *s = g_s;
    UiLayout *l = &g_l;
    int y;

    yee_fill_rect(s, 0, 0, l->w, l->h, YEE_C_BLACK);
    yee_fill_rect(s, 0, 0, l->w, l->top_h, YEE_C_CHARCOAL);
    yee_fill_rect(s, 0, l->top_h, l->w, 3, YEE_C_GREEN);

    yee_emblem(s, 30, 28, 16, YEE_C_CHARCOAL);
    yee_text(s, 56, 20, "YEEYEEOS", YEE_C_WHITE, 2);
    yee_text_right(s, l->w - 24, 20, "DOWN SOUTH // 0.3.0 DEVELOPER PREVIEW", YEE_C_MUTED, 2);

    /* Left status panel. */
    yee_fill_rect(s, l->left_x, l->left_y, l->left_w, l->left_h, YEE_C_PANEL);
    yee_rect(s, l->left_x, l->left_y, l->left_w, l->left_h, YEE_C_LINE);
    yee_fill_rect(s, l->left_x, l->left_y, l->left_w, 3, YEE_C_GREEN);
    yee_text(s, l->left_x + 20, l->left_y + 16, "SYSTEM STATUS", YEE_C_WHITE, l->left_scale);

    /* Right console panel. */
    yee_fill_rect(s, l->right_x, l->right_y, l->right_w, l->right_h, YEE_C_PANEL);
    yee_rect(s, l->right_x, l->right_y, l->right_w, l->right_h, YEE_C_LINE);
    yee_fill_rect(s, l->right_x, l->right_y, l->right_w, 3, YEE_C_GOLD);
    yee_text(s, l->right_x + 20, l->right_y + 16, "KERNEL CONSOLE", YEE_C_WHITE, 2);
    yee_text_right(s, l->right_x + l->right_w - 20, l->right_y + 22, "LIVE SERIAL MIRROR",
                   YEE_C_DIM, 1);
    yee_fill_rect(s, l->right_x + 16, l->right_y + 42, l->right_w - 32, 1, YEE_C_LINE);

    /* Bottom bar. */
    y = l->h - 40;
    yee_fill_rect(s, 0, y, l->w, 1, YEE_C_LINE);
    yee_text(s, l->margin, y + 14, "YEEYEEOS 0.3.0 // DOWN SOUTH // X86-64", YEE_C_DIM, 1);
    yee_text_right(s, l->w - l->margin, y + 14,
                   "BUILT DIFFERENT. BUILT INDEPENDENT. BUILT TO LAST.", YEE_C_DIM, 1);
}

static void draw_left_panel(void) {
    YeeScreen *s = g_s;
    UiLayout *l = &g_l;
    static const char *labels[8] = {
        "FRAMEBUFFER", "KERNEL ENTRY", "GDT + IDT", "PHYSICAL MEM",
        "PMM TEST", "KERNEL HEAP", "LAPIC + IOAPIC", "ACPI MADT"
    };
    char values[8][20];
    int scale = l->left_scale;
    int row_h = (scale == 2) ? 26 : 20;
    int row_y = l->left_y + 58;
    int i;
    char line[80];
    char cpu_short[37];
    char cmd_short[37];
    int stats_y;
    int sy;

    /* Clear the panel interior first (used for periodic stats redraw). */
    yee_fill_rect(s, l->left_x + 1, l->left_y + 4, l->left_w - 2, l->left_h - 6, YEE_C_PANEL);
    yee_rect(s, l->left_x, l->left_y, l->left_w, l->left_h, YEE_C_LINE);
    yee_fill_rect(s, l->left_x, l->left_y, l->left_w, 3, YEE_C_GREEN);
    yee_text(s, l->left_x + 20, l->left_y + 16, "SYSTEM STATUS", YEE_C_WHITE, scale);

    yee_format(values[0], sizeof(values[0]), "%ux%u",
               (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height);
    yee_format(values[1], sizeof(values[1]), "0x%llx",
               (unsigned long long)g_bootinfo.kernel_phys_base);
    yee_format(values[2], sizeof(values[2]), "LOADED");
    yee_format(values[3], sizeof(values[3]), "%llu MB",
               (unsigned long long)(pmm_usable_bytes() >> 20));
    yee_format(values[4], sizeof(values[4]), "%s",
               (g_bootinfo.boot_flags & YEE_BF_PMM_TEST) ? "PASS" : "FAIL");
    yee_format(values[5], sizeof(values[5]), "%s",
               (g_bootinfo.boot_flags & YEE_BF_HEAP_TEST) ? "PASS" : "FAIL");
    yee_format(values[6], sizeof(values[6]), "%llu HZ", (unsigned long long)pit_hz());
    yee_format(values[7], sizeof(values[7]), "%s",
               acpi_madt_ready() ? "READY" :
               ((g_bootinfo.boot_flags & YEE_BF_RSDP) ? "RSDP" : "NONE"));

    for (i = 0; i < 8; i++) {
        int my = row_y + (scale == 2 ? 3 : 1);
        int row_ok = 1;
        uint32_t marker;
        if (i == 4) row_ok = (g_bootinfo.boot_flags & YEE_BF_PMM_TEST) != 0u;
        if (i == 5) row_ok = (g_bootinfo.boot_flags & YEE_BF_HEAP_TEST) != 0u;
        if (i == 6) row_ok = (g_bootinfo.boot_flags & YEE_BF_INTERRUPTS) != 0u;
        if (i == 7) row_ok = acpi_madt_ready() != 0;
        marker = row_ok ? YEE_C_GREEN : YEE_C_RED;
        if (scale == 2) {
            yee_fill_rect(s, l->left_x + 20, my, 10, 10, marker);
            yee_line(s, l->left_x + 22, my + 5, l->left_x + 25, my + 8, 1, YEE_C_BLACK);
            yee_line(s, l->left_x + 25, my + 8, l->left_x + 29, my + 2, 1, YEE_C_BLACK);
        } else {
            yee_fill_rect(s, l->left_x + 20, my, 6, 6, marker);
        }
        yee_text(s, l->left_x + 38, row_y, labels[i], YEE_C_WHITE, scale);
        yee_text_right(s, l->left_x + l->left_w - 20, row_y, values[i],
                       row_ok ? YEE_C_MUTED : YEE_C_RED, scale);
        row_y += row_h;
    }

    stats_y = l->stats_y;
    yee_fill_rect(s, l->left_x + 20, stats_y - 10, l->left_w - 40, 1, YEE_C_LINE);
    yee_text(s, l->left_x + 20, stats_y, "SYSTEM DETAILS", YEE_C_GOLD, 1);
    sy = stats_y + 18;

    copy_clipped(cpu_short, sizeof(cpu_short), cpu_brand());
    copy_clipped(cmd_short, sizeof(cmd_short),
                 g_bootinfo.cmdline[0] != '\0' ? g_bootinfo.cmdline : "(none)");

    yee_format(line, sizeof(line), "CPU   : %s", cpu_short);
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "MEM   : %llu MB RAM // %llu PAGES FREE",
               (unsigned long long)(pmm_usable_bytes() >> 20),
               (unsigned long long)pmm_free_pages_count());
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "HEAP  : %llu KB USED // %llu KB TOTAL",
               (unsigned long long)(kheap_used() >> 10),
               (unsigned long long)(kheap_capacity() >> 10));
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "FB    : %llu MB @ 0x%llx FORMAT %u",
               (unsigned long long)(g_bootinfo.fb_size >> 20),
               (unsigned long long)g_bootinfo.fb_base, (unsigned)g_bootinfo.fb_format);
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "MAP   : %u UEFI ENTRIES // %llu B STRIDE",
               (unsigned)g_bootinfo.memmap_entry_count,
               (unsigned long long)g_bootinfo.memmap_desc_size);
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "VMM   : 4-LEVEL PAGING // 4 GiB IDENTITY");
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "RING3 : SYSCALLS // PREEMPTIVE // NX");
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "CMDLINE: %s", cmd_short);
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "LOADER: YEE UEFI %s", g_bootinfo.bootloader_version);
    yee_text(s, l->left_x + 20, sy, line, YEE_C_MUTED, 1); sy += 14;
    yee_format(line, sizeof(line), "KERNEL: X86-64 ORIGINAL MONOLITHIC");
    yee_text(s, l->left_x + 20, sy, line, YEE_C_DIM, 1);

    ui_update_clock();
}

static void draw_prompt(void) {
    YeeScreen *s = g_s;
    UiLayout *l = &g_l;
    int box_x = l->right_x + 12;
    int box_y = l->prompt_y;
    int box_w = l->right_w - 24;
    int text_y = box_y + 9;
    int prefix = 6; /* "yee> " at scale 2 */
    int input_x = box_x + 12 + prefix * 16;
    int max_chars = (box_x + box_w - 18 - input_x - 12) / 16;
    int len = (int)yee_strlen(g_input);
    int start = 0;
    char tmp[64];

    yee_fill_rect(s, box_x, box_y, box_w, l->prompt_h, YEE_C_CHARCOAL);
    yee_rect(s, box_x, box_y, box_w, l->prompt_h, YEE_C_LINE);
    yee_text(s, box_x + 12, text_y, "yee>", YEE_C_GREEN, 2);

    if (max_chars < 0) max_chars = 0;
    if (max_chars > (int)sizeof(tmp) - 1) max_chars = (int)sizeof(tmp) - 1;
    if (len > max_chars) start = len - max_chars;

    {
        int n = len - start;
        int i;
        if (n < 0) n = 0;
        for (i = 0; i < n; i++) tmp[i] = g_input[start + i];
        tmp[n] = '\0';
        yee_text(s, input_x, text_y, tmp, YEE_C_WHITE, 2);
        if (g_input_cursor && n < max_chars) {
            yee_fill_rect(s, input_x + n * 16, text_y, 10, 16, YEE_C_GREEN);
        }
    }
}

static void draw_console_log(void) {
    YeeScreen *s = g_s;
    UiLayout *l = &g_l;
    WrapSeg segs[160];
    int seg_count = 0;
    int max_chars = l->log_w / 16;
    int max_lines = (l->log_bottom - l->log_top) / 22;
    int i;
    int draw_from;
    int y;

    /* Clear log area only. */
    yee_fill_rect(s, l->right_x + 10, l->log_top - 4,
                  l->right_w - 20, l->log_bottom - l->log_top + 4, YEE_C_PANEL);

    if (max_chars < 8) max_chars = 8;
    if (max_chars > 72) max_chars = 72;
    if (max_lines < 1) max_lines = 1;

    for (i = 0; i < log_count(); i++) {
        const char *line = log_line_at(i);
        int len = (int)yee_strlen(line);
        int off = 0;
        u32 color = YEE_C_WHITE;
        if (yee_strncmp(line, "yee>", 4u) == 0) color = YEE_C_GOLD;
        else if (yee_strncmp(line, "[OK]", 4u) == 0) color = YEE_C_GREEN;
        else if (yee_strncmp(line, "[FAIL]", 6u) == 0) color = YEE_C_RED;
        else if (yee_strncmp(line, "Unknown", 7u) == 0) color = YEE_C_RED;

        if (len == 0) {
            segs[seg_count].ptr = "";
            segs[seg_count].len = 0;
            segs[seg_count].color = color;
            seg_count++;
        }
        while (off < len) {
            int chunk = len - off;
            if (chunk > max_chars) {
                int k;
                chunk = max_chars;
                /* Prefer breaking at a space so words are not split. */
                for (k = max_chars; k > 0; k--) {
                    if (line[off + k] == ' ' || line[off + k - 1] == ' ') {
                        chunk = (line[off + k] == ' ') ? k : k - 1;
                        if (chunk < 1) chunk = max_chars;
                        break;
                    }
                }
            }
            if (seg_count >= (int)ARRAY_SIZE(segs)) {
                memmove(&segs[0], &segs[1], (ARRAY_SIZE(segs) - 1u) * sizeof(segs[0]));
                seg_count = (int)ARRAY_SIZE(segs) - 1;
            }
            segs[seg_count].ptr = line + off;
            segs[seg_count].len = chunk;
            segs[seg_count].color = color;
            seg_count++;
            off += chunk;
            while (off < len && line[off] == ' ') off++;
        }
    }

    draw_from = (seg_count > max_lines) ? (seg_count - max_lines) : 0;
    y = l->log_top;
    if (seg_count == 0) {
        yee_text(s, l->log_x, y, "No log entries.", YEE_C_DIM, 2);
    }
    for (i = draw_from; i < seg_count; i++) {
        char tmp[80];
        int n = segs[i].len;
        int j;
        if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
        for (j = 0; j < n; j++) tmp[j] = segs[i].ptr[j];
        tmp[n] = '\0';
        yee_text(s, l->log_x, y, tmp, ui_rgb(segs[i].color), 2);
        y += 22;
    }
}

void ui_ready(void) {
    g_s = (YeeScreen *)fb_get_screen();
    if (g_s == (YeeScreen *)0) return;
    layout_compute();
    draw_background_and_frame();
    draw_left_panel();
    draw_console_log();
    draw_prompt();
    g_clock_deci = (u64)-1;
}

void ui_redraw_console(void) {
    if (g_s == (YeeScreen *)0) return;
    draw_console_log();
    draw_prompt();
}

void ui_redraw_prompt(void) {
    if (g_s == (YeeScreen *)0) return;
    draw_prompt();
}

void ui_set_input(const char *text, int cursor_visible) {
    copy_clipped(g_input, sizeof(g_input), text != (const char *)0 ? text : "");
    g_input_cursor = cursor_visible;
    ui_redraw_prompt();
}

void ui_update_clock(void) {
    char buf[64];
    u64 ticks;
    u64 hz;
    u64 deci;
    u64 secs;
    u64 tenths;

    if (g_s == (YeeScreen *)0) return;
    ticks = pit_ticks();
    hz = pit_hz();
    if (hz == 0u) hz = 100u;
    deci = (ticks * 10ULL) / hz;
    if (deci == g_clock_deci) return;
    g_clock_deci = deci;
    secs = deci / 10ULL;
    tenths = deci % 10ULL;
    yee_format(buf, sizeof(buf), "UPTIME %llu.%lluS // TICKS %llu",
               (unsigned long long)secs, (unsigned long long)tenths,
               (unsigned long long)ticks);
    yee_fill_rect(g_s, g_l.left_x + 1, g_l.clock_y - 4, g_l.left_w - 2, 20, YEE_C_PANEL);
    yee_text(g_s, g_l.left_x + 20, g_l.clock_y, buf, YEE_C_GREEN, 1);
}

void ui_panic_screen(const char *title, const char *detail,
                     const char *l1, const char *l2, const char *l3) {
    YeeScreen *s = (YeeScreen *)fb_get_screen();
    int w, h, cx, y;
    const char *lines[3];
    int i;
    int scale;

    if (s == (YeeScreen *)0) return;
    w = (int)s->bi->fb_width;
    h = (int)s->bi->fb_height;
    cx = w / 2;
    lines[0] = l1;
    lines[1] = l2;
    lines[2] = l3;

    yee_fill_rect(s, 0, 0, w, h, YEE_C_BLACK);
    yee_fill_rect(s, 0, 0, w, 14, YEE_C_RED);
    yee_fill_rect(s, 0, 14, w, 3, YEE_C_GOLD);
    yee_emblem(s, cx, h * 18 / 100, h / 13, YEE_C_RED_D);
    yee_text_center(s, cx, h * 28 / 100, title, YEE_C_RED, 5);
    yee_text_center(s, cx, h * 28 / 100 + 56, detail, YEE_C_GOLD, 3);
    yee_text_center(s, cx, h * 28 / 100 + 98, "YEEYEEOS 0.3.0 // KERNEL STOPPED SAFELY", YEE_C_MUTED, 2);

    y = h * 54 / 100;
    {
        int box_w = w - 160;
        int box_h = 170;
        int box_x = 80;
        if (box_w > 860) box_w = 860;
        box_x = (w - box_w) / 2;
        yee_fill_rect(s, box_x, y, box_w, box_h, YEE_C_PANEL);
        yee_rect(s, box_x, y, box_w, box_h, YEE_C_RED_D);
        yee_fill_rect(s, box_x, y, box_w, 3, YEE_C_RED);
        y += 28;
        for (i = 0; i < 3; i++) {
            if (lines[i] == (const char *)0 || lines[i][0] == '\0') continue;
            scale = (yee_text_width(lines[i], 2) + 64 <= box_w) ? 2 : 1;
            yee_text_center(s, cx, y, lines[i], YEE_C_WHITE, scale);
            y += 38;
        }
    }
    yee_text_center(s, cx, h - 58, "SYSTEM HALTED. REGISTER STATE WAS SENT TO COM1.", YEE_C_MUTED, 2);
    yee_text_center(s, cx, h - 30, "REBOOT THE MACHINE TO CONTINUE.", YEE_C_DIM, 1);
}
