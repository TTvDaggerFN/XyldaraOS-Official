/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS scheduler and process objects (0.2.0).
 * Single-CPU, preemptive round-robin scheduler for one kernel task (the
 * interactive shell, task 0) and up to seven ring-3 user processes.
 * Timer preemption switches user-mode tasks directly from the PIT IRQ path.
 * Kernel-mode execution is not preempted; tasks reschedule at syscall exit
 * (yield/exit) or when the shell blocks and waits for processes.
 */
#include "kernel.h"
#include "io.h"

#define MAX_TASKS          8
#define TASK_KSTACK_PAGES  4u
#define TASK_SLICE_TICKS   2u
#define TASK_NAME_MAX      16
#define TASK_FPU_BYTES     4096u
#define TASK_FPU_ALIGN     64u

enum {
    TASK_FREE = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_BLOCKED_CONSOLE,
    TASK_ZOMBIE
};

typedef struct Task {
    int state;
    int is_user;
    int pid;
    char name[TASK_NAME_MAX];
    u64 kstack_base;
    u64 kstack_top;
    u64 rsp;
    u64 cr3;
    u64 *pml4;
    u64 entry;
    u64 user_rsp;
    int exit_status;
    int faulted;
    u64 fault_vector;
    u64 fault_cr2;
    u32 slice;
} Task;

static Task g_tasks[MAX_TASKS];
/* One 64-byte-aligned XSAVE area per task (x87, SSE, and YMM state when AVX
 * is active; the first 512 bytes also form a valid FXSAVE fallback area). */
static u8 g_fpu_state[MAX_TASKS][TASK_FPU_BYTES] __attribute__((aligned(TASK_FPU_ALIGN)));
static volatile int g_current;
static volatile int g_sched_active;
static volatile u32 g_need_resched;
static u64 g_kernel_cr3;
static int g_next_pid;
static u64 g_spawned_total;
static u64 g_exited_total;
static u64 g_fault_total;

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

static int find_next(int prev_i) {
    int k;
    for (k = 1; k < MAX_TASKS; k++) {
        int i = (prev_i + k) % MAX_TASKS;
        if (g_tasks[i].state == TASK_READY) return i;
    }
    return -1;
}

static int user_runnable(void) {
    int i;
    for (i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].is_user &&
            (g_tasks[i].state == TASK_READY || g_tasks[i].state == TASK_RUNNING)) {
            return 1;
        }
    }
    return 0;
}

static int user_exists(void) {
    int i;
    for (i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].is_user &&
            (g_tasks[i].state == TASK_READY || g_tasks[i].state == TASK_RUNNING ||
             g_tasks[i].state == TASK_BLOCKED_CONSOLE)) {
            return 1;
        }
    }
    return 0;
}

static void maybe_wake_shell(int prev_i) {
    if (prev_i != 0 && !user_runnable() && g_tasks[0].state == TASK_BLOCKED) {
        g_tasks[0].state = TASK_READY;
    }
}

static void switch_to(int prev_i, int next_i) {
    Task *prev = &g_tasks[prev_i];
    Task *next = &g_tasks[next_i];

    next->state = TASK_RUNNING;
    next->slice = TASK_SLICE_TICKS;
    g_current = next_i;
    g_need_resched = 0;

    tss_set_rsp0(next->kstack_top);
    syscall_set_kstack_top(next->kstack_top);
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
    next_i = find_next(prev_i);
    if (next_i < 0) {
        if (prev->state == TASK_READY) {
            prev->state = TASK_RUNNING;
            prev->slice = TASK_SLICE_TICKS;
            g_need_resched = 0;
            return;
        }
        if (prev_i != 0) {
            g_tasks[0].state = TASK_READY;
            next_i = 0;
        } else {
            panic("scheduler has no runnable task");
        }
    }
    if (next_i == prev_i) {
        prev->state = TASK_RUNNING;
        prev->slice = TASK_SLICE_TICKS;
        g_need_resched = 0;
        return;
    }
    switch_to(prev_i, next_i);
}

