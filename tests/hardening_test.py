#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF fault-injection tests for kernel W^X, stack guard pages, and canary."""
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


FAULT_CASES = [
    # name, shell command, marker case, expected vector, expected #PF error
    ("fault_stack", "fault stack", "stack_guard", "14", 0x2),
    ("fault_ist", "fault ist", "ist_guard", "14", 0x2),
    ("fault_kstack", "fault kstack", "kstack_guard", "14", 0x2),
    ("fault_text", "fault text", "text_write", "14", 0x3),
    ("fault_rodata", "fault rodata", "rodata_write", "14", 0x3),
    ("fault_nx", "fault nx", "nx_data", "14", 0x11),
]


def wait_boot_ready(q: QemuSession, timeout: float = 25.0) -> bool:
    if not q.wait_for("YEEYEEOS_HARDENING_SELFTEST result=PASS", timeout):
        return False
    if not q.wait_for("YEEYEEOS_BOOT_OK", 15.0):
        return False
    time.sleep(0.15)
    return True


def run_status_case(iso: Path, work: Path, qemu: str, ovmf_dir: Path, use_kvm: bool) -> list[tuple[str, bool, str]]:
    q = QemuSession(iso, work, qemu, ovmf_dir, use_kvm)
    checks: list[tuple[str, bool, str]] = []
    try:
        q.start()
        ok = wait_boot_ready(q)
        tx_boot = q.serial_text()
        checks.append((
            "Boot hardening self-test passes (W^X and stack guards)",
            ok
            and "YEEYEEOS_HARDENING_SELFTEST result=PASS" in tx_boot
            and "[KERNEL] Hardening self-test (W^X + stack guards): PASS" in tx_boot
            and "[KERNEL] Kernel W^X active: text=RX rodata=R-NX data=RW-NX; shell + IST stack guards unmapped" in tx_boot,
            "boot markers",
        ))
        if not ok:
            checks.append(("Hardening shell command reports W^X status", False, "boot failed"))
            checks.append(("Hardening shell command reports stack guard status", False, "boot failed"))
            return checks

        serial_pos = len(q.serial_text())
        q.send_text("hardening")
        done = q.wait_for("YEEYEEOS_HARDENING_DONE result=PASS", 6.0, start=serial_pos)
        tx = q.serial_text()[serial_pos:]
        checks.append((
            "Hardening shell command reports W^X status",
            done
            and "yee> hardening" in tx
            and "YEEYEEOS_HARDENING wx text=RX rodata=R-NX data=RW-NX nx=active" in tx,
            "text=RX rodata=R-NX data=RW-NX nx=active",
        ))
        checks.append((
            "Hardening shell command reports all stack guards unmapped",
            done
            and "YEEYEEOS_HARDENING stack_guards shell=unmapped ist=unmapped idle_kworker_user=unmapped" in tx,
            "shell, IST, idle, kworker, and user kernel-stack guards checked",
        ))
    except Exception as exc:  # noqa: BLE001
        checks.append(("Hardening status session completed", False, str(exc)))
    finally:
        q.stop()
    return checks


