#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for kernel-task scheduling on application processors on -smp 4."""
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
KTASK_MIN_DISPATCHES = 3
CPU_LINE = re.compile(
    r"YEEYEEOS_PERCPU_CPU id=(\d+) apic=(\d+) online=([01]) "
    r"stack_top=(0x[0-9a-f]+) irqs=(\d+) switches=(\d+) timer_ticks=(\d+) "
    r"tss=0x([0-9a-f]+) ist1=(0x[0-9a-f]+) ist1_guard=(unmapped|mapped) "
    r"ipis=(\d+) tlb_seq=(\d+) resched_ipis=(\d+) resched_wakes=(\d+) "
    r"timer_per_tick=(\d+) timer_calib_ticks=(\d+) timer_calib_counts=(\d+) "
    r"timer_calib_ok=([01]) kernel_dispatches=(\d+) last_kernel_slot=(\d+)"
)
SCHED_LINE = re.compile(
    r"YEEYEEOS_SCHED cpu=(\d+) switches=(\d+) user_dispatches=(\d+) last_pid=(\d+) "
    r"resched_ipis=(\d+) resched_wakes=(\d+) kernel_dispatches=(\d+) last_kernel_slot=(\d+)"
)
KTASK_LINE = re.compile(
    r"YEEYEEOS_AP_KTASK result=(PASS|FAIL) cpus=(\d+) ap_dispatches=(\d+) "
    r"ap_cpus=(\d+) owner_cpu=(-?\d+) loops_before=(\d+) loops_after=(\d+)"
)
KTASK_CPU_LINE = re.compile(
    r"YEEYEEOS_AP_KTASK_CPU cpu=(\d+) kernel_dispatches=(\d+) delta=(\d+) "
    r"user_dispatches_delta=(\d+)"
)
KWORKER_LINE = re.compile(r"kworker: prio=2 loops=(\d+) state=(\w+) cpu=(-?\d+)")


def parse_cpu_lines(out: str) -> list[dict[str, object]]:
    cpus = []
    for m in CPU_LINE.finditer(out):
        cpus.append({
            "id": int(m.group(1)),
            "apic": int(m.group(2)),
            "online": int(m.group(3)),
            "stack": int(m.group(4), 16),
            "switches": int(m.group(6)),
            "timer_ticks": int(m.group(7)),
            "tss": int(m.group(8), 16),
            "ist1_guard": m.group(10),
            "ipis": int(m.group(11)),
            "tlb_seq": int(m.group(12)),
            "resched_ipis": int(m.group(13)),
            "resched_wakes": int(m.group(14)),
            "kernel_dispatches": int(m.group(19)),
            "last_kernel_slot": int(m.group(20)),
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
            "resched_ipis": int(m.group(5)),
            "resched_wakes": int(m.group(6)),
            "kernel_dispatches": int(m.group(7)),
            "last_kernel_slot": int(m.group(8)),
        })
    return rows


