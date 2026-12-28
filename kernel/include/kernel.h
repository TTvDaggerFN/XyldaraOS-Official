/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
#ifndef YEE_KERNEL_H
#define YEE_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "../../shared/bootinfo.h"
#include "../../shared/yee_syscall.h"

#define YEE_VERSION_STRING "0.3.0"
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

/* SMP groundwork: test-and-set spinlocks and per-CPU state. */
#define SPINLOCK_NO_OWNER 0xFFFFFFFFu
typedef struct {
    volatile u32 locked;
    volatile u32 owner;
} Spinlock;
#define SPINLOCK_INIT { 0u, SPINLOCK_NO_OWNER }

#define PERCPU_MAX_CPUS 16
#define PERCPU_SLOT_NONE 0xFFu
typedef struct __attribute__((aligned(64))) {
    u64 self;                    /* 0 */
    u64 kernel_stack_top;        /* 8 */
    u64 syscall_kstack_top;      /* 16: must match syscall_entry.S */
    u64 syscall_tmp_rsp;         /* 24: must match syscall_entry.S */
    u64 current_slot;            /* 32: task slot or PERCPU_SLOT_NONE */
    u64 irq_count;
    u64 context_switches;
    u64 timer_ticks;
    u64 ipi_count;
    u64 tlb_seq;
    u64 user_dispatches;
    u64 last_pid;
    u32 cpu_id;
    u32 apic_id;
    u32 present;
    u32 online;
    u32 tss_selector;
    u32 idle_waiting;            /* 1 while this CPU waits in the AP idle loop */
    u32 resched_ipis;            /* vector 49 reschedule IPIs received */
    u32 resched_wakes;           /* reschedule IPIs received while idle-waiting */
    u32 timer_per_tick;          /* LAPIC counts per system tick from calibration */
    u32 timer_calib_counts;      /* LAPIC counts measured during calibration */
    u32 timer_calib_ticks;       /* reference system ticks used by calibration */
    u32 timer_calib_ok;          /* 1 when this CPU calibrated its LAPIC timer */
    u64 kernel_dispatches;       /* non-user task dispatches on this CPU */
    u64 last_kernel_slot;        /* last non-user task slot dispatched here */
    u64 call_ipis;               /* vector 50 call-function IPIs received */
    u64 call_seq;                /* last completed call-IPI sequence */
} CpuState;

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

/* SYSCALL frame built by kernel/syscalls/syscall_entry.S. */
typedef struct {
    u64 r15, r14, r13, r12, rbp, rbx;
    u64 rax;                 /* syscall number in, return value out */
    u64 r8, r9;
    u64 rdi, rsi, rdx, r10;  /* arguments */
    u64 rcx, r11;            /* user RIP and RFLAGS for SYSRET */
    u64 user_rsp;
} SyscallFrame;

/* Per-task file descriptor slot. */
#define YEE_FD_MAX 16
enum {
    FD_NONE = 0,
    FD_CONSOLE_IN,
    FD_CONSOLE_OUT,
    FD_PIPE_READ,
    FD_PIPE_WRITE
};
typedef struct {
    u8 type;
    u8 pipe_id;
} FdSlot;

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

/* core/desktop.c: 0.4.0 software compositor and window-manager preview.
 * args may carry `accel=off|burst|linear` (default burst). */
int desktop_run_preview(const char *args);

/* core/shell.c */
void shell_run(void) NORETURN;

/* drivers/serial.c */
void serial_init(void);
void serial_putc(char c);
void serial_write(const char *s);
void serial_write_buf(const u8 *buf, u64 len);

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
u64 vmm_kernel_pml4_phys(void);
u64 vmm_identity_bytes(void);
u64 vmm_current_cr3(void);
void vmm_load_cr3(u64 cr3);
u64 *vmm_create_user_address_space(void);
void vmm_destroy_user_address_space(u64 *pml4);
int vmm_map_page(u64 *pml4, u64 va, u64 pa, u64 flags);
int vmm_unmap_page(u64 *pml4, u64 va);
u64 vmm_clone_user_address_space(u64 *src);
int vmm_user_range_ok(u64 *pml4, u64 va, u64 len, int write);
int vmm_harden_kernel_image(void);
int vmm_guard_page(u64 va);
int vmm_unguard_page(u64 va);
int vmm_make_identity_rx(u64 va);
u64 vmm_identity_flags(u64 va);
int vmm_identity_mapped(u64 va);

