/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYee Desktop preview: a kernel-mode software compositor and keyboard +
 * mouse window manager for the 0.4.0 graphics milestone. The compositor
 * renders into a PMM-backed 32-bit pixel backbuffer, records damaged
 * rectangles, rasterizes the scene only inside those rectangles (using the
 * shared draw clip), and copies the same rectangles to the real GOP
 * framebuffer. The four windows (Shell, Launcher, Explorer, Settings) are
 * previews, not full applications. TAB/1-4 change focus, WASD moves the
 * focused window, the PS/2 mouse moves the cursor with a configurable
 * acceleration curve (burst by default; `desktop accel=off|burst|linear`),
 * clicks focus/raise a window or dock tile, the wheel scrolls the hovered
 * Explorer or Settings list, the side buttons navigate focus history
 * backward/forward, the C key cycles the acceleration curve, dragging a
 * title bar moves a window, title-bar buttons minimize, maximize/restore,
 * or close a window, dragging the bottom-right grip resizes a window, dock
 * clicks reopen minimized or closed windows, and ESC returns to the kernel
 * console.
 */
#include "kernel.h"
#include "io.h"
#include "../../shared/yeedraw.h"
#include "../../shared/yee_format.h"

#define DESKTOP_WINDOW_COUNT 4
#define DESKTOP_MAX_DAMAGE 32
#define DESKTOP_CURSOR_W 12
#define DESKTOP_CURSOR_H 19
#define DESKTOP_CURSOR_FX 3
#define DESKTOP_CURSOR_FY 5
#define DESKTOP_DRAG_NONE (-1)
#define DESKTOP_CLICK_NONE (-2)
#define DESKTOP_CLICK_DESKTOP (-1)
#define DESKTOP_CLICK_DOCK_BASE 100
#define DESKTOP_BTN_SIZE 12
#define DESKTOP_BTN_GAP 4
#define DESKTOP_BTN_MARGIN 6
#define DESKTOP_ACCEL_WINDOW_TICKS 16u
#define DESKTOP_EXPLORER_ROWS 16
#define DESKTOP_SETTINGS_ROWS 16
#define DESKTOP_SETTINGS_ROW_H 21
#define DESKTOP_HISTORY_MAX 16

enum {
    DESKTOP_ACCEL_BURST = 0,
    DESKTOP_ACCEL_LINEAR = 1,
    DESKTOP_ACCEL_OFF = 2,
    DESKTOP_ACCEL_CURVE_COUNT = 3
};

enum {
    WIN_BTN_NONE = 0,
    WIN_BTN_MIN = 1,
    WIN_BTN_MAX = 2,
    WIN_BTN_CLOSE = 3
};

enum {
    WIN_SHELL = 0,
    WIN_LAUNCHER = 1,
    WIN_EXPLORER = 2,
    WIN_SETTINGS = 3
};

typedef struct {
    int x, y, w, h;
} DamageRect;

typedef struct {
    const char *id;
    const char *tag;
    const char *title;
    u32 accent;
    int x, y, w, h;
    int norm_x, norm_y, norm_w, norm_h;
    int kind;
    int minimized;
    int maximized;
    int closed;
    int scroll;
} DesktopWindow;

/* Cursor arrow: X = black outline, W = white fill, . = transparent. */
static const char *const g_cursor_rows[DESKTOP_CURSOR_H] = {
    "X...........",
    "XX..........",
    "XWX.........",
    "XWWX........",
    "XWWWX.......",
    "XWWWWX......",
    "XWWWWWX.....",
    "XWWWWWWX....",
    "XWWWWWWWX...",
    "XWWWWWWWWX..",
    "XWWWWWWWWWX.",
    "XWWWWWWXXXXX",
    "XWWWWWX.....",
    "XWWXWWX.....",
    "XWX.XWWX....",
    "XX..XWWX....",
    "X....XWWX...",
    ".....XWWX...",
    "......XX...."
};

static YeeScreen g_bb_screen;
static YeeScreen *g_fb_screen;
static BootInfo g_bb_info;
static u64 g_backing_phys;
static u64 g_backing_pages;
static int g_screen_w;
static int g_screen_h;
static int g_panel_h;
static int g_dock_h;
static DesktopWindow g_windows[DESKTOP_WINDOW_COUNT];
static int g_zorder[DESKTOP_WINDOW_COUNT];
static int g_focus;
static DamageRect g_damage[DESKTOP_MAX_DAMAGE];
static int g_damage_count;
static u64 g_frames;
static u64 g_moves;
static u64 g_focus_changes;
static u64 g_total_rects;
static u64 g_total_flushed;
static u64 g_bad;
static int g_mouse_x;
static int g_mouse_y;
static u32 g_mouse_buttons;
static int g_drag_window;
static int g_drag_off_x;
static int g_drag_off_y;
static u64 g_mouse_events;
static u64 g_clicks;
static u64 g_drags;
static u64 g_minimizes;
static u64 g_maximizes;
static u64 g_restores;
static u64 g_closes;
static u64 g_opens;
static u64 g_resizes;
static u64 g_raster_pixels;
static int g_raster_check;
static int g_resize_window;
static int g_resize_off_x;
static int g_resize_off_y;
static int g_mouse_burst;
static u64 g_mouse_last_tick;
static u64 g_wheels;
static u64 g_scrolls;
static u64 g_sides;
static u64 g_accel_events;
static u64 g_max_gain;
static int g_accel_curve;
static u64 g_accel_cycles;
static int g_hist_back[DESKTOP_HISTORY_MAX];
static int g_hist_back_count;
static int g_hist_fwd[DESKTOP_HISTORY_MAX];
static int g_hist_fwd_count;

static int window_visible(int index) {
    if (index < 0 || index >= DESKTOP_WINDOW_COUNT) return 0;
    return !g_windows[index].minimized && !g_windows[index].closed;
}

static const char *accel_curve_name(int curve) {
    if (curve == DESKTOP_ACCEL_LINEAR) return "linear";
    if (curve == DESKTOP_ACCEL_OFF) return "off";
    return "burst";
}

static int accel_curve_gain(int curve, int burst_index) {
    if (curve == DESKTOP_ACCEL_OFF) return 1;
    if (curve == DESKTOP_ACCEL_LINEAR) {
        return (burst_index >= 2) ? 3 : (burst_index + 1);
    }
    if (burst_index >= 4) return 3;
    if (burst_index >= 2) return 2;
    return 1;
}

static void history_push(int *stack, int *count, int value) {
    if (*count >= DESKTOP_HISTORY_MAX) {
        int i;
        for (i = 1; i < *count; i++) stack[i - 1] = stack[i];
        (*count)--;
    }
    stack[(*count)++] = value;
}

/* Any non-history focus change records the old window for Back and clears
 * the Forward stack, like a browser history. */
static void focus_history_record(int prev, int next) {
    if (prev == next) return;
    if (window_visible(prev)) {
        history_push(g_hist_back, &g_hist_back_count, prev);
    }
    g_hist_fwd_count = 0;
}

/* Pop the newest entry that is still a visible window; hidden windows are
 * skipped so Back/Forward never focus a minimized or closed window. */
static int history_pop_visible(int *stack, int *count) {
    while (*count > 0) {
        int idx = stack[--(*count)];
        if (window_visible(idx)) return idx;
    }
    return -1;
}

static int topmost_visible(int exclude) {
    int i;

    for (i = DESKTOP_WINDOW_COUNT - 1; i >= 0; i--) {
        int idx = g_zorder[i];
        if (idx != exclude && window_visible(idx)) return idx;
    }
    return -1;
}

static const char *focus_id(void) {
    return window_visible(g_focus) ? g_windows[g_focus].id : "none";
}

static const char *focus_tag(void) {
    return window_visible(g_focus) ? g_windows[g_focus].tag : "NONE";
}

static int rect_union(const DamageRect *a, const DamageRect *b, DamageRect *out) {
    int x0 = a->x < b->x ? a->x : b->x;
    int y0 = a->y < b->y ? a->y : b->y;
    int x1 = (a->x + a->w) > (b->x + b->w) ? (a->x + a->w) : (b->x + b->w);
    int y1 = (a->y + a->h) > (b->y + b->h) ? (a->y + a->h) : (b->y + b->h);
    out->x = x0;
    out->y = y0;
    out->w = x1 - x0;
    out->h = y1 - y0;
    return 0;
}

static int rect_overlap_or_touch(const DamageRect *a, const DamageRect *b) {
    if (a->x + a->w < b->x || b->x + b->w < a->x) return 0;
    if (a->y + a->h < b->y || b->y + b->h < a->y) return 0;
    return 1;
}

static void damage_add(int x, int y, int w, int h) {
    DamageRect nr;
    int i;

    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > g_screen_w) w = g_screen_w - x;
    if (y + h > g_screen_h) h = g_screen_h - y;
    if (w <= 0 || h <= 0) return;

    nr.x = x;
    nr.y = y;
    nr.w = w;
    nr.h = h;

    /* Bound the list: fold everything into one rectangle when full. */
    if (g_damage_count >= DESKTOP_MAX_DAMAGE) {
        for (i = 1; i < g_damage_count; i++) {
            rect_union(&g_damage[0], &g_damage[i], &g_damage[0]);
        }
        g_damage_count = 1;
    }

    /* Merge any overlapping or touching rectangle so pixels flush once. */
    for (;;) {
        int merged = 0;
        for (i = 0; i < g_damage_count; i++) {
            if (rect_overlap_or_touch(&nr, &g_damage[i])) {
                rect_union(&nr, &g_damage[i], &nr);
                g_damage[i] = g_damage[g_damage_count - 1];
                g_damage_count--;
                merged = 1;
                break;
            }
        }
        if (!merged) break;
    }
    if (g_damage_count < DESKTOP_MAX_DAMAGE) {
        g_damage[g_damage_count++] = nr;
    }
}

