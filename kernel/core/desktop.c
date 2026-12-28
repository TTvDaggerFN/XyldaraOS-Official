/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYee Desktop preview: a kernel-mode software compositor and keyboard +
 * mouse window manager for the 0.4.0 graphics milestone. The compositor
 * renders the whole scene into a PMM-backed 32-bit pixel backbuffer, records
 * damaged rectangles, and copies only those rectangles to the real GOP
 * framebuffer. The four windows (Shell, Launcher, Explorer, Settings) are
 * previews, not full applications. TAB/1-4 change focus, WASD moves the
 * focused window, the PS/2 mouse moves the cursor, clicks focus/raise a
 * window or dock tile, dragging a title bar moves a window, and ESC returns
 * to the kernel console.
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
    int kind;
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
    yee_format(focus, sizeof(focus), "FOCUS: %s", g_windows[g_focus].tag);
    yee_text(&g_bb_screen, title_end + 28, label_y, focus, YEE_C_GREEN, 1);
    yee_text_right(&g_bb_screen, g_screen_w - 20, label_y,
                   "MOUSE DRAG  TAB FOCUS  WASD MOVE  ESC EXIT", YEE_C_MUTED, 1);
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
                       "SOFTWARE COMPOSITOR + MOUSE", YEE_C_DIM, 1);
    }
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        int bx = start + i * (btn_w + 16);
        int focused = (i == g_focus);
        yee_fill_rect(&g_bb_screen, bx, by, btn_w, btn_h,
                      focused ? YEE_C_PANEL2 : YEE_C_PANEL);
        yee_rect(&g_bb_screen, bx, by, btn_w, btn_h,
                 focused ? YEE_C_GREEN : YEE_C_LINE);
        yee_fill_rect(&g_bb_screen, bx + 10, by + btn_h / 2 - 4, 8, 8,
                      g_windows[i].accent);
        yee_text(&g_bb_screen, bx + 26, by + (btn_h - 8) / 2,
                 g_windows[i].tag, focused ? YEE_C_WHITE : YEE_C_MUTED, 1);
    }
}

