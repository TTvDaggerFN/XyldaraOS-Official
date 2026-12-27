/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS UEFI bootloader.
 *
 * Responsibilities for 0.1.0:
 *   - acquire UEFI GOP framebuffer and display the YeeYeeOS identity
 *   - read boot.cfg and the kernel ELF from the boot volume
 *   - validate and load ELF64 PT_LOAD segments at their physical addresses
 *   - collect the UEFI memory map and ACPI RSDP
 *   - exit boot services and hand BootInfo to the YeeYee kernel
 *
 * No EDK II, GNU-EFI, GRUB, or other bootloader code is used.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "../../shared/bootinfo.h"
#include "../../shared/yee_format.h"
#include "../../shared/yeedraw.h"
#include "efi.h"

#define BOOTLOADER_VERSION "0.1.0"
#define MEMORY_MAP_CAPACITY 768u
#define CONFIG_BUFFER_SIZE 2048u
#define MAX_KERNEL_FILE_SIZE (16u * 1024u * 1024u)

static EFI_SYSTEM_TABLE *g_st;
static EFI_BOOT_SERVICES *g_bs;
static EFI_HANDLE g_image;
static BootInfo g_bootinfo;

static EFI_MEMORY_DESCRIPTOR g_memmap[MEMORY_MAP_CAPACITY] __attribute__((aligned(16)));
static EFI_FILE_PROTOCOL *g_root;
static char g_kernel_path[96] = "EFI\\YEEYEE\\kernel.elf";
static char g_cmdline[128];
static uint32_t g_boot_delay_ms = 800u;
static int g_config_loaded;
static char g_stage_value[6][48];
static int g_have_screen;

static EFI_GUID g_loaded_image_guid = {
    0x5B1B31A1u, 0x9562u, 0x11D2u,
    {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}
};
static EFI_GUID g_sfs_guid = {
    0x964E5B22u, 0x6459u, 0x11D2u,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}
};
static EFI_GUID g_gop_guid = {
    0x9042A9DEu, 0x23DCu, 0x4A38u,
    {0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A}
};
static EFI_GUID g_file_info_guid = {
    0x09576E92u, 0x6D3Fu, 0x11D2u,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}
};
static EFI_GUID g_acpi20_guid = {
    0x8868E871u, 0xE4F1u, 0x11D3u,
    {0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81}
};
static EFI_GUID g_acpi10_guid = {
    0xEB9D2D30u, 0x2D88u, 0x11D3u,
    {0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D}
};

/* ------------------------------------------------------------------------- */
/* Serial port (COM1) and formatted diagnostics                              */
/* ------------------------------------------------------------------------- */

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void serial_init(void) {
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}

static void serial_putc(char c) {
    int guard = 100000;
    while ((inb(0x3F8 + 5) & 0x20u) == 0u && guard-- > 0) {
        __asm__ volatile("pause");
    }
    outb(0x3F8, (uint8_t)c);
}

static void serial_puts(const char *s) {
    while (*s != '\0') serial_putc(*s++);
}

static void boot_logf(const char *fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    yee_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    serial_puts(buf);
}

static void halt_forever(void) {
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static int guid_equal(const EFI_GUID *a, const EFI_GUID *b) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    unsigned i;
    for (i = 0; i < sizeof(EFI_GUID); i++) {
        if (pa[i] != pb[i]) return 0;
    }
    return 1;
}

static void ascii_to_ucs2(const char *src, CHAR16 *dst, UINTN cap) {
    UINTN i = 0;
    if (cap == 0u) return;
    while (src[i] != '\0' && i + 1u < cap) {
        dst[i] = (CHAR16)(unsigned char)src[i];
        i++;
    }
    dst[i] = 0;
}

static void uefi_print_ascii(const char *text) {
    CHAR16 wbuf[160];
    if (g_st == (EFI_SYSTEM_TABLE *)0 || g_st->ConOut == (EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *)0) {
        return;
    }
    ascii_to_ucs2(text, wbuf, 160u);
    g_st->ConOut->OutputString(g_st->ConOut, wbuf);
}

