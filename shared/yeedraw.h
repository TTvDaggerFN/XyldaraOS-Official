/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Shared framebuffer drawing helpers for the bootloader and kernel.
 * The colour API uses 0x00BBGGRR packed RGB values created with yee_rgb().
 */
#ifndef YEE_DRAW_H
#define YEE_DRAW_H

#include <stdint.h>
#include "bootinfo.h"
#include "font8x8_basic.h"

typedef struct {
    BootInfo *bi;
    volatile uint8_t *base;
    int clip_x;
    int clip_y;
    int clip_w;
    int clip_h;
} YeeScreen;

static inline uint32_t yee_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
}

#define YEE_C_BLACK    yee_rgb(11, 13, 12)
#define YEE_C_CHARCOAL yee_rgb(27, 31, 30)
#define YEE_C_PANEL    yee_rgb(20, 24, 23)
#define YEE_C_PANEL2   yee_rgb(31, 37, 35)
#define YEE_C_LINE     yee_rgb(48, 57, 53)
#define YEE_C_GREEN    yee_rgb(60, 255, 80)
#define YEE_C_GREEN_D  yee_rgb(24, 116, 46)
#define YEE_C_GOLD     yee_rgb(212, 175, 55)
#define YEE_C_GOLD_D   yee_rgb(108, 86, 28)
#define YEE_C_WHITE    yee_rgb(236, 242, 238)
#define YEE_C_MUTED    yee_rgb(139, 152, 146)
#define YEE_C_DIM      yee_rgb(84, 96, 90)
#define YEE_C_RED      yee_rgb(255, 77, 77)
#define YEE_C_RED_D    yee_rgb(92, 20, 20)

static inline uint32_t yee_mask_component(uint32_t mask, uint8_t value) {
    unsigned shift = 0;
    unsigned width = 0;
    uint32_t m;

    if (mask == 0u) {
        return 0u;
    }
    m = mask;
    while ((m & 1u) == 0u) {
        m >>= 1;
        shift++;
    }
    while ((m & 1u) != 0u) {
        m >>= 1;
        width++;
    }
    if (width >= 32u) {
        return ((uint32_t)value << shift) & mask;
    }
    {
        uint32_t max = (1u << width) - 1u;
        uint32_t scaled = ((uint32_t)value * max + 127u) / 255u;
        return (scaled << shift) & mask;
    }
}

static inline uint32_t yee_fb_convert(const BootInfo *bi, uint32_t rgb) {
    uint8_t r = (uint8_t)(rgb & 0xFFu);
    uint8_t g = (uint8_t)((rgb >> 8) & 0xFFu);
    uint8_t b = (uint8_t)((rgb >> 16) & 0xFFu);

    switch (bi->fb_format) {
    case YEE_FB_FORMAT_RGBX:
        return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
    case YEE_FB_FORMAT_BGRX:
        return (uint32_t)b | ((uint32_t)g << 8) | ((uint32_t)r << 16);
    case YEE_FB_FORMAT_BITMASK:
        return yee_mask_component(bi->fb_red_mask, r) |
               yee_mask_component(bi->fb_green_mask, g) |
               yee_mask_component(bi->fb_blue_mask, b);
    default:
        return 0u;
    }
}

static inline void yee_screen_init(YeeScreen *s, BootInfo *bi) {
    s->bi = bi;
    s->base = (volatile uint8_t *)(uintptr_t)bi->fb_base;
    s->clip_x = 0;
    s->clip_y = 0;
    s->clip_w = (int)bi->fb_width;
    s->clip_h = (int)bi->fb_height;
}

/* Limit drawing to a screen-space rectangle (clamped to the framebuffer). */
static inline void yee_set_clip(YeeScreen *s, int x, int y, int w, int h) {
    int x1 = x + w;
    int y1 = y + h;

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int)s->bi->fb_width) x1 = (int)s->bi->fb_width;
    if (y1 > (int)s->bi->fb_height) y1 = (int)s->bi->fb_height;
    if (x1 < x) x1 = x;
    if (y1 < y) y1 = y;
    s->clip_x = x;
    s->clip_y = y;
    s->clip_w = x1 - x;
    s->clip_h = y1 - y;
}

static inline void yee_clear_clip(YeeScreen *s) {
    s->clip_x = 0;
    s->clip_y = 0;
    s->clip_w = (int)s->bi->fb_width;
    s->clip_h = (int)s->bi->fb_height;
}

static inline void yee_pixel(YeeScreen *s, int x, int y, uint32_t rgb) {
    if (x < 0 || y < 0 ||
        (uint32_t)x >= s->bi->fb_width || (uint32_t)y >= s->bi->fb_height) {
        return;
    }
    if (x < s->clip_x || y < s->clip_y ||
        x >= s->clip_x + s->clip_w || y >= s->clip_y + s->clip_h) {
        return;
    }
    *(volatile uint32_t *)(s->base + (uint64_t)(uint32_t)y * s->bi->fb_pitch +
                           (uint64_t)(uint32_t)x * 4u) = yee_fb_convert(s->bi, rgb);
}