void sched_init(void) {
    Task *shell;

    memset(g_tasks, 0, sizeof(g_tasks));
    for (int i = 0; i < MAX_TASKS; i++) {
        fpu_init_state(g_fpu_state[i]);
    }
    g_kernel_cr3 = vmm_current_cr3();
    g_next_pid = 1;
    g_spawned_total = 0;
    g_exited_total = 0;
    g_fault_total = 0;
    g_need_resched = 0;

    shell = &g_tasks[0];
    shell->state = TASK_RUNNING;
    shell->is_user = 0;
    shell->pid = 0;
    strncpy(shell->name, "shell", TASK_NAME_MAX - 1u);
    shell->kstack_top = (u64)(uintptr_t)&kernel_stack_top[0];
    shell->cr3 = g_kernel_cr3;
    shell->slice = TASK_SLICE_TICKS;

    g_current = 0;
    tss_set_rsp0(shell->kstack_top);
    syscall_set_kstack_top(shell->kstack_top);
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

    for (i = 1; i < MAX_TASKS; i++) {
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

    task.kstack_base = pmm_alloc_pages(TASK_KSTACK_PAGES);
    if (task.kstack_base == 0u) goto fail;
    memset((void *)(uintptr_t)task.kstack_base, 0, TASK_KSTACK_PAGES * YEE_PAGE_SIZE);
    task.kstack_top = task.kstack_base + TASK_KSTACK_PAGES * YEE_PAGE_SIZE;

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
    task.is_user = 1;
    task.pid = g_next_pid++;
    strncpy(task.name, name != (const char *)0 ? name : "user", TASK_NAME_MAX - 1u);
    task.rsp = (u64)(uintptr_t)sp;
    task.cr3 = (u64)(uintptr_t)pml4;
    task.pml4 = pml4;
    task.entry = YEE_USER_BASE;
    task.user_rsp = YEE_USER_STACK_TOP - 8ULL; /* SysV function-entry alignment */
    task.exit_status = 0;
    task.slice = TASK_SLICE_TICKS;

    g_tasks[slot] = task;
    g_spawned_total++;
    kprintf("[PROC] spawned pid=%d name=%s entry=0x%llx user_rsp=0x%llx kstack=0x%llx cr3=0x%llx\n",
            task.pid, task.name, (unsigned long long)task.entry,
            (unsigned long long)task.user_rsp, (unsigned long long)task.kstack_top,
            (unsigned long long)task.cr3);
    return task.pid;

fail:
    if (pml4 != (u64 *)0) vmm_destroy_user_address_space(pml4);
    if (task.kstack_base != 0u) pmm_free_pages(task.kstack_base, TASK_KSTACK_PAGES);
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

    if (!g_sched_active) return;
    if ((regs->cs & 3u) != 3u) return; /* do not preempt kernel-mode code */
    cur = &g_tasks[g_current];
    if (!cur->is_user || cur->state != TASK_RUNNING) return;
    if (cur->slice > 0u) cur->slice--;
    if (cur->slice == 0u) {
        g_need_resched = 1;
        sched_reschedule();
    }
}

/* Block the current user task until keyboard input is queued. Called from
 * read(0, ...) with interrupts disabled; resumes in the same syscall after a
 * keyboard IRQ marks the task READY. If no user task is runnable, switch back
 * to the waiting shell task so sched_wait_users() can idle with hlt. */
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
    next_i = find_next(prev_i);
    if (next_i < 0) {
        if (g_tasks[0].state == TASK_BLOCKED) g_tasks[0].state = TASK_READY;
        next_i = find_next(prev_i);
    }
    if (next_i < 0) panic("Blocked user has no runnable task");
    switch_to(prev_i, next_i);
    irq_restore(flags);
}

/* Called from keyboard_push() in IRQ context. Wake console readers; the
 * scheduler picks them up at the next switch (or the idle shell loop). */
void sched_console_input(void) {
    int i;

    if (!g_sched_active) return;
    for (i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].is_user && g_tasks[i].state == TASK_BLOCKED_CONSOLE) {
            g_tasks[i].state = TASK_READY;
            kprintf("YEEYEEOS_TASK_WAKE pid=%d wait=console\n", g_tasks[i].pid);
        }
    }
}

void sched_wait_users(void) {
    for (;;) {
        u64 flags = irq_save();
        int next_i;

        if (!user_exists()) {
            if (g_tasks[0].state == TASK_BLOCKED) g_tasks[0].state = TASK_RUNNING;
            irq_restore(flags);
            return;
        }
        next_i = find_next(0);
        if (next_i < 0) {
            /* Only console readers are blocked. Idle in the shell task until
             * keyboard or timer IRQs make a user task runnable again. */
            g_tasks[0].state = TASK_RUNNING;
            __asm__ volatile("sti\n\thlt" ::: "memory");
            continue;
        }
        g_tasks[0].state = TASK_BLOCKED;
        switch_to(0, next_i);
        /* Resumed when no runnable user task remains. */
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
    t->state = TASK_ZOMBIE;
    t->exit_status = status;
    g_exited_total++;
    kprintf("YEEYEEOS_PROC_EXIT pid=%d status=%d ticks=%llu\n",
            t->pid, status, (unsigned long long)pit_ticks());
    maybe_wake_shell(prev_i);
    next_i = find_next(prev_i);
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
    maybe_wake_shell(prev_i);
    next_i = find_next(prev_i);
    if (next_i < 0) panic("User fault with no runnable task");
    switch_to(prev_i, next_i);
    panic("Faulted process resumed");
}

int sched_reap_zombies(void) {
    int i, reaped = 0;
    u64 flags = irq_save();

    for (i = 1; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->state != TASK_ZOMBIE) continue;
        if (t->pml4 != (u64 *)0) vmm_destroy_user_address_space(t->pml4);
        if (t->kstack_base != 0u) pmm_free_pages(t->kstack_base, TASK_KSTACK_PAGES);
        memset(t, 0, sizeof(*t));
        t->state = TASK_FREE;
        reaped++;
    }
    irq_restore(flags);
    return reaped;
}

void sched_enter_first(void) {
    Task *t = &g_tasks[g_current];

    tss_set_rsp0(t->kstack_top);
    syscall_set_kstack_top(t->kstack_top);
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
