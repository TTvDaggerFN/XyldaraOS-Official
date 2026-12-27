/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * YeeYeeOS scheduler and process objects (0.3.0, multi-CPU scheduling).
 * Priority scheduler with aging over 12 task slots:
 *   0 shell (kernel), 1 idle (kernel), 2 kworker (kernel), 3..11 user slots.
 * Kernel tasks stay on the bootstrap CPU. Every online CPU picks READY user
 * tasks from the shared run queue, so idle APs pull work and user tasks can
 * migrate at scheduling points. Kernel-mode code is not preempted; timer
 * preemption switches ring-3 tasks directly from each CPU's vector 32 path.
 * When a user task becomes READY, wake paths send vector 49 reschedule IPIs
 * to idle APs so they pull the new work at once instead of waiting for their
 * next timer tick.
 *
 * One global scheduler lock covers the task table, file descriptors, IPC
 * state, and blocked-console wakeups. It is held across context switches and
 * released by the task that runs next (or in its first-run entry when it is
 * new). Resource allocation, page-table teardown, and guard-page changes run
 * outside the lock so TLB shootdowns never wait on a CPU spinning for it.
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
    TASK_RESERVED,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_BLOCKED_CONSOLE,
    TASK_BLOCKED_IPC,
    TASK_BLOCKED_WAIT,
    TASK_SLEEPING,
    TASK_ZOMBIE,
    TASK_REAPING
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
    int owner_cpu;
    FdSlot fds[YEE_FD_MAX];
} Task;

static Task g_tasks[MAX_TASKS];
/* One 64-byte-aligned XSAVE area per task (x87, SSE, and YMM state when AVX
 * is active; the first 512 bytes also form a valid FXSAVE fallback area). */
static u8 g_fpu_state[MAX_TASKS][TASK_FPU_BYTES] __attribute__((aligned(TASK_FPU_ALIGN)));
/* Idle context FPU save area for each application processor. */
static u8 g_ap_idle_fpu[PERCPU_MAX_CPUS][TASK_FPU_BYTES]
    __attribute__((aligned(TASK_FPU_ALIGN)));
/* Static kernel stacks: page 0 of each region is an unmapped guard page; the
 * remaining four pages form the stack. User kernel stacks use the same layout
 * from pmm_alloc_pages() and restore the identity PTE before freeing. */
static u8 g_idle_stack_region[TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE]
    __attribute__((aligned(4096)));
static u8 g_kworker_stack_region[TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE]
    __attribute__((aligned(4096)));
static u64 g_ap_idle_rsp[PERCPU_MAX_CPUS];
static Spinlock g_sched_lock = SPINLOCK_INIT;
static volatile int g_sched_active;
static int g_ap_dispatch_hold;
static int g_ap_kernel_dispatch;
static u64 g_kernel_cr3;
static int g_next_pid;
static u64 g_spawned_total;
static u64 g_exited_total;
static u64 g_fault_total;
static volatile u64 g_kworker_loops;

u64 sched_lock_irqsave(void) {
    return spin_lock_irqsave(&g_sched_lock);
}

void sched_unlock_irqrestore(u64 flags) {
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

/* First-run paths of new tasks call this because the CPU that switched to
 * them holds g_sched_lock across the context switch. */
void sched_release_sched_lock(void) {
    spin_unlock(&g_sched_lock);
}

/* Caller holds the scheduler lock. Wake idle APs when READY user work (or
 * AP-eligible kernel work while AP kernel dispatch is enabled) may be
 * available so they pull it at once instead of waiting for a timer tick.
 * While a spawn batch is open APs cannot pick tasks. */
static void kick_idle_aps_locked(void) {
    if (g_ap_dispatch_hold > 0) return;
    smp_resched_ipi_idle_aps();
}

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

/* Pick the highest effective-priority READY task for a CPU, scanning
 * round-robin from the task after prev_i. CPU 0 may run kernel and user
 * tasks; application processors run READY user tasks and, when AP kernel
 * dispatch is enabled, READY kernel tasks other than the CPU0 shell and
 * global idle task. */
static int pick_next_locked(u32 cpu, int prev_i) {
    int k;
    int best = -1;
    u64 best_eff = 0;

    if (cpu == 0u) {
        for (k = 1; k <= MAX_TASKS; k++) {
            int i = (prev_i + k + MAX_TASKS) % MAX_TASKS;
            Task *t = &g_tasks[i];
            u64 eff;
            if (t->state != TASK_READY) continue;
            eff = effective_priority(t->priority, t->wait_ticks, t->kind);
            if (best < 0 || eff > best_eff) {
                best = i;
                best_eff = eff;
            }
        }
    } else {
        /* APs wait until the bootstrap CPU finishes a spawn batch, so all
         * demo PIDs exist before any of them starts running. */
        if (g_ap_dispatch_hold > 0) return -1;
        for (k = 1; k <= MAX_TASKS; k++) {
            int i = (prev_i + k + MAX_TASKS) % MAX_TASKS;
            Task *t = &g_tasks[i];
            u64 eff;
            if (t->state != TASK_READY) continue;
            if (!t->is_user) {
                if (!g_ap_kernel_dispatch) continue;
                if (i == SLOT_SHELL || i == SLOT_IDLE) continue;
            }
            eff = effective_priority(t->priority, t->wait_ticks, t->kind);
            if (best < 0 || eff > best_eff) {
                best = i;
                best_eff = eff;
            }
        }
    }
    return best;
}

/* Caller holds the scheduler lock. */
static int user_exists_locked(void) {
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

/* Caller holds the scheduler lock. */
static void maybe_wake_shell_locked(void) {
    if (g_tasks[SLOT_SHELL].state == TASK_BLOCKED && !user_exists_locked()) {
        g_tasks[SLOT_SHELL].state = TASK_READY;
    }
}

/* Caller holds the scheduler lock. */
static void wake_parent_locked(int child_pid, int parent_pid) {
    int i;
    int woke = 0;
    if (parent_pid == 0) return; /* shell reaps orphans after the demo */
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->is_user && t->state == TASK_BLOCKED_WAIT && t->pid == parent_pid &&
            (t->wait_pid <= 0 || t->wait_pid == child_pid)) {
            t->state = TASK_READY;
            woke = 1;
        }
    }
    if (woke) kick_idle_aps_locked();
}

