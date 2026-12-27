#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for AP task scheduling, load pulling, and per-CPU syscall state on -smp 4."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))

from boot_test import QemuSession, find_ovmf_dir  # noqa: E402

SMP_CPUS = 4
CPU_LINE = re.compile(
    r"YEEYEEOS_PERCPU_CPU id=(\d+) apic=(\d+) online=([01]) "
    r"stack_top=(0x[0-9a-f]+) irqs=(\d+) switches=(\d+) timer_ticks=(\d+) "
    r"tss=0x([0-9a-f]+) ist1=(0x[0-9a-f]+) ist1_guard=(unmapped|mapped) "
    r"ipis=(\d+) tlb_seq=(\d+) resched_ipis=(\d+) resched_wakes=(\d+)"
)
SCHED_LINE = re.compile(
    r"YEEYEEOS_SCHED cpu=(\d+) switches=(\d+) user_dispatches=(\d+) last_pid=(\d+)"
)


def parse_cpu_lines(out: str) -> list[dict[str, object]]:
    cpus = []
    for m in CPU_LINE.finditer(out):
        cpus.append({
            "id": int(m.group(1)),
            "apic": int(m.group(2)),
            "online": int(m.group(3)),
            "stack": int(m.group(4), 16),
            "irqs": int(m.group(5)),
            "switches": int(m.group(6)),
            "timer_ticks": int(m.group(7)),
            "tss": int(m.group(8), 16),
            "ist1": int(m.group(9), 16),
            "ist1_guard": m.group(10),
            "ipis": int(m.group(11)),
            "tlb_seq": int(m.group(12)),
            "resched_ipis": int(m.group(13)),
            "resched_wakes": int(m.group(14)),
        })
    return cpus


def parse_sched_lines(out: str) -> list[dict[str, int]]:
    rows = []
    for m in SCHED_LINE.finditer(out):
        rows.append({
            "cpu": int(m.group(1)),
            "switches": int(m.group(2)),
            "dispatches": int(m.group(3)),
            "last_pid": int(m.group(4)),
        })
    return rows


