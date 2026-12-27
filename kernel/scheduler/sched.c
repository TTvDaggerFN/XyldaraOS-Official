/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS scheduler and process objects (0.3.0).
 * Single-CPU, preemptive priority scheduler with aging. Task slots:
 *   0 shell (kernel), 1 idle (kernel), 2 kworker (kernel), 3..11 user slots.
 * Timer preemption switches ring-3 tasks directly from the PIT IRQ path.
 * Kernel-mode tasks are not preempted; they reschedule at explicit waits
 * (idle, kworker sleep, syscalls, wait_users). Wait states are separate
 * channels: console, IPC (pipes/messages), child wait, and timer sleep.
 */
#include "kernel.h"
#include "io.h"

#define MAX_TASKS          12
#define SLOT_SHELL         0
#define SLOT_IDLE          1
#define SLOT_KWORKER       2
#define USER_SLOT_FIRST    3
#define TASK_KSTACK_PAGES  4u
#define TASK_KSTACK_REGION_PAGES (TASK_KSTACK_PAGES + 1u)
#define TASK_SLICE_TICKS   2u
#define TASK_NAME_MAX      16
#define TASK_FPU_BYTES     4096u
#define TASK_FPU_ALIGN     64u
#define PRIO_SHELL         9
#define PRIO_KWORKER       2
#define PRIO_IDLE          0
#define AGING_TICKS        4u
#define AGING_MAX_BONUS    5u
#define WAIT_TICKS_CAP     120u

enum {
    TASK_FREE = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_BLOCKED_CONSOLE,
    TASK_BLOCKED_IPC,
    TASK_BLOCKED_WAIT,
    TASK_SLEEPING,
    TASK_ZOMBIE
};

enum {
    KIND_KERNEL = 0,
    KIND_SHELL,
    KIND_IDLE,
    KIND_KWORKER,
    KIND_USER
};

typedef struct Task {
    int state;
    int kind;
    int is_user;
    int pid;
    int parent_pid;
    int wait_pid;
    char name[TASK_NAME_MAX];
    u64 kstack_base;
    u64 kstack_top;
    u64 rsp;
    u64 cr3;
    u64 *pml4;
    u64 entry;
    u64 user_rsp;
    u64 heap_start;
    u64 heap_end;
    u64 wake_tick;
    u64 wait_ticks;
    int priority;
    int exit_status;
    int faulted;
    u64 fault_vector;
    u64 fault_cr2;
    u32 slice;
    FdSlot fds[YEE_FD_MAX];
} Task;

static Task g_tasks[MAX_TASKS];
/* One 64-byte-aligned XSAVE area per task (x87, SSE, and YMM state when AVX
 * is active; the first 512 bytes also form a valid FXSAVE fallback area). */
static u8 g_fpu_state[MAX_TASKS][TASK_FPU_BYTES] __attribute__((aligned(TASK_FPU_ALIGN)));
/* Static kernel stacks: page 0 of each region is an unmapped guard page; the
 * remaining four pages form the stack. User kernel stacks use the same layout
 * from pmm_alloc_pages() and restore the identity PTE before freeing. */
static u8 g_idle_stack_region[TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE]
    __attribute__((aligned(4096)));
static u8 g_kworker_stack_region[TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE]
    __attribute__((aligned(4096)));
static volatile int g_current;
static volatile int g_sched_active;
static volatile u32 g_need_resched;
static u64 g_kernel_cr3;
static int g_next_pid;
static u64 g_spawned_total;
static u64 g_exited_total;
static u64 g_fault_total;
static volatile u64 g_kworker_loops;

/* Build a clean save image: default x87 control word, empty x87 stack, default
 * MXCSR, zero XMM/YMM registers. On XSAVE hosts, XSTATE_BV marks x87, SSE and
 * AVX as present; XRSTOR loads it on a task's first run. */
static void fpu_init_state(u8 *area) {
    u16 fcw = 0x037Fu;
    u32 mxcsr = 0x1F80u;
    u32 mxcsr_mask = 0xFFFFu;
    u64 xstate_bv = 0x7ULL;

    memset(area, 0, TASK_FPU_BYTES);
    memcpy(area + 0, &fcw, sizeof(fcw));
    memcpy(area + 24, &mxcsr, sizeof(mxcsr));
    memcpy(area + 28, &mxcsr_mask, sizeof(mxcsr_mask));
    if (cpu_xsave_active()) {
        /* XSAVE header at offset 512: x87|SSE|AVX in use, XCOMP_BV=0. */
        memcpy(area + 512, &xstate_bv, sizeof(xstate_bv));
    }
}

static void fpu_save(u8 *area) {
    if (!cpu_fpu_active()) return;
    if (cpu_xsave_active()) {
        u32 lo = 0x7u, hi = 0u;
        __asm__ volatile("xsave64 (%0)" : : "r"(area), "a"(lo), "d"(hi) : "memory");
    } else {
        __asm__ volatile("fxsave64 (%0)" : : "r"(area) : "memory");
    }
}