/* Switch from prev_i to next_i. Called with g_sched_lock held and interrupts
 * disabled; the task that runs next releases the lock (first-run entries call
 * sched_release_sched_lock). prev_i == -1 is an AP idle context. */
static void switch_to_locked(u32 cpu, int prev_i, int next_i) {
    Task *next = &g_tasks[next_i];
    u64 *prev_rsp_slot;
    u8 *prev_fpu;

    next->state = TASK_RUNNING;
    next->slice = TASK_SLICE_TICKS;
    next->wait_ticks = 0;
    next->owner_cpu = (int)cpu;
    percpu_set_current_slot(next_i);
    gdt_set_rsp0_cpu(cpu, next->kstack_top);
    percpu_note_context_switch(next->kstack_top);
    if (next->is_user) {
        percpu_note_user_dispatch((u64)(u32)next->pid);
    } else {
        percpu_note_kernel_dispatch((u32)next_i);
    }

    if (prev_i >= 0) {
        prev_rsp_slot = &g_tasks[prev_i].rsp;
        prev_fpu = g_fpu_state[prev_i];
    } else {
        prev_rsp_slot = &g_ap_idle_rsp[cpu];
        prev_fpu = g_ap_idle_fpu[cpu];
    }
    fpu_save(prev_fpu);
    fpu_restore(g_fpu_state[next_i]);
    vmm_load_cr3(next->is_user ? next->cr3 : g_kernel_cr3);
    context_switch(prev_rsp_slot, next->rsp);
    /* Resumed later: the switching CPU held g_sched_lock for us. */
    spin_unlock(&g_sched_lock);
}

/* Switch an AP from its current user task to its per-CPU idle context. Lock
 * is held; the idle context releases it on resume. */
static void switch_to_idle_locked(u32 cpu, int prev_i) {
    Task *prev = &g_tasks[prev_i];
    u64 idle_top = percpu_idle_stack_top(cpu);

    percpu_set_current_slot(-1);
    gdt_set_rsp0_cpu(cpu, idle_top);
    percpu_note_context_switch(idle_top);
    fpu_save(g_fpu_state[prev_i]);
    fpu_restore(g_ap_idle_fpu[cpu]);
    vmm_load_cr3(g_kernel_cr3);
    context_switch(&prev->rsp, g_ap_idle_rsp[cpu]);
    spin_unlock(&g_sched_lock);
}

/* prev_i must already be non-RUNNING (or -1 for AP idle). Picks and switches.
 * Returns 1 if it switched (the lock has been released when this context is
 * resumed), or 0 if nothing changed and the caller still holds the lock. */
static int resched_locked(u32 cpu, int prev_i) {
    int next = pick_next_locked(cpu, prev_i);

    if (next < 0) {
        if (prev_i >= 0) {
            switch_to_idle_locked(cpu, prev_i);
            return 1;
        }
        return 0;
    }
    if (next == prev_i) {
        Task *t = &g_tasks[prev_i];
        t->state = TASK_RUNNING;
        t->slice = TASK_SLICE_TICKS;
        t->wait_ticks = 0;
        return 0;
    }
    switch_to_locked(cpu, prev_i, next);
    return 1;
}

/* Context frame for a brand-new kernel thread. The first instruction of each
 * kernel entry releases the scheduler lock held across its first switch. */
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
 * stack base is the page above the guard page. Runs outside the scheduler
 * lock because guard changes can trigger a TLB shootdown. */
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
    sched_release_sched_lock();
    for (;;) {
        cli();
        sched_yield();
        __asm__ volatile("sti\n\thlt\n\tcli" ::: "memory");
    }
}

static void kworker_entry(void) {
    sched_release_sched_lock();
    kprintf("YEEYEEOS_KTHREAD name=kworker ready\n");
    for (;;) {
        __atomic_fetch_add(&g_kworker_loops, 1ULL, __ATOMIC_RELAXED);
        sched_sleep_ticks(40u);
    }
}

/* Caller holds the scheduler lock. */
static void close_all_fds_locked(Task *t) {
    int i;
    for (i = 0; i < YEE_FD_MAX; i++) {
        if (t->fds[i].type == FD_PIPE_READ || t->fds[i].type == FD_PIPE_WRITE) {
            ipc_fd_release_locked(t->fds[i].type, t->fds[i].pipe_id);
        }
        t->fds[i].type = FD_NONE;
        t->fds[i].pipe_id = 0;
    }
}

/* Turn a zombie slot into TASK_REAPING and return its resources so the caller
 * can destroy them outside the lock (guard unmap triggers a TLB shootdown). */
static void detach_zombie_locked(int i, int *pid_out, u64 *pml4_out,
                                 u64 *kstack_base_out) {
    Task *t = &g_tasks[i];
    *pid_out = t->pid;
    *pml4_out = (u64)(uintptr_t)t->pml4;
    *kstack_base_out = t->kstack_base;
    memset(t, 0, sizeof(*t));
    t->state = TASK_REAPING;
}

static void finish_reap(int i) {
    u64 flags = sched_lock_irqsave();
    memset(&g_tasks[i], 0, sizeof(Task));
    g_tasks[i].state = TASK_FREE;
    sched_unlock_irqrestore(flags);
}

static void teardown_task_resources(u64 pml4_addr, u64 kstack_base) {
    if (pml4_addr != 0u) {
        vmm_destroy_user_address_space((u64 *)(uintptr_t)pml4_addr);
    }
    free_kstack_region(kstack_base);
}

