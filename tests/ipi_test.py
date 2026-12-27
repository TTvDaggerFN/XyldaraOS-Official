#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for cross-CPU IPIs, TLB shootdown, and cross-CPU spinlock contention on -smp 4."""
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
    r"ipis=(\d+) tlb_seq=(\d+)"
)
IPI_SELFTEST_LINE = re.compile(
    r"YEEYEEOS_SMP_IPI_SELFTEST result=(PASS|FAIL) cpus=(\d+) acked=(\d+) "
    r"ipis=(\d+) seq=(\d+)"
)
XCPU_LINE = re.compile(
    r"YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=(\d+) acquired=(\d+) "
    r"checks=(\d+) cpus=(\d+)"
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
        "Boot logs IPI barrier/self-test, cross-CPU spinlock contention, and 4 online CPUs",
        "percpu shows per-AP IPI counts, one shared TLB sequence, and unmapped guards",
        "User demo completes with all APs online and triggers TLB shootdowns",
        "APs return to idle with frozen switches and IPIs while timer IRQs advance",
        "Hardening reports AP IST1 guards unmapped; status shows 4 online CPUs",
    ]

    def fail_rest(reason: str) -> None:
        done = {str(c["name"]) for c in checks}
        for name in names:
            if name not in done:
                check(name, False, reason)

    q = QemuSession(iso, artifacts, qemu, ovmf_dir, use_kvm, smp=SMP_CPUS)
    try:
        q.start()
        if not q.wait_for("YEEYEEOS_BOOT_OK", 30.0):
            fail_rest("boot failed")
        else:
            time.sleep(0.15)
            tx = q.serial_text()
            ipi_m = IPI_SELFTEST_LINE.search(tx)
            xcpu_m = XCPU_LINE.search(tx)
            boot_seq = int(ipi_m.group(5)) if ipi_m else -1
            boot_ok = (
                "YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 "
                "aps_started=3 ap_timers=3" in tx
                and "[KERNEL] AP startup self-test: PASS" in tx
                and ipi_m is not None
                and ipi_m.group(1) == "PASS"
                and int(ipi_m.group(2)) == SMP_CPUS
                and int(ipi_m.group(3)) == SMP_CPUS - 1
                and int(ipi_m.group(4)) == SMP_CPUS - 1
                and xcpu_m is not None
                and int(xcpu_m.group(1)) >= SMP_CPUS - 1
                and int(xcpu_m.group(2)) >= SMP_CPUS - 1
                and int(xcpu_m.group(3)) == int(xcpu_m.group(1)) + int(xcpu_m.group(2))
                and int(xcpu_m.group(4)) == SMP_CPUS
            )
            detail = (
                f"ipi_selftest={ipi_m.group(0) if ipi_m else 'missing'}; "
                f"xcpu={xcpu_m.group(0) if xcpu_m else 'missing'}"
            )
            check(names[0], boot_ok, detail)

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
                    "out": out,
                    "present": int(mm.group(1)),
                    "online": int(mm.group(2)),
                    "gs": int(mm.group(4), 16),
                    "cpus": parse_cpu_lines(out),
                }

            p1 = read_percpu()
            p1_ok = False
            p1_detail = "percpu output missing"
            p1_cpus: dict[int, dict[str, object]] = {}
            if p1 and sorted(c["id"] for c in p1["cpus"]) == list(range(SMP_CPUS)):
                p1_cpus = {int(c["id"]): c for c in p1["cpus"]}
                tlb_seqs = {p1_cpus[i]["tlb_seq"] for i in range(SMP_CPUS)}
                p1_ok = (
                    p1["present"] == SMP_CPUS and p1["online"] == SMP_CPUS
                    and all(p1_cpus[i]["online"] == 1 and p1_cpus[i]["apic"] == i
                            for i in range(SMP_CPUS))
                    and len({p1_cpus[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and len({p1_cpus[i]["ist1"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and all(p1_cpus[i]["tss"] == 0x28 for i in range(SMP_CPUS))
                    and all(p1_cpus[i]["ist1_guard"] == "unmapped" for i in range(SMP_CPUS))
                    and p1_cpus[0]["ipis"] == 0
                    and all(int(p1_cpus[i]["ipis"]) >= SMP_CPUS - 1 for i in range(1, SMP_CPUS))
                    and len(tlb_seqs) == 1
                    and int(p1_cpus[0]["tlb_seq"]) == boot_seq + 2
                    and all(c["timer_ticks"] > 0 and c["switches"] == 0
                            for c in (p1_cpus[i] for i in range(1, SMP_CPUS)))
                )
                p1_detail = (
                    f"ap_ipis={[p1_cpus[i]['ipis'] for i in range(1, SMP_CPUS)]}, "
                    f"tlb_seq={p1_cpus[0]['tlb_seq']} (selftest seq={boot_seq}, +2 barriers), "
                    f"guards unmapped, tss=0x28"
                )
            check(names[1], p1_ok, p1_detail)

            serial_pos = len(q.serial_text())
            q.send_text("user")
            waiting = q.wait_for("YEEYEEOS_USER pid=5 read-wait", 15.0, start=serial_pos)
            if waiting:
                q.send_text("hi")
            demo_done = q.wait_for("YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2", 25.0, start=serial_pos)
            tx_user = q.serial_text()[serial_pos:]
            demo_ok = (
                demo_done
                and "YEEYEEOS_USER pid=1 waitpid=ok status=7" in tx_user
                and "YEEYEEOS_USER pid=5 read=ok line=hi" in tx_user
                and "YEEYEEOS_KERNEL_PANIC" not in tx_user
            )
            time.sleep(0.3)
            p2 = read_percpu()
            p2_cpus: dict[int, dict[str, object]] = {}
            p2_ok = False
            p2_detail = "percpu output missing after demo"
            if p2 and sorted(c["id"] for c in p2["cpus"]) == list(range(SMP_CPUS)):
                p2_cpus = {int(c["id"]): c for c in p2["cpus"]}
                p2_seqs = {p2_cpus[i]["tlb_seq"] for i in range(SMP_CPUS)}
                ipi_deltas = {
                    i: int(p2_cpus[i]["ipis"]) - int(p1_cpus[i]["ipis"])
                    for i in range(1, SMP_CPUS)
                } if p1_cpus else {}
                seq_delta = int(p2_cpus[0]["tlb_seq"]) - int(p1_cpus[0]["tlb_seq"]) if p1_cpus else -1
                base_ipis = sum(int(p1_cpus[i]["ipis"]) for i in range(SMP_CPUS)) if p1_cpus else 0
                now_ipis = sum(int(p2_cpus[i]["ipis"]) for i in range(SMP_CPUS))
                delivery_delta = now_ipis - base_ipis
                p2_ok = (
                    bool(p1_cpus)
                    and len(p2_seqs) == 1
                    and seq_delta >= 5
                    and delivery_delta == seq_delta * (SMP_CPUS - 1)
                    and all(p2_cpus[i]["online"] == 1 for i in range(SMP_CPUS))
                    and all(p2_cpus[i]["ist1_guard"] == "unmapped" for i in range(SMP_CPUS))
                    and all(p2_cpus[i]["stack"] == p1_cpus[i]["stack"] for i in range(1, SMP_CPUS))
                )
                p2_detail = (
                    f"user_done={demo_done}, seq +{seq_delta}, "
                    f"ap_ipi_deltas={[ipi_deltas[i] for i in range(1, SMP_CPUS)]}, "
                    f"bsp_ipis={p2_cpus[0]['ipis']}, total_delivery=+{delivery_delta} "
                    f"(expected +{seq_delta * (SMP_CPUS - 1)}), tlb_seq={p2_cpus[0]['tlb_seq']}"
                )
            check(names[2], demo_ok and p2_ok, p2_detail)

            time.sleep(0.5)
            p3 = read_percpu()
            p3_ok = False
            p3_detail = "percpu output missing after idle interval"
            if p2 and p3 and p2_cpus and sorted(c["id"] for c in p3["cpus"]) == list(range(SMP_CPUS)):
                p3_cpus = {int(c["id"]): c for c in p3["cpus"]}
                p3_seqs = {p3_cpus[i]["tlb_seq"] for i in range(SMP_CPUS)}
                ap_ticks_ok = all(
                    p3_cpus[i]["timer_ticks"] > p2_cpus[i]["timer_ticks"]
                    and p3_cpus[i]["irqs"] > p2_cpus[i]["irqs"]
                    for i in range(1, SMP_CPUS)
                )
                ap_stable = all(
                    p3_cpus[i]["switches"] == p2_cpus[i]["switches"]
                    and p3_cpus[i]["stack"] == p2_cpus[i]["stack"]
                    and p3_cpus[i]["ist1"] == p2_cpus[i]["ist1"]
                    and p3_cpus[i]["ist1_guard"] == "unmapped"
                    and p3_cpus[i]["ipis"] == p2_cpus[i]["ipis"]
                    for i in range(1, SMP_CPUS)
                )
                p3_ok = (
                    len(p3_seqs) == 1
                    and p3_cpus[0]["tlb_seq"] == p2_cpus[0]["tlb_seq"]
                    and p3_cpus[0]["switches"] >= p2_cpus[0]["switches"]
                    and p3_cpus[0]["switches"] > 0
                    and p3_cpus[0]["ipis"] == p2_cpus[0]["ipis"]
                    and ap_ticks_ok
                    and ap_stable
                )
                p3_detail = (
                    f"ap_ticks +{[p3_cpus[i]['timer_ticks'] - p2_cpus[i]['timer_ticks'] for i in range(1, SMP_CPUS)]}, "
                    f"ap_switches frozen at {[p3_cpus[i]['switches'] for i in range(1, SMP_CPUS)]}, "
                    f"ap_ipis frozen at {[p3_cpus[i]['ipis'] for i in range(1, SMP_CPUS)]}, "
                    f"bsp_switches {p2_cpus[0]['switches']} -> {p3_cpus[0]['switches']}"
                )
            check(names[3], p3_ok, p3_detail)

            pos = len(q.serial_text())
            q.send_text("hardening")
            hard_done = q.wait_for("YEEYEEOS_HARDENING_DONE result=PASS", 6.0, start=pos)
            hard_tx = q.serial_text()[pos:]
            hard_ok = (
                hard_done
                and "YEEYEEOS_HARDENING stack_guards shell=unmapped ist=unmapped "
                    "idle_kworker_user=unmapped ap_ist1=unmapped" in hard_tx
            )
            pos = len(q.serial_text())
            q.send_text("status")
            status_done = q.wait_for("per-CPU slot(s)", 5.0, start=pos)
            status_tx = q.serial_text()[pos:]
            status_ok = (
                status_done
                and "interrupts: mode=apic timer=lapic" in status_tx
                and f"cpu: {SMP_CPUS} online of {SMP_CPUS} per-CPU slot(s)" in status_tx
            )
            check(
                names[4],
                hard_ok and status_ok,
                f"hardening DONE PASS with ap_ist1=unmapped; status: {SMP_CPUS} online of {SMP_CPUS}",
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
        "suite": "ipi",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} IPI checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/ipi-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