static void fpu_restore(const u8 *area) {
    if (!cpu_fpu_active()) return;
    if (cpu_xsave_active()) {
        u32 lo = 0x7u, hi = 0u;
        __asm__ volatile("xrstor64 (%0)" : : "r"(area), "a"(lo), "d"(hi) : "memory");
    } else {
        __asm__ volatile("fxrstor64 (%0)" : : "r"(area) : "memory");
    }
}

static u64 effective_priority(int priority, u64 wait_ticks, int kind) {
    u64 bonus;
    if (kind == KIND_IDLE) return 0;
    bonus = wait_ticks / AGING_TICKS;
    if (bonus > AGING_MAX_BONUS) bonus = AGING_MAX_BONUS;
    return (u64)priority + bonus;
}

/* Pick the highest effective-priority READY task, scanning round-robin from
 * the task after prev_i; ties go to the first task in that order. */
static int pick_next(int prev_i) {
    int k;
    int best = -1;
    u64 best_eff = 0;

    for (k = 1; k <= MAX_TASKS; k++) {
        int i = (prev_i + k) % MAX_TASKS;
        Task *t = &g_tasks[i];
        u64 eff;
        if (t->state != TASK_READY) continue;
        eff = effective_priority(t->priority, t->wait_ticks, t->kind);
        if (best < 0 || eff > best_eff) {
            best = i;
            best_eff = eff;
        }
    }
    return best;
}

static int user_exists(void) {
    int i;
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (!t->is_user) continue;
        if (t->state == TASK_READY || t->state == TASK_RUNNING ||
            t->state == TASK_BLOCKED_CONSOLE || t->state == TASK_BLOCKED_IPC ||
            t->state == TASK_BLOCKED_WAIT || t->state == TASK_SLEEPING) {
            return 1;
        }
    }
    return 0;
}

static void maybe_wake_shell(void) {
    if (g_tasks[SLOT_SHELL].state == TASK_BLOCKED && !user_exists()) {
        g_tasks[SLOT_SHELL].state = TASK_READY;
    }
}

static void wake_parent(int child_pid, int parent_pid) {
    int i;
    if (parent_pid == 0) return; /* shell reaps orphans after the demo */
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->is_user && t->state == TASK_BLOCKED_WAIT && t->pid == parent_pid &&
            (t->wait_pid <= 0 || t->wait_pid == child_pid)) {
            t->state = TASK_READY;
        }
    }
}

static void switch_to(int prev_i, int next_i) {
    Task *prev = &g_tasks[prev_i];
    Task *next = &g_tasks[next_i];

    next->state = TASK_RUNNING;
    next->slice = TASK_SLICE_TICKS;
    next->wait_ticks = 0;
    g_current = next_i;
    g_need_resched = 0;

    tss_set_rsp0(next->kstack_top);
    syscall_set_kstack_top(next->kstack_top);
    percpu_note_context_switch(next->kstack_top);
    /* Save the outgoing task's x87/SSE/AVX state and load the incoming state. */
    fpu_save(g_fpu_state[prev_i]);
    fpu_restore(g_fpu_state[next_i]);
    vmm_load_cr3(next->is_user ? next->cr3 : g_kernel_cr3);
    context_switch(&prev->rsp, next->rsp);
}

/* Reschedule the current task. Interrupts must be disabled. */
static void sched_reschedule(void) {
    int prev_i = g_current;
    Task *prev = &g_tasks[prev_i];
    int next_i;

    if (prev->state == TASK_RUNNING) {
        prev->state = TASK_READY;
        prev->slice = TASK_SLICE_TICKS;
    }
    next_i = pick_next(prev_i);
    if (next_i < 0) panic("scheduler has no runnable task");
    if (next_i == prev_i) {
        prev->state = TASK_RUNNING;
        prev->slice = TASK_SLICE_TICKS;
        prev->wait_ticks = 0;
        g_need_resched = 0;
        return;
    }
    switch_to(prev_i, next_i);
}

/* Context frame for a brand-new kernel thread. The extra pad word keeps the
 * C entry function at the SysV stack alignment (RSP % 16 == 8 on entry). */
static u64 setup_kernel_context(u64 top, void (*entry)(void)) {
    u64 *sp = (u64 *)(uintptr_t)(top - 8u);
    *--sp = (u64)(uintptr_t)entry; /* return address */
    *--sp = 0; /* rbp */
    *--sp = 0; /* rbx */
    *--sp = 0; /* r12 */
    *--sp = 0; /* r13 */
    *--sp = 0; /* r14 */
    *--sp = 0; /* r15 */
    return (u64)(uintptr_t)sp;
}

/* Allocate one guard page plus TASK_KSTACK_PAGES stack pages. The returned
 * stack base is the page above the guard page. */
static int alloc_kstack_region(u64 *base_out, u64 *top_out) {
    u64 region = pmm_alloc_pages(TASK_KSTACK_REGION_PAGES);
    if (region == 0u) return -1;
    memset((void *)(uintptr_t)region, 0, TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE);
    if (vmm_guard_page(region) != 0) {
        pmm_free_pages(region, TASK_KSTACK_REGION_PAGES);
        return -1;
    }
    *base_out = region + YEE_PAGE_SIZE;
    *top_out = region + TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE;
    return 0;
}