/* Caller holds the scheduler lock. */
static void wake_sleepers_locked(void) {
    u64 now = pit_ticks();
    int i;
    int woke_ap_task = 0;
    for (i = 1; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->state == TASK_SLEEPING && now >= t->wake_tick) {
            t->state = TASK_READY;
            t->wait_ticks = 0;
            if (t->is_user) {
                woke_ap_task = 1;
            } else if (g_ap_kernel_dispatch && t->kind == KIND_KWORKER) {
                woke_ap_task = 1;
            }
        }
    }
    if (woke_ap_task) kick_idle_aps_locked();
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
    for (int i = 0; i < PERCPU_MAX_CPUS; i++) {
        fpu_init_state(g_ap_idle_fpu[i]);
        g_ap_idle_rsp[i] = 0u;
    }
    g_kernel_cr3 = vmm_current_cr3();
    g_next_pid = 1;
    g_spawned_total = 0;
    g_exited_total = 0;
    g_fault_total = 0;
    g_kworker_loops = 0;
    g_ap_dispatch_hold = 0;
    g_ap_kernel_dispatch = 0;

    shell = &g_tasks[SLOT_SHELL];
    shell->state = TASK_RUNNING;
    shell->kind = KIND_SHELL;
    shell->is_user = 0;
    shell->pid = 0;
    shell->priority = PRIO_SHELL;
    shell->owner_cpu = 0;
    strncpy(shell->name, "shell", TASK_NAME_MAX - 1u);
    shell->kstack_top = (u64)(uintptr_t)&kernel_stack_top[0];
    shell->cr3 = g_kernel_cr3;
    shell->slice = TASK_SLICE_TICKS;

    idle = &g_tasks[SLOT_IDLE];
    idle->kind = KIND_IDLE;
    idle->priority = PRIO_IDLE;
    idle->owner_cpu = -1;
    strncpy(idle->name, "idle", TASK_NAME_MAX - 1u);
    idle->kstack_base = idle_region + YEE_PAGE_SIZE;
    idle->kstack_top = idle_region + TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE;
    idle->rsp = setup_kernel_context(idle->kstack_top, idle_entry);
    idle->cr3 = g_kernel_cr3;
    idle->state = TASK_READY;

    kworker = &g_tasks[SLOT_KWORKER];
    kworker->kind = KIND_KWORKER;
    kworker->priority = PRIO_KWORKER;
    kworker->owner_cpu = -1;
    strncpy(kworker->name, "kworker", TASK_NAME_MAX - 1u);
    kworker->kstack_base = kworker_region + YEE_PAGE_SIZE;
    kworker->kstack_top = kworker_region + TASK_KSTACK_REGION_PAGES * YEE_PAGE_SIZE;
    kworker->rsp = setup_kernel_context(kworker->kstack_top, kworker_entry);
    kworker->cr3 = g_kernel_cr3;
    kworker->state = TASK_READY;

    percpu_set_current_slot(SLOT_SHELL);
    tss_set_rsp0(shell->kstack_top);
    percpu_set_kernel_stack(shell->kstack_top);
    syscall_init();
    g_sched_active = 1;
}

/* Hold application processors off READY user tasks while the bootstrap CPU
 * creates a batch of processes (currently the six-process user demo). */
void sched_begin_user_batch(void) {
    u64 flags = sched_lock_irqsave();
    g_ap_dispatch_hold++;
    sched_unlock_irqrestore(flags);
}

void sched_end_user_batch(void) {
    u64 flags = sched_lock_irqsave();
    if (g_ap_dispatch_hold > 0) g_ap_dispatch_hold--;
    kick_idle_aps_locked();
    sched_unlock_irqrestore(flags);
}

/* Opt-in AP kernel-task dispatch. When enabled, APs may pick READY kernel
 * tasks other than the CPU0 shell and global idle task (the built-in kworker
 * is the first user). Default off keeps normal boot, user-demo and idle
 * behavior deterministic; the `ktasks` QA command enables it temporarily. */
void sched_set_ap_kernel_dispatch(int enabled) {
    u64 flags = sched_lock_irqsave();
    g_ap_kernel_dispatch = enabled ? 1 : 0;
    if (g_ap_kernel_dispatch) {
        Task *kw = &g_tasks[SLOT_KWORKER];
        if (kw->state == TASK_SLEEPING) {
            kw->wake_tick = pit_ticks();
            kw->state = TASK_READY;
            kw->wait_ticks = 0;
        }
        kick_idle_aps_locked();
    }
    sched_unlock_irqrestore(flags);
}

#define AP_KTASK_MIN_DISPATCHES 3u
#define AP_KTASK_TIMEOUT_TICKS  600u

/* QA helper for the `ktasks` shell command. Enables AP kernel-task dispatch
 * while the shell keeps CPU0 busy, waits for the kworker to be dispatched on
 * application processors several times, then disables the path and reports
 * per-CPU kernel/user dispatch deltas. */