def parse_kworker(out: str) -> dict[str, object] | None:
    m = KWORKER_LINE.search(out)
    if not m:
        return None
    return {"loops": int(m.group(1)), "state": m.group(2), "cpu": int(m.group(3))}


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
        "Boot brings 4 CPUs online with AP kernel dispatch off and kworker on CPU0",
        "ktasks runs the kworker kernel task on application processors",
        "APs show kernel dispatches only, with zero user dispatches and restored idle stacks",
        "After ktasks, AP kernel/user switches freeze while timers advance and kworker returns to CPU0",
        "User demo still runs on APs after ktasks and hardening/status stay healthy",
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

    def read_sched() -> tuple[list[dict[str, int]] | None, str]:
        p = len(q.serial_text())
        q.send_text("sched")
        if not q.wait_for(f"YEEYEEOS_SCHED cpu={SMP_CPUS - 1} ", 5.0, start=p):
            return None, q.serial_text()[p:]
        time.sleep(0.15)
        out = q.serial_text()[p:]
        return parse_sched_lines(out), out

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
            base_sched, base_sched_tx = read_sched()
            base_cpu_map = {int(c["id"]): c for c in base_cpu["cpus"]} if base_cpu else {}
            base_sched_map = {r["cpu"]: r for r in base_sched} if base_sched else {}
            base_kw = parse_kworker(base_sched_tx)
            base_ok = (
                boot_ok
                and base_cpu is not None and base_cpu["present"] == SMP_CPUS
                and base_cpu["online"] == SMP_CPUS
                and sorted(base_cpu_map) == list(range(SMP_CPUS))
                and sorted(base_sched_map) == list(range(SMP_CPUS))
                and len({base_cpu_map[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                and all(base_cpu_map[i]["tss"] == 0x28
                        and base_cpu_map[i]["ist1_guard"] == "unmapped"
                        for i in range(SMP_CPUS))
                and all(base_sched_map[i]["switches"] == 0
                        and base_sched_map[i]["dispatches"] == 0
                        and base_sched_map[i]["kernel_dispatches"] == 0
                        and base_sched_map[i]["last_kernel_slot"] == 255
                        for i in range(1, SMP_CPUS))
                and all(base_cpu_map[i]["resched_ipis"] == 0
                        and base_cpu_map[i]["resched_wakes"] == 0
                        for i in range(SMP_CPUS))
                and base_kw is not None and int(base_kw["loops"]) >= 1
                and int(base_kw["cpu"]) == 0
            )
            check(
                names[0], base_ok,
                f"ap_switches={[base_sched_map[i]['switches'] for i in range(1, SMP_CPUS)] if base_sched_map else 'missing'}, "
                f"ap_kernel_dispatches={[base_sched_map[i]['kernel_dispatches'] for i in range(1, SMP_CPUS)] if base_sched_map else 'missing'}, "
                f"kworker_cpu={base_kw['cpu'] if base_kw else 'missing'}",
            )

            kp = len(q.serial_text())
            q.send_text("ktasks")
            kt_wait = q.wait_for("YEEYEEOS_AP_KTASK result=", 15.0, start=kp)
            time.sleep(0.25)
            kt_tx = q.serial_text()[kp:]
            kt_matches = KTASK_LINE.findall(kt_tx)
            kt = None
            if kt_matches:
                m = kt_matches[-1]
                kt = {
                    "result": m[0],
                    "cpus": int(m[1]),
                    "ap_dispatches": int(m[2]),
                    "ap_cpus": int(m[3]),
                    "owner_cpu": int(m[4]),
                    "loops_before": int(m[5]),
                    "loops_after": int(m[6]),
                }
            kt_cpus = []
            for m in KTASK_CPU_LINE.finditer(kt_tx):
                kt_cpus.append({
                    "cpu": int(m.group(1)),
                    "kernel_dispatches": int(m.group(2)),
                    "delta": int(m.group(3)),
                    "user_delta": int(m.group(4)),
                })
            kt_cpu_map = {r["cpu"]: r for r in kt_cpus}
            kt_ok = False
            kt_detail = "ktasks marker missing"
            if kt is not None and kt_wait:
                ap_deltas = [kt_cpu_map[i]["delta"] for i in range(1, SMP_CPUS)
                             if i in kt_cpu_map]
                distinct = sum(1 for d in ap_deltas if d > 0)
                kt_ok = (
                    kt["result"] == "PASS"
                    and "AP KTASK: PASS" in kt_tx
                    and kt["cpus"] == SMP_CPUS
                    and kt["ap_dispatches"] >= KTASK_MIN_DISPATCHES
                    and kt["ap_cpus"] >= 1 and kt["ap_cpus"] == distinct
                    and 1 <= kt["owner_cpu"] < SMP_CPUS
                    and kt["loops_after"] > kt["loops_before"]
                    and sorted(kt_cpu_map) == list(range(1, SMP_CPUS))
                    and all(kt_cpu_map[i]["user_delta"] == 0 for i in range(1, SMP_CPUS))
                    and sum(ap_deltas) == kt["ap_dispatches"]
                    and all(kt_cpu_map[i]["delta"] >= 0 for i in range(1, SMP_CPUS))
                    and "YEEYEEOS_KERNEL_PANIC" not in kt_tx
                )
                kt_detail = (
                    f"ap_dispatches={kt['ap_dispatches']}, per_ap={ap_deltas}, "
                    f"ap_cpus={kt['ap_cpus']}, owner_cpu={kt['owner_cpu']}, "
                    f"loops {kt['loops_before']}->{kt['loops_after']}"
                )
            check(names[1], kt_ok, kt_detail)

            time.sleep(0.1)
            post_cpu = read_percpu()
            post_sched, post_sched_tx = read_sched()
            post_cpu_map = {int(c["id"]): c for c in post_cpu["cpus"]} if post_cpu else {}
            post_sched_map = {r["cpu"]: r for r in post_sched} if post_sched else {}
            post_kw = parse_kworker(post_sched_tx)
            post_ok = False
            post_detail = "post-ktasks state missing"
            if kt is not None and sorted(post_cpu_map) == list(range(SMP_CPUS)) \
                    and sorted(post_sched_map) == list(range(SMP_CPUS)):
                ap_kdisp = [post_cpu_map[i]["kernel_dispatches"] for i in range(1, SMP_CPUS)]
                post_ok = (
                    sum(ap_kdisp) == kt["ap_dispatches"]
                    and all(post_cpu_map[i]["switches"] == 2 * post_cpu_map[i]["kernel_dispatches"]
                            and post_sched_map[i]["dispatches"] == 0
                            and post_sched_map[i]["kernel_dispatches"] == post_cpu_map[i]["kernel_dispatches"]
                            for i in range(1, SMP_CPUS))
                    and all(post_cpu_map[i]["last_kernel_slot"] == 2
                            for i in range(1, SMP_CPUS) if post_cpu_map[i]["kernel_dispatches"] > 0)
                    and all(post_cpu_map[i]["tss"] == 0x28
                            and post_cpu_map[i]["ist1_guard"] == "unmapped"
                            and post_cpu_map[i]["stack"] == base_cpu_map[i]["stack"]
                            for i in range(SMP_CPUS))
                    and post_cpu["present"] == SMP_CPUS and post_cpu["online"] == SMP_CPUS
                    and len({post_cpu_map[i]["tlb_seq"] for i in range(SMP_CPUS)}) == 1
                    and post_kw is not None
                )
                post_detail = (
                    f"ap_kernel_dispatches={ap_kdisp}, "
                    f"ap_switches={[post_cpu_map[i]['switches'] for i in range(1, SMP_CPUS)]}, "
                    f"ap_user_dispatches={[post_sched_map[i]['dispatches'] for i in range(1, SMP_CPUS)]}, "
                    f"stacks restored"
                )
            check(names[2], post_ok and kt_ok, post_detail)

            time.sleep(1.0)
            later_cpu = read_percpu()
            later_sched, later_sched_tx = read_sched()
            later_cpu_map = {int(c["id"]): c for c in later_cpu["cpus"]} if later_cpu else {}
            later_sched_map = {r["cpu"]: r for r in later_sched} if later_sched else {}
            later_kw = parse_kworker(later_sched_tx)
            idle_ok = False
            idle_detail = "later idle state missing"
            if (post_cpu and later_cpu and post_sched and later_sched
                    and sorted(later_cpu_map) == list(range(SMP_CPUS))
                    and sorted(later_sched_map) == list(range(SMP_CPUS))):
                ap_ticks = [later_cpu_map[i]["timer_ticks"] - post_cpu_map[i]["timer_ticks"]
                            for i in range(1, SMP_CPUS)]
                idle_ok = (
                    all(t > 0 for t in ap_ticks)
                    and all(later_cpu_map[i]["switches"] == post_cpu_map[i]["switches"]
                            and later_cpu_map[i]["kernel_dispatches"] == post_cpu_map[i]["kernel_dispatches"]
                            and later_sched_map[i]["dispatches"] == 0
                            for i in range(1, SMP_CPUS))
                    and all(later_cpu_map[i]["ipis"] == post_cpu_map[i]["ipis"]
                            and later_cpu_map[i]["resched_ipis"] == post_cpu_map[i]["resched_ipis"]
                            and later_cpu_map[i]["resched_wakes"] == post_cpu_map[i]["resched_wakes"]
                            and later_cpu_map[i]["tlb_seq"] == post_cpu_map[i]["tlb_seq"]
                            for i in range(SMP_CPUS))
                    and all(later_cpu_map[i]["stack"] == base_cpu_map[i]["stack"]
                            for i in range(SMP_CPUS))
                    and later_kw is not None and post_kw is not None
                    and int(later_kw["loops"]) > int(post_kw["loops"])
                    and int(later_kw["cpu"]) == 0
                )
                idle_detail = (
                    f"ap_ticks +{ap_ticks}, ap_kernel_dispatches frozen at "
                    f"{[later_cpu_map[i]['kernel_dispatches'] for i in range(1, SMP_CPUS)]}, "
                    f"ap_switches frozen at {[later_cpu_map[i]['switches'] for i in range(1, SMP_CPUS)]}, "
                    f"kworker cpu={later_kw['cpu'] if later_kw else 'missing'} "
                    f"loops {post_kw['loops'] if post_kw else 'missing'}->{later_kw['loops'] if later_kw else 'missing'}"
                )
            pos = len(q.serial_text())
            q.send_text("echo ktask alive")
            alive = q.wait_for("\nktask alive\n", 5.0, start=pos)
            check(names[3], idle_ok and alive, idle_detail + f", shell_alive={alive}")

            up = len(q.serial_text())
            q.send_text("user")
            waiting = q.wait_for("YEEYEEOS_USER pid=5 read-wait", 15.0, start=up)
            if waiting:
                q.send_text("hi")
            demo_done = q.wait_for("YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2", 30.0, start=up)
            tx_user = q.serial_text()[up:]
            time.sleep(0.3)
            after_cpu = read_percpu()
            after_sched, _ = read_sched()
            after_cpu_map = {int(c["id"]): c for c in after_cpu["cpus"]} if after_cpu else {}
            after_sched_map = {r["cpu"]: r for r in after_sched} if after_sched else {}
            user_ok = False
            user_detail = "post-demo state missing"
            if (demo_done and later_cpu_map and after_cpu_map
                    and sorted(after_cpu_map) == list(range(SMP_CPUS))
                    and sorted(after_sched_map) == list(range(SMP_CPUS))):
                ap_user = [after_sched_map[i]["dispatches"] for i in range(1, SMP_CPUS)]
                user_ok = (
                    "YEEYEEOS_USER pid=5 read=ok line=hi" in tx_user
                    and "YEEYEEOS_KERNEL_PANIC" not in tx_user
                    and all(d >= 1 for d in ap_user)
                    and all(after_cpu_map[i]["kernel_dispatches"] == later_cpu_map[i]["kernel_dispatches"]
                            for i in range(1, SMP_CPUS))
                    and all(after_cpu_map[i]["stack"] == base_cpu_map[i]["stack"]
                            and after_cpu_map[i]["tss"] == 0x28
                            and after_cpu_map[i]["ist1_guard"] == "unmapped"
                            for i in range(SMP_CPUS))
                )
                user_detail = (
                    f"proc_done={demo_done}, ap_user_dispatches={ap_user}, "
                    f"ap_kernel_dispatches={[after_cpu_map[i]['kernel_dispatches'] for i in range(1, SMP_CPUS)]}"
                )
            hp = len(q.serial_text())
            q.send_text("hardening")
            hard_done = q.wait_for("YEEYEEOS_HARDENING_DONE result=PASS", 6.0, start=hp)
            hard_tx = q.serial_text()[hp:]
            hard_ok = (
                hard_done
                and "YEEYEEOS_HARDENING stack_guards shell=unmapped ist=unmapped "
                    "idle_kworker_user=unmapped ap_ist1=unmapped" in hard_tx
            )
            sp = len(q.serial_text())
            q.send_text("status")
            status_done = q.wait_for("per-CPU slot(s)", 5.0, start=sp)
            status_tx = q.serial_text()[sp:]
            status_ok = (
                status_done
                and "interrupts: mode=apic timer=lapic" in status_tx
                and f"cpu: {SMP_CPUS} online of {SMP_CPUS} per-CPU slot(s)" in status_tx
            )
            check(
                names[4], user_ok and hard_ok and status_ok,
                user_detail + f", hardening={hard_ok}, status={status_ok}",
            )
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
        "suite": "ktask",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} kernel-task AP scheduler checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/ktask-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