static void free_kstack_region(u64 stack_base) {
    u64 guard;
    if (stack_base == 0u) return;
    guard = stack_base - YEE_PAGE_SIZE;
    (void)vmm_unguard_page(guard);
    pmm_free_pages(guard, TASK_KSTACK_REGION_PAGES);
}

static void idle_entry(void) {
    for (;;) {
        cli();
        sched_yield();
        __asm__ volatile("sti\n\thlt\n\tcli" ::: "memory");
    }
}

static void kworker_entry(void) {
    kprintf("YEEYEEOS_KTHREAD name=kworker ready\n");
    for (;;) {
        g_kworker_loops++;
        sched_sleep_ticks(40u);
    }
}

static void close_all_fds(Task *t) {
    int i;
    for (i = 0; i < YEE_FD_MAX; i++) {
        if (t->fds[i].type == FD_PIPE_READ || t->fds[i].type == FD_PIPE_WRITE) {
            ipc_fd_release(t->fds[i].type, t->fds[i].pipe_id);
        }
        t->fds[i].type = FD_NONE;
        t->fds[i].pipe_id = 0;
    }
}

static void reap_slot(int i) {
    Task *t = &g_tasks[i];
    if (t->pml4 != (u64 *)0) vmm_destroy_user_address_space(t->pml4);
    free_kstack_region(t->kstack_base);
    memset(t, 0, sizeof(*t));
    t->state = TASK_FREE;
}

static void wake_sleepers(void) {
    u64 now = pit_ticks();
    int i;
    for (i = 1; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->state == TASK_SLEEPING && now >= t->wake_tick) {
            t->state = TASK_READY;
            t->wait_ticks = 0;
        }
    }
}

void sched_init(void) {
    Task *shell, *idle, *kworker;
    u64 idle_region = (u64)(uintptr_t)&g_idle_stack_region[0];
    u64 kworker_region = (u64)(uintptr_t)&g_kworker_stack_region[0];

    if (vmm_guard_page(idle_region) != 0 || vmm_guard_page(kworker_region) != 0) {
        panic("kernel stack guard setup failed");
    }
    memset(g_tasks, 0, sizeof(g_tasks));
    for (int i = 0; i < MAX_TASKS; i++) {
        fpu_init_state(g_fpu_state[i]);
    }
    g_kernel_cr3 = vmm_current_cr3();
    g_next_pid = 1;
    g_spawned_total = 0;
    g_exited_total = 0;
    g_fault_total = 0;
    g_kworker_loops = 0;
    g_need_resched = 0;

    shell = &g_tasks[SLOT_SHELL];
    shell->state = TASK_RUNNING;
    shell->kind = KIND_SHELL;
    shell->is_user = 0;
    shell->pid = 0;
    shell->priority = PRIO_SHELL;
    strncpy(shell->name, "shell", TASK_NAME_MAX - 1u);
    shell->kstack_top = (u64)(uintptr_t)&kernel_stack_top[0];
    shell->cr3 = g_kernel_cr3;
    shell->slice = TASK_SLICE_TICKS;

    idle = &g_tasks[SLOT_IDLE];
    idle->kind = KIND_IDLE;
    idle->priority = PRIO_IDLE;
    strncpy(idle->name, "idle", TASK_NAME_MAX - 1u);
    idle->kstack_base = idle_region + YEE_PAGE_SIZE;
    idle->kstack_top = idle_region + TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE;
    idle->rsp = setup_kernel_context(idle->kstack_top, idle_entry);
    idle->cr3 = g_kernel_cr3;
    idle->state = TASK_READY;

    kworker = &g_tasks[SLOT_KWORKER];
    kworker->kind = KIND_KWORKER;
    kworker->priority = PRIO_KWORKER;
    strncpy(kworker->name, "kworker", TASK_NAME_MAX - 1u);
    kworker->kstack_base = kworker_region + YEE_PAGE_SIZE;
    kworker->kstack_top = kworker_region + TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE;
    kworker->rsp = setup_kernel_context(kworker->kstack_top, kworker_entry);
    kworker->cr3 = g_kernel_cr3;
    kworker->state = TASK_READY;

    g_current = SLOT_SHELL;
    tss_set_rsp0(shell->kstack_top);
    syscall_set_kstack_top(shell->kstack_top);
    percpu_set_kernel_stack(shell->kstack_top);
    syscall_init();
    g_sched_active = 1;
}

