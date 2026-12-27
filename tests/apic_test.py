#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for ACPI MADT parsing, LAPIC timer, and IOAPIC keyboard routing."""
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

    acpi_name = "ACPI MADT parses enabled CPU, LAPIC, IOAPIC, and overrides"
    apic_name = "LAPIC timer and IOAPIC keyboard interrupt path is active"
    cmd_name = "IOAPIC keyboard drives shell command: apic"
    tick_name = "LAPIC timer advances system ticks at 100 Hz"
    status_name = "Shell status reports APIC mode and active interrupts"

    q = QemuSession(iso, artifacts, qemu, ovmf_dir, use_kvm)
    try:
        q.start()
        if not q.wait_for("YEEYEEOS_BOOT_OK", 25.0):
            tx = q.serial_text()
            check(acpi_name, False, "boot failed")
            check(apic_name, False, "boot failed")
            check(cmd_name, False, "boot failed")
            check(tick_name, False, "boot failed")
            check(status_name, False, "boot failed")
            artifacts_tail = "\n".join(tx.splitlines()[-12:])
            print(f"Serial tail:\n{artifacts_tail}")
        else:
            time.sleep(0.15)
            tx = q.serial_text()

            m = re.search(
                r"YEEYEEOS_ACPI madt=(0x[0-9a-f]+) root=(xsdt|rsdt)@(0x[0-9a-f]+) "
                r"cpus=(\d+) bsp_apic=(\d+) bsp_listed=([01]) local_apic=(0x[0-9a-f]+) "
                r"ioapics=(\d+) ioapic0=(0x[0-9a-f]+) overrides=(\d+)",
                tx,
            )
            if m:
                madt, root_kind, root_addr = int(m.group(1), 16), m.group(2), int(m.group(3), 16)
                cpus, bsp, listed = int(m.group(4)), int(m.group(5)), int(m.group(6))
                lapic, ioapics, ioapic0, overrides = (
                    int(m.group(7), 16), int(m.group(8)), int(m.group(9), 16), int(m.group(10))
                )
                acpi_ok = (
                    madt != 0 and root_addr != 0 and root_kind in ("xsdt", "rsdt")
                    and cpus >= 1 and listed == 1 and bsp < 256
                    and lapic != 0 and (lapic & 0xFFF) == 0
                    and ioapics >= 1 and ioapic0 != 0 and overrides >= 0
                )
                detail = (
                    f"madt=0x{madt:x}, {root_kind}@0x{root_addr:x}, cpus={cpus}, "
                    f"lapic=0x{lapic:x}, ioapics={ioapics}, overrides={overrides}"
                )
            else:
                acpi_ok, detail = False, "YEEYEEOS_ACPI marker missing"
            check(acpi_name, acpi_ok, detail)

            m = re.search(
                r"YEEYEEOS_INTERRUPTS mode=(\S+) timer=(\S+) hz=(\d+) vector=(\d+) "
                r"keyboard_gsi=(\d+) keyboard_vector=(\d+) lapic=(0x[0-9a-f]+) ioapic=(0x[0-9a-f]+)",
                tx,
            )
            if m:
                mode, timer, hz, vector = m.group(1), m.group(2), int(m.group(3)), int(m.group(4))
                gsi, kb_vector = int(m.group(5)), int(m.group(6))
                lapic, ioapic = int(m.group(7), 16), int(m.group(8), 16)
                apic_ok = (
                    mode == "apic" and timer == "lapic" and hz == 100 and vector == 32
                    and kb_vector == 33 and gsi >= 0 and lapic != 0 and ioapic != 0
                )
                detail = (
                    f"mode={mode}, timer={timer}, hz={hz}, keyboard GSI={gsi}/vector={kb_vector}, "
                    f"LAPIC=0x{lapic:x}, IOAPIC=0x{ioapic:x}"
                )
            else:
                apic_ok, detail = False, "YEEYEEOS_INTERRUPTS marker missing"
            check(apic_name, apic_ok, detail)

            pos = len(q.serial_text())
            q.send_text("apic")
            cmd_ok = q.wait_for("YEEYEEOS_APIC", 5.0, start=pos)
            out = q.serial_text()[pos:]
            m = re.search(
                r"YEEYEEOS_APIC mode=apic timer=lapic hz=100 vector=32 "
                r"keyboard_gsi=(\d+) keyboard_vector=33 lapic=(0x[0-9a-f]+) "
                r"lapic_id=(\d+) ioapic=(0x[0-9a-f]+) ioapic_id=(\d+) per_tick=(\d+)",
                out,
            )
            cmd_ok = bool(
                cmd_ok and "yee> apic" in out and "INTERRUPT CONTROLLER" in out
                and "ACPI MADT:" in out and "IOAPIC0:" in out
                and "mode: LAPIC timer + IOAPIC keyboard" in out and m
                and int(m.group(1)) >= 0 and int(m.group(2), 16) != 0
                and int(m.group(4), 16) != 0 and int(m.group(6)) > 0
            )
            detail = m.group(0) if m else "YEEYEEOS_APIC marker missing"
            check(cmd_name, cmd_ok, detail)

            def read_ticks() -> tuple[int, int] | None:
                p = len(q.serial_text())
                q.send_text("ticks")
                if not q.wait_for("yee> ticks", 5.0, start=p):
                    return None
                time.sleep(0.12)
                tm = re.search(r"ticks=(\d+) hz=(\d+) uptime=", q.serial_text()[p:])
                return (int(tm.group(1)), int(tm.group(2))) if tm else None

            t_a = read_ticks()
            t_b = read_ticks()
            if t_a and t_b:
                delta = t_b[0] - t_a[0]
                tick_ok = t_a[1] == 100 and t_b[1] == 100 and 20 <= delta <= 250
                detail = f"ticks {t_a[0]} -> {t_b[0]} (delta={delta}, hz={t_a[1]}/{t_b[1]})"
            else:
                tick_ok, detail = False, "ticks shell output missing"
            check(tick_name, tick_ok, detail)

            pos = len(q.serial_text())
            q.send_text("status")
            status_ok = q.wait_for("pmm_test=pass heap_test=pass interrupts=active", 5.0, start=pos)
            out = q.serial_text()[pos:]
            status_ok = bool(
                status_ok and "yee> status" in out and "interrupts: mode=apic timer=lapic" in out
            )
            check(status_name, status_ok, "interrupts: mode=apic timer=lapic")
    except Exception as exc:  # noqa: BLE001
        done = {str(c["name"]) for c in checks}
        for name in (acpi_name, apic_name, cmd_name, tick_name, status_name):
            if name not in done:
                check(name, False, f"exception: {exc}")
    finally:
        q.stop()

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
    print(f"\n{len(checks) - len(failures)}/{len(checks)} APIC checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/apic-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