static void draw_error_screen(const char *title, const char *detail, uint32_t code) {
    YeeScreen s;
    int w, h, cx;
    if (!g_have_screen) return;
    yee_screen_init(&s, &g_bootinfo);
    w = (int)g_bootinfo.fb_width;
    h = (int)g_bootinfo.fb_height;
    cx = w / 2;
    yee_fill_rect(&s, 0, 0, w, h, YEE_C_BLACK);
    yee_fill_rect(&s, 0, 0, w, 14, YEE_C_RED);
    yee_emblem(&s, cx, h * 26 / 100, h / 10, YEE_C_CHARCOAL);
    yee_text_center(&s, cx, h * 42 / 100, title, YEE_C_RED, 4);
    yee_text_center(&s, cx, h * 42 / 100 + 66, "YEEYEEOS BOOTLOADER 0.1.0", YEE_C_MUTED, 2);
    {
        char line[160];
        yee_format(line, sizeof(line), "ERROR CODE 0x%08x", (unsigned)code);
        yee_text_center(&s, cx, h * 56 / 100, line, YEE_C_GOLD, 2);
    }
    yee_text_center(&s, cx, h * 56 / 100 + 34, detail, YEE_C_WHITE, 2);
    yee_text_center(&s, cx, h * 74 / 100, "SYSTEM HALTED. CHECK SERIAL CONSOLE FOR DIAGNOSTICS.", YEE_C_MUTED, 1);
}

static void boot_fail(uint32_t code, const char *title, const char *detail) {
    char line[200];
    boot_logf("\n[BOOT] ERROR code=0x%08x: %s (%s)\n", (unsigned)code, title, detail);
    serial_puts("YEEYEE_BOOT_ERROR\n");
    draw_error_screen(title, detail, code);
    yee_format(line, sizeof(line), "\r\nYeeYeeOS boot error 0x%x: %s - %s\r\n",
                (unsigned)code, title, detail);
    uefi_print_ascii(line);
    halt_forever();
}

/* ------------------------------------------------------------------------- */
/* Boot splash                                                               */
/* ------------------------------------------------------------------------- */

static void splash_init_values(void) {
    unsigned i;
    for (i = 0; i < 6u; i++) {
        yee_format(g_stage_value[i], sizeof(g_stage_value[i]), "WAITING");
    }
}

static void draw_splash(int active_stage) {
    static const char *labels[6] = {
        "UEFI GRAPHICS OUTPUT",
        "BOOT CONFIGURATION",
        "KERNEL ELF IMAGE",
        "UEFI MEMORY MAP",
        "ACPI ROOT TABLE",
        "KERNEL HANDOFF"
    };
    YeeScreen s;
    int w, h, cx, title_scale, title_h;
    int cy, radius, title_y, sub_y, tag_y;
    int panel_w, panel_h, px, py, row_y, row;
    int bar_x, bar_y, bar_w;

    if (!g_have_screen) return;
    yee_screen_init(&s, &g_bootinfo);
    w = (int)g_bootinfo.fb_width;
    h = (int)g_bootinfo.fb_height;
    cx = w / 2;

    yee_fill_rect(&s, 0, 0, w, h, YEE_C_BLACK);

    /* Top bar. */
    yee_fill_rect(&s, 0, 0, w, 58, YEE_C_CHARCOAL);
    yee_fill_rect(&s, 0, 58, w, 3, YEE_C_GREEN);
    yee_emblem(&s, 40, 29, 17, YEE_C_CHARCOAL);
    yee_text(&s, 68, 21, "YEEYEEOS", YEE_C_WHITE, 2);
    yee_text_right(&s, w - 32, 21, "UEFI BOOT // 0.1.0", YEE_C_MUTED, 2);

    /* Identity block. */
    radius = h * 9 / 100;
    if (radius < 44) radius = 44;
    cy = h * 22 / 100;
    yee_emblem(&s, cx, cy, radius, YEE_C_CHARCOAL);
    title_scale = (w >= 900) ? 5 : 4;
    title_h = 8 * title_scale;
    title_y = cy + radius + 16;
    yee_text_center(&s, cx, title_y, "YEEYEEOS", YEE_C_WHITE, title_scale);
    sub_y = title_y + title_h + 12;
    yee_text_center(&s, cx, sub_y, "DOWN SOUTH", YEE_C_GREEN, 2);
    tag_y = sub_y + 26;
    yee_text_center(&s, cx, tag_y, "DEVELOPER PREVIEW 0.1.0 // X86-64 // UEFI", YEE_C_MUTED, 2);

    /* Progress panel. */
    panel_w = w - 160;
    if (panel_w > 840) panel_w = 840;
    panel_h = 216;
    px = (w - panel_w) / 2;
    py = (h * 54) / 100;
    if (py + panel_h + 44 > h) py = h - panel_h - 44;

    yee_fill_rect(&s, px, py, panel_w, panel_h, YEE_C_PANEL);
    yee_rect(&s, px, py, panel_w, panel_h, YEE_C_LINE);
    yee_fill_rect(&s, px, py, panel_w, 3, YEE_C_GOLD);
    yee_fill_rect(&s, px, py + 3, 92, 2, YEE_C_GREEN);
    yee_text(&s, px + 24, py + 16, "BOOT SEQUENCE", YEE_C_MUTED, 1);
    yee_text_right(&s, px + panel_w - 24, py + 16, "DIAGNOSTICS // SERIAL COM1", YEE_C_DIM, 1);

    row_y = py + 38;
    for (row = 0; row < 6; row++) {
        int mx = px + 28;
        int my = row_y + 2;
        int label_x = px + 62;
        int done = row < active_stage;
        int active = row == active_stage;
        uint32_t label_color = done ? YEE_C_WHITE : (active ? YEE_C_WHITE : YEE_C_DIM);
        uint32_t value_color = done ? YEE_C_MUTED : (active ? YEE_C_GOLD : YEE_C_DIM);

        if (done) {
            yee_fill_rect(&s, mx, my, 12, 12, YEE_C_GREEN);
            yee_line(&s, mx + 2, my + 6, mx + 5, my + 9, 2, YEE_C_BLACK);
            yee_line(&s, mx + 5, my + 9, mx + 10, my + 3, 2, YEE_C_BLACK);
        } else if (active) {
            yee_fill_rect(&s, mx, my, 12, 12, YEE_C_GOLD);
            yee_fill_rect(&s, mx + 3, my + 3, 6, 6, YEE_C_CHARCOAL);
        } else {
            yee_rect(&s, mx, my, 12, 12, YEE_C_DIM);
        }
        yee_text(&s, label_x, row_y, labels[row], label_color, 2);
        yee_text_right(&s, px + panel_w - 28, row_y, g_stage_value[row], value_color, 2);
        row_y += 26;
    }

    bar_x = px + 28;
    bar_y = py + panel_h - 20;
    bar_w = panel_w - 56;
    yee_fill_rect(&s, bar_x, bar_y, bar_w, 4, YEE_C_LINE);
    {
        int fill = (bar_w * (active_stage + 1)) / 6;
        yee_fill_rect(&s, bar_x, bar_y, fill, 4, YEE_C_GREEN);
        if (fill > 6) yee_fill_rect(&s, bar_x + fill - 6, bar_y, 6, 4, YEE_C_GOLD);
    }

    /* Footer. */
    yee_text(&s, 32, h - 28, "BUILT DIFFERENT. BUILT INDEPENDENT. BUILT TO LAST.", YEE_C_DIM, 1);
    yee_text_right(&s, w - 32, h - 28, "YEEYEEOS // DOWN SOUTH", YEE_C_DIM, 1);
}