/* memory/elf.c */
int elf64_load_user_image(const u8 *data, u64 size, u64 **pml4_out, u64 *entry_out);
int elf64_self_test(void);

/* drivers/pit.c: PIT fallback and shared 100 Hz system tick counter. */
void pit_init(void);
void pit_irq(void);
void timer_tick(void);
u64 pit_ticks(void);
u64 pit_ticks_peek(void);
u64 pit_hz(void);

/* core/spinlock.c: SMP spinlocks (normal, trylock, and IRQ-safe forms). */
void spinlock_init(Spinlock *lock);
void spin_lock(Spinlock *lock);
int spin_trylock(Spinlock *lock);
void spin_unlock(Spinlock *lock);
u64 spin_lock_irqsave(Spinlock *lock);
void spin_unlock_irqrestore(Spinlock *lock, u64 flags);
void spinlock_irq_probe(void);
int spinlock_self_test(void);
int spinlock_xcpu_self_test(void);

/* core/percpu.c: GS-based per-CPU state and MADT CPU slot registration. */
void percpu_init_bsp(u64 kernel_stack_top);
int percpu_init_ap(u32 cpu_id, u64 kernel_stack_top, u32 tss_selector);
void percpu_register_madt_cpus(void);
CpuState *percpu_current(void);
u32 percpu_current_id(void);
CpuState *percpu_state(u32 cpu_id);
int percpu_find_cpu(u32 apic_id);
int percpu_prepare_cpu(u32 apic_id);
int percpu_mark_online(u32 cpu_id);
void percpu_mark_offline(u32 cpu_id);
int percpu_release_cpu(u32 cpu_id);
u32 percpu_present_count(void);
u32 percpu_online_count(void);
void percpu_set_kernel_stack(u64 top);
void percpu_set_current_slot(int slot);
int percpu_current_slot(void);
u64 percpu_idle_stack_top(u32 cpu_id);
void percpu_note_irq(void);
void percpu_note_timer_tick(void);
void percpu_record_timer_calibration(u32 cpu_id, u32 per_tick, u32 counts,
                                     u32 ticks);
void percpu_note_context_switch(u64 next_stack_top);
void percpu_note_user_dispatch(u64 pid);
void percpu_note_kernel_dispatch(u32 slot);
void percpu_print_status(void);
int percpu_self_test(void);

/* arch/x86_64/smp.c: AP startup (INIT/SIPI), cross-CPU IPIs, and TLB
 * shootdown. Vector 48 is the fixed-delivery IPI vector; vector 49 is the
 * reschedule IPI that wakes idle APs; vector 50 is the synchronous
 * call-function IPI. */
#define SMP_IPI_VECTOR 48u
#define SMP_RESCHED_VECTOR 49u
#define SMP_CALL_VECTOR 50u
typedef void (*SmpCallFn)(void *arg);
int smp_start_aps(void);
u32 smp_online_ap_count(void);
int smp_ipi_barrier(void);
void smp_tlb_shootdown(u64 va);
void smp_ipi_irq(void);
void smp_resched_irq(void);
void smp_resched_ipi_idle_aps(void);
int smp_call_function_all(SmpCallFn fn, void *arg);
int smp_call_function_cpu(u32 cpu_id, SmpCallFn fn, void *arg);
void smp_call_irq(void);
int smp_stress_test(void);
void smp_stress_worker(u32 iters);
int smp_stress_ipi_all(u32 iters);
int smp_call_ipi_test(void);
void ap_entry_c(u32 cpu_id, u64 stack_top) NORETURN;
extern void ap_entry64(void);

