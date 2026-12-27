/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Kernel IPC: byte pipes and small blocking message queues (0.3.0).
 * Pipes live in a fixed pool and are reached through per-task file
 * descriptors. Message queues are keyed 1..YEE_MSG_KEY_MAX and persist until
 * the kernel restarts. Waiters block in TASK_BLOCKED_IPC.
 *
 * All pipe, queue, and descriptor state is protected by the scheduler lock:
 * the same lock makes "check condition, mark TASK_BLOCKED_IPC, switch" atomic
 * across CPUs, and wakeups re-queue waiters under that lock. Functions with a
 * _locked suffix require the scheduler lock to be held by the caller.
 */
#include "kernel.h"
#include "io.h"

#define PIPE_POOL       8
#define PIPE_BUF_SIZE   256
#define MSG_QUEUES      8
#define MSG_SLOTS       4
#define MSG_MAX_BYTES   64

typedef struct {
    int used;
    u8 buf[PIPE_BUF_SIZE];
    u32 head;
    u32 tail;
    u32 count;
    int readers;
    int writers;
} Pipe;

typedef struct {
    u32 len;
    u8 data[MSG_MAX_BYTES];
} Msg;

typedef struct {
    int used;
    Msg slots[MSG_SLOTS];
    u32 head;
    u32 tail;
    u32 count;
} MsgQueue;

static Pipe g_pipes[PIPE_POOL];
static MsgQueue g_queues[MSG_QUEUES];

void ipc_init(void) {
    memset(g_pipes, 0, sizeof(g_pipes));
    memset(g_queues, 0, sizeof(g_queues));
}

static int pipe_alloc_locked(void) {
    int i;
    for (i = 0; i < PIPE_POOL; i++) {
        if (!g_pipes[i].used) {
            memset(&g_pipes[i], 0, sizeof(g_pipes[i]));
            g_pipes[i].used = 1;
            return i;
        }
    }
    return -1;
}

static void pipe_try_free_locked(int id) {
    Pipe *p;
    if (id < 0 || id >= PIPE_POOL) return;
    p = &g_pipes[id];
    if (p->used && p->readers == 0 && p->writers == 0) {
        memset(p, 0, sizeof(*p));
        p->used = 0;
    }
}

/* Create pipe endpoints in the current task. Returns 0 or -1. */
long ipc_pipe_current(void) {
    u64 flags = sched_lock_irqsave();
    int id = pipe_alloc_locked();
    int rd, wr;

    if (id < 0) {
        sched_unlock_irqrestore(flags);
        return -1;
    }
    g_pipes[id].readers = 1;
    g_pipes[id].writers = 1;
    rd = sched_fd_install_current(FD_PIPE_READ, (u8)id);
    if (rd < 0) {
        pipe_try_free_locked(id);
        sched_unlock_irqrestore(flags);
        return -1;
    }
    wr = sched_fd_install_current(FD_PIPE_WRITE, (u8)id);
    if (wr < 0) {
        sched_fd_clear_current(rd);
        g_pipes[id].readers = 0;
        pipe_try_free_locked(id);
        sched_unlock_irqrestore(flags);
        return -1;
    }
    sched_unlock_irqrestore(flags);
    return ((long)rd << 32) | (long)(u32)wr;
}

/* Caller holds the scheduler lock. */
void ipc_fd_ref_locked(u8 type, u8 pipe_id) {
    Pipe *p;
    if (pipe_id >= PIPE_POOL) return;
    p = &g_pipes[pipe_id];
    if (!p->used) return;
    if (type == FD_PIPE_READ) p->readers++;
    else if (type == FD_PIPE_WRITE) p->writers++;
}

/* Caller holds the scheduler lock. */
void ipc_fd_release_locked(u8 type, u8 pipe_id) {
    Pipe *p;
    if (pipe_id >= PIPE_POOL) return;
    p = &g_pipes[pipe_id];
    if (!p->used) return;
    if (type == FD_PIPE_READ && p->readers > 0) p->readers--;
    else if (type == FD_PIPE_WRITE && p->writers > 0) p->writers--;
    sched_ipc_wake_all_locked();
    pipe_try_free_locked((int)pipe_id);
}

/* Blocking pipe write. Copies as much as possible; returns total bytes or -1
 * if the read end is already closed. */
