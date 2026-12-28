#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for synchronous cross-CPU call-function IPIs on -smp 4."""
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
CALL_BROADCASTS = 16
CALL_SINGLES = SMP_CPUS - 1
CALL_CALLBACKS = CALL_SINGLES * (CALL_BROADCASTS + 1)
CALL_SEQ_DELTA = CALL_BROADCASTS + CALL_SINGLES
CPU_LINE = re.compile(
    r"YEEYEEOS_PERCPU_CPU id=(\d+) apic=(\d+) online=([01]) "
    r"stack_top=(0x[0-9a-f]+) irqs=(\d+) switches=(\d+) timer_ticks=(\d+) "
    r"tss=0x([0-9a-f]+) ist1=(0x[0-9a-f]+) ist1_guard=(unmapped|mapped) "
    r"ipis=(\d+) tlb_seq=(\d+) resched_ipis=(\d+) resched_wakes=(\d+) "
    r"timer_per_tick=(\d+) timer_calib_ticks=(\d+) timer_calib_counts=(\d+) "
    r"timer_calib_ok=([01]) kernel_dispatches=(\d+) last_kernel_slot=(\d+) "
    r"call_ipis=(\d+) call_seq=(\d+)"
)
SCHED_LINE = re.compile(
    r"YEEYEEOS_SCHED cpu=(\d+) switches=(\d+) user_dispatches=(\d+) last_pid=(\d+) "
    r"resched_ipis=(\d+) resched_wakes=(\d+) kernel_dispatches=(\d+) last_kernel_slot=(\d+)"
)
CALLIPI_LINE = re.compile(
    r"YEEYEEOS_SMP_CALLIPI result=(PASS|FAIL) cpus=(\d+) aps=(\d+) "
    r"broadcasts=(\d+) singles=(\d+) callbacks=(\d+) seq_delta=(\d+) "
    r"bad=(\d+) rejected=(\d+)"
)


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
            "call_ipis": int(m.group(21)),
            "call_seq": int(m.group(22)),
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
        "Boot brings 4 CPUs online with zero call-IPI counters and clean legacy IPI state",
        "callipi passes broadcasts and single-target calls with exact callback, counter, and sequence results",
        "Each AP receives 17 call IPIs with exact call sequences and CPU0/legacy IPI counters unchanged",
        "After callipi, call and legacy IPI counters freeze while AP timers advance and shell stays responsive",
        "User demo still runs on APs after callipi and hardening/status stay healthy",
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
        if not q.wait_for(f"YEEYEEOS_SCHED cpu={SMP_CPUS - 1} ", 5.0, start=p):
            return None
        time.sleep(0.15)
        return parse_sched_lines(q.serial_text()[p:])

    def stable_cpu(topology: dict[int, dict[str, object]],
                   compare: dict[int, dict[str, object]]) -> bool:
        return all(
            topology[i]["tss"] == 0x28
            and topology[i]["ist1_guard"] == "unmapped"
            and topology[i]["stack"] == compare[i]["stack"]
            for i in range(SMP_CPUS)
        )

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
            base_map = {int(c["id"]): c for c in base_cpu["cpus"]} if base_cpu else {}
            base_ok = (
                boot_ok
                and base_cpu is not None
                and base_cpu["present"] == SMP_CPUS
                and base_cpu["online"] == SMP_CPUS
                and sorted(base_map) == list(range(SMP_CPUS))
                and all(base_map[i]["online"] == 1 for i in range(SMP_CPUS))
                and all(base_map[i]["call_ipis"] == 0 and base_map[i]["call_seq"] == 0
                        for i in range(SMP_CPUS))
                and len({base_map[i]["stack"] for i in range(SMP_CPUS)}) == SMP_CPUS
                and stable_cpu(base_map, base_map)
                and len({base_map[i]["tlb_seq"] for i in range(SMP_CPUS)}) == 1
                and all(base_map[i]["resched_ipis"] == 0 and base_map[i]["resched_wakes"] == 0
                        for i in range(SMP_CPUS))
                and all(base_map[i]["switches"] == 0 and base_map[i]["kernel_dispatches"] == 0
                        for i in range(1, SMP_CPUS))
            )
            check(
                names[0], base_ok,
                f"call_ipis={[base_map[i]['call_ipis'] for i in range(SMP_CPUS)] if base_map else 'missing'}, "
                f"call_seq={[base_map[i]['call_seq'] for i in range(SMP_CPUS)] if base_map else 'missing'}, "
                f"ipis={[base_map[i]['ipis'] for i in range(SMP_CPUS)] if base_map else 'missing'}",
            )

            cp = len(q.serial_text())
            q.send_text("callipi")
            ci_wait = q.wait_for("YEEYEEOS_SMP_CALLIPI result=", 15.0, start=cp)
            time.sleep(0.25)
            ci_tx = q.serial_text()[cp:]
            m = CALLIPI_LINE.search(ci_tx)
            ci = None
            if m:
                ci = {
                    "result": m.group(1),
                    "cpus": int(m.group(2)),
                    "aps": int(m.group(3)),
                    "broadcasts": int(m.group(4)),
                    "singles": int(m.group(5)),
                    "callbacks": int(m.group(6)),
                    "seq_delta": int(m.group(7)),
                    "bad": int(m.group(8)),
                    "rejected": int(m.group(9)),
                }
            ci_ok = (
                ci_wait
                and ci is not None
                and ci["result"] == "PASS"
                and "SMP CALLIPI: PASS" in ci_tx
                and "YEEYEEOS_KERNEL_PANIC" not in ci_tx
                and ci["cpus"] == SMP_CPUS
                and ci["aps"] == CALL_SINGLES
                and ci["broadcasts"] == CALL_BROADCASTS
                and ci["singles"] == CALL_SINGLES
                and ci["callbacks"] == CALL_CALLBACKS
                and ci["seq_delta"] == CALL_SEQ_DELTA
                and ci["bad"] == 0
                and ci["rejected"] == 4
            )
            check(
                names[1], ci_ok,
                f"result={ci['result'] if ci else 'missing'}, "
                f"aps={ci['aps'] if ci else 'missing'}, "
                f"broadcasts={ci['broadcasts'] if ci else 'missing'}, "
                f"singles={ci['singles'] if ci else 'missing'}, "
                f"callbacks={ci['callbacks'] if ci else 'missing'}, "
                f"seq_delta={ci['seq_delta'] if ci else 'missing'}, "
                f"bad={ci['bad'] if ci else 'missing'}, "
                f"rejected={ci['rejected'] if ci else 'missing'}",
            )

            time.sleep(0.1)
            post_cpu = read_percpu()
            post_map = {int(c["id"]): c for c in post_cpu["cpus"]} if post_cpu else {}
            post_ok = False
            post_detail = "post-callipi state missing"
            if base_map and post_cpu is not None and sorted(post_map) == list(range(SMP_CPUS)):
                ap_ipis = [post_map[i]["call_ipis"] - base_map[i]["call_ipis"]
                           for i in range(1, SMP_CPUS)]
                ap_seq = [post_map[i]["call_seq"] - base_map[i]["call_seq"]
                          for i in range(1, SMP_CPUS)]
                expected_ap_seq = [CALL_BROADCASTS + i for i in range(1, SMP_CPUS)]
                post_ok = (
                    ci_ok
                    and post_cpu["present"] == SMP_CPUS
                    and post_cpu["online"] == SMP_CPUS
                    and post_map[0]["call_ipis"] == base_map[0]["call_ipis"]
                    and post_map[0]["call_seq"] == base_map[0]["call_seq"]
                    and all(d == CALL_BROADCASTS + 1 for d in ap_ipis)
                    and ap_seq == expected_ap_seq
                    and sum(ap_ipis) == CALL_CALLBACKS
                    and stable_cpu(post_map, base_map)
                    and all(post_map[i]["ipis"] == base_map[i]["ipis"]
                            and post_map[i]["tlb_seq"] == base_map[i]["tlb_seq"]
                            and post_map[i]["resched_ipis"] == base_map[i]["resched_ipis"]
                            and post_map[i]["resched_wakes"] == base_map[i]["resched_wakes"]
                            for i in range(SMP_CPUS))
                )
                post_detail = (
                    f"ap_call_ipis={ap_ipis}, ap_call_seq_delta={ap_seq}, "
                    f"cpu0_call_ipis={post_map[0]['call_ipis']}, "
                    f"legacy_ipis={[post_map[i]['ipis'] for i in range(SMP_CPUS)]}, "
                    f"tlb_seq={[post_map[i]['tlb_seq'] for i in range(SMP_CPUS)]}"
                )
            check(names[2], post_ok, post_detail)

            time.sleep(0.55)
            later_cpu = read_percpu()
            later_map = {int(c["id"]): c for c in later_cpu["cpus"]} if later_cpu else {}
            idle_ok = False
            idle_detail = "later idle state missing"
            if post_map and later_map and sorted(later_map) == list(range(SMP_CPUS)):
                ap_ticks = [later_map[i]["timer_ticks"] - post_map[i]["timer_ticks"]
                            for i in range(1, SMP_CPUS)]
                idle_ok = (
                    all(t > 0 for t in ap_ticks)
                    and all(later_map[i]["call_ipis"] == post_map[i]["call_ipis"]
                            and later_map[i]["call_seq"] == post_map[i]["call_seq"]
                            and later_map[i]["ipis"] == post_map[i]["ipis"]
                            and later_map[i]["tlb_seq"] == post_map[i]["tlb_seq"]
                            and later_map[i]["resched_ipis"] == post_map[i]["resched_ipis"]
                            and later_map[i]["resched_wakes"] == post_map[i]["resched_wakes"]
                            for i in range(SMP_CPUS))
                    and all(later_map[i]["switches"] == post_map[i]["switches"]
                            and later_map[i]["kernel_dispatches"] == post_map[i]["kernel_dispatches"]
                            for i in range(1, SMP_CPUS))
                    and stable_cpu(later_map, base_map)
                )
                idle_detail = (
                    f"ap_timer_ticks +{ap_ticks}, "
                    f"ap_call_ipis frozen at {[later_map[i]['call_ipis'] for i in range(SMP_CPUS)]}, "
                    f"ap_call_seq frozen at {[later_map[i]['call_seq'] for i in range(SMP_CPUS)]}"
                )
            pos = len(q.serial_text())
            q.send_text("echo callipi alive")
            alive = q.wait_for("\ncallipi alive\n", 5.0, start=pos)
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
            after_map = {int(c["id"]): c for c in after_cpu["cpus"]} if after_cpu else {}
            after_sched = read_sched()
            after_sched_map = {r["cpu"]: r for r in after_sched} if after_sched else {}
            user_ok = False
            user_detail = "post-demo state missing"
            if (demo_done and later_map and after_map
                    and sorted(after_map) == list(range(SMP_CPUS))
                    and sorted(after_sched_map) == list(range(SMP_CPUS))):
                ap_user = [after_sched_map[i]["dispatches"] for i in range(1, SMP_CPUS)]
                user_ok = (
                    "YEEYEEOS_USER pid=5 read=ok line=hi" in tx_user
                    and "YEEYEEOS_KERNEL_PANIC" not in tx_user
                    and all(d >= 1 for d in ap_user)
                    and all(after_map[i]["call_ipis"] == later_map[i]["call_ipis"]
                            and after_map[i]["call_seq"] == later_map[i]["call_seq"]
                            for i in range(SMP_CPUS))
                    and stable_cpu(after_map, base_map)
                )
                user_detail = (
                    f"proc_done={demo_done}, ap_user_dispatches={ap_user}, "
                    f"ap_call_ipis={[after_map[i]['call_ipis'] for i in range(1, SMP_CPUS)]}"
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
        "suite": "callipi",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} call-IPI checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/callipi-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