static u32 backbuffer_pixel(int x, int y) {
    const volatile u32 *row = (const volatile u32 *)(g_bb_screen.base +
        (u64)(u32)y * g_bb_info.fb_pitch);
    return row[x];
}

static u32 framebuffer_pixel(int x, int y) {
    const volatile u32 *row = (const volatile u32 *)(g_fb_screen->base +
        (u64)(u32)y * g_fb_screen->bi->fb_pitch);
    return row[x];
}

/* FNV-1a checksum of the backbuffer, used at preview exit to verify the
 * incrementally rasterized frame against a full-scene redraw. */
static u64 desktop_backbuffer_checksum(void) {
    u64 hash = 1469598103934665603ULL;
    int y, x;

    for (y = 0; y < g_screen_h; y++) {
        const volatile u32 *row = (const volatile u32 *)(g_bb_screen.base +
            (u64)(u32)y * g_bb_info.fb_pitch);
        for (x = 0; x < g_screen_w; x++) {
            hash ^= (u64)row[x];
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

static int desktop_pixel_check(void) {
    int px[10];
    int py[10];
    int n = 0;
    int i;

    /* Top bar corners and centre, dock corner, one corner of each window,
     * and the cursor fill pixel. */
    px[n] = 4; py[n] = 4; n++;
    px[n] = g_screen_w / 2; py[n] = 4; n++;
    px[n] = g_screen_w - 4; py[n] = 4; n++;
    px[n] = 4; py[n] = g_screen_h - 4; n++;
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        if (!window_visible(i)) continue;
        px[n] = g_windows[i].x + g_windows[i].w - 6;
        py[n] = g_windows[i].y + g_windows[i].h - 6;
        n++;
    }
    if (g_mouse_x + DESKTOP_CURSOR_FX < g_screen_w &&
        g_mouse_y + DESKTOP_CURSOR_FY < g_screen_h) {
        px[n] = g_mouse_x + DESKTOP_CURSOR_FX;
        py[n] = g_mouse_y + DESKTOP_CURSOR_FY;
        n++;
    }
    for (i = 0; i < n; i++) {
        u32 expected = yee_fb_convert(g_fb_screen->bi,
                                      backbuffer_pixel(px[i], py[i]));
        if (framebuffer_pixel(px[i], py[i]) != expected) return 0;
    }
    return 1;
}

/* Verify the cursor fill pixel in the backbuffer is white and the flushed
 * framebuffer matches it. */
static int desktop_cursor_check(void) {
    int cx = g_mouse_x + DESKTOP_CURSOR_FX;
    int cy = g_mouse_y + DESKTOP_CURSOR_FY;
    u32 expected;

    if (g_fb_screen == (YeeScreen *)0) return 0;
    if (cx < 0 || cy < 0 || cx >= g_screen_w || cy >= g_screen_h) return 1;
    if (backbuffer_pixel(cx, cy) != YEE_C_WHITE) return 0;
    expected = yee_fb_convert(g_fb_screen->bi, YEE_C_WHITE);
    return framebuffer_pixel(cx, cy) == expected;
}

static void desktop_reset_windows(void) {
    int content_top = g_panel_h + 12;
    int content_bottom = g_screen_h - g_dock_h - 12;
    int content_h = content_bottom - content_top;
    int i;

    if (content_h < 120) content_h = 120;

    g_windows[0].id = "shell";
    g_windows[0].tag = "SHELL";
    g_windows[0].title = "YeeYee Shell";
    g_windows[0].accent = YEE_C_GREEN;
    g_windows[0].kind = WIN_SHELL;
    g_windows[0].x = g_screen_w * 6 / 100;
    g_windows[0].y = content_top + 44;
    g_windows[0].w = g_screen_w * 41 / 100;
    g_windows[0].h = content_h * 45 / 100;

    g_windows[1].id = "launcher";
    g_windows[1].tag = "LAUNCHER";
    g_windows[1].title = "Launcher";
    g_windows[1].accent = YEE_C_GOLD;
    g_windows[1].kind = WIN_LAUNCHER;
    g_windows[1].x = g_screen_w * 50 / 100;
    g_windows[1].y = content_top + 72;
    g_windows[1].w = g_screen_w * 34 / 100;
    g_windows[1].h = content_h * 50 / 100;

    g_windows[2].id = "explorer";
    g_windows[2].tag = "EXPLORER";
    g_windows[2].title = "Explorer";
    g_windows[2].accent = YEE_C_GREEN;
    g_windows[2].kind = WIN_EXPLORER;
    g_windows[2].x = g_screen_w * 11 / 100;
    g_windows[2].y = content_top + content_h * 48 / 100;
    g_windows[2].w = g_screen_w * 39 / 100;
    g_windows[2].h = content_h * 40 / 100;

    g_windows[3].id = "settings";
    g_windows[3].tag = "SETTINGS";
    g_windows[3].title = "Settings";
    g_windows[3].accent = YEE_C_GOLD;
    g_windows[3].kind = WIN_SETTINGS;
    g_windows[3].x = g_screen_w * 53 / 100;
    g_windows[3].y = content_top + content_h * 56 / 100;
    g_windows[3].w = g_screen_w * 36 / 100;
    g_windows[3].h = content_h * 36 / 100;

    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        DesktopWindow *w = &g_windows[i];
        int max_w = g_screen_w - 16;
        int max_h = g_screen_h - g_panel_h - g_dock_h - 8;
        if (w->w < 240) w->w = 240;
        if (w->h < 140) w->h = 140;
        if (w->w > max_w) w->w = max_w;
        if (w->h > max_h) w->h = max_h;
        if (w->x < 8) w->x = 8;
        if (w->x + w->w > g_screen_w - 8) w->x = g_screen_w - 8 - w->w;
        if (w->x < 8) w->x = 8;
        if (w->y < g_panel_h + 2) w->y = g_panel_h + 2;
        if (w->y + w->h > g_screen_h - g_dock_h - 2) {
            w->y = g_screen_h - g_dock_h - 2 - w->h;
        }
        if (w->y < g_panel_h + 2) w->y = g_panel_h + 2;
        w->norm_x = w->x;
        w->norm_y = w->y;
        w->norm_w = w->w;
        w->norm_h = w->h;
        w->minimized = 0;
        w->maximized = 0;
        w->closed = 0;
        w->scroll = 0;
    }
}

static int window_title_h(const DesktopWindow *w) {
    return (w->h < 180) ? 20 : 28;
}

static int window_title_hit(const DesktopWindow *w, int x, int y) {
    int th = window_title_h(w);
    return x >= w->x + 2 && x < w->x + w->w - 2 &&
           y >= w->y + 2 && y < w->y + 2 + th;
}

static void window_button_rect(const DesktopWindow *w, int btn,
                               int *bx, int *by) {
    int inner_right = w->x + w->w - 2;
    int close_x = inner_right - DESKTOP_BTN_MARGIN - DESKTOP_BTN_SIZE;
    int bx0;

    if (btn == WIN_BTN_CLOSE) bx0 = close_x;
    else if (btn == WIN_BTN_MAX) bx0 = close_x - (DESKTOP_BTN_SIZE + DESKTOP_BTN_GAP);
    else bx0 = close_x - 2 * (DESKTOP_BTN_SIZE + DESKTOP_BTN_GAP);
    *bx = bx0;
    *by = w->y + 2 + (window_title_h(w) - DESKTOP_BTN_SIZE) / 2;
}

static int window_button_at(const DesktopWindow *w, int x, int y) {
    int btn;

    for (btn = WIN_BTN_MIN; btn <= WIN_BTN_CLOSE; btn++) {
        int bx, by;
        window_button_rect(w, btn, &bx, &by);
        if (x >= bx && x < bx + DESKTOP_BTN_SIZE &&
            y >= by && y < by + DESKTOP_BTN_SIZE) {
            return btn;
        }
    }
    return WIN_BTN_NONE;
}

static int window_resize_hit(const DesktopWindow *w, int x, int y) {
    if (w->maximized) return 0;
    return x >= w->x + w->w - 18 && x < w->x + w->w - 2 &&
           y >= w->y + w->h - 18 && y < w->y + w->h - 2;
}

static int window_min_w(const DesktopWindow *w) {
    if (w->kind == WIN_SHELL) return 340;
    if (w->kind == WIN_LAUNCHER) return 240;
    if (w->kind == WIN_EXPLORER) return 420;
    return 320;
}

static int window_min_h(const DesktopWindow *w) {
    (void)w;
    return 190;
}

static void window_work_area(int *x, int *y, int *w, int *h) {
    *x = 8;
    *y = g_panel_h + 2;
    *w = g_screen_w - 16;
    *h = g_screen_h - g_panel_h - g_dock_h - 4;
}

static void dock_layout(int *start, int *btn_w, int *btn_h, int *by) {
    int y0 = g_screen_h - g_dock_h;
    int bw = (g_screen_w >= 900) ? 132 : 100;
    int gap = 16;
    int total = DESKTOP_WINDOW_COUNT * bw + (DESKTOP_WINDOW_COUNT - 1) * gap;
    int bh = g_dock_h - 24;

    if (bh > 48) bh = 48;
    if (bh < 24) bh = 24;
    *start = (g_screen_w - total) / 2;
    *btn_w = bw;
    *btn_h = bh;
    *by = y0 + (g_dock_h - bh) / 2;
}

static void render_background(void) {
    int x, y;

    yee_fill_rect(&g_bb_screen, 0, 0, g_screen_w, g_screen_h, YEE_C_BLACK);
    for (x = 64; x < g_screen_w; x += 64) {
        yee_fill_rect(&g_bb_screen, x, g_panel_h + 2, 1,
                      g_screen_h - g_panel_h - 2, YEE_C_PANEL);
    }
    for (y = g_panel_h + 2 + 64; y < g_screen_h; y += 64) {
        yee_fill_rect(&g_bb_screen, 0, y, g_screen_w, 1, YEE_C_PANEL);
    }
}

static void render_top_bar(void) {
    int ph = g_panel_h;
    int title_scale = (g_screen_w >= 900) ? 2 : 1;
    int title_end;
    int icon_r = ph / 2 - 5;
    int label_y = (ph - 8) / 2;
    char focus[40];

    if (icon_r < 6) icon_r = 6;
    yee_fill_rect(&g_bb_screen, 0, 0, g_screen_w, ph, YEE_C_CHARCOAL);
    yee_fill_rect(&g_bb_screen, 0, ph, g_screen_w, 2, YEE_C_GREEN);
    yee_emblem(&g_bb_screen, 20, ph / 2, icon_r, YEE_C_CHARCOAL);

    title_end = yee_text(&g_bb_screen, 40, (ph - 8 * title_scale) / 2,
                         "YEEYEE DESKTOP", YEE_C_WHITE, title_scale);
    yee_fill_rect(&g_bb_screen, title_end + 10, 10, 1, ph - 20, YEE_C_LINE);
    title_end = yee_text(&g_bb_screen, title_end + 20, label_y,
                         "0.4.0 PREVIEW", YEE_C_GOLD, 1);
    yee_format(focus, sizeof(focus), "FOCUS: %s", focus_tag());
    yee_text(&g_bb_screen, title_end + 28, label_y, focus, YEE_C_GREEN, 1);
    yee_text_right(&g_bb_screen, g_screen_w - 20, label_y,
                   "WHEEL LISTS  SIDES HISTORY  C ACCEL  TAB  ESC", YEE_C_MUTED, 1);
}

static void render_dock(void) {
    int y0 = g_screen_h - g_dock_h;
    int start, btn_w, btn_h, by;
    int i;

    dock_layout(&start, &btn_w, &btn_h, &by);

    yee_fill_rect(&g_bb_screen, 0, y0, g_screen_w, g_dock_h, YEE_C_CHARCOAL);
    yee_fill_rect(&g_bb_screen, 0, y0, g_screen_w, 2, YEE_C_GOLD);
    if (g_screen_w >= 900) {
        yee_text(&g_bb_screen, 20, y0 + (g_dock_h - 8) / 2,
                 "YEEYEE 0.4.0", YEE_C_GOLD, 1);
        yee_text_right(&g_bb_screen, g_screen_w - 20, y0 + (g_dock_h - 8) / 2,
                       "SOFTWARE COMPOSITOR + WINDOW CONTROLS", YEE_C_DIM, 1);
    }
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        int bx = start + i * (btn_w + 16);
        int visible = window_visible(i);
        int focused = visible && (i == g_focus);
        yee_fill_rect(&g_bb_screen, bx, by, btn_w, btn_h,
                      !visible ? YEE_C_BLACK :
                      focused ? YEE_C_PANEL2 : YEE_C_PANEL);
        yee_rect(&g_bb_screen, bx, by, btn_w, btn_h,
                 !visible ? YEE_C_DIM :
                 focused ? YEE_C_GREEN : YEE_C_LINE);
        yee_fill_rect(&g_bb_screen, bx + 10, by + btn_h / 2 - 4, 8, 8,
                      visible ? g_windows[i].accent : YEE_C_DIM);
        yee_text(&g_bb_screen, bx + 26, by + (btn_h - 8) / 2,
                 g_windows[i].tag,
                 !visible ? YEE_C_DIM :
                 focused ? YEE_C_WHITE : YEE_C_MUTED, 1);
    }
}

