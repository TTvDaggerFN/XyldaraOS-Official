/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS user/kernel contract (0.2.0).
 * System call numbers and the fixed layout of a user address space.
 */
#ifndef YEE_SYSCALL_H
#define YEE_SYSCALL_H

/* System call numbers. Arguments follow the x86-64 syscall ABI: rdi, rsi,
 * rdx, r10, r8, r9; the return value is in rax. */
#define YEE_SYS_EXIT   0
#define YEE_SYS_WRITE  1
#define YEE_SYS_YIELD  2
#define YEE_SYS_GETPID 3
#define YEE_SYS_TICKS  4
#define YEE_SYS_READ   5
#define YEE_SYSCALL_COUNT 6

/* User address space: one 2 MiB region at 512 GiB, away from the kernel's
 * low 4 GiB identity map. User mode cannot touch the low identity map because
 * its page-table entries are supervisor-only. */
#define YEE_USER_BASE          0x0000008000000000ULL
#define YEE_USER_REGION_SIZE   0x0000000000200000ULL /* 2 MiB */
#define YEE_USER_STACK_TOP     (YEE_USER_BASE + YEE_USER_REGION_SIZE)
#define YEE_USER_STACK_PAGES   4ULL
#define YEE_USER_STACK_BYTES   (YEE_USER_STACK_PAGES * 0x1000ULL)
#define YEE_USER_IMAGE_MAX     0x0000000000010000ULL /* 64 KiB */

#endif /* YEE_SYSCALL_H */
