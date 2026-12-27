#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF test for sustained cross-CPU lock, allocator, heap, IPI, and TLB stress on -smp 4."""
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
STRESS_ROUNDS = 32
STRESS_ITERS = 24
STRESS_GUARD_CYCLES = 2
EXPECTED_OPS = SMP_CPUS * STRESS_ROUNDS * STRESS_ITERS
EXPECTED_GUARD_OPS = STRESS_ROUNDS * STRESS_GUARD_CYCLES * 2
EXPECTED_SEQ_DELTA = STRESS_ROUNDS + EXPECTED_GUARD_OPS

CPU_LINE = re.compile(
    r"YEEYEEOS_PERCPU_CPU id=(\d+) apic=(\d+) online=([01]) "
    r"stack_top=(0x[0-9a-f]+) irqs=(\d+) switches=(\d+) timer_ticks=(\d+) "
    r"tss=0x([0-9a-f]+) ist1=(0x[0-9a-f]+) ist1_guard=(unmapped|mapped) "
    r"ipis=(\d+) tlb_seq=(\d+)"
)
STRESS_LINE = re.compile(
    r"YEEYEEOS_SMP_STRESS result=(PASS|FAIL) cpus=(\d+) rounds=(\d+) "
    r"lock_ops=(\d+) pmm_ops=(\d+) heap_ops=(\d+) guard_ops=(\d+) fail=(\d+)"
)
MEM_FREE_LINE = re.compile(r"free pages: (\d+)")
HEAP_LINE = re.compile(r"used: (\d+) KB in (\d+) blocks")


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
        "Boot brings 4 CPUs online with stock IPI/contention tests and zero AP switches",
        "Stress command passes with exact lock, PMM, heap, and TLB guard operation counts",
        "Stress advances the shared TLB sequence and AP IPI counts by the expected amount",
        "PMM and heap return to their baseline after the stress command",
        "Hardening, per-CPU status, and shell stay healthy after stress",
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

    def read_mem() -> int | None:
        p = len(q.serial_text())
        q.send_text("mem")
        if not q.wait_for("free pages:", 5.0, start=p):
            return None
        time.sleep(0.08)
        mm = MEM_FREE_LINE.search(q.serial_text()[p:])
        return int(mm.group(1)) if mm else None

    def read_heap() -> tuple[int, int] | None:
        p = len(q.serial_text())
        q.send_text("heap")
        if not q.wait_for("KERNEL HEAP", 5.0, start=p):
            return None
        time.sleep(0.08)
        mm = HEAP_LINE.search(q.serial_text()[p:])
        return (int(mm.group(1)), int(mm.group(2))) if mm else None

    q = QemuSession(iso, artifacts, qemu, ovmf_dir, use_kvm, smp=SMP_CPUS)
    try:
        q.start()
        if not q.wait_for("YEEYEEOS_BOOT_OK", 30.0):
            fail_rest("boot failed")
        else:
            time.sleep(0.2)
            tx = q.serial_text()
            boot_tx = tx
            boot_ok = (
                "YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 "
                "aps_started=3 ap_timers=3" in boot_tx
                and "YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=4 acked=3 ipis=3" in boot_tx
                and "YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4" in boot_tx
                and "[KERNEL] AP startup self-test: PASS" in boot_tx
            )
            base_cpu = read_percpu()
            base_ok = False
            base_map: dict[int, dict[str, object]] = {}
            base_detail = "baseline percpu missing"
            if base_cpu and sorted(int(c["id"]) for c in base_cpu["cpus"]) == list(range(SMP_CPUS)):
                base_map = {int(c["id"]): c for c in base_cpu["cpus"]}
                base_seqs = {base_map[i]["tlb_seq"] for i in range(SMP_CPUS)}
                base_ok = (
                    boot_ok
                    and base_cpu["present"] == SMP_CPUS and base_cpu["online"] == SMP_CPUS
                    and all(base_map[i]["online"] == 1 and base_map[i]["apic"] == i
                            for i in range(SMP_CPUS))
                    and len({base_map[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and len({base_map[i]["ist1"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and all(base_map[i]["tss"] == 0x28 for i in range(SMP_CPUS))
                    and all(base_map[i]["ist1_guard"] == "unmapped" for i in range(SMP_CPUS))
                    and len(base_seqs) == 1
                    and all(base_map[i]["switches"] == 0 and base_map[i]["timer_ticks"] > 0
                            for i in range(1, SMP_CPUS))
                )
                base_detail = (
                    f"online=4, tlb_seq={base_map[0]['tlb_seq']}, "
                    f"ap_ipis={[base_map[i]['ipis'] for i in range(1, SMP_CPUS)]}, "
                    f"ap_switches=0"
                )
            check(names[0], base_ok, base_detail)

            base_mem = read_mem()
            base_heap = read_heap()

            sp = len(q.serial_text())
            q.send_text("stress")
            stress_wait = q.wait_for("YEEYEEOS_SMP_STRESS result=", 40.0, start=sp)
            time.sleep(0.15)
            stress_tx = q.serial_text()[sp:]
            sm = STRESS_LINE.search(stress_tx)
            stress_ok = False
            stress_detail = "stress marker missing"
            if sm:
                stress_ok = (
                    stress_wait
                    and sm.group(1) == "PASS"
                    and int(sm.group(2)) == SMP_CPUS
                    and int(sm.group(3)) == STRESS_ROUNDS
                    and int(sm.group(4)) == EXPECTED_OPS
                    and int(sm.group(5)) == EXPECTED_OPS
                    and int(sm.group(6)) == EXPECTED_OPS
                    and int(sm.group(7)) == EXPECTED_GUARD_OPS
                    and int(sm.group(8)) == 0
                    and "SMP STRESS: PASS" in stress_tx
                    and "YEEYEEOS_KERNEL_PANIC" not in stress_tx
                )
                stress_detail = (
                    f"result={sm.group(1)} cpus={sm.group(2)} rounds={sm.group(3)} "
                    f"lock_ops={sm.group(4)} pmm_ops={sm.group(5)} heap_ops={sm.group(6)} "
                    f"guard_ops={sm.group(7)} fail={sm.group(8)}"
                )
            check(names[1], stress_ok, stress_detail)

            after_cpu = read_percpu()
            after_ok = False
            after_detail = "post-stress percpu missing"
            if (base_map and after_cpu
                    and sorted(int(c["id"]) for c in after_cpu["cpus"]) == list(range(SMP_CPUS))):
                after_map = {int(c["id"]): c for c in after_cpu["cpus"]}
                after_seqs = {after_map[i]["tlb_seq"] for i in range(SMP_CPUS)}
                seq_delta = int(after_map[0]["tlb_seq"]) - int(base_map[0]["tlb_seq"])
                ap_ipi_deltas = {
                    i: int(after_map[i]["ipis"]) - int(base_map[i]["ipis"])
                    for i in range(1, SMP_CPUS)
                }
                bsp_ipi_delta = int(after_map[0]["ipis"]) - int(base_map[0]["ipis"])
                ap_ticks_ok = all(
                    after_map[i]["timer_ticks"] > base_map[i]["timer_ticks"]
                    and after_map[i]["irqs"] > base_map[i]["irqs"]
                    for i in range(1, SMP_CPUS)
                )
                after_ok = (
                    after_cpu["present"] == SMP_CPUS and after_cpu["online"] == SMP_CPUS
                    and all(after_map[i]["online"] == 1 for i in range(SMP_CPUS))
                    and len({after_map[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and len({after_map[i]["ist1"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and all(after_map[i]["tss"] == 0x28 for i in range(SMP_CPUS))
                    and all(after_map[i]["ist1_guard"] == "unmapped" for i in range(SMP_CPUS))
                    and all(after_map[i]["stack"] == base_map[i]["stack"] for i in range(SMP_CPUS))
                    and all(after_map[i]["ist1"] == base_map[i]["ist1"] for i in range(SMP_CPUS))
                    and all(after_map[i]["switches"] == 0 for i in range(1, SMP_CPUS))
                    and len(after_seqs) == 1
                    and seq_delta == EXPECTED_SEQ_DELTA
                    and all(ap_ipi_deltas[i] == EXPECTED_SEQ_DELTA for i in range(1, SMP_CPUS))
                    and bsp_ipi_delta == 0
                    and ap_ticks_ok
                )
                after_detail = (
                    f"seq +{seq_delta} (expected +{EXPECTED_SEQ_DELTA}), "
                    f"ap_ipi_deltas={[ap_ipi_deltas[i] for i in range(1, SMP_CPUS)]}, "
                    f"bsp_ipi_delta={bsp_ipi_delta}, ap_switches=0, stacks stable"
                )
            check(names[2], after_ok and stress_ok, after_detail)

            after_mem = read_mem()
            after_heap = read_heap()
            mem_ok = (
                base_mem is not None and after_mem is not None and base_mem == after_mem
                and base_heap is not None and after_heap is not None and base_heap == after_heap
            )
            check(
                names[3], mem_ok,
                f"free_pages {base_mem} -> {after_mem}; heap (used_kb, blocks) {base_heap} -> {after_heap}",
            )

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
            pos = len(q.serial_text())
            q.send_text("echo stress alive")
            alive = q.wait_for("\nstress alive\n", 5.0, start=pos)
            check(
                names[4],
                hard_ok and status_ok and alive,
                f"hardening PASS ap_ist1=unmapped; status {SMP_CPUS} online of {SMP_CPUS}; shell_alive={alive}",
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
        "suite": "stress",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} stress checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/stress-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