def run_test(args: argparse.Namespace) -> int:
    iso = Path(args.iso).resolve()
    if not iso.is_file():
        print(f"FAIL: ISO not found: {iso}")
        return 1
    qemu = shutil.which("qemu-system-x86_64")
    if not qemu:
        print("FAIL: qemu-system-x86_64 not found")
        return 1
    ovmf_dir = find_ovmf_dir()
    try:
        use_kvm = os.path.exists("/dev/kvm") and os.access("/dev/kvm", os.R_OK | os.W_OK)
    except OSError:
        use_kvm = False
    artifacts = Path(args.artifacts).resolve()
    if artifacts.exists() and not args.keep:
        shutil.rmtree(artifacts)
    artifacts.mkdir(parents=True, exist_ok=True)

    checks: list[dict[str, object]] = []
    failures: list[str] = []
    t0 = time.monotonic()

    def check(name: str, ok: bool, detail: str = "") -> None:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})
        print(f"{'PASS' if ok else 'FAIL'}: {name}" + (f" ({detail})" if detail else ""))
        if not ok:
            failures.append(name)

    names = [
        "Boot brings 4 CPUs online with zero AP dispatches before any user task exists",
        "User demo completes correctly with tasks running on application processors",
        "APs dispatch ring-3 tasks from the shared run queue and report their PIDs",
        "Idle APs receive vector 49 reschedule IPIs that wake them from idle wait",
        "APs return to their idle stacks with TSS 0x28 and unmapped guards",
        "During idle, AP switches/dispatches/IPIs/resched IPIs freeze while AP timers and the BSP scheduler run",
    ]

    def fail_rest(reason: str) -> None:
        done = {str(c["name"]) for c in checks}
        for name in names:
            if name not in done:
                check(name, False, reason)

    def read_percpu() -> dict[str, object] | None:
        p = len(q.serial_text())
        q.send_text("percpu")
        if not q.wait_for(f"YEEYEEOS_PERCPU_CPU id={SMP_CPUS - 1}", 5.0, start=p):
            return None
        time.sleep(0.12)
        out = q.serial_text()[p:]
        mm = re.search(
            r"YEEYEEOS_PERCPU present=(\d+) online=(\d+) max=(\d+) "
            r"gs_base=(0x[0-9a-f]+) current=(\d+)",
            out,
        )
        if not mm:
            return None
        return {
            "present": int(mm.group(1)),
            "online": int(mm.group(2)),
            "cpus": parse_cpu_lines(out),
        }

    def read_sched() -> list[dict[str, int]] | None:
        p = len(q.serial_text())
        q.send_text("sched")
        if not q.wait_for(f"YEEYEEOS_SCHED cpu={SMP_CPUS - 1}", 5.0, start=p):
            return None
        time.sleep(0.12)
        return parse_sched_lines(q.serial_text()[p:])

    q = QemuSession(iso, artifacts, qemu, ovmf_dir, use_kvm, smp=SMP_CPUS)
    try:
        q.start()
        if not q.wait_for("YEEYEEOS_BOOT_OK", 30.0):
            fail_rest("boot failed")
        else:
            time.sleep(0.25)
            tx = q.serial_text()
            boot_ok = (
                "YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 "
                "aps_started=3 ap_timers=3" in tx
                and "YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3" in tx
                and "YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4" in tx
                and "[KERNEL] AP startup self-test: PASS" in tx
            )
            base_cpu = read_percpu()
            base_sched = read_sched()
            base_cpu_map = {int(c["id"]): c for c in base_cpu["cpus"]} if base_cpu else {}
            base_sched_map = {r["cpu"]: r for r in base_sched} if base_sched else {}
            base_ok = (
                boot_ok
                and base_cpu is not None and base_cpu["present"] == SMP_CPUS
                and base_cpu["online"] == SMP_CPUS
                and sorted(base_cpu_map) == list(range(SMP_CPUS))
                and sorted(base_sched_map) == list(range(SMP_CPUS))
                and len({base_cpu_map[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                and all(base_sched_map[i]["switches"] == 0 and base_sched_map[i]["dispatches"] == 0
                        for i in range(1, SMP_CPUS))
                and base_sched_map[0]["dispatches"] == 0
                and all(base_cpu_map[i]["resched_ipis"] == 0 and base_cpu_map[i]["resched_wakes"] == 0
                        for i in range(SMP_CPUS))
            )
            check(
                names[0], base_ok,
                f"present={base_cpu['present'] if base_cpu else 'missing'}, "
                f"online={base_cpu['online'] if base_cpu else 'missing'}, "
                f"ap_switches={[base_sched_map[i]['switches'] for i in range(1, SMP_CPUS)] if base_sched_map else 'missing'}",
            )

            serial_pos = len(q.serial_text())
            q.send_text("user")
            waiting = q.wait_for("YEEYEEOS_USER pid=5 read-wait", 15.0, start=serial_pos)
            if waiting:
                q.send_text("hi")
            demo_done = q.wait_for("YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2", 30.0, start=serial_pos)
            tx_user = q.serial_text()[serial_pos:]
            demo_ok = (
                demo_done
                and "YEEYEEOS_PROC_DEMO_START image=" in tx_user
                and "pids=1,2,3,4,5,6" in tx_user
                and "YEEYEEOS_PROC_FORK parent=1 pid=7" in tx_user
                and "YEEYEEOS_USER pid=7 exec=ok" in tx_user
                and "YEEYEEOS_TASK_BLOCK pid=1 wait=pipe-read" in tx_user
                and "YEEYEEOS_USER pid=1 pipe=ok" in tx_user
                and "YEEYEEOS_USER pid=1 msg=ok" in tx_user
                and "YEEYEEOS_USER pid=1 waitpid=ok status=7" in tx_user
                and "YEEYEEOS_USER pid=6 brk=ok" in tx_user
                and "YEEYEEOS_USER pid=6 brkguard=rejected" in tx_user
                and "YEEYEEOS_USER pid=6 prio=ok" in tx_user
                and "YEEYEEOS_USER pid=6 sleep=ok" in tx_user
                and "YEEYEEOS_USER pid=5 read=ok line=hi" in tx_user
                and "YEEYEEOS_USER pid=3 fault-test" in tx_user
                and bool(re.search(r"YEEYEEOS_PROC_FAULT pid=3 vector=14 [^\n]*error=0x7\b", tx_user))
                and "YEEYEEOS_USER pid=4 nx-test" in tx_user
                and bool(re.search(r"YEEYEEOS_PROC_FAULT pid=4 vector=14 [^\n]*error=0x15\b", tx_user))
                and "YEEYEEOS_USER pid=1 sse=ok" in tx_user
                and "YEEYEEOS_USER pid=2 sse=ok" in tx_user
                and "YEEYEEOS_USER pid=1 avx=ok" in tx_user
                and "YEEYEEOS_USER pid=2 avx=ok" in tx_user
                and "pipe=fail" not in tx_user
                and "YEEYEEOS_KERNEL_PANIC" not in tx_user
            )
            check(
                names[1], demo_ok,
                "spawned=7 exited=5 faults=2, child pid=7, pipe/msg/waitpid, SSE/AVX preserved, both faults isolated",
            )

            time.sleep(0.35)
            post_sched = read_sched()
            post_sched_map = {r["cpu"]: r for r in post_sched} if post_sched else {}
            sched_ok = False
            sched_detail = "sched output missing"
            if post_sched and sorted(post_sched_map) == list(range(SMP_CPUS)):
                ap_dispatches = [post_sched_map[i]["dispatches"] for i in range(1, SMP_CPUS)]
                ap_switches = [post_sched_map[i]["switches"] for i in range(1, SMP_CPUS)]
                ap_pids = [post_sched_map[i]["last_pid"] for i in range(1, SMP_CPUS)]
                total_ap = sum(ap_dispatches)
                sched_ok = (
                    all(d >= 1 for d in ap_dispatches)
                    and all(s >= 1 for s in ap_switches)
                    and total_ap >= SMP_CPUS - 1
                    and all(1 <= p <= 7 for p in ap_pids)
                    and any(1 <= post_sched_map[i]["last_pid"] <= 7 for i in range(1, SMP_CPUS))
                    and post_sched_map[0]["switches"] >= 1
                )
                sched_detail = (
                    f"ap_user_dispatches={ap_dispatches} (total {total_ap}), "
                    f"ap_switches={ap_switches}, ap_last_pids={ap_pids}, "
                    f"bsp_dispatches={post_sched_map[0]['dispatches']}"
                )
            check(names[2], sched_ok and demo_ok, sched_detail)

            post_cpu = read_percpu()
            post_cpu_map = {int(c["id"]): c for c in post_cpu["cpus"]} if post_cpu else {}
            resched_ok = (
                post_cpu is not None and base_cpu is not None
                and sorted(post_cpu_map) == list(range(SMP_CPUS))
                and all(post_cpu_map[i]["resched_ipis"] >= 1
                        and post_cpu_map[i]["resched_wakes"] >= 1
                        and post_cpu_map[i]["resched_wakes"] <= post_cpu_map[i]["resched_ipis"]
                        for i in range(1, SMP_CPUS))
                and post_cpu_map[0]["resched_ipis"] == 0
                and post_cpu_map[0]["resched_wakes"] == 0
            )
            resched_detail = (
                f"ap_resched_ipis={[post_cpu_map[i]['resched_ipis'] for i in range(1, SMP_CPUS)] if post_cpu_map else 'missing'}, "
                f"ap_resched_wakes={[post_cpu_map[i]['resched_wakes'] for i in range(1, SMP_CPUS)] if post_cpu_map else 'missing'}, "
                f"bsp_resched={post_cpu_map[0]['resched_ipis'] if post_cpu_map else 'missing'}"
            )
            check(names[3], resched_ok, resched_detail)

            cpu_ok = (
                post_cpu is not None and base_cpu is not None
                and sorted(post_cpu_map) == list(range(SMP_CPUS))
                and post_cpu["present"] == SMP_CPUS and post_cpu["online"] == SMP_CPUS
                and all(post_cpu_map[i]["tss"] == 0x28 for i in range(SMP_CPUS))
                and all(post_cpu_map[i]["ist1_guard"] == "unmapped" for i in range(SMP_CPUS))
                and all(post_cpu_map[i]["online"] == 1 for i in range(SMP_CPUS))
                and all(post_cpu_map[i]["stack"] == base_cpu_map[i]["stack"] for i in range(SMP_CPUS))
                and len({post_cpu_map[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                and all(post_cpu_map[i]["switches"] >= 1 for i in range(1, SMP_CPUS))
                and len({post_cpu_map[i]["tlb_seq"] for i in range(SMP_CPUS)}) == 1
            )
            check(
                names[4], cpu_ok,
                f"ap_stacks_back_to_idle={[hex(post_cpu_map[i]['stack']) for i in range(1, SMP_CPUS)] if post_cpu_map else 'missing'}, "
                f"tss=0x28, tlb_seq={post_cpu_map[0]['tlb_seq'] if post_cpu_map else 'missing'}",
            )

            time.sleep(0.5)
            later_cpu = read_percpu()
            later_sched = read_sched()
            later_cpu_map = {int(c["id"]): c for c in later_cpu["cpus"]} if later_cpu else {}
            later_sched_map = {r["cpu"]: r for r in later_sched} if later_sched else {}
            idle_ok = False
            idle_detail = "idle samples missing"
            if (post_cpu and later_cpu and post_sched and later_sched
                    and sorted(later_cpu_map) == list(range(SMP_CPUS))
                    and sorted(later_sched_map) == list(range(SMP_CPUS))):
                ap_ticks = [later_cpu_map[i]["timer_ticks"] - post_cpu_map[i]["timer_ticks"]
                            for i in range(1, SMP_CPUS)]
                idle_ok = (
                    all(t > 0 for t in ap_ticks)
                    and all(later_cpu_map[i]["switches"] == post_cpu_map[i]["switches"]
                            for i in range(1, SMP_CPUS))
                    and all(later_cpu_map[i]["ipis"] == post_cpu_map[i]["ipis"]
                            for i in range(SMP_CPUS))
                    and all(later_cpu_map[i]["tlb_seq"] == post_cpu_map[i]["tlb_seq"]
                            for i in range(SMP_CPUS))
                    and all(later_cpu_map[i]["stack"] == base_cpu_map[i]["stack"]
                            for i in range(1, SMP_CPUS))
                    and all(later_cpu_map[i]["resched_ipis"] == post_cpu_map[i]["resched_ipis"]
                            and later_cpu_map[i]["resched_wakes"] == post_cpu_map[i]["resched_wakes"]
                            for i in range(SMP_CPUS))
                    and all(later_sched_map[i]["switches"] == post_sched_map[i]["switches"]
                            and later_sched_map[i]["dispatches"] == post_sched_map[i]["dispatches"]
                            for i in range(1, SMP_CPUS))
                    and later_sched_map[0]["switches"] > post_sched_map[0]["switches"]
                )
                idle_detail = (
                    f"ap_ticks +{ap_ticks}, ap_switches frozen at "
                    f"{[later_cpu_map[i]['switches'] for i in range(1, SMP_CPUS)]}, "
                    f"ap_ipis frozen at {[later_cpu_map[i]['ipis'] for i in range(1, SMP_CPUS)]}, "
                    f"resched_ipis frozen at {[later_cpu_map[i]['resched_ipis'] for i in range(1, SMP_CPUS)]}, "
                    f"resched_wakes frozen at {[later_cpu_map[i]['resched_wakes'] for i in range(1, SMP_CPUS)]}, "
                    f"bsp_switches {post_sched_map[0]['switches']} -> {later_sched_map[0]['switches']}"
                )
            pos = len(q.serial_text())
            q.send_text("echo sched alive")
            alive = q.wait_for("\nsched alive\n", 5.0, start=pos)
            check(names[5], idle_ok and alive, idle_detail + f", shell_alive={alive}")
    except Exception as exc:  # noqa: BLE001
        fail_rest(f"exception: {exc}")
    finally:
        q.stop()

    summary = {
        "iso": str(iso),
        "iso_sha256": hashlib.sha256(iso.read_bytes()).hexdigest(),
        "emulator": "qemu-system-x86_64",
        "firmware": str(ovmf_dir),
        "acceleration": "kvm" if use_kvm else "tcg",
        "smp": SMP_CPUS,
        "suite": "smp-sched",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} SMP scheduler checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/smp-sched-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