static void render_shell_content(const DesktopWindow *w, int y0) {
    static const char *lines[] = {
        "yee> desktop",
        "YeeYeeOS 0.3.0 // Down South",
        "YeeYee Desktop 0.4.0 preview",
        "Compositor: software pixel backbuffer",
        "Damage: clipped region redraw",
        "Wheel: Explorer + Settings lists",
        "Sides: focus history, C: accel curve",
        "yee> _"
    };
    int y = y0;
    int i;
    int x = w->x + 16;

    for (i = 0; i < (int)ARRAY_SIZE(lines); i++) {
        u32 color = YEE_C_MUTED;
        if (i == 0 || i == 7) color = YEE_C_GREEN;
        else if (i == 2) color = YEE_C_GOLD;
        else if (i == 1) color = YEE_C_WHITE;
        yee_text(&g_bb_screen, x, y, lines[i], color, 1);
        y += 18;
    }
}

static void render_launcher_content(const DesktopWindow *w, int y0) {
    static const char *labels[DESKTOP_WINDOW_COUNT] = {
        "SHELL", "LAUNCHER", "EXPLORER", "SETTINGS"
    };
    int x = w->x + 14;
    int area_w = w->w - 28;
    int area_h = w->h - (y0 - w->y) - 12;
    int gap = 10;
    int tw = (area_w - gap) / 2;
    int th = (area_h - gap) / 2;
    int i;

    if (th < 56) th = 56;
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        int tx = x + (i % 2) * (tw + gap);
        int ty = y0 + (i / 2) * (th + gap);
        int focused = (i == g_focus) && window_visible(i);
        int er = th / 2 - 10;
        if (er > 18) er = 18;
        if (er < 10) er = 10;
        yee_fill_rect(&g_bb_screen, tx, ty, tw, th, YEE_C_PANEL2);
        yee_rect(&g_bb_screen, tx, ty, tw, th,
                 focused ? YEE_C_GREEN : YEE_C_LINE);
        yee_emblem(&g_bb_screen, tx + tw / 2, ty + th / 2 - 8, er,
                   YEE_C_PANEL2);
        yee_text_center(&g_bb_screen, tx + tw / 2, ty + th - 20,
                        labels[i], focused ? YEE_C_WHITE : YEE_C_MUTED, 1);
    }
}

static const char *const g_explorer_rows[DESKTOP_EXPLORER_ROWS] = {
    "home/", "system/", "apps/", "trash/", "docs/", "README.txt",
    "VERSION", "kernel.elf", "BOOTX64.EFI", "efiboot.img", "yee.iso",
    "demo.bin", "child.elf", "yee", "LICENSE", "THIRD_PARTY.md"
};

/* Geometry shared by the Explorer renderer and the wheel scroll handler. */
static void explorer_layout(const DesktopWindow *w, int y0, int *mx,
                            int *pane_w, int *list_top, int *list_h) {
    int x = w->x + 14;
    int bw = w->w - 28;
    int bh = w->h - (y0 - w->y) - 12;
    int side_w = bw * 28 / 100;

    if (side_w < 88) side_w = 88;
    *mx = x + side_w + 16;
    *pane_w = w->x + w->w - 14 - *mx;
    if (*pane_w < 40) *pane_w = 40;
    *list_top = y0 + 30;
    *list_h = bh - 34;
    if (*list_h < 18) *list_h = 18;
}

static int explorer_max_scroll(const DesktopWindow *w) {
    int y0 = w->y + 2 + window_title_h(w) + 12;
    int mx, pane_w, list_top, list_h, visible;

    explorer_layout(w, y0, &mx, &pane_w, &list_top, &list_h);
    visible = list_h / 18;
    if (visible < 1) visible = 1;
    return (DESKTOP_EXPLORER_ROWS > visible) ?
           (DESKTOP_EXPLORER_ROWS - visible) : 0;
}

static void render_explorer_content(const DesktopWindow *w, int y0) {
    static const char *side[] = {"HOME", "SYSTEM", "APPS", "TRASH"};
    int x = w->x + 14;
    int bw = w->w - 28;
    int bh = w->h - (y0 - w->y) - 12;
    int side_w = bw * 28 / 100;
    int mx, pane_w, list_top, list_h, visible, max_scroll, scroll;
    int thumb_h, thumb_y, sx, i;

    if (side_w < 88) side_w = 88;
    yee_fill_rect(&g_bb_screen, x, y0, side_w, bh, YEE_C_PANEL2);
    yee_rect(&g_bb_screen, x, y0, side_w, bh, YEE_C_LINE);
    for (i = 0; i < (int)ARRAY_SIZE(side); i++) {
        yee_text(&g_bb_screen, x + 10, y0 + 12 + i * 20, side[i],
                 i == 0 ? YEE_C_GREEN : YEE_C_MUTED, 1);
    }
    explorer_layout(w, y0, &mx, &pane_w, &list_top, &list_h);
    visible = list_h / 18;
    if (visible < 1) visible = 1;
    max_scroll = (DESKTOP_EXPLORER_ROWS > visible) ?
                 (DESKTOP_EXPLORER_ROWS - visible) : 0;
    scroll = w->scroll;
    if (scroll < 0) scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    yee_text(&g_bb_screen, mx, y0 + 8, "EXPLORER PREVIEW", YEE_C_GOLD, 1);
    yee_text_right(&g_bb_screen, mx + pane_w - 12, y0 + 8, "WHEEL SCROLL",
                   YEE_C_DIM, 1);
    for (i = 0; i < visible && scroll + i < DESKTOP_EXPLORER_ROWS; i++) {
        int idx = scroll + i;
        yee_text(&g_bb_screen, mx, list_top + i * 18, g_explorer_rows[idx],
                 idx < 5 ? YEE_C_WHITE : YEE_C_MUTED, 1);
    }
    sx = mx + pane_w - 6;
    yee_fill_rect(&g_bb_screen, sx, list_top, 4, list_h, YEE_C_LINE);
    thumb_h = (max_scroll > 0) ?
              (list_h * visible / DESKTOP_EXPLORER_ROWS) : list_h;
    if (thumb_h < 12) thumb_h = 12;
    if (thumb_h > list_h) thumb_h = list_h;
    thumb_y = list_top;
    if (max_scroll > 0) {
        thumb_y += (scroll * (list_h - thumb_h)) / max_scroll;
    }
    yee_fill_rect(&g_bb_screen, sx, thumb_y, 4, thumb_h, YEE_C_GOLD);
}

