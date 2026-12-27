#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for per-AP TSS/IST1 and per-AP LAPIC timer idle loops on -smp 4."""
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
    r"ipis=(\d+) tlb_seq=(\d+) resched_ipis=(\d+) resched_wakes=(\d+) "
    r"timer_per_tick=(\d+) timer_calib_ticks=(\d+) timer_calib_counts=(\d+) "
    r"timer_calib_ok=([01])"
)
AP_ONLINE_LINE = re.compile(
    r"YEEYEEOS_AP_ONLINE cpu=(\d+) apic=(\d+) stack_top=(0x[0-9a-f]+) "
    r"guard=unmapped online_by=ap tss=0x([0-9a-f]+) ist1=(0x[0-9a-f]+) "
    r"ist1_guard=unmapped timer=32 hz=(\d+)"
)
AP_TIMER_LINE = re.compile(
    r"YEEYEEOS_AP_TIMER cpu=(\d+) vector=32 hz=(\d+) irqs=(\d+) "
    r"timer_ticks=(\d+) switches=(\d+)"
)
AP_CALIBRATION_LINE = re.compile(
    r"YEEYEEOS_AP_CALIBRATION cpu=(\d+) per_tick=(\d+) counts=(\d+) "
    r"ticks=(\d+) bsp_per_tick=(\d+)"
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
            "timer_per_tick": int(m.group(15)),
            "timer_calib_ticks": int(m.group(16)),
            "timer_calib_counts": int(m.group(17)),
            "timer_calib_ok": int(m.group(18)),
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
        "Boot logs per-AP TSS/IST1, LAPIC timer, and 4-CPU timer self-test",
        "percpu shows 4 CPUs online with own stacks, TSS, IST1, and unmapped guards",
        "Every AP LAPIC timer delivers periodic interrupts in the AP idle loop",
        "APs never context-switch and keep their stacks; BSP scheduler switches",
        "Shell hardening reports AP IST1 guards unmapped; status shows 4 online CPUs",
        "Each AP calibrates its own LAPIC timer rate and reports it in percpu",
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

            online = {int(m.group(1)): m for m in AP_ONLINE_LINE.finditer(tx)}
            timers = {int(m.group(1)): m for m in AP_TIMER_LINE.finditer(tx)}
            calibs = {int(m.group(1)): m for m in AP_CALIBRATION_LINE.finditer(tx)}
            expect_aps = list(range(1, SMP_CPUS))
            stacks = [int(online[i].group(3), 16) for i in expect_aps if i in online]
            ist1s = [int(online[i].group(5), 16) for i in expect_aps if i in online]
            boot_ok = (
                sorted(online) == expect_aps
                and sorted(timers) == expect_aps
                and len(set(stacks)) == len(expect_aps)
                and all(s != 0 for s in stacks)
                and len(set(ist1s)) == len(expect_aps)
                and all(s != 0 for s in ist1s)
                and all(int(online[i].group(2)) == i for i in expect_aps)
                and all(int(online[i].group(4), 16) == 0x28 for i in expect_aps)
                and all(int(online[i].group(6)) == 100 for i in expect_aps)
                and all(int(timers[i].group(2)) == 100 for i in expect_aps)
                and all(int(timers[i].group(3)) >= 2 for i in expect_aps)
                and all(int(timers[i].group(4)) >= 2 for i in expect_aps)
                and all(int(timers[i].group(5)) == 0 for i in expect_aps)
                and "YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 "
                    "aps_started=3 ap_timers=3" in tx
                and "[KERNEL] AP startup self-test: PASS" in tx
            )
            detail = (
                f"aps_online={sorted(online)}, aps_timers={sorted(timers)}, "
                f"ap_stacks={[hex(s) for s in stacks]}, "
                f"ap_ist1s={[hex(s) for s in ist1s]}, ap_timers=3"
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
            time.sleep(0.6)
            p2 = read_percpu()
            if p1 and p2:
                cpus1 = {c["id"]: c for c in p1["cpus"]}
                cpus2 = {c["id"]: c for c in p2["cpus"]}
                slots_ok = (
                    p1["present"] == SMP_CPUS and p1["online"] == SMP_CPUS
                    and sorted(cpus1) == list(range(SMP_CPUS))
                    and sorted(cpus2) == list(range(SMP_CPUS))
                    and f"PER-CPU STATE ({SMP_CPUS} online of {SMP_CPUS} slots)" in p1["out"]
                    and all(cpus1[i]["online"] == 1 and cpus1[i]["apic"] == i
                            for i in range(SMP_CPUS))
                    and len({cpus1[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and all(cpus1[i]["stack"] != 0 for i in range(SMP_CPUS))
                    and len({cpus1[i]["ist1"] for i in range(SMP_CPUS)}) == SMP_CPUS
                    and all(cpus1[i]["ist1"] != 0 for i in range(SMP_CPUS))
                    and all(cpus1[i]["tss"] == 0x28 for i in range(SMP_CPUS))
                    and all(cpus1[i]["ist1_guard"] == "unmapped" for i in range(SMP_CPUS))
                    and all(cpus1[i]["switches"] == 0 for i in range(1, SMP_CPUS))
                )
                detail = (
                    f"present={p1['present']}, online={p1['online']}, "
                    f"stacks={[hex(cpus1[i]['stack']) for i in range(SMP_CPUS)]}, "
                    f"ist1={[hex(cpus1[i]['ist1']) for i in range(SMP_CPUS)]}, tss=0x28"
                )
            else:
                slots_ok, detail = False, "percpu output missing"
            check(names[1], slots_ok, detail)

            if p1 and p2 and sorted(c["id"] for c in p1["cpus"]) == list(range(SMP_CPUS)) \
                    and sorted(c["id"] for c in p2["cpus"]) == list(range(SMP_CPUS)):
                c1 = {c["id"]: c for c in p1["cpus"]}
                c2 = {c["id"]: c for c in p2["cpus"]}
                ap_deltas = {}
                timer_ok = True
                for i in range(1, SMP_CPUS):
                    dticks = c2[i]["timer_ticks"] - c1[i]["timer_ticks"]
                    dirqs = c2[i]["irqs"] - c1[i]["irqs"]
                    ap_deltas[i] = (dticks, dirqs)
                    if not (20 <= dticks <= 300 and 20 <= dirqs <= 300):
                        timer_ok = False
                    if c2[i]["online"] != 1:
                        timer_ok = False
                bsp_dticks = c2[0]["timer_ticks"] - c1[0]["timer_ticks"]
                bsp_dirqs = c2[0]["irqs"] - c1[0]["irqs"]
                if not (20 <= bsp_dticks <= 300 and 20 <= bsp_dirqs <= 300 and c2[0]["online"] == 1):
                    timer_ok = False
                detail = (
                    f"over ~0.6s: bsp ticks +{bsp_dticks}, irqs +{bsp_dirqs}; "
                    + ", ".join(
                        f"cpu{i} ticks +{ap_deltas[i][0]}, irqs +{ap_deltas[i][1]}"
                        for i in range(1, SMP_CPUS)
                    )
                )
                sched_ok = (
                    c2[0]["online"] == 1 and c2[0]["stack"] == c1[0]["stack"] != 0
                    and c2[0]["switches"] >= c1[0]["switches"] and c2[0]["switches"] > 0
                )
                for i in range(1, SMP_CPUS):
                    if not (
                        c2[i]["online"] == 1
                        and c2[i]["stack"] == c1[i]["stack"] != 0
                        and c2[i]["switches"] == 0
                        and c2[i]["tss"] == 0x28
                        and c2[i]["ist1"] == c1[i]["ist1"]
                        and c2[i]["ist1_guard"] == "unmapped"
                    ):
                        sched_ok = False
                sched_detail = (
                    f"bsp stack=0x{c2[0]['stack']:x}, switches {c1[0]['switches']} -> {c2[0]['switches']}; "
                    + ", ".join(
                        f"cpu{i} stack=0x{c2[i]['stack']:x}, switches={c2[i]['switches']}"
                        for i in range(1, SMP_CPUS)
                    )
                )
            else:
                timer_ok, detail = False, "per-CPU counters missing"
                sched_ok, sched_detail = False, "per-CPU counters missing"
            check(names[2], timer_ok, detail)
            check(names[3], sched_ok, sched_detail)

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

            calib_ok = False
            calib_detail = "calibration data missing"
            if calibs and p1:
                cmap = {int(c["id"]): c for c in p1["cpus"]}
                if sorted(cmap) == list(range(SMP_CPUS)):
                    bsp_per_tick = cmap[0]["timer_per_tick"]
                    ap_rows = []
                    calib_ok = (
                        bsp_per_tick > 0
                        and cmap[0]["timer_calib_ok"] == 1
                        and cmap[0]["timer_calib_ticks"] >= 5
                        and cmap[0]["timer_calib_counts"] > 0
                    )
                    for i in expect_aps:
                        m = calibs.get(i)
                        c = cmap[i]
                        per_tick = int(m.group(2)) if m else 0
                        counts = int(m.group(3)) if m else 0
                        ticks = int(m.group(4)) if m else 0
                        bsp_marker = int(m.group(5)) if m else 0
                        ap_rows.append((i, per_tick, counts, ticks, bsp_marker))
                        if m is None or not (
                            ticks >= 10 and per_tick > 0 and counts > 0
                            and counts // ticks == per_tick
                            and bsp_marker == bsp_per_tick
                            and abs(per_tick - bsp_per_tick) <= max(1, bsp_per_tick // 10)
                            and c["timer_calib_ok"] == 1
                            and c["timer_per_tick"] == per_tick
                            and c["timer_calib_ticks"] == ticks
                            and c["timer_calib_counts"] == counts
                        ):
                            calib_ok = False
                    calib_detail = (
                        f"bsp_per_tick={bsp_per_tick} (ticks={cmap[0]['timer_calib_ticks']}); "
                        + ", ".join(
                            f"cpu{i}:per_tick={pt} counts={ct} ticks={tk} bsp={bp}"
                            for (i, pt, ct, tk, bp) in ap_rows
                        )
                    )
            check(names[5], calib_ok, calib_detail)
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
        "suite": "ap-irq",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} AP interrupt checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/apirq-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
