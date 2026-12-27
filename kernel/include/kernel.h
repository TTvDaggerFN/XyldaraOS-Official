/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
#ifndef YEE_KERNEL_H
#define YEE_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "../../shared/bootinfo.h"

#define YEE_VERSION_STRING "0.1.0"
#define YEE_CODENAME       "Down South"
#define YEE_PAGE_SIZE      4096ULL

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   i8;
typedef int16_t  i16;
typedef int32_t  i32;
typedef int64_t  i64;

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define PACKED __attribute__((packed))
#define NORETURN __attribute__((noreturn))

/* Interrupt frame built by kernel/arch/x86_64/isr.S. */
typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 vector;
    u64 error_code;
    u64 rip, cs, rflags, rsp, ss;
} Registers;

/* core/string.c */
void *memset(void *dst, int value, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strncpy(char *dst, const char *src, size_t n);

/* core/log.c */
void kprintf(const char *fmt, ...);
void klog(const char *fmt, ...);
int log_count(void);
const char *log_line_at(int index);
void log_clear(void);

/* core/panic.c */
void panic_exception(Registers *regs) NORETURN;
void panic(const char *reason) NORETURN;

/* core/ui.c */
void ui_ready(void);
void ui_redraw_console(void);
void ui_redraw_prompt(void);
void ui_set_input(const char *text, int cursor_visible);
void ui_update_clock(void);
void ui_panic_screen(const char *title, const char *detail,
                     const char *l1, const char *l2, const char *l3);

/* core/shell.c */
void shell_run(void) NORETURN;

/* drivers/serial.c */
void serial_init(void);
void serial_putc(char c);
void serial_write(const char *s);

/* drivers/framebuffer.c */
int fb_init(BootInfo *bi);
void *fb_get_screen(void);

extern BootInfo g_bootinfo;

/* memory/vmm.c */
int vmm_init_identity(void);
u64 vmm_cr3(void);
u64 vmm_identity_bytes(void);

/* drivers/pit.c */
void pit_init(void);
void pit_irq(void);
u64 pit_ticks(void);
u64 pit_hz(void);

/* drivers/keyboard.c */
void keyboard_init(void);
void keyboard_irq(void);
int keyboard_getchar(void);

/* memory/pmm.c */
void pmm_init(BootInfo *bi);
u64 pmm_alloc_page(void);
u64 pmm_alloc_pages(u64 count);
void pmm_free_page(u64 addr);
void pmm_free_pages(u64 addr, u64 count);
u64 pmm_free_pages_count(void);
u64 pmm_tracked_pages(void);
u64 pmm_usable_bytes(void);
u64 pmm_peak_physical(void);
int pmm_self_test(void);

/* memory/kheap.c */
void kheap_init(void);
void *kmalloc(size_t size);
void kfree(void *ptr);
u64 kheap_capacity(void);
u64 kheap_used(void);
u64 kheap_alloc_count(void);
int kheap_self_test(void);

/* arch/x86_64/gdt.c */
void gdt_init(void);

/* interrupts/idt.c */
void idt_init(void);
void interrupts_enable(void);
void interrupts_disable(void);
void pic_remap(void);
void pic_send_eoi(u8 irq);
void isr_dispatch(Registers *regs);

/* arch/x86_64/cpu.c */
void cpu_detect(void);
const char *cpu_vendor(void);
const char *cpu_brand(void);
int cpu_has_long_mode(void);

/* arch assembly entry points */
void gdt_load(void *gdtr);
void idt_load(void *idtr);
extern void isr_stub_table(void);

#endif /* YEE_KERNEL_H */