int sched_ap_kernel_test(void) {
    u64 before_k[PERCPU_MAX_CPUS];
    u64 before_u[PERCPU_MAX_CPUS];
    u32 cpus = percpu_online_count();
    u32 i;
    u64 loops_before = sched_kworker_loops();
    u64 loops_after;
    u64 total = 0u;
    u64 distinct = 0u;
    u64 start;
    int owner_cpu = -1;
    int ok = 1;
    u64 flags;

    if (cpus > PERCPU_MAX_CPUS) cpus = (u32)PERCPU_MAX_CPUS;
    if (!g_sched_active || cpus < 2u) {
        kprintf("YEEYEEOS_AP_KTASK result=FAIL cpus=%u reason=no_aps\n",
                (unsigned)cpus);
        return 0;
    }
    for (i = 0u; i < cpus; i++) {
        CpuState *c = percpu_state(i);
        before_k[i] = (c != (CpuState *)0)
            ? __atomic_load_n(&c->kernel_dispatches, __ATOMIC_RELAXED) : 0u;
        before_u[i] = (c != (CpuState *)0)
            ? __atomic_load_n(&c->user_dispatches, __ATOMIC_RELAXED) : 0u;
    }

    flags = sched_lock_irqsave();
    g_ap_kernel_dispatch = 1;
    {
        Task *kw = &g_tasks[SLOT_KWORKER];
        if (kw->state == TASK_SLEEPING) {
            kw->wake_tick = pit_ticks();
            kw->state = TASK_READY;
            kw->wait_ticks = 0;
        }
    }
    kick_idle_aps_locked();
    sched_unlock_irqrestore(flags);

    /* Keep CPU0 in this kernel command (not runnable shell scheduling), so
     * only APs can pick the READY kworker while dispatch is enabled. */
    start = pit_ticks();
    for (;;) {
        u64 sum = 0u;
        for (i = 1u; i < cpus; i++) {
            CpuState *c = percpu_state(i);
            if (c != (CpuState *)0) {
                u64 now = __atomic_load_n(&c->kernel_dispatches, __ATOMIC_RELAXED);
                if (now >= before_k[i]) sum += now - before_k[i];
            }
        }
        total = sum;
        if (sum >= AP_KTASK_MIN_DISPATCHES) break;
        if ((u64)(pit_ticks() - start) >= (u64)AP_KTASK_TIMEOUT_TICKS) {
            ok = 0;
            break;
        }
        __asm__ volatile("pause");
    }

    /* Stop new AP kernel picks, then wait for an in-flight kworker run to
     * park itself in sched_sleep_ticks(). */
    flags = sched_lock_irqsave();
    g_ap_kernel_dispatch = 0;
    sched_unlock_irqrestore(flags);
    start = pit_ticks();
    for (;;) {
        int st;
        flags = sched_lock_irqsave();
        st = g_tasks[SLOT_KWORKER].state;
        owner_cpu = g_tasks[SLOT_KWORKER].owner_cpu;
        sched_unlock_irqrestore(flags);
        if (st != TASK_RUNNING) break;
        if ((u64)(pit_ticks() - start) >= 20u) break;
        __asm__ volatile("pause");
    }
    loops_after = sched_kworker_loops();

    total = 0u;
    distinct = 0u;
    {
        u64 user_delta_total = 0u;
        for (i = 1u; i < cpus; i++) {
            CpuState *c = percpu_state(i);
            u64 dk = 0u, du = 0u;
            if (c != (CpuState *)0) {
                u64 nk = __atomic_load_n(&c->kernel_dispatches, __ATOMIC_RELAXED);
                u64 nu = __atomic_load_n(&c->user_dispatches, __ATOMIC_RELAXED);
                if (nk >= before_k[i]) dk = nk - before_k[i];
                if (nu >= before_u[i]) du = nu - before_u[i];
            }
            total += dk;
            user_delta_total += du;
            if (dk > 0u) distinct++;
            kprintf("YEEYEEOS_AP_KTASK_CPU cpu=%u kernel_dispatches=%llu delta=%llu user_dispatches_delta=%llu\n",
                    (unsigned)i, (unsigned long long)(before_k[i] + dk),
                    (unsigned long long)dk, (unsigned long long)du);
        }
        if (user_delta_total != 0u) ok = 0;
    }
    if (total < AP_KTASK_MIN_DISPATCHES || distinct == 0u) ok = 0;
    if (owner_cpu < 1) ok = 0;
    if (loops_after <= loops_before) ok = 0;
    kprintf("YEEYEEOS_AP_KTASK result=%s cpus=%u ap_dispatches=%llu ap_cpus=%u owner_cpu=%d loops_before=%llu loops_after=%llu\n",
            ok ? "PASS" : "FAIL", (unsigned)cpus,
            (unsigned long long)total, (unsigned)distinct, owner_cpu,
            (unsigned long long)loops_before, (unsigned long long)loops_after);
    return ok;
}

/* AP idle loop: pull READY tasks from the shared run queue (user tasks and,
 * when enabled, AP-eligible kernel tasks), or halt with interrupts enabled
 * until the AP's LAPIC timer or a reschedule IPI wakes this loop. idle_waiting
 * is published under g_sched_lock so a wake-up path that makes work READY
 * sends vector 49 to this CPU. */
void sched_ap_start(void) {
    u32 cpu = percpu_current_id();
    CpuState *c = percpu_current();

    if (cpu == 0u) panic("sched_ap_start called on bootstrap CPU");
    for (;;) {
        u64 flags = irq_save();
        int next;

        spin_lock(&g_sched_lock);
        next = pick_next_locked(cpu, -1);
        if (next < 0) {
            __atomic_store_n(&c->idle_waiting, 1u, __ATOMIC_RELEASE);
            spin_unlock(&g_sched_lock);
            irq_restore(flags);
            __asm__ volatile("sti\n\thlt\n\tcli" ::: "memory");
            continue;
        }
        __atomic_store_n(&c->idle_waiting, 0u, __ATOMIC_RELEASE);
        switch_to_locked(cpu, -1, next);
        /* Resumed when this CPU has no runnable user task left. */
        irq_restore(flags);
    }
}

int sched_spawn_user(const char *name, const u8 *image, u64 image_size) {
    int slot = -1;
    int i;
    int pid;
    u64 image_pages, page, *pml4 = (u64 *)0;
    u64 *sp;
    u64 flags;
    Task task;

    if (!g_sched_active || !cpu_has_syscall()) return -1;
    if (image == (const u8 *)0 || image_size == 0u || image_size > YEE_USER_IMAGE_MAX) return -1;

    flags = sched_lock_irqsave();
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_FREE) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        sched_unlock_irqrestore(flags);
        return -1;
    }
    g_tasks[slot].state = TASK_RESERVED;
    pid = g_next_pid++;
    sched_unlock_irqrestore(flags);

    memset(&task, 0, sizeof(task));
    image_pages = (image_size + YEE_PAGE_SIZE - 1ULL) >> 12;

    pml4 = vmm_create_user_address_space();
    if (pml4 == (u64 *)0) goto fail;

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

    /* Never leak a previous task's FPU/SSE/AVX registers into a reused slot. */
    fpu_init_state(g_fpu_state[slot]);

    task.state = TASK_READY;
    task.kind = KIND_USER;
    task.is_user = 1;
    task.pid = pid;
    task.parent_pid = 0;
    task.priority = YEE_PRIO_DEFAULT;
    task.owner_cpu = -1;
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

    flags = sched_lock_irqsave();
    g_tasks[slot] = task;
    g_spawned_total++;
    kick_idle_aps_locked();
    sched_unlock_irqrestore(flags);
    kprintf("[PROC] spawned pid=%d name=%s entry=0x%llx user_rsp=0x%llx kstack=0x%llx cr3=0x%llx\n",
            task.pid, task.name, (unsigned long long)task.entry,
            (unsigned long long)task.user_rsp, (unsigned long long)task.kstack_top,
            (unsigned long long)task.cr3);
    return task.pid;

fail:
    if (pml4 != (u64 *)0) vmm_destroy_user_address_space(pml4);
    free_kstack_region(task.kstack_base);
    flags = sched_lock_irqsave();
    memset(&g_tasks[slot], 0, sizeof(Task));
    g_tasks[slot].state = TASK_FREE;
    sched_unlock_irqrestore(flags);
    return -1;
}

void sched_yield(void) {
    u64 flags;
    int cur_i;
    u32 cpu;

    if (!g_sched_active) return;
    flags = sched_lock_irqsave();
    cur_i = percpu_current_slot();
    cpu = percpu_current_id();
    if (cur_i < 0 || g_tasks[cur_i].state != TASK_RUNNING) {
        sched_unlock_irqrestore(flags);
        return;
    }
    g_tasks[cur_i].state = TASK_READY;
    g_tasks[cur_i].slice = TASK_SLICE_TICKS;
    if (resched_locked(cpu, cur_i)) {
        irq_restore(flags);
    } else {
        sched_unlock_irqrestore(flags);
    }
}