/* drivers/acpi.c: ACPI RSDP/RSDT/XSDT/MADT discovery. */
#define ACPI_MAX_IOAPICS 4
#define ACPI_MAX_OVERRIDES 16
#define ACPI_MAX_CPUS 16
typedef struct {
    u8 id;
    u64 base;
    u32 gsi_base;
} AcpiIoApic;
typedef struct {
    u8 bus;
    u8 source_irq;
    u32 gsi;
    u16 flags;
} AcpiIrqOverride;
typedef struct {
    int rsdp_valid;
    int madt_found;
    u64 rsdp_addr;
    u64 root_addr;
    int root_is_xsdt;
    u64 madt_addr;
    u32 madt_length;
    u64 local_apic_base;
    u32 madt_flags;
    u32 enabled_cpus;
    u8 bsp_apic_id;
    int bsp_listed;
    u8 lapic_ids[ACPI_MAX_CPUS];
    u32 stored_cpus;
    u32 ioapic_count;
    AcpiIoApic ioapics[ACPI_MAX_IOAPICS];
    u32 override_count;
    AcpiIrqOverride overrides[ACPI_MAX_OVERRIDES];
} AcpiInfo;
int acpi_init(void);
const AcpiInfo *acpi_info(void);
int acpi_madt_ready(void);
int acpi_irq_route(int irq, u32 *gsi, u16 *flags);
int acpi_ioapic_for_gsi(u32 gsi, u64 *base, u8 *id, u32 *gsi_base);

/* drivers/apic.c: LAPIC timer and IOAPIC keyboard routing. */
int apic_timer_calibrate_start(void);
int apic_timer_calibrate_finish(u64 pit_elapsed_ticks);
void apic_timer_abort(void);
void apic_fallback_to_pic(void);
int apic_mode_active(void);
void apic_send_eoi(void);
int apic_send_init_ipi(u32 apic_id);
int apic_send_sipi(u32 apic_id, u8 vector);
int apic_send_ipi(u32 apic_id, u8 vector);
int apic_ap_start(u32 *per_tick_out, u32 *counts_out, u32 *ticks_out);
const char *apic_timer_source(void);
u64 apic_lapic_base(void);
u64 apic_ioapic_base(void);
u32 apic_timer_per_tick(void);
u32 apic_timer_calibration_counts(void);
u32 apic_timer_calibration_ticks(void);
u32 apic_keyboard_gsi(void);
u32 apic_mouse_gsi(void);
void apic_print_status(void);
void apic_print_boot_status(void);

/* drivers/keyboard.c: queue access is serialized by the scheduler lock. */
void keyboard_init(void);
void keyboard_irq(void);
int keyboard_getchar(void);
int keyboard_getchar_locked(void);
int keyboard_has_input_locked(void);

/* drivers/mouse.c: PS/2 aux-port mouse on IRQ12 (IntelliMouse packets when
 * detected: 4-byte packets with wheel + side buttons; standard fallback). */
#define MOUSE_BUTTON_LEFT   0x01u
#define MOUSE_BUTTON_RIGHT  0x02u
#define MOUSE_BUTTON_MIDDLE 0x04u
#define MOUSE_BUTTON_SIDE   0x08u  /* 4th button (back) */
#define MOUSE_BUTTON_EXTRA  0x10u  /* 5th button (forward) */
typedef struct {
    int dx;
    int dy;
    int wheel; /* positive = wheel up/away from the user */
    u8 buttons;
} MouseEvent;
int mouse_init(void);
void mouse_irq(void);
int mouse_get_event(MouseEvent *out);
void mouse_flush_events(void);
int mouse_is_enabled(void);
const char *mouse_protocol_name(void);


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
void gdt_init_ap(void);
int gdt_prepare_ap(u32 cpu_id, u64 stack_top);
int gdt_ap_install(u32 cpu_id);
void tss_set_rsp0(u64 rsp);
void gdt_set_rsp0_cpu(u32 cpu_id, u64 rsp);
u64 gdt_ist_guard_va(void);
u64 gdt_ap_ist_guard_va(u32 cpu_id);
u64 gdt_ist_top_va(u32 cpu_id);
int gdt_ap_ist_guards_ok(void);