def run_fault_case(
    iso: Path,
    work: Path,
    qemu: str,
    ovmf_dir: Path,
    use_kvm: bool,
    name: str,
    command: str,
    marker_case: str,
    vector: str,
    expected_error: int | None,
) -> tuple[bool, str]:
    q = QemuSession(iso, work, qemu, ovmf_dir, use_kvm)
    try:
        q.start()
        if not wait_boot_ready(q):
            return False, "boot failed"
        serial_pos = len(q.serial_text())
        q.send_text(command)
        if vector == "14":
            panic_ok = q.wait_for("YEEYEEOS_KERNEL_PANIC vector=14 name=PAGE FAULT", 6.0, start=serial_pos)
            if panic_ok:
                q.wait_for("YEEYEEOS_KERNEL_PANIC_DETAIL CR2", 2.0, start=serial_pos)
            time.sleep(0.1)
            tx = q.serial_text()[serial_pos:]
            marker = re.search(
                rf"YEEYEEOS_FAULT_INJECT case={re.escape(marker_case)} addr=(0x[0-9a-fA-F]+)",
                tx,
            )
            panic = re.search(
                r"YEEYEEOS_KERNEL_PANIC vector=14 name=PAGE FAULT rip=0x[0-9a-fA-F]+ error=(0x[0-9a-fA-F]+)",
                tx,
            )
            detail = re.search(
                r"YEEYEEOS_KERNEL_PANIC_DETAIL CR2 (0x[0-9a-fA-F]+)\s+ERROR (0x[0-9a-fA-F]+)",
                tx,
            )
            survived = f"YEEYEEOS_FAULT_INJECT_RESULT case={marker_case}" in tx
            ok = (
                panic_ok
                and marker is not None
                and panic is not None
                and detail is not None
                and expected_error is not None
                and int(panic.group(1), 16) == expected_error
                and int(detail.group(2), 16) == expected_error
                and int(detail.group(1), 16) == int(marker.group(1), 16)
                and "YEEYEEOS_KERNEL_PANIC_DETAIL RIP 0x" in tx
                and not survived
                and f"yee> {command}" in tx
            )
            if ok:
                return True, f"CR2={marker.group(1)} error=0x{expected_error:x}, probe did not survive"
            return False, (
                f"marker={bool(marker)} panic={panic.group(0) if panic else None} "
                f"detail={detail.group(0) if detail else None} survived={survived}"
            )

        # Stack canary failure: software panic after __stack_chk_fail.
        panic_ok = q.wait_for(
            "YEEYEEOS_KERNEL_PANIC vector=software name=kernel stack canary corrupted",
            6.0,
            start=serial_pos,
        )
        if panic_ok:
            q.wait_for("YEEYEEOS_KERNEL_PANIC_DETAIL REASON:", 2.0, start=serial_pos)
        time.sleep(0.1)
        tx = q.serial_text()[serial_pos:]
        marker_ok = re.search(r"YEEYEEOS_FAULT_INJECT case=canary\b", tx) is not None
        guard_ok = "YEEYEEOS_STACK_GUARD_FAIL" in tx
        survived = "YEEYEEOS_FAULT_INJECT_RESULT case=canary" in tx
        ok = (
            panic_ok
            and marker_ok
            and guard_ok
            and not survived
            and "YEEYEEOS_KERNEL_PANIC_DETAIL REASON: kernel stack canary corrupted" in tx
            and f"yee> {command}" in tx
        )
        if ok:
            return True, "__stack_chk_fail panicked after local-buffer overflow"
        return False, f"marker={marker_ok} guard_fail={guard_ok} panic={panic_ok} survived={survived}"
    except Exception as exc:  # noqa: BLE001
        return False, str(exc)
    finally:
        q.stop()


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

    for name, ok, detail in run_status_case(iso, artifacts / "status", qemu, ovmf_dir, use_kvm):
        check(name, ok, detail)

    descriptions = {
        "fault_stack": "shell kernel-stack guard write faults",
        "fault_ist": "IST1 guard write faults",
        "fault_kstack": "allocated user kernel-stack guard write faults",
        "fault_text": "kernel text write is blocked (RX)",
        "fault_rodata": "kernel rodata write is blocked (R/NX)",
        "fault_nx": "kernel data execution is blocked (RW/NX)",
    }
    for name, command, marker_case, vector, expected_error in FAULT_CASES:
        ok, detail = run_fault_case(
            iso, artifacts / name, qemu, ovmf_dir, use_kvm,
            name, command, marker_case, vector, expected_error,
        )
        check(f"Fault injection: {descriptions[name]}", ok, detail)

    ok, detail = run_fault_case(
        iso, artifacts / "fault_canary", qemu, ovmf_dir, use_kvm,
        "fault_canary", "fault canary", "canary", "software", None,
    )
    check("Fault injection: stack canary overflow triggers __stack_chk_fail panic", ok, detail)

    summary = {
        "iso": str(iso),
        "iso_sha256": hashlib.sha256(iso.read_bytes()).hexdigest(),
        "emulator": "qemu-system-x86_64",
        "firmware": str(ovmf_dir),
        "acceleration": "kvm" if use_kvm else "tcg",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} hardening checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/hardening-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