int sched_spawn_user(const char *name, const u8 *image, u64 image_size) {
    int slot = -1;
    int i;
    u64 image_pages, page, *pml4 = (u64 *)0;
    u64 *sp;
    Task task;

    if (!g_sched_active || !cpu_has_syscall()) return -1;
    if (image == (const u8 *)0 || image_size == 0u || image_size > YEE_USER_IMAGE_MAX) return -1;

    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_FREE) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -1;

    /* Never leak a previous task's FPU/SSE/AVX registers into a reused slot. */
    fpu_init_state(g_fpu_state[slot]);
    memset(&task, 0, sizeof(task));
    image_pages = (image_size + YEE_PAGE_SIZE - 1ULL) >> 12;

    pml4 = vmm_create_user_address_space();
    if (pml4 == (u64 *)0) return -1;

    /* Image pages: present, user, read-only, executable (RX). */
    page = pmm_alloc_pages(image_pages);
    if (page == 0u) goto fail;
    memset((void *)(uintptr_t)page, 0, (size_t)(image_pages << 12));
    memcpy((void *)(uintptr_t)page, image, (size_t)image_size);
    for (i = 0; (u64)i < image_pages; i++) {
        if (vmm_map_page(pml4, YEE_USER_BASE + ((u64)i << 12),
                         page + ((u64)i << 12),
                         YEE_PTE_PRESENT | YEE_PTE_USER) != 0) {
            int j;
            for (j = i + 1; (u64)j < image_pages; j++) {
                pmm_free_page(page + ((u64)j << 12));
            }
            goto fail;
        }
    }

    /* User stack pages: present, user, writable, non-executable (RW/NX).
     * One unmapped guard page sits immediately below the stack. */
    page = pmm_alloc_pages(YEE_USER_STACK_PAGES);
    if (page == 0u) goto fail;
    memset((void *)(uintptr_t)page, 0, (size_t)YEE_USER_STACK_BYTES);
    for (i = 0; (u64)i < YEE_USER_STACK_PAGES; i++) {
        u64 va = YEE_USER_STACK_TOP - YEE_USER_STACK_BYTES + ((u64)i << 12);
        if (vmm_map_page(pml4, va, page + ((u64)i << 12),
                         YEE_PTE_PRESENT | YEE_PTE_WRITE | YEE_PTE_USER | YEE_PTE_NX) != 0) {
            int j;
            for (j = i + 1; (u64)j < YEE_USER_STACK_PAGES; j++) {
                pmm_free_page(page + ((u64)j << 12));
            }
            goto fail;
        }
    }

    if (alloc_kstack_region(&task.kstack_base, &task.kstack_top) != 0) goto fail;

    /* First context_switch on this task returns into task_start_asm. */
    sp = (u64 *)(uintptr_t)task.kstack_top;
    *--sp = (u64)(uintptr_t)&task_start_asm; /* return address */
    *--sp = 0; /* rbp */
    *--sp = 0; /* rbx */
    *--sp = 0; /* r12 */
    *--sp = 0; /* r13 */
    *--sp = 0; /* r14 */
    *--sp = 0; /* r15 */

    task.state = TASK_READY;
    task.kind = KIND_USER;
    task.is_user = 1;
    task.pid = g_next_pid++;
    task.parent_pid = 0;
    task.priority = YEE_PRIO_DEFAULT;
    strncpy(task.name, name != (const char *)0 ? name : "user", TASK_NAME_MAX - 1u);
    task.rsp = (u64)(uintptr_t)sp;
    task.cr3 = (u64)(uintptr_t)pml4;
    task.pml4 = pml4;
    task.entry = YEE_USER_BASE;
    task.user_rsp = YEE_USER_STACK_TOP - 8ULL; /* SysV function-entry alignment */
    task.heap_start = YEE_USER_HEAP_START;
    task.heap_end = YEE_USER_HEAP_START;
    task.exit_status = 0;
    task.slice = TASK_SLICE_TICKS;
    task.fds[0].type = FD_CONSOLE_IN;
    task.fds[1].type = FD_CONSOLE_OUT;
    task.fds[2].type = FD_CONSOLE_OUT;

    g_tasks[slot] = task;
    g_spawned_total++;
    kprintf("[PROC] spawned pid=%d name=%s entry=0x%llx user_rsp=0x%llx kstack=0x%llx cr3=0x%llx\n",
            task.pid, task.name, (unsigned long long)task.entry,
            (unsigned long long)task.user_rsp, (unsigned long long)task.kstack_top,
            (unsigned long long)task.cr3);
    return task.pid;

fail:
    if (pml4 != (u64 *)0) vmm_destroy_user_address_space(pml4);
    free_kstack_region(task.kstack_base);
    return -1;
}

void sched_yield(void) {
    u64 flags;

    if (!g_sched_active) return;
    flags = irq_save();
    if (g_tasks[g_current].state == TASK_RUNNING) {
        g_need_resched = 1;
        sched_reschedule();
    }
    irq_restore(flags);
}

/* Called from the PIT IRQ handler after EOI, with interrupts disabled. */
void sched_timer_irq(Registers *regs) {
    Task *cur;
    int i;

    if (!g_sched_active) return;
    wake_sleepers();
    /* Age READY user tasks while they wait for the CPU. */
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->is_user && t->state == TASK_READY && t->wait_ticks < WAIT_TICKS_CAP) {
            t->wait_ticks++;
        }
    }
    if ((regs->cs & 3u) != 3u) return; /* do not preempt kernel-mode code */
    cur = &g_tasks[g_current];
    if (!cur->is_user || cur->state != TASK_RUNNING) return;
    if (cur->slice > 0u) cur->slice--;
    if (cur->slice == 0u) {
        g_need_resched = 1;
        sched_reschedule();
    }
}

/* Sleep the current task for at least ticks PIT ticks. Works for user
 * syscalls and kernel threads. */
