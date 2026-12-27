/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Linear framebuffer driver using the UEFI GOP framebuffer handed to the kernel. */
#include "kernel.h"
#include "../../shared/yeedraw.h"

static YeeScreen g_screen;
static int g_ready;

int fb_init(BootInfo *bi) {
    if (bi == (BootInfo *)0) return -1;
    if ((bi->boot_flags & YEE_BF_FRAMEBUFFER) == 0u) return -1;
    if (bi->fb_base == 0u || bi->fb_width == 0u || bi->fb_height == 0u) return -1;
    if (bi->fb_bpp != 32u || bi->fb_format == YEE_FB_FORMAT_BLTONLY) return -1;
    if (bi->fb_pitch < bi->fb_width * 4u) return -1;
    if (bi->fb_size != 0u &&
        (u64)bi->fb_height * (u64)bi->fb_pitch > bi->fb_size) {
        return -1;
    }
    yee_screen_init(&g_screen, bi);
    g_ready = 1;
    return 0;
}

void *fb_get_screen(void) {
    return g_ready ? (void *)&g_screen : (void *)0;
}