static void splash_stage(int stage, const char *value) {
    if (value != (const char *)0) {
        yee_format(g_stage_value[stage], sizeof(g_stage_value[stage]), "%s", value);
    }
    draw_splash(stage);
}

static void boot_msleep(uint32_t ms) {
    if (g_bs != (EFI_BOOT_SERVICES *)0 && g_bs->Stall != (EFI_STALL)0) {
        g_bs->Stall((UINTN)ms * 1000u);
    }
}

/* ------------------------------------------------------------------------- */
/* GOP framebuffer                                                           */
/* ------------------------------------------------------------------------- */

static void gop_init(void) {
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = (EFI_GRAPHICS_OUTPUT_PROTOCOL *)0;
    EFI_STATUS status;
    UINT32 max_mode, i;
    UINT32 best_mode = 0;
    UINT64 best_score = 0;
    int pass;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info;

    status = g_bs->LocateProtocol(&g_gop_guid, (void *)0, (void **)&gop);
    if (EFI_IS_ERROR(status) || gop == (EFI_GRAPHICS_OUTPUT_PROTOCOL *)0) {
        boot_fail(0xE001u, "GOP NOT AVAILABLE", "UEFI graphics output protocol was not found");
    }
    if (gop->Mode == (EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *)0) {
        boot_fail(0xE002u, "GOP MODE MISSING", "UEFI graphics protocol has no mode table");
    }

    max_mode = gop->Mode->MaxMode;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < max_mode; i++) {
            UINTN size = 0;
            EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *)0;
            UINT64 score;
            UINT32 w, h;
            status = gop->QueryMode(gop, i, &size, &mi);
            if (EFI_IS_ERROR(status) || mi == (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *)0) continue;
            w = mi->HorizontalResolution;
            h = mi->VerticalResolution;
            score = (UINT64)w * (UINT64)h;
            if (mi->PixelFormat != PixelBltOnly) {
                if (pass == 0) {
                    int ok = (w >= 800u && h >= 600u && w <= 1280u && h <= 800u);
                    if (ok && score > best_score) {
                        best_score = score;
                        best_mode = i;
                    }
                } else if (best_score == 0) {
                    int ok = (w >= 800u && h >= 600u && w <= 1920u && h <= 1080u);
                    if (ok && score > best_score) {
                        best_score = score;
                        best_mode = i;
                    }
                }
            }
            g_bs->FreePool(mi);
        }
        if (best_score != 0u) break;
    }

    if (best_score == 0u) {
        boot_fail(0xE003u, "NO USABLE DISPLAY MODE", "No GOP mode with at least 800x600 and 32-bit colour");
    }
    status = gop->SetMode(gop, best_mode);
    if (EFI_IS_ERROR(status)) {
        boot_fail(0xE004u, "DISPLAY MODE FAILED", "GOP SetMode returned an error");
    }
    if (gop->Mode == (EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *)0 ||
        gop->Mode->Info == (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *)0) {
        boot_fail(0xE005u, "DISPLAY INFO MISSING", "GOP mode info is not available after SetMode");
    }
    info = gop->Mode->Info;
    if (info->PixelFormat == PixelBltOnly) {
        boot_fail(0xE006u, "NO LINEAR FRAMEBUFFER", "The selected GOP mode is BltOnly");
    }

    g_bootinfo.fb_base = gop->Mode->FrameBufferBase;
    g_bootinfo.fb_size = gop->Mode->FrameBufferSize;
    g_bootinfo.fb_width = info->HorizontalResolution;
    g_bootinfo.fb_height = info->VerticalResolution;
    g_bootinfo.fb_pitch = info->PixelsPerScanLine * 4u;
    g_bootinfo.fb_bpp = 32u;
    g_bootinfo.fb_format = (uint32_t)info->PixelFormat;
    g_bootinfo.fb_red_mask = 0;
    g_bootinfo.fb_green_mask = 0;
    g_bootinfo.fb_blue_mask = 0;
    if (info->PixelFormat == PixelBitMask) {
        g_bootinfo.fb_red_mask = info->PixelInformation[0];
        g_bootinfo.fb_green_mask = info->PixelInformation[1];
        g_bootinfo.fb_blue_mask = info->PixelInformation[2];
    }
    g_bootinfo.boot_flags |= YEE_BF_FRAMEBUFFER;
    g_bootinfo.boot_flags &= ~YEE_BF_CONFIG; /* cleared until config loads */
    g_have_screen = 1;
    boot_logf("[BOOT] GOP framebuffer: %ux%u pitch=%u format=%u base=0x%llx size=0x%llx\n",
              (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height,
              (unsigned)g_bootinfo.fb_pitch, (unsigned)g_bootinfo.fb_format,
              (unsigned long long)g_bootinfo.fb_base,
              (unsigned long long)g_bootinfo.fb_size);
}