/* Called from each CPU's timer IRQ after EOI, with interrupts disabled. */
void sched_timer_irq(Registers *regs) {
    Task *cur;
    int cur_i;
    u32 cpu;
    u64 flags;

    if (!g_sched_active) return;
    flags = irq_save();
    spin_lock(&g_sched_lock);
    cpu = percpu_current_id();
    if (cpu == 0u) {
        int i;
        wake_sleepers_locked();
        /* Age READY user tasks while they wait for any CPU. */
        for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
            Task *t = &g_tasks[i];
            if (t->is_user && t->state == TASK_READY && t->wait_ticks < WAIT_TICKS_CAP) {
                t->wait_ticks++;
            }
        }
    }
    cur_i = percpu_current_slot();
    if (cur_i < 0 || (regs->cs & 3u) != 3u) {
        spin_unlock(&g_sched_lock);
        irq_restore(flags);
        return;
    }
    cur = &g_tasks[cur_i];
    if (!cur->is_user || cur->state != TASK_RUNNING) {
        spin_unlock(&g_sched_lock);
        irq_restore(flags);
        return;
    }
    if (cur->slice > 0u) cur->slice--;
    if (cur->slice == 0u) {
        cur->state = TASK_READY;
        cur->slice = TASK_SLICE_TICKS;
        if (resched_locked(cpu, cur_i)) {
            irq_restore(flags);
            return;
        }
    }
    spin_unlock(&g_sched_lock);
    irq_restore(flags);
}

/* Sleep the current task for at least ticks global (100 Hz) ticks. Works for
 * user syscalls and kernel threads. */
void sched_sleep_ticks(u64 ticks) {
    u64 flags;
    int cur_i;
    u32 cpu;
    Task *cur;

    if (!g_sched_active) return;
    flags = sched_lock_irqsave();
    cur_i = percpu_current_slot();
    if (cur_i < 0) {
        sched_unlock_irqrestore(flags);
        return;
    }
    cur = &g_tasks[cur_i];
    cpu = percpu_current_id();
    if (cur->state == TASK_RUNNING) {
        if (ticks == 0u) {
            cur->state = TASK_READY;
            cur->slice = TASK_SLICE_TICKS;
        } else {
            cur->wake_tick = pit_ticks() + ticks;
            cur->state = TASK_SLEEPING;
        }
        if (resched_locked(cpu, cur_i)) {
            irq_restore(flags);
            return;
        }
    }
    sched_unlock_irqrestore(flags);
}

/* Block the current ring-3 task on console input. Caller holds the scheduler
 * lock; the lock is released on resume after input wakes this task. */
void sched_block_console_locked(void) {
    int prev_i = percpu_current_slot();
    Task *prev;
    u32 cpu = percpu_current_id();

    if (prev_i < 0) {
        spin_unlock(&g_sched_lock);
        return;
    }
    prev = &g_tasks[prev_i];
    if (!prev->is_user || prev->state != TASK_RUNNING) {
        spin_unlock(&g_sched_lock);
        return;
    }
    prev->state = TASK_BLOCKED_CONSOLE;
    kprintf("YEEYEEOS_TASK_BLOCK pid=%d wait=console\n", prev->pid);
    if (!resched_locked(cpu, prev_i)) {
        spin_unlock(&g_sched_lock);
    }
}

/* Block the current ring-3 task on an IPC wait channel. Caller holds the
 * scheduler lock; the lock is released on resume. */
void sched_block_ipc_locked(const char *wait) {
    int prev_i = percpu_current_slot();
    Task *prev;
    u32 cpu = percpu_current_id();

    if (prev_i < 0) {
        spin_unlock(&g_sched_lock);
        return;
    }
    prev = &g_tasks[prev_i];
    if (!prev->is_user || prev->state != TASK_RUNNING) {
        spin_unlock(&g_sched_lock);
        return;
    }
    prev->state = TASK_BLOCKED_IPC;
    kprintf("YEEYEEOS_TASK_BLOCK pid=%d wait=%s\n", prev->pid,
            wait != (const char *)0 ? wait : "ipc");
    if (!resched_locked(cpu, prev_i)) {
        spin_unlock(&g_sched_lock);
    }
}

/* Called from keyboard_push() with the scheduler lock held. */
void sched_console_input_locked(void) {
    int i;
    int woke_user = 0;

    if (!g_sched_active) return;
    for (i = 0; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->state == TASK_BLOCKED_CONSOLE && (t->is_user || i == SLOT_SHELL)) {
            t->state = TASK_READY;
            if (t->is_user) {
                kprintf("YEEYEEOS_TASK_WAKE pid=%d wait=console\n", t->pid);
                woke_user = 1;
            }
        }
    }
    if (woke_user) kick_idle_aps_locked();
}

/* Called by IPC when data, space, EOF, or a message changes state. Caller
 * holds the scheduler lock. */
void sched_ipc_wake_all_locked(void) {
    int i;
    int woke = 0;
    if (!g_sched_active) return;
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &g_tasks[i];
        if (t->is_user && t->state == TASK_BLOCKED_IPC) {
            t->state = TASK_READY;
            woke = 1;
        }
    }
    if (woke) kick_idle_aps_locked();
}

/* Block the kernel shell task while it waits for a keyboard character. The
 * queue check shares the scheduler lock, so a key that arrives in the window
 * between keyboard_getchar() and this call is not lost. */
void sched_shell_idle(void) {
    u64 flags = sched_lock_irqsave();
    Task *shell = &g_tasks[SLOT_SHELL];
    int cur_i = percpu_current_slot();

    if (cur_i != SLOT_SHELL || shell->state != TASK_RUNNING ||
        keyboard_has_input_locked()) {
        sched_unlock_irqrestore(flags);
        return;
    }
    shell->state = TASK_BLOCKED_CONSOLE;
    if (resched_locked(0u, SLOT_SHELL)) {
        irq_restore(flags);
        return;
    }
    sched_unlock_irqrestore(flags);
}