static int settings_max_scroll(const DesktopWindow *w) {
    int y0 = w->y + 2 + window_title_h(w) + 12;
    int list_h = w->h - (y0 - w->y) - 12;
    int visible;

    if (list_h < DESKTOP_SETTINGS_ROW_H) list_h = DESKTOP_SETTINGS_ROW_H;
    visible = list_h / DESKTOP_SETTINGS_ROW_H;
    if (visible < 1) visible = 1;
    return (DESKTOP_SETTINGS_ROWS > visible) ?
           (DESKTOP_SETTINGS_ROWS - visible) : 0;
}

/* Scrollable wheel target: only windows with list content scroll. */
static int window_max_scroll(const DesktopWindow *w) {
    if (w->kind == WIN_EXPLORER) return explorer_max_scroll(w);
    if (w->kind == WIN_SETTINGS) return settings_max_scroll(w);
    return 0;
}

static const char *settings_row_value(int idx, char *buf, int size) {
    switch (idx) {
    case 0:
        yee_format(buf, size, "%ux%u",
                   (unsigned)g_screen_w, (unsigned)g_screen_h);
        return buf;
    case 1: return "SOFTWARE BACKBUFFER";
    case 2: return "CLIPPED DAMAGE REDRAW";
    case 3: return "MATTE BLACK";
    case 4: return "ELECTRIC GREEN + GOLD";
    case 5: return "WHEEL + SIDES + ACCEL";
    case 6:
        if (g_accel_curve == DESKTOP_ACCEL_LINEAR) return "LINEAR 1X 2X 3X";
        if (g_accel_curve == DESKTOP_ACCEL_OFF) return "OFF 1X";
        return "BURST 1X 1X 2X 2X 3X";
    case 7: return "EXPLORER + SETTINGS";
    case 8: return "FOCUS HISTORY BACK";
    case 9: return "FOCUS HISTORY FORWARD";
    case 10: return "32 EVENTS";
    case 11: return "IMEX / IMPS / STANDARD";
    case 12: return "TAB 1-4 / WASD 16PX";
    case 13: return "MIN MAX CLOSE RESIZE";
    case 14: return "C CYCLES CURVE";
    default: return "ESC RETURNS TO SHELL";
    }
}

static void render_settings_content(const DesktopWindow *w, int y0) {
    static const char *labels[DESKTOP_SETTINGS_ROWS] = {
        "DISPLAY", "COMPOSITOR", "DAMAGE", "THEME", "ACCENT", "POINTER",
        "ACCEL CURVE", "WHEEL TARGETS", "SIDE BACK", "SIDE FORWARD",
        "MOUSE QUEUE", "PROTOCOLS", "FOCUS / MOVE", "WINDOW CONTROLS",
        "ACCEL KEY", "EXIT"
    };
    int list_h = w->h - (y0 - w->y) - 12;
    int visible, max_scroll, scroll;
    int thumb_h, thumb_y, sx, i;
    char buf[32];

    if (list_h < DESKTOP_SETTINGS_ROW_H) list_h = DESKTOP_SETTINGS_ROW_H;
    visible = list_h / DESKTOP_SETTINGS_ROW_H;
    if (visible < 1) visible = 1;
    max_scroll = (DESKTOP_SETTINGS_ROWS > visible) ?
                 (DESKTOP_SETTINGS_ROWS - visible) : 0;
    scroll = w->scroll;
    if (scroll < 0) scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    for (i = 0; i < visible && scroll + i < DESKTOP_SETTINGS_ROWS; i++) {
        int idx = scroll + i;
        int y = y0 + i * DESKTOP_SETTINGS_ROW_H;
        yee_text(&g_bb_screen, w->x + 16, y, labels[idx], YEE_C_MUTED, 1);
        yee_text_right(&g_bb_screen, w->x + w->w - 20, y,
                       settings_row_value(idx, buf, sizeof(buf)),
                       idx == 0 ? YEE_C_GREEN : YEE_C_WHITE, 1);
        yee_fill_rect(&g_bb_screen, w->x + 16, y + 14, w->w - 36, 1,
                      YEE_C_LINE);
    }
    sx = w->x + w->w - 12;
    yee_fill_rect(&g_bb_screen, sx, y0, 4, list_h, YEE_C_LINE);
    thumb_h = (max_scroll > 0) ?
              (list_h * visible / DESKTOP_SETTINGS_ROWS) : list_h;
    if (thumb_h < 12) thumb_h = 12;
    if (thumb_h > list_h) thumb_h = list_h;
    thumb_y = y0;
    if (max_scroll > 0) {
        thumb_y += (scroll * (list_h - thumb_h)) / max_scroll;
    }
    yee_fill_rect(&g_bb_screen, sx, thumb_y, 4, thumb_h, YEE_C_GOLD);
}

static void render_cursor(void) {
    int row, col;

    for (row = 0; row < DESKTOP_CURSOR_H; row++) {
        const char *line = g_cursor_rows[row];
        for (col = 0; col < DESKTOP_CURSOR_W; col++) {
            char ch = line[col];
            if (ch == 'X') {
                yee_pixel(&g_bb_screen, g_mouse_x + col, g_mouse_y + row,
                          YEE_C_BLACK);
            } else if (ch == 'W') {
                yee_pixel(&g_bb_screen, g_mouse_x + col, g_mouse_y + row,
                          YEE_C_WHITE);
            }
        }
    }
}

static void render_window(const DesktopWindow *w, int index) {
    int focused = (index == g_focus);
    int title_h = window_title_h(w);
    int y0;
    int b;
    u32 border = focused ? YEE_C_GREEN : YEE_C_LINE;
    u32 title_bg = focused ? w->accent : YEE_C_PANEL2;
    u32 title_fg = focused ? YEE_C_BLACK : YEE_C_MUTED;

    yee_fill_rect(&g_bb_screen, w->x, w->y, w->w, w->h, border);
    yee_fill_rect(&g_bb_screen, w->x + 2, w->y + 2, w->w - 4, w->h - 4,
                  YEE_C_PANEL);
    yee_fill_rect(&g_bb_screen, w->x + 2, w->y + 2, w->w - 4, title_h,
                  title_bg);
    yee_fill_rect(&g_bb_screen, w->x + 2, w->y + 2 + title_h, w->w - 4, 1,
                  focused ? YEE_C_GREEN : YEE_C_LINE);
    yee_text(&g_bb_screen, w->x + 12, w->y + 2 + (title_h - 8) / 2,
             w->title, title_fg, 1);
    for (b = WIN_BTN_MIN; b <= WIN_BTN_CLOSE; b++) {
        int bx, by, gx, gy;
        u32 btn_bg = focused ? YEE_C_BLACK : YEE_C_PANEL;
        u32 btn_line = focused ? YEE_C_BLACK : YEE_C_LINE;
        u32 glyph = focused ? w->accent : YEE_C_MUTED;

        window_button_rect(w, b, &bx, &by);
        yee_fill_rect(&g_bb_screen, bx, by, DESKTOP_BTN_SIZE,
                      DESKTOP_BTN_SIZE, btn_bg);
        yee_rect(&g_bb_screen, bx, by, DESKTOP_BTN_SIZE,
                 DESKTOP_BTN_SIZE, btn_line);
        gx = bx + 2;
        gy = by + 2;
        if (b == WIN_BTN_MIN) {
            yee_fill_rect(&g_bb_screen, gx, gy + 5, 8, 2, glyph);
        } else if (b == WIN_BTN_MAX) {
            if (w->maximized) {
                yee_rect(&g_bb_screen, gx + 2, gy, 6, 6, glyph);
                yee_rect(&g_bb_screen, gx, gy + 2, 6, 6, glyph);
            } else {
                yee_rect(&g_bb_screen, gx, gy, 8, 8, glyph);
            }
        } else {
            yee_line(&g_bb_screen, gx, gy, gx + 7, gy + 7, 1, glyph);
            yee_line(&g_bb_screen, gx + 7, gy, gx, gy + 7, 1, glyph);
        }
    }

    y0 = w->y + 2 + title_h + 12;
    if (w->kind == WIN_SHELL) render_shell_content(w, y0);
    else if (w->kind == WIN_LAUNCHER) render_launcher_content(w, y0);
    else if (w->kind == WIN_EXPLORER) render_explorer_content(w, y0);
    else render_settings_content(w, y0);
    if (!w->maximized) {
        u32 gc = focused ? w->accent : YEE_C_LINE;
        int right = w->x + w->w - 4;
        int bottom = w->y + w->h - 4;
        int k;
        for (k = 4; k <= 12; k += 4) {
            yee_line(&g_bb_screen, right - k, bottom, right,
                     bottom - k, 1, gc);
        }
    }
}

static void render_scene(void) {
    int i;

    render_background();
    render_top_bar();
    render_dock();
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        int idx = g_zorder[i];
        if (!window_visible(idx)) continue;
        render_window(&g_windows[idx], idx);
    }
    render_cursor();
}

/* Rasterize only the damaged rectangles: redraw the scene once per rectangle
 * with the shared draw clip set to that rectangle instead of redrawing the
 * full screen. */
static u64 desktop_raster_damage(void) {
    u64 area = 0;
    int i;

    for (i = 0; i < g_damage_count; i++) {
        DamageRect d = g_damage[i];
        yee_set_clip(&g_bb_screen, d.x, d.y, d.w, d.h);
        render_scene();
        area += (u64)(u32)d.w * (u64)(u32)d.h;
    }
    yee_clear_clip(&g_bb_screen);
    g_raster_pixels += area;
    return area;
}