void sched_sleep_ticks(u64 ticks) {
    u64 flags;
    Task *cur;

    if (!g_sched_active) return;
    flags = irq_save();
    cur = &g_tasks[g_current];
    if (cur->state == TASK_RUNNING) {
        if (ticks == 0u) {
            sched_reschedule();
        } else {
            cur->wake_tick = pit_ticks() + ticks;
            cur->state = TASK_SLEEPING;
            sched_reschedule();
        }
    }
    irq_restore(flags);
}

/* Block the current user task until keyboard input is queued. */
void sched_block_on_console(void) {
    int prev_i = g_current;
    Task *prev = &g_tasks[prev_i];
    int next_i;
    u64 flags = irq_save();

    if (!prev->is_user || prev->state != TASK_RUNNING) {
        irq_restore(flags);
        return;
    }
    prev->state = TASK_BLOCKED_CONSOLE;
    kprintf("YEEYEEOS_TASK_BLOCK pid=%d wait=console\n", prev->pid);
    next_i = pick_next(prev_i);
    if (next_i < 0) panic("Blocked user has no runnable task");
    switch_to(prev_i, next_i);
    irq_restore(flags);
}

/* Block the current user task on an IPC wait channel (pipe or message). */
void sched_block_ipc(const char *wait) {
    int prev_i = g_current;
    Task *prev = &g_tasks[prev_i];
    int next_i;
    u64 flags = irq_save();

    if (!prev->is_user || prev->state != TASK_RUNNING) {
        irq_restore(flags);
        return;
    }
    prev->state = TASK_BLOCKED_IPC;
    kprintf("YEEYEEOS_TASK_BLOCK pid=%d wait=%s\n", prev->pid,
            wait != (const char *)0 ? wait : "ipc");
    next_i = pick_next(prev_i);
    if (next_i < 0) panic("Blocked IPC task has no runnable task");
    switch_to(prev_i, next_i);
    irq_restore(flags);
}

/* Called from keyboard_push() in IRQ context. */
void sched_console_input(void) {
    int i;

    if (!g_sched_active) return;
    for (i = 0; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->state == TASK_BLOCKED_CONSOLE && (t->is_user || i == SLOT_SHELL)) {
            t->state = TASK_READY;
            if (t->is_user) {
                kprintf("YEEYEEOS_TASK_WAKE pid=%d wait=console\n", t->pid);
            }
        }
    }
}

/* Called by IPC when data, space, EOF, or a message changes state. */
void sched_ipc_wake_all(void) {
    int i;
    if (!g_sched_active) return;
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->is_user && t->state == TASK_BLOCKED_IPC) {
            t->state = TASK_READY;
        }
    }
}

/* Block the kernel shell task while it waits for a keyboard character. This
 * lets the idle and kworker tasks run while no user process needs the CPU. */
void sched_shell_idle(void) {
    u64 flags = irq_save();
    Task *shell = &g_tasks[SLOT_SHELL];
    int next_i;

    if (g_current != SLOT_SHELL || shell->state != TASK_RUNNING) {
        irq_restore(flags);
        return;
    }
    shell->state = TASK_BLOCKED_CONSOLE;
    next_i = pick_next(SLOT_SHELL);
    if (next_i < 0) {
        shell->state = TASK_RUNNING;
        irq_restore(flags);
        return;
    }
    switch_to(SLOT_SHELL, next_i);
    irq_restore(flags);
}

void sched_wait_users(void) {
    for (;;) {
        u64 flags = irq_save();
        int next_i;

        if (!user_exists()) {
            if (g_tasks[SLOT_SHELL].state == TASK_BLOCKED) {
                g_tasks[SLOT_SHELL].state = TASK_RUNNING;
            }
            irq_restore(flags);
            return;
        }
        next_i = pick_next(SLOT_SHELL);
        if (next_i < 0) panic("scheduler has no runnable task");
        g_tasks[SLOT_SHELL].state = TASK_BLOCKED;
        switch_to(SLOT_SHELL, next_i);
        /* Resumed when all user processes are gone (zombies or freed). */
        irq_restore(flags);
    }
}

void sched_exit_current(int status) {
    int prev_i = g_current;
    Task *t = &g_tasks[prev_i];
    int next_i;

    (void)irq_save();
    if (!t->is_user) {
        kprintf("[PROC] non-user task requested exit\n");
        for (;;) {
            cli();
            hlt();
        }
    }
    close_all_fds(t);
    t->state = TASK_ZOMBIE;
    t->exit_status = status;
    g_exited_total++;
    kprintf("YEEYEEOS_PROC_EXIT pid=%d status=%d ticks=%llu\n",
            t->pid, status, (unsigned long long)pit_ticks());
    wake_parent(t->pid, t->parent_pid);
    maybe_wake_shell();
    next_i = pick_next(prev_i);
    if (next_i < 0) panic("User exit with no runnable task");
    switch_to(prev_i, next_i);
    panic("Zombie process resumed");
}