static void render_shell_content(const DesktopWindow *w, int y0) {
    static const char *lines[] = {
        "yee> desktop",
        "YeeYeeOS 0.3.0 // Down South",
        "YeeYee Desktop 0.4.0 preview",
        "Compositor: software pixel backbuffer",
        "Damage: tracked rectangles",
        "Input: keyboard + PS/2 mouse",
        "Click focus  drag title  ESC exit",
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
        int focused = (i == g_focus);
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

static void render_explorer_content(const DesktopWindow *w, int y0) {
    static const char *side[] = {"HOME", "SYSTEM", "APPS", "TRASH"};
    int x = w->x + 14;
    int bw = w->w - 28;
    int bh = w->h - (y0 - w->y) - 12;
    int side_w = bw * 28 / 100;
    int mx;
    int i;

    if (side_w < 88) side_w = 88;
    yee_fill_rect(&g_bb_screen, x, y0, side_w, bh, YEE_C_PANEL2);
    yee_rect(&g_bb_screen, x, y0, side_w, bh, YEE_C_LINE);
    for (i = 0; i < (int)ARRAY_SIZE(side); i++) {
        yee_text(&g_bb_screen, x + 10, y0 + 12 + i * 20, side[i],
                 i == 0 ? YEE_C_GREEN : YEE_C_MUTED, 1);
    }
    mx = x + side_w + 16;
    yee_text(&g_bb_screen, mx, y0 + 10, "EXPLORER PREVIEW", YEE_C_GOLD, 1);
    yee_text(&g_bb_screen, mx, y0 + 30, "No filesystem mounted yet.",
             YEE_C_WHITE, 1);
    yee_text(&g_bb_screen, mx, y0 + 48, "YeeYeeFS is a later milestone.",
             YEE_C_MUTED, 1);
    yee_text(&g_bb_screen, mx, y0 + 68, "This preview shows window",
             YEE_C_MUTED, 1);
    yee_text(&g_bb_screen, mx, y0 + 86, "compositing and damage tracking.",
             YEE_C_MUTED, 1);
}

static void render_settings_content(const DesktopWindow *w, int y0) {
    char display[32];
    const char *labels[6] = {
        "DISPLAY", "COMPOSITOR", "DAMAGE", "THEME", "ACCENT", "INPUT"
    };
    const char *values[6];
    int i;
    int x = w->x + 16;

    yee_format(display, sizeof(display), "%ux%u",
               (unsigned)g_screen_w, (unsigned)g_screen_h);
    values[0] = display;
    values[1] = "SOFTWARE BACKBUFFER";
    values[2] = "DIRTY RECTANGLES";
    values[3] = "MATTE BLACK";
    values[4] = "ELECTRIC GREEN + GOLD";
    values[5] = "KEYBOARD + MOUSE";

    for (i = 0; i < 6; i++) {
        int y = y0 + i * 21;
        yee_text(&g_bb_screen, x, y, labels[i], YEE_C_MUTED, 1);
        yee_text_right(&g_bb_screen, w->x + w->w - 16, y, values[i],
                       i == 0 ? YEE_C_GREEN : YEE_C_WHITE, 1);
        yee_fill_rect(&g_bb_screen, x, y + 14, w->w - 32, 1, YEE_C_LINE);
    }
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
    yee_fill_rect(&g_bb_screen, w->x + w->w - 20,
                  w->y + 2 + (title_h - 8) / 2, 8, 8,
                  focused ? YEE_C_BLACK : YEE_C_DIM);

    y0 = w->y + 2 + title_h + 12;
    if (w->kind == WIN_SHELL) render_shell_content(w, y0);
    else if (w->kind == WIN_LAUNCHER) render_launcher_content(w, y0);
    else if (w->kind == WIN_EXPLORER) render_explorer_content(w, y0);
    else render_settings_content(w, y0);
}

static void render_scene(void) {
    int i;

    render_background();
    render_top_bar();
    render_dock();
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) {
        int idx = g_zorder[i];
        render_window(&g_windows[idx], idx);
    }
    render_cursor();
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
    int rects = 0;
    u64 pixels;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;
    int old_focus = g_focus;
    int focus_changed;
    int raise_changed;

    if (index < 0 || index >= DESKTOP_WINDOW_COUNT) return;
    focus_changed = (index != old_focus);
    raise_changed = raise && (g_zorder[DESKTOP_WINDOW_COUNT - 1] != index);
    if (!focus_changed && !raise_changed) return;

    prev = &g_windows[old_focus];
    next = &g_windows[index];
    if (focus_changed) {
        damage_add(prev->x, prev->y, prev->w, prev->h);
        damage_add(next->x, next->y, next->w, next->h);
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
    }
    render_scene();
    pixels = desktop_flush_frame(&rects);
    if (pixels == 0u || pixels > full_pixels || !desktop_cursor_check()) {
        g_bad++;
    }
    if (focus_changed) {
        kprintf("YEEYEEOS_DESKTOP_FOCUS prev=%s current=%s window=%d frame=%llu damage_rects=%d flushed_pixels=%llu focus_changes=%llu\n",
                prev->id, next->id, index, (unsigned long long)g_frames,
                rects, (unsigned long long)pixels,
                (unsigned long long)g_focus_changes);
    } else {
        kprintf("YEEYEEOS_DESKTOP_RAISE window=%s frame=%llu damage_rects=%d flushed_pixels=%llu\n",
                next->id, (unsigned long long)g_frames, rects,
                (unsigned long long)pixels);
    }
}

static void desktop_move_window(int dx, int dy) {
    DesktopWindow *w = &g_windows[g_focus];
    int old_x = w->x;
    int old_y = w->y;
    int nx = w->x + dx;
    int ny = w->y + dy;
    int min_x = 8;
    int max_x = g_screen_w - 8 - w->w;
    int min_y = g_panel_h + 2;
    int max_y = g_screen_h - g_dock_h - 2 - w->h;
    int rects = 0;
    u64 pixels;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;

    if (nx < min_x) nx = min_x;
    if (nx > max_x) nx = max_x;
    if (ny < min_y) ny = min_y;
    if (ny > max_y) ny = max_y;
    if (nx == old_x && ny == old_y) return;

    damage_add(old_x, old_y, w->w, w->h);
    damage_add(nx, ny, w->w, w->h);
    w->x = nx;
    w->y = ny;
    g_moves++;
    render_scene();
    pixels = desktop_flush_frame(&rects);
    if (pixels == 0u || pixels > full_pixels || !desktop_cursor_check()) {
        g_bad++;
    }
    kprintf("YEEYEEOS_DESKTOP_MOVE window=%s x=%d y=%d dx=%d dy=%d frame=%llu damage_rects=%d flushed_pixels=%llu moves=%llu\n",
            w->id, nx, ny, nx - old_x, ny - old_y,
            (unsigned long long)g_frames, rects,
            (unsigned long long)pixels, (unsigned long long)g_moves);
}

static void desktop_mouse_apply(int dx, int dy, u32 buttons) {
    int old_x = g_mouse_x;
    int old_y = g_mouse_y;
    u32 old_buttons = g_mouse_buttons;
    int nx = g_mouse_x + dx;
    int ny = g_mouse_y + dy;
    int moved;
    int pressed;
    int released;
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
    int old_focus = g_focus;
    int rects = 0;
    u64 pixels = 0;
    u64 full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;

    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx >= g_screen_w) nx = g_screen_w - 1;
    if (ny >= g_screen_h) ny = g_screen_h - 1;
    moved = (nx != old_x || ny != old_y);
    pressed = ((old_buttons & MOUSE_BUTTON_LEFT) == 0u) &&
              ((buttons & MOUSE_BUTTON_LEFT) != 0u);
    released = ((old_buttons & MOUSE_BUTTON_LEFT) != 0u) &&
               ((buttons & MOUSE_BUTTON_LEFT) == 0u);
    if (!moved && buttons == old_buttons) return;

    g_mouse_x = nx;
    g_mouse_y = ny;
    g_mouse_buttons = buttons;
    g_mouse_events++;

    if (pressed) {
        int win = desktop_window_at(nx, ny);
        int dock = desktop_dock_button_at(nx, ny);

        g_drag_window = DESKTOP_DRAG_NONE;
        if (win >= 0) {
            DesktopWindow *w = &g_windows[win];
            click_target = win;
            click_title = window_title_hit(w, nx, ny);
            focus_target = win;
            if (click_title) {
                g_drag_window = win;
                g_drag_off_x = nx - w->x;
                g_drag_off_y = ny - w->y;
            }
        } else if (dock >= 0) {
            click_target = DESKTOP_CLICK_DOCK_BASE + dock;
            focus_target = dock;
        } else {
            click_target = DESKTOP_CLICK_DESKTOP;
        }
        g_clicks++;
    }
    if (released) {
        g_drag_window = DESKTOP_DRAG_NONE;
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

    /* Cursor movement damage; while dragging, the window rects carry it. */
    if (moved && !drag_changed) {
        damage_add(old_x, old_y, DESKTOP_CURSOR_W, DESKTOP_CURSOR_H);
        damage_add(nx, ny, DESKTOP_CURSOR_W, DESKTOP_CURSOR_H);
    }

    if (focus_target >= 0) {
        int was_top = (g_zorder[DESKTOP_WINDOW_COUNT - 1] == focus_target);
        if (focus_target != old_focus) {
            DesktopWindow *prev = &g_windows[old_focus];
            DesktopWindow *next = &g_windows[focus_target];
            damage_add(prev->x, prev->y, prev->w, prev->h);
            damage_add(next->x, next->y, next->w, next->h);
            damage_add(0, 0, g_screen_w, g_panel_h + 2);
            damage_add(0, g_screen_h - g_dock_h, g_screen_w, g_dock_h);
            focus_changed = 1;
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
        g_drags++;
    }

    if (g_damage_count > 0) {
        render_scene();
        pixels = desktop_flush_frame(&rects);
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
                target, nx, ny, click_title, g_windows[g_focus].id,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_clicks);
    }
    if (focus_changed) {
        kprintf("YEEYEEOS_DESKTOP_FOCUS prev=%s current=%s window=%d frame=%llu damage_rects=%d flushed_pixels=%llu focus_changes=%llu\n",
                g_windows[old_focus].id, g_windows[g_focus].id, g_focus,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels,
                (unsigned long long)g_focus_changes);
    } else if (raise_changed) {
        kprintf("YEEYEEOS_DESKTOP_RAISE window=%s frame=%llu damage_rects=%d flushed_pixels=%llu\n",
                g_windows[g_focus].id, (unsigned long long)g_frames, rects,
                (unsigned long long)pixels);
    }
    if (drag_changed) {
        kprintf("YEEYEEOS_DESKTOP_DRAG window=%s x=%d y=%d dx=%d dy=%d frame=%llu damage_rects=%d flushed_pixels=%llu drags=%llu\n",
                drag_w->id, drag_new_x, drag_new_y,
                drag_new_x - drag_old_x, drag_new_y - drag_old_y,
                (unsigned long long)g_frames, rects,
                (unsigned long long)pixels, (unsigned long long)g_drags);
    }
    kprintf("YEEYEEOS_DESKTOP_MOUSE x=%d y=%d dx=%d dy=%d buttons=%u frame=%llu damage_rects=%d flushed_pixels=%llu mouse_events=%llu\n",
            nx, ny, nx - old_x, ny - old_y, (unsigned)buttons,
            (unsigned long long)g_frames, rects,
            (unsigned long long)pixels, (unsigned long long)g_mouse_events);
}

int desktop_run_preview(void) {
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
    g_mouse_events = 0u;
    g_clicks = 0u;
    g_drags = 0u;
    for (i = 0; i < DESKTOP_WINDOW_COUNT; i++) g_zorder[i] = i;
    mouse_flush_events();

    free_before = pmm_free_pages_count();
    if (desktop_init() != 0) {
        kprintf("YEEYEEOS_DESKTOP result=FAIL windows=0 frames=0 moves=0 focus_changes=0 rects_total=0 flushed_pixels=0 full_pixels=0 free_before=%llu free_after=%llu pixcheck=fail bad=1 mouse_events=0 clicks=0 drags=0\n",
                (unsigned long long)free_before,
                (unsigned long long)pmm_free_pages_count());
        return 0;
    }

    g_panel_h = (g_screen_h >= 600) ? 40 : 28;
    g_dock_h = (g_screen_h >= 600) ? 72 : 48;
    g_mouse_x = g_screen_w / 2;
    g_mouse_y = g_screen_h / 2;
    full_pixels = (u64)(u32)g_screen_w * (u64)(u32)g_screen_h;
    desktop_reset_windows();
    render_scene();
    damage_add(0, 0, g_screen_w, g_screen_h);
    initial_pixels = desktop_flush_frame(&initial_rects);
    initial_pixcheck = desktop_pixel_check();
    if (initial_pixels != full_pixels || initial_rects != 1 ||
        initial_pixcheck == 0) {
        g_bad++;
    }
    kprintf("YEEYEEOS_DESKTOP_ENTER mode=preview windows=%d width=%d height=%d panel=%d dock=%d backbuffer=0x%llx bytes=%llu free_before=%llu mouse=%s\n",
            DESKTOP_WINDOW_COUNT, g_screen_w, g_screen_h,
            g_panel_h, g_dock_h, (unsigned long long)g_backing_phys,
            (unsigned long long)(g_backing_pages * YEE_PAGE_SIZE),
            (unsigned long long)free_before,
            mouse_is_enabled() ? "ready" : "off");
    kprintf("YEEYEEOS_DESKTOP_FRAME kind=initial frame=%llu damage_rects=%d flushed_pixels=%llu full_pixels=%llu pixcheck=%s\n",
            (unsigned long long)g_frames, initial_rects,
            (unsigned long long)initial_pixels,
            (unsigned long long)full_pixels,
            initial_pixcheck ? "ok" : "fail");

    for (;;) {
        MouseEvent mev;
        int c;

        if (mouse_get_event(&mev)) {
            desktop_mouse_apply(mev.dx, mev.dy, (u32)mev.buttons);
            continue;
        }
        c = keyboard_getchar();
        if (c >= 0) {
            if (c == 27) break;
            if (c == '\t') {
                desktop_focus_window((g_focus + 1) % DESKTOP_WINDOW_COUNT, 1);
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

    desktop_release();
    free_after = pmm_free_pages_count();
    if (free_after != free_before) g_bad++;
    result = (g_bad == 0u && g_frames > 0u && initial_pixcheck != 0) ? 1 : 0;
    kprintf("YEEYEEOS_DESKTOP result=%s windows=%d frames=%llu moves=%llu focus_changes=%llu rects_total=%llu flushed_pixels=%llu full_pixels=%llu free_before=%llu free_after=%llu pixcheck=%s bad=%llu mouse_events=%llu clicks=%llu drags=%llu\n",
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
            (unsigned long long)g_drags);
    return result;
}