void sched_wait_users(void) {
    for (;;) {
        u64 flags = sched_lock_irqsave();

        if (!user_exists_locked()) {
            if (g_tasks[SLOT_SHELL].state == TASK_BLOCKED) {
                g_tasks[SLOT_SHELL].state = TASK_RUNNING;
            }
            sched_unlock_irqrestore(flags);
            return;
        }
        g_tasks[SLOT_SHELL].state = TASK_BLOCKED;
        if (resched_locked(0u, SLOT_SHELL)) {
            irq_restore(flags);
        } else {
            sched_unlock_irqrestore(flags);
        }
    }
}

void sched_exit_current(int status) {
    u64 flags = sched_lock_irqsave();
    int cur_i = percpu_current_slot();
    Task *t;
    u32 cpu = percpu_current_id();

    if (cur_i < 0) panic("Exit without a current task");
    t = &g_tasks[cur_i];
    if (!t->is_user) {
        sched_unlock_irqrestore(flags);
        kprintf("[PROC] non-user task requested exit\n");
        for (;;) {
            cli();
            hlt();
        }
    }
    close_all_fds_locked(t);
    t->state = TASK_ZOMBIE;
    t->exit_status = status;
    g_exited_total++;
    kprintf("YEEYEEOS_PROC_EXIT pid=%d status=%d ticks=%llu\n",
            t->pid, status, (unsigned long long)pit_ticks());
    wake_parent_locked(t->pid, t->parent_pid);
    maybe_wake_shell_locked();
    if (!resched_locked(cpu, cur_i)) {
        spin_unlock(&g_sched_lock);
    }
    panic("Zombie process resumed");
}

void sched_user_fault(Registers *regs) {
    u64 cr2 = (regs->vector == 14u) ? read_cr2() : 0u;
    u64 flags = sched_lock_irqsave();
    int cur_i = percpu_current_slot();
    Task *t;
    u32 cpu = percpu_current_id();

    if (cur_i < 0 || !g_tasks[cur_i].is_user) {
        sched_unlock_irqrestore(flags);
        panic_exception(regs);
    }
    t = &g_tasks[cur_i];
    close_all_fds_locked(t);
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
    wake_parent_locked(t->pid, t->parent_pid);
    maybe_wake_shell_locked();
    if (!resched_locked(cpu, cur_i)) {
        spin_unlock(&g_sched_lock);
    }
    panic("Faulted process resumed");
}

int sched_reap_zombies(void) {
    int reaped = 0;

    for (;;) {
        u64 flags = sched_lock_irqsave();
        int i, found = -1, pid = 0;
        u64 pml4_addr = 0, kstack_base = 0;

        for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
            if (g_tasks[i].state == TASK_ZOMBIE) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            sched_unlock_irqrestore(flags);
            break;
        }
        detach_zombie_locked(found, &pid, &pml4_addr, &kstack_base);
        sched_unlock_irqrestore(flags);
        (void)pid;
        teardown_task_resources(pml4_addr, kstack_base);
        finish_reap(found);
        reaped++;
    }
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
    return __atomic_load_n(&g_kworker_loops, __ATOMIC_RELAXED);
}

static const char *state_name(int state) {
    switch (state) {
    case TASK_FREE: return "free";
    case TASK_RESERVED: return "reserved";
    case TASK_READY: return "ready";
    case TASK_RUNNING: return "running";
    case TASK_BLOCKED: return "blocked";
    case TASK_BLOCKED_CONSOLE: return "console";
    case TASK_BLOCKED_IPC: return "ipc";
    case TASK_BLOCKED_WAIT: return "wait";
    case TASK_SLEEPING: return "sleep";
    case TASK_ZOMBIE: return "zombie";
    case TASK_REAPING: return "reaping";
    default: return "unknown";
    }
}

void sched_print_tasks(void) {
    Task snap[MAX_TASKS];
    u64 flags = sched_lock_irqsave();
    int i;

    memcpy(snap, g_tasks, sizeof(snap));
    sched_unlock_irqrestore(flags);

    klog("SCHEDULER (multi-CPU, priority + aging)");
    klog("  shell: prio=%d state=%s", snap[SLOT_SHELL].priority,
         state_name(snap[SLOT_SHELL].state));
    klog("  idle: prio=%d state=%s", PRIO_IDLE, state_name(snap[SLOT_IDLE].state));
    klog("  kworker: prio=%d loops=%llu state=%s cpu=%d", PRIO_KWORKER,
         (unsigned long long)sched_kworker_loops(), state_name(snap[SLOT_KWORKER].state),
         snap[SLOT_KWORKER].owner_cpu);
    for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
        Task *t = &snap[i];
        if (!t->is_user || t->state == TASK_FREE) continue;
        klog("  pid=%d %s prio=%d state=%s parent=%d heap=%llu cpu=%d",
             t->pid, t->name, t->priority, state_name(t->state), t->parent_pid,
             (unsigned long long)(t->heap_end - t->heap_start), t->owner_cpu);
    }
    for (i = 0; i < (int)PERCPU_MAX_CPUS; i++) {
        CpuState *c = percpu_state((u32)i);
        u64 switches, dispatches, last_pid, kdispatches, kslot;
        u32 resched_ipis, resched_wakes;
        if (c == (CpuState *)0 || !c->present) continue;
        switches = __atomic_load_n(&c->context_switches, __ATOMIC_RELAXED);
        dispatches = __atomic_load_n(&c->user_dispatches, __ATOMIC_RELAXED);
        last_pid = __atomic_load_n(&c->last_pid, __ATOMIC_RELAXED);
        resched_ipis = __atomic_load_n(&c->resched_ipis, __ATOMIC_RELAXED);
        resched_wakes = __atomic_load_n(&c->resched_wakes, __ATOMIC_RELAXED);
        kdispatches = __atomic_load_n(&c->kernel_dispatches, __ATOMIC_RELAXED);
        kslot = __atomic_load_n(&c->last_kernel_slot, __ATOMIC_RELAXED);
        klog("  cpu%u: switches=%llu user_dispatches=%llu last_pid=%llu",
             (unsigned)i, (unsigned long long)switches,
             (unsigned long long)dispatches, (unsigned long long)last_pid);
        klog("    cpu%u: resched_ipis=%u resched_wakes=%u kdisp=%llu kslot=%llu",
             (unsigned)i, (unsigned)resched_ipis, (unsigned)resched_wakes,
             (unsigned long long)kdispatches, (unsigned long long)kslot);
        kprintf("YEEYEEOS_SCHED cpu=%u switches=%llu user_dispatches=%llu last_pid=%llu resched_ipis=%u resched_wakes=%u kernel_dispatches=%llu last_kernel_slot=%llu\n",
                (unsigned)i, (unsigned long long)switches,
                (unsigned long long)dispatches, (unsigned long long)last_pid,
                (unsigned)resched_ipis, (unsigned)resched_wakes,
                (unsigned long long)kdispatches, (unsigned long long)kslot);
    }
}

