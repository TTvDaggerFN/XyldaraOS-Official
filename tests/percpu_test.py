#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for SMP: spinlocks, GS-based per-CPU state, AP timer IRQs."""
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

CPU_LINE = re.compile(
    r"YEEYEEOS_PERCPU_CPU id=(\d+) apic=(\d+) online=([01]) "
    r"stack_top=(0x[0-9a-f]+) irqs=(\d+) switches=(\d+) timer_ticks=(\d+) "
    r"tss=0x([0-9a-f]+) ist1=(0x[0-9a-f]+) ist1_guard=(unmapped|mapped)"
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
        })
    return cpus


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
        "Per-CPU and spinlock boot self-tests pass",
        "Two MADT CPUs are online in per-CPU slots with own stacks, TSS, and IST1",
        "BSP and AP both service timer IRQs; AP never context-switches",
        "Timer-IRQ spinlock contention is observed (trylock fails, then succeeds)",
        "Shell status reports 2 online CPUs of 2 per-CPU slots",
    ]

    def fail_rest(reason: str) -> None:
        done = {str(c["name"]) for c in checks}
        for name in names:
            if name not in done:
                check(name, False, reason)

    q = QemuSession(iso, artifacts, qemu, ovmf_dir, use_kvm, smp=2)
    try:
        q.start()
        if not q.wait_for("YEEYEEOS_BOOT_OK", 25.0):
            fail_rest("boot failed")
        else:
            time.sleep(0.15)
            tx = q.serial_text()

            boot_ok = (
                "YEEYEEOS_PERCPU_SELFTEST result=PASS" in tx
                and "YEEYEEOS_SPINLOCK_SELFTEST result=PASS" in tx
                and "[KERNEL] Per-CPU state self-test: PASS" in tx
                and "[KERNEL] Spinlock self-test (trylock, irqsave, timer-IRQ contention): PASS" in tx
            )
            check(names[0], boot_ok, "PERCPU_SELFTEST + SPINLOCK_SELFTEST PASS")

            cm = re.search(r"YEEYEEOS_SPINLOCK_CONTENTION busy=(\d+) acquired=(\d+) checks=(\d+)", tx)
            if cm:
                busy, acquired, total = int(cm.group(1)), int(cm.group(2)), int(cm.group(3))
                contention_ok = busy > 0 and acquired > 0 and total == busy + acquired
                detail = f"busy={busy}, acquired={acquired}, checks={total}"
            else:
                contention_ok, detail = False, "YEEYEEOS_SPINLOCK_CONTENTION marker missing"
            check(names[3], contention_ok, detail)

            def read_percpu() -> dict[str, object] | None:
                p = len(q.serial_text())
                q.send_text("percpu")
                if not q.wait_for("YEEYEEOS_PERCPU_CPU id=1", 5.0, start=p):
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
                    "out": out,
                    "present": int(mm.group(1)),
                    "online": int(mm.group(2)),
                    "max": int(mm.group(3)),
                    "gs": int(mm.group(4), 16),
                    "current": int(mm.group(5)),
                    "cpus": parse_cpu_lines(out),
                }

            p1 = read_percpu()
            time.sleep(0.3)
            p2 = read_percpu()
            if p1 and p2:
                cpus1 = {c["id"]: c for c in p1["cpus"]}
                cpus2 = {c["id"]: c for c in p2["cpus"]}
                c0, c1 = cpus1.get(0), cpus1.get(1)
                slot_ok = (
                    p1["present"] == 2 and p1["online"] == 2 and p1["current"] == 0
                    and p1["gs"] != 0 and (p1["gs"] & 0x3F) == 0
                    and "PER-CPU STATE" in p1["out"]
                    and "slots: present=2 online=2 max=16" in p1["out"]
                    and "cpu0: apic_id=0 online=yes" in p1["out"]
                    and "cpu1: apic_id=1 online=yes" in p1["out"]
                    and c0 is not None and c1 is not None
                    and c0["apic"] == 0 and c1["apic"] == 1
                    and c0["online"] == 1 and c1["online"] == 1
                    and c0["stack"] != 0 and c1["stack"] != 0
                    and c1["stack"] != c0["stack"]
                    and c0["tss"] == 0x28 and c1["tss"] == 0x28
                    and c0["ist1"] != 0 and c1["ist1"] != 0
                    and c1["ist1"] != c0["ist1"]
                    and c0["ist1_guard"] == "unmapped"
                    and c1["ist1_guard"] == "unmapped"
                    and c1["switches"] == 0
                )
                detail = (
                    f"present={p1['present']}, online={p1['online']}, gs=0x{p1['gs']:x}, "
                    f"cpu0_stack=0x{c0['stack'] if c0 else 0:x}, "
                    f"cpu1_stack=0x{c1['stack'] if c1 else 0:x}, "
                    f"cpu1_tss=0x{c1['tss'] if c1 else 0:x}, "
                    f"cpu1_ist1=0x{c1['ist1'] if c1 else 0:x}"
                )
            else:
                slot_ok, detail = False, "percpu shell marker missing"
            check(names[1], slot_ok, detail)

            if p1 and p2 and 0 in {c["id"] for c in p1["cpus"]} and 1 in {c["id"] for c in p1["cpus"]} \
                    and 0 in {c["id"] for c in p2["cpus"]} and 1 in {c["id"] for c in p2["cpus"]}:
                c01 = {c["id"]: c for c in p1["cpus"]}[0]
                c02 = {c["id"]: c for c in p2["cpus"]}[0]
                c11 = {c["id"]: c for c in p1["cpus"]}[1]
                c12 = {c["id"]: c for c in p2["cpus"]}[1]
                progress_ok = (
                    p2["gs"] == p1["gs"]
                    and c02["apic"] == c01["apic"] and c02["online"] == 1
                    and c02["stack"] == c01["stack"] != 0
                    and c02["irqs"] > c01["irqs"]
                    and c02["switches"] >= c01["switches"] and c02["switches"] > 0
                    and c02["timer_ticks"] > c01["timer_ticks"]
                    and c12["online"] == 1
                    and c12["stack"] == c11["stack"] != 0
                    and c12["tss"] == 0x28 and c12["ist1_guard"] == "unmapped"
                    and c12["irqs"] > c11["irqs"]
                    and c12["timer_ticks"] > c11["timer_ticks"]
                    and c12["switches"] == 0
                )
                detail = (
                    f"cpu0 irqs {c01['irqs']} -> {c02['irqs']}, timer_ticks "
                    f"{c01['timer_ticks']} -> {c02['timer_ticks']}, switches={c02['switches']}; "
                    f"cpu1 irqs {c11['irqs']} -> {c12['irqs']}, timer_ticks "
                    f"{c11['timer_ticks']} -> {c12['timer_ticks']}, switches=0"
                )
            else:
                progress_ok, detail = False, "per-CPU counters missing"
            check(names[2], progress_ok, detail)

            pos = len(q.serial_text())
            q.send_text("status")
            status_ok = q.wait_for("per-CPU slot(s)", 5.0, start=pos)
            out = q.serial_text()[pos:]
            status_ok = bool(
                status_ok and "yee> status" in out
                and "interrupts: mode=apic timer=lapic" in out
                and "cpu: 2 online of 2 per-CPU slot(s)" in out
            )
            check(names[4], status_ok, "cpu: 2 online of 2 per-CPU slot(s)")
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
        "smp": 2,
        "suite": "smp-percpu",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} SMP-groundwork checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/percpu-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
