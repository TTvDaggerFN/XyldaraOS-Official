/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/* Kernel stack protector support (0.3.0).
 * The kernel is compiled with -fstack-protector-strong and a global guard.
 * arch.S initializes __stack_chk_guard from RDTSC before the first C function
 * runs, so early frames and later frames share the same value. */
#include "kernel.h"

u64 __stack_chk_guard = 0x6B1E5A3C7D2F4A91ULL;

void __stack_chk_fail(void) {
    kprintf("YEEYEEOS_STACK_GUARD_FAIL\n");
    panic("kernel stack canary corrupted");
}