void sched_user_fault(Registers *regs) {
    int prev_i = g_current;
    Task *t = &g_tasks[prev_i];
    int next_i;
    u64 cr2;

    (void)irq_save();
    if (!t->is_user) panic_exception(regs);
    cr2 = (regs->vector == 14u) ? read_cr2() : 0u;
    close_all_fds(t);
    t->state = TASK_ZOMBIE;
    t->faulted = 1;
    t->exit_status = -1;
    t->fault_vector = regs->vector;
    t->fault_cr2 = cr2;
    g_fault_total++;
    kprintf("YEEYEEOS_PROC_FAULT pid=%d vector=%llu rip=0x%llx cr2=0x%llx error=0x%llx\n",
            t->pid, (unsigned long long)regs->vector,
            (unsigned long long)regs->rip, (unsigned long long)cr2,
            (unsigned long long)regs->error_code);
    wake_parent(t->pid, t->parent_pid);
    maybe_wake_shell();
    next_i = pick_next(prev_i);
    if (next_i < 0) panic("User fault with no runnable task");
    switch_to(prev_i, next_i);
    panic("Faulted process resumed");
}

int sched_reap_zombies(void) {
    int i, reaped = 0;
    u64 flags = irq_save();

    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->state != TASK_ZOMBIE) continue;
        reap_slot(i);
        reaped++;
    }
    irq_restore(flags);
    return reaped;
}

/* Prioritised scheduling and aging self-test (pure function checks). */
int sched_priority_self_test(void) {
    if (effective_priority(5, 0, KIND_USER) <= effective_priority(3, 0, KIND_USER)) return 0;
    if (effective_priority(3, 20, KIND_USER) <= effective_priority(5, 0, KIND_USER)) return 0;
    if (effective_priority(1, 1000, KIND_USER) > (u64)(YEE_PRIO_MAX + AGING_MAX_BONUS)) return 0;
    if (effective_priority(9, 1000, KIND_IDLE) != 0) return 0;
    return 1;
}

/* Verify static idle/kworker guards and the dynamic user-kstack allocator:
 * guard unmapped while in use, stack mapped, and guard mapping restored on free. */
int sched_kstack_guards_self_test(void) {
    u64 base = 0, top = 0, guard;
    u64 idle_region = (u64)(uintptr_t)&g_idle_stack_region[0];
    u64 kworker_region = (u64)(uintptr_t)&g_kworker_stack_region[0];
    int ok = 1;

    if (vmm_identity_mapped(idle_region) || vmm_identity_mapped(kworker_region)) ok = 0;
    if (!vmm_identity_mapped(idle_region + YEE_PAGE_SIZE) ||
        !vmm_identity_mapped(kworker_region + YEE_PAGE_SIZE)) {
        ok = 0;
    }
    if (alloc_kstack_region(&base, &top) != 0) return 0;
    guard = base - YEE_PAGE_SIZE;
    if (vmm_identity_mapped(guard)) ok = 0;
    if (!vmm_identity_mapped(base) || !vmm_identity_mapped(top - 1ULL)) ok = 0;
    free_kstack_region(base);
    if (!vmm_identity_mapped(guard)) ok = 0;
    return ok;
}

/* Fault injection: allocate a guarded kernel stack (the same path as user
 * tasks) and write its guard page. A correct kernel panics with #PF CR2 = guard. */
void sched_fault_inject_kstack_guard(void) {
    u64 base = 0, top = 0, guard;
    if (alloc_kstack_region(&base, &top) != 0) {
        panic("fault injection kernel stack allocation failed");
    }
    guard = base - YEE_PAGE_SIZE;
    kprintf("YEEYEEOS_FAULT_INJECT case=kstack_guard addr=0x%llx\n",
            (unsigned long long)guard);
    *(volatile u8 *)(uintptr_t)guard = 0x5A;
    kprintf("YEEYEEOS_FAULT_INJECT_RESULT case=kstack_guard survived=1\n");
    free_kstack_region(base);
}

u64 sched_kworker_loops(void) {
    return g_kworker_loops;
}

static const char *state_name(int state) {
    switch (state) {
    case TASK_FREE: return "free";
    case TASK_READY: return "ready";
    case TASK_RUNNING: return "running";
    case TASK_BLOCKED: return "blocked";
    case TASK_BLOCKED_CONSOLE: return "console";
    case TASK_BLOCKED_IPC: return "ipc";
    case TASK_BLOCKED_WAIT: return "wait";
    case TASK_SLEEPING: return "sleep";
    case TASK_ZOMBIE: return "zombie";
    default: return "unknown";
    }
}

void sched_print_tasks(void) {
    int i;
    klog("SCHEDULER (single CPU, priority + aging)");
    klog("  shell: prio=%d state=%s", g_tasks[SLOT_SHELL].priority,
         state_name(g_tasks[SLOT_SHELL].state));
    klog("  idle: prio=%d state=%s", PRIO_IDLE, state_name(g_tasks[SLOT_IDLE].state));
    klog("  kworker: prio=%d loops=%llu state=%s", PRIO_KWORKER,
         (unsigned long long)g_kworker_loops, state_name(g_tasks[SLOT_KWORKER].state));
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (!t->is_user || t->state == TASK_FREE) continue;
        klog("  pid=%d %s prio=%d state=%s parent=%d heap=%llu",
             t->pid, t->name, t->priority, state_name(t->state), t->parent_pid,
             (unsigned long long)(t->heap_end - t->heap_start));
    }
}