/* fork(): clone the caller's address space, file descriptors, priority, heap
 * window, and live FPU/SSE/AVX state. The child resumes the same syscall
 * return path with RAX = 0; the parent returns the child PID. Address-space
 * clone and guarded-stack allocation run outside the scheduler lock. */
long sched_fork_current(const SyscallFrame *frame) {
    int slot = -1, i, pid, parent_pid;
    Task nt;
    u64 cr3 = 0, kstack_base = 0, kstack_top = 0;
    u64 *parent_pml4;
    u64 *sp;
    SyscallFrame *cf;
    u64 flags;

    if (frame == (const SyscallFrame *)0 || !g_sched_active) return -1;
    memset(&nt, 0, sizeof(nt));
    flags = sched_lock_irqsave();
    {
        int cur_i = percpu_current_slot();
        Task *parent;
        if (cur_i < 0 || !g_tasks[cur_i].is_user ||
            g_tasks[cur_i].state != TASK_RUNNING) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
            if (g_tasks[i].state == TASK_FREE) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        g_tasks[slot].state = TASK_RESERVED;
        pid = g_next_pid++;
        parent = &g_tasks[cur_i];
        parent_pid = parent->pid;
        parent_pml4 = parent->pml4;
        nt.kind = KIND_USER;
        nt.is_user = 1;
        nt.pid = pid;
        nt.parent_pid = parent_pid;
        nt.priority = parent->priority;
        nt.entry = parent->entry;
        nt.user_rsp = parent->user_rsp;
        nt.heap_start = parent->heap_start;
        nt.heap_end = parent->heap_end;
        nt.slice = TASK_SLICE_TICKS;
        nt.owner_cpu = -1;
        strncpy(nt.name, parent->name, TASK_NAME_MAX - 1u);
        memcpy(nt.fds, parent->fds, sizeof(nt.fds));
    }
    sched_unlock_irqrestore(flags);

    cr3 = vmm_clone_user_address_space(parent_pml4);
    if (cr3 == 0u) goto fail;
    if (alloc_kstack_region(&kstack_base, &kstack_top) != 0) goto fail;

    /* Child kernel stack: a copy of the syscall frame with RAX = 0 sits at the
     * top, with a context frame below it that returns through syscall_ret_first
     * (which releases the scheduler lock held across the first switch). */
    cf = (SyscallFrame *)(uintptr_t)(kstack_top - sizeof(SyscallFrame));
    memcpy(cf, frame, sizeof(SyscallFrame));
    cf->rax = 0;
    sp = (u64 *)(uintptr_t)cf;
    *--sp = (u64)(uintptr_t)&syscall_ret_first; /* return address */
    *--sp = 0; /* rbp */
    *--sp = 0; /* rbx */
    *--sp = 0; /* r12 */
    *--sp = 0; /* r13 */
    *--sp = 0; /* r14 */
    *--sp = 0; /* r15 */

    nt.state = TASK_READY;
    nt.kstack_base = kstack_base;
    nt.kstack_top = kstack_top;
    nt.rsp = (u64)(uintptr_t)sp;
    nt.cr3 = cr3;
    nt.pml4 = (u64 *)(uintptr_t)cr3;

    /* Save the caller's live registers as the child's initial FPU image. */
    fpu_init_state(g_fpu_state[slot]);
    fpu_save(g_fpu_state[slot]);

    flags = sched_lock_irqsave();
    for (i = 0; i < YEE_FD_MAX; i++) {
        if (nt.fds[i].type == FD_PIPE_READ || nt.fds[i].type == FD_PIPE_WRITE) {
            ipc_fd_ref_locked(nt.fds[i].type, nt.fds[i].pipe_id);
        }
    }
    g_tasks[slot] = nt;
    g_spawned_total++;
    kick_idle_aps_locked();
    sched_unlock_irqrestore(flags);
    kprintf("YEEYEEOS_PROC_FORK parent=%d pid=%d\n", parent_pid, pid);
    return pid;

fail:
    if (kstack_base != 0u) free_kstack_region(kstack_base);
    if (cr3 != 0u) vmm_destroy_user_address_space((u64 *)(uintptr_t)cr3);
    flags = sched_lock_irqsave();
    memset(&g_tasks[slot], 0, sizeof(Task));
    g_tasks[slot].state = TASK_FREE;
    sched_unlock_irqrestore(flags);
    return -1;
}

long sched_setprio_current(int prio) {
    u64 flags;
    int cur_i;
    Task *t;

    if (prio < YEE_PRIO_MIN || prio > YEE_PRIO_MAX) return -1;
    flags = sched_lock_irqsave();
    cur_i = percpu_current_slot();
    if (cur_i < 0 || !g_tasks[cur_i].is_user) {
        sched_unlock_irqrestore(flags);
        return -1;
    }
    t = &g_tasks[cur_i];
    t->priority = prio;
    sched_unlock_irqrestore(flags);
    return 0;
}

long sched_waitpid_current(long pid, int *status_out) {
    if (pid == 0 || pid < -1) return -1;
    for (;;) {
        u64 flags = sched_lock_irqsave();
        int me = percpu_current_slot();
        int my_pid;
        int found = 0;
        int zombie = -1;
        int child_pid = 0, status = 0;
        u64 pml4_addr = 0, kstack_base = 0;
        int i;

        if (me < 0 || !g_tasks[me].is_user) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        my_pid = g_tasks[me].pid;
        for (i = USER_SLOT_FIRST; i < MAX_TASKS; i++) {
            Task *t = &g_tasks[i];
            if (!t->is_user) continue;
            if (t->state == TASK_FREE || t->state == TASK_RESERVED ||
                t->state == TASK_REAPING) {
                continue;
            }
            if (t->parent_pid != my_pid) continue;
            if (pid > 0 && (long)t->pid != pid) continue;
            found = 1;
            if (t->state == TASK_ZOMBIE) {
                zombie = i;
                status = t->exit_status;
                detach_zombie_locked(i, &child_pid, &pml4_addr, &kstack_base);
                break;
            }
        }
        if (zombie >= 0) {
            sched_unlock_irqrestore(flags);
            teardown_task_resources(pml4_addr, kstack_base);
            finish_reap(zombie);
            if (status_out != (int *)0) *status_out = status;
            return (long)child_pid;
        }
        if (!found) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        g_tasks[me].state = TASK_BLOCKED_WAIT;
        g_tasks[me].wait_pid = (int)pid;
        if (resched_locked(percpu_current_id(), me)) {
            irq_restore(flags);
        } else {
            sched_unlock_irqrestore(flags);
        }
    }
}