/* ------------------------------------------------------------------------- */
/* File system helpers                                                       */
/* ------------------------------------------------------------------------- */

static EFI_STATUS open_root_volume(void) {
    EFI_LOADED_IMAGE_PROTOCOL *loaded = (EFI_LOADED_IMAGE_PROTOCOL *)0;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = (EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *)0;
    EFI_STATUS status;

    status = g_bs->HandleProtocol(g_image, &g_loaded_image_guid, (void **)&loaded);
    if (EFI_IS_ERROR(status) || loaded == (EFI_LOADED_IMAGE_PROTOCOL *)0) {
        return EFI_ERROR_BIT | 0x10u;
    }
    g_bootinfo.loader_base = (uint64_t)(uintptr_t)loaded->ImageBase;
    g_bootinfo.loader_size = (uint64_t)loaded->ImageSize;

    status = g_bs->HandleProtocol(loaded->DeviceHandle, &g_sfs_guid, (void **)&sfs);
    if (EFI_IS_ERROR(status) || sfs == (EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *)0) {
        return EFI_ERROR_BIT | 0x11u;
    }
    status = sfs->OpenVolume(sfs, &g_root);
    if (EFI_IS_ERROR(status)) {
        return status;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS read_ascii_file(const char *path_ascii, void **buffer_out,
                                  UINTN *size_out, UINTN extra_capacity) {
    CHAR16 wpath[160];
    EFI_FILE_PROTOCOL *file = (EFI_FILE_PROTOCOL *)0;
    EFI_STATUS status;
    uint8_t info_buf[512] __attribute__((aligned(8)));
    UINTN info_size = sizeof(info_buf);
    EFI_FILE_INFO *info = (EFI_FILE_INFO *)info_buf;
    UINTN file_size, total = 0;
    uint8_t *buffer;

    *buffer_out = (void *)0;
    *size_out = 0;

    if (g_root == (EFI_FILE_PROTOCOL *)0) {
        return EFI_ERROR_BIT | 0x12u;
    }
    ascii_to_ucs2(path_ascii, wpath, 160u);
    status = g_root->Open(g_root, &file, wpath, EFI_FILE_MODE_READ, 0);
    if (EFI_IS_ERROR(status)) {
        return status;
    }
    status = file->GetInfo(file, &g_file_info_guid, &info_size, info_buf);
    if (EFI_IS_ERROR(status)) {
        file->Close(file);
        return status;
    }
    if ((info->Attribute & EFI_FILE_DIRECTORY) != 0u) {
        file->Close(file);
        return EFI_ERROR_BIT | 0x13u;
    }
    file_size = (UINTN)info->FileSize;
    status = g_bs->AllocatePool(EfiLoaderData, file_size + extra_capacity, (void **)&buffer);
    if (EFI_IS_ERROR(status) || buffer == (uint8_t *)0) {
        file->Close(file);
        return EFI_ERROR_BIT | 0x14u;
    }
    while (total < file_size) {
        UINTN chunk = file_size - total;
        status = file->Read(file, &chunk, buffer + total);
        if (EFI_IS_ERROR(status) || chunk == 0u) {
            g_bs->FreePool(buffer);
            file->Close(file);
            return EFI_IS_ERROR(status) ? status : (EFI_ERROR_BIT | 0x15u);
        }
        total += chunk;
    }
    file->Close(file);
    if (extra_capacity > 0u) {
        yee_memset(buffer + file_size, 0, extra_capacity);
    }
    *buffer_out = buffer;
    *size_out = file_size;
    return EFI_SUCCESS;
}

static void parse_config(void) {
    static char config[CONFIG_BUFFER_SIZE];
    void *raw = (void *)0;
    UINTN raw_size = 0;
    EFI_STATUS status;
    UINTN copy_size;
    char *p;

    g_config_loaded = 0;
    g_cmdline[0] = '\0';
    g_boot_delay_ms = 800u;

    status = read_ascii_file("EFI\\YEEYEE\\boot.cfg", &raw, &raw_size, 1u);
    if (EFI_IS_ERROR(status) || raw == (void *)0) {
        boot_logf("[BOOT] boot.cfg not found; using defaults\n");
        return;
    }
    copy_size = raw_size < (CONFIG_BUFFER_SIZE - 1u) ? raw_size : (CONFIG_BUFFER_SIZE - 1u);
    yee_memcpy(config, raw, copy_size);
    config[copy_size] = '\0';
    g_bs->FreePool(raw);

    p = config;
    while (*p != '\0') {
        char *line = p;
        char *end;
        while (*p != '\0' && *p != '\n') p++;
        end = p;
        if (*p == '\n') {
            *p++ = '\0';
        }
        while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) {
            *--end = '\0';
        }
        while (*line == ' ' || *line == '\t') line++;
        if (*line == '\0' || *line == '#') continue;

        if (yee_strncmp(line, "kernel=", 7u) == 0) {
            const char *value = line + 7;
            yee_format(g_kernel_path, sizeof(g_kernel_path), "%s", value);
        } else if (yee_strncmp(line, "cmdline=", 8u) == 0) {
            const char *value = line + 8;
            yee_format(g_cmdline, sizeof(g_cmdline), "%s", value);
        } else if (yee_strncmp(line, "boot_delay_ms=", 14u) == 0) {
            const char *value = line + 14;
            uint32_t ms = 0;
            while (*value >= '0' && *value <= '9') {
                ms = ms * 10u + (uint32_t)(*value - '0');
                value++;
            }
            if (ms <= 10000u) g_boot_delay_ms = ms;
        }
    }
    g_config_loaded = 1;
    g_bootinfo.boot_flags |= YEE_BF_CONFIG;
    g_bootinfo.boot_delay_ms = g_boot_delay_ms;
    g_bootinfo.config_flags = 1u;
    yee_format(g_bootinfo.cmdline, sizeof(g_bootinfo.cmdline), "%s", g_cmdline);
    boot_logf("[BOOT] config loaded: kernel=%s cmdline=\"%s\" delay=%u ms\n",
              g_kernel_path, g_cmdline, (unsigned)g_boot_delay_ms);
}

/* ------------------------------------------------------------------------- */
/* ELF64 kernel loading                                                      */
/* ------------------------------------------------------------------------- */

typedef struct {
    unsigned char e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

static uint64_t load_kernel_elf(const uint8_t *data, UINTN size) {
    const Elf64_Ehdr *eh;
    uint64_t min_addr = ~0ULL;
    uint64_t max_addr = 0;
    uint64_t span, alloc_base;
    UINTN pages;
    EFI_PHYSICAL_ADDRESS addr;
    EFI_STATUS status;
    unsigned i;

    if (size < sizeof(Elf64_Ehdr)) {
        boot_fail(0xE020u, "KERNEL IMAGE TOO SMALL", "kernel.elf does not contain an ELF64 header");
    }
    if (size > MAX_KERNEL_FILE_SIZE) {
        boot_fail(0xE021u, "KERNEL IMAGE TOO LARGE", "kernel.elf exceeds the 16 MiB loader limit");
    }
    eh = (const Elf64_Ehdr *)data;
    if (eh->e_ident[0] != 0x7Fu || eh->e_ident[1] != 'E' ||
        eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F' ||
        eh->e_ident[4] != 2u || eh->e_ident[5] != 1u) {
        boot_fail(0xE022u, "BAD KERNEL FORMAT", "kernel.elf is not a little-endian ELF64 image");
    }
    if (eh->e_machine != 62u) {
        boot_fail(0xE023u, "BAD KERNEL ARCHITECTURE", "kernel.elf is not for x86-64");
    }
    if (eh->e_phnum == 0u || eh->e_phnum > 32u || eh->e_phentsize < sizeof(Elf64_Phdr)) {
        boot_fail(0xE024u, "BAD ELF PROGRAM HEADERS", "kernel.elf has an invalid program header table");
    }
    if (eh->e_phoff > (uint64_t)size ||
        (uint64_t)eh->e_phnum * (uint64_t)eh->e_phentsize > (uint64_t)size - eh->e_phoff) {
        boot_fail(0xE025u, "ELF TABLE OUT OF RANGE", "kernel.elf program headers exceed the file");
    }

    for (i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr *ph = (const Elf64_Phdr *)(data + eh->e_phoff +
                                                     (uint64_t)i * eh->e_phentsize);
        if (ph->p_type != 1u) continue; /* PT_LOAD */
        if (ph->p_filesz > ph->p_memsz) {
            boot_fail(0xE026u, "BAD ELF SEGMENT", "A PT_LOAD segment has filesz larger than memsz");
        }
        if (ph->p_offset > (uint64_t)size || ph->p_filesz > (uint64_t)size - ph->p_offset) {
            boot_fail(0xE027u, "ELF SEGMENT OUT OF RANGE", "A PT_LOAD segment exceeds kernel.elf");
        }
        if (ph->p_paddr < 0x100000ULL || ph->p_paddr + ph->p_memsz > 0x000000007FFFFFFFULL ||
            ph->p_paddr + ph->p_memsz < ph->p_paddr) {
            boot_fail(0xE028u, "UNSAFE ELF ADDRESS", "A PT_LOAD segment is outside the allowed physical range");
        }
        if ((ph->p_paddr & 0xFFFULL) != 0u || (ph->p_memsz & 0xFFFULL) != 0u) {
            /* Non-page-aligned segments are allowed: allocation spans covering pages. */
        }
        if (ph->p_paddr < min_addr) min_addr = ph->p_paddr;
        if (ph->p_paddr + ph->p_memsz > max_addr) max_addr = ph->p_paddr + ph->p_memsz;
    }
    if (min_addr == ~0ULL || max_addr <= min_addr) {
        boot_fail(0xE029u, "NO LOADABLE SEGMENTS", "kernel.elf has no PT_LOAD segments");
    }
    alloc_base = min_addr & ~0xFFFULL;
    span = (max_addr - alloc_base + 0xFFFu) & ~0xFFFULL;
    if (span == 0u || span > MAX_KERNEL_FILE_SIZE * 4u) {
        boot_fail(0xE02Au, "KERNEL SPAN INVALID", "kernel.elf mapped span is invalid");
    }
    pages = (UINTN)(span / 4096u);
    addr = (EFI_PHYSICAL_ADDRESS)alloc_base;
    status = g_bs->AllocatePages(AllocateAddress, EfiLoaderCode, pages, &addr);
    if (EFI_IS_ERROR(status) || (uint64_t)addr != alloc_base) {
        boot_fail(0xE02Bu, "KERNEL MEMORY UNAVAILABLE", "UEFI could not reserve the kernel physical range");
    }
    g_bs->SetMem((void *)(uintptr_t)alloc_base, (UINTN)span, 0);

    for (i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr *ph = (const Elf64_Phdr *)(data + eh->e_phoff +
                                                     (uint64_t)i * eh->e_phentsize);
        if (ph->p_type != 1u) continue;
        if (ph->p_filesz > 0u) {
            yee_memcpy((void *)(uintptr_t)ph->p_paddr, data + ph->p_offset, (unsigned long)ph->p_filesz);
        }
    }
    if (eh->e_entry < alloc_base || eh->e_entry >= alloc_base + span) {
        boot_fail(0xE02Cu, "BAD KERNEL ENTRY", "ELF entry point is outside the loaded image");
    }
    g_bootinfo.kernel_phys_base = alloc_base;
    g_bootinfo.kernel_size = span;
    boot_logf("[BOOT] kernel ELF loaded: base=0x%llx span=0x%llx entry=0x%llx\n",
              (unsigned long long)alloc_base, (unsigned long long)span,
              (unsigned long long)eh->e_entry);
    return eh->e_entry;
}

/* ------------------------------------------------------------------------- */
/* ACPI and handoff                                                          */
/* ------------------------------------------------------------------------- */

static uint64_t find_rsdp(void) {
    UINTN i;
    uint64_t fallback = 0;
    if (g_st->ConfigurationTable == (EFI_CONFIGURATION_TABLE *)0) return 0;
    for (i = 0; i < g_st->NumberOfTableEntries; i++) {
        EFI_GUID *guid = &g_st->ConfigurationTable[i].VendorGuid;
        void *table = g_st->ConfigurationTable[i].VendorTable;
        if (table == (void *)0) continue;
        if (guid_equal(guid, &g_acpi20_guid)) {
            return (uint64_t)(uintptr_t)table;
        }
        if (guid_equal(guid, &g_acpi10_guid)) {
            fallback = (uint64_t)(uintptr_t)table;
        }
    }
    return fallback;
}

static void fill_bootinfo_common(void) {
    yee_memset(&g_bootinfo, 0, sizeof(g_bootinfo));
    g_bootinfo.magic = YEE_BOOTINFO_MAGIC;
    g_bootinfo.version = YEE_BOOTINFO_VERSION;
    g_bootinfo.size = (uint32_t)sizeof(BootInfo);
    g_bootinfo.boot_delay_ms = g_boot_delay_ms;
    yee_format(g_bootinfo.bootloader_version, sizeof(g_bootinfo.bootloader_version),
                "%s", BOOTLOADER_VERSION);
}

static void capture_memory_map(UINTN *map_key_out) {
    UINTN size = sizeof(g_memmap);
    UINTN key = 0;
    UINTN desc_size = 0;
    UINT32 desc_version = 0;
    EFI_STATUS status;
    int tries;

    for (tries = 0; tries < 4; tries++) {
        size = sizeof(g_memmap);
        status = g_bs->GetMemoryMap(&size, g_memmap, &key, &desc_size, &desc_version);
        if (!EFI_IS_ERROR(status)) {
            if (desc_size < sizeof(EFI_MEMORY_DESCRIPTOR) || desc_size == 0u) {
                boot_fail(0xE040u, "INVALID MEMORY MAP", "Firmware returned an invalid descriptor size");
            }
            g_bootinfo.memmap_addr = (uint64_t)(uintptr_t)g_memmap;
            g_bootinfo.memmap_size = (uint64_t)size;
            g_bootinfo.memmap_desc_size = (uint64_t)desc_size;
            g_bootinfo.memmap_desc_version = desc_version;
            g_bootinfo.memmap_entry_count = (uint32_t)(size / desc_size);
            g_bootinfo.boot_flags |= YEE_BF_MEMMAP;
            *map_key_out = key;
            boot_logf("[BOOT] UEFI memory map: %u entries, descriptor=%llu bytes\n",
                      (unsigned)g_bootinfo.memmap_entry_count,
                      (unsigned long long)desc_size);
            return;
        }
        if (status != EFI_BUFFER_TOO_SMALL) {
            boot_fail(0xE041u, "MEMORY MAP FAILED", "UEFI GetMemoryMap returned an error");
        }
    }
    boot_fail(0xE042u, "MEMORY MAP UNSTABLE", "UEFI could not return a stable memory map");
}

static void exit_boot_services_with_retry(UINTN map_key) {
    EFI_STATUS status;
    int tries;

    for (tries = 0; tries < 4; tries++) {
        status = g_bs->ExitBootServices(g_image, map_key);
        if (!EFI_IS_ERROR(status)) {
            return;
        }
        /* Map key may have changed; refresh the map and retry. */
        capture_memory_map(&map_key);
    }
    boot_fail(0xE050u, "EXIT BOOT SERVICES FAILED", "Firmware rejected ExitBootServices after retries");
}

/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    void *kernel_raw = (void *)0;
    UINTN kernel_raw_size = 0;
    uint64_t kernel_entry;
    uint64_t rsdp = 0;
    UINTN map_key = 0;
    EFI_STATUS status;
    /* Kernel entry follows the System V AMD64 ABI (RDI = BootInfo *). */
    typedef void (__attribute__((sysv_abi)) *KernelEntryFn)(BootInfo *);
    KernelEntryFn kernel_main_fn;

    g_image = ImageHandle;
    g_st = SystemTable;
    g_bs = SystemTable->BootServices;
    fill_bootinfo_common();
    serial_init();
    g_have_screen = 0;

    serial_puts("\n");
    serial_puts("YEEYEEOS UEFI BOOTLOADER 0.1.0 (DOWN SOUTH)\n");
    serial_puts("Copyright (c) 2026 TTvDaggerFN. Proprietary YeeYeeOS component.\n");
    boot_logf("[BOOT] image=0x%llx system_table=0x%llx\n",
              (unsigned long long)(uintptr_t)ImageHandle,
              (unsigned long long)(uintptr_t)SystemTable);

    if (g_bs == (EFI_BOOT_SERVICES *)0) {
        halt_forever();
    }
    g_bs->SetWatchdogTimer(0, 0u, 0u, (CHAR16 *)0);
    splash_init_values();

    gop_init();
    yee_format(g_stage_value[0], sizeof(g_stage_value[0]), "GOP %ux%u",
                (unsigned)g_bootinfo.fb_width, (unsigned)g_bootinfo.fb_height);
    splash_stage(0, (const char *)0);

    status = open_root_volume();
    if (EFI_IS_ERROR(status)) {
        boot_fail(0xE010u, "BOOT VOLUME NOT FOUND", "Could not open the UEFI simple file system");
    }

    parse_config();
    yee_format(g_stage_value[1], sizeof(g_stage_value[1]), "%s",
                g_config_loaded ? "boot.cfg" : "DEFAULTS");
    splash_stage(1, (const char *)0);

    status = read_ascii_file(g_kernel_path, &kernel_raw, &kernel_raw_size, 0u);
    if (EFI_IS_ERROR(status) || kernel_raw == (void *)0) {
        boot_fail(0xE011u, "KERNEL FILE NOT FOUND", "Could not read the kernel path from boot.cfg");
    }
    boot_logf("[BOOT] read %s (%llu bytes)\n", g_kernel_path, (unsigned long long)kernel_raw_size);
    kernel_entry = load_kernel_elf((const uint8_t *)kernel_raw, kernel_raw_size);
    g_bs->FreePool(kernel_raw);
    kernel_raw = (void *)0;

    yee_format(g_stage_value[2], sizeof(g_stage_value[2]), "0x%llx",
                (unsigned long long)g_bootinfo.kernel_phys_base);
    splash_stage(2, (const char *)0);

    /* Find RSDP and capture memory map. No boot-services allocations after this. */
    rsdp = find_rsdp();
    g_bootinfo.rsdp_addr = rsdp;
    if (rsdp != 0u) {
        g_bootinfo.boot_flags |= YEE_BF_RSDP;
    }
    capture_memory_map(&map_key);
    yee_format(g_stage_value[3], sizeof(g_stage_value[3]), "%u ENTRIES",
                (unsigned)g_bootinfo.memmap_entry_count);
    splash_stage(3, (const char *)0);
    yee_format(g_stage_value[4], sizeof(g_stage_value[4]), "%s",
                rsdp != 0u ? "RSDP FOUND" : "RSDP MISSING");
    splash_stage(4, (const char *)0);
    boot_logf("[BOOT] ACPI RSDP: 0x%llx\n", (unsigned long long)rsdp);
    yee_format(g_stage_value[5], sizeof(g_stage_value[5]), "ENTERING KERNEL");
    splash_stage(5, (const char *)0);

    g_bootinfo.boot_flags |= YEE_BF_KERNEL;
    g_bootinfo.boot_delay_ms = g_boot_delay_ms;
    serial_puts("YEEYEE_SPLASH_READY\n");
    boot_msleep(g_boot_delay_ms);

    boot_logf("[BOOT] exiting boot services (map key 0x%llx)\n", (unsigned long long)map_key);
    exit_boot_services_with_retry(map_key);
    g_bootinfo.boot_flags |= YEE_BF_EXITED_BS;
    serial_puts("[BOOT] boot services exited; jumping to kernel\n");
    boot_logf("[BOOT] -> 0x%llx\n", (unsigned long long)kernel_entry);

    kernel_main_fn = (KernelEntryFn)(uintptr_t)kernel_entry;
    kernel_main_fn(&g_bootinfo);
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
    return EFI_SUCCESS;
}