/* fork(): clone the caller's address space, file descriptors, priority, heap
 * window, and live FPU/SSE/AVX state. The child resumes the same syscall
 * return path with RAX = 0; the parent returns the child PID. */
long sched_fork_current(const SyscallFrame *frame) {
    int parent_i = g_current;
    Task *parent = &g_tasks[parent_i];
    Task nt;
    int slot = -1, i;
    u64 cr3, kstack_base = 0, kstack_top = 0;
    SyscallFrame *cf;
    u64 *sp;
    u64 flags;

    if (frame == (const SyscallFrame *)0) return -1;
    flags = irq_save();
    if (!parent->is_user || parent->state != TASK_RUNNING) {
        irq_restore(flags);
        return -1;
    }
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_FREE) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        irq_restore(flags);
        return -1;
    }
    cr3 = vmm_clone_user_address_space(parent->pml4);
    if (cr3 == 0u) {
        irq_restore(flags);
        return -1;
    }
    if (alloc_kstack_region(&kstack_base, &kstack_top) != 0) {
        vmm_destroy_user_address_space((u64 *)(uintptr_t)cr3);
        irq_restore(flags);
        return -1;
    }

    memset(&nt, 0, sizeof(nt));
    nt.state = TASK_READY;
    nt.kind = KIND_USER;
    nt.is_user = 1;
    nt.pid = g_next_pid++;
    nt.parent_pid = parent->pid;
    nt.priority = parent->priority;
    strncpy(nt.name, parent->name, TASK_NAME_MAX - 1u);
    nt.kstack_base = kstack_base;
    nt.kstack_top = kstack_top;
    nt.cr3 = cr3;
    nt.pml4 = (u64 *)(uintptr_t)cr3;
    nt.entry = parent->entry;
    nt.user_rsp = parent->user_rsp;
    nt.heap_start = parent->heap_start;
    nt.heap_end = parent->heap_end;
    nt.slice = TASK_SLICE_TICKS;
    memcpy(nt.fds, parent->fds, sizeof(nt.fds));
    for (i = 0; i < YEE_FD_MAX; i++) {
        if (nt.fds[i].type == FD_PIPE_READ || nt.fds[i].type == FD_PIPE_WRITE) {
            ipc_fd_ref(nt.fds[i].type, nt.fds[i].pipe_id);
        }
    }

    /* Child kernel stack: a copy of the syscall frame with RAX = 0 sits at the
     * top, with a context frame below it that returns through syscall_ret_frame. */
    cf = (SyscallFrame *)(uintptr_t)(nt.kstack_top - sizeof(SyscallFrame));
    memcpy(cf, frame, sizeof(SyscallFrame));
    cf->rax = 0;
    sp = (u64 *)(uintptr_t)cf;
    *--sp = (u64)(uintptr_t)&syscall_ret_frame; /* return address */
    *--sp = 0; /* rbp */
    *--sp = 0; /* rbx */
    *--sp = 0; /* r12 */
    *--sp = 0; /* r13 */
    *--sp = 0; /* r14 */
    *--sp = 0; /* r15 */
    nt.rsp = (u64)(uintptr_t)sp;

    /* Save the caller's live registers as the child's initial FPU image. */
    fpu_init_state(g_fpu_state[slot]);
    fpu_save(g_fpu_state[slot]);

    g_tasks[slot] = nt;
    g_spawned_total++;
    kprintf("YEEYEEOS_PROC_FORK parent=%d pid=%d\n", parent->pid, nt.pid);
    irq_restore(flags);
    return nt.pid;
}

long sched_setprio_current(int prio) {
    Task *t = &g_tasks[g_current];
    if (!t->is_user || prio < YEE_PRIO_MIN || prio > YEE_PRIO_MAX) return -1;
    t->priority = prio;
    return 0;
}

long sched_waitpid_current(long pid, int *status_out) {
    u64 flags = irq_save();
    int me = g_current;
    int my_pid = g_tasks[me].pid;

    if (!g_tasks[me].is_user || pid == 0 || pid < -1) {
        irq_restore(flags);
        return -1;
    }
    for (;;) {
        int i;
        int found = 0;
        for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
            Task *t = &g_tasks[i];
            if (!t->is_user || t->state == TASK_FREE || t->parent_pid != my_pid) continue;
            if (pid > 0 && (long)t->pid != pid) continue;
            found = 1;
            if (t->state == TASK_ZOMBIE) {
                int child_pid = t->pid;
                if (status_out != (int *)0) *status_out = t->exit_status;
                reap_slot(i);
                irq_restore(flags);
                return (long)child_pid;
            }
        }
        if (!found) {
            irq_restore(flags);
            return -1;
        }
        g_tasks[me].state = TASK_BLOCKED_WAIT;
        g_tasks[me].wait_pid = (int)pid;
        sched_reschedule();
    }
}

/* exec(program_id): load a static ELF64 image and replace the caller's address
 * space. Returns 0 with the new RIP/RSP for the syscall return path. */
