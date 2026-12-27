/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS boot handoff contract (BootInfo v1).
 * The UEFI bootloader fills this structure and passes its physical address
 * to the kernel entry point. All addresses are physical addresses.
 */
#ifndef YEE_BOOTINFO_H
#define YEE_BOOTINFO_H

#include <stdint.h>

#define YEE_BOOTINFO_MAGIC   0x59454559424F4F54ULL /* "YEEYBOOT" */
#define YEE_BOOTINFO_VERSION 1u

/* Framebuffer pixel formats (values match UEFI GOP PixelFormat). */
#define YEE_FB_FORMAT_RGBX    0u /* memory bytes: R, G, B, X */
#define YEE_FB_FORMAT_BGRX    1u /* memory bytes: B, G, R, X */
#define YEE_FB_FORMAT_BITMASK 2u
#define YEE_FB_FORMAT_BLTONLY 3u

/* boot_flags bits. */
#define YEE_BF_FRAMEBUFFER  (1u << 0)
#define YEE_BF_CONFIG       (1u << 1)
#define YEE_BF_KERNEL       (1u << 2)
#define YEE_BF_MEMMAP       (1u << 3)
#define YEE_BF_RSDP         (1u << 4)
#define YEE_BF_EXITED_BS    (1u << 5)
#define YEE_BF_PMM_TEST     (1u << 6)
#define YEE_BF_INTERRUPTS   (1u << 7)
#define YEE_BF_HEAP_TEST    (1u << 8)

typedef struct __attribute__((packed)) {
    uint64_t magic;               /* YEE_BOOTINFO_MAGIC */
    uint32_t version;             /* YEE_BOOTINFO_VERSION */
    uint32_t size;                /* sizeof(BootInfo) */

    /* Linear framebuffer provided by UEFI GOP. */
    uint64_t fb_base;
    uint64_t fb_size;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_pitch;            /* bytes per scan line */
    uint32_t fb_bpp;              /* bits per pixel (32) */
    uint32_t fb_format;           /* YEE_FB_FORMAT_* */
    uint32_t fb_red_mask;
    uint32_t fb_green_mask;
    uint32_t fb_blue_mask;

    uint32_t boot_flags;          /* YEE_BF_* */
    uint32_t memmap_desc_version;
    uint32_t memmap_entry_count;
    uint32_t boot_delay_ms;
    uint32_t config_flags;
    uint32_t reserved0;

    /* Raw UEFI memory map. Descriptors have memmap_desc_size stride. */
    uint64_t memmap_addr;
    uint64_t memmap_size;
    uint64_t memmap_desc_size;

    /* ACPI RSDP physical address, or 0 when not found. */
    uint64_t rsdp_addr;

    /* Loaded kernel image span and loader image span. */
    uint64_t kernel_phys_base;
    uint64_t kernel_size;
    uint64_t loader_base;
    uint64_t loader_size;

    char cmdline[128];
    char bootloader_version[32];
} BootInfo;

#endif /* YEE_BOOTINFO_H */
