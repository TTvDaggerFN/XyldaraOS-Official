#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF boot test for the YeeYeeOS Linux 0.6.0 development ISO.

Checks the Linux foundation, the Wayland + Qt 6/QML desktop session, the
rendered shell screen (via QMP screendump), and the hardware firmware set.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def find_ovmf_dir() -> Path:
    candidates = []
    if os.environ.get("OVMF_DIR"):
        candidates.append(Path(os.environ["OVMF_DIR"]))
    candidates += [
        Path.home() / "toolchain/root/usr/share/OVMF",
        Path("/usr/share/OVMF"),
        Path("/usr/share/edk2-ovmf/x64"),
    ]
    for c in candidates:
        if (c / "OVMF_CODE_4M.fd").is_file() and (c / "OVMF_VARS_4M.fd").is_file():
            return c
    raise SystemExit("FAIL: OVMF_CODE_4M.fd / OVMF_VARS_4M.fd not found; set OVMF_DIR")


def read_ppm(src: Path) -> tuple[int, int, bytes]:
    data = src.read_bytes()
    if not data.startswith(b"P6"):
        raise ValueError("screendump is not a P6 PPM")
    idx = 2
    vals: list[int] = []
    while len(vals) < 3:
        while idx < len(data) and data[idx] in b" \t\r\n":
            idx += 1
        if data[idx:idx + 1] == b"#":
            while data[idx:idx + 1] not in b"\r\n":
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx] not in b" \t\r\n":
            idx += 1
        vals.append(int(data[start:idx]))
    width, height, maxval = vals
    idx += 1
    pixels = data[idx:]
    if maxval != 255 or len(pixels) < width * height * 3:
        raise ValueError("unsupported PPM")
    return width, height, pixels


def ppm_to_png(src: Path, dst: Path) -> None:
    width, height, pixels = read_ppm(src)
    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)
        raw += pixels[y * stride:(y + 1) * stride]

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + tag + payload +
                struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(bytes(raw), 6)) +
           chunk(b"IEND", b""))
    dst.write_bytes(png)


def ppm_stats(src: Path) -> dict[str, float | int]:
    width, height, pixels = read_ppm(src)
    total = width * height
    lit = 0
    accent = 0
    bright = 0
    step = 2
    samples = 0
    for y in range(0, height, step):
        row = y * width * 3
        for x in range(0, width, step):
            i = row + x * 3
            r, g, b = pixels[i], pixels[i + 1], pixels[i + 2]
            samples += 1
            if r + g + b > 60:
                lit += 1
            if r > 110 and g < 90 and b < 90 and r > g * 1.8:
                accent += 1
            if r > 170 and g > 170 and b > 170:
                bright += 1
    return {
        "width": width,
        "height": height,
        "lit_ratio": round(lit / max(samples, 1), 4),
        "accent_ratio": round(accent / max(samples, 1), 4),
        "bright_ratio": round(bright / max(samples, 1), 4),
    }