long sched_exec_current(const u8 *elf, u64 size, u64 *entry_out, u64 *rsp_out) {
    Task *cur = &g_tasks[g_current];
    u64 *new_pml4 = (u64 *)0;
    u64 entry = 0;
    u64 *old_pml4;
    u64 flags;

    if (!cur->is_user) return -1;
    if (elf64_load_user_image(elf, size, &new_pml4, &entry) != 0) return -1;
    flags = irq_save();
    old_pml4 = cur->pml4;
    cur->pml4 = new_pml4;
    cur->cr3 = (u64)(uintptr_t)new_pml4;
    cur->entry = entry;
    cur->user_rsp = YEE_USER_STACK_TOP - 8ULL;
    cur->heap_start = YEE_USER_HEAP_START;
    cur->heap_end = YEE_USER_HEAP_START;
    cur->wait_ticks = 0;
    fpu_init_state(g_fpu_state[g_current]);
    vmm_load_cr3(cur->cr3);
    fpu_restore(g_fpu_state[g_current]);
    vmm_destroy_user_address_space(old_pml4);
    if (entry_out != (u64 *)0) *entry_out = entry;
    if (rsp_out != (u64 *)0) *rsp_out = cur->user_rsp;
    kprintf("YEEYEEOS_PROC_EXEC pid=%d entry=0x%llx\n", cur->pid,
            (unsigned long long)entry);
    irq_restore(flags);
    return 0;
}

/* brk(addr): grow or shrink the per-process heap. Page-granular, RW/NX. */
u64 sched_brk_current(u64 addr) {
    Task *cur = &g_tasks[g_current];
    u64 new_end, va, flags;

    if (!cur->is_user) return 0u;
    if (addr == 0u) return cur->heap_end;
    if (addr < YEE_USER_HEAP_START || addr > YEE_USER_HEAP_LIMIT) return cur->heap_end;
    new_end = (addr + 0xFFFULL) & ~0xFFFULL;
    if (new_end > YEE_USER_HEAP_LIMIT) return cur->heap_end;
    flags = irq_save();
    if (new_end > cur->heap_end) {
        u64 old_end = cur->heap_end;
        for (va = old_end; va < new_end; va += 0x1000ULL) {
            u64 page = pmm_alloc_page();
            if (page == 0u ||
                (memset((void *)(uintptr_t)page, 0, YEE_PAGE_SIZE),
                 vmm_map_page(cur->pml4, va, page,
                              YEE_PTE_USER | YEE_PTE_WRITE | YEE_PTE_NX) != 0)) {
                if (page != 0u) pmm_free_page(page);
                for (u64 undo = old_end; undo < va; undo += 0x1000ULL) {
                    (void)vmm_unmap_page(cur->pml4, undo);
                }
                irq_restore(flags);
                return cur->heap_end;
            }
        }
        cur->heap_end = new_end;
    } else if (new_end < cur->heap_end) {
        for (va = new_end; va < cur->heap_end; va += 0x1000ULL) {
            (void)vmm_unmap_page(cur->pml4, va);
        }
        cur->heap_end = new_end;
    }
    irq_restore(flags);
    return cur->heap_end;
}

int sched_fd_install_current(u8 type, u8 pipe_id) {
    Task *t = &g_tasks[g_current];
    int i;
    if (!t->is_user) return -1;
    for (i = 0; i < YEE_FD_MAX; i++) {
        if (t->fds[i].type == FD_NONE) {
            t->fds[i].type = type;
            t->fds[i].pipe_id = pipe_id;
            return i;
        }
    }
    return -1;
}

int sched_fd_get_current(int fd, FdSlot *out) {
    Task *t = &g_tasks[g_current];
    if (out == (FdSlot *)0 || !t->is_user || fd < 0 || fd >= YEE_FD_MAX) return -1;
    if (t->fds[fd].type == FD_NONE) return -1;
    *out = t->fds[fd];
    return 0;
}

int sched_fd_take_current(int fd, FdSlot *out) {
    if (sched_fd_get_current(fd, out) != 0) return -1;
    sched_fd_clear_current(fd);
    return 0;
}

void sched_fd_clear_current(int fd) {
    Task *t = &g_tasks[g_current];
    if (!t->is_user || fd < 0 || fd >= YEE_FD_MAX) return;
    t->fds[fd].type = FD_NONE;
    t->fds[fd].pipe_id = 0;
}

void sched_enter_first(void) {
    Task *t = &g_tasks[g_current];

    tss_set_rsp0(t->kstack_top);
    syscall_set_kstack_top(t->kstack_top);
    percpu_set_kernel_stack(t->kstack_top);
    vmm_load_cr3(t->cr3);
    user_enter(t->entry, t->user_rsp);
    panic("user_enter returned");
}

u64 sched_current_pid(void) {
    return (u64)g_tasks[g_current].pid;
}

u64 *sched_current_pml4(void) {
    return g_tasks[g_current].pml4;
}

u64 sched_spawned_total(void) {
    return g_spawned_total;
}

u64 sched_exited_total(void) {
    return g_exited_total;
}

u64 sched_fault_total(void) {
    return g_fault_total;
}