/* interrupts/idt.c */
void idt_init(void);
void idt_init_ap(void);
void interrupts_enable(void);
void interrupts_disable(void);
void pic_remap(void);
void pic_mask_all(void);
void pic_send_eoi(u8 irq);
void isr_dispatch(Registers *regs);

/* arch/x86_64/cpu.c */
void cpu_detect(void);
void cpu_enable_ap_features(void);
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
int cpu_has_apic(void);
u8 cpu_initial_apic_id(void);
u8 cpu_current_apic_id(void);

/* ipc/ipc.c: all pipe/queue/fd operations run under the scheduler lock. */
void ipc_init(void);
long ipc_pipe_current(void);
void ipc_fd_ref_locked(u8 type, u8 pipe_id);
void ipc_fd_release_locked(u8 type, u8 pipe_id);
long ipc_pipe_write(u8 pipe_id, const u8 *buf, u64 len);
long ipc_pipe_read(u8 pipe_id, u8 *buf, u64 len);
long ipc_msg_send(long key, const u8 *buf, u64 len);
long ipc_msg_recv(long key, u8 *buf, u64 len);

/* core/hardening.c: kernel W^X, stack guards, and fault-injection probes. */
void hardening_init(void);
int hardening_self_test(void);
void hardening_print(void);
void hardening_fault(const char *name);

/* scheduler/sched.c: global lock covering task table, fds, IPC and input wait
 * coordination. Held across context switches and released by the task that
 * runs next; new tasks release it in their entry path. */
u64 sched_lock_irqsave(void);
void sched_unlock_irqrestore(u64 flags);
void sched_release_sched_lock(void);
void sched_init(void);
void sched_ap_start(void) NORETURN;
void sched_begin_user_batch(void);
void sched_end_user_batch(void);
void sched_set_ap_kernel_dispatch(int enabled);
int sched_ap_kernel_test(void);
int sched_spawn_user(const char *name, const u8 *image, u64 image_size);
void sched_yield(void);
void sched_timer_irq(Registers *regs);
void sched_block_console_locked(void);
void sched_console_input_locked(void);
void sched_block_ipc_locked(const char *wait);
void sched_ipc_wake_all_locked(void);
void sched_shell_idle(void);
void sched_sleep_ticks(u64 ticks);
long sched_setprio_current(int prio);
long sched_fork_current(const SyscallFrame *frame);
long sched_waitpid_current(long pid, int *status_out);
long sched_exec_current(const u8 *elf, u64 size, u64 *entry_out, u64 *rsp_out);
u64 sched_brk_current(u64 addr);
/* File-descriptor helpers require the scheduler lock to be held. */
int sched_fd_install_current(u8 type, u8 pipe_id);
int sched_fd_get_current(int fd, FdSlot *out);
int sched_fd_take_current(int fd, FdSlot *out);
void sched_fd_clear_current(int fd);
int sched_priority_self_test(void);
int sched_kstack_guards_self_test(void);
void sched_fault_inject_kstack_guard(void);
u64 sched_kworker_loops(void);
void sched_print_tasks(void);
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
extern void syscall_entry(void);
extern void syscall_ret_frame(void);
extern void syscall_ret_first(void);

/* arch assembly entry points */
void gdt_load(void *gdtr);
void idt_load(void *idtr);
extern void isr_stub_table(void);
extern u8 kernel_stack_guard[];
extern u8 kernel_stack_bottom[];
extern u8 kernel_stack_top[];

#endif /* YEE_KERNEL_H */
