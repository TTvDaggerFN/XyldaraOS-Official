/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * Synchronous call-function IPI QA test (0.3.0).
 *
 * The shell `callipi` command drives vector 50 on every other online CPU.
 * It checks broadcast calls to all application processors, one single-target
 * call per AP, argument delivery, caller exclusion, repeated request
 * serialization, per-CPU call-IPI counters/sequences, and rejection of invalid
 * requests. Callbacks run in interrupt context and only touch their stack
 * token, so the test is bounded and allocations are not involved.
 */
#include "kernel.h"
#include "io.h"

#define CALLIPI_BROADCASTS 16u
#define CALLIPI_MAGIC      0x43414C4Cu
#define CALLIPI_ANY_CPU    0xFFFFFFFFu

typedef struct {
    volatile u32 magic;
    volatile u32 expected_cpu;
    volatile u32 seen;
    volatile u32 bad;
    volatile u32 cpu_mask;
} CallIpiProbe;

static void callipi_probe_init(CallIpiProbe *p, u32 expected_cpu) {
    p->magic = CALLIPI_MAGIC;
    p->expected_cpu = expected_cpu;
    p->seen = 0u;
    p->bad = 0u;
    p->cpu_mask = 0u;
    __asm__ volatile("" ::: "memory");
}

static void callipi_probe_cb(void *arg) {
    CallIpiProbe *p = (CallIpiProbe *)arg;
    u32 cpu = percpu_current_id();
    u32 expected;

    if (p == (CallIpiProbe *)0 ||
        __atomic_load_n(&p->magic, __ATOMIC_ACQUIRE) != CALLIPI_MAGIC) {
        return;
    }
    expected = __atomic_load_n(&p->expected_cpu, __ATOMIC_RELAXED);
    if (cpu == 0u || cpu >= PERCPU_MAX_CPUS ||
        (expected != CALLIPI_ANY_CPU && expected != cpu)) {
        __atomic_fetch_add(&p->bad, 1u, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_or(&p->cpu_mask, 1u << cpu, __ATOMIC_RELAXED);
    }
    __atomic_fetch_add(&p->seen, 1u, __ATOMIC_RELAXED);
}

int smp_call_ipi_test(void) {
    u32 aps = smp_online_ap_count();
    u32 online = percpu_online_count();
    u32 i, round;
    u32 expected_mask = 0u;
    u32 rejected = 0u;
    u64 base_call_ipis[PERCPU_MAX_CPUS];
    u64 base_seq[PERCPU_MAX_CPUS];
    u64 expected_seq[PERCPU_MAX_CPUS];
    u64 seq_cursor = 0u;
    u64 seq_delta = 0u;
    u64 callbacks = 0u;
    u64 bad = 0u;
    int ok = 1;

    if (online == 0u || online != aps + 1u) ok = 0;
    for (i = 0u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        base_call_ipis[i] = 0u;
        base_seq[i] = 0u;
        expected_seq[i] = 0u;
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        base_call_ipis[i] = __atomic_load_n(&slot->call_ipis, __ATOMIC_ACQUIRE);
        base_seq[i] = __atomic_load_n(&slot->call_seq, __ATOMIC_ACQUIRE);
        expected_seq[i] = base_seq[i];
        if (base_seq[i] > seq_cursor) seq_cursor = base_seq[i];
        if (i != 0u) expected_mask |= 1u << i;
    }

    for (round = 0u; round < CALLIPI_BROADCASTS; round++) {
        CallIpiProbe p;
        int rc;
        callipi_probe_init(&p, CALLIPI_ANY_CPU);
        rc = smp_call_function_all(callipi_probe_cb, &p);
        if (rc != 0) ok = 0;
        if (p.seen != aps || p.cpu_mask != expected_mask) ok = 0;
        callbacks += p.seen;
        bad += p.bad;
        if (rc == 0 && aps > 0u) {
            seq_cursor++;
            for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
                CpuState *slot = percpu_state(i);
                if (slot != (CpuState *)0 &&
                    __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) != 0u) {
                    expected_seq[i] = seq_cursor;
                }
            }
        }
    }
    for (i = 1u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        CallIpiProbe p;
        int rc;
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        callipi_probe_init(&p, i);
        rc = smp_call_function_cpu(i, callipi_probe_cb, &p);
        if (rc != 0) ok = 0;
        if (p.seen != 1u || p.cpu_mask != (1u << i)) ok = 0;
        callbacks += p.seen;
        bad += p.bad;
        if (rc == 0) {
            seq_cursor++;
            expected_seq[i] = seq_cursor;
        }
    }

    {
        CallIpiProbe p;
        callipi_probe_init(&p, CALLIPI_ANY_CPU);
        if (smp_call_function_all((SmpCallFn)0, &p) != 0) rejected++;
        if (smp_call_function_cpu(1u, (SmpCallFn)0, &p) != 0) rejected++;
        if (smp_call_function_cpu(0u, callipi_probe_cb, &p) != 0) rejected++;
        if (smp_call_function_cpu(PERCPU_MAX_CPUS, callipi_probe_cb, &p) != 0) {
            rejected++;
        }
        if (p.seen != 0u) ok = 0;
        bad += p.bad;
    }
    if (rejected != 4u) ok = 0;

    for (i = 0u; i < PERCPU_MAX_CPUS; i++) {
        CpuState *slot = percpu_state(i);
        u64 now_ipis;
        u64 now_seq;
        if (slot == (CpuState *)0 ||
            __atomic_load_n(&slot->online, __ATOMIC_ACQUIRE) == 0u) {
            continue;
        }
        now_ipis = __atomic_load_n(&slot->call_ipis, __ATOMIC_ACQUIRE);
        now_seq = __atomic_load_n(&slot->call_seq, __ATOMIC_ACQUIRE);
        if (i == 0u) {
            if (now_ipis != base_call_ipis[0] || now_seq != base_seq[0]) ok = 0;
            continue;
        }
        if (now_ipis - base_call_ipis[i] != (u64)CALLIPI_BROADCASTS + 1ULL) {
            ok = 0;
        }
        if (now_seq != expected_seq[i]) ok = 0;
        if (now_seq >= base_seq[i] && now_seq - base_seq[i] > seq_delta) {
            seq_delta = now_seq - base_seq[i];
        }
    }
    if (seq_delta != (u64)CALLIPI_BROADCASTS + (u64)aps) ok = 0;
    if (callbacks != (u64)aps * ((u64)CALLIPI_BROADCASTS + 1ULL)) ok = 0;
    if (bad != 0u) ok = 0;

    kprintf("YEEYEEOS_SMP_CALLIPI result=%s cpus=%u aps=%u broadcasts=%u singles=%u callbacks=%llu seq_delta=%llu bad=%llu rejected=%u\n",
            ok ? "PASS" : "FAIL", (unsigned)online, (unsigned)aps,
            (unsigned)CALLIPI_BROADCASTS, (unsigned)aps,
            (unsigned long long)callbacks, (unsigned long long)seq_delta,
            (unsigned long long)bad, (unsigned)rejected);
    return ok;
}