static u64 desktop_flush_frame(int *rects_out) {
    int rects = g_damage_count;
    u64 pixels = 0;
    int i;

    if (rects_out != (int *)0) *rects_out = rects;
    if (rects == 0 || g_fb_screen == (YeeScreen *)0) return 0;
    for (i = 0; i < rects; i++) {
        DamageRect d = g_damage[i];
        int yy;
        for (yy = d.y; yy < d.y + d.h; yy++) {
            volatile u32 *src = (volatile u32 *)(g_bb_screen.base +
                (u64)(u32)yy * g_bb_info.fb_pitch) + d.x;
            volatile u32 *dst = (volatile u32 *)(g_fb_screen->base +
                (u64)(u32)yy * g_fb_screen->bi->fb_pitch) + d.x;
            int xx;
            for (xx = 0; xx < d.w; xx++) {
                dst[xx] = yee_fb_convert(g_fb_screen->bi, src[xx]);
            }
        }
        pixels += (u64)d.w * (u64)d.h;
    }
    g_total_rects += (u64)rects;
    g_damage_count = 0;
    g_frames++;
    g_total_flushed += pixels;
    return pixels;
}

static u64 desktop_present_frame(int *rects_out) {
    if (g_damage_count > 0) (void)desktop_raster_damage();
    return desktop_flush_frame(rects_out);
}

static int desktop_init(void) {
    u64 bytes;
    u64 pages;

    g_fb_screen = (YeeScreen *)fb_get_screen();
    if (g_fb_screen == (YeeScreen *)0 || g_fb_screen->bi == (BootInfo *)0) return -1;
    g_screen_w = (int)g_fb_screen->bi->fb_width;
    g_screen_h = (int)g_fb_screen->bi->fb_height;
    if (g_screen_w < 320 || g_screen_h < 240) return -1;
    bytes = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h * 4ULL;
    if (bytes == 0u || bytes > (64ULL << 20)) return -1;
    pages = (bytes + YEE_PAGE_SIZE - 1ULL) / YEE_PAGE_SIZE;
    g_backing_phys = pmm_alloc_pages(pages);
    if (g_backing_phys == 0u) return -1;
    g_backing_pages = pages;
    memset((void *)(uintptr_t)g_backing_phys, 0, (size_t)(pages * YEE_PAGE_SIZE));

    g_bb_info = g_bootinfo;
    g_bb_info.fb_base = g_backing_phys;
    g_bb_info.fb_size = pages * YEE_PAGE_SIZE;
    g_bb_info.fb_width = (u32)g_screen_w;
    g_bb_info.fb_height = (u32)g_screen_h;
    g_bb_info.fb_pitch = (u32)(g_screen_w * 4);
    g_bb_info.fb_bpp = 32u;
    g_bb_info.fb_format = YEE_FB_FORMAT_RGBX;
    g_bb_info.fb_red_mask = 0u;
    g_bb_info.fb_green_mask = 0u;
    g_bb_info.fb_blue_mask = 0u;
    yee_screen_init(&g_bb_screen, &g_bb_info);
    return 0;
}

static void desktop_release(void) {
    if (g_backing_phys != 0u && g_backing_pages != 0u) {
        pmm_free_pages(g_backing_phys, g_backing_pages);
    }
    g_backing_phys = 0u;
    g_backing_pages = 0u;
}

static void zorder_raise(int index) {
    int pos = -1;
    int i;

    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        if (g_zorder[i] == index) {
            pos = i;
            break;
        }
    }
    if (pos < 0 || pos == DESKTOP_WINDOW_COUNT - 1) return;
    for (i = pos; i < DESKTOP_WINDOW_COUNT - 1; i++) {
        g_zorder[i] = g_zorder[i + 1];
    }
    g_zorder[DESKTOP_WINDOW_COUNT - 1] = index;
}

static int desktop_window_at(int x, int y) {
    int i;

    for (i = DESKTOP_WINDOW_COUNT - 1; i >= 0; i--) {
        int idx = g_zorder[i];
        DesktopWindow *w = &g_windows[idx];
        if (!window_visible(idx)) continue;
        if (x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h) {
            return idx;
        }
    }
    return -1;
}

static int desktop_dock_button_at(int x, int y) {
    int start, btn_w, btn_h, by;
    int i;

    dock_layout(&start, &btn_w, &btn_h, &by);
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        int bx = start + i * (btn_w + 16);
        if (x >= bx && x < bx + btn_w && y >= by && y < by + btn_h) return i;
    }
    return -1;
}

static void desktop_focus_window(int index, int raise) {
    DesktopWindow *prev;
    DesktopWindow *next;
    const char *prev_id;
    int rects = 0;
    u64 pixels;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;
    int old_focus = g_focus;
    int focus_changed;
    int raise_changed;

    if (index < 0 || index >= DESKTOP_WINDOW_COUNT) return;
    if (!window_visible(index)) return;
    focus_changed = (index != old_focus);
    raise_changed = raise && (g_zorder[DESKTOP_WINDOW_COUNT - 1] != index);
    if (!focus_changed && !raise_changed) return;

    prev_id = window_visible(old_focus) ? g_windows[old_focus].id : "none";
    prev = &g_windows[old_focus >= 0 ? old_focus : 0];
    next = &g_windows[index];
    if (focus_changed) {
        if (window_visible(old_focus)) {
            damage_add(prev->x, prev->y, prev->w, prev->h);
        }
        damage_add(next->x, next->y, next->w, next->h);
        /* The Launcher marks the focused window tile inside its own window. */
        if (window_visible(WIN_LAUNCHER)) {
            DesktopWindow *lw = &g_windows[WIN_LAUNCHER];
            damage_add(lw->x, lw->y, lw->w, lw->h);
        }
        damage_add(0, 0, g_screen_w, g_panel_h + 2);
        damage_add(0, g_screen_h - g_dock_h, g_screen_w, g_dock_h);
    } else {
        /* Raising the focused window changes pixels inside its rect only. */
        damage_add(next->x, next->y, next->w, next->h);
    }
    if (raise_changed) zorder_raise(index);
    if (focus_changed) {
        g_focus = index;
        g_focus_changes++;
        focus_history_record(old_focus, index);
    }
    pixels = desktop_present_frame(&rects);
    if (pixels == 0u || pixels > full_pixels || !desktop_cursor_check()) {
        g_bad++;
    }
    if (focus_changed) {
        kprintf("YEEYEEOS_DESKTOP_FOCUS prev=%s current=%s window=%d frame=%llu damage_rects=%d flushed_pixels=%llu focus_changes=%llu\n",
                prev_id, next->id, index, (unsigned long long)g_frames,
                rects, (unsigned long long)pixels,
                (unsigned long long)g_focus_changes);
    } else {
        kprintf("YEEYEEOS_DESKTOP_RAISE window=%s frame=%llu damage_rects=%d flushed_pixels=%llu\n",
                next->id, (unsigned long long)g_frames, rects,
                (unsigned long long)pixels);
    }
}

static int focus_step_target(int dir) {
    int i;
    int start = window_visible(g_focus) ? g_focus : -1;

    for (i = 1; i <= DESKTOP_WINDOW_COUNT; i++) {
        int idx = ((start + dir * i) % DESKTOP_WINDOW_COUNT +
                   DESKTOP_WINDOW_COUNT) % DESKTOP_WINDOW_COUNT;
        if (window_visible(idx)) return idx;
    }
    return -1;
}

static void desktop_focus_step(int dir) {
    int idx = focus_step_target(dir);

    if (idx >= 0) desktop_focus_window(idx, 1);
}

static void desktop_move_window(int dx, int dy) {
    DesktopWindow *w;
    int old_x;
    int old_y;
    int nx;
    int ny;
    int min_x = 8;
    int max_x;
    int min_y = g_panel_h + 2;
    int max_y;
    int rects = 0;
    u64 pixels;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;

    if (!window_visible(g_focus)) return;
    w = &g_windows[g_focus];
    if (w->maximized) return;
    old_x = w->x;
    old_y = w->y;
    nx = w->x + dx;
    ny = w->y + dy;
    max_x = g_screen_w - 8 - w->w;
    max_y = g_screen_h - g_dock_h - 2 - w->h;

    if (nx < min_x) nx = min_x;
    if (nx > max_x) nx = max_x;
    if (ny < min_y) ny = min_y;
    if (ny > max_y) ny = max_y;
    if (nx == old_x && ny == old_y) return;

    damage_add(old_x, old_y, w->w, w->h);
    damage_add(nx, ny, w->w, w->h);
    w->x = nx;
    w->y = ny;
    w->norm_x = nx;
    w->norm_y = ny;
    g_moves++;
    pixels = desktop_present_frame(&rects);
    if (pixels == 0u || pixels > full_pixels || !desktop_cursor_check()) {
        g_bad++;
    }
    kprintf("YEEYEEOS_DESKTOP_MOVE window=%s x=%d y=%d dx=%d dy=%d frame=%llu damage_rects=%d flushed_pixels=%llu moves=%llu\n",
            w->id, nx, ny, nx - old_x, ny - old_y,
            (unsigned long long)g_frames, rects,
            (unsigned long long)pixels, (unsigned long long)g_moves);
}