long ipc_pipe_write(u8 pipe_id, const u8 *buf, u64 len) {
    Pipe *p;
    u64 done = 0;

    if (pipe_id >= PIPE_POOL) return -1;
    p = &g_pipes[pipe_id];
    for (;;) {
        u64 flags = sched_lock_irqsave();

        if (!p->used) {
            sched_unlock_irqrestore(flags);
            return done > 0 ? (long)done : -1;
        }
        if (p->readers == 0) {
            sched_unlock_irqrestore(flags);
            return done > 0 ? (long)done : -1;
        }
        if (p->count < PIPE_BUF_SIZE) {
            while (done < len && p->count < PIPE_BUF_SIZE) {
                p->buf[p->head] = buf[done++];
                p->head = (p->head + 1u) % PIPE_BUF_SIZE;
                p->count++;
            }
            sched_ipc_wake_all_locked();
            sched_unlock_irqrestore(flags);
            if (done >= len) return (long)done;
            continue;
        }
        /* Lock is released on resume after another task drains the pipe. */
        sched_block_ipc_locked("pipe-write");
        irq_restore(flags);
    }
}

/* Blocking pipe read. Returns 0 on EOF after all buffered bytes are read. */
long ipc_pipe_read(u8 pipe_id, u8 *buf, u64 len) {
    Pipe *p;
    u64 n = 0;

    if (pipe_id >= PIPE_POOL || len == 0u) return len == 0u ? 0 : -1;
    p = &g_pipes[pipe_id];
    for (;;) {
        u64 flags = sched_lock_irqsave();

        if (!p->used) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        if (p->count > 0u) {
            while (n < len && p->count > 0u) {
                buf[n++] = p->buf[p->tail];
                p->tail = (p->tail + 1u) % PIPE_BUF_SIZE;
                p->count--;
            }
            sched_ipc_wake_all_locked();
            sched_unlock_irqrestore(flags);
            return (long)n;
        }
        if (p->writers == 0) {
            sched_unlock_irqrestore(flags);
            return 0;
        }
        sched_block_ipc_locked("pipe-read");
        irq_restore(flags);
    }
}

/* Message queues: key is 1..YEE_MSG_KEY_MAX. Send blocks while all slots are
 * full; receive blocks while the queue is empty. Caller holds the lock. */
static MsgQueue *queue_for_key_locked(long key, int create) {
    MsgQueue *q;
    if (key < YEE_MSG_KEY_MIN || key > YEE_MSG_KEY_MAX) return (MsgQueue *)0;
    q = &g_queues[key - 1];
    if (!q->used && create) {
        memset(q, 0, sizeof(*q));
        q->used = 1;
    }
    return q->used ? q : (MsgQueue *)0;
}

long ipc_msg_send(long key, const u8 *buf, u64 len) {
    MsgQueue *q;
    Msg *m;

    if (len == 0u || len > MSG_MAX_BYTES) return -1;
    for (;;) {
        u64 flags = sched_lock_irqsave();

        q = queue_for_key_locked(key, 1);
        if (q == (MsgQueue *)0) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        if (q->count < MSG_SLOTS) {
            m = &q->slots[q->head];
            m->len = (u32)len;
            memcpy(m->data, buf, (size_t)len);
            q->head = (q->head + 1u) % MSG_SLOTS;
            q->count++;
            sched_ipc_wake_all_locked();
            sched_unlock_irqrestore(flags);
            return (long)len;
        }
        sched_block_ipc_locked("msg-send");
        irq_restore(flags);
    }
}

long ipc_msg_recv(long key, u8 *buf, u64 len) {
    MsgQueue *q;
    Msg *m;
    u64 copy;
    u32 msg_len;

    if (len == 0u) return -1;
    for (;;) {
        u64 flags = sched_lock_irqsave();

        q = queue_for_key_locked(key, 0);
        if (q == (MsgQueue *)0) {
            sched_unlock_irqrestore(flags);
            return -1;
        }
        if (q->count > 0u) {
            m = &q->slots[q->tail];
            msg_len = m->len;
            copy = msg_len < len ? (u64)msg_len : len;
            memcpy(buf, m->data, (size_t)copy);
            q->tail = (q->tail + 1u) % MSG_SLOTS;
            q->count--;
            sched_ipc_wake_all_locked();
            sched_unlock_irqrestore(flags);
            return (long)copy;
        }
        sched_block_ipc_locked("msg-recv");
        irq_restore(flags);
    }
}
