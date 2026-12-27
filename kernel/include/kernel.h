/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
#ifndef YEE_KERNEL_H
#define YEE_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "../../shared/bootinfo.h"
#include "../../shared/yee_syscall.h"

#define YEE_VERSION_STRING "0.2.0"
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

/* Page-table entry flags used by the user address-space code. */
#define YEE_PTE_PRESENT  0x001ULL
#define YEE_PTE_WRITE    0x002ULL
#define YEE_PTE_USER     0x004ULL
#define YEE_PTE_PS       0x080ULL
#define YEE_PTE_NX       (1ULL << 63)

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

/* drivers/pci.c: read-only legacy PCI configuration-space inventory. */
#define PCI_MAX_DEVICES 64
#define PCI_NO_DEVICE   0xFFFFu
typedef struct {
    u8 bus;
    u8 slot;
    u8 function;
    u16 vendor_id;
    u16 device_id;
    u8 class_code;
    u8 subclass;
    u8 prog_if;
} PciDevice;
void pci_init(void);
int pci_device_count(void);
int pci_was_truncated(void);
const PciDevice *pci_device_at(int index);
const char *pci_class_name(u8 class_code, u8 subclass);

/* core/hw.c */
void hw_emit_serial_inventory(void);
void hw_print_report(void);

extern BootInfo g_bootinfo;

/* memory/vmm.c */
int vmm_init_identity(void);
u64 vmm_cr3(void);
u64 vmm_identity_bytes(void);
u64 vmm_current_cr3(void);
void vmm_load_cr3(u64 cr3);
u64 *vmm_create_user_address_space(void);
void vmm_destroy_user_address_space(u64 *pml4);
int vmm_map_page(u64 *pml4, u64 va, u64 pa, u64 flags);
int vmm_user_range_ok(u64 *pml4, u64 va, u64 len, int write);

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
void tss_set_rsp0(u64 rsp);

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
int cpu_has_nx(void);
int cpu_has_syscall(void);
int cpu_nx_active(void);
int cpu_has_sse(void);
int cpu_fpu_active(void);
int cpu_has_smep(void);
int cpu_has_smap(void);
int cpu_smep_active(void);
int cpu_smap_active(void);
int cpu_has_xsave(void);
int cpu_xsave_active(void);
int cpu_has_avx(void);
int cpu_avx_active(void);

/* scheduler/sched.c */
void sched_init(void);
int sched_spawn_user(const char *name, const u8 *image, u64 image_size);
void sched_yield(void);
void sched_timer_irq(Registers *regs);
void sched_block_on_console(void);
void sched_console_input(void);
void sched_user_fault(Registers *regs) NORETURN;
void sched_exit_current(int status) NORETURN;
void sched_wait_users(void);
int sched_reap_zombies(void);
u64 sched_current_pid(void);
u64 *sched_current_pml4(void);
u64 sched_spawned_total(void);
u64 sched_exited_total(void);
u64 sched_fault_total(void);
void sched_enter_first(void) NORETURN;
void context_switch(u64 *old_rsp, u64 new_rsp);
void task_start_asm(void);
void user_enter(u64 rip, u64 rsp) NORETURN;

/* arch/x86_64/uaccess.c: validated user copies with SMAP-safe stac/clac. */
int copy_from_user(void *dst, u64 user_src, size_t len);
int copy_to_user(u64 user_dst, const void *src, size_t len);

/* syscalls/syscall.c */
void syscall_init(void);
void syscall_set_kstack_top(u64 top);
extern void syscall_entry(void);

/* arch assembly entry points */
void gdt_load(void *gdtr);
void idt_load(void *idtr);
extern void isr_stub_table(void);
extern u8 kernel_stack_top[];

#endif /* YEE_KERNEL_H */