/* exec(program_id): load a static ELF64 image and replace the caller's address
 * space. Returns 0 with the new RIP/RSP for the syscall return path. */
long sched_exec_current(const u8 *elf, u64 size, u64 *entry_out, u64 *rsp_out) {
    int cur_i = percpu_current_slot();
    u64 *new_pml4 = (u64 *)0;
    u64 entry = 0;
    u64 *old_pml4;
    u64 flags;
    int pid;

    if (cur_i < 0 || !g_tasks[cur_i].is_user) return -1;
    if (elf64_load_user_image(elf, size, &new_pml4, &entry) != 0) return -1;
    flags = sched_lock_irqsave();
    {
        Task *cur = &g_tasks[cur_i];
        old_pml4 = cur->pml4;
        cur->pml4 = new_pml4;
        cur->cr3 = (u64)(uintptr_t)new_pml4;
        cur->entry = entry;
        cur->user_rsp = YEE_USER_STACK_TOP - 8ULL;
        cur->heap_start = YEE_USER_HEAP_START;
        cur->heap_end = YEE_USER_HEAP_START;
        cur->wait_ticks = 0;
        fpu_init_state(g_fpu_state[cur_i]);
        vmm_load_cr3(cur->cr3);
        fpu_restore(g_fpu_state[cur_i]);
        pid = cur->pid;
    }
    sched_unlock_irqrestore(flags);
    vmm_destroy_user_address_space(old_pml4);
    if (entry_out != (u64 *)0) *entry_out = entry;
    if (rsp_out != (u64 *)0) *rsp_out = YEE_USER_STACK_TOP - 8ULL;
    kprintf("YEEYEEOS_PROC_EXEC pid=%d entry=0x%llx\n", pid,
            (unsigned long long)entry);
    return 0;
}

/* brk(addr): grow or shrink the per-process heap. Page-granular, RW/NX. */
u64 sched_brk_current(u64 addr) {
    u64 flags;
    int cur_i;
    Task *cur;
    u64 new_end, va;

    flags = sched_lock_irqsave();
    cur_i = percpu_current_slot();
    if (cur_i < 0 || !g_tasks[cur_i].is_user) {
        sched_unlock_irqrestore(flags);
        return 0u;
    }
    cur = &g_tasks[cur_i];
    if (addr == 0u) {
        u64 end = cur->heap_end;
        sched_unlock_irqrestore(flags);
        return end;
    }
    if (addr < YEE_USER_HEAP_START || addr > YEE_USER_HEAP_LIMIT) {
        u64 end = cur->heap_end;
        sched_unlock_irqrestore(flags);
        return end;
    }
    new_end = (addr + 0xFFFULL) & ~0xFFFULL;
    if (new_end > YEE_USER_HEAP_LIMIT) {
        u64 end = cur->heap_end;
        sched_unlock_irqrestore(flags);
        return end;
    }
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
                {
                    u64 end = cur->heap_end;
                    sched_unlock_irqrestore(flags);
                    return end;
                }
            }
        }
        cur->heap_end = new_end;
    } else if (new_end < cur->heap_end) {
        for (va = new_end; va < cur->heap_end; va += 0x1000ULL) {
            (void)vmm_unmap_page(cur->pml4, va);
        }
        cur->heap_end = new_end;
    }
    {
        u64 end = cur->heap_end;
        sched_unlock_irqrestore(flags);
        return end;
    }
}

/* File-descriptor helpers require the scheduler lock to be held. */
int sched_fd_install_current(u8 type, u8 pipe_id) {
    int cur_i = percpu_current_slot();
    Task *t;
    int i;
    if (cur_i < 0) return -1;
    t = &g_tasks[cur_i];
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
    int cur_i = percpu_current_slot();
    Task *t;
    if (cur_i < 0) return -1;
    t = &g_tasks[cur_i];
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
    int cur_i = percpu_current_slot();
    Task *t;
    if (cur_i < 0) return;
    t = &g_tasks[cur_i];
    if (!t->is_user || fd < 0 || fd >= YEE_FD_MAX) return;
    t->fds[fd].type = FD_NONE;
    t->fds[fd].pipe_id = 0;
}

/* First entry into ring 3 for a brand-new user task. The scheduler lock was
 * released by task_start_asm; the switcher already set the per-CPU stack. */
void sched_enter_first(void) {
    int cur_i = percpu_current_slot();
    Task *t;
    if (cur_i < 0) panic("sched_enter_first without a task");
    t = &g_tasks[cur_i];
    gdt_set_rsp0_cpu(percpu_current_id(), t->kstack_top);
    vmm_load_cr3(t->cr3);
    user_enter(t->entry, t->user_rsp);
    panic("user_enter returned");
}

u64 sched_current_pid(void) {
    int cur_i = percpu_current_slot();
    if (cur_i < 0) return 0u;
    return (u64)g_tasks[cur_i].pid;
}

u64 *sched_current_pml4(void) {
    int cur_i = percpu_current_slot();
    if (cur_i < 0) return (u64 *)0;
    return g_tasks[cur_i].pml4;
}

u64 sched_spawned_total(void) {
    u64 flags = sched_lock_irqsave();
    u64 value = g_spawned_total;
    sched_unlock_irqrestore(flags);
    return value;
}

u64 sched_exited_total(void) {
    u64 flags = sched_lock_irqsave();
    u64 value = g_exited_total;
    sched_unlock_irqrestore(flags);
    return value;
}

u64 sched_fault_total(void) {
    u64 flags = sched_lock_irqsave();
    u64 value = g_fault_total;
    sched_unlock_irqrestore(flags);
    return value;
}