def run_test(args: argparse.Namespace) -> int:
    iso = Path(args.iso).resolve()
    if not iso.is_file():
        print(f"FAIL: ISO not found: {iso}")
        return 1
    qemu = shutil.which("qemu-system-x86_64")
    if not qemu:
        print("FAIL: qemu-system-x86_64 not found (source the toolchain env)")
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
    vars_path = artifacts / "OVMF_VARS.fd"
    shutil.copyfile(ovmf_dir / "OVMF_VARS_4M.fd", vars_path)

    checks: list[dict[str, object]] = []
    failures: list[str] = []
    t0 = time.monotonic()

    def check(name: str, ok: bool, detail: str = "") -> None:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})
        print(f"{'PASS' if ok else 'FAIL'}: {name}" + (f" ({detail})" if detail else ""))
        if not ok:
            failures.append(name)

    names = [
        "ISO boots under UEFI/OVMF to systemd and prints the YeeYeeOS Linux 0.6.0 release marker",
        "Serial autologin reaches a root shell and the YeeYeeOS welcome banner",
        "os-release identifies YeeYeeOS Linux 0.6.0 (Arch Linux base)",
        "Linux kernel and x86_64 userland are running from the live ISO",
        "Hostname, live-ISO kernel command line, and YeeYee identity tools are present",
        "Wayland compositor (cage) and the Qt 6/QML shell (yee-shell) run on tty1",
        "Qt 6/QML shell renders the graphical YeeYeeOS desktop over Wayland",
        "Linux firmware, CPU microcode, iwd and networkd are present for physical hardware",
        "Start overview opens and closes with the keyboard (F10) on the live desktop",
    ]

    def fail_rest(reason: str) -> None:
        done = {str(c["name"]) for c in checks}
        for name in names:
            if name not in done:
                check(name, False, reason)

    serial_buf = bytearray()
    lock = threading.Lock()
    qmp_path = artifacts / "qmp.sock"
    cmd = [
        qemu, "-machine", "q35", "-m", "1536", "-smp", "2", "-nic", "none",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-cdrom", str(iso), "-boot", "d",
        "-vga", "virtio",
        "-device", "virtio-tablet-pci", "-device", "virtio-keyboard-pci",
        "-display", "none",
        "-serial", "stdio", "-monitor", "none",
        "-qmp", f"unix:{qmp_path},server=on,wait=off",
        "-no-reboot",
    ]
    if os.environ.get("QEMU_DATADIR"):
        cmd += ["-L", os.environ["QEMU_DATADIR"]]
    if use_kvm:
        cmd += ["-accel", "kvm", "-cpu", "host"]
    else:
        cmd += ["-accel", "tcg", "-cpu", "qemu64"]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, bufsize=0)

    def reader() -> None:
        while True:
            chunk = proc.stdout.read(4096)
            if not chunk:
                break
            with lock:
                serial_buf.extend(chunk)

    thread = threading.Thread(target=reader, daemon=True)
    thread.start()

    def text() -> str:
        with lock:
            return serial_buf.decode("utf-8", "replace")

    def wait_for(pattern: str, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if pattern in text():
                return True
            if proc.poll() is not None:
                return pattern in text()
            time.sleep(0.1)
        return pattern in text()

    def send(line: str) -> None:
        proc.stdin.write(line.encode() + b"\r")
        proc.stdin.flush()

    def run_cmd(line: str, marker: str, timeout: float = 8.0) -> str:
        start = len(text())
        send(line)
        # Wait for the marker on its own output line, not in the echoed command.
        needle = "\n" + marker
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in text()[start:]:
                break
            time.sleep(0.1)
        time.sleep(0.15)
        return text()[start:]

    def qmp_command(command: dict[str, object]) -> bool:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(5.0)
            s.connect(str(qmp_path))
            s.recv(65536)
            s.sendall(b'{"execute":"qmp_capabilities"}\n')
            time.sleep(0.15)
            s.recv(65536)
            s.sendall(json.dumps(command).encode() + b"\n")
            time.sleep(0.35)
            s.recv(65536)
            s.close()
            return True
        except OSError:
            return False

    def qmp_screendump(filename: str) -> bool:
        return qmp_command({"execute": "screendump", "arguments": {"filename": filename}})

    def qmp_key(qcode: str) -> bool:
        return qmp_command({"execute": "send-key", "arguments": {"keys": [{"type": "qcode", "data": qcode}]}})

    try:
        boot_marker = "YEEYEEOS_LINUX_BOOT_OK version=0.6.0 arch=x86_64 init=systemd base=archlinux"
        booted = wait_for(boot_marker, 120.0)
        tx = text()
        check(names[0], booted and ("[  OK  ]" in tx or "systemd" in tx),
              "marker seen" if booted else "boot marker missing")

        banner = "YeeYeeOS Linux 0.6.0 - Developer Preview"
        shell_ready = wait_for(banner, 40.0)
        if shell_ready:
            out = run_cmd("echo YEE_SERIAL_SHELL_OK", "YEE_SERIAL_SHELL_OK")
            shell_ready = "YEE_SERIAL_SHELL_OK" in out
        check(names[1], shell_ready,
              "serial autologin shell + welcome banner" if shell_ready else "shell/banner missing")

        if shell_ready:
            osr = run_cmd("cat /etc/os-release; echo YEE_END", "YEE_END")
            osr_ok = (
                'NAME="YeeYeeOS Linux"' in osr
                and "ID=yeeyeeos" in osr and "ID_LIKE=arch" in osr
                and "VERSION_ID=0.6.0" in osr
                and 'PRETTY_NAME="YeeYeeOS Linux 0.6.0 Developer Preview"' in osr
            )
            check(names[2], osr_ok, "os-release matches YeeYeeOS Linux 0.6.0" if osr_ok else "os-release mismatch")

            kern = run_cmd("uname -sm; cat /proc/version; echo YEE_END", "YEE_END")
            kern_ok = bool(re.search(r"Linux x86_64", kern)) and "Linux version " in kern
            check(names[3], kern_ok, "uname Linux x86_64 + /proc/version" if kern_ok else "kernel evidence missing")

            ident = run_cmd("hostname; cat /proc/cmdline; command -v yee-welcome; command -v yee-release; command -v yee-session; echo YEE_END", "YEE_END")
            ident_ok = (
                "yee-live" in ident
                and "archisobasedir=yee" in ident
                and "console=ttyS0" in ident
                and "/usr/local/bin/yee-welcome" in ident
                and "/usr/local/bin/yee-release" in ident
                and "/usr/local/bin/yee-session" in ident
            )
            check(names[4], ident_ok, "hostname=yee-live, archisobasedir=yee, YeeYee tools present" if ident_ok else "identity mismatch")

            # Firmware, microcode, and network management for real hardware.
            fwcmd = (
                "for p in iwlwifi rtl brcm amdgpu radeon nouveau nvidia ath mt76; do "
                "n=$(ls /usr/lib/firmware 2>/dev/null | grep -c \"^$p\"); echo \"$p=$n\"; done; "
                "echo ---; for d in intel-ucode amd-ucode; do test -d /usr/lib/firmware/$d && echo \"$d=yes\" || echo \"$d=no\"; done; "
                "echo \"fw_mb=$(du -sm /usr/lib/firmware 2>/dev/null | cut -f1)\"; "
                "systemctl is-enabled iwd >/dev/null 2>&1 && echo iwd=enabled || echo iwd=disabled; "
                "systemctl is-enabled systemd-networkd >/dev/null 2>&1 && echo networkd=enabled || echo networkd=disabled; echo YEE_END"
            )
            fw = run_cmd(fwcmd, "YEE_END", timeout=20.0)
            vendor_counts = {m.group(1): int(m.group(2)) for m in re.finditer(r"^([a-z0-9]+)=(\d+)[ \t]*\r?$", fw, re.M)}
            fw_hits = sum(1 for count in vendor_counts.values() if count > 0)
            m_fw = re.search(r"fw_mb=(\d+)", fw)
            fw_mb = int(m_fw.group(1)) if m_fw else 0
            fw_ok = (
                fw_hits >= 7 and fw_mb >= 200
                and "intel-ucode=yes" in fw and "amd-ucode=yes" in fw
                and "iwd=enabled" in fw and "networkd=enabled" in fw
            )
            check(names[7], fw_ok,
                  f"firmware {fw_mb} MiB, {fw_hits}/9 vendor sets, ucode, iwd+networkd enabled" if fw_ok else f"firmware evidence incomplete ({vendor_counts}, mb={fw_mb})")

            # Wait for the graphical session started on tty1 (cage + yee-shell).
            procs = ""
            procs_ok = False
            poll_deadline = time.monotonic() + 90.0
            while time.monotonic() < poll_deadline:
                procs = run_cmd(
                    "pgrep -x cage >/dev/null && echo cage=yes || echo cage=no; "
                    "pgrep -x yee-shell >/dev/null && echo shell=yes || echo shell=no; "
                    "pid=$(pidof yee-shell | awk '{print $1}'); "
                    "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(WAYLAND_DISPLAY|XDG_SESSION_TYPE|QT_QPA_PLATFORM|QT_QUICK_BACKEND)='; fi; echo YEE_END",
                    "YEE_END", timeout=10.0)
                procs_ok = (
                    "cage=yes" in procs and "shell=yes" in procs
                    and "WAYLAND_DISPLAY=" in procs
                    and "XDG_SESSION_TYPE=wayland" in procs
                    and "QT_QPA_PLATFORM=wayland" in procs
                    and "QT_QUICK_BACKEND=software" in procs
                )
                if procs_ok:
                    break
                time.sleep(1.0)
            check(names[5], procs_ok,
                  "cage + yee-shell on Wayland (software Qt Quick)" if procs_ok else "desktop session evidence missing")

            # Rendered desktop screendump.
            time.sleep(2.0)
            ppm = artifacts / "yee-desktop.ppm"
            png = artifacts / "yee-desktop.png"
            shot_ok = qmp_screendump(str(ppm)) and ppm.is_file() and ppm.stat().st_size > 10000
            desktop_ok = False
            detail = "screendump failed"
            if shot_ok:
                try:
                    stats = ppm_stats(ppm)
                    ppm_to_png(ppm, png)
                    desktop_ok = (
                        stats["width"] >= 800 and stats["height"] >= 600
                        and stats["lit_ratio"] >= 0.08
                        and stats["accent_ratio"] >= 0.002
                        and stats["bright_ratio"] >= 0.003
                        and png.is_file() and png.stat().st_size > 5000
                    )
                    detail = (f"{stats['width']}x{stats['height']}, lit={stats['lit_ratio']:.2%}, "
                              f"accent={stats['accent_ratio']:.2%}, bright={stats['bright_ratio']:.2%}")
                except Exception as exc:  # noqa: BLE001
                    detail = f"screendump parse error: {exc}"
            check(names[6], desktop_ok, detail if desktop_ok else f"desktop screendump invalid ({detail})")

            # Keyboard interaction: F10 opens and closes the Start overview.
            panel_ppm = artifacts / "yee-start-panel.ppm"
            panel_png = artifacts / "yee-start-panel.png"
            closed_ppm = artifacts / "yee-start-closed.ppm"
            menu_ok = False
            menu_detail = "desktop not rendered"
            if desktop_ok:
                base_stats = ppm_stats(ppm)
                qmp_key("f10")
                time.sleep(1.0)
                open_shot = qmp_screendump(str(panel_ppm)) and panel_ppm.is_file()
                open_ok = open_shot
                if open_shot:
                    try:
                        open_stats = ppm_stats(panel_ppm)
                        ppm_to_png(panel_ppm, panel_png)
                        open_ok = (
                            open_stats["lit_ratio"] > base_stats["lit_ratio"] + 0.05
                            and panel_png.stat().st_size > 5000
                        )
                    except Exception:  # noqa: BLE001
                        open_ok = False
                qmp_key("f10")
                time.sleep(1.0)
                closed_shot = qmp_screendump(str(closed_ppm)) and closed_ppm.is_file()
                closed_ok = False
                if closed_shot:
                    try:
                        closed_stats = ppm_stats(closed_ppm)
                        closed_ok = abs(closed_stats["lit_ratio"] - base_stats["lit_ratio"]) < 0.03
                        menu_detail = (f"lit {base_stats['lit_ratio']:.2%} -> {open_stats['lit_ratio']:.2%} -> "
                                       f"{closed_stats['lit_ratio']:.2%}")
                    except Exception:  # noqa: BLE001
                        closed_ok = False
                menu_ok = open_ok and closed_ok
                if not open_shot or not closed_shot:
                    menu_detail = "screendump failed during keyboard test"
            check(names[8], menu_ok, menu_detail if menu_ok else f"Start panel did not open/close ({menu_detail})")
        else:
            for name in names[2:]:
                check(name, False, "serial shell not ready")
    except Exception as exc:  # noqa: BLE001
        fail_rest(f"exception: {exc}")
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:  # noqa: BLE001
            try:
                proc.kill()
            except Exception:  # noqa: BLE001
                pass
        thread.join(timeout=2)
        (artifacts / "serial.log").write_text(text(), encoding="utf-8", errors="replace")

    summary = {
        "iso": str(iso),
        "iso_sha256": hashlib.sha256(iso.read_bytes()).hexdigest(),
        "emulator": "qemu-system-x86_64",
        "firmware": str(ovmf_dir),
        "acceleration": "kvm" if use_kvm else "tcg",
        "suite": "linux-iso-boot",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} Linux ISO boot checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/iso-out/yeeyeeos-0.6.0-dev-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/iso-test-artifacts"))
    parser.add_argument("--keep", action="store_true")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