static void desktop_mouse_apply(int raw_dx, int raw_dy, int wheel, u32 buttons) {
    int old_x = g_mouse_x;
    int old_y = g_mouse_y;
    u32 old_buttons = g_mouse_buttons;
    int dx = raw_dx;
    int dy = raw_dy;
    int gain = 1;
    int nx;
    int ny;
    int moved;
    int pressed;
    int released;
    int side_action = 0;
    int side_target = -1;
    int side_nav = 0;
    int wheel_target = -1;
    int wheel_old_scroll = 0;
    int wheel_new_scroll = 0;
    int wheel_max_scroll = 0;
    u64 now;
    int click_target = DESKTOP_CLICK_NONE;
    int click_title = 0;
    int focus_target = -1;
    int focus_changed = 0;
    int raise_changed = 0;
    int drag_old_x = 0;
    int drag_old_y = 0;
    int drag_new_x = 0;
    int drag_new_y = 0;
    int drag_changed = 0;
    int drag_index = -1;
    DesktopWindow *drag_w = (DesktopWindow *)0;
    int resize_changed = 0;
    int resize_index = -1;
    DesktopWindow *resize_w = (DesktopWindow *)0;
    int resize_old_w = 0;
    int resize_old_h = 0;
    int resize_new_w = 0;
    int resize_new_h = 0;
    int btn_action = WIN_BTN_NONE;
    int btn_index = -1;
    int reopen_index = -1;
    int hide_focus_changed = 0;
    int old_focus = g_focus;
    const char *prev_focus_id = focus_id();
    int rects = 0;
    u64 pixels = 0;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;

    /* Cursor acceleration: motion events inside one short burst follow the
     * selected curve (burst 1x,1x,2x,2x,3x+; linear 1x,2x,3x+; off 1x) until
     * the burst goes quiet, a button changes, or the wheel turns. Single
     * moves after a pause stay 1:1. */
    if (wheel != 0 || (dx == 0 && dy == 0)) {
        g_mouse_burst = 0;
    } else {
        now = pit_ticks();
        if (g_mouse_last_tick == 0u ||
            (now - g_mouse_last_tick) > (u64)DESKTOP_ACCEL_WINDOW_TICKS) {
            g_mouse_burst = 0;
        }
        gain = accel_curve_gain(g_accel_curve, g_mouse_burst);
        dx *= gain;
        dy *= gain;
        g_mouse_burst++;
        g_mouse_last_tick = now;
        if (gain > 1) g_accel_events++;
        if ((u64)gain > g_max_gain) g_max_gain = (u64)gain;
    }
    nx = g_mouse_x + dx;
    ny = g_mouse_y + dy;

    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx >= g_screen_w) nx = g_screen_w - 1;
    if (ny >= g_screen_h) ny = g_screen_h - 1;
    moved = (nx != old_x || ny != old_y);
    pressed = ((old_buttons & MOUSE_BUTTON_LEFT) == 0u) &&
              ((buttons & MOUSE_BUTTON_LEFT) != 0u);
    released = ((old_buttons & MOUSE_BUTTON_LEFT) != 0u) &&
               ((buttons & MOUSE_BUTTON_LEFT) == 0u);
    if (!moved && wheel == 0 && buttons == old_buttons) return;

    g_mouse_x = nx;
    g_mouse_y = ny;
    g_mouse_buttons = buttons;
    g_mouse_events++;

    if (pressed) {
        int win = desktop_window_at(nx, ny);
        int dock = desktop_dock_button_at(nx, ny);

        g_drag_window = DESKTOP_DRAG_NONE;
        g_resize_window = DESKTOP_DRAG_NONE;
        if (win >= 0) {
            DesktopWindow *w = &g_windows[win];
            int btn = window_button_at(w, nx, ny);

            click_target = win;
            if (btn != WIN_BTN_NONE) {
                click_title = 1;
                btn_action = btn;
                btn_index = win;
                if (btn == WIN_BTN_MAX) focus_target = win;
            } else if (window_resize_hit(w, nx, ny)) {
                focus_target = win;
                g_resize_window = win;
                g_resize_off_x = (w->x + w->w) - nx;
                g_resize_off_y = (w->y + w->h) - ny;
            } else {
                click_title = window_title_hit(w, nx, ny);
                focus_target = win;
                if (click_title && !w->maximized) {
                    g_drag_window = win;
                    g_drag_off_x = nx - w->x;
                    g_drag_off_y = ny - w->y;
                }
            }
        } else if (dock >= 0) {
            click_target = DESKTOP_CLICK_DOCK_BASE + dock;
            focus_target = dock;
            if (!window_visible(dock)) reopen_index = dock;
        } else {
            click_target = DESKTOP_CLICK_DESKTOP;
        }
        g_clicks++;
    }
    if (released) {
        g_drag_window = DESKTOP_DRAG_NONE;
        g_resize_window = DESKTOP_DRAG_NONE;
    }

    /* 4th button = back, 5th button = forward: navigate the focus history on
     * the press edge only. Back/Forward move the current window onto the
     * opposite stack; a new focus change clears Forward. */
    if ((old_buttons & MOUSE_BUTTON_SIDE) == 0u &&
        (buttons & MOUSE_BUTTON_SIDE) != 0u) {
        side_action = 1;
    } else if ((old_buttons & MOUSE_BUTTON_EXTRA) == 0u &&
               (buttons & MOUSE_BUTTON_EXTRA) != 0u) {
        side_action = 2;
    }
    if (side_action != 0) {
        g_sides++;
        if (focus_target < 0) {
            int *from_stack = (side_action == 1) ? g_hist_back : g_hist_fwd;
            int *from_count = (side_action == 1) ? &g_hist_back_count :
                              &g_hist_fwd_count;
            int *to_stack = (side_action == 1) ? g_hist_fwd : g_hist_back;
            int *to_count = (side_action == 1) ? &g_hist_fwd_count :
                            &g_hist_back_count;

            side_target = history_pop_visible(from_stack, from_count);
            if (side_target >= 0) {
                if (window_visible(g_focus)) {
                    history_push(to_stack, to_count, g_focus);
                }
                focus_target = side_target;
                side_nav = 1;
            }
        }
    }

    if (g_drag_window >= 0 && (buttons & MOUSE_BUTTON_LEFT) != 0u && moved) {
        drag_index = g_drag_window;
        drag_w = &g_windows[drag_index];
        drag_old_x = drag_w->x;
        drag_old_y = drag_w->y;
        drag_new_x = nx - g_drag_off_x;
        drag_new_y = ny - g_drag_off_y;
        if (drag_new_x < 8) drag_new_x = 8;
        if (drag_new_x > g_screen_w - 8 - drag_w->w) {
            drag_new_x = g_screen_w - 8 - drag_w->w;
        }
        if (drag_new_y < g_panel_h + 2) drag_new_y = g_panel_h + 2;
        if (drag_new_y > g_screen_h - g_dock_h - 2 - drag_w->h) {
            drag_new_y = g_screen_h - g_dock_h - 2 - drag_w->h;
        }
        if (drag_new_x != drag_old_x || drag_new_y != drag_old_y) {
            drag_changed = 1;
        }
    }

    if (g_resize_window >= 0 && (buttons & MOUSE_BUTTON_LEFT) != 0u && moved) {
        int min_w, min_h, max_w, max_h;

        resize_index = g_resize_window;
        resize_w = &g_windows[resize_index];
        resize_old_w = resize_w->w;
        resize_old_h = resize_w->h;
        resize_new_w = nx + g_resize_off_x - resize_w->x;
        resize_new_h = ny + g_resize_off_y - resize_w->y;
        min_w = window_min_w(resize_w);
        min_h = window_min_h(resize_w);
        max_w = g_screen_w - 8 - resize_w->x;
        max_h = g_screen_h - g_dock_h - 2 - resize_w->y;
        if (min_w > max_w) min_w = max_w;
        if (min_h > max_h) min_h = max_h;
        if (resize_new_w < min_w) resize_new_w = min_w;
        if (resize_new_w > max_w) resize_new_w = max_w;
        if (resize_new_h < min_h) resize_new_h = min_h;
        if (resize_new_h > max_h) resize_new_h = max_h;
        if (resize_new_w != resize_old_w || resize_new_h != resize_old_h) {
            resize_changed = 1;
        }
    }

    /* Always damage old and new cursor rects: window rects do not always cover
     * the whole arrow (for example at the bottom-right resize grip). */
    if (moved) {
        damage_add(old_x, old_y, DESKTOP_CURSOR_W, DESKTOP_CURSOR_H);
        damage_add(nx, ny, DESKTOP_CURSOR_W, DESKTOP_CURSOR_H);
    }

    if (focus_target >= 0) {
        int was_top = (g_zorder[DESKTOP_WINDOW_COUNT - 1] == focus_target);
        if (focus_target != old_focus) {
            if (window_visible(old_focus)) {
                DesktopWindow *prev = &g_windows[old_focus];
                damage_add(prev->x, prev->y, prev->w, prev->h);
            }
            if (window_visible(focus_target)) {
                DesktopWindow *next = &g_windows[focus_target];
                damage_add(next->x, next->y, next->w, next->h);
            }
            if (window_visible(WIN_LAUNCHER)) {
                DesktopWindow *lw = &g_windows[WIN_LAUNCHER];
                damage_add(lw->x, lw->y, lw->w, lw->h);
            }
            damage_add(0, 0, g_screen_w, g_panel_h + 2);
            damage_add(0, g_screen_h - g_dock_h, g_screen_w, g_dock_h);
            focus_changed = 1;
            if (!side_nav) focus_history_record(old_focus, focus_target);
            if (!was_top) raise_changed = 1;
        } else if (!was_top) {
            DesktopWindow *w = &g_windows[focus_target];
            damage_add(w->x, w->y, w->w, w->h);
            raise_changed = 1;
        }
    }

    if (drag_changed) {
        drag_w = &g_windows[drag_index];
        damage_add(drag_old_x, drag_old_y, drag_w->w, drag_w->h);
        damage_add(drag_new_x, drag_new_y, drag_w->w, drag_w->h);
    }
    if (resize_changed) {
        resize_w = &g_windows[resize_index];
        damage_add(resize_w->x, resize_w->y, resize_old_w, resize_old_h);
        damage_add(resize_w->x, resize_w->y, resize_new_w, resize_new_h);
    }

    /* Wheel: scroll the topmost visible window under the cursor. Windows with
     * list content (Explorer, Settings) scroll one row per notch and clamp at
     * both ends; other windows report max_scroll=0 and no damage. */
    if (wheel != 0) {
        g_wheels++;
        wheel_target = desktop_window_at(nx, ny);
        if (wheel_target >= 0 && window_visible(wheel_target)) {
            DesktopWindow *ww = &g_windows[wheel_target];
            wheel_old_scroll = ww->scroll;
            wheel_new_scroll = wheel_old_scroll;
            wheel_max_scroll = window_max_scroll(ww);
            if (wheel_max_scroll > 0) {
                int ns = wheel_old_scroll - wheel;
                if (ns < 0) ns = 0;
                if (ns > wheel_max_scroll) ns = wheel_max_scroll;
                wheel_new_scroll = ns;
                if (ns != wheel_old_scroll) {
                    ww->scroll = ns;
                    g_scrolls++;
                    damage_add(ww->x, ww->y, ww->w, ww->h);
                }
            }
        }
    }

    if (focus_target >= 0) {
        if (focus_changed) {
            g_focus = focus_target;
            g_focus_changes++;
        }
        if (raise_changed) zorder_raise(focus_target);
    }
    if (drag_changed) {
        drag_w->x = drag_new_x;
        drag_w->y = drag_new_y;
        drag_w->norm_x = drag_new_x;
        drag_w->norm_y = drag_new_y;
        g_drags++;
    }
    if (resize_changed) {
        resize_w->w = resize_new_w;
        resize_w->h = resize_new_h;
        resize_w->norm_w = resize_new_w;
        resize_w->norm_h = resize_new_h;
        g_resizes++;
    }

    /* Window-control actions and dock reopen happen after focus/raise. */
    if (reopen_index >= 0) {
        DesktopWindow *w = &g_windows[reopen_index];

        w->minimized = 0;
        w->closed = 0;
        damage_add(w->x, w->y, w->w, w->h);
        damage_add(0, g_screen_h - g_dock_h, g_screen_w, g_dock_h);
        g_opens++;
    }
    if (btn_action == WIN_BTN_MIN || btn_action == WIN_BTN_CLOSE) {
        DesktopWindow *w = &g_windows[btn_index];

        damage_add(w->x, w->y, w->w, w->h);
        if (btn_action == WIN_BTN_MIN) {
            w->minimized = 1;
            g_minimizes++;
        } else {
            w->closed = 1;
            g_closes++;
        }
        damage_add(0, g_screen_h - g_dock_h, g_screen_w, g_dock_h);
        if (g_focus == btn_index) {
            int nf = topmost_visible(-1);
            if (nf >= 0) {
                DesktopWindow *nw = &g_windows[nf];
                damage_add(nw->x, nw->y, nw->w, nw->h);
            }
            if (window_visible(WIN_LAUNCHER)) {
                DesktopWindow *lw = &g_windows[WIN_LAUNCHER];
                damage_add(lw->x, lw->y, lw->w, lw->h);
            }
            if (nf >= 0) focus_history_record(btn_index, nf);
            g_focus = nf;
            g_focus_changes++;
            hide_focus_changed = 1;
            damage_add(0, 0, g_screen_w, g_panel_h + 2);
        }
    }
    if (btn_action == WIN_BTN_MAX && btn_index >= 0) {
        DesktopWindow *w = &g_windows[btn_index];

        if (!w->maximized) {
            int wx, wy, ww, wh;

            w->norm_x = w->x;
            w->norm_y = w->y;
            w->norm_w = w->w;
            w->norm_h = w->h;
            damage_add(w->x, w->y, w->w, w->h);
            window_work_area(&wx, &wy, &ww, &wh);
            w->x = wx;
            w->y = wy;
            w->w = ww;
            w->h = wh;
            w->maximized = 1;
            damage_add(w->x, w->y, w->w, w->h);
            g_maximizes++;
        } else {
            damage_add(w->x, w->y, w->w, w->h);
            w->x = w->norm_x;
            w->y = w->norm_y;
            w->w = w->norm_w;
            w->h = w->norm_h;
            w->maximized = 0;
            damage_add(w->x, w->y, w->w, w->h);
            g_restores++;
        }
    }

    if (g_damage_count > 0) {
        pixels = desktop_present_frame(&rects);
        if (pixels == 0u || pixels > full_pixels || !desktop_cursor_check()) {
            g_bad++;
        }
    }

    if (click_target != DESKTOP_CLICK_NONE) {
        char dock_name[24];
        const char *target;

        if (click_target >= DESKTOP_CLICK_DOCK_BASE) {
            yee_format(dock_name, sizeof(dock_name), "dock:%s",
                       g_windows[click_target - DESKTOP_CLICK_DOCK_BASE].id);
            target = dock_name;
        } else if (click_target >= 0) {
            target = g_windows[click_target].id;
        } else {
            target = "desktop";
        }
        kprintf("YEEYEEOS_DESKTOP_CLICK target=%s x=%d y=%d title=%d focus=%s frame=%llu damage_rects=%d flushed_pixels=%llu clicks=%llu\n",
                target, nx, ny, click_title, focus_id(),
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_clicks);
    }
    if (focus_changed || hide_focus_changed) {
        kprintf("YEEYEEOS_DESKTOP_FOCUS prev=%s current=%s window=%d frame=%llu damage_rects=%d flushed_pixels=%llu focus_changes=%llu\n",
                prev_focus_id, focus_id(), g_focus,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels,
                (unsigned long long)g_focus_changes);
    } else if (raise_changed) {
        kprintf("YEEYEEOS_DESKTOP_RAISE window=%s frame=%llu damage_rects=%d flushed_pixels=%llu\n",
                focus_id(), (unsigned long long)g_frames, rects,
                (unsigned long long)pixels);
    }
    if (drag_changed) {
        kprintf("YEEYEEOS_DESKTOP_DRAG window=%s x=%d y=%d dx=%d dy=%d frame=%llu damage_rects=%d flushed_pixels=%llu drags=%llu\n",
                drag_w->id, drag_new_x, drag_new_y,
                drag_new_x - drag_old_x, drag_new_y - drag_old_y,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_drags);
    }
    if (resize_changed) {
        kprintf("YEEYEEOS_DESKTOP_RESIZE window=%s x=%d y=%d w=%d h=%d dw=%d dh=%d frame=%llu damage_rects=%d flushed_pixels=%llu resizes=%llu\n",
                resize_w->id, resize_w->x, resize_w->y, resize_w->w, resize_w->h,
                resize_new_w - resize_old_w, resize_new_h - resize_old_h,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_resizes);
    }
    if (btn_action == WIN_BTN_MIN) {
        DesktopWindow *w = &g_windows[btn_index];
        kprintf("YEEYEEOS_DESKTOP_MINIMIZE window=%s frame=%llu damage_rects=%d flushed_pixels=%llu focus=%s minimized=%llu\n",
                w->id, (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, focus_id(),
                (unsigned long long)g_minimizes);
    } else if (btn_action == WIN_BTN_MAX && btn_index >= 0) {
        DesktopWindow *w = &g_windows[btn_index];
        if (w->maximized) {
            kprintf("YEEYEEOS_DESKTOP_MAXIMIZE window=%s x=%d y=%d w=%d h=%d frame=%llu damage_rects=%d flushed_pixels=%llu focus=%s maximized=%llu\n",
                    w->id, w->x, w->y, w->w, w->h,
                    (unsigned long long)g_frames, rects,
                    (unsigned long long)pixels, focus_id(),
                    (unsigned long long)g_maximizes);
        } else {
            kprintf("YEEYEEOS_DESKTOP_RESTORE window=%s x=%d y=%d w=%d h=%d frame=%llu damage_rects=%d flushed_pixels=%llu focus=%s restores=%llu\n",
                    w->id, w->x, w->y, w->w, w->h,
                    (unsigned long long)g_frames, rects,
                    (unsigned long long)pixels, focus_id(),
                    (unsigned long long)g_restores);
        }
    } else if (btn_action == WIN_BTN_CLOSE) {
        DesktopWindow *w = &g_windows[btn_index];
        kprintf("YEEYEEOS_DESKTOP_CLOSE window=%s frame=%llu damage_rects=%d flushed_pixels=%llu focus=%s closed=%llu\n",
                w->id, (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, focus_id(),
                (unsigned long long)g_closes);
    }
    if (reopen_index >= 0) {
        DesktopWindow *w = &g_windows[reopen_index];
        kprintf("YEEYEEOS_DESKTOP_OPEN window=%s state=%s x=%d y=%d w=%d h=%d frame=%llu damage_rects=%d flushed_pixels=%llu opens=%llu\n",
                w->id, w->maximized ? "maximized" : "normal",
                w->x, w->y, w->w, w->h,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_opens);
    }
    if (side_action != 0) {
        kprintf("YEEYEEOS_DESKTOP_SIDE button=%s target=%s frame=%llu damage_rects=%d flushed_pixels=%llu sides=%llu hist_back=%d hist_forward=%d\n",
                side_action == 1 ? "back" : "forward",
                side_target >= 0 ? g_windows[side_target].id : "none",
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_sides,
                g_hist_back_count, g_hist_fwd_count);
    }
    if (wheel != 0) {
        kprintf("YEEYEEOS_DESKTOP_WHEEL target=%s scroll=%d max_scroll=%d delta=%d frame=%llu damage_rects=%d flushed_pixels=%llu wheels=%llu scrolls=%llu\n",
                wheel_target >= 0 ? g_windows[wheel_target].id : "none",
                wheel_new_scroll, wheel_max_scroll,
                wheel_new_scroll - wheel_old_scroll,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_wheels,
                (unsigned long long)g_scrolls);
    }
    kprintf("YEEYEEOS_DESKTOP_MOUSE x=%d y=%d dx=%d dy=%d buttons=%u frame=%llu damage_rects=%d flushed_pixels=%llu mouse_events=%llu raw_dx=%d raw_dy=%d gain=%d wheel=%d\n",
            nx, ny, nx - old_x, ny - old_y, (unsigned)buttons,
            (unsigned long long)g_frames, rects,
            (unsigned long long)pixels, (unsigned long long)g_mouse_events,
            raw_dx, raw_dy, gain, wheel);
}

/* C key: cycle the acceleration curve burst -> linear -> off -> burst,
 * redraw the Settings window (its ACCEL CURVE row changes) when visible,
 * and start a fresh motion burst under the new curve. */
static void desktop_cycle_accel_curve(void) {
    int prev = g_accel_curve;
    int rects = 0;
    u64 pixels = 0;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;

    g_accel_curve = (g_accel_curve + 1) % DESKTOP_ACCEL_CURVE_COUNT;
    g_accel_cycles++;
    g_mouse_burst = 0;
    g_mouse_last_tick = 0u;
    if (window_visible(WIN_SETTINGS)) {
        DesktopWindow *w = &g_windows[WIN_SETTINGS];
        damage_add(w->x, w->y, w->w, w->h);
        pixels = desktop_present_frame(&rects);
        if (pixels == 0u || pixels > full_pixels || !desktop_cursor_check()) {
            g_bad++;
        }
    }
    kprintf("YEEYEEOS_DESKTOP_ACCEL prev=%s current=%s frame=%llu damage_rects=%d flushed_pixels=%llu accel_cycles=%llu\n",
            accel_curve_name(prev), accel_curve_name(g_accel_curve),
            (unsigned long long)g_frames, rects,
            (unsigned long long)pixels,
            (unsigned long long)g_accel_cycles);
}

/* Parse the optional `accel=off|burst|linear` argument to the desktop
 * command; anything else keeps the default burst curve. */
static int parse_accel_curve(const char *args) {
    const char *p;

    if (args == (const char *)0) return DESKTOP_ACCEL_BURST;
    for (p = args; *p != '\0'; p++) {
        if (strncmp(p, "accel=linear", 6) == 0 &&
            strncmp(p + 6, "linear", 6) == 0) {
            return DESKTOP_ACCEL_LINEAR;
        }
        if (strncmp(p, "accel=off", 6) == 0 &&
            strncmp(p + 6, "off", 3) == 0) {
            return DESKTOP_ACCEL_OFF;
        }
        if (strncmp(p, "accel=burst", 6) == 0 &&
            strncmp(p + 6, "burst", 5) == 0) {
            return DESKTOP_ACCEL_BURST;
        }
    }
    return DESKTOP_ACCEL_BURST;
}

int desktop_run_preview(const char *args) {
    u64 full_pixels;
    u64 free_before;
    u64 free_after;
    u64 initial_pixels;
    int initial_rects = 0;
    int initial_pixcheck = 0;
    int result = 0;
    int i;

    g_fb_screen = (YeeScreen *)0;
    g_backing_phys = 0u;
    g_backing_pages = 0u;
    g_damage_count = 0;
    g_focus = 0;
    g_frames = 0u;
    g_moves = 0u;
    g_focus_changes = 0u;
    g_total_rects = 0u;
    g_total_flushed = 0u;
    g_bad = 0u;
    g_mouse_buttons = 0u;
    g_drag_window = DESKTOP_DRAG_NONE;
    g_drag_off_x = 0;
    g_drag_off_y = 0;
    g_resize_window = DESKTOP_DRAG_NONE;
    g_resize_off_x = 0;
    g_resize_off_y = 0;
    g_mouse_events = 0u;
    g_clicks = 0u;
    g_drags = 0u;
    g_minimizes = 0u;
    g_maximizes = 0u;
    g_restores = 0u;
    g_closes = 0u;
    g_opens = 0u;
    g_resizes = 0u;
    g_raster_pixels = 0u;
    g_raster_check = 0;
    g_mouse_burst = 0;
    g_mouse_last_tick = 0u;
    g_wheels = 0u;
    g_scrolls = 0u;
    g_sides = 0u;
    g_accel_events = 0u;
    g_max_gain = 0u;
    g_accel_curve = parse_accel_curve(args);
    g_accel_cycles = 0u;
    g_hist_back_count = 0;
    g_hist_fwd_count = 0;
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) g_zorder[i] = i;
    mouse_flush_events();

    free_before = pmm_free_pages_count();
    if (desktop_init() != 0) {
        kprintf("YEEYEEOS_DESKTOP result=FAIL windows=0 frames=0 moves=0 focus_changes=0 rects_total=0 flushed_pixels=0 full_pixels=0 free_before=%llu free_after=%llu pixcheck=fail bad=1 mouse_events=0 clicks=0 drags=0 minimizes=0 maximizes=0 restores=0 closes=0 opens=0 resizes=0 raster_pixels=0 rastercheck=fail wheels=0 scrolls=0 sides=0 accel_events=0 max_gain=0 curve=%s accel_cycles=0\n",
                (unsigned long long)free_before,
                (unsigned long long)pmm_free_pages_count(),
                accel_curve_name(g_accel_curve));
        return 0;
    }

    g_panel_h = (g_screen_h >= 600) ? 40 : 28;
    g_dock_h = (g_screen_h >= 600) ? 72 : 48;
    g_mouse_x = g_screen_w / 2;
    g_mouse_y = g_screen_h / 2;
    full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;
    desktop_reset_windows();
    damage_add(0, 0, g_screen_w, g_screen_h);
    initial_pixels = desktop_present_frame(&initial_rects);
    initial_pixcheck = desktop_pixel_check();
    if (initial_pixels != full_pixels || initial_rects != 1 ||
        initial_pixcheck == 0) {
        g_bad++;
    }
    kprintf("YEEYEEOS_DESKTOP_ENTER mode=preview windows=%d width=%d height=%d panel=%d dock=%d backbuffer=0x%llx bytes=%llu free_before=%llu mouse=%s accel=%s\n",
            DESKTOP_WINDOW_COUNT, g_screen_w, g_screen_h,
            g_panel_h, g_dock_h, (unsigned long long)g_backing_phys,
            (unsigned long long)(g_backing_pages * YEE_PAGE_SIZE),
            (unsigned long long)free_before,
            mouse_is_enabled() ? "ready" : "off",
            accel_curve_name(g_accel_curve));
    kprintf("YEEYEEOS_DESKTOP_FRAME kind=initial frame=%llu damage_rects=%d flushed_pixels=%llu full_pixels=%llu pixcheck=%s\n",
            (unsigned long long)g_frames, initial_rects,
            (unsigned long long)initial_pixels,
            (unsigned long long)full_pixels,
            initial_pixcheck ? "ok" : "fail");

    for (;;) {
        MouseEvent mev;
        int c;

        if (mouse_get_event(&mev)) {
            desktop_mouse_apply(mev.dx, mev.dy, mev.wheel, (u32)mev.buttons);
            continue;
        }
        c = keyboard_getchar();
        if (c >= 0) {
            if (c == 27) break;
            if (c == '\t') {
                desktop_focus_step(1);
            } else if (c >= '1' && c <= '4') {
                desktop_focus_window(c - '1', 1);
            } else if (c == 'w' || c == 'W') {
                desktop_move_window(0, -16);
            } else if (c == 's' || c == 'S') {
                desktop_move_window(0, 16);
            } else if (c == 'a' || c == 'A') {
                desktop_move_window(-16, 0);
            } else if (c == 'd' || c == 'D') {
                desktop_move_window(16, 0);
            } else if (c == 'c' || c == 'C') {
                desktop_cycle_accel_curve();
            }
            continue;
        }
        /* Wait for the next keyboard or mouse IRQ. */
        hlt();
    }

    /* Drop any keys or mouse events queued in the same burst as ESC. */
    while (keyboard_getchar() >= 0) {
    }
    mouse_flush_events();

    /* Verify the incrementally rasterized backbuffer against a full-scene
     * redraw: the pixel checksums must match. */
    {
        u64 incremental = desktop_backbuffer_checksum();
        yee_clear_clip(&g_bb_screen);
        render_scene();
        g_raster_check = (desktop_backbuffer_checksum() == incremental) ? 1 : 0;
    }
    if (!g_raster_check) g_bad++;

    desktop_release();
    free_after = pmm_free_pages_count();
    if (free_after != free_before) g_bad++;
    result = (g_bad == 0u && g_frames > 0u && initial_pixcheck != 0) ? 1 : 0;
    kprintf("YEEYEEOS_DESKTOP result=%s windows=%d frames=%llu moves=%llu focus_changes=%llu rects_total=%llu flushed_pixels=%llu full_pixels=%llu free_before=%llu free_after=%llu pixcheck=%s bad=%llu mouse_events=%llu clicks=%llu drags=%llu minimizes=%llu maximizes=%llu restores=%llu closes=%llu opens=%llu resizes=%llu raster_pixels=%llu rastercheck=%s wheels=%llu scrolls=%llu sides=%llu accel_events=%llu max_gain=%llu curve=%s accel_cycles=%llu\n",
            result ? "PASS" : "FAIL", DESKTOP_WINDOW_COUNT,
            (unsigned long long)g_frames,
            (unsigned long long)g_moves,
            (unsigned long long)g_focus_changes,
            (unsigned long long)g_total_rects,
            (unsigned long long)g_total_flushed,
            (unsigned long long)full_pixels,
            (unsigned long long)free_before,
            (unsigned long long)free_after,
            initial_pixcheck ? "ok" : "fail",
            (unsigned long long)g_bad,
            (unsigned long long)g_mouse_events,
            (unsigned long long)g_clicks,
            (unsigned long long)g_drags,
            (unsigned long long)g_minimizes,
            (unsigned long long)g_maximizes,
            (unsigned long long)g_restores,
            (unsigned long long)g_closes,
            (unsigned long long)g_opens,
            (unsigned long long)g_resizes,
            (unsigned long long)g_raster_pixels,
            g_raster_check ? "ok" : "fail",
            (unsigned long long)g_wheels,
            (unsigned long long)g_scrolls,
            (unsigned long long)g_sides,
            (unsigned long long)g_accel_events,
            (unsigned long long)g_max_gain,
            accel_curve_name(g_accel_curve),
            (unsigned long long)g_accel_cycles);
    return result;
}