static inline void yee_fill_rect(YeeScreen *s, int x, int y, int w, int h, uint32_t rgb) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;
    uint32_t px;
    int yy;

    if (x1 > (int)s->bi->fb_width) x1 = (int)s->bi->fb_width;
    if (y1 > (int)s->bi->fb_height) y1 = (int)s->bi->fb_height;
    if (x0 < s->clip_x) x0 = s->clip_x;
    if (y0 < s->clip_y) y0 = s->clip_y;
    if (x1 > s->clip_x + s->clip_w) x1 = s->clip_x + s->clip_w;
    if (y1 > s->clip_y + s->clip_h) y1 = s->clip_y + s->clip_h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    px = yee_fb_convert(s->bi, rgb);
    for (yy = y0; yy < y1; yy++) {
        volatile uint32_t *row = (volatile uint32_t *)(s->base +
            (uint64_t)(uint32_t)yy * s->bi->fb_pitch);
        int xx;
        for (xx = x0; xx < x1; xx++) {
            row[xx] = px;
        }
    }
}

static inline void yee_rect(YeeScreen *s, int x, int y, int w, int h, uint32_t rgb) {
    yee_fill_rect(s, x, y, w, 1, rgb);
    yee_fill_rect(s, x, y + h - 1, w, 1, rgb);
    yee_fill_rect(s, x, y, 1, h, rgb);
    yee_fill_rect(s, x + w - 1, y, 1, h, rgb);
}

/* Filled flat-top hexagon, centred on (cx, cy). Used for the YeeYee emblem. */
static inline void yee_fill_hex(YeeScreen *s, int cx, int cy, int r, uint32_t rgb) {
    int dy;
    for (dy = -r; dy <= r; dy++) {
        int ady = dy < 0 ? -dy : dy;
        int hw = r - (ady * 577) / 1000;
        yee_fill_rect(s, cx - hw, cy + dy, hw * 2 + 1, 1, rgb);
    }
}

static inline void yee_line(YeeScreen *s, int x0, int y0, int x1, int y1,
                            int thickness, uint32_t rgb) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1;
    int sy = dy < 0 ? -1 : 1;
    int err;
    int half = thickness / 2;

    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    err = dx - dy;
    for (;;) {
        yee_fill_rect(s, x0 - half, y0 - half, thickness, thickness, rgb);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        {
            int e2 = err * 2;
            if (e2 > -dy) {
                err -= dy;
                x0 += sx;
            }
            if (e2 < dx) {
                err += dx;
                y0 += sy;
            }
        }
    }
}

/* Draw the YeeYee hexagonal mark: gold rim, charcoal core, green "Y". */
static inline void yee_emblem(YeeScreen *s, int cx, int cy, int r, uint32_t core) {
    int rim = r / 9;
    int arm = r * 38 / 100;
    int stem = r * 45 / 100;
    int thick = r / 7;

    if (rim < 2) rim = 2;
    if (thick < 2) thick = 2;
    yee_fill_hex(s, cx, cy, r, YEE_C_GOLD);
    yee_fill_hex(s, cx, cy, r - rim, core);
    yee_line(s, cx - arm, cy - arm, cx, cy, thick, YEE_C_GREEN);
    yee_line(s, cx + arm, cy - arm, cx, cy, thick, YEE_C_GREEN);
    yee_line(s, cx, cy, cx, cy + stem, thick, YEE_C_GREEN);
    yee_fill_rect(s, cx - thick / 2, cy + stem - thick / 2, thick + 1, thick / 2 + 2, YEE_C_GOLD);
}

static inline int yee_text_width(const char *text, int scale) {
    int n = 0;
    while (text[n] != '\0') {
        n++;
    }
    return n * 8 * scale;
}

/* Draw text using the 8x8 public-domain font. Returns the x position after it. */
static inline int yee_text(YeeScreen *s, int x, int y, const char *text,
                           uint32_t rgb, int scale) {
    int pos_x = x;
    while (*text != '\0') {
        unsigned char ch = (unsigned char)*text++;
        int row;
        if (ch > 127u) ch = '?';
        if (ch == '\n') {
            pos_x = x;
            y += 8 * scale;
            continue;
        }
        for (row = 0; row < 8; row++) {
            unsigned char bits = font8x8_basic[ch][row];
            int col;
            for (col = 0; col < 8; col++) {
                if ((bits & (1u << col)) != 0u) {
                    yee_fill_rect(s, pos_x + col * scale, y + row * scale,
                                  scale, scale, rgb);
                }
            }
        }
        pos_x += 8 * scale;
    }
    return pos_x;
}

static inline int yee_text_center(YeeScreen *s, int cx, int y, const char *text,
                                  uint32_t rgb, int scale) {
    int w = yee_text_width(text, scale);
    return yee_text(s, cx - w / 2, y, text, rgb, scale);
}

/* Right-align text so its last pixel ends at x_right. */
static inline int yee_text_right(YeeScreen *s, int x_right, int y, const char *text,
                                 uint32_t rgb, int scale) {
    return yee_text(s, x_right - yee_text_width(text, scale), y, text, rgb, scale);
}

#endif /* YEE_DRAW_H */
