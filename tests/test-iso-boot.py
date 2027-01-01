#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
"""QEMU/OVMF boot test for the XYLDARA OS 0.7.0 development ISO.

Checks the Linux foundation, firmware, xyldara-hwd, xyldara-files, the XYLDARA OS
login manager (PAM login screen on tty1 via ext-session-lock), the labwc
Wayland desktop + Qt 6/QML shell, the Start launcher and its search box,
NetworkManager and the Xyldara Control network pane, Xyldara Control
(System with the computer-name, time zone, and language controls,
Hardware, Display with the top-bar
clock buttons and the output resolution and scale controls, Audio with
output/input volume, mute, the output-device
picker, the application mixer, and the hot-plug device watch, plus Refresh
and F5), Xyldara Files (rename with F2, copy, move, delete, multi-select,
the Replace prompt, Trash, Undo, and drag and drop with mouse and
keyboard), the labwc titlebar buttons, window move/resize/corner resize and
edge/corner snapping with the mouse, mouse wheel scrolling, a Wi-Fi scan and join against a simulated access
point (xyldara-wifi-sim), the hardware test kit command `xyldara-hw-report` (with
`--tone`) and the getty on tty2, the Super+L lock screen, and Restart and
Power off from the Power panel. Xyldara Store 0.1 covers signed repositories,
catalog listing, and install, update, and remove through the CLI and the
Store window. Xyldara Browser 0.1 covers a private Qt WebEngine (Chromium)
browser with tracker blocking, tested headlessly (`check`) and as a labwc window.
Xyldara Defender 0.1 covers a signed signature database, a signed integrity
baseline, signature scanning, quarantine, and an audit log, tested through the
CLI and as a labwc window. Xyldara Recovery 0.1 covers a systemd-boot recovery
entry, a tty1 text recovery console, and read-only recovery diagnostics,
tested through the CLI and a second boot into the recovery environment.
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
import urllib.parse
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
            if r > 110 and g < 90 and b < 90 and r > g * 1.6:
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


def ppm_diff_ratio(src_a: Path, src_b: Path) -> float:
    """Fraction of sampled pixels that changed visibly between two screendumps."""
    wa, ha, pa = read_ppm(src_a)
    wb, hb, pb = read_ppm(src_b)
    if (wa, ha) != (wb, hb):
        return 1.0
    changed = 0
    samples = 0
    step = 4
    for y in range(0, ha, step):
        row = y * wa * 3
        for x in range(0, wa, step):
            i = row + x * 3
            samples += 1
            if (abs(pa[i] - pb[i]) > 8 or abs(pa[i + 1] - pb[i + 1]) > 8
                    or abs(pa[i + 2] - pb[i + 2]) > 8):
                changed += 1
    return round(changed / max(samples, 1), 4)


ANSI_ESCAPE_RE = re.compile(
    r"\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)"   # OSC ... BEL or ST
    r"|\x1b\[[0-9;?]*[ -/]*[@-~]"           # CSI (colors, cursor movement)
    r"|\x1b[@-Z\\-_]"                       # other two-byte escapes
)


def strip_ansi(text: str) -> str:
    """Remove terminal escape sequences so log text can be matched as plain text."""
    return ANSI_ESCAPE_RE.sub("", text)


def extract_json(region: str) -> dict | list | None:
    start = region.find("{")
    end = region.rfind("}")
    if start < 0 or end <= start:
        return None
    try:
        return json.loads(region[start:end + 1])
    except json.JSONDecodeError:
        return None


def bright_pixels(src: Path, x0: int, y0: int, x1: int, y1: int) -> int:
    """Count light pixels (sum of R,G,B > 330) in an inclusive box."""
    width, height, pixels = read_ppm(src)
    total = 0
    for y in range(max(0, y0), min(height, y1 + 1)):
        for x in range(max(0, x0), min(width, x1 + 1)):
            i = (y * width + x) * 3
            if pixels[i] + pixels[i + 1] + pixels[i + 2] > 330:
                total += 1
    return total


def left_bright_x(src: Path, x0: int, y0: int, x1: int, y1: int) -> int:
    """Return the x of the leftmost light pixel (sum R,G,B > 330) in a box, or -1."""
    width, height, pixels = read_ppm(src)
    for x in range(max(0, x0), min(width, x1 + 1)):
        for y in range(max(0, y0), min(height, y1 + 1)):
            i = (y * width + x) * 3
            if pixels[i] + pixels[i + 1] + pixels[i + 2] > 330:
                return x
    return -1


def color_pixels(src: Path, x0: int, y0: int, x1: int, y1: int, kind: str) -> int:
    """Count accent text pixels (green success or red error) in an inclusive box."""
    width, height, pixels = read_ppm(src)
    total = 0
    for y in range(max(0, y0), min(height, y1 + 1)):
        for x in range(max(0, x0), min(width, x1 + 1)):
            i = (y * width + x) * 3
            r, g, b = pixels[i], pixels[i + 1], pixels[i + 2]
            if kind == "green" and g > 130 and g > r + 50 and g > b + 25:
                total += 1
            elif kind == "red" and r > 170 and r > g + 80 and r > b + 80:
                total += 1
            elif kind == "blue" and b > 170 and b > r + 60 and b > g + 30:
                total += 1
    return total


def changed_pixels(src_a: Path, src_b: Path, x0: int, y0: int, x1: int, y1: int) -> int:
    """Count pixels that differ visibly inside an inclusive box of two screendumps."""
    wa, ha, pa = read_ppm(src_a)
    wb, hb, pb = read_ppm(src_b)
    if (wa, ha) != (wb, hb):
        return -1
    total = 0
    for y in range(max(0, y0), min(ha, y1 + 1)):
        for x in range(max(0, x0), min(wa, x1 + 1)):
            i = (y * wa + x) * 3
            if (abs(pa[i] - pb[i]) > 8 or abs(pa[i + 1] - pb[i + 1]) > 8
                    or abs(pa[i + 2] - pb[i + 2]) > 8):
                total += 1
    return total


def window_frame(src: Path) -> tuple[int, int, int, int] | None:
    """Bounding box (x0, y0, x1, y1) of the focused labwc window, or None.

    The Xyldara theme draws a red 1 px border around the focused window. Its
    top and bottom borders are the only horizontal red runs of 300+ px on the
    1280x800 screen; the left and right borders are the vertical red runs
    between them. Maximized windows have no border (only a titlebar).
    """
    width, height, pixels = read_ppm(src)

    def is_red(x: int, y: int) -> bool:
        i = (y * width + x) * 3
        return pixels[i] > 180 and pixels[i + 1] < 80 and pixels[i + 2] < 80

    rows = []
    for y in range(height):
        run = best = 0
        for x in range(width):
            if is_red(x, y):
                run += 1
                if run > best:
                    best = run
            else:
                run = 0
        if best >= 300:
            rows.append(y)
    if len(rows) < 2:
        return None
    top, bottom = rows[0], rows[-1]
    min_col = (bottom - top) // 2
    cols = []
    for x in range(width):
        run = best = 0
        for y in range(top, bottom + 1):
            if is_red(x, y):
                run += 1
                if run > best:
                    best = run
            else:
                run = 0
        if best >= min_col:
            cols.append(x)
    if len(cols) < 2:
        return None
    return (cols[0], top, cols[-1], bottom)


def titlebar_button(frame: tuple[int, int, int, int], which: str) -> tuple[int, int]:
    """Center of the iconify, max, or close button in a Xyldara titlebar."""
    x0, y0, x1, y1 = frame
    offset = {"iconify": 75, "max": 45, "close": 15}[which]
    return x1 - offset, y0 + 13


def has_output_line(region: str, line: str) -> bool:
    return bool(re.search(r"^" + re.escape(line) + r"\r?$", region, re.M))


def run_recovery_boot(qemu: str, iso: Path, ovmf_dir: Path, use_kvm: bool,
                      vars_path: Path, artifacts: Path) -> tuple[bool, str]:
    """Boot the ISO into the XYLDARA OS Recovery entry and check the environment.

    The caller writes LoaderEntryOneShot=02-xyldara-recovery.conf into the OVMF
    variables before the first VM powers off. This second VM uses the same ISO
    and OVMF variables, so systemd-boot boots the recovery entry once. The
    check reads the serial root shell, the tty1 recovery console screendumps,
    and the clean power-off.
    """
    qmp_path = artifacts / "qmp-recovery.sock"
    try:
        qmp_path.unlink()
    except OSError:
        pass
    cmd = [
        qemu, "-machine", "q35", "-m", "1536", "-smp", "2",
        "-nic", "user,model=virtio-net-pci",
        "-audiodev", "none,id=snd0", "-device", "intel-hda",
        "-device", "hda-duplex,audiodev=snd0",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-cdrom", str(iso), "-boot", "d",
        "-vga", "virtio",
        "-device", "virtio-tablet-pci", "-device", "virtio-keyboard-pci",
        "-display", "none",
        "-serial", "stdio", "-monitor", "none",
        "-qmp", f"unix:{qmp_path},server=on,wait=off",
    ]
    if os.environ.get("QEMU_DATADIR"):
        cmd += ["-L", os.environ["QEMU_DATADIR"]]
    if use_kvm:
        cmd += ["-accel", "kvm", "-cpu", "host"]
    else:
        cmd += ["-accel", "tcg", "-cpu", "qemu64"]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, bufsize=0)
    serial_buf = bytearray()
    lock = threading.Lock()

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
            time.sleep(0.2)
        return pattern in text()

    def send(line: str) -> None:
        proc.stdin.write(line.encode() + b"\r")
        proc.stdin.flush()

    def run_cmd(line: str, marker: str, timeout: float = 15.0) -> str:
        start = len(text())
        send(line)
        needle = "\n" + marker
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in text()[start:]:
                break
            if proc.poll() is not None:
                break
            time.sleep(0.1)
        time.sleep(0.15)
        return text()[start:]

    def qmp(command: dict[str, object]) -> bool:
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

    def qmp_key(*qcodes: str) -> bool:
        keys = [{"type": "qcode", "data": q} for q in qcodes]
        return qmp({"execute": "send-key", "arguments": {"keys": keys}})

    def screendump(name: str) -> Path | None:
        p = artifacts / name
        if qmp({"execute": "screendump", "arguments": {"filename": str(p)}}) and p.is_file():
            return p
        return None

    ok = False
    detail = "recovery VM did not reach the serial shell"
    try:
        boot_marker = "XYLDARA_LINUX_BOOT_OK version=0.7.0 arch=x86_64 init=systemd base=archlinux"
        banner = "XYLDARA OS 0.7.0 - Developer Preview"
        booted = wait_for(boot_marker, 120.0)
        shell_ready = wait_for(banner, 45.0)
        shell_ok = False
        if shell_ready:
            for _ in range(3):
                out = run_cmd("echo XYLDARA_RECOVERY_SHELL_OK", "XYLDARA_RECOVERY_SHELL_OK", timeout=6.0)
                if "XYLDARA_RECOVERY_SHELL_OK" in out:
                    shell_ok = True
                    break
                time.sleep(1.0)
        cmdline_out = strip_ansi(run_cmd("echo; cat /proc/cmdline; echo REC_END", "REC_END", 10.0)) if shell_ok else ""
        cmdline_ok = "xyldara.recovery=1" in cmdline_out and "archisobasedir=xyldara" in cmdline_out
        entry_out = strip_ansi(run_cmd(
            "echo; bootctl status 2>/dev/null | grep -E 'Current Entry|Current Boot Loader' | head -3; "
            "test -f /run/archiso/bootmnt/loader/entries/02-xyldara-recovery.conf && echo recovery_entry=yes || echo recovery_entry=no; "
            "echo REC_ENTRY_END", "REC_ENTRY_END", 12.0)) if shell_ok else ""
        entry_ok = ("Current Entry: 02-xyldara-recovery.conf" in entry_out
                    and has_output_line(entry_out, "recovery_entry=yes"))
        info_out = strip_ansi(run_cmd("echo; xyldara-recovery info --json; echo; echo REC_INFO_END",
                                       "REC_INFO_END", 25.0)) if shell_ok else ""
        info = extract_json(info_out)
        info_ok = False
        if isinstance(info, dict) and isinstance(info.get("system"), dict):
            sys_i = info["system"]
            info_ok = (
                info.get("ok") is True
                and sys_i.get("mode") == "recovery"
                and sys_i.get("recovery") is True
                and "xyldara.recovery=1" in str(sys_i.get("cmdline", ""))
                and sys_i.get("hostname") == "xyldara-live"
            )
        diag_out = strip_ansi(run_cmd(
            "echo; xyldara-recovery diagnose --json; echo recovery_diag_rc=$?; echo; echo REC_DIAG_END",
            "REC_DIAG_END", 40.0)) if shell_ok else ""
        diag = extract_json(diag_out)
        diag_ok = False
        boot_mode_detail = ""
        if isinstance(diag, dict):
            rec_checks = {c.get("name"): c for c in diag.get("checks", []) if isinstance(c, dict)}
            boot_mode_detail = str(rec_checks.get("boot_mode", {}).get("detail", ""))
            diag_ok = (
                diag.get("ok") is True and diag.get("passed") == 10 and diag.get("failed") == 0
                and boot_mode_detail == "recovery"
                and has_output_line(diag_out, "recovery_diag_rc=0")
            )
            (artifacts / "xyldara-recovery-recovery-mode.json").write_text(json.dumps(diag, indent=2) + "\n")
        proc_out = strip_ansi(run_cmd(
            "echo; echo desktop_procs=$(pgrep -f '(^|/)(xyldara-login|labwc|xyldara-lockscreen|xyldara-shell)( |$)' | wc -l); "
            "echo console_procs=$(pgrep -f 'xyldara-recovery console$' | wc -l); "
            "echo REC_PROC_END", "REC_PROC_END", 10.0)) if shell_ok else ""
        procs_ok = (has_output_line(proc_out, "desktop_procs=0")
                    and has_output_line(proc_out, "console_procs=1"))
        journal_out = strip_ansi(run_cmd(
            "echo; echo console_ready=$(journalctl -b --no-pager 2>/dev/null | "
            "grep -c 'XYLDARA_RECOVERY_CONSOLE_READY mode=recovery version=0.1.0 checks=10'); "
            "echo getty_tty1=$(systemctl is-active getty@tty1.service); echo REC_JOURNAL_END",
            "REC_JOURNAL_END", 10.0)) if shell_ok else ""
        journal_ok = (re.search(r"^console_ready=[1-9]\d*\r?$", journal_out, re.M) is not None
                      and has_output_line(journal_out, "getty_tty1=active"))

        time.sleep(0.8)
        console_ppm = artifacts / "xyldara-recovery-console.ppm"
        console_png = artifacts / "xyldara-recovery-console.png"
        diag_shot_ppm = artifacts / "xyldara-recovery-diagnostics.ppm"
        diag_shot_png = artifacts / "xyldara-recovery-diagnostics.png"
        console_shot = screendump("xyldara-recovery-console.ppm") if shell_ok else None
        console_shot_ok = False
        console_diff = 0.0
        console_bright = 0
        if console_shot is not None and console_shot.is_file():
            ppm_to_png(console_shot, console_png)
            console_bright = bright_pixels(console_shot, 0, 0, 1279, 799)
            desktop_ppm = artifacts / "xyldara-desktop.ppm"
            if desktop_ppm.is_file():
                console_diff = ppm_diff_ratio(desktop_ppm, console_shot)
            console_shot_ok = (console_png.stat().st_size > 8000 and console_bright > 800
                               and console_diff > 0.30)
        console_input_ok = False
        diag_changed = -1
        if console_shot_ok:
            qmp_key("2")
            time.sleep(0.25)
            qmp_key("ret")
            time.sleep(1.6)
            diag_shot = screendump("xyldara-recovery-diagnostics.ppm")
            if diag_shot is not None and diag_shot.is_file():
                ppm_to_png(diag_shot, diag_shot_png)
                diag_changed = changed_pixels(console_shot, diag_shot, 0, 0, 1279, 799)
                console_input_ok = diag_shot_png.stat().st_size > 8000 and diag_changed > 500
        rec_offset = len(text())
        t_down = time.monotonic()
        if shell_ok:
            send("systemctl poweroff")
        deadline = time.monotonic() + 45.0
        while time.monotonic() < deadline and proc.poll() is None:
            time.sleep(0.2)
        shutdown_secs = time.monotonic() - t_down
        rc = proc.poll()
        shutdown_log = strip_ansi(text()[rec_offset:])
        poweroff_ok = rc == 0 and "reboot: Power down" in shutdown_log
        ok = (booted and shell_ok and cmdline_ok and entry_ok and info_ok and diag_ok
              and procs_ok and journal_ok and console_shot_ok and console_input_ok
              and poweroff_ok)
        detail = (
            f"second boot with systemd-boot one-shot 02-xyldara-recovery.conf: boot marker={booted}, "
            f"serial shell={shell_ok}, kernel cmdline xyldara.recovery=1={cmdline_ok}, "
            f"bootctl Current Entry 02-xyldara-recovery.conf={entry_ok}; "
            f"xyldara-recovery info mode=recovery={info_ok}; diagnose "
            f"{diag.get('passed') if isinstance(diag, dict) else 'n/a'}/10 "
            f"(boot_mode={boot_mode_detail!r}, rc 0)={diag_ok}; no desktop processes and 1 recovery console "
            f"process={procs_ok}; journal XYLDARA_RECOVERY_CONSOLE_READY={journal_ok}; tty1 recovery console "
            f"screendump (bright pixels {console_bright}, diff {console_diff:.1%} vs desktop)={console_shot_ok}; "
            f"choice '2' + Enter changed {diag_changed} pixels={console_input_ok}; serial poweroff exit "
            f"{rc} in {shutdown_secs:.1f} s={poweroff_ok}"
        )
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
        (artifacts / "serial-recovery.log").write_text(text(), encoding="utf-8", errors="replace")
    return ok, detail


def run_installed_boot(qemu: str, target_img: Path, ovmf_dir: Path, use_kvm: bool,
                       artifacts: Path, desktop_ppm: Path | None) -> tuple[bool, str]:
    """Boot the installed target disk alone (no ISO) and check the installed system.

    The installer wrote the disk in the live VM: GPT with a 512 MiB FAT32 ESP
    (XYLDARA_ESP) and an ext4 root (xyldara-root), systemd-boot, the kernel, a
    new initramfs, and /etc/xyldara/install.json. Fresh OVMF variables make the
    firmware boot /EFI/BOOT/BOOTX64.EFI from the disk. The check reads the
    serial root shell, the tty1 login screen screendump, and the power-off.
    """
    qmp_path = artifacts / "qmp-installed.sock"
    try:
        qmp_path.unlink()
    except OSError:
        pass
    vars_path = artifacts / "OVMF_VARS-installed.fd"
    shutil.copyfile(ovmf_dir / "OVMF_VARS_4M.fd", vars_path)
    cmd = [
        qemu, "-machine", "q35", "-m", "1536", "-smp", "2",
        "-nic", "user,model=virtio-net-pci",
        "-audiodev", "none,id=snd0", "-device", "intel-hda",
        "-device", "hda-duplex,audiodev=snd0",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-drive", f"file={target_img},if=virtio,format=raw,index=0,media=disk",
        "-boot", "c",
        "-vga", "virtio",
        "-device", "virtio-tablet-pci", "-device", "virtio-keyboard-pci",
        "-display", "none",
        "-serial", "stdio", "-monitor", "none",
        "-qmp", f"unix:{qmp_path},server=on,wait=off",
    ]
    if os.environ.get("QEMU_DATADIR"):
        cmd += ["-L", os.environ["QEMU_DATADIR"]]
    if use_kvm:
        cmd += ["-accel", "kvm", "-cpu", "host"]
    else:
        cmd += ["-accel", "tcg", "-cpu", "qemu64"]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, bufsize=0)
    serial_buf = bytearray()
    lock = threading.Lock()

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
            time.sleep(0.2)
        return pattern in text()

    def send(line: str) -> None:
        proc.stdin.write(line.encode() + b"\r")
        proc.stdin.flush()

    def run_cmd(line: str, marker: str, timeout: float = 15.0) -> str:
        start = len(text())
        send(line)
        needle = "\n" + marker
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in strip_ansi(text()[start:]):
                break
            if proc.poll() is not None:
                break
            time.sleep(0.1)
        time.sleep(0.15)
        return text()[start:]

    def qmp(command: dict[str, object]) -> bool:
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

    def sysval(region: str, key: str) -> str:
        m = re.search(r"^" + re.escape(key) + r"=(.*?)\r?$", region, re.M)
        return m.group(1).strip() if m else ""

    ok = False
    detail = "installed disk VM did not reach the serial shell"
    try:
        boot_marker = "XYLDARA_LINUX_BOOT_OK version=0.7.0 arch=x86_64 init=systemd base=archlinux"
        banner = "XYLDARA OS 0.7.0 - Developer Preview"
        booted = wait_for(boot_marker, 150.0)
        banner_ok = wait_for(banner, 60.0)
        shell_ok = False
        if banner_ok:
            for _ in range(4):
                out = run_cmd("echo XYLDARA_INSTALLED_SHELL_OK", "XYLDARA_INSTALLED_SHELL_OK", timeout=6.0)
                if "XYLDARA_INSTALLED_SHELL_OK" in strip_ansi(out):
                    shell_ok = True
                    break
                time.sleep(1.0)
        sys_region = strip_ansi(run_cmd(
            "echo; cat /proc/cmdline; "
            "echo sys_root=$(findmnt -n -o SOURCE /); echo sys_root_fs=$(findmnt -n -o FSTYPE /); "
            "echo sys_esp_fs=$(findmnt -n -o FSTYPE /efi); echo sys_hostname=$(cat /etc/hostname); "
            "echo sys_machine_id_chars=$(tr -d '\\n' < /etc/machine-id | wc -c); "
            "echo sys_archiso_dir=$(test -d /run/archiso && echo yes || echo no); "
            "echo sys_root_uuid=$(blkid -s UUID -o value /dev/vda2); "
            "echo sys_vda_parts=$(ls /sys/class/block | grep -c '^vda[0-9]'); "
            "echo sys_shadow_root=$(passwd -S root | awk '{print $2}'); "
            "echo sys_shadow_user=$(passwd -S alice | awk '{print $2}'); "
            "echo sys_user_uid=$(id -u alice); "
            "echo sys_user_groups=$(id -nG alice); "
            "echo sys_home=$(stat -c '%u %a' /home/alice); "
            "echo sys_preview_user=$(id xyldara >/dev/null 2>&1 && echo yes || echo no); "
            "echo sys_preview_home=$(test -e /home/xyldara && echo yes || echo no); "
            "echo sys_sudoers=$(grep -c '^%wheel ALL=(ALL:ALL) ALL' /etc/sudoers.d/10-xyldara-wheel 2>/dev/null); "
            "echo sys_sudo_ok=$(printf 'alicepass9\\n' | runuser -l alice -c \"sudo -S -k -p '' id -un\" 2>/dev/null | tail -n 1); "
            "echo sys_sudo_bad_rc=$(printf 'xyldarauser\\n' | runuser -l alice -c \"sudo -S -k -p '' true\" >/dev/null 2>&1; echo $?); "
            "echo INST_SYS_END", "INST_SYS_END", 25.0)) if shell_ok else ""
        cmdline = ""
        for line in sys_region.splitlines():
            if "root=UUID=" in line and "BOOT_IMAGE" not in line and "echo " not in line and "=" in line:
                cmdline = line.strip()
                break
        cmdline_ok = (
            "root=UUID=" in cmdline and "archisobasedir" not in cmdline
            and "xyldara.recovery=1" not in cmdline
            and sysval(sys_region, "sys_root") == "/dev/vda2"
            and sysval(sys_region, "sys_root_fs") == "ext4"
            and sysval(sys_region, "sys_esp_fs") == "vfat"
            and sysval(sys_region, "sys_hostname") == "xyldara"
            and sysval(sys_region, "sys_machine_id_chars") == "32"
            and sysval(sys_region, "sys_archiso_dir") == "no"
            and re.fullmatch(r"[0-9a-f-]{36}", sysval(sys_region, "sys_root_uuid")) is not None
            and sysval(sys_region, "sys_vda_parts") == "2"
        )
        user_groups = set(sysval(sys_region, "sys_user_groups").split())
        user_ok = (
            sysval(sys_region, "sys_shadow_root") == "L"
            and sysval(sys_region, "sys_shadow_user") == "P"
            and sysval(sys_region, "sys_user_uid") == "1000"
            and {"wheel", "seat", "audio", "video", "input", "render"}.issubset(user_groups)
            and sysval(sys_region, "sys_home") == "1000 700"
            and sysval(sys_region, "sys_preview_user") == "no"
            and sysval(sys_region, "sys_preview_home") == "no"
            and sysval(sys_region, "sys_sudoers") == "1"
            and sysval(sys_region, "sys_sudo_ok") == "root"
            and sysval(sys_region, "sys_sudo_bad_rc") not in ("", "0")
        )
        manifest_region = strip_ansi(run_cmd(
            "echo; cat /etc/xyldara/install.json; echo; echo INST_MANIFEST_END",
            "INST_MANIFEST_END", 15.0)) if shell_ok else ""
        manifest = extract_json(manifest_region)
        manifest_ok = False
        if isinstance(manifest, dict):
            manifest_ok = (
                manifest.get("installer_version") == "0.1.0"
                and manifest.get("disk") == "/dev/vda"
                and manifest.get("hostname") == "xyldara"
                and manifest.get("bootloader") == "systemd-boot"
                and manifest.get("root_filesystem") == "ext4"
                and manifest.get("esp_filesystem") == "vfat"
                and manifest.get("root_uuid") == sysval(sys_region, "sys_root_uuid")
                and bool(manifest.get("kernel"))
                and bool(manifest.get("installed_at"))
                and manifest.get("user") == "alice"
                and manifest.get("user_uid") == 1000
                and manifest.get("user_admin_group") == "wheel"
                and manifest.get("root_locked") is True
                and manifest.get("preview_credentials") is False
            )
        security_region = strip_ansi(run_cmd(
            "echo; xyldara-security report --json; echo inst_security_rc=$?; echo INST_SECURITY_END",
            "INST_SECURITY_END", 60.0)) if shell_ok else ""
        installed_security = extract_json(security_region)
        installed_security_ok = False
        if isinstance(installed_security, dict):
            inse = installed_security.get("checks") if isinstance(installed_security.get("checks"), list) else []
            inse_checks = {c.get("name"): c for c in inse if isinstance(c, dict)}
            installed_security_ok = (
                installed_security.get("ok") is True
                and installed_security.get("passed") == 14
                and installed_security.get("failed") == 0
                and has_output_line(security_region, "inst_security_rc=0")
                and len(inse_checks) == 14
                and all(c.get("ok") is True for c in inse_checks.values())
                and inse_checks["root_password"].get("label") == "Root account is locked"
                and inse_checks["root_password"].get("detail") == "locked (user alice)"
                and inse_checks["xyldara_groups"].get("label") == "alice is in the wheel admin group"
                and inse_checks["xyldara_groups"].get("detail") == "alice in wheel"
                and inse_checks["home_permissions"].get("label") == "/home/alice is private"
                and inse_checks["home_permissions"].get("detail") == "mode 700, alice"
            )
        if isinstance(installed_security, dict):
            (artifacts / "xyldara-security-installed-report.json").write_text(
                json.dumps(installed_security, indent=2) + "\n")
        svc_region = strip_ansi(run_cmd(
            "echo; echo svc_login_ready=$(journalctl -b -o cat | grep -c 'XYLDARA_LOGIN_READY'); "
            "echo svc_boot_marker=$(journalctl -b -o cat | grep -c 'XYLDARA_LINUX_BOOT_OK'); "
            "echo svc_getty=$(systemctl is-active getty@tty1); echo svc_hwd=$(systemctl is-active xyldara-hwd); "
            "echo svc_nm=$(systemctl is-active NetworkManager); "
            "echo svc_resolved=$(systemctl is-active systemd-resolved); "
            "echo svc_seatd=$(systemctl is-active seatd); "
            "echo svc_security_timer=$(systemctl is-active xyldara-security-audit.timer); "
            "echo svc_failed=$(systemctl --failed --no-legend | wc -l); "
            "echo svc_login_procs=$(pgrep -fc 'xyldara-login|xyldara-lockscreen'); "
            "echo svc_login_image=$(journalctl -b -o cat | grep 'XYLDARA_LOGIN_READY version=0.7.0' | tail -n 1 | sed -n 's/.* image=//p'); "
            "echo svc_login_accounts=$(journalctl -b -o cat | grep 'XYLDARA_LOGIN_READY version=0.7.0' | tail -n 1 | sed -n 's/.* accounts=\\([^ ]*\\) image=.*/\\1/p'); "
            "echo INST_SVC_END", "INST_SVC_END", 25.0)) if shell_ok else ""
        services_ok = (
            int(sysval(svc_region, "svc_login_ready") or "0") >= 1
            and sysval(svc_region, "svc_boot_marker") == "1"
            and sysval(svc_region, "svc_getty") == "active"
            and sysval(svc_region, "svc_hwd") == "active"
            and sysval(svc_region, "svc_nm") == "active"
            and sysval(svc_region, "svc_resolved") == "active"
            and sysval(svc_region, "svc_seatd") == "active"
            and sysval(svc_region, "svc_security_timer") == "active"
            and sysval(svc_region, "svc_failed") == "0"
            and int(sysval(svc_region, "svc_login_procs") or "0") >= 1
        )
        login_image = sysval(svc_region, "svc_login_image")
        login_accounts = sysval(svc_region, "svc_login_accounts")
        login_label_ok = login_image == "installed" and login_accounts == "alice"
        shot = None
        shot_png = artifacts / "xyldara-installed-tty1.png"
        shot_ppm = artifacts / "xyldara-installed-tty1.ppm"
        if shell_ok and qmp({"execute": "screendump", "arguments": {"filename": str(shot_ppm)}}):
            if shot_ppm.is_file():
                ppm_to_png(shot_ppm, shot_png)
                shot = shot_ppm
        shot_bright = 0
        shot_diff = 0.0
        shot_ok = False
        if shot is not None:
            shot_bright = bright_pixels(shot, 0, 0, 1279, 799)
            if desktop_ppm is not None and desktop_ppm.is_file():
                shot_diff = ppm_diff_ratio(desktop_ppm, shot)
            shot_ok = shot_png.stat().st_size > 8000 and shot_bright >= 500 and shot_diff >= 0.05
        po_offset = len(text())
        t_down = time.monotonic()
        if shell_ok:
            send("systemctl poweroff")
        deadline = time.monotonic() + 60.0
        while time.monotonic() < deadline and proc.poll() is None:
            time.sleep(0.2)
        shutdown_secs = time.monotonic() - t_down
        rc = proc.poll()
        shutdown_log = strip_ansi(text()[po_offset:])
        poweroff_ok = rc == 0 and ("reboot: Power down" in shutdown_log
                                   or "System is powering down" in shutdown_log)
        ok = (booted and banner_ok and shell_ok and cmdline_ok and manifest_ok
              and user_ok and installed_security_ok and services_ok and login_label_ok and shot_ok and poweroff_ok)
        detail = (
            f"installed disk boot (no ISO, fresh OVMF variables, systemd-boot from the ESP): "
            f"boot marker={booted}, banner={banner_ok}, serial shell={shell_ok}, "
            f"cmdline root=UUID (no archisobasedir, no recovery) + /dev/vda2 ext4 + /efi vfat + "
            f"hostname xyldara + new machine-id + no /run/archiso={cmdline_ok} "
            f"(cmdline {cmdline!r}); install.json={manifest_ok}; "
            f"account alice password set, uid 1000, groups {sorted(user_groups)}, home 1000 700, "
            f"root locked, preview account xyldara + /home/xyldara removed, wheel sudoers, sudo with the new "
            f"password works and preview password xyldarauser rejected={user_ok}; "
            f"installed security audit 14/14 passed with locked root, alice in wheel, /home/alice mode 700={installed_security_ok}; "
            f"login ready={sysval(svc_region, 'svc_login_ready')}, login procs={sysval(svc_region, 'svc_login_procs')}, "
            f"services getty/hwd/NetworkManager/resolved/seatd/security timer active, failed units={sysval(svc_region, 'svc_failed')}={services_ok}; "
            f"login screen image label={login_image!r}, picker accounts={login_accounts!r} "
            f"(installed, not live; preview accounts gone)={login_label_ok}; "
            f"tty1 login screen bright pixels {shot_bright}, diff {shot_diff:.1%} vs live desktop={shot_ok}; "
            f"serial poweroff exit {rc} in {shutdown_secs:.1f} s={poweroff_ok}"
        )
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
        (artifacts / "serial-installed.log").write_text(text(), encoding="utf-8", errors="replace")
    return ok, detail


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
        "ISO boots under UEFI/OVMF to systemd and prints the XYLDARA OS 0.7.0 release marker",
        "Serial autologin reaches a root shell and the XYLDARA OS welcome banner",
        "os-release identifies XYLDARA OS 0.7.0 (Arch Linux base)",
        "Linux kernel and x86_64 userland are running from the live ISO",
        "Hostname, live-ISO kernel command line, and XYLDARA OS tools are installed",
        "Firmware, microcode, NetworkManager, resolved, labwc, layer-shell-qt, PipeWire and login tools are in the image",
        "xyldara-hwd reports CPU, memory, GPU, network, storage, audio and firmware data",
        "xyldara-files lists folders from the live image",
        "The XYLDARA OS login manager shows the login screen on tty1 (labwc + ext-session-lock, session picker with root and xyldara)",
        "The login screen ignores typing until the password field is clicked, then rejects a wrong password",
        "The login screen session picker selects xyldara: PAM rejects root's password for xyldara and accepts xyldara's password, starting the session as xyldara",
        "The xyldara desktop runs as xyldara (labwc, xyldara-shell, PipeWire, runtime dir)",
        "Per-user Settings run as xyldara: clock format, keyboard layout, and proxy stay in /home/xyldara, the xyldara shell follows the xyldara clock, and system-wide changes need root",
        "A second xyldara sign-in applies the per-user keyboard layout, proxy, and clock; ending the xyldara session returns to the login screen",
        "The session picker signs in as root after the xyldara sessions and starts the root desktop session",
        "labwc and the layer-shell xyldara-shell run on tty1 with Wayland + software Qt Quick",
        "PipeWire and WirePlumber audio services are running",
        "NetworkManager manages the wired device with DHCP (xyldara-control --network-json)",
        "Network disconnect/reconnect and Wi-Fi radio actions work through NetworkManager",
        "The XYLDARA OS desktop renders over labwc (1280x800 screendump)",
        "Start launcher opens with F10 (labwc keybind -> xyldara-shell)",
        "Enter in the Start launcher opens Xyldara Control as a labwc window",
        "Xyldara Control switches to the Network pane (NetworkManager devices list)",
        "Mouse clicks on the Disconnect and Connect buttons in Xyldara Control work",
        "The mouse Wi-Fi button in Xyldara Control turns the Wi-Fi radio off and on",
        "Alt+F4 closes the Settings window and returns to the desktop",
        "The Start launcher search box filters the app rows and Enter opens the matching app",
        "Super+E launches Xyldara Files and its window renders",
        "Super+L locks the session with the XYLDARA OS lock screen (ext-session-lock)",
        "The lock screen ignores typing until the password field is clicked; wrong stays locked, right unlocks",
        "The Power panel opens by mouse click and its Lock button locks the session",
        "Mouse click on the dock Start button opens the Start launcher and its Settings row opens Xyldara Control",
        "Mouse click on the dock Settings button opens Xyldara Control",
        "Mouse clicks on the titlebar buttons maximize, restore, and minimize the Settings window",
        "Mouse drag on the Settings titlebar moves the window, and a drag on its right edge resizes it",
        "Mouse click on the Settings titlebar close button closes the window and returns to the desktop",
        "Mouse drags snap the Settings window to the left/right edges and corners, and corner drags resize it",
        "Mouse click on the dock Files button opens Xyldara Files",
        "F2 in Xyldara Files renames a file with the keyboard",
        "Copy button in Xyldara Files copies a file and a folder with the mouse",
        "Move button in Xyldara Files moves a file with a typed path and Enter",
        "Delete key in Xyldara Files deletes a file after a mouse click on Delete",
        "Trash in Xyldara Files moves a file to the Trash and Undo restores it",
        "Multi-select copy in Xyldara Files replaces an existing file after the Replace prompt, and Undo restores it",
        "Drag and drop in Xyldara Files moves a file row onto a folder row",
        "Rubber-band selection in Xyldara Files selects the rows under the band, and Trash + Ctrl+Z work on both",
        "Drag and drop onto a folder row with a name conflict in Xyldara Files opens the Replace prompt, and Ctrl+Z restores both files",
        "Delete in Xyldara Files moves the file to the session undo area; Undo restores it and closing Files removes the area",
        "New folder button in Xyldara Files creates a folder with a typed name, and Undo removes it",
        "Search box in Xyldara Files finds a file in a subfolder and opens its folder with the file selected",
        "Mouse click on the Scan button in Xyldara Control lists the simulated Wi-Fi network (xyldara-wifi-sim)",
        "Mouse clicks and typing in the Wi-Fi join form reject a wrong password and join the simulated network",
        "Mouse clicks on the Audio pane Volume down and Volume up buttons lower and raise the output volume (wpctl)",
        "Mouse click on the Audio pane Mute button mutes and unmutes the output (wpctl)",
        "Mouse click on an output device row in the Audio pane changes the default output sink (WirePlumber, hot-plug list)",
        "Mouse clicks on the Audio pane input Volume down, Volume up, and Mute buttons change the default input (wpctl)",
        "A playback stream appears in the Audio pane Applications list and its mouse buttons change stream volume and mute (wpctl)",
        "Mouse click on the Settings sidebar System row opens the System pane",
        "Computer name field and Apply button in the System pane change the hostname",
        "Time zone and language buttons in the System pane change the system time zone and locale",
        "Keyboard layout buttons in the System pane change the console keymap and the next-session desktop layout",
        "Network proxy field and Apply/Clear buttons in the System pane set and clear the system proxy",
        "Mouse click on the Settings sidebar Hardware row opens the Hardware pane",
        "Mouse click on the Settings sidebar Display row opens the Display pane",
        "Top bar clock buttons in the Display pane change the shell clock live",
        "Display pane resolution and scale buttons change the labwc output (wlr-randr) and restore it",
        "Mouse click on the Settings Refresh button re-reads the output volume (wpctl) and updates the timestamp",
        "F5 in the Settings window re-reads the output volume (wpctl) and shows the same pane as the Refresh button",
        "xyldara-hw-report collects xyldara-hwd, network, audio, and rendering facts into a report bundle (tty2 console enabled)",
        "Mouse click on the Restart button in the Power panel reboots the VM back to the desktop",
        "Mouse click on the Power off button in the Power panel shuts the VM down cleanly",
        "Xyldara Runtime (XYR) verifies signed .xyldara packages, rejects tampered payloads and manifests, and requires --allow-unsigned for unsigned packages",
        "XYR sandbox with no permissions isolates /etc, host home, /usr and /app writes, processes, and network (bubblewrap)",
        "XYR permissions grant the network namespace and a persistent per-app storage directory",
        "XYR runs the signed Qt Quick sample package in the sandbox as a labwc window (Wayland)",
        "XYR runs as the non-root xyldara user: the no-permission probe is isolated and the network/storage probe uses /home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open owned by xyldara (bubblewrap user namespaces)",
        "XYR runs the signed Qt Quick sample package from the xyldara desktop session as a xyldara-owned labwc window (Wayland socket /run/user/1000, no root)",
        "XYR pack and keygen author .xyldara packages (signed and unsigned), reject unsafe source trees, and verify signed packages with a trusted key, as root and as xyldara",
        "Xyldara Store installs, updates, and removes signed packages from signed repositories (CLI): signer trust, tamper rejection, and root-only changes",
        "Xyldara Store window lists the signed catalog and installs, refreshes, and removes the no-permission probe package with mouse clicks",
        "Xyldara Browser check loads pages with the Qt WebEngine (Chromium) engine, runs JavaScript, and blocks tracker domains (headless engine)",
        "Xyldara Browser window shows the private start page, blocks a tracker request, navigates with the address bar and Back/Forward/Home buttons, opens the privacy dashboard, clears data, and returns to the desktop",
        "Xyldara Defender scans files with a signed signature database, verifies the signed integrity baseline, quarantines, restores, and deletes files, and keeps an audit log (CLI)",
        "Xyldara Defender window scans a folder, quarantines and restores a detected file, runs the integrity check, and returns to the desktop",
        "Xyldara AI OS integration answers OS facts, time, arithmetic, text counts, and capability limits offline with read-only tools and stays local-only (CLI)",
        "Xyldara AI window shows read-only OS facts, answers quick prompts offline, says that no local model is installed for free-form input, and returns to the desktop",
        "Xyldara Performance measures boot time, system load, and local benchmarks within sanity thresholds (CLI)",
        "Xyldara Performance window shows boot and system facts, runs the benchmarks with a mouse click, and returns to the desktop",
        "Xyldara Security audits accounts, file permissions, kernel settings, listeners, trusted keys, and remote login offline (CLI)",
        "Xyldara Security window shows system facts and check rows, runs the audit with a mouse click, and returns to the desktop",
        "Xyldara Recovery checks boot mode, live root, components, trusted keys, Defender baseline integrity, and enabled services offline (CLI)",
        "Xyldara Recovery boots the ISO into the recovery environment (systemd-boot one-shot entry, tty1 recovery console) without the desktop",
        "Xyldara Security scheduled audit timer runs the audit and audit history records the runs (CLI)",
        "Xyldara Performance benchmark history records window and CLI runs, lists newest first, skips with --no-save, refuses non-root writes, clears, and rejects bad usage (CLI)",
        "Xyldara Installer lists the blank target disk, plans the GPT layout (512 MiB ESP, ext4 root, systemd-boot), and refuses unsafe, invalid-credential, and non-root install requests (CLI)",
        "Xyldara Installer window installs XYLDARA OS to the blank disk after the Cancel and Erase and install confirmation clicks, creates the user account from the typed name and password, writes the install manifest, and returns to the desktop",
        "The installed XYLDARA OS boots from the target disk without the live image (ext4 root, systemd-boot), signs in with the created user (root locked, preview account gone), runs the login screen and services, passes the Xyldara Security audit 14/14 with the installed account policy, and powers off cleanly (installed boot)",
    ]

    def fail_rest(reason: str) -> None:
        done = {str(c["name"]) for c in checks}
        for name in names:
            if name not in done:
                check(name, False, reason)

    serial_buf = bytearray()
    lock = threading.Lock()
    qmp_path = artifacts / "qmp.sock"
    # Blank 8 GiB sparse target disk for the Xyldara Installer checks (CLI +
    # window). The CLI check runs on the live VM; the window check installs
    # to /dev/vda; the installed-boot check starts a second VM from this disk.
    installer_target = artifacts / "xyldara-installer-target.img"
    try:
        installer_target.unlink()
    except OSError:
        pass
    with open(installer_target, "wb") as _installer_img:
        _installer_img.truncate(8 * 1024 * 1024 * 1024)
    cmd = [
        qemu, "-machine", "q35", "-m", "1536", "-smp", "2",
        "-nic", "user,model=virtio-net-pci",
        "-audiodev", "none,id=snd0", "-device", "intel-hda",
        "-device", "hda-duplex,audiodev=snd0",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-cdrom", str(iso), "-boot", "d",
        "-drive", f"file={installer_target},if=virtio,format=raw,index=0,media=disk",
        "-vga", "virtio",
        "-device", "virtio-tablet-pci", "-device", "virtio-keyboard-pci",
        "-display", "none",
        "-serial", "stdio", "-monitor", "none",
        "-qmp", f"unix:{qmp_path},server=on,wait=off",
        # No -no-reboot: the Restart check needs QEMU to reset the guest and
        # boot the live ISO again. A guest poweroff still exits QEMU with 0.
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

    def wait_for(pattern: str, timeout: float, start: int = 0) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if pattern in text()[start:]:
                return True
            if proc.poll() is not None:
                return pattern in text()[start:]
            time.sleep(0.1)
        return pattern in text()[start:]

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

    def qmp_key(*qcodes: str) -> bool:
        keys = [{"type": "qcode", "data": q} for q in qcodes]
        return qmp_command({"execute": "send-key", "arguments": {"keys": keys}})

    # Hold a key down across a mouse click (Ctrl+click multi-select).
    def qmp_key_down(qcode: str) -> None:
        qmp_command({"execute": "input-send-event", "arguments": {"events": [
            {"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": qcode}}}]}})
        time.sleep(0.15)

    def qmp_key_up(qcode: str) -> None:
        qmp_command({"execute": "input-send-event", "arguments": {"events": [
            {"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": qcode}}}]}})
        time.sleep(0.15)

    # The virtio tablet reports 0..32767 on both axes for the 1280x800
    # screen. Motion, press, and release must be separate QMP calls; in one
    # batch a click or drag is not delivered to the Wayland client. The
    # absolute axis spans the current screen size, which changes while the
    # Display resolution check runs (1024x768) and is restored afterwards.
    screen_dims = [1280, 800]

    def qmp_pointer(x: int, y: int, settle: float = 0.25) -> None:
        ax = int(round(x * 32767 / screen_dims[0]))
        ay = int(round(y * 32767 / screen_dims[1]))
        qmp_command({"execute": "input-send-event", "arguments": {"events": [
            {"type": "abs", "data": {"axis": "x", "value": ax}},
            {"type": "abs", "data": {"axis": "y", "value": ay}}]}})
        time.sleep(settle)

    def qmp_button(down: bool, settle: float = 0.12) -> None:
        qmp_command({"execute": "input-send-event", "arguments": {"events": [
            {"type": "btn", "data": {"down": down, "button": "left"}}]}})
        time.sleep(settle)

    def qmp_mouse(x: int, y: int) -> None:
        qmp_pointer(x, y)
        qmp_button(True)
        qmp_button(False, settle=0.4)

    def qmp_drag(x1: int, y1: int, x2: int, y2: int, steps: int = 6,
                 settle: float = 0.03) -> None:
        """Press the left button at (x1, y1), move in steps, release at (x2, y2)."""
        qmp_pointer(x1, y1, settle=0.2)
        qmp_button(True, settle=0.25)
        for step in range(1, steps + 1):
            qmp_pointer(x1 + (x2 - x1) * step // steps,
                        y1 + (y2 - y1) * step // steps, settle=settle)
        if settle > 0.03:
            time.sleep(0.2)
        qmp_button(False, settle=0.6)

    def qmp_wheel(clicks: int, settle: float = 0.08) -> None:
        """Send mouse wheel notches (+ = down/away from the user, - = up)."""
        button = "wheel-down" if clicks > 0 else "wheel-up"
        for _ in range(abs(clicks)):
            for down in (True, False):
                qmp_command({"execute": "input-send-event", "arguments": {"events": [
                    {"type": "btn", "data": {"down": down, "button": button}}]}})
                time.sleep(settle)

    def grab(shot_ppm: Path, shot_png: Path, base_ppm: Path, min_diff: float) -> tuple[bool, float]:
        """Screendump to ppm + png; return (diff vs base_ppm >= min_diff, diff)."""
        diff = 0.0
        ok = False
        if qmp_screendump(str(shot_ppm)) and shot_ppm.is_file():
            ppm_to_png(shot_ppm, shot_png)
            diff = ppm_diff_ratio(base_ppm, shot_ppm)
            ok = diff >= min_diff and shot_png.stat().st_size > 8000
        return ok, diff

    qmp_char_keys = {".": "dot", "-": "minus", " ": "spc", "_": "shift-minus",
                     "/": "slash", ":": ("shift", "semicolon")}

    def qmp_type(value: str) -> None:
        for ch in value:
            if ch.isalpha():
                qmp_key(ch.lower())
            elif ch.isdigit():
                qmp_key(ch)
            elif ch in qmp_char_keys:
                keys = qmp_char_keys[ch]
                if isinstance(keys, tuple):
                    qmp_key(*keys)
                else:
                    qmp_key(keys)
            time.sleep(0.12)

    def has_output_line(region: str, line: str) -> bool:
        return bool(re.search(r"^" + re.escape(line) + r"\r?$", region, re.M))

    def xyr_probe_value(region: str, key: str) -> str:
        m = re.search(r"^XYR_PROBE " + re.escape(key) + r"=(.*?)\r?$", region, re.M)
        return m.group(1) if m else ""

    def proc_running(name: str) -> bool:
        # pgrep -x cannot match process names longer than 15 characters
        # (for example xyldara-lockscreen), so match the argv[0] basename.
        out = run_cmd(
            f"echo; pgrep -f '^([^ ]*/)?{name}( |$)' >/dev/null && echo xyldara_proc_{name}=yes || echo xyldara_proc_{name}=no; echo XYLDARA_END",
            "XYLDARA_END", timeout=5.0)
        return has_output_line(out, f"xyldara_proc_{name}=yes")

    def wait_proc(name: str, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if proc_running(name):
                return True
            time.sleep(0.4)
        return False

    def wait_gone(name: str, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if not proc_running(name):
                return True
            time.sleep(0.4)
        return False

    def get_network_json(timeout: float = 12.0) -> dict | None:
        out = run_cmd("echo; xyldara-control --network-json; echo XYLDARA_END", "XYLDARA_END", timeout=timeout)
        data = extract_json(out)
        return data if isinstance(data, dict) else None

    def wait_network(predicate, timeout: float) -> tuple[bool, dict | None]:
        deadline = time.monotonic() + timeout
        last = None
        while time.monotonic() < deadline:
            last = get_network_json()
            if last is not None and predicate(last):
                return True, last
            time.sleep(1.0)
        return False, last

    def journal_count(pattern: str) -> int:
        out = run_cmd("echo; journalctl -b --no-pager 2>/dev/null | grep -c '" + pattern + "'; echo XYLDARA_END",
                      "XYLDARA_END", timeout=8.0)
        match = re.search(r"^(\d+)[ \t]*\r?$", out, re.M)
        return int(match.group(1)) if match else 0

    def wait_journal_count(pattern: str, target: int, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if journal_count(pattern) >= target:
                return True
            time.sleep(0.4)
        return journal_count(pattern) >= target

    def wired_ready(snap: dict) -> bool:
        if not snap.get("running"):
            return False
        devs = [d for d in snap.get("devices", []) if d.get("device") == "enp0s2"]
        return (
            snap.get("state") == "connected"
            and str(snap.get("nm_version", "")).startswith("1.")
            and isinstance(snap.get("has_wifi"), bool)
            and "wifi_radio" in snap
            and any(
                d.get("state") == "connected"
                and bool(d.get("connection"))
                and any(str(a).startswith("10.0.2.15/") for a in d.get("ip4", []))
                for d in devs
            )
        )

    try:
        boot_marker = "XYLDARA_LINUX_BOOT_OK version=0.7.0 arch=x86_64 init=systemd base=archlinux"
        booted = wait_for(boot_marker, 120.0)
        tx = text()
        check(names[0], booted and ("[  OK  ]" in tx or "systemd" in tx),
              "marker seen" if booted else "boot marker missing")

        banner = "XYLDARA OS 0.7.0 - Developer Preview"
        shell_ready = wait_for(banner, 40.0)
        if shell_ready:
            out = run_cmd("echo XYLDARA_SERIAL_SHELL_OK", "XYLDARA_SERIAL_SHELL_OK")
            shell_ready = "XYLDARA_SERIAL_SHELL_OK" in out
        check(names[1], shell_ready,
              "serial autologin shell + welcome banner" if shell_ready else "shell/banner missing")

        if shell_ready:
            osr = run_cmd("cat /etc/os-release; echo XYLDARA_END", "XYLDARA_END")
            osr_ok = (
                'NAME="XYLDARA OS"' in osr
                and "ID=xyldara" in osr and "ID_LIKE=arch" in osr and "LOGO=xyldara" in osr
                and "VERSION_ID=0.7.0" in osr
                and 'PRETTY_NAME="XYLDARA OS 0.7.0 Developer Preview"' in osr
            )
            check(names[2], osr_ok, "os-release matches XYLDARA OS 0.7.0" if osr_ok else "os-release mismatch")

            kern = run_cmd("uname -sm; cat /proc/version; echo XYLDARA_END", "XYLDARA_END")
            kern_ok = bool(re.search(r"Linux x86_64", kern)) and "Linux version " in kern
            check(names[3], kern_ok, "uname Linux x86_64 + /proc/version" if kern_ok else "kernel evidence missing")

            tools_list = ("xyldara-welcome", "xyldara-release", "xyldara-splash", "xyldara-login", "xyldara-session", "xyldara-shell",
                          "xyldara-hwd", "xyldara-hw-report", "xyldara-control", "xyldara-files", "xyldara-store", "xyldara-browser", "xyldara-defender", "xyldara-ai", "xyldara-perf", "xyldara-security", "xyldara-recovery", "xyldara-lockscreen")
            ident = run_cmd(
                "hostname; cat /proc/cmdline; for t in " + " ".join(tools_list) + "; do command -v $t; done; echo XYLDARA_END",
                "XYLDARA_END")
            ident_ok = (
                "xyldara-live" in ident
                and "archisobasedir=xyldara" in ident
                and "console=ttyS0" in ident
                and all(f"/usr/local/bin/{t}" in ident for t in tools_list)
            )
            check(names[4], ident_ok,
                  f"hostname=xyldara-live, archisobasedir=xyldara, {len(tools_list)} Xyldara tools present"
                  if ident_ok else "identity mismatch")

            # Firmware, microcode, network services, desktop, audio and login tools.
            fwcmd = (
                "echo; for p in iwlwifi rtl brcm amdgpu radeon nouveau nvidia ath mt76; do "
                "n=$(ls /usr/lib/firmware 2>/dev/null | grep -c \"^$p\"); echo \"$p=$n\"; done; "
                "echo ---; for d in intel-ucode amd-ucode; do test -d /usr/lib/firmware/$d && echo \"$d=yes\" || echo \"$d=no\"; done; "
                "echo \"fw_mb=$(du -sm /usr/lib/firmware 2>/dev/null | cut -f1)\"; "
                "systemctl is-enabled xyldara-splash >/dev/null 2>&1 && echo \"xyldara-splash=enabled\" || echo \"xyldara-splash=disabled\"; "
                "for s in NetworkManager systemd-resolved xyldara-hwd; do "
                "systemctl is-enabled $s >/dev/null 2>&1 && echo \"$s=enabled\" || echo \"$s=disabled\"; done; "
                "for s in systemd-networkd iwd; do "
                "systemctl is-enabled $s >/dev/null 2>&1 && echo \"$s=still_enabled\" || echo \"$s=retired\"; done; "
                "test ! -e /etc/systemd/network/20-wired.network && echo netprofiles=removed || echo netprofiles=present; "
                "for b in labwc xyldara-shell xyldara-hwd xyldara-control xyldara-files xyldara-store xyldara-browser xyldara-defender xyldara-ai xyldara-perf xyldara-security xyldara-lockscreen xyldara-login "
                "NetworkManager nmcli wpa_supplicant pipewire wireplumber wpctl python3; do "
                "command -v $b >/dev/null && echo \"bin_$b=yes\" || echo \"bin_$b=no\"; done; "
                "test -f /etc/pam.d/xyldara-login && echo pam_config=yes || echo pam_config=no; "
                "test -f /etc/pam.d/yee-login && echo legacy_pam=yes || echo legacy_pam=no; "
                "test -L /usr/local/bin/yee-shell && test -L /usr/local/bin/yee-settings && test -L /usr/local/bin/yee-store && test -L /usr/local/bin/yee-browser && test -L /usr/local/bin/yee-defender && test -L /usr/local/bin/yee-ai && test -L /usr/local/bin/yee-perf && test -L /usr/local/bin/yee-security && test -L /usr/local/bin/yee-recovery && echo legacy_aliases=yes || echo legacy_aliases=no; "
                "test -f /usr/share/xyldara/branding/xyldara-emblem.svg && test -f /usr/share/xyldara/branding/xyldara-boot-splash.svg && test -f /usr/share/icons/hicolor/scalable/apps/xyldara-app-icon.svg && echo brand_assets=yes || echo brand_assets=no; "
                "test -f /usr/share/applications/xyldara-control.desktop && test -f /usr/share/applications/xyldara-files.desktop && test -f /usr/share/applications/xyldara-store.desktop && test -f /usr/share/applications/xyldara-browser.desktop && test -f /usr/share/applications/xyldara-defender.desktop && test -f /usr/share/applications/xyldara-ai.desktop && test -f /usr/share/applications/xyldara-perf.desktop && test -f /usr/share/applications/xyldara-security.desktop && echo desktop_entries=yes || echo desktop_entries=no; "
                "test -f /usr/share/xyldara/store/repo/index.json && test -f /usr/share/xyldara/store/repo/index.json.sig && test -f /etc/xyldara/store/trusted/xyldara-live.pem && grep -qx '/usr/share/xyldara/store/repo' /etc/xyldara/store/sources.conf && echo store_repo=yes || echo store_repo=no; "
                "test -f /etc/xyldara/browser/blocklist.conf && test -f /usr/lib/qt6/QtWebEngineProcess && echo browser_engine=yes || echo browser_engine=no; "
                "ldconfig -p | grep -q libQt6WebEngineCore && echo webengine_lib=yes || echo webengine_lib=no; "
                "test -f /etc/xyldara/defender/signatures.json && test -f /etc/xyldara/defender/signatures.json.sig && test -f /etc/xyldara/defender/trusted/xyldara-defender-live.pem && test -f /usr/share/xyldara/defender/integrity.sha256 && test -f /usr/share/xyldara/defender/integrity.sha256.sig && echo defender_db=yes || echo defender_db=no; "
                "test -f /usr/share/xyldara/ai/xyai && test -f /usr/share/xyldara/ai/xyldara_ai/os_integration.py && test -f /usr/share/xyldara/ai/main.qml && command -v python3 >/dev/null && echo ai_backend=yes || echo ai_backend=no; "
                "test -f /usr/share/xyldara/perf/main.qml && test -f /usr/share/xyldara/perf/PerfButton.qml && test -f /usr/share/xyldara/perf/XyldaraEmblem.qml && echo perf_files=yes || echo perf_files=no; "
                "test -f /usr/share/xyldara/security/main.qml && test -f /usr/share/xyldara/security/SecurityButton.qml && test -f /usr/share/xyldara/security/XyldaraEmblem.qml && test -f /etc/sysctl.d/80-xyldara-security.conf && echo security_files=yes || echo security_files=no; "
                "test -f /etc/xyldara-login/labwc/rc.xml && echo login_config=yes || echo login_config=no; "
                "nmcli --version 2>/dev/null | grep -q 'nmcli tool' && echo nmcli_version=yes || echo nmcli_version=no; "
                "ldconfig -p | grep -q libLayerShellQtInterface && echo layershell=yes || echo layershell=no; "
                "ldconfig -p | grep -q 'libpam.so' && echo libpam=yes || echo libpam=no; echo XYLDARA_END"
            )
            fw = run_cmd(fwcmd, "XYLDARA_END", timeout=25.0)
            vendor_counts = {m.group(1): int(m.group(2)) for m in re.finditer(r"^([a-z0-9]+)=(\d+)[ \t]*\r?$", fw, re.M)}
            fw_hits = sum(1 for count in vendor_counts.values() if count > 0)
            m_fw = re.search(r"^fw_mb=(\d+)", fw, re.M)
            fw_mb = int(m_fw.group(1)) if m_fw else 0
            bins_list = ("labwc", "xyldara-shell", "xyldara-hwd", "xyldara-control", "xyldara-files",
                         "xyldara-store", "xyldara-browser", "xyldara-defender", "xyldara-ai", "xyldara-perf", "xyldara-lockscreen", "xyldara-login", "NetworkManager", "nmcli",
                         "wpa_supplicant", "pipewire", "wireplumber", "wpctl", "python3")
            bins_ok = all(has_output_line(fw, f"bin_{b}=yes") for b in bins_list)
            fw_ok = (
                fw_hits >= 7 and fw_mb >= 200
                and has_output_line(fw, "intel-ucode=yes") and has_output_line(fw, "amd-ucode=yes")
                and has_output_line(fw, "NetworkManager=enabled")
                and has_output_line(fw, "systemd-resolved=enabled")
                and has_output_line(fw, "xyldara-hwd=enabled")
                and has_output_line(fw, "systemd-networkd=retired")
                and has_output_line(fw, "iwd=retired")
                and has_output_line(fw, "netprofiles=removed")
                and bins_ok
                and has_output_line(fw, "pam_config=yes")
                and has_output_line(fw, "login_config=yes")
                and has_output_line(fw, "nmcli_version=yes")
                and has_output_line(fw, "layershell=yes")
                and has_output_line(fw, "libpam=yes")
                and has_output_line(fw, "xyldara-splash=enabled")
                and has_output_line(fw, "legacy_pam=yes")
                and has_output_line(fw, "legacy_aliases=yes")
                and has_output_line(fw, "brand_assets=yes")
                and has_output_line(fw, "desktop_entries=yes")
                and has_output_line(fw, "store_repo=yes")
                and has_output_line(fw, "browser_engine=yes")
                and has_output_line(fw, "webengine_lib=yes")
                and has_output_line(fw, "defender_db=yes")
                and has_output_line(fw, "ai_backend=yes")
                and has_output_line(fw, "perf_files=yes")
                and has_output_line(fw, "security_files=yes")
            )
            check(names[5], fw_ok,
                  f"firmware {fw_mb} MiB, {fw_hits}/9 vendor sets, ucode, NetworkManager+resolved+xyldara-hwd enabled, "
                  f"login/PAM/NetworkManager/labwc/layer-shell/PipeWire tools"
                  if fw_ok else f"image content incomplete ({vendor_counts}, mb={fw_mb}, bins_ok={bins_ok})")

            # xyldara-hwd: service active, report valid and complete.
            hwd_region = run_cmd("echo; echo hwd_file=yes; test -s /run/xyldara/hardware.json || echo hwd_file=no; "
                                 "echo hwd_state=$(systemctl is-active xyldara-hwd); "
                                 "xyldara-hwd --json; echo XYLDARA_END", "XYLDARA_END", timeout=15.0)
            hwd = extract_json(hwd_region)
            hwd_ok = False
            hwd_detail = "xyldara-hwd output not valid JSON"
            if isinstance(hwd, dict):
                try:
                    ifaces = hwd.get("network", {}).get("interfaces", [])
                    cards = hwd.get("audio", {}).get("cards", [])
                    disks = hwd.get("storage", [])
                    gpus = hwd.get("gpus", [])
                    ucode = hwd.get("firmware", {}).get("ucode", [])
                    hwd_ok = (
                        has_output_line(hwd_region, "hwd_state=active") and has_output_line(hwd_region, "hwd_file=yes")
                        and hwd.get("tool") == "xyldara-hwd"
                        and int(hwd.get("cpu", {}).get("cores", 0)) >= 1
                        and float(hwd.get("memory", {}).get("total_mib", 0)) >= 512
                        and any(("VGA" in g.get("class", "") or "Display" in g.get("class", "")
                                 or "3D controller" in g.get("class", "")) for g in gpus)
                        and len(ifaces) >= 1 and any(i.get("driver") for i in ifaces)
                        and any(d.get("type") in ("disk", "rom") for d in disks)
                        and len(cards) >= 1
                        and hwd.get("firmware", {}).get("linux_firmware") is True
                        and len(ucode) >= 2
                    )
                    hwd_detail = (f"cpu={hwd.get('cpu', {}).get('cores')} cores, "
                                  f"mem={int(float(hwd.get('memory', {}).get('total_mib', 0)))} MiB, "
                                  f"gpus={len(gpus)}, ifaces={[i.get('name') for i in ifaces]}, "
                                  f"disks={[d.get('name') for d in disks]}, audio_cards={len(cards)}, ucode={ucode}")
                except Exception as exc:  # noqa: BLE001
                    hwd_detail = f"xyldara-hwd report parse error: {exc}"
            check(names[6], hwd_ok, hwd_detail if hwd_ok else f"xyldara-hwd report incomplete ({hwd_detail})")

            # xyldara-files backend.
            lr = run_cmd("xyldara-files --list /usr/share/xyldara; echo XYLDARA_END", "XYLDARA_END", timeout=10.0)
            listing = extract_json(lr)
            files_backend_ok = False
            if isinstance(listing, dict):
                names_list = [e.get("name") for e in listing.get("entries", [])]
                files_backend_ok = (listing.get("path") == "/usr/share/xyldara"
                                    and all(n in names_list for n in ("shell", "settings", "files")))
            check(names[7], files_backend_ok,
                  "xyldara-files backend lists /usr/share/xyldara (shell, settings, files)"
                  if files_backend_ok else "xyldara-files backend listing incomplete")

            # ---- Xyldara Runtime (XYR) 0.1: .xyldara package format, Ed25519
            # signatures, and the bubblewrap sandbox (see docs/XYR.md). ----
            xyr_prep = run_cmd(
                "echo; xyldara-xyr version; command -v bwrap; command -v openssl; "
                "test -x /usr/local/bin/xyldara-xyr && echo xyr_bin=yes || echo xyr_bin=no; "
                "for p in sample probe probe-open; do f=/usr/share/xyldara/apps/xyldara-xyr-$p.xyldara; "
                "test -f \"$f\" && echo \"pkg_$p=yes\" || echo \"pkg_$p=no\"; done; "
                "test -f /etc/xyldara/xyr/trusted/xyldara-live.pem && echo trust=yes || echo trust=no; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=15.0)
            xyr_signed = run_cmd(
                "echo; xyldara-xyr verify /usr/share/xyldara/apps/xyldara-xyr-sample.xyldara 2>&1; echo \"signed_rc=$?\"; "
                "xyldara-xyr verify /usr/share/xyldara/apps/xyldara-xyr-probe.xyldara 2>&1; echo \"probe_verify_rc=$?\"; "
                "xyldara-xyr info /usr/share/xyldara/apps/xyldara-xyr-sample.xyldara 2>&1; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=25.0)
            xyr_unsigned = run_cmd(
                "echo; xyldara-xyr verify /usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara 2>&1; echo \"unsigned_rc=$?\"; "
                "xyldara-xyr verify --allow-unsigned /usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara 2>&1; echo \"allow_rc=$?\"; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=25.0)
            xyr_tamper = run_cmd(
                "echo; rm -rf /tmp/xyr-tamper /tmp/xyr-tamper.xyldara /tmp/xyr-manifest.xyldara; "
                "mkdir -p /tmp/xyr-tamper; "
                "(cd /tmp/xyr-tamper && tar -xf /usr/share/xyldara/apps/xyldara-xyr-probe.xyldara && "
                "printf '\\n# tamper\\n' >> app/bin/probe && "
                "tar --sort=name --owner=0 --group=0 -cf /tmp/xyr-tamper.xyldara xyldara.json files.sha256 manifest.sig app); "
                "xyldara-xyr verify /tmp/xyr-tamper.xyldara 2>&1; echo \"payload_tamper_rc=$?\"; "
                "rm -rf /tmp/xyr-tamper; mkdir -p /tmp/xyr-tamper; "
                "(cd /tmp/xyr-tamper && tar -xf /usr/share/xyldara/apps/xyldara-xyr-probe.xyldara && "
                "printf ' ' >> xyldara.json && "
                "tar --sort=name --owner=0 --group=0 -cf /tmp/xyr-manifest.xyldara xyldara.json files.sha256 manifest.sig app); "
                "xyldara-xyr verify /tmp/xyr-manifest.xyldara 2>&1; echo \"manifest_tamper_rc=$?\"; "
                "rm -rf /tmp/xyr-tamper /tmp/xyr-tamper.xyldara /tmp/xyr-manifest.xyldara; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=30.0)
            xyr_verify_ok = (
                has_output_line(xyr_prep, "xyldara-xyr 0.1.0 (Xyldara Runtime, XYLDARA OS)")
                and has_output_line(xyr_prep, "/usr/bin/bwrap")
                and has_output_line(xyr_prep, "/usr/bin/openssl")
                and has_output_line(xyr_prep, "xyr_bin=yes")
                and has_output_line(xyr_prep, "pkg_sample=yes")
                and has_output_line(xyr_prep, "pkg_probe=yes")
                and has_output_line(xyr_prep, "pkg_probe-open=yes")
                and has_output_line(xyr_prep, "trust=yes")
                and has_output_line(xyr_signed, "XYR_VERIFY_OK id=org.xyldara.xyr-sample version=0.1.0 permissions=graphics signature=trusted:xyldara-live.pem")
                and has_output_line(xyr_signed, "signed_rc=0")
                and has_output_line(xyr_signed, "XYR_VERIFY_OK id=org.xyldara.xyr-probe version=0.1.0 permissions=none signature=trusted:xyldara-live.pem")
                and has_output_line(xyr_signed, "probe_verify_rc=0")
                and has_output_line(xyr_signed, "XYR_INFO id=org.xyldara.xyr-sample")
                and has_output_line(xyr_signed, "XYR_INFO name=XYR Sample")
                and has_output_line(xyr_signed, "XYR_INFO version=0.1.0")
                and has_output_line(xyr_signed, "XYR_INFO entry=app/bin/xyldara-xyr-sample")
                and has_output_line(xyr_signed, "XYR_INFO permissions=graphics")
                and has_output_line(xyr_signed, "XYR_INFO signature=trusted:xyldara-live.pem")
                and has_output_line(xyr_unsigned, "unsigned_rc=4")
                and "is unsigned; pass --allow-unsigned" in xyr_unsigned
                and has_output_line(xyr_unsigned, "XYR_VERIFY_OK id=org.xyldara.xyr-probe-open version=0.1.0 permissions=network,storage signature=unsigned")
                and has_output_line(xyr_unsigned, "allow_rc=0")
                and has_output_line(xyr_tamper, "payload_tamper_rc=3")
                and "checksum mismatch for app/bin/probe" in xyr_tamper
                and has_output_line(xyr_tamper, "manifest_tamper_rc=4")
                and "package signature is not valid for any trusted key" in xyr_tamper
                and "XYR_VERIFY_OK" not in xyr_tamper
            )
            xyr_verify_detail = (
                "XYR 0.1.0: signed sample and probe verified (trusted:xyldara-live.pem), info lists the manifest; "
                "unsigned probe-open rejected (rc 4) and accepted only with --allow-unsigned; "
                "tampered payload rejected (rc 3, checksum mismatch for app/bin/probe); "
                "tampered manifest rejected (rc 4, signature not valid for any trusted key)"
                if xyr_verify_ok else
                f"XYR verify mismatch: prep_ok={has_output_line(xyr_prep, 'trust=yes')}, signed_rc0={has_output_line(xyr_signed, 'signed_rc=0')}, "
                f"unsigned_rc4={has_output_line(xyr_unsigned, 'unsigned_rc=4')}, allow_rc0={has_output_line(xyr_unsigned, 'allow_rc=0')}, "
                f"payload_tamper_rc3={has_output_line(xyr_tamper, 'payload_tamper_rc=3')}, "
                f"manifest_tamper_rc4={has_output_line(xyr_tamper, 'manifest_tamper_rc=4')}")
            check(names[71], xyr_verify_ok, xyr_verify_detail)

            # XYR sandbox with no permissions: the signed probe runs inside
            # bubblewrap and reports that secrets, host home, system writes,
            # host processes, and the network are not reachable.
            xyr_probe = run_cmd(
                "echo; xyldara-xyr run /usr/share/xyldara/apps/xyldara-xyr-probe.xyldara; echo \"probe_rc=$?\"; "
                "test -e /root/.local/share/xyldara/data/org.xyldara.xyr-probe && echo datadir=present || echo datadir=absent; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=30.0)
            xyr_p_procs = xyr_probe_value(xyr_probe, "procs")
            try:
                xyr_procs_n = int(xyr_p_procs)
            except ValueError:
                xyr_procs_n = -1
            xyr_sandbox_ok = (
                re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-probe version=0\.1\.0 permissions=none signature=trusted:xyldara-live\.pem sandbox=bwrap pid=\d+\r?$", xyr_probe, re.M) is not None
                and has_output_line(xyr_probe, "XYR_PROBE_START")
                and has_output_line(xyr_probe, "XYR_PROBE_DONE")
                and has_output_line(xyr_probe, "probe_rc=0")
                and xyr_probe_value(xyr_probe, "id") == "org.xyldara.xyr-probe"
                and xyr_probe_value(xyr_probe, "permissions") == "none"
                and xyr_probe_value(xyr_probe, "signed") == "trusted"
                and xyr_probe_value(xyr_probe, "sandbox") == "1"
                and xyr_probe_value(xyr_probe, "uid") == "0"
                and xyr_probe_value(xyr_probe, "home") == "/home/app"
                and xyr_probe_value(xyr_probe, "shadow") == "blocked"
                and xyr_probe_value(xyr_probe, "hostname") == "blocked"
                and xyr_probe_value(xyr_probe, "host_home") == "blocked"
                and xyr_probe_value(xyr_probe, "usr_write") == "blocked"
                and xyr_probe_value(xyr_probe, "app_write") == "blocked"
                and xyr_probe_value(xyr_probe, "ifaces") == "lo"
                and xyr_probe_value(xyr_probe, "wayland") == "none"
                and xyr_probe_value(xyr_probe, "home_write") == "allowed"
                and xyr_probe_value(xyr_probe, "note") == "present"
                and 0 <= xyr_procs_n <= 10
                and has_output_line(xyr_probe, "datadir=absent")
            )
            xyr_sandbox_detail = (
                f"XYR sandbox (bwrap, no permissions): shadow={xyr_probe_value(xyr_probe, 'shadow')}, "
                f"hostname={xyr_probe_value(xyr_probe, 'hostname')}, host_home={xyr_probe_value(xyr_probe, 'host_home')}, "
                f"usr_write={xyr_probe_value(xyr_probe, 'usr_write')}, app_write={xyr_probe_value(xyr_probe, 'app_write')}, "
                f"wayland={xyr_probe_value(xyr_probe, 'wayland')}, network ifaces={xyr_probe_value(xyr_probe, 'ifaces')}, "
                f"processes in PID namespace={xyr_p_procs}, per-app data dir on the host: absent"
                if xyr_sandbox_ok else
                f"XYR sandbox mismatch: shadow={xyr_probe_value(xyr_probe, 'shadow')}, host_home={xyr_probe_value(xyr_probe, 'host_home')}, "
                f"usr_write={xyr_probe_value(xyr_probe, 'usr_write')}, app_write={xyr_probe_value(xyr_probe, 'app_write')}, "
                f"ifaces={xyr_probe_value(xyr_probe, 'ifaces')}, procs={xyr_p_procs}, probe_rc0={has_output_line(xyr_probe, 'probe_rc=0')}")
            check(names[72], xyr_sandbox_ok, xyr_sandbox_detail)

            # XYR permissions: network shares the host network namespace and
            # storage bind-mounts a persistent per-app directory as $HOME.
            xyr_open = run_cmd(
                "echo; xyldara-xyr run --allow-unsigned /usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara; echo \"open_rc=$?\"; "
                "stat -c 'open_mode=%a' /root/.local/share/xyldara/data/org.xyldara.xyr-probe-open 2>/dev/null || echo open_mode=missing; "
                "test -f /root/.local/share/xyldara/data/org.xyldara.xyr-probe-open/xyr-note && echo open_note=persisted || echo open_note=missing; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=30.0)
            xyr_o_ifaces = xyr_probe_value(xyr_open, "ifaces")
            xyr_perms_ok = (
                re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-probe-open version=0\.1\.0 permissions=network,storage signature=unsigned sandbox=bwrap pid=\d+\r?$", xyr_open, re.M) is not None
                and has_output_line(xyr_open, "open_rc=0")
                and xyr_probe_value(xyr_open, "permissions") == "network,storage"
                and xyr_probe_value(xyr_open, "signed") == "unsigned"
                and "enp0s2" in xyr_o_ifaces.split(",")
                and "lo" in xyr_o_ifaces.split(",")
                and xyr_probe_value(xyr_open, "shadow") == "blocked"
                and xyr_probe_value(xyr_open, "usr_write") == "blocked"
                and xyr_probe_value(xyr_open, "home_write") == "allowed"
                and xyr_probe_value(xyr_open, "note") == "present"
                and has_output_line(xyr_open, "open_mode=700")
                and has_output_line(xyr_open, "open_note=persisted")
            )
            xyr_perms_detail = (
                f"XYR permissions (network,storage): network interfaces={xyr_o_ifaces} (host namespace), "
                f"persistent data dir /root/.local/share/xyldara/data/org.xyldara.xyr-probe-open (mode 700) "
                f"bound as /home/app, probe note persisted; /etc/shadow still blocked"
                if xyr_perms_ok else
                f"XYR permissions mismatch: ifaces={xyr_o_ifaces}, open_rc0={has_output_line(xyr_open, 'open_rc=0')}, "
                f"note={xyr_probe_value(xyr_open, 'note')}, persisted={has_output_line(xyr_open, 'open_note=persisted')}, "
                f"mode700={has_output_line(xyr_open, 'open_mode=700')}")
            check(names[73], xyr_perms_ok, xyr_perms_detail)

            # Xyldara Runtime (XYR) as the non-root xyldara account
            # (runuser -l xyldara): verification, the no-permission sandbox, and
            # network/storage permissions work without root; the storage
            # directory lives under /home/xyldara and belongs to xyldara.
            xyr_user_probe = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'id -un; id -u; "
                "xyldara-xyr verify /usr/share/xyldara/apps/xyldara-xyr-sample.xyldara; echo verify_rc=$?; "
                "xyldara-xyr run /usr/share/xyldara/apps/xyldara-xyr-probe.xyldara; echo user_probe_rc=$?'; "
                "test -e /home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe && echo user_probe_datadir=present || echo user_probe_datadir=absent; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=40.0))
            xyr_user_procs = xyr_probe_value(xyr_user_probe, "procs")
            try:
                xyr_user_procs_n = int(xyr_user_procs)
            except ValueError:
                xyr_user_procs_n = -1
            xyr_user_open = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-xyr run --allow-unsigned "
                "/usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara; echo user_open_rc=$?'; "
                "stat -c 'user_dir=%U:%G %a' /home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open 2>/dev/null || echo user_dir=missing; "
                "stat -c 'user_note=%U:%G' /home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open/xyr-note 2>/dev/null || echo user_note=missing; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=40.0))
            xyr_user_ifaces = xyr_probe_value(xyr_user_open, "ifaces")
            xyr_user_ok = (
                has_output_line(xyr_user_probe, "xyldara")
                and has_output_line(xyr_user_probe, "1000")
                and has_output_line(xyr_user_probe, "XYR_VERIFY_OK id=org.xyldara.xyr-sample version=0.1.0 permissions=graphics signature=trusted:xyldara-live.pem")
                and has_output_line(xyr_user_probe, "verify_rc=0")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-probe version=0\.1\.0 permissions=none signature=trusted:xyldara-live\.pem sandbox=bwrap pid=\d+\r?$", xyr_user_probe, re.M) is not None
                and has_output_line(xyr_user_probe, "user_probe_rc=0")
                and xyr_probe_value(xyr_user_probe, "uid") == "1000"
                and xyr_probe_value(xyr_user_probe, "id") == "org.xyldara.xyr-probe"
                and xyr_probe_value(xyr_user_probe, "permissions") == "none"
                and xyr_probe_value(xyr_user_probe, "signed") == "trusted"
                and xyr_probe_value(xyr_user_probe, "sandbox") == "1"
                and xyr_probe_value(xyr_user_probe, "home") == "/home/app"
                and xyr_probe_value(xyr_user_probe, "shadow") == "blocked"
                and xyr_probe_value(xyr_user_probe, "hostname") == "blocked"
                and xyr_probe_value(xyr_user_probe, "host_home") == "blocked"
                and xyr_probe_value(xyr_user_probe, "usr_write") == "blocked"
                and xyr_probe_value(xyr_user_probe, "app_write") == "blocked"
                and xyr_probe_value(xyr_user_probe, "ifaces") == "lo"
                and xyr_probe_value(xyr_user_probe, "wayland") == "none"
                and xyr_probe_value(xyr_user_probe, "home_write") == "allowed"
                and xyr_probe_value(xyr_user_probe, "note") == "present"
                and 0 <= xyr_user_procs_n <= 10
                and has_output_line(xyr_user_probe, "user_probe_datadir=absent")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-probe-open version=0\.1\.0 permissions=network,storage signature=unsigned sandbox=bwrap pid=\d+\r?$", xyr_user_open, re.M) is not None
                and has_output_line(xyr_user_open, "user_open_rc=0")
                and xyr_probe_value(xyr_user_open, "uid") == "1000"
                and xyr_probe_value(xyr_user_open, "permissions") == "network,storage"
                and xyr_probe_value(xyr_user_open, "signed") == "unsigned"
                and "lo" in xyr_user_ifaces.split(",") and "enp0s2" in xyr_user_ifaces.split(",")
                and xyr_probe_value(xyr_user_open, "shadow") == "blocked"
                and xyr_probe_value(xyr_user_open, "host_home") == "blocked"
                and xyr_probe_value(xyr_user_open, "usr_write") == "blocked"
                and xyr_probe_value(xyr_user_open, "app_write") == "blocked"
                and xyr_probe_value(xyr_user_open, "home_write") == "allowed"
                and xyr_probe_value(xyr_user_open, "note") == "present"
                and has_output_line(xyr_user_open, "user_dir=xyldara:xyldara 700")
                and has_output_line(xyr_user_open, "user_note=xyldara:xyldara")
            )
            xyr_user_detail = (
                f"XYR as xyldara (non-root): signed sample verified, no-permission probe (uid {xyr_probe_value(xyr_user_probe, 'uid')} "
                f"in the sandbox, shadow={xyr_probe_value(xyr_user_probe, 'shadow')}, host_home={xyr_probe_value(xyr_user_probe, 'host_home')}, "
                f"usr_write={xyr_probe_value(xyr_user_probe, 'usr_write')}, app_write={xyr_probe_value(xyr_user_probe, 'app_write')}, "
                f"ifaces={xyr_probe_value(xyr_user_probe, 'ifaces')}, procs={xyr_user_procs}, no data dir); network/storage probe "
                f"with --allow-unsigned (uid {xyr_probe_value(xyr_user_open, 'uid')}, ifaces={xyr_user_ifaces}, "
                f"/home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open owned xyldara:xyldara mode 700, "
                f"note persisted as xyldara:xyldara, /etc/shadow still blocked)"
                if xyr_user_ok else
                f"XYR non-root mismatch: verify_rc0={has_output_line(xyr_user_probe, 'verify_rc=0')}, "
                f"probe_rc0={has_output_line(xyr_user_probe, 'user_probe_rc=0')}, open_rc0={has_output_line(xyr_user_open, 'user_open_rc=0')}, "
                f"probe uid={xyr_probe_value(xyr_user_probe, 'uid')}, shadow={xyr_probe_value(xyr_user_probe, 'shadow')}, "
                f"home_write={xyr_probe_value(xyr_user_probe, 'home_write')}, note={xyr_probe_value(xyr_user_probe, 'note')}, "
                f"open uid={xyr_probe_value(xyr_user_open, 'uid')}, ifaces={xyr_user_ifaces}, "
                f"dir700={has_output_line(xyr_user_open, 'user_dir=xyldara:xyldara 700')}, "
                f"note_owner={has_output_line(xyr_user_open, 'user_note=xyldara:xyldara')}, procs={xyr_user_procs}")
            check(names[75], xyr_user_ok, xyr_user_detail)

            # Xyldara Runtime (XYR) authoring CLI: keygen makes an Ed25519 key
            # pair; pack builds a .xyldara package from <source-dir>/app
            # (manifest, files.sha256, optional signature) and refuses unsafe
            # source trees; a package signed with a key copied into
            # /etc/xyldara/xyr/trusted verifies as trusted; an unsigned package
            # runs only with --allow-unsigned.
            xyr_author = strip_ansi(run_cmd(
                "echo; rm -rf /tmp/xyr-author; mkdir -p /tmp/xyr-author/src/app/bin; "
                "printf '#!/bin/sh\\necho \"XYR_AUTHOR_APP id=$XYR_APP_ID version=$XYR_APP_VERSION perms=$XYR_PERMISSIONS signed=$XYR_SIGNED home=$HOME\"\\n' > /tmp/xyr-author/src/app/bin/hello; "
                "printf '[ -e /etc/shadow ] && echo shadow=visible || echo shadow=blocked\\necho \"$XYR_APP_ID\" > \"$HOME/author-note\" && echo note=written\\n' >> /tmp/xyr-author/src/app/bin/hello; "
                "chmod 755 /tmp/xyr-author/src/app/bin/hello; "
                "xyldara-xyr keygen /tmp/xyr-author/author.pem; echo keygen_rc=$?; "
                "stat -c 'author_key=%U:%G %a' /tmp/xyr-author/author.pem; "
                "stat -c 'author_pub=%U:%G %a' /tmp/xyr-author/author.pub.pem; "
                "xyldara-xyr keygen /tmp/xyr-author/author.pem; echo keygen_again_rc=$?; "
                "cp /tmp/xyr-author/author.pub.pem /etc/xyldara/xyr/trusted/author.pub.pem; "
                "xyldara-xyr pack --id org.xyldara.xyr-authortest --name 'XYR Author Test' --version 1.2.3 "
                "--description 'Package built by the XYR authoring CLI' --entry app/bin/hello --permissions storage "
                "--sign /tmp/xyr-author/author.pem --out /tmp/xyr-author/author-test.xyldara /tmp/xyr-author/src; echo pack_rc=$?; "
                "echo \"entries=$(tar -tf /tmp/xyr-author/author-test.xyldara | LC_ALL=C sort | paste -sd, -)\"; "
                "xyldara-xyr verify /tmp/xyr-author/author-test.xyldara; echo verify_rc=$?; "
                "xyldara-xyr info /tmp/xyr-author/author-test.xyldara; "
                "xyldara-xyr run /tmp/xyr-author/author-test.xyldara; echo run_rc=$?; "
                "stat -c 'author_datadir=%U:%G %a' /root/.local/share/xyldara/data/org.xyldara.xyr-authortest 2>/dev/null || echo author_datadir=missing; "
                "echo \"author_note=$(cat /root/.local/share/xyldara/data/org.xyldara.xyr-authortest/author-note 2>/dev/null)\"; "
                "xyldara-xyr pack --id org.xyldara.xyr-authoropen --name 'XYR Author Open' --version 0.9.0 --entry app/bin/hello "
                "--permissions network,storage --out /tmp/xyr-author/open.xyldara /tmp/xyr-author/src; echo open_pack_rc=$?; "
                "xyldara-xyr verify /tmp/xyr-author/open.xyldara; echo open_untrusted_rc=$?; "
                "xyldara-xyr verify --allow-unsigned /tmp/xyr-author/open.xyldara; echo open_verify_rc=$?; "
                "xyldara-xyr run --allow-unsigned /tmp/xyr-author/open.xyldara; echo open_run_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=45.0))
            xyr_author_bad = strip_ansi(run_cmd(
                "echo; "
                "xyldara-xyr pack --id org.xyldara.xyr-badperm --name 'XYR Bad' --version 1.0 --entry app/bin/hello "
                "--permissions root --out /tmp/xyr-author/bad.xyldara /tmp/xyr-author/src; echo badperm_rc=$?; "
                "test -e /tmp/xyr-author/bad.xyldara && echo badperm_file=present || echo badperm_file=absent; "
                "xyldara-xyr pack --id org.xyldara.xyr-missing --name 'XYR Missing' --version 1.0 --entry app/bin/missing "
                "--out /tmp/xyr-author/missing.xyldara /tmp/xyr-author/src; echo missing_rc=$?; "
                "test -e /tmp/xyr-author/missing.xyldara && echo missing_file=present || echo missing_file=absent; "
                "xyldara-xyr pack --id org.xyldara.xyr-nosrc --name 'XYR No Src' --version 1.0 --entry app/bin/hello "
                "--out /tmp/xyr-author/nosrc.xyldara /tmp/xyr-author/empty; echo nosrc_rc=$?; "
                "test -e /tmp/xyr-author/nosrc.xyldara && echo nosrc_file=present || echo nosrc_file=absent; "
                "ln -s /etc/shadow /tmp/xyr-author/src/app/bin/link; "
                "xyldara-xyr pack --id org.xyldara.xyr-link --name 'XYR Link' --version 1.0 --entry app/bin/hello "
                "--out /tmp/xyr-author/link.xyldara /tmp/xyr-author/src; echo link_rc=$?; "
                "test -e /tmp/xyr-author/link.xyldara && echo link_file=present || echo link_file=absent; "
                "rm -f /tmp/xyr-author/src/app/bin/link; "
                "xyldara-xyr pack --id BAD --name 'XYR BadId' --version 1.0 --entry app/bin/hello "
                "--out /tmp/xyr-author/badid.xyldara /tmp/xyr-author/src; echo badid_rc=$?; "
                "rm -f /etc/xyldara/xyr/trusted/author.pub.pem; "
                "xyldara-xyr verify /tmp/xyr-author/author-test.xyldara; echo revoked_key_rc=$?; "
                "rm -rf /tmp/xyr-author /root/.local/share/xyldara/data/org.xyldara.xyr-authortest /root/.local/share/xyldara/data/org.xyldara.xyr-authoropen; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=30.0))
            xyr_author_user = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'rm -rf /tmp/xyldara-author; mkdir -p /tmp/xyldara-author/src/app/bin; "
                "printf \"#!/bin/sh\\necho XYR_USER_PACK id=\\$XYR_APP_ID signed=\\$XYR_SIGNED\\n\" > /tmp/xyldara-author/src/app/bin/hello; "
                "chmod 755 /tmp/xyldara-author/src/app/bin/hello; "
                "xyldara-xyr keygen /tmp/xyldara-author/user.pem; echo user_keygen_rc=$?; "
                "xyldara-xyr pack --id org.xyldara.xyr-userpack --name \"XYR User Pack\" --version 0.1.0 --entry app/bin/hello "
                "--out /tmp/xyldara-author/user.xyldara /tmp/xyldara-author/src; echo user_pack_rc=$?; "
                "xyldara-xyr verify --allow-unsigned /tmp/xyldara-author/user.xyldara; echo user_verify_rc=$?; "
                "xyldara-xyr run --allow-unsigned /tmp/xyldara-author/user.xyldara; echo user_run_rc=$?'; "
                "stat -c 'user_key=%U:%G %a' /tmp/xyldara-author/user.pem; "
                "stat -c 'user_pub=%U:%G %a' /tmp/xyldara-author/user.pub.pem; "
                "stat -c 'user_pkg=%U:%G %a' /tmp/xyldara-author/user.xyldara; "
                "rm -rf /tmp/xyldara-author; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=30.0))
            xyr_author_ok = (
                has_output_line(xyr_author, "XYR_KEYGEN private=/tmp/xyr-author/author.pem public=/tmp/xyr-author/author.pub.pem")
                and has_output_line(xyr_author, "keygen_rc=0")
                and has_output_line(xyr_author, "author_key=root:root 600")
                and has_output_line(xyr_author, "author_pub=root:root 644")
                and has_output_line(xyr_author, "xyldara-xyr: refusing to overwrite existing key: /tmp/xyr-author/author.pem")
                and has_output_line(xyr_author, "keygen_again_rc=2")
                and re.search(r"^XYR_PACK_OK id=org\.xyldara\.xyr-authortest version=1\.2\.3 permissions=storage signature=signed:author\.pem file=/tmp/xyr-author/author-test\.xyldara sha256=[0-9a-f]{64}\r?$", xyr_author, re.M) is not None
                and has_output_line(xyr_author, "pack_rc=0")
                and has_output_line(xyr_author, "entries=app/,app/bin/,app/bin/hello,files.sha256,manifest.sig,xyldara.json")
                and has_output_line(xyr_author, "XYR_VERIFY_OK id=org.xyldara.xyr-authortest version=1.2.3 permissions=storage signature=trusted:author.pub.pem")
                and has_output_line(xyr_author, "verify_rc=0")
                and has_output_line(xyr_author, "XYR_INFO id=org.xyldara.xyr-authortest")
                and has_output_line(xyr_author, "XYR_INFO name=XYR Author Test")
                and has_output_line(xyr_author, "XYR_INFO version=1.2.3")
                and has_output_line(xyr_author, "XYR_INFO description=Package built by the XYR authoring CLI")
                and has_output_line(xyr_author, "XYR_INFO entry=app/bin/hello")
                and has_output_line(xyr_author, "XYR_INFO permissions=storage")
                and has_output_line(xyr_author, "XYR_INFO signature=trusted:author.pub.pem")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-authortest version=1\.2\.3 permissions=storage signature=trusted:author\.pub\.pem sandbox=bwrap pid=\d+\r?$", xyr_author, re.M) is not None
                and has_output_line(xyr_author, "XYR_AUTHOR_APP id=org.xyldara.xyr-authortest version=1.2.3 perms=storage signed=trusted home=/home/app")
                and has_output_line(xyr_author, "shadow=blocked")
                and has_output_line(xyr_author, "note=written")
                and has_output_line(xyr_author, "run_rc=0")
                and has_output_line(xyr_author, "author_datadir=root:root 700")
                and has_output_line(xyr_author, "author_note=org.xyldara.xyr-authortest")
                and re.search(r"^XYR_PACK_OK id=org\.xyldara\.xyr-authoropen version=0\.9\.0 permissions=network,storage signature=unsigned file=/tmp/xyr-author/open\.xyldara sha256=[0-9a-f]{64}\r?$", xyr_author, re.M) is not None
                and has_output_line(xyr_author, "open_pack_rc=0")
                and has_output_line(xyr_author, "xyldara-xyr: package org.xyldara.xyr-authoropen is unsigned; pass --allow-unsigned for a local development package")
                and has_output_line(xyr_author, "open_untrusted_rc=4")
                and has_output_line(xyr_author, "XYR_VERIFY_OK id=org.xyldara.xyr-authoropen version=0.9.0 permissions=network,storage signature=unsigned")
                and has_output_line(xyr_author, "open_verify_rc=0")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-authoropen version=0\.9\.0 permissions=network,storage signature=unsigned sandbox=bwrap pid=\d+\r?$", xyr_author, re.M) is not None
                and has_output_line(xyr_author, "XYR_AUTHOR_APP id=org.xyldara.xyr-authoropen version=0.9.0 perms=network,storage signed=unsigned home=/home/app")
                and has_output_line(xyr_author, "open_run_rc=0")
            )
            xyr_author_bad_ok = (
                has_output_line(xyr_author_bad, "xyldara-xyr: unknown permission: root")
                and has_output_line(xyr_author_bad, "badperm_rc=2")
                and has_output_line(xyr_author_bad, "badperm_file=absent")
                and has_output_line(xyr_author_bad, "xyldara-xyr: entry point is missing or not a regular file")
                and has_output_line(xyr_author_bad, "missing_rc=3")
                and has_output_line(xyr_author_bad, "missing_file=absent")
                and has_output_line(xyr_author_bad, "xyldara-xyr: source directory has no plain app/ directory: /tmp/xyr-author/empty/app")
                and has_output_line(xyr_author_bad, "nosrc_rc=3")
                and has_output_line(xyr_author_bad, "nosrc_file=absent")
                and has_output_line(xyr_author_bad, "xyldara-xyr: symbolic links are not allowed in packages: app/bin/link")
                and has_output_line(xyr_author_bad, "link_rc=3")
                and has_output_line(xyr_author_bad, "link_file=absent")
                and has_output_line(xyr_author_bad, "xyldara-xyr: invalid package id")
                and has_output_line(xyr_author_bad, "badid_rc=3")
                and has_output_line(xyr_author_bad, "xyldara-xyr: package signature is not valid for any trusted key")
                and has_output_line(xyr_author_bad, "revoked_key_rc=4")
            )
            xyr_author_user_ok = (
                has_output_line(xyr_author_user, "XYR_KEYGEN private=/tmp/xyldara-author/user.pem public=/tmp/xyldara-author/user.pub.pem")
                and has_output_line(xyr_author_user, "user_keygen_rc=0")
                and has_output_line(xyr_author_user, "user_pack_rc=0")
                and re.search(r"^XYR_PACK_OK id=org\.xyldara\.xyr-userpack version=0\.1\.0 permissions=none signature=unsigned file=/tmp/xyldara-author/user\.xyldara sha256=[0-9a-f]{64}\r?$", xyr_author_user, re.M) is not None
                and has_output_line(xyr_author_user, "XYR_VERIFY_OK id=org.xyldara.xyr-userpack version=0.1.0 permissions=none signature=unsigned")
                and has_output_line(xyr_author_user, "user_verify_rc=0")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-userpack version=0\.1\.0 permissions=none signature=unsigned sandbox=bwrap pid=\d+\r?$", xyr_author_user, re.M) is not None
                and has_output_line(xyr_author_user, "XYR_USER_PACK id=org.xyldara.xyr-userpack signed=unsigned")
                and has_output_line(xyr_author_user, "user_run_rc=0")
                and has_output_line(xyr_author_user, "user_key=xyldara:xyldara 600")
                and has_output_line(xyr_author_user, "user_pub=xyldara:xyldara 644")
                and has_output_line(xyr_author_user, "user_pkg=xyldara:xyldara 644")
            )
            xyr_author_all_ok = xyr_author_ok and xyr_author_bad_ok and xyr_author_user_ok
            xyr_author_detail = (
                "XYR authoring CLI: keygen made an Ed25519 key pair (private 600, public 644, existing key not overwritten); "
                "pack built a signed package (6 entries: app/, app/bin/, app/bin/hello, files.sha256, manifest.sig, xyldara.json), "
                "verify trusted:author.pub.pem, run in the sandbox with storage (shadow=blocked, note persisted in the "
                "root:root 700 data dir); an unsigned package was rejected (exit 4) and ran with --allow-unsigned; pack rejected "
                "an unknown permission (exit 2), a missing entry, a missing app/ directory, a symlink in app/, and an invalid id "
                "(exit 3); removing the trusted key made verify fail (exit 4); xyldara packed and ran an unsigned package "
                "(user key 600, public key and package 644)"
                if xyr_author_all_ok else
                f"XYR authoring mismatch: root={xyr_author_ok} bad={xyr_author_bad_ok} user={xyr_author_user_ok}; "
                f"pack={has_output_line(xyr_author, 'pack_rc=0')} verify={has_output_line(xyr_author, 'verify_rc=0')} "
                f"run={has_output_line(xyr_author, 'run_rc=0')} open_verify={has_output_line(xyr_author, 'open_verify_rc=0')} "
                f"user_pack={has_output_line(xyr_author_user, 'user_pack_rc=0')}")
            check(names[77], xyr_author_all_ok, xyr_author_detail)

            # ---- Login manager: login screen on tty1 (labwc + ext-session-lock). ----
            login_ppm = artifacts / "xyldara-login.ppm"
            login_png = artifacts / "xyldara-login.png"
            login_ok = False
            login_stats = None
            login_detail = "login screen marker missing"
            # Coordinates on the 1280x800 login screen: password field center
            # (640, LOGIN_FIELD_Y) and the centers of the two session-picker
            # chips, root (left, selected by default) and xyldara (right).
            LOGIN_FIELD_Y = 448
            LOGIN_CHIP_Y = 385
            # The right chip center is 640 + (gap + root-chip width) / 2, so it
            # does not move with the xyldara name length; the left (root) chip
            # moves left because the xyldara chip is wider than the old xyldara chip.
            LOGIN_ROOT_CHIP_X = 589
            LOGIN_XYLDARA_CHIP_X = 678
            login_ready = wait_journal_count("XYLDARA_LOGIN_READY version=0.7.0", 1, 60.0)
            if login_ready:
                time.sleep(1.0)
                lockproc_up = proc_running("xyldara-lockscreen")
                shell_early = proc_running("xyldara-shell")
                ready_line = run_cmd(
                    "echo; journalctl -b --no-pager 2>/dev/null | grep 'XYLDARA_LOGIN_READY version=0.7.0' | tail -n 1; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                picker_listed = ("accounts=root,xyldara" in ready_line and "user=root" in ready_line)
                live_label = "image=live" in ready_line
                shot = qmp_screendump(str(login_ppm)) and login_ppm.is_file()
                if shot:
                    try:
                        login_stats = ppm_stats(login_ppm)
                        ppm_to_png(login_ppm, login_png)
                        login_ok = (
                            lockproc_up and not shell_early and picker_listed and live_label
                            and login_stats["width"] >= 800 and login_stats["height"] >= 600
                            and login_stats["lit_ratio"] >= 0.08
                            and login_stats["accent_ratio"] >= 0.0004
                            and login_stats["bright_ratio"] >= 0.003
                            and login_png.stat().st_size > 8000
                        )
                        login_detail = (
                            f"login screen rendered ({login_stats['width']}x{login_stats['height']}, "
                            f"lit={login_stats['lit_ratio']:.2%}, accent={login_stats['accent_ratio']:.2%}), "
                            f"xyldara-lockscreen running, xyldara-shell not started, "
                            f"session picker accounts=root,xyldara, live image label (image=live)"
                        )
                    except Exception as exc:  # noqa: BLE001
                        login_detail = f"screendump error: {exc}"
                else:
                    login_detail = "screendump failed"
            check(names[8], login_ok,
                  login_detail if login_ok else f"login screen failed ({login_detail})")

            # Wrong password: typing is ignored until the password field is
            # clicked (the lock surface starts with the field focused; a click
            # outside unfocuses it, a click on the field focuses it again).
            login_reject_ok = False
            login_reject_detail = "login screen not ready"
            login_fail_base = journal_count("XYLDARA_LOGIN_FAILED") if login_ok else 0
            if login_ok:
                qmp_key("f10")  # labwc keybinds must not act behind the login screen
                time.sleep(0.4)
                qmp_mouse(200, 620)  # click outside the password field
                time.sleep(0.6)
                unfocused_ppm = artifacts / "xyldara-login-unfocused.ppm"
                unfocused_png = artifacts / "xyldara-login-unfocused.png"
                unfocus_ok, unfocus_diff = grab(unfocused_ppm, unfocused_png, login_ppm, 0.0005)
                qmp_type("wrong")  # must be ignored while the field is unfocused
                qmp_key("ret")
                time.sleep(1.2)
                ignored = (
                    journal_count("XYLDARA_LOGIN_FAILED") == login_fail_base
                    and proc_running("xyldara-lockscreen") and not proc_running("xyldara-shell")
                )
                qmp_mouse(640, LOGIN_FIELD_Y)  # click the password field to focus it
                time.sleep(0.6)
                focused_ppm = artifacts / "xyldara-login-focused.ppm"
                focused_png = artifacts / "xyldara-login-focused.png"
                focus_ok, focus_diff = grab(focused_ppm, focused_png, unfocused_ppm, 0.0005)
                qmp_type("wrong")
                qmp_key("ret")
                failed = wait_journal_count("XYLDARA_LOGIN_FAILED", login_fail_base + 1, 12.0)
                time.sleep(0.5)
                still_locked = proc_running("xyldara-lockscreen") and not proc_running("xyldara-shell")
                err_ppm = artifacts / "xyldara-login-error.ppm"
                err_png = artifacts / "xyldara-login-error.png"
                err_ok = False
                err_diff = 0.0
                if failed and still_locked:
                    err_ok, err_diff = grab(err_ppm, err_png, login_ppm, 0.0005)
                login_reject_ok = unfocus_ok and ignored and focus_ok and failed and still_locked and err_ok
                login_reject_detail = (
                    f"click outside unfocused the field (diff {unfocus_diff:.2%}), typing ignored={ignored}, "
                    f"click on field focused it (diff {focus_diff:.2%}); wrong password rejected by PAM, "
                    f"login screen stayed up, error shown (diff {err_diff:.2%})"
                )
            check(names[9], login_reject_ok,
                  login_reject_detail if login_reject_ok else f"login rejection failed ({login_reject_detail})")

            # Session picker: a mouse click on the xyldara chip selects xyldara and
            # focuses the password field. PAM is then asked for xyldara: root's
            # password is rejected, and xyldara's own password signs in and starts
            # the desktop session as xyldara.
            xyldara_login_ok = False
            xyldara_login_detail = "login screen not ready"
            xyldara_fail_base = journal_count("XYLDARA_LOGIN_FAILED") if login_ok else 0
            if login_ok:
                xyldara_success_base = journal_count("XYLDARA_LOGIN_SUCCESS")
                qmp_mouse(LOGIN_XYLDARA_CHIP_X, LOGIN_CHIP_Y)  # click the "xyldara" chip
                time.sleep(0.6)
                sel_ppm = artifacts / "xyldara-login-xyldara.ppm"
                sel_png = artifacts / "xyldara-login-xyldara.png"
                sel_ok, sel_diff = grab(sel_ppm, sel_png, err_ppm, 0.0005)
                qmp_type("xyldara")  # root's password must not sign in as xyldara
                qmp_key("ret")
                root_pw_rejected = wait_journal_count("XYLDARA_LOGIN_FAILED", xyldara_fail_base + 1, 12.0)
                time.sleep(0.4)
                still_locked = proc_running("xyldara-lockscreen") and not proc_running("xyldara-shell")
                fail_line = run_cmd(
                    "echo; journalctl -b --no-pager 2>/dev/null | grep 'XYLDARA_LOGIN_FAILED' | tail -n 1; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                failed_for_xyldara = ("user=xyldara" in fail_line and "mode=login" in fail_line)
                err2_ppm = artifacts / "xyldara-login-xyldara-error.ppm"
                err2_png = artifacts / "xyldara-login-xyldara-error.png"
                err2_ok = False
                err2_diff = 0.0
                if root_pw_rejected and still_locked:
                    err2_ok, err2_diff = grab(err2_ppm, err2_png, sel_ppm, 0.0005)
                qmp_mouse(640, LOGIN_FIELD_Y)  # click xyldara's password field
                time.sleep(0.5)
                qmp_type("xyldarauser")
                qmp_key("ret")
                signed_xyldara = wait_journal_count("XYLDARA_LOGIN_SUCCESS", xyldara_success_base + 1, 12.0)
                greeter_gone = wait_gone("xyldara-lockscreen", 10.0) if signed_xyldara else False
                xyldara_user_line = run_cmd(
                    "echo; journalctl -b --no-pager 2>/dev/null | grep 'XYLDARA_SESSION_USER' | tail -n 1; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                ok_line = run_cmd(
                    "echo; journalctl -b --no-pager 2>/dev/null | grep 'XYLDARA_LOGIN_SUCCESS' | tail -n 1; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                signed_for_xyldara = "user=xyldara" in ok_line and "user=xyldara uid=1000" in xyldara_user_line
                xyldara_login_ok = (
                    sel_ok and root_pw_rejected and failed_for_xyldara and still_locked and err2_ok
                    and signed_xyldara and signed_for_xyldara and greeter_gone
                )
                xyldara_login_detail = (
                    f"clicked the xyldara chip in the session picker (diff {sel_diff:.2%} vs root login screen), "
                    f"PAM rejected root's password for xyldara (error diff {err2_diff:.2%}, failed user=xyldara), "
                    f"xyldara's own password signed in (user=xyldara), xyldara-login switched to xyldara (uid 1000), greeter exited"
                )
            check(names[10], xyldara_login_ok,
                  xyldara_login_detail if xyldara_login_ok else f"xyldara picker sign-in failed ({xyldara_login_detail})")

            # The xyldara desktop runs as the selected account: labwc, xyldara-shell,
            # PipeWire and WirePlumber are owned by xyldara, with xyldara's HOME, user
            # environment and its own runtime directory /run/user/1000.
            xyldara_desktop_ok = False
            xyldara_desktop_detail = "xyldara sign-in not reached"
            if xyldara_login_ok:
                xyldara_poll_deadline = time.monotonic() + 60.0
                xyldara_procs = ""
                xyldara_ready = False
                while time.monotonic() < xyldara_poll_deadline:
                    xyldara_procs = run_cmd(
                        "echo; "
                        "echo labwc=$(ps -eo user=,comm= | awk '$2==\"labwc\"{print $1}' | sort -u | tr '\\n' ','); "
                        "echo shell=$(ps -eo user=,comm= | awk '$2==\"xyldara-shell\"{print $1}' | sort -u | tr '\\n' ','); "
                        "echo pw=$(ps -eo user=,comm= | awk '$2==\"pipewire\"{print $1}' | sort -u | tr '\\n' ','); "
                        "echo wp=$(ps -eo user=,comm= | awk '$2==\"wireplumber\"{print $1}' | sort -u | tr '\\n' ','); "
                        "pid=$(pgrep -u xyldara -x xyldara-shell | head -n 1); "
                        "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(HOME|USER|LOGNAME|XDG_RUNTIME_DIR)='; fi; "
                        "stat -c 'runtime=%U:%G %a' /run/user/1000 2>/dev/null || echo runtime=missing; "
                        "journalctl -b -t xyldara-shell --no-pager 2>/dev/null | grep -q 'XYLDARA_SHELL_READY version=0.7.0' && echo shell_marker=yes || echo shell_marker=no; "
                        "echo XYLDARA_END",
                        "XYLDARA_END", timeout=10.0)
                    xyldara_ready = (
                        has_output_line(xyldara_procs, "labwc=xyldara,")
                        and has_output_line(xyldara_procs, "shell=xyldara,")
                        and has_output_line(xyldara_procs, "pw=xyldara,")
                        and has_output_line(xyldara_procs, "wp=xyldara,")
                        and has_output_line(xyldara_procs, "HOME=/home/xyldara")
                        and has_output_line(xyldara_procs, "USER=xyldara")
                        and has_output_line(xyldara_procs, "LOGNAME=xyldara")
                        and has_output_line(xyldara_procs, "XDG_RUNTIME_DIR=/run/user/1000")
                        and has_output_line(xyldara_procs, "runtime=xyldara:xyldara 700")
                        and has_output_line(xyldara_procs, "shell_marker=yes")
                    )
                    if xyldara_ready:
                        break
                    time.sleep(1.0)
                time.sleep(1.0)
                xyldara_desk_ppm = artifacts / "xyldara-desktop-xyldara.ppm"
                xyldara_desk_png = artifacts / "xyldara-desktop-xyldara.png"
                xyldara_desk_ok = False
                xyldara_stats = None
                if qmp_screendump(str(xyldara_desk_ppm)) and xyldara_desk_ppm.is_file():
                    ppm_to_png(xyldara_desk_ppm, xyldara_desk_png)
                    xyldara_stats = ppm_stats(xyldara_desk_ppm)
                    xyldara_desk_ok = (
                        xyldara_stats["width"] >= 800 and xyldara_stats["height"] >= 600
                        and xyldara_stats["lit_ratio"] >= 0.08
                        and xyldara_stats["accent_ratio"] >= 0.0004
                        and xyldara_desk_png.stat().st_size > 8000
                    )
                xyldara_desktop_ok = xyldara_ready and xyldara_desk_ok
                xyldara_desktop_detail = (
                    f"xyldara session processes owned by xyldara (labwc, xyldara-shell, pipewire, wireplumber), "
                    f"HOME=/home/xyldara, XDG_RUNTIME_DIR=/run/user/1000 (mode 700), xyldara desktop "
                    f"{xyldara_stats['width']}x{xyldara_stats['height']} lit={xyldara_stats['lit_ratio']:.2%} "
                    f"(saved as xyldara-desktop-xyldara.png)")
            check(names[11], xyldara_desktop_ok,
                  xyldara_desktop_detail if xyldara_desktop_ok else f"xyldara desktop session failed ({xyldara_desktop_detail})")

            # Xyldara Runtime (XYR) on the xyldara desktop: the signed Qt Quick
            # sample package runs as xyldara with the xyldara session's Wayland
            # socket (/run/user/1000, wayland-0). XYR binds that socket into the
            # sandbox as /run/xyr/wayland-0 (graphics permission) and the sample
            # opens a xyldara-owned labwc window; Alt+F4 closes it again.
            xyr_u_gui_ok = False
            xyr_u_gui_detail = "xyldara desktop not ready"
            if xyldara_desktop_ok:
                u_start = len(text())
                send("echo; runuser -l xyldara -c 'XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 "
                     "QT_QUICK_BACKEND=software /usr/local/bin/xyldara-xyr run "
                     "/usr/share/xyldara/apps/xyldara-xyr-sample.xyldara' & echo XYLDARA_XYR_USER_BG")
                u_ready = wait_for("XYR_SAMPLE_READY id=org.xyldara.xyr-sample version=0.1.0 platform=wayland", 25.0, u_start)
                u_proc = wait_proc("xyldara-xyr-sample", 8.0) if u_ready else False
                time.sleep(1.8 if u_ready else 0.2)
                u_ppm = artifacts / "xyldara-xyr-sample-xyldara.ppm"
                u_png = artifacts / "xyldara-xyr-sample-xyldara.png"
                u_shot = qmp_screendump(str(u_ppm)) and u_ppm.is_file()
                u_diff = 1.0
                if u_shot:
                    ppm_to_png(u_ppm, u_png)
                    try:
                        u_diff = ppm_diff_ratio(xyldara_desk_ppm, u_ppm)
                    except Exception:  # noqa: BLE001
                        u_diff = 1.0
                u_env = ""
                if u_proc:
                    u_env = strip_ansi(run_cmd(
                        "echo; pid=$(pgrep -f '^([^ ]*/)?xyldara-xyr-sample( |$)' | head -n 1); "
                        "if [ -n \"$pid\" ]; then echo \"xyr_sample_user=$(stat -c %U /proc/$pid)\"; "
                        "tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(XYR_[A-Z_]+|WAYLAND_DISPLAY|XDG_RUNTIME_DIR|HOME|QT_QPA_PLATFORM|QT_QUICK_BACKEND)=' | sort; fi; "
                        "ppid=$(pgrep -f '^([^ ]*/)?xyldara-xyr( |$)' | head -n 1); "
                        "[ -n \"$ppid\" ] && echo \"xyr_parent_user=$(stat -c %U /proc/$ppid)\"; "
                        "echo XYLDARA_END", "XYLDARA_END", timeout=6.0))
                u_env_ok = (
                    has_output_line(u_env, "xyr_sample_user=xyldara")
                    and has_output_line(u_env, "xyr_parent_user=xyldara")
                    and has_output_line(u_env, "HOME=/home/app")
                    and has_output_line(u_env, "QT_QPA_PLATFORM=wayland")
                    and has_output_line(u_env, "QT_QUICK_BACKEND=software")
                    and has_output_line(u_env, "WAYLAND_DISPLAY=/run/xyr/wayland-0")
                    and has_output_line(u_env, "XDG_RUNTIME_DIR=/run/xyr")
                    and has_output_line(u_env, "XYR_APP_ID=org.xyldara.xyr-sample")
                    and has_output_line(u_env, "XYR_APP_NAME=XYR Sample")
                    and has_output_line(u_env, "XYR_APP_VERSION=0.1.0")
                    and has_output_line(u_env, "XYR_PERMISSIONS=graphics")
                    and has_output_line(u_env, "XYR_SANDBOX=1")
                    and has_output_line(u_env, "XYR_SIGNED=trusted")
                )
                u_gone = False
                u_xyr_gone = False
                u_back_diff = 1.0
                if u_ready:
                    qmp_key("alt", "f4")
                    u_gone = wait_gone("xyldara-xyr-sample", 8.0)
                    u_xyr_gone = wait_gone("xyldara-xyr", 8.0)
                    if not (u_gone and u_xyr_gone):
                        run_cmd("echo; pkill -x xyldara-xyr; sleep 1; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                    time.sleep(1.2)
                    u_back_ppm = artifacts / "xyldara-xyr-desktop-xyldara-back.ppm"
                    if qmp_screendump(str(u_back_ppm)) and u_back_ppm.is_file():
                        try:
                            u_back_diff = ppm_diff_ratio(xyldara_desk_ppm, u_back_ppm)
                        except Exception:  # noqa: BLE001
                            u_back_diff = 1.0
                u_png_ok = u_shot and u_png.is_file() and u_png.stat().st_size > 8000
                xyr_u_gui_ok = (u_ready and u_proc and u_shot and u_png_ok and u_diff >= 0.05 and u_env_ok
                                and u_gone and u_xyr_gone and u_back_diff < 0.02)
                if xyr_u_gui_ok:
                    xyr_u_gui_detail = (
                        f"XYR sample window on the xyldara desktop from the non-root xyldara session: ready marker seen, "
                        f"window diff {u_diff:.1%} vs xyldara desktop (saved as xyldara-xyr-sample-xyldara.png); "
                        f"xyldara-owned sample and xyldara-xyr processes, sandbox env HOME=/home/app, "
                        f"WAYLAND_DISPLAY=/run/xyr/wayland-0, XYR_PERMISSIONS=graphics, XYR_SIGNED=trusted; "
                        f"Alt+F4 closed the app and returned to the xyldara desktop (diff {u_back_diff:.1%})")
                else:
                    xyr_u_gui_detail = (
                        f"ready={u_ready} proc={u_proc} shot={u_shot} diff={u_diff:.1%} env_ok={u_env_ok} "
                        f"gone={u_gone} xyr_gone={u_xyr_gone} back_diff={u_back_diff:.1%}; "
                        f"user_owner={has_output_line(u_env, 'xyr_sample_user=xyldara')}")
            check(names[76], xyr_u_gui_ok,
                  xyr_u_gui_detail if xyr_u_gui_ok else f"XYR xyldara desktop run failed ({xyr_u_gui_detail})")

            # Per-user Settings in the xyldara session (multi-user login): Xyldara
            # Settings started from the xyldara desktop runs as xyldara. Personal
            # settings (top-bar clock format, keyboard layout, network proxy)
            # are saved under /home/xyldara/.config/xyldara and the root-owned /etc
            # files stay untouched; the xyldara shell follows the xyldara clock.
            # System-wide controls (computer name, time zone, language) refuse
            # with a clear message. Audio and display use xyldara's own session
            # through its runtime directory and Wayland socket.
            XYLDARA_SIDEBAR_X = 236
            XYLDARA_CLOCK_BOX = (1090, 6, 1172, 46)
            XYLDARA_PILL_BOX = (900, 8, 1110, 44)
            xyldara_settings_ok = False
            xyldara_settings_detail = "xyldara desktop not reached"
            xyldara_base_clock = -1
            xyldara_base_pill = -1
            if xyldara_login_ok and xyldara_desktop_ok:
                def xyldara_cli(cmd: str, timeout: float = 12.0) -> str:
                    return strip_ansi(run_cmd(
                        "echo; runuser -l xyldara -c '" + cmd + "'; echo XYLDARA_END",
                        "XYLDARA_END", timeout=timeout))

                def xyldara_shot(ppm: Path, png: Path) -> bool:
                    shot_ok = qmp_screendump(str(ppm)) and ppm.is_file()
                    if shot_ok:
                        ppm_to_png(ppm, png)
                    return shot_ok and png.stat().st_size > 8000

                xyldara_base_clock = bright_pixels(xyldara_desk_ppm, *XYLDARA_CLOCK_BOX)
                xyldara_base_pill = left_bright_x(xyldara_desk_ppm, *XYLDARA_PILL_BOX)

                # CLI as xyldara: per-user mode, system-wide actions refused.
                ys0_out = xyldara_cli("xyldara-control --system-json")
                ys0 = extract_json(ys0_out)
                ys0 = ys0 if isinstance(ys0, dict) else {}
                ys_peruser_ok = (
                    ys0.get("perUser") is True and ys0.get("keyboard") == "us"
                    and ys0.get("proxy") == "" and ys0.get("timezone") == "UTC"
                )
                yd_out = xyldara_cli(
                    "xyldara-control --system-action set-hostname xyldara-nope; echo hostrc=$?; "
                    "xyldara-control --system-action set-timezone Europe/Berlin; echo tzrc=$?; "
                    "xyldara-control --system-action set-locale de_DE.UTF-8; echo locrc=$?; "
                    "echo host=$(cat /proc/sys/kernel/hostname); "
                    "echo tz=$(timedatectl show -p Timezone --value); "
                    "echo lang=$(awk \"/^LANG=de_DE/{n++} END{print n+0}\" /etc/locale.conf 2>/dev/null || echo 0); "
                    "echo etcmap=$(awk \"/^KEYMAP=de$/{n++} END{print n+0}\" /etc/vconsole.conf 2>/dev/null || echo 0)")
                yd_ok = (
                    has_output_line(yd_out, "System-wide changes need the root account.")
                    and has_output_line(yd_out, "hostrc=1") and has_output_line(yd_out, "tzrc=1")
                    and has_output_line(yd_out, "locrc=1")
                    and has_output_line(yd_out, "host=xyldara-live") and has_output_line(yd_out, "tz=UTC")
                    and has_output_line(yd_out, "lang=0") and has_output_line(yd_out, "etcmap=0")
                )

                # Open Xyldara Control from the Start launcher in the xyldara desktop.
                qmp_key("f10")
                time.sleep(1.0)
                qmp_key("ret")
                time.sleep(2.5)
                ys_owner = ""
                ys_open_ok = False
                ys_open_deadline = time.monotonic() + 20.0
                while time.monotonic() < ys_open_deadline:
                    ys_owner = strip_ansi(run_cmd(
                        "echo; u=$(ps -eo user=,comm= | awk '$2==\"xyldara-control\"{print $1}' | sort -u | tr '\\n' ','); "
                        "echo ys_owner=$u; echo XYLDARA_END", "XYLDARA_END", timeout=6.0))
                    if has_output_line(ys_owner, "ys_owner=xyldara,"):
                        ys_open_ok = True
                        break
                    time.sleep(0.8)
                ys_sys_ppm = artifacts / "xyldara-control-xyldara-system.ppm"
                ys_sys_png = artifacts / "xyldara-control-xyldara-system.png"
                ys_sys_shot = xyldara_shot(ys_sys_ppm, ys_sys_png) if ys_open_ok else False
                ys_open_diff = (ppm_diff_ratio(xyldara_desk_ppm, ys_sys_ppm)
                                if (ys_sys_shot and xyldara_desk_ppm.is_file()) else 0.0)

                # System pane: Deutsch keyboard chip -> per-user keyboard.conf.
                XYLDARA_KB_CHIP_DE = (499, 591)
                XYLDARA_KB_MSG_BOX = (360, 604, 900, 626)
                ys_kb_ppm = artifacts / "xyldara-control-xyldara-keyboard.ppm"
                ys_kb_png = artifacts / "xyldara-control-xyldara-keyboard.png"
                xyldara_kb_ok = False
                ys_kb_out = ""
                if ys_sys_shot:
                    qmp_mouse(*XYLDARA_KB_CHIP_DE)
                    time.sleep(1.8)
                    ys_kb_shot = xyldara_shot(ys_kb_ppm, ys_kb_png)
                    ys_kb_green = color_pixels(ys_kb_ppm, *XYLDARA_KB_MSG_BOX, "green") if ys_kb_shot else -1
                    ys_kb_diff = (ppm_diff_ratio(ys_sys_ppm, ys_kb_ppm)
                                  if (ys_kb_shot and ys_sys_ppm.is_file()) else 0.0)
                    ykbd_plain = strip_ansi(run_cmd(
                        "echo; echo ykbd=$(grep -c '^layout=de$' /home/xyldara/.config/xyldara/keyboard.conf 2>/dev/null); "
                        "echo ykowner=$(stat -c '%U:%G' /home/xyldara/.config/xyldara/keyboard.conf 2>/dev/null); "
                        "echo etcmap=$(grep -c '^KEYMAP=de$' /etc/vconsole.conf 2>/dev/null || true); echo XYLDARA_END",
                        "XYLDARA_END", timeout=8.0))
                    ykj_out = xyldara_cli("xyldara-control --system-json")
                    ykj = extract_json(ykj_out)
                    ykj = ykj if isinstance(ykj, dict) else {}
                    xyldara_kb_ok = (
                        ys_kb_shot and ys_kb_green >= 10 and ys_kb_diff >= 0.0005
                        and has_output_line(ykbd_plain, "ykbd=1")
                        and has_output_line(ykbd_plain, "ykowner=xyldara:xyldara")
                        and has_output_line(ykbd_plain, "etcmap=0")
                        and ykj.get("keyboard") == "de" and ykj.get("perUser") is True
                    )
                    ys_kb_out = (f"Deutsch chip click -> /home/xyldara/.config/xyldara/keyboard.conf "
                                 f"layout=de (xyldara:xyldara), /etc/vconsole.conf KEYMAP=de lines 0, "
                                 f"JSON keyboard {ykj.get('keyboard')!r}, green message pixels {ys_kb_green}, "
                                 f"UI diff {ys_kb_diff:.2%}")

                # System pane: network proxy field + Apply -> per-user proxy.conf.
                XYLDARA_PROXY_SCROLL_TO = (700, 450)
                XYLDARA_PROXY_FIELD = (495, 408)
                XYLDARA_PROXY_APPLY = (670, 408)
                XYLDARA_PROXY_MSG_BOX = (360, 432, 900, 452)
                ys_px_ppm = artifacts / "xyldara-control-xyldara-proxy.ppm"
                ys_px_png = artifacts / "xyldara-control-xyldara-proxy.png"
                xyldara_px_ok = False
                ys_px_out = ""
                if xyldara_kb_ok:
                    qmp_pointer(*XYLDARA_PROXY_SCROLL_TO)
                    qmp_wheel(4)
                    time.sleep(0.9)
                    qmp_mouse(*XYLDARA_PROXY_FIELD)
                    time.sleep(0.5)
                    qmp_key("ctrl", "a")
                    time.sleep(0.25)
                    qmp_type("proxy.lab:8080")
                    time.sleep(0.5)
                    qmp_mouse(*XYLDARA_PROXY_APPLY)
                    time.sleep(1.6)
                    ys_px_shot = xyldara_shot(ys_px_ppm, ys_px_png)
                    ys_px_green = color_pixels(ys_px_ppm, *XYLDARA_PROXY_MSG_BOX, "green") if ys_px_shot else -1
                    ys_px_diff = (ppm_diff_ratio(ys_kb_ppm, ys_px_ppm)
                                  if (ys_px_shot and ys_kb_ppm.is_file()) else 0.0)
                    ys_px_file = strip_ansi(run_cmd(
                        "echo; echo ypconf=$(grep -c '^http_proxy=http://proxy.lab:8080$' /home/xyldara/.config/xyldara/proxy.conf 2>/dev/null); "
                        "echo ypsconf=$(grep -c '^https_proxy=http://proxy.lab:8080$' /home/xyldara/.config/xyldara/proxy.conf 2>/dev/null); "
                        "echo etcpx=$(test -e /etc/xyldara/proxy.conf && echo yes || echo no); "
                        "echo profpx=$(test -e /etc/profile.d/xyldara-proxy.sh && echo yes || echo no); "
                        "echo pxpwn=$(stat -c '%U:%G' /home/xyldara/.config/xyldara/proxy.conf 2>/dev/null); echo XYLDARA_END",
                        "XYLDARA_END", timeout=8.0))
                    ypj_out = xyldara_cli("xyldara-control --system-json")
                    ypj = extract_json(ypj_out)
                    ypj = ypj if isinstance(ypj, dict) else {}
                    ypn_out = xyldara_cli("xyldara-control --system-action set-proxy ftp://proxy.lab:8080; echo r1=$?; "
                                      "xyldara-control --system-action set-proxy; echo r2=$?")
                    ypj2_out = xyldara_cli("xyldara-control --system-json")
                    ypj2 = extract_json(ypj2_out)
                    ypj2 = ypj2 if isinstance(ypj2, dict) else {}
                    xyldara_px_ok = (
                        ys_px_shot and ys_px_green >= 10 and ys_px_diff >= 0.0005
                        and has_output_line(ys_px_file, "ypconf=1") and has_output_line(ys_px_file, "ypsconf=1")
                        and has_output_line(ys_px_file, "etcpx=no") and has_output_line(ys_px_file, "profpx=no")
                        and has_output_line(ys_px_file, "pxpwn=xyldara:xyldara")
                        and ypj.get("proxy") == "http://proxy.lab:8080"
                        and has_output_line(ypn_out, "r1=1") and has_output_line(ypn_out, "r2=1")
                        and ypj2.get("proxy") == "http://proxy.lab:8080"
                    )
                    ys_px_out = (f"proxy field + Apply click -> /home/xyldara/.config/xyldara/proxy.conf "
                                 f"http_proxy/https_proxy=http://proxy.lab:8080 (xyldara:xyldara), /etc/xyldara/proxy.conf "
                                 f"and /etc/profile.d/xyldara-proxy.sh not written, JSON proxy "
                                 f"{ypj.get('proxy')!r}, green pixels {ys_px_green}, UI diff {ys_px_diff:.2%}; "
                                 f"CLI rejects ftp:// and empty: {'ok' if (has_output_line(ypn_out, 'r1=1') and has_output_line(ypn_out, 'r2=1')) else 'failed'}")

                # Display pane: 24-hour clock button -> per-user display.conf
                # and the xyldara shell top bar clock switches to 12-hour format.
                ys_ck_ppm = artifacts / "xyldara-control-xyldara-clock.ppm"
                ys_ck_png = artifacts / "xyldara-control-xyldara-clock.png"
                xyldara_ck_ok = False
                ys_ck_out = ""
                ys_after_shot = False
                ys_after_diff = 1.0
                ys_closed_ok = False
                if xyldara_px_ok:
                    qmp_mouse(XYLDARA_SIDEBAR_X, 386)  # Display row in the Settings sidebar
                    time.sleep(1.1)
                    qmp_mouse(442, 572)  # 24-hour clock button in the TOP BAR CLOCK card
                    time.sleep(2.3)
                    ys_ck_shot = xyldara_shot(ys_ck_ppm, ys_ck_png)
                    ys_ck_clock = bright_pixels(ys_ck_ppm, *XYLDARA_CLOCK_BOX) if ys_ck_shot else -1
                    ys_ck_pill = left_bright_x(ys_ck_ppm, *XYLDARA_PILL_BOX) if ys_ck_shot else -1
                    ys_ck_file = strip_ansi(run_cmd(
                        "echo; echo yd24=$(grep -c '^clock24=0$' /home/xyldara/.config/xyldara/display.conf 2>/dev/null); "
                        "echo ydsec=$(grep -c '^clock_seconds=0$' /home/xyldara/.config/xyldara/display.conf 2>/dev/null); "
                        "echo etc24=$(awk '/^clock24=0$/{n++} END{print n+0}' /etc/xyldara/display.conf 2>/dev/null || echo 0); "
                        "echo ydown=$(stat -c '%U:%G' /home/xyldara/.config/xyldara/display.conf 2>/dev/null); echo XYLDARA_END",
                        "XYLDARA_END", timeout=8.0))
                    ydj_out = xyldara_cli("xyldara-control --display-json")
                    ydj = extract_json(ydj_out)
                    ydj = ydj if isinstance(ydj, dict) else {}
                    # The clock box brightness depends on the date text width
                    # ("Thu 31 Dec" vs "Fri 1 Jan" shifts the clock and pill),
                    # so the pill left edge and the top bar pixel changes prove
                    # the wider 12-hour clock; the box count is a sanity check.
                    ys_ck_changed = (changed_pixels(xyldara_desk_ppm, ys_ck_ppm, 1000, 6, 1279, 46)
                                     if (ys_ck_shot and xyldara_desk_ppm.is_file()) else -1)
                    xyldara_ck_ok = (
                        ys_ck_shot and ys_ck_clock >= 150 and ys_ck_changed >= 60
                        and ys_ck_pill >= 0 and xyldara_base_pill >= 0 and ys_ck_pill <= xyldara_base_pill - 15
                        and has_output_line(ys_ck_file, "yd24=1") and has_output_line(ys_ck_file, "ydsec=1")
                        and has_output_line(ys_ck_file, "etc24=0")
                        and has_output_line(ys_ck_file, "ydown=xyldara:xyldara")
                        and ydj.get("clock24") is False and ydj.get("perUser") is True
                        and ydj.get("path") == "/home/xyldara/.config/xyldara/display.conf"
                    )
                    ys_ck_out = (f"Display 24-hour click -> xyldara-shell top bar clock "
                                 f"{xyldara_base_clock} -> {ys_ck_clock} bright pixels, pill x "
                                 f"{xyldara_base_pill} -> {ys_ck_pill}, top bar changed pixels "
                                 f"{ys_ck_changed}, /home/xyldara/.config/xyldara/display.conf "
                                 f"clock24=0 (xyldara:xyldara), /etc/xyldara/display.conf clock24=0 lines 0, "
                                 f"JSON clock24={ydj.get('clock24')}, path {ydj.get('path')!r}")
                    # Keep xyldara's 12-hour clock (the second xyldara sign-in checks
                    # it) and close the window.
                    qmp_key("alt", "f4")
                    time.sleep(1.2)
                    ys_after_ppm = artifacts / "xyldara-desktop-xyldara-after-settings.ppm"
                    ys_after_png = artifacts / "xyldara-desktop-xyldara-after-settings.png"
                    ys_after_shot = xyldara_shot(ys_after_ppm, ys_after_png)
                    ys_after_diff = (ppm_diff_ratio(xyldara_desk_ppm, ys_after_ppm)
                                     if ys_after_shot else 1.0)
                    yd24c = strip_ansi(run_cmd(
                        "echo; echo yd24c=$(grep -c '^clock24=0$' /home/xyldara/.config/xyldara/display.conf 2>/dev/null); echo XYLDARA_END",
                        "XYLDARA_END", timeout=6.0))
                    ys_closed_ok = (
                        ys_after_shot and not proc_running("xyldara-control")
                        and ys_after_diff < 0.01 and has_output_line(yd24c, "yd24c=1")
                    )

                # Audio and display facts as xyldara (xyldara's own PipeWire session
                # and xyldara's labwc Wayland socket).
                ya_out = xyldara_cli("XDG_RUNTIME_DIR=/run/user/1000 "
                                 "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus "
                                 "xyldara-control --audio-json")
                ya = extract_json(ya_out)
                ya = ya if isinstance(ya, dict) else {}
                ya_input = ya.get("input") if isinstance(ya.get("input"), dict) else {}
                ya_ok = (
                    ya.get("available") is True and bool(ya.get("outputs"))
                    and ya_input.get("available") is True
                )
                ydisp_out = xyldara_cli("XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 "
                                    "xyldara-control --display-json")
                ydisp = extract_json(ydisp_out)
                ydisp_o = (ydisp.get("output") if isinstance(ydisp, dict) else None)
                ydisp_o = ydisp_o if isinstance(ydisp_o, dict) else {}
                ydisp_ok = (
                    ydisp_o.get("available") is True
                    and ydisp_o.get("width") == 1280 and ydisp_o.get("height") == 800
                    and ydisp_o.get("scale") == 1.0
                )

                xyldara_settings_ok = (
                    ys_peruser_ok and yd_ok and ys_open_ok and ys_sys_shot and ys_open_diff >= 0.10
                    and xyldara_kb_ok and xyldara_px_ok and xyldara_ck_ok and ys_closed_ok and ya_ok and ydisp_ok
                )
                xyldara_settings_detail = (
                    f"Settings opened as xyldara from the Start launcher (window diff {ys_open_diff:.2%}, "
                    f"xyldara-control owner xyldara); CLI as xyldara: perUser={ys0.get('perUser')}, "
                    f"system-wide hostname/time zone/language refused (host still xyldara-live, tz UTC); "
                    f"{ys_kb_out}; {ys_px_out}; {ys_ck_out}; xyldara session audio available="
                    f"{ya.get('available')} outputs={len(ya.get('outputs') or [])}, "
                    f"wlr-randr display {ydisp_o.get('width')}x{ydisp_o.get('height')} "
                    f"scale {ydisp_o.get('scale')}; Alt+F4 closed Settings (desktop diff "
                    f"{ys_after_diff:.2%}); flags peruser={ys_peruser_ok} deny={yd_ok} "
                    f"open={ys_open_ok and ys_sys_shot and ys_open_diff >= 0.10} kb={xyldara_kb_ok} "
                    f"px={xyldara_px_ok} ck={xyldara_ck_ok} closed={ys_closed_ok} audio={ya_ok} "
                    f"disp={ydisp_ok}")
            check(names[12], xyldara_settings_ok,
                  xyldara_settings_detail if xyldara_settings_ok else f"per-user Settings in the xyldara session failed ({xyldara_settings_detail})")

            # Second xyldara sign-in: xyldara-session applies the per-user settings from
            # the first xyldara session: the proxy (http_proxy/https_proxy in the
            # xyldara session environment), the keyboard layout (XKB_DEFAULT_LAYOUT
            # in the user labwc environment file), and the xyldara shell clock
            # format. Ending the session returns to the login screen with no
            # xyldara process left.
            xyldara_reapply_ok = False
            xyldara_reapply_detail = "xyldara per-user settings check not passed"
            if xyldara_login_ok and xyldara_settings_ok:
                ready_base = journal_count("XYLDARA_LOGIN_READY version=0.7.0")
                end_base = journal_count("XYLDARA_SESSION_END")
                run_cmd("echo; pkill -TERM -u xyldara; sleep 0.3; echo XYLDARA_KILLED", "XYLDARA_KILLED", timeout=10.0)
                login_back = wait_journal_count(
                    "XYLDARA_LOGIN_READY version=0.7.0", ready_base + 1, 30.0)
                session_end = wait_journal_count("XYLDARA_SESSION_END user=xyldara", end_base + 1, 6.0) if login_back else False
                time.sleep(1.0)
                back_ppm = artifacts / "xyldara-login-returned.ppm"
                back_png = artifacts / "xyldara-login-returned.png"
                back_ok = False
                back_diff = 1.0
                if login_back and qmp_screendump(str(back_ppm)) and back_ppm.is_file():
                    ppm_to_png(back_ppm, back_png)
                    back_diff = ppm_diff_ratio(login_ppm, back_ppm)
                    back_ok = back_diff < 0.005 and back_png.stat().st_size > 8000
                xyldara_left = run_cmd("echo; pgrep -u xyldara -a || echo no_xyldara_procs; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                xyldara_gone = has_output_line(xyldara_left, "no_xyldara_procs")
                greeter_back = proc_running("xyldara-lockscreen") and not proc_running("xyldara-shell")
                first_logout_ok = login_back and session_end and back_ok and xyldara_gone and greeter_back

                xyldara2_ok = False
                second_shot = False
                xyldara2_clock = -1
                xyldara2_pill = -1
                xyldara2_top_changed = -1
                xyldara2_stats = None
                logout2_ok = False
                login_back2 = False
                xyldara2_env_out = ""
                if first_logout_ok:
                    xyldara2_success_base = journal_count("XYLDARA_LOGIN_SUCCESS")
                    qmp_mouse(LOGIN_XYLDARA_CHIP_X, LOGIN_CHIP_Y)
                    time.sleep(0.6)
                    second_ppm = artifacts / "xyldara-login-xyldara-second.ppm"
                    second_png = artifacts / "xyldara-login-xyldara-second.png"
                    second_shot = qmp_screendump(str(second_ppm)) and second_ppm.is_file()
                    if second_shot:
                        ppm_to_png(second_ppm, second_png)
                    qmp_mouse(640, LOGIN_FIELD_Y)
                    time.sleep(0.5)
                    qmp_type("xyldarauser")
                    qmp_key("ret")
                    xyldara2_signed = wait_journal_count("XYLDARA_LOGIN_SUCCESS", xyldara2_success_base + 1, 12.0)
                    xyldara2_ready = False
                    xyldara2_deadline = time.monotonic() + 60.0
                    while time.monotonic() < xyldara2_deadline and xyldara2_signed:
                        xyldara2_env_out = strip_ansi(run_cmd(
                            "echo; "
                            "echo shell=$(ps -eo user=,comm= | awk '$2==\"xyldara-shell\"{print $1}' | sort -u | tr '\\n' ','); "
                            "pid=$(pgrep -u xyldara -x xyldara-shell | head -n 1); "
                            "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(http_proxy|https_proxy|HTTP_PROXY|HTTPS_PROXY)='; fi; "
                            "echo labwc_env=$(grep -c '^XKB_DEFAULT_LAYOUT=de$' /home/xyldara/.config/labwc/environment 2>/dev/null || true); "
                            "echo XYLDARA_END",
                            "XYLDARA_END", timeout=10.0))
                        xyldara2_ready = (
                            has_output_line(xyldara2_env_out, "shell=xyldara,")
                            and has_output_line(xyldara2_env_out, "http_proxy=http://proxy.lab:8080")
                            and has_output_line(xyldara2_env_out, "https_proxy=http://proxy.lab:8080")
                            and has_output_line(xyldara2_env_out, "HTTP_PROXY=http://proxy.lab:8080")
                            and has_output_line(xyldara2_env_out, "HTTPS_PROXY=http://proxy.lab:8080")
                            and has_output_line(xyldara2_env_out, "labwc_env=1")
                        )
                        if xyldara2_ready:
                            break
                        time.sleep(1.0)
                    time.sleep(1.0)
                    xyldara2_desk_ppm = artifacts / "xyldara-desktop-xyldara-peruser.ppm"
                    xyldara2_desk_png = artifacts / "xyldara-desktop-xyldara-peruser.png"
                    xyldara2_desk_shot = qmp_screendump(str(xyldara2_desk_ppm)) and xyldara2_desk_ppm.is_file()
                    if xyldara2_desk_shot:
                        ppm_to_png(xyldara2_desk_ppm, xyldara2_desk_png)
                        xyldara2_stats = ppm_stats(xyldara2_desk_ppm)
                        xyldara2_clock = bright_pixels(xyldara2_desk_ppm, *XYLDARA_CLOCK_BOX)
                        xyldara2_pill = left_bright_x(xyldara2_desk_ppm, *XYLDARA_PILL_BOX)
                        xyldara2_top_changed = (changed_pixels(xyldara_desk_ppm, xyldara2_desk_ppm,
                                                              1000, 6, 1279, 46)
                                                if xyldara_desk_ppm.is_file() else -1)
                    xyldara2_ok = (
                        xyldara2_ready and xyldara2_desk_shot and xyldara2_desk_png.stat().st_size > 8000
                        and xyldara2_stats is not None
                        and xyldara2_stats["lit_ratio"] >= 0.08 and xyldara2_stats["accent_ratio"] >= 0.0004
                        and xyldara_base_clock >= 150 and xyldara2_clock >= 150
                        and xyldara_base_pill >= 0 and xyldara2_pill >= 0
                        and xyldara2_pill <= xyldara_base_pill - 15
                        and xyldara2_top_changed >= 60
                    )
                    # End the second xyldara session as well.
                    ready2_base = journal_count("XYLDARA_LOGIN_READY version=0.7.0")
                    end2_base = journal_count("XYLDARA_SESSION_END")
                    run_cmd("echo; pkill -TERM -u xyldara; sleep 0.3; echo XYLDARA_KILLED", "XYLDARA_KILLED", timeout=10.0)
                    login_back2 = wait_journal_count(
                        "XYLDARA_LOGIN_READY version=0.7.0", ready2_base + 1, 30.0)
                    session_end2 = wait_journal_count("XYLDARA_SESSION_END user=xyldara", end2_base + 1, 6.0) if login_back2 else False
                    time.sleep(1.0)
                    left2 = run_cmd("echo; pgrep -u xyldara -a || echo no_xyldara_procs; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                    logout2_ok = (
                        login_back2 and session_end2 and has_output_line(left2, "no_xyldara_procs")
                        and proc_running("xyldara-lockscreen") and not proc_running("xyldara-shell")
                    )
                xyldara2_size = (f"{xyldara2_stats['width']}x{xyldara2_stats['height']}" if xyldara2_stats else "n/a")
                xyldara_reapply_ok = first_logout_ok and xyldara2_ok and logout2_ok
                xyldara_reapply_detail = (
                    f"ended the xyldara session (XYLDARA_SESSION_END user=xyldara, login screen back diff "
                    f"{back_diff:.2%}, no xyldara process); clicked the xyldara chip and signed in again: "
                    f"xyldara-shell environment has http_proxy/https_proxy/HTTP_PROXY/HTTPS_PROXY="
                    f"{'http://proxy.lab:8080' if has_output_line(xyldara2_env_out, 'HTTPS_PROXY=http://proxy.lab:8080') else 'missing'}, "
                    f"user labwc environment XKB_DEFAULT_LAYOUT=de lines "
                    f"{'1' if has_output_line(xyldara2_env_out, 'labwc_env=1') else '0'}, xyldara desktop "
                    f"{xyldara2_size}, top bar clock {xyldara_base_clock} -> {xyldara2_clock} bright pixels "
                    f"(12-hour, pill x {xyldara_base_pill} -> {xyldara2_pill}, top bar changed pixels "
                    f"{xyldara2_top_changed}); ended the second session: login screen back={login_back2 if first_logout_ok else False}, "
                    f"no xyldara process={logout2_ok}")
            check(names[13], xyldara_reapply_ok,
                  xyldara_reapply_detail if xyldara_reapply_ok else f"xyldara per-user settings on the next sign-in failed ({xyldara_reapply_detail})")

            # Session picker, root sign-in after the xyldara sessions: a mouse
            # click on the root chip selects root again, and root's password
            # starts the root desktop session. The rest of the test runs in
            # this root session.
            login_success = False
            login_success_detail = "xyldara session or returned login screen not ready"
            if xyldara_login_ok and xyldara_desktop_ok and xyldara_settings_ok and xyldara_reapply_ok:
                root_success_base = journal_count("XYLDARA_LOGIN_SUCCESS")
                qmp_mouse(LOGIN_ROOT_CHIP_X, LOGIN_CHIP_Y)  # click the "root" chip
                time.sleep(0.5)
                qmp_mouse(640, LOGIN_FIELD_Y)  # click the password field
                time.sleep(0.5)
                qmp_type("xyldara")
                qmp_key("ret")
                signed = wait_journal_count("XYLDARA_LOGIN_SUCCESS", root_success_base + 1, 12.0)
                session_marker = wait_for(
                    "XYLDARA_SESSION_START version=0.7.0 compositor=labwc shell=xyldara-shell user=root",
                    25.0) if signed else False
                greeter_gone = wait_gone("xyldara-lockscreen", 10.0) if signed else False
                ok_line = run_cmd(
                    "echo; journalctl -b --no-pager 2>/dev/null | grep 'XYLDARA_LOGIN_SUCCESS' | tail -n 1; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                signed_for_root = "user=root" in ok_line
                root_shell = False
                shell_deadline = time.monotonic() + 30.0
                while time.monotonic() < shell_deadline:
                    owner = run_cmd(
                        "echo; u=$(ps -eo user=,comm= | awk '$2==\"xyldara-shell\"{print $1}' | sort -u | tr '\\n' ','); "
                        "echo shell_owner=$u; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                    if has_output_line(owner, "shell_owner=root,"):
                        root_shell = True
                        break
                    time.sleep(1.0)
                login_success = signed and signed_for_root and session_marker and greeter_gone and root_shell
                login_success_detail = (
                    "clicked the root chip in the session picker, clicked the password field, PAM accepted "
                    "root/xyldara, xyldara-session started as root, login greeter exited, xyldara-shell runs as root"
                )
            check(names[14], login_success,
                  login_success_detail if login_success else f"root sign-in from the picker failed ({login_success_detail})")

            # Wait for the desktop session (labwc + xyldara-shell on Wayland).
            procs = ""
            procs_ok = False
            if login_success:
                poll_deadline = time.monotonic() + 90.0
                while time.monotonic() < poll_deadline:
                    procs = run_cmd(
                        "echo; pgrep -x labwc >/dev/null && echo proc_labwc=yes || echo proc_labwc=no; "
                        "pgrep -x xyldara-shell >/dev/null && echo proc_shell=yes || echo proc_shell=no; "
                        "pgrep -f '^([^ ]*/)?xyldara-lockscreen( |$)' >/dev/null && echo lockscreen=yes || echo lockscreen=no; "
                        "pid=$(pidof xyldara-shell | awk '{print $1}'); "
                        "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(WAYLAND_DISPLAY|XDG_SESSION_TYPE|QT_QPA_PLATFORM|QT_QUICK_BACKEND)='; fi; "
                        "journalctl -b -t xyldara-shell --no-pager 2>/dev/null | grep -q 'XYLDARA_SHELL_READY version=0.7.0' && echo shell_marker=yes || echo shell_marker=no; "
                        "echo XYLDARA_END",
                        "XYLDARA_END", timeout=10.0)
                    procs_ok = (
                        has_output_line(procs, "proc_labwc=yes") and has_output_line(procs, "proc_shell=yes")
                        and has_output_line(procs, "lockscreen=no")
                        and has_output_line(procs, "shell_marker=yes")
                        and any(re.search(r"^WAYLAND_DISPLAY=.+\r?$", procs, re.M) for _ in [0])
                        and has_output_line(procs, "XDG_SESSION_TYPE=wayland")
                        and has_output_line(procs, "QT_QPA_PLATFORM=wayland")
                        and has_output_line(procs, "QT_QUICK_BACKEND=software")
                    )
                    if procs_ok:
                        break
                    time.sleep(1.0)
            check(names[15], procs_ok,
                  "labwc + layer-shell xyldara-shell on Wayland (software Qt Quick), ready marker seen"
                  if procs_ok else "desktop session evidence missing")

            # PipeWire + WirePlumber.
            audio_ok = False
            audio_detail = "pipewire/wireplumber not running"
            audio_deadline = time.monotonic() + 30.0
            while time.monotonic() < audio_deadline:
                aout = run_cmd(
                    "echo; pgrep -x pipewire >/dev/null && echo pw=yes || echo pw=no; "
                    "pgrep -x wireplumber >/dev/null && echo wp=yes || echo wp=no; echo XYLDARA_END",
                    "XYLDARA_END", timeout=6.0)
                if has_output_line(aout, "pw=yes") and has_output_line(aout, "wp=yes"):
                    audio_ok = True
                    audio_detail = "pipewire + wireplumber running"
                    break
                time.sleep(1.0)
            check(names[16], audio_ok, audio_detail)

            # NetworkManager: service active, wired device connected through DHCP.
            net_ok = False
            net_detail = "NetworkManager check not reached"
            if procs_ok:
                nm_active = run_cmd("echo; systemctl is-active NetworkManager; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                nm_state_ok = has_output_line(nm_active, "active")
                ready, snap = wait_network(wired_ready, 30.0)
                if ready and snap is not None and nm_state_ok:
                    dev = [d for d in snap.get("devices", []) if d.get("device") == "enp0s2"][0]
                    mac_ok = bool(re.fullmatch(r"([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}", str(dev.get("mac", ""))))
                    net_ok = mac_ok
                    net_detail = (f"NetworkManager {snap.get('nm_version')} active, enp0s2 connected, "
                                  f"ip4={dev.get('ip4')}, mac={dev.get('mac')!r}, "
                                  f"connection={dev.get('connection')!r}")
                    if not mac_ok:
                        net_detail = f"MAC address missing or malformed ({net_detail})"
                else:
                    net_detail = f"incomplete state (active={nm_state_ok}, snapshot={snap})"
            check(names[17], net_ok,
                  net_detail if net_ok else f"NetworkManager state missing ({net_detail})")

            # Network actions: disconnect, reconnect, Wi-Fi radio off/on.
            net_actions_ok = False
            net_actions_detail = "NetworkManager check not passed"
            if net_ok:
                disc = run_cmd("echo; xyldara-control --network-action disconnect enp0s2; echo rc=$?; echo XYLDARA_END",
                               "XYLDARA_END", timeout=25.0)
                disc_ok = has_output_line(disc, "rc=0")

                def wired_down(n: dict) -> bool:
                    devs = [d for d in n.get("devices", []) if d.get("device") == "enp0s2"]
                    return not devs or (devs[0].get("state") != "connected" and not devs[0].get("ip4"))

                down_ok, _ = wait_network(wired_down, 15.0) if disc_ok else (False, None)
                conn = run_cmd("echo; xyldara-control --network-action connect enp0s2; echo rc=$?; echo XYLDARA_END",
                               "XYLDARA_END", timeout=35.0)
                conn_ok = has_output_line(conn, "rc=0")
                up_ok, _ = wait_network(wired_ready, 30.0) if (down_ok and conn_ok) else (False, None)
                woff = run_cmd("echo; xyldara-control --network-action wifi-off; echo rc=$?; echo XYLDARA_END",
                               "XYLDARA_END", timeout=15.0)
                woff_state = get_network_json() if has_output_line(woff, "rc=0") else None
                won = run_cmd("echo; xyldara-control --network-action wifi-on; echo rc=$?; echo XYLDARA_END",
                              "XYLDARA_END", timeout=15.0)
                won_state = get_network_json() if has_output_line(won, "rc=0") else None
                radio_ok = (woff_state is not None and woff_state.get("wifi_radio") is False
                            and won_state is not None and won_state.get("wifi_radio") is True)
                net_actions_ok = disc_ok and down_ok and conn_ok and up_ok and radio_ok
                net_actions_detail = (
                    f"disconnect rc=0 & device down={down_ok}, connect rc=0 & DHCP back={up_ok}, "
                    f"wifi radio off/on={radio_ok}"
                )
            check(names[18], net_actions_ok,
                  net_actions_detail if net_actions_ok else f"network actions failed ({net_actions_detail})")

            # Rendered desktop screendump.
            time.sleep(2.0)
            ppm = artifacts / "xyldara-desktop.ppm"
            png = artifacts / "xyldara-desktop.png"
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
            check(names[19], desktop_ok, detail if desktop_ok else f"desktop screendump invalid ({detail})")

            # F10 opens the Start launcher (labwc keybind -> SIGUSR1 -> xyldara-shell).
            panel_ppm = artifacts / "xyldara-start-panel.ppm"
            panel_png = artifacts / "xyldara-start-panel.png"
            menu_ok = False
            menu_detail = "desktop not rendered"
            base_stats = ppm_stats(ppm) if desktop_ok else None
            if desktop_ok:
                qmp_key("f10")
                time.sleep(1.5)
                open_shot = qmp_screendump(str(panel_ppm)) and panel_ppm.is_file()
                if open_shot:
                    try:
                        open_stats = ppm_stats(panel_ppm)
                        ppm_to_png(panel_ppm, panel_png)
                        menu_ok = (open_stats["lit_ratio"] > base_stats["lit_ratio"] + 0.05
                                   and panel_png.stat().st_size > 5000)
                        menu_detail = (f"lit {base_stats['lit_ratio']:.2%} -> {open_stats['lit_ratio']:.2%}")
                    except Exception:  # noqa: BLE001
                        menu_ok = False
                if not menu_ok:
                    menu_detail = "Start panel did not open with F10"
            check(names[20], menu_ok, menu_detail if menu_ok else f"Start launcher failed ({menu_detail})")

            # Enter in the Start launcher launches Xyldara Control.
            settings_ppm = artifacts / "xyldara-control.ppm"
            settings_png = artifacts / "xyldara-control.png"
            settings_open = False
            settings_detail = "Start launcher not open"
            if menu_ok:
                qmp_key("ret")
                settings_open = wait_proc("xyldara-control", 10.0)
                if not settings_open:
                    # Retry: the keyboard focus may have needed a moment after the panel opened.
                    qmp_key("ret")
                    settings_open = wait_proc("xyldara-control", 6.0)
                if settings_open:
                    time.sleep(1.8)
                    shot = qmp_screendump(str(settings_ppm)) and settings_ppm.is_file()
                    if shot:
                        try:
                            diff = ppm_diff_ratio(ppm, settings_ppm)
                            ppm_to_png(settings_ppm, settings_png)
                            senv = run_cmd(
                                "echo; pid=$(pidof xyldara-control | awk '{print $1}'); "
                                "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(WAYLAND_DISPLAY|QT_QPA_PLATFORM)='; fi; echo XYLDARA_END",
                                "XYLDARA_END", timeout=6.0)
                            settings_ok = (
                                diff >= 0.20 and settings_png.stat().st_size > 8000
                                and any(re.search(r"^WAYLAND_DISPLAY=.+\r?$", senv, re.M) for _ in [0])
                                and has_output_line(senv, "QT_QPA_PLATFORM=wayland")
                            )
                            settings_detail = f"window rendered, screen diff {diff:.1%} vs desktop"
                            settings_open = settings_ok
                        except Exception as exc:  # noqa: BLE001
                            settings_open = False
                            settings_detail = f"screendump error: {exc}"
            check(names[21], settings_open,
                  settings_detail if settings_open else f"Xyldara Control did not open from the Start launcher ({settings_detail})")

            # Keyboard navigation to the Network pane (Down, Down) in Xyldara Control.
            net_pane_ppm = artifacts / "xyldara-control-network.ppm"
            net_pane_png = artifacts / "xyldara-control-network.png"
            network_pane_ok = False
            network_pane_detail = "Settings window not open"
            if settings_open:
                qmp_key("down")
                time.sleep(0.35)
                qmp_key("down")
                time.sleep(0.9)
                if qmp_screendump(str(net_pane_ppm)) and net_pane_ppm.is_file():
                    try:
                        pane_diff = ppm_diff_ratio(settings_ppm, net_pane_ppm)
                        ppm_to_png(net_pane_ppm, net_pane_png)
                        network_pane_ok = pane_diff >= 0.05 and net_pane_png.stat().st_size > 8000
                        network_pane_detail = (
                            f"Network pane rendered (screen diff {pane_diff:.1%} vs System pane)"
                        )
                    except Exception as exc:  # noqa: BLE001
                        network_pane_detail = f"screendump error: {exc}"
            check(names[22], network_pane_ok,
                  network_pane_detail if network_pane_ok else f"Network pane did not open ({network_pane_detail})")

            # Mouse clicks on the Network pane: Disconnect, Connect, Wi-Fi radio.
            # After the first click a result message bar appears and moves the
            # buttons down 45 px; the coordinates below were measured from the
            # rendered 1280x800 frames.
            disc_ppm = artifacts / "xyldara-control-network-disconnected.ppm"
            disc_png = artifacts / "xyldara-control-network-disconnected.png"
            conn_ppm = artifacts / "xyldara-control-network-reconnected.ppm"
            conn_png = artifacts / "xyldara-control-network-reconnected.png"
            wifi_off_ppm = artifacts / "xyldara-control-network-wifi-off.ppm"
            wifi_off_png = artifacts / "xyldara-control-network-wifi-off.png"
            wifi_on_ppm = artifacts / "xyldara-control-network-wifi-on.ppm"
            wifi_on_png = artifacts / "xyldara-control-network-wifi-on.png"
            mouse_disc_ok = False
            mouse_disc_detail = "Network pane not open"
            mouse_wifi_ok = False
            mouse_wifi_detail = "Disconnect/Connect click failed"
            if network_pane_ok:
                def enp0s2_down(n: dict) -> bool:
                    devs = [d for d in n.get("devices", []) if d.get("device") == "enp0s2"]
                    return bool(devs) and devs[0].get("state") != "connected" and not devs[0].get("ip4")

                qmp_mouse(1051, 379)  # Disconnect button; no message bar yet
                down_ok, _ = wait_network(enp0s2_down, 15.0)
                time.sleep(1.0)
                disc_ok = False
                disc_diff = 0.0
                if qmp_screendump(str(disc_ppm)) and disc_ppm.is_file():
                    ppm_to_png(disc_ppm, disc_png)
                    disc_diff = ppm_diff_ratio(net_pane_ppm, disc_ppm)
                    disc_ok = disc_png.stat().st_size > 8000
                qmp_mouse(1060, 423)  # Connect button, moved down by the message bar
                up_ok, _ = wait_network(wired_ready, 30.0)
                time.sleep(1.2)
                reconn_ok = False
                reconn_diff = 0.0
                if qmp_screendump(str(conn_ppm)) and conn_ppm.is_file():
                    ppm_to_png(conn_ppm, conn_png)
                    reconn_diff = ppm_diff_ratio(disc_ppm, conn_ppm)
                    reconn_ok = conn_png.stat().st_size > 8000
                mouse_disc_ok = (
                    down_ok and disc_ok and disc_diff >= 0.05
                    and up_ok and reconn_ok and reconn_diff >= 0.002
                )
                mouse_disc_detail = (
                    f"Disconnect click -> device down={down_ok} (UI diff {disc_diff:.1%}); "
                    f"Connect click -> DHCP back={up_ok} (UI diff {reconn_diff:.1%})"
                )
                if mouse_disc_ok:
                    qmp_mouse(660, 523)  # "Turn Wi-Fi off", shifted by the message bar
                    woff_ok, _ = wait_network(lambda n: n.get("wifi_radio") is False, 12.0)
                    time.sleep(1.2)
                    woff_ok_shot = False
                    woff_diff = 0.0
                    if qmp_screendump(str(wifi_off_ppm)) and wifi_off_ppm.is_file():
                        ppm_to_png(wifi_off_ppm, wifi_off_png)
                        woff_diff = ppm_diff_ratio(conn_ppm, wifi_off_ppm)
                        woff_ok_shot = wifi_off_png.stat().st_size > 8000
                    qmp_mouse(660, 523)  # "Turn Wi-Fi on"
                    won_ok, _ = wait_network(lambda n: n.get("wifi_radio") is True, 12.0)
                    time.sleep(1.2)
                    won_ok_shot = False
                    won_diff = 0.0
                    if qmp_screendump(str(wifi_on_ppm)) and wifi_on_ppm.is_file():
                        ppm_to_png(wifi_on_ppm, wifi_on_png)
                        won_diff = ppm_diff_ratio(wifi_off_ppm, wifi_on_ppm)
                        won_ok_shot = wifi_on_png.stat().st_size > 8000
                    mouse_wifi_ok = (
                        woff_ok and woff_ok_shot and woff_diff >= 0.002
                        and won_ok and won_ok_shot and won_diff >= 0.0002
                    )
                    mouse_wifi_detail = (
                        f"Wi-Fi click -> radio off={woff_ok} (UI diff {woff_diff:.1%}), "
                        f"click again -> radio on={won_ok} (UI diff {won_diff:.2%})"
                    )
            check(names[23], mouse_disc_ok,
                  mouse_disc_detail if mouse_disc_ok else f"Network pane mouse Disconnect/Connect failed ({mouse_disc_detail})")
            check(names[24], mouse_wifi_ok,
                  mouse_wifi_detail if mouse_wifi_ok else f"Network pane mouse Wi-Fi button failed ({mouse_wifi_detail})")

            # Alt+F4 closes the Settings window and returns to the desktop.
            closed_ppm = artifacts / "xyldara-control-closed.ppm"
            close_ok = False
            close_detail = "Settings window not open"
            if settings_open:
                qmp_key("alt", "f4")
                gone = wait_gone("xyldara-control", 10.0)
                if gone:
                    time.sleep(1.2)
                    if qmp_screendump(str(closed_ppm)) and closed_ppm.is_file():
                        try:
                            back_diff = ppm_diff_ratio(ppm, closed_ppm)
                            close_ok = back_diff < 0.02
                            close_detail = f"xyldara-control exited; screen diff {back_diff:.1%} vs desktop"
                        except Exception as exc:  # noqa: BLE001
                            close_detail = f"screendump error: {exc}"
                if not gone:
                    close_detail = "xyldara-control still running after Alt+F4"
            check(names[25], close_ok, close_detail if close_ok else f"Alt+F4 close failed ({close_detail})")

            # Xyldara Runtime (XYR): the signed Qt Quick sample package runs in
            # the XYR bubblewrap sandbox inside the root desktop session. XYR
            # binds the session's Wayland socket into the sandbox as
            # /run/xyr/wayland-0 (graphics permission); the sample opens a
            # normal labwc window, and Alt+F4 closes it and returns to desktop.
            xyr_gui_ok = False
            xyr_gui_detail = "Alt+F4 close check not reached"
            if close_ok:
                sample_start = len(text())
                # Use the root session's own runtime directory and Wayland
                # socket name, read from the running xyldara-shell process.
                sess = run_cmd(
                    "echo; pid=$(pgrep -x xyldara-shell | head -n 1); "
                    "rt=$(tr '\\0' '\\n' < /proc/$pid/environ 2>/dev/null | sed -n 's/^XDG_RUNTIME_DIR=//p'); "
                    "wd=$(tr '\\0' '\\n' < /proc/$pid/environ 2>/dev/null | sed -n 's/^WAYLAND_DISPLAY=//p'); "
                    "echo \"sess_rt=$rt\"; echo \"sess_wd=$wd\"; "
                    "[ -n \"$rt\" ] && [ -n \"$wd\" ] && [ -S \"$rt/$wd\" ] && echo sess_socket=yes || echo sess_socket=no; "
                    "echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                m_rt = re.search(r"^sess_rt=(.*?)\r?$", sess, re.M)
                m_wd = re.search(r"^sess_wd=(.*?)\r?$", sess, re.M)
                sess_rt = m_rt.group(1) if m_rt else ""
                sess_wd = m_wd.group(1) if m_wd else ""
                sess_ok = (has_output_line(sess, "sess_socket=yes") and sess_rt != "" and sess_wd != ""
                           and " " not in sess_rt and " " not in sess_wd)
                if sess_ok:
                    send(f"echo; XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                         "/usr/local/bin/xyldara-xyr run /usr/share/xyldara/apps/xyldara-xyr-sample.xyldara & echo XYLDARA_XYR_BG")
                else:
                    send("echo XYLDARA_XYR_BG")
                sample_ready = sess_ok and wait_for("XYR_SAMPLE_READY id=org.xyldara.xyr-sample version=0.1.0 platform=wayland", 25.0, sample_start)
                sample_proc = wait_proc("xyldara-xyr-sample", 8.0) if sample_ready else False
                time.sleep(1.8 if sample_ready else 0.2)
                sample_ppm = artifacts / "xyldara-xyr-sample.ppm"
                sample_png = artifacts / "xyldara-xyr-sample.png"
                shot = qmp_screendump(str(sample_ppm)) and sample_ppm.is_file()
                sdiff = 1.0
                if shot:
                    ppm_to_png(sample_ppm, sample_png)
                    try:
                        sdiff = ppm_diff_ratio(ppm, sample_ppm)
                    except Exception:  # noqa: BLE001
                        sdiff = 1.0
                xyr_env = ""
                if sample_proc:
                    xyr_env = run_cmd(
                        "echo; pid=$(pgrep -f '^([^ ]*/)?xyldara-xyr-sample( |$)' | head -n 1); "
                        "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(XYR_[A-Z_]+|WAYLAND_DISPLAY|XDG_RUNTIME_DIR|HOME|QT_QPA_PLATFORM)=' | sort; fi; "
                        "echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                xyr_env_ok = (
                    has_output_line(xyr_env, "HOME=/home/app")
                    and has_output_line(xyr_env, "QT_QPA_PLATFORM=wayland")
                    and has_output_line(xyr_env, "WAYLAND_DISPLAY=/run/xyr/wayland-0")
                    and has_output_line(xyr_env, "XDG_RUNTIME_DIR=/run/xyr")
                    and has_output_line(xyr_env, "XYR_APP_ID=org.xyldara.xyr-sample")
                    and has_output_line(xyr_env, "XYR_APP_NAME=XYR Sample")
                    and has_output_line(xyr_env, "XYR_APP_VERSION=0.1.0")
                    and has_output_line(xyr_env, "XYR_PERMISSIONS=graphics")
                    and has_output_line(xyr_env, "XYR_SANDBOX=1")
                    and has_output_line(xyr_env, "XYR_SIGNED=trusted")
                )
                gone = False
                xyr_gone = False
                back_diff = 1.0
                if sample_ready:
                    qmp_key("alt", "f4")
                    gone = wait_gone("xyldara-xyr-sample", 8.0)
                    xyr_gone = wait_gone("xyldara-xyr", 8.0)
                    if not (gone and xyr_gone):
                        run_cmd("echo; pkill -x xyldara-xyr; sleep 1; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                    time.sleep(1.2)
                    back_ppm = artifacts / "xyldara-xyr-desktop-back.ppm"
                    if qmp_screendump(str(back_ppm)) and back_ppm.is_file():
                        try:
                            back_diff = ppm_diff_ratio(ppm, back_ppm)
                        except Exception:  # noqa: BLE001
                            back_diff = 1.0
                png_ok = shot and sample_png.is_file() and sample_png.stat().st_size > 8000
                xyr_gui_ok = (sample_ready and sample_proc and shot and png_ok and sdiff >= 0.05 and xyr_env_ok
                              and gone and xyr_gone and back_diff < 0.02)
                xyr_gui_detail = (
                    f"XYR sample window from the signed .xyldara package inside bwrap: ready marker seen, window diff "
                    f"{sdiff:.1%} vs desktop (saved as xyldara-xyr-sample.png); "
                    f"sandbox env HOME=/home/app, WAYLAND_DISPLAY=/run/xyr/wayland-0, XYR_PERMISSIONS=graphics, "
                    f"XYR_SIGNED=trusted ({xyr_env_ok}); Alt+F4 closed the app and xyldara-xyr and returned to the desktop "
                    f"(diff {back_diff:.1%})")
                if not xyr_gui_ok:
                    xyr_gui_detail = (
                        f"ready={sample_ready} proc={sample_proc} shot={shot} diff={sdiff:.1%} env_ok={xyr_env_ok} "
                        f"gone={gone} xyr_gone={xyr_gone} back_diff={back_diff:.1%}; "
                        f"session socket={has_output_line(sess, 'sess_socket=yes')} rt={sess_rt} wd={sess_wd}")
            check(names[74], xyr_gui_ok, xyr_gui_detail if xyr_gui_ok else f"XYR sample window failed ({xyr_gui_detail})")

            # ---- Xyldara Store 0.1: signed repositories, catalog, install,
            # update, remove, and trust checks (CLI). The live image ships a
            # signed repository at /usr/share/xyldara/store/repo (sample,
            # probe, probe-open) with its index key in
            # /etc/xyldara/store/trusted. The test adds a temporary repository
            # signed by its own key, installs a package, updates it, and
            # exercises tampered indexes, a tampered package, untrusted
            # package signatures, unsigned packages in build-index, and
            # non-root refusals. Exit codes: 2 usage, 3 invalid
            # repository/index or package mismatch, 4 untrusted signature,
            # 5 operation failed.
            store_cli_setup = strip_ansi(run_cmd(
                "echo; rm -rf /tmp/xyldara-store-test /var/lib/xyldara/store; "
                "mkdir -p /tmp/xyldara-store-test/repo/packages /tmp/xyldara-store-test/src/app/bin; "
                "printf '#!/bin/sh\\necho STORE_APP version=$XYR_APP_VERSION id=$XYR_APP_ID signed=$XYR_SIGNED\\n' "
                "> /tmp/xyldara-store-test/src/app/bin/hello; chmod 755 /tmp/xyldara-store-test/src/app/bin/hello; "
                "xyldara-xyr keygen /tmp/xyldara-store-test/store.pem; echo keygen_rc=$?; "
                "cp /tmp/xyldara-store-test/store.pub.pem /etc/xyldara/store/trusted/store-test.pem; "
                "cp /tmp/xyldara-store-test/store.pub.pem /etc/xyldara/xyr/trusted/store-test.pem; "
                "xyldara-xyr pack --id org.xyldara.store.hello --name 'Store Hello' --version 0.1.0 "
                "--description 'Store CLI test package' --entry app/bin/hello --permissions storage "
                "--sign /tmp/xyldara-store-test/store.pem "
                "--out /tmp/xyldara-store-test/repo/packages/store-hello-0.1.0.xyldara /tmp/xyldara-store-test/src; "
                "echo pack_rc=$?; "
                "xyldara-store build-index --sign /tmp/xyldara-store-test/store.pem --name 'Store Test Repository' "
                "/tmp/xyldara-store-test/repo; echo index_rc=$?; "
                "printf '/tmp/xyldara-store-test/repo\\n' >> /etc/xyldara/store/sources.conf; "
                "xyldara-store version; echo version_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=45.0))
            store_cli_read = strip_ansi(run_cmd(
                "echo; xyldara-store refresh; echo refresh_rc=$?; "
                "xyldara-store list; echo list_rc=$?; "
                "xyldara-store info org.xyldara.store.hello; echo info_rc=$?; "
                "xyldara-store info org.xyldara.store.missing; echo missing_rc=$?; "
                "xyldara-store bogus; echo bogus_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=25.0))
            store_cli_json_out = strip_ansi(run_cmd(
                "echo; xyldara-store list --json; echo; echo STORE_JSON_END", "STORE_JSON_END", timeout=15.0))
            store_list_json = extract_json(store_cli_json_out)
            store_cli_info_out = strip_ansi(run_cmd(
                "echo; xyldara-store info org.xyldara.store.hello --json; echo; echo STORE_INFO_END",
                "STORE_INFO_END", timeout=15.0))
            store_info_json = extract_json(store_cli_info_out)
            store_cli_install = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-store install org.xyldara.store.hello'; echo user_install_rc=$?; "
                "runuser -l xyldara -c 'xyldara-store refresh'; echo user_refresh_rc=$?; "
                "runuser -l xyldara -c 'xyldara-store list'; echo user_list_rc=$?; "
                "xyldara-store install org.xyldara.store.hello; echo install_rc=$?; "
                "stat -c 'installed_file=%U:%G %a' /var/lib/xyldara/store/apps/org.xyldara.store.hello.xyldara; "
                "printf 'state_hits='; grep -c 'org.xyldara.store.hello' /var/lib/xyldara/store/installed.json; "
                "xyldara-store list; echo list_installed_rc=$?; "
                "xyldara-store info org.xyldara.store.hello | grep -E '^XYR_STORE_INFO (status|installed_version)='; "
                "xyldara-store run org.xyldara.store.hello; echo run_rc=$?; "
                "xyldara-store install org.xyldara.store.missing; echo unknown_install_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=45.0))
            store_cli_update = strip_ansi(run_cmd(
                "echo; xyldara-xyr pack --id org.xyldara.store.hello --name 'Store Hello' --version 0.2.0 "
                "--description 'Store CLI test package, second version' --entry app/bin/hello --permissions storage "
                "--sign /tmp/xyldara-store-test/store.pem "
                "--out /tmp/xyldara-store-test/repo/packages/store-hello-0.2.0.xyldara /tmp/xyldara-store-test/src; "
                "echo pack2_rc=$?; "
                "xyldara-store build-index --sign /tmp/xyldara-store-test/store.pem --name 'Store Test Repository' "
                "/tmp/xyldara-store-test/repo; echo index2_rc=$?; "
                "xyldara-store refresh; echo refresh2_rc=$?; "
                "xyldara-store list; echo list2_rc=$?; "
                "xyldara-store update; echo update_rc=$?; "
                "xyldara-store update; echo update_again_rc=$?; "
                "xyldara-store update org.xyldara.store.hello; echo update_one_rc=$?; "
                "xyldara-store list; echo list3_rc=$?; "
                "xyldara-store run org.xyldara.store.hello; echo run2_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=50.0))
            store_cli_tamper = strip_ansi(run_cmd(
                "echo; cd /tmp/xyldara-store-test; "
                "cp repo/index.json index.json.good; "
                "printf ' ' >> repo/index.json; "
                "xyldara-store refresh; echo index_tamper_rc=$?; "
                "cp index.json.good repo/index.json; rm repo/index.json.sig; "
                "xyldara-store refresh; echo index_unsigned_rc=$?; "
                "xyldara-store build-index --sign store.pem --name 'Store Test Repository' repo >/dev/null; echo resign_rc=$?; "
                "cp repo/packages/store-hello-0.2.0.xyldara hello.good; "
                "printf 'X' | dd of=repo/packages/store-hello-0.2.0.xyldara bs=1 seek=120 conv=notrunc 2>/dev/null; "
                "xyldara-store remove org.xyldara.store.hello >/dev/null; "
                "xyldara-store install org.xyldara.store.hello; echo pkg_tamper_rc=$?; "
                "cp hello.good repo/packages/store-hello-0.2.0.xyldara; "
                "xyldara-xyr keygen rogue.pem >/dev/null; "
                "xyldara-xyr pack --id org.xyldara.store.rogue --name 'Store Rogue' --version 0.1.0 --entry app/bin/hello "
                "--sign rogue.pem --out repo/packages/store-rogue-0.1.0.xyldara src >/dev/null; echo rogue_pack_rc=$?; "
                "mkdir -p unsig/packages; "
                "xyldara-xyr pack --id org.xyldara.store.unsigned --name 'Store Unsigned' --version 0.1.0 --entry app/bin/hello "
                "--out unsig/packages/store-unsigned-0.1.0.xyldara src >/dev/null; "
                "xyldara-store build-index --sign store.pem unsig; echo build_unsigned_rc=$?; "
                "xyldara-store build-index unsig; echo build_unsigned2_rc=$?; "
                "cp rogue.pub.pem /etc/xyldara/xyr/trusted/rogue.pem; "
                "xyldara-store build-index --sign store.pem --name 'Store Test Repository' repo; echo rogue_index_rc=$?; "
                "rm -f /etc/xyldara/xyr/trusted/rogue.pem; "
                "xyldara-store install org.xyldara.store.rogue; echo rogue_install_rc=$?; "
                "test -e /var/lib/xyldara/store/apps/org.xyldara.store.rogue.xyldara && echo rogue_file=present || echo rogue_file=absent; "
                "rm -f repo/packages/store-rogue-0.1.0.xyldara; "
                "xyldara-store build-index --sign store.pem --name 'Store Test Repository' repo; echo restore_index_rc=$?; "
                "cd /; echo XYLDARA_END", "XYLDARA_END", timeout=70.0))
            store_cli_remove = strip_ansi(run_cmd(
                "echo; xyldara-store install org.xyldara.store.hello; echo reinstall_rc=$?; "
                "runuser -l xyldara -c 'xyldara-store remove org.xyldara.store.hello'; echo user_remove_rc=$?; "
                "runuser -l xyldara -c 'xyldara-store update'; echo user_update_rc=$?; "
                "xyldara-store remove org.xyldara.store.hello; echo remove_rc=$?; "
                "test -e /var/lib/xyldara/store/apps/org.xyldara.store.hello.xyldara && echo removed_file=present || echo removed_file=absent; "
                "xyldara-store list; echo list_after_rc=$?; "
                "xyldara-store remove org.xyldara.store.hello; echo remove_again_rc=$?; "
                "xyldara-store run org.xyldara.store.hello; echo run_missing_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=40.0))
            store_cli_clean = strip_ansi(run_cmd(
                "echo; grep -v '^/tmp/xyldara-store-test/repo$' /etc/xyldara/store/sources.conf > /tmp/store-sources.tmp; "
                "cat /tmp/store-sources.tmp > /etc/xyldara/store/sources.conf; rm -f /tmp/store-sources.tmp; "
                "rm -f /etc/xyldara/store/trusted/store-test.pem /etc/xyldara/xyr/trusted/store-test.pem /etc/xyldara/xyr/trusted/rogue.pem; "
                "rm -rf /tmp/xyldara-store-test /var/lib/xyldara/store; "
                "test ! -e /etc/xyldara/store/trusted/store-test.pem && test ! -e /etc/xyldara/xyr/trusted/store-test.pem && "
                "test ! -e /tmp/xyldara-store-test && test ! -e /var/lib/xyldara/store && echo store_test_clean=yes || echo store_test_clean=no; "
                "xyldara-store refresh; echo clean_rc=$?; "
                "xyldara-store list; echo clean_list_rc=$?; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=25.0))
            store_live_repo_line = ("XYR_STORE_REPO repo=/usr/share/xyldara/store/repo name=XYLDARA OS Live Repository "
                                    "entries=3 signature=trusted:xyldara-live.pem")
            store_cli_setup_ok = (
                has_output_line(store_cli_setup, "keygen_rc=0")
                and re.search(r"^XYR_PACK_OK id=org\.xyldara\.store\.hello version=0\.1\.0 permissions=storage signature=signed:store\.pem file=/tmp/xyldara-store-test/repo/packages/store-hello-0\.1\.0\.xyldara sha256=[0-9a-f]{64}\r?$", store_cli_setup, re.M) is not None
                and has_output_line(store_cli_setup, "pack_rc=0")
                and re.search(r"^XYR_STORE_INDEX entries=1 signature=signed:store\.pem file=/tmp/xyldara-store-test/repo/index\.json sha256=[0-9a-f]{64}\r?$", store_cli_setup, re.M) is not None
                and has_output_line(store_cli_setup, "index_rc=0")
                and has_output_line(store_cli_setup, "xyldara-store 0.1.0 (Xyldara Store, XYLDARA OS)")
                and has_output_line(store_cli_setup, "version_rc=0")
            )
            store_read_ok = (
                has_output_line(store_cli_read, store_live_repo_line)
                and has_output_line(store_cli_read, "XYR_STORE_REPO repo=/tmp/xyldara-store-test/repo name=Store Test Repository entries=1 signature=trusted:store-test.pem")
                and has_output_line(store_cli_read, "XYR_STORE_REFRESH repos=2 packages=4")
                and has_output_line(store_cli_read, "refresh_rc=0")
                and has_output_line(store_cli_read, "XYR_STORE_CATALOG repos=2 packages=4")
                and has_output_line(store_cli_read, "XYR_STORE_PACKAGE id=org.xyldara.store.hello name=Store Hello version=0.1.0 permissions=storage status=available installed_version=none signature=trusted:store-test.pem")
                and has_output_line(store_cli_read, "XYR_STORE_PACKAGE id=org.xyldara.xyr-probe name=XYR Sandbox Probe version=0.1.0 permissions=none status=available installed_version=none signature=trusted:xyldara-live.pem")
                and has_output_line(store_cli_read, "XYR_STORE_PACKAGE id=org.xyldara.xyr-probe-open name=XYR Open Probe version=0.1.0 permissions=network,storage status=available installed_version=none signature=trusted:xyldara-live.pem")
                and has_output_line(store_cli_read, "XYR_STORE_PACKAGE id=org.xyldara.xyr-sample name=XYR Sample version=0.1.0 permissions=graphics status=available installed_version=none signature=trusted:xyldara-live.pem")
                and has_output_line(store_cli_read, "list_rc=0")
                and has_output_line(store_cli_read, "XYR_STORE_INFO id=org.xyldara.store.hello")
                and has_output_line(store_cli_read, "XYR_STORE_INFO name=Store Hello")
                and has_output_line(store_cli_read, "XYR_STORE_INFO version=0.1.0")
                and has_output_line(store_cli_read, "XYR_STORE_INFO description=Store CLI test package")
                and has_output_line(store_cli_read, "XYR_STORE_INFO permissions=storage")
                and re.search(r"^XYR_STORE_INFO size=\d+\r?$", store_cli_read, re.M) is not None
                and re.search(r"^XYR_STORE_INFO sha256=[0-9a-f]{64}\r?$", store_cli_read, re.M) is not None
                and has_output_line(store_cli_read, "XYR_STORE_INFO status=available")
                and has_output_line(store_cli_read, "XYR_STORE_INFO installed_version=none")
                and has_output_line(store_cli_read, "XYR_STORE_INFO signature=trusted:store-test.pem")
                and has_output_line(store_cli_read, "XYR_STORE_INFO repo=/tmp/xyldara-store-test/repo")
                and has_output_line(store_cli_read, "info_rc=0")
                and has_output_line(store_cli_read, "xyldara-store: package not found in the catalog: org.xyldara.store.missing")
                and has_output_line(store_cli_read, "missing_rc=5")
                and has_output_line(store_cli_read, "xyldara-store: unknown command: bogus")
                and has_output_line(store_cli_read, "bogus_rc=2")
            )
            store_json_ok = False
            if isinstance(store_list_json, dict) and isinstance(store_info_json, dict):
                jrepos = store_list_json.get("repos", [])
                jpkgs = store_list_json.get("packages", [])
                jids = [p.get("id") for p in jpkgs if isinstance(p, dict)]
                jhello = next((p for p in jpkgs if isinstance(p, dict) and p.get("id") == "org.xyldara.store.hello"), {})
                store_json_ok = (
                    isinstance(jrepos, list) and len(jrepos) == 2
                    and len(jpkgs) == 4
                    and jids == ["org.xyldara.store.hello", "org.xyldara.xyr-probe", "org.xyldara.xyr-probe-open", "org.xyldara.xyr-sample"]
                    and any(r.get("signature") == "trusted:xyldara-live.pem" and r.get("entries") == 3 for r in jrepos)
                    and any(r.get("signature") == "trusted:store-test.pem" and r.get("entries") == 1 for r in jrepos)
                    and jhello.get("name") == "Store Hello"
                    and jhello.get("permissions") == ["storage"]
                    and jhello.get("description") == "Store CLI test package"
                    and isinstance(jhello.get("size"), (int, float)) and jhello.get("size", 0) > 0
                    and re.fullmatch(r"[0-9a-f]{64}", str(jhello.get("sha256", ""))) is not None
                    and jhello.get("repo") == "/tmp/xyldara-store-test/repo"
                    and jhello.get("status") == "available"
                    and store_info_json.get("id") == "org.xyldara.store.hello"
                    and store_info_json.get("name") == "Store Hello"
                    and store_info_json.get("version") == "0.1.0"
                    and store_info_json.get("permissions") == ["storage"]
                    and store_info_json.get("status") == "available"
                    and store_info_json.get("installedVersion") == ""
                    and store_info_json.get("signature") == "trusted:store-test.pem"
                )
            store_install_ok = (
                has_output_line(store_cli_install, "xyldara-store: installing packages needs the root account")
                and has_output_line(store_cli_install, "user_install_rc=5")
                and has_output_line(store_cli_install, "user_refresh_rc=0")
                and has_output_line(store_cli_install, "XYR_STORE_REFRESH repos=2 packages=4")
                and has_output_line(store_cli_install, "XYR_STORE_CATALOG repos=2 packages=4")
                and has_output_line(store_cli_install, "user_list_rc=0")
                and has_output_line(store_cli_install, "XYR_STORE_INSTALLED id=org.xyldara.store.hello version=0.1.0 signature=trusted:store-test.pem file=/var/lib/xyldara/store/apps/org.xyldara.store.hello.xyldara")
                and has_output_line(store_cli_install, "install_rc=0")
                and has_output_line(store_cli_install, "installed_file=root:root 644")
                and has_output_line(store_cli_install, "state_hits=1")
                and has_output_line(store_cli_install, "XYR_STORE_PACKAGE id=org.xyldara.store.hello name=Store Hello version=0.1.0 permissions=storage status=installed installed_version=0.1.0 signature=trusted:store-test.pem")
                and has_output_line(store_cli_install, "XYR_STORE_INFO status=installed")
                and has_output_line(store_cli_install, "XYR_STORE_INFO installed_version=0.1.0")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.store\.hello version=0\.1\.0 permissions=storage signature=trusted:store-test\.pem sandbox=bwrap pid=\d+\r?$", store_cli_install, re.M) is not None
                and has_output_line(store_cli_install, "STORE_APP version=0.1.0 id=org.xyldara.store.hello signed=trusted")
                and has_output_line(store_cli_install, "run_rc=0")
                and has_output_line(store_cli_install, "xyldara-store: package not found in the catalog: org.xyldara.store.missing")
                and has_output_line(store_cli_install, "unknown_install_rc=5")
            )
            store_update_ok = (
                has_output_line(store_cli_update, "pack2_rc=0")
                and re.search(r"^XYR_STORE_INDEX entries=1 signature=signed:store\.pem file=/tmp/xyldara-store-test/repo/index\.json sha256=[0-9a-f]{64}\r?$", store_cli_update, re.M) is not None
                and has_output_line(store_cli_update, "index2_rc=0")
                and has_output_line(store_cli_update, "XYR_STORE_REFRESH repos=2 packages=4")
                and has_output_line(store_cli_update, "refresh2_rc=0")
                and has_output_line(store_cli_update, "XYR_STORE_PACKAGE id=org.xyldara.store.hello name=Store Hello version=0.2.0 permissions=storage status=update installed_version=0.1.0 signature=trusted:store-test.pem")
                and has_output_line(store_cli_update, "XYR_STORE_UPDATED id=org.xyldara.store.hello from=0.1.0 to=0.2.0 file=/var/lib/xyldara/store/apps/org.xyldara.store.hello.xyldara")
                and has_output_line(store_cli_update, "XYR_STORE_UPDATE updated=1 uptodate=0")
                and has_output_line(store_cli_update, "update_rc=0")
                and has_output_line(store_cli_update, "XYR_STORE_UPTODATE id=org.xyldara.store.hello version=0.2.0")
                and has_output_line(store_cli_update, "XYR_STORE_UPDATE updated=0 uptodate=1")
                and has_output_line(store_cli_update, "update_again_rc=0")
                and has_output_line(store_cli_update, "update_one_rc=0")
                and has_output_line(store_cli_update, "XYR_STORE_PACKAGE id=org.xyldara.store.hello name=Store Hello version=0.2.0 permissions=storage status=installed installed_version=0.2.0 signature=trusted:store-test.pem")
                and re.search(r"^XYR_RUN_READY id=org\.xyldara\.store\.hello version=0\.2\.0 permissions=storage signature=trusted:store-test\.pem sandbox=bwrap pid=\d+\r?$", store_cli_update, re.M) is not None
                and has_output_line(store_cli_update, "STORE_APP version=0.2.0 id=org.xyldara.store.hello signed=trusted")
                and has_output_line(store_cli_update, "run2_rc=0")
            )
            store_tamper_ok = (
                has_output_line(store_cli_tamper, "xyldara-store: repository index signature is not valid for any trusted key (repo: /tmp/xyldara-store-test/repo)")
                and has_output_line(store_cli_tamper, "index_tamper_rc=4")
                and has_output_line(store_cli_tamper, "xyldara-store: repository index is unsigned (repo: /tmp/xyldara-store-test/repo)")
                and has_output_line(store_cli_tamper, "index_unsigned_rc=4")
                and has_output_line(store_cli_tamper, "resign_rc=0")
                and has_output_line(store_cli_tamper, "xyldara-store: package checksum does not match the repository index: org.xyldara.store.hello")
                and has_output_line(store_cli_tamper, "pkg_tamper_rc=3")
                and has_output_line(store_cli_tamper, "rogue_pack_rc=0")
                and has_output_line(store_cli_tamper, "xyldara-store: package is not signed or not trusted: store-unsigned-0.1.0.xyldara")
                and has_output_line(store_cli_tamper, "build_unsigned_rc=4")
                and has_output_line(store_cli_tamper, "build_unsigned2_rc=4")
                and re.search(r"^XYR_STORE_INDEX entries=2 signature=signed:store\.pem file=/tmp/xyldara-store-test/repo/index\.json sha256=[0-9a-f]{64}\r?$", store_cli_tamper, re.M) is not None
                and has_output_line(store_cli_tamper, "rogue_index_rc=0")
                and has_output_line(store_cli_tamper, "xyldara-store: package signature is not trusted: org.xyldara.store.rogue")
                and has_output_line(store_cli_tamper, "rogue_install_rc=4")
                and has_output_line(store_cli_tamper, "rogue_file=absent")
                and has_output_line(store_cli_tamper, "restore_index_rc=0")
                and re.search(r"^XYR_STORE_INDEX entries=1 signature=signed:store\.pem file=/tmp/xyldara-store-test/repo/index\.json sha256=[0-9a-f]{64}\r?$", store_cli_tamper, re.M) is not None
            )
            store_remove_ok = (
                has_output_line(store_cli_remove, "XYR_STORE_INSTALLED id=org.xyldara.store.hello version=0.2.0 signature=trusted:store-test.pem file=/var/lib/xyldara/store/apps/org.xyldara.store.hello.xyldara")
                and has_output_line(store_cli_remove, "reinstall_rc=0")
                and has_output_line(store_cli_remove, "xyldara-store: removing packages needs the root account")
                and has_output_line(store_cli_remove, "user_remove_rc=5")
                and has_output_line(store_cli_remove, "xyldara-store: updating packages needs the root account")
                and has_output_line(store_cli_remove, "user_update_rc=5")
                and has_output_line(store_cli_remove, "XYR_STORE_REMOVED id=org.xyldara.store.hello")
                and has_output_line(store_cli_remove, "remove_rc=0")
                and has_output_line(store_cli_remove, "removed_file=absent")
                and has_output_line(store_cli_remove, "XYR_STORE_PACKAGE id=org.xyldara.store.hello name=Store Hello version=0.2.0 permissions=storage status=available installed_version=none signature=trusted:store-test.pem")
                and has_output_line(store_cli_remove, "list_after_rc=0")
                and has_output_line(store_cli_remove, "xyldara-store: package is not installed: org.xyldara.store.hello")
                and has_output_line(store_cli_remove, "remove_again_rc=5")
                and has_output_line(store_cli_remove, "run_missing_rc=5")
            )
            store_clean_ok = (
                has_output_line(store_cli_clean, store_live_repo_line)
                and has_output_line(store_cli_clean, "XYR_STORE_REFRESH repos=1 packages=3")
                and has_output_line(store_cli_clean, "clean_rc=0")
                and has_output_line(store_cli_clean, "XYR_STORE_CATALOG repos=1 packages=3")
                and has_output_line(store_cli_clean, "XYR_STORE_PACKAGE id=org.xyldara.xyr-probe name=XYR Sandbox Probe version=0.1.0 permissions=none status=available installed_version=none signature=trusted:xyldara-live.pem")
                and has_output_line(store_cli_clean, "XYR_STORE_PACKAGE id=org.xyldara.xyr-probe-open name=XYR Open Probe version=0.1.0 permissions=network,storage status=available installed_version=none signature=trusted:xyldara-live.pem")
                and has_output_line(store_cli_clean, "XYR_STORE_PACKAGE id=org.xyldara.xyr-sample name=XYR Sample version=0.1.0 permissions=graphics status=available installed_version=none signature=trusted:xyldara-live.pem")
                and has_output_line(store_cli_clean, "store_test_clean=yes")
                and has_output_line(store_cli_clean, "clean_list_rc=0")
            )
            store_cli_ok = (store_cli_setup_ok and store_read_ok and store_json_ok and store_install_ok
                            and store_update_ok and store_tamper_ok and store_remove_ok and store_clean_ok)
            store_cli_detail = (
                "Xyldara Store CLI: live repo (3 packages, trusted:xyldara-live.pem) + temp repo (1 package, "
                "trusted:store-test.pem) listed (text + JSON); non-root install refused (exit 5) while non-root refresh/list "
                "worked; root installed hello 0.1.0 (file root:root 644, state recorded, run printed STORE_APP version=0.1.0 "
                "in the sandbox); update moved 0.1.0 to 0.2.0 (updated=1) and a second update reported uptodate=1; tampered index "
                "and unsigned index rejected (exit 4), same-size package tamper rejected (exit 3 checksum mismatch), unsigned "
                "package rejected by build-index (exit 4), package whose signer key was removed from trust rejected at install "
                "(exit 4); non-root remove/update refused (exit 5), remove deleted the file and state, second remove and run "
                "refused (exit 5); cleanup restored 1 repo / 3 packages"
                if store_cli_ok else
                f"Store CLI mismatch: setup={store_cli_setup_ok} read={store_read_ok} json={store_json_ok} "
                f"install={store_install_ok} update={store_update_ok} tamper={store_tamper_ok} "
                f"remove={store_remove_ok} clean={store_clean_ok}")
            check(names[78], store_cli_ok, store_cli_detail)

            # ---- Xyldara Store window: lists the signed catalog (row 0 is
            # org.xyldara.xyr-probe; rows are 96 px high at content y=108,
            # 214, 320; row button center content (904, 156+106*i) -> screen
            # (1044, 264+106*i); Refresh center screen (1068, 137); status line
            # around screen y=552..570; content origin (140, 108)). ----
            store_ppm = artifacts / "xyldara-store.ppm"
            store_png = artifacts / "xyldara-store.png"
            store_inst_ppm = artifacts / "xyldara-store-installed.ppm"
            store_inst_png = artifacts / "xyldara-store-installed.png"
            store_ref_ppm = artifacts / "xyldara-store-refreshed.ppm"
            store_ref_png = artifacts / "xyldara-store-refreshed.png"
            store_rm_ppm = artifacts / "xyldara-store-removed.ppm"
            store_rm_png = artifacts / "xyldara-store-removed.png"
            store_back_ppm = artifacts / "xyldara-store-desktop-back.ppm"
            send(f"echo; XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                 "/usr/local/bin/xyldara-store >/tmp/xyldara-store-gui.log 2>&1 & echo XYLDARA_STORE_BG")
            store_proc = wait_proc("xyldara-store", 10.0)
            time.sleep(2.0)
            store_shot = qmp_screendump(str(store_ppm)) and store_ppm.is_file()
            store_diff = 0.0
            store_frame = None
            store_png_ok = False
            store_btn_red_before = -1
            if store_shot:
                ppm_to_png(store_ppm, store_png)
                store_png_ok = store_png.stat().st_size > 8000
                store_diff = ppm_diff_ratio(ppm, store_ppm)
                store_frame = window_frame(store_ppm)
                store_btn_red_before = color_pixels(store_ppm, 988, 246, 1100, 282, "red")
            store_frame_ok = (
                store_frame is not None
                and 995 <= store_frame[2] - store_frame[0] <= 1005
                and 580 <= store_frame[3] - store_frame[1] <= 590
            )
            store_inst_ok = False
            store_ref_ok = False
            store_rm_ok = False
            store_inst_diff = 0.0
            store_ref_diff = 0.0
            store_rm_diff = 0.0
            store_inst_red = store_ref_red = store_rm_red = -1
            store_inst_green = store_ref_green = store_rm_green = -1
            store_gui_list_install = ""
            store_gui_run = ""
            store_gui_list_remove = ""
            if store_proc and store_shot and store_png_ok and store_diff >= 0.05 and store_frame_ok:
                qmp_mouse(1044, 264)
                time.sleep(1.6)
                inst_shot = qmp_screendump(str(store_inst_ppm)) and store_inst_ppm.is_file()
                if inst_shot:
                    ppm_to_png(store_inst_ppm, store_inst_png)
                    store_inst_diff = ppm_diff_ratio(store_ppm, store_inst_ppm)
                    store_inst_red = color_pixels(store_inst_ppm, 988, 246, 1100, 282, "red")
                    store_inst_green = color_pixels(store_inst_ppm, 164, 550, 1100, 574, "green")
                    store_gui_list_install = strip_ansi(run_cmd(
                        "echo; xyldara-store list; echo GUI_LIST_END", "GUI_LIST_END", timeout=15.0))
                    store_gui_run = strip_ansi(run_cmd(
                        "echo; test -f /var/lib/xyldara/store/apps/org.xyldara.xyr-probe.xyldara && echo gui_pkg_file=yes || echo gui_pkg_file=no; "
                        "xyldara-store run org.xyldara.xyr-probe; echo gui_probe_rc=$?; echo GUI_RUN_END",
                        "GUI_RUN_END", timeout=30.0))
                store_inst_ok = (
                    inst_shot and store_inst_diff >= 0.002 and store_inst_red <= 50 and store_inst_green > 20
                    and store_inst_png.stat().st_size > 8000
                    and has_output_line(store_gui_list_install, "XYR_STORE_PACKAGE id=org.xyldara.xyr-probe name=XYR Sandbox Probe version=0.1.0 permissions=none status=installed installed_version=0.1.0 signature=trusted:xyldara-live.pem")
                    and has_output_line(store_gui_run, "gui_pkg_file=yes")
                    and re.search(r"^XYR_RUN_READY id=org\.xyldara\.xyr-probe version=0\.1\.0 permissions=none signature=trusted:xyldara-live\.pem sandbox=bwrap pid=\d+\r?$", store_gui_run, re.M) is not None
                    and has_output_line(store_gui_run, "XYR_PROBE_DONE")
                    and has_output_line(store_gui_run, "gui_probe_rc=0")
                )
                qmp_mouse(1068, 137)
                time.sleep(1.1)
                ref_shot = qmp_screendump(str(store_ref_ppm)) and store_ref_ppm.is_file()
                if ref_shot:
                    ppm_to_png(store_ref_ppm, store_ref_png)
                    store_ref_diff = ppm_diff_ratio(store_inst_ppm, store_ref_ppm)
                    store_ref_green = color_pixels(store_ref_ppm, 164, 550, 1100, 574, "green")
                    store_ref_red = color_pixels(store_ref_ppm, 988, 246, 1100, 282, "red")
                store_ref_ok = (
                    ref_shot and store_ref_diff >= 0.0005 and store_ref_green > 20 and store_ref_red <= 50
                    and store_ref_png.stat().st_size > 8000
                )
                qmp_mouse(1044, 264)
                time.sleep(1.6)
                rm_shot = qmp_screendump(str(store_rm_ppm)) and store_rm_ppm.is_file()
                if rm_shot:
                    ppm_to_png(store_rm_ppm, store_rm_png)
                    store_rm_diff = ppm_diff_ratio(store_ref_ppm, store_rm_ppm)
                    store_rm_green = color_pixels(store_rm_ppm, 164, 550, 1100, 574, "green")
                    store_rm_red = color_pixels(store_rm_ppm, 988, 246, 1100, 282, "red")
                    store_gui_list_remove = strip_ansi(run_cmd(
                        "echo; test -e /var/lib/xyldara/store/apps/org.xyldara.xyr-probe.xyldara && echo gui_pkg_removed=no || echo gui_pkg_removed=yes; "
                        "xyldara-store list; echo GUI_REMOVE_END", "GUI_REMOVE_END", timeout=15.0))
                store_rm_ok = (
                    rm_shot and store_rm_diff >= 0.002 and store_rm_red > 500 and store_rm_green > 20
                    and store_rm_png.stat().st_size > 8000
                    and has_output_line(store_gui_list_remove, "gui_pkg_removed=yes")
                    and has_output_line(store_gui_list_remove, "XYR_STORE_PACKAGE id=org.xyldara.xyr-probe name=XYR Sandbox Probe version=0.1.0 permissions=none status=available installed_version=none signature=trusted:xyldara-live.pem")
                )
            store_closed = False
            store_back_diff = 1.0
            if store_proc and store_shot:
                qmp_key("alt", "f4")
                store_closed = wait_gone("xyldara-store", 8.0)
                if not store_closed:
                    run_cmd("echo; pkill -x xyldara-store; sleep 1; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
                time.sleep(1.2)
                if qmp_screendump(str(store_back_ppm)) and store_back_ppm.is_file():
                    store_back_diff = ppm_diff_ratio(ppm, store_back_ppm)
            store_gui_ok = (store_proc and store_shot and store_png_ok and store_diff >= 0.05 and store_frame_ok
                            and store_inst_ok and store_ref_ok and store_rm_ok and store_closed and store_back_diff < 0.02)
            store_gui_detail = (
                f"Xyldara Store window (frame {store_frame}): diff {store_diff:.1%} vs desktop; row 0 Install click "
                f"(screen 1044,264) installed org.xyldara.xyr-probe (button red pixels {store_btn_red_before} -> {store_inst_red}, "
                f"status green {store_inst_green}, screenshot diff {store_inst_diff:.1%}); xyldara-store list showed status=installed "
                f"and `xyldara-store run` printed XYR_RUN_READY + XYR_PROBE_DONE (rc 0); Refresh click (screen 1068,137) refreshed "
                f"the catalog (diff {store_ref_diff:.1%}, green {store_ref_green}); a second row 0 click removed the probe "
                f"(file absent, status=available, diff {store_rm_diff:.1%}, red {store_rm_red}, green {store_rm_green}); Alt+F4 "
                f"closed the window and returned to the desktop (diff {store_back_diff:.1%})"
                if store_gui_ok else
                f"Store window mismatch: proc={store_proc} shot={store_shot} diff={store_diff:.1%} frame={store_frame} "
                f"frame_ok={store_frame_ok} install={store_inst_ok} refresh={store_ref_ok} remove={store_rm_ok} "
                f"closed={store_closed} back_diff={store_back_diff:.1%}")
            check(names[79], store_gui_ok, store_gui_detail)

            # ---- Xyldara Browser 0.1: headless Qt WebEngine (Chromium) engine
            # check. `check` loads a page offscreen, waits for loadFinished,
            # runs JavaScript in the page, reports tracker requests blocked by
            # the domain blocklist, and exits (0 ok, 2 usage, 3 load failed).
            browser_cli_setup = strip_ansi(run_cmd(
                "echo; printf '# test blocklist\\ntracker.xyldara.test\\n' > /tmp/xyldara-browser-test.conf; "
                "echo blocklist_domains=$(grep -Evc '^[[:space:]]*(#|$)' /etc/xyldara/browser/blocklist.conf); "
                "xyldara-browser version; echo version_rc=$?; "
                "xyldara-browser info; echo info_rc=$?; "
                "test -x /usr/local/bin/xyldara-browser && test -L /usr/local/bin/yee-browser && "
                "test -f /usr/share/applications/xyldara-browser.desktop && test -f /usr/share/xyldara/browser/main.qml && "
                "test -f /etc/xyldara/browser/blocklist.conf && test -f /usr/lib/qt6/QtWebEngineProcess && "
                "echo browser_files=yes || echo browser_files=no; "
                "echo XYLDARA_END", "XYLDARA_END", timeout=15.0))
            browser_info_out = strip_ansi(run_cmd(
                "echo; xyldara-browser info --json; echo; echo BROWSER_INFO_END", "BROWSER_INFO_END", timeout=15.0))
            browser_info = extract_json(browser_info_out)
            browser_start_out = strip_ansi(run_cmd(
                "echo; timeout 40 xyldara-browser check xyldara://start; echo start_rc=$?; echo BROWSER_START_END",
                "BROWSER_START_END", timeout=50.0))
            browser_privacy_out = strip_ansi(run_cmd(
                "echo; timeout 40 xyldara-browser check xyldara://privacy; echo privacy_rc=$?; echo BROWSER_PRIVACY_END",
                "BROWSER_PRIVACY_END", timeout=50.0))
            browser_track_html = ('<html><head><title>Tracker Test</title></head><body><h1 id="h">before</h1>'
                                  '<img src="http://tracker.xyldara.test/pixel.png">'
                                  '<script>document.getElementById("h").textContent="JS_OK";</script>'
                                  '<script src="http://sub.tracker.xyldara.test/a.js"></script></body></html>')
            browser_plain_html = ('<html><head><title>Normal Page</title></head><body>'
                                  '<img src="http://other.xyldara.test/x.png">plain</body></html>')
            browser_track_url = "data:text/html," + urllib.parse.quote(browser_track_html, safe="")
            browser_plain_url = "data:text/html," + urllib.parse.quote(browser_plain_html, safe="")
            browser_track_out = strip_ansi(run_cmd(
                "echo; XYLDARA_BROWSER_BLOCKLIST=/tmp/xyldara-browser-test.conf timeout 40 xyldara-browser check '"
                + browser_track_url + "'; echo track_rc=$?; echo BROWSER_TRACK_END",
                "BROWSER_TRACK_END", timeout=50.0))
            browser_plain_out = strip_ansi(run_cmd(
                "echo; XYLDARA_BROWSER_BLOCKLIST=/tmp/xyldara-browser-test.conf timeout 40 xyldara-browser check '"
                + browser_plain_url + "'; echo plain_rc=$?; echo BROWSER_PLAIN_END",
                "BROWSER_PLAIN_END", timeout=50.0))
            browser_bad_out = strip_ansi(run_cmd(
                "echo; xyldara-browser check 'ftp://example.com/x'; echo ftp_rc=$?; "
                "xyldara-browser check 'javascript:alert(1)'; echo js_rc=$?; "
                "xyldara-browser check; echo nolink_rc=$?; "
                "xyldara-browser --bogus; echo bogus_rc=$?; echo BROWSER_BAD_END",
                "BROWSER_BAD_END", timeout=15.0))
            browser_files_ok = (
                has_output_line(browser_cli_setup, "blocklist_domains=16")
                and has_output_line(browser_cli_setup, "xyldara-browser 0.1.0 (Xyldara Browser, XYLDARA OS)")
                and has_output_line(browser_cli_setup, "version_rc=0")
                and has_output_line(browser_cli_setup, "info_rc=0")
                and has_output_line(browser_cli_setup, "browser_files=yes")
            )
            browser_info_ok = False
            if isinstance(browser_info, dict):
                browser_info_ok = (
                    browser_info.get("name") == "Xyldara Browser"
                    and browser_info.get("version") == "0.1.0"
                    and browser_info.get("engine") == "QtWebEngine"
                    and browser_info.get("profile") == "private"
                    and browser_info.get("home") == "xyldara://start"
                    and browser_info.get("blocklist") == "/etc/xyldara/browser/blocklist.conf"
                    and browser_info.get("blockedDomains") == 16
                    and bool(re.fullmatch(r"\d+\.\d+\.\d+", str(browser_info.get("webengine", ""))))
                    and bool(re.match(r"^\d+\.", str(browser_info.get("chromium", ""))))
                    and has_output_line(browser_cli_setup, "XYLDARA_BROWSER_INFO name=Xyldara Browser version=0.1.0")
                    and has_output_line(browser_cli_setup, "XYLDARA_BROWSER_INFO engine=QtWebEngine webengine=" + str(browser_info.get("webengine")) + " chromium=" + str(browser_info.get("chromium")))
                    and has_output_line(browser_cli_setup, "XYLDARA_BROWSER_INFO profile=private home=xyldara://start")
                    and has_output_line(browser_cli_setup, "XYLDARA_BROWSER_INFO blocklist=/etc/xyldara/browser/blocklist.conf domains=16")
                )
            browser_start_ok = (
                re.search(r"^XYLDARA_BROWSER_CHECK ok=1 url=xyldara://start title=Xyldara Start blocked=0 text=Xyldara Start Private start page - no history saved - tracker requests blocked Private session ready Privacy dashboard Blocked requests and the tracker blocklist\. About Xyldara Browser",
                          browser_start_out, re.M) is not None
                and has_output_line(browser_start_out, "start_rc=0")
            )
            browser_privacy_ok = (
                re.search(r"^XYLDARA_BROWSER_CHECK ok=1 url=xyldara://privacy title=Privacy Dashboard blocked=0 text=Privacy dashboard Private profile: off-the-record .*Tracker blocklist /etc/xyldara/browser/blocklist\.conf \(16 domains\)\.",
                          browser_privacy_out, re.M) is not None
                and has_output_line(browser_privacy_out, "privacy_rc=0")
            )
            browser_track_ok_cli = (
                re.search(r"^XYLDARA_BROWSER_CHECK ok=1 url=data:text/html,.* title=Tracker Test blocked=2 text=JS_OK\r?$",
                          browser_track_out, re.M) is not None
                and re.search(r"^XYLDARA_BROWSER_BLOCKED host=tracker\.xyldara\.test url=http://tracker\.xyldara\.test/pixel\.png count=[12]\r?$",
                              browser_track_out, re.M) is not None
                and re.search(r"^XYLDARA_BROWSER_BLOCKED host=sub\.tracker\.xyldara\.test url=http://sub\.tracker\.xyldara\.test/a\.js count=[12]\r?$",
                              browser_track_out, re.M) is not None
                and has_output_line(browser_track_out, "track_rc=0")
            )
            browser_plain_ok = (
                re.search(r"^XYLDARA_BROWSER_CHECK ok=1 url=data:text/html,.* title=Normal Page blocked=0 text=plain\r?$",
                          browser_plain_out, re.M) is not None
                and "XYLDARA_BROWSER_BLOCKED" not in browser_plain_out
                and has_output_line(browser_plain_out, "plain_rc=0")
            )
            browser_bad_ok = (
                has_output_line(browser_bad_out, "xyldara-browser: Only http, https, and xyldara:// addresses are allowed.")
                and has_output_line(browser_bad_out, "ftp_rc=2")
                and has_output_line(browser_bad_out, "js_rc=2")
                and has_output_line(browser_bad_out, "nolink_rc=2")
                and has_output_line(browser_bad_out, "bogus_rc=2")
            )
            browser_cli_ok = (browser_files_ok and browser_info_ok and browser_start_ok
                              and browser_privacy_ok and browser_track_ok_cli and browser_plain_ok and browser_bad_ok)
            browser_cli_detail = (
                "Xyldara Browser check: version/info (Qt WebEngine " + str(browser_info.get("webengine") if isinstance(browser_info, dict) else "?")
                + ", Chromium " + str(browser_info.get("chromium") if isinstance(browser_info, dict) else "?")
                + ", private profile, 16-domain blocklist); headless engine loaded xyldara://start and xyldara://privacy "
                "(built-in pages); a data: page ran JavaScript (text JS_OK) and its requests to tracker.xyldara.test and "
                "sub.tracker.xyldara.test were blocked (blocked=2, XYLDARA_BROWSER_BLOCKED markers) while an unlisted host was "
                "not blocked; ftp/javascript/unknown options exited 2"
                if browser_cli_ok else
                f"Browser check mismatch: files={browser_files_ok} info={browser_info_ok} start={browser_start_ok} "
                f"privacy={browser_privacy_ok} track={browser_track_ok_cli} plain={browser_plain_ok} bad={browser_bad_ok}")
            check(names[80], browser_cli_ok, browser_cli_detail)

            # ---- Xyldara Browser window: Qt WebEngine (Chromium) page view in
            # a 1000x560 labwc window. Content origin screen (140,108); header
            # 58 px; toolbar y 58..106 -> buttons at content y=82 (screen
            # y=190): Back (192,190), Forward (262,190), Reload (339,190),
            # Home (409,190), address field (740,190), Go (1082,190); Privacy
            # button (1068,137), Clear (964,137); page view content y 106..516
            # -> screen y 214..624; footer status text screen (164..940,
            # 624..668).
            browser_gui_html = ('<html><head><title>Tracker Test</title></head><body style="background:#4CC38A">'
                                '<h1>Tracker Test</h1><img src="http://tracker.xyldara.test/pixel.png"></body></html>')
            browser_gui_url = "data:text/html," + urllib.parse.quote(browser_gui_html, safe="")
            send("echo; printf 'tracker.xyldara.test\\n' > /tmp/xyldara-browser-test.conf; "
                 f"XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} XYLDARA_BROWSER_BLOCKLIST=/tmp/xyldara-browser-test.conf "
                 f"/usr/local/bin/xyldara-browser --url '{browser_gui_url}' >/tmp/xyldara-browser-gui.log 2>&1 & echo XYLDARA_BROWSER_BG")
            browser_proc = wait_proc("xyldara-browser", 15.0)

            def browser_log() -> str:
                return strip_ansi(run_cmd(
                    "echo; cat /tmp/xyldara-browser-gui.log 2>/dev/null; echo; echo BROWSER_LOG_END",
                    "BROWSER_LOG_END", timeout=8.0))

            def browser_wait_log(predicate, timeout: float = 25.0) -> str:
                deadline = time.monotonic() + timeout
                log = ""
                while time.monotonic() < deadline:
                    log = browser_log()
                    if predicate(log):
                        return log
                    time.sleep(0.8)
                return log

            browser_track_load_re = re.compile(
                r"^XYLDARA_BROWSER_LOAD ok=1 url=data:.* title=Tracker Test blocked=1\r?$", re.M)
            browser_log_track = (browser_wait_log(lambda t: browser_track_load_re.search(t) is not None, 40.0)
                                 if browser_proc else "")
            time.sleep(1.0)
            browser_track_ppm = artifacts / "xyldara-browser-tracker.ppm"
            browser_track_png = artifacts / "xyldara-browser-tracker.png"
            browser_track_shot = qmp_screendump(str(browser_track_ppm)) and browser_track_ppm.is_file()
            browser_track_diff = 0.0
            browser_frame = None
            browser_frame_ok = False
            browser_track_green = -1
            if browser_track_shot:
                ppm_to_png(browser_track_ppm, browser_track_png)
                browser_track_diff = ppm_diff_ratio(ppm, browser_track_ppm)
                browser_frame = window_frame(browser_track_ppm)
                browser_track_green = color_pixels(browser_track_ppm, 150, 225, 1130, 615, "green")
                browser_frame_ok = (
                    browser_frame is not None
                    and 995 <= browser_frame[2] - browser_frame[0] <= 1005
                    and 580 <= browser_frame[3] - browser_frame[1] <= 590
                )
            browser_log_track_ok = (
                "XYLDARA_BROWSER_READY version=0.1.0 engine=QtWebEngine" in browser_log_track
                and "profile=private" in browser_log_track
                and "blockedDomains=1" in browser_log_track
                and browser_track_load_re.search(browser_log_track) is not None
                and re.search(r"^XYLDARA_BROWSER_BLOCKED host=tracker\.xyldara\.test url=http://tracker\.xyldara\.test/pixel\.png count=1\r?$",
                              browser_log_track, re.M) is not None
            )
            browser_gui_track_ok = (
                browser_proc and browser_track_shot and browser_track_png.is_file()
                and browser_track_png.stat().st_size > 8000 and browser_track_diff >= 0.05
                and browser_frame_ok and browser_track_green > 150000 and browser_log_track_ok
            )

            browser_start2_ppm = artifacts / "xyldara-browser.ppm"
            browser_start2_png = artifacts / "xyldara-browser.png"
            browser_start2_load_re = re.compile(
                r"^XYLDARA_BROWSER_LOAD ok=1 url=xyldara://start title=Xyldara Start blocked=1\r?$", re.M)
            qmp_mouse(409, 190)
            browser_log_start = (browser_wait_log(lambda t: browser_start2_load_re.search(t) is not None, 25.0)
                                 if browser_gui_track_ok else "")
            time.sleep(1.0)
            browser_start_shot = (qmp_screendump(str(browser_start2_ppm)) and browser_start2_ppm.is_file()
                                  if browser_gui_track_ok else False)
            browser_start_diff = 0.0
            browser_start_red = browser_start_badge = browser_start_addr = -1
            if browser_start_shot:
                ppm_to_png(browser_start2_ppm, browser_start2_png)
                browser_start_diff = ppm_diff_ratio(ppm, browser_start2_ppm)
                browser_start_red = color_pixels(browser_start2_ppm, 300, 214, 1000, 222, "red")
                browser_start_badge = color_pixels(browser_start2_ppm, 180, 320, 520, 400, "green")
                browser_start_addr = bright_pixels(browser_start2_ppm, 460, 178, 1020, 202)
            browser_gui_start_ok = (
                browser_start_shot and browser_start2_png.is_file() and browser_start2_png.stat().st_size > 8000
                and browser_start_diff >= 0.05 and browser_start_red > 3000 and browser_start_badge > 400
                and browser_start_addr > 50 and browser_start2_load_re.search(browser_log_start) is not None
            )

            browser_priv_ppm = artifacts / "xyldara-browser-privacy.ppm"
            browser_priv_png = artifacts / "xyldara-browser-privacy.png"
            browser_priv_load_re = re.compile(
                r"^XYLDARA_BROWSER_LOAD ok=1 url=xyldara://privacy title=Privacy Dashboard blocked=1\r?$", re.M)
            qmp_mouse(1068, 137)
            browser_log_priv = (browser_wait_log(lambda t: browser_priv_load_re.search(t) is not None, 25.0)
                                if browser_gui_start_ok else "")
            time.sleep(1.0)
            browser_priv_shot = (qmp_screendump(str(browser_priv_ppm)) and browser_priv_ppm.is_file()
                                 if browser_gui_start_ok else False)
            browser_priv_blue = -1
            browser_priv_diff = 0.0
            if browser_priv_shot:
                ppm_to_png(browser_priv_ppm, browser_priv_png)
                browser_priv_blue = color_pixels(browser_priv_ppm, 300, 214, 1000, 222, "blue")
                browser_priv_diff = ppm_diff_ratio(browser_start2_ppm, browser_priv_ppm)
            browser_gui_priv_ok = (
                browser_priv_shot and browser_priv_png.is_file() and browser_priv_png.stat().st_size > 8000
                and browser_priv_blue > 3000 and browser_priv_diff >= 0.01
                and browser_priv_load_re.search(browser_log_priv) is not None
            )

            browser_backbtn_ppm = artifacts / "xyldara-browser-back.ppm"
            browser_backbtn_png = artifacts / "xyldara-browser-back.png"
            qmp_mouse(192, 190)
            browser_log_back = (browser_wait_log(lambda t: len(browser_start2_load_re.findall(t)) >= 2, 25.0)
                                if browser_gui_priv_ok else "")
            time.sleep(1.0)
            browser_backbtn_shot = (qmp_screendump(str(browser_backbtn_ppm)) and browser_backbtn_ppm.is_file()
                                    if browser_gui_priv_ok else False)
            browser_backbtn_red = browser_backbtn_green = -1
            if browser_backbtn_shot:
                ppm_to_png(browser_backbtn_ppm, browser_backbtn_png)
                browser_backbtn_red = color_pixels(browser_backbtn_ppm, 300, 214, 1000, 222, "red")
                browser_backbtn_green = color_pixels(browser_backbtn_ppm, 180, 320, 520, 400, "green")
            browser_gui_back_ok = (
                browser_backbtn_shot and browser_backbtn_png.is_file() and browser_backbtn_png.stat().st_size > 8000
                and browser_backbtn_red > 3000 and browser_backbtn_green > 400
                and len(browser_start2_load_re.findall(browser_log_back)) >= 2
            )

            browser_fwd_ppm = artifacts / "xyldara-browser-forward.ppm"
            browser_fwd_png = artifacts / "xyldara-browser-forward.png"
            qmp_mouse(262, 190)
            browser_log_fwd = (browser_wait_log(lambda t: len(browser_priv_load_re.findall(t)) >= 2, 25.0)
                               if browser_gui_back_ok else "")
            time.sleep(1.0)
            browser_fwd_shot = (qmp_screendump(str(browser_fwd_ppm)) and browser_fwd_ppm.is_file()
                                if browser_gui_back_ok else False)
            browser_fwd_blue = -1
            if browser_fwd_shot:
                ppm_to_png(browser_fwd_ppm, browser_fwd_png)
                browser_fwd_blue = color_pixels(browser_fwd_ppm, 300, 214, 1000, 222, "blue")
            browser_gui_fwd_ok = (
                browser_fwd_shot and browser_fwd_png.is_file() and browser_fwd_png.stat().st_size > 8000
                and browser_fwd_blue > 3000 and len(browser_priv_load_re.findall(browser_log_fwd)) >= 2
            )

            browser_about_ppm = artifacts / "xyldara-browser-about.ppm"
            browser_about_png = artifacts / "xyldara-browser-about.png"
            browser_about_load_re = re.compile(
                r"^XYLDARA_BROWSER_LOAD ok=1 url=xyldara://about title=About Xyldara Browser blocked=1\r?$", re.M)
            browser_log_about = ""
            browser_about_shot = False
            browser_about_bright = -1
            browser_about_diff = 0.0
            if browser_gui_fwd_ok:
                qmp_mouse(740, 190)
                time.sleep(0.6)
                qmp_type("xyldara://about")
                time.sleep(0.4)
                qmp_key("ret")
                browser_log_about = browser_wait_log(lambda t: browser_about_load_re.search(t) is not None, 30.0)
                time.sleep(1.0)
                browser_about_shot = qmp_screendump(str(browser_about_ppm)) and browser_about_ppm.is_file()
                if browser_about_shot:
                    ppm_to_png(browser_about_ppm, browser_about_png)
                    browser_about_bright = bright_pixels(browser_about_ppm, 300, 214, 1000, 222)
                    browser_about_diff = ppm_diff_ratio(browser_priv_ppm, browser_about_ppm)
            browser_gui_about_ok = (
                browser_about_shot and browser_about_png.is_file() and browser_about_png.stat().st_size > 8000
                and browser_about_bright > 3000 and browser_about_diff >= 0.01
                and browser_about_load_re.search(browser_log_about) is not None
            )

            browser_clear_ppm = artifacts / "xyldara-browser-cleared.ppm"
            browser_clear_png = artifacts / "xyldara-browser-cleared.png"
            qmp_mouse(964, 137)
            browser_log_clear = (browser_wait_log(lambda t: "XYLDARA_BROWSER_CLEAR ok=1" in t, 12.0)
                                 if browser_gui_about_ok else "")
            time.sleep(0.8)
            browser_clear_shot = (qmp_screendump(str(browser_clear_ppm)) and browser_clear_ppm.is_file()
                                  if browser_gui_about_ok else False)
            browser_clear_green = -1
            if browser_clear_shot:
                ppm_to_png(browser_clear_ppm, browser_clear_png)
                browser_clear_green = color_pixels(browser_clear_ppm, 164, 626, 940, 666, "green")
            browser_gui_clear_ok = (
                browser_clear_shot and browser_clear_green > 20 and "XYLDARA_BROWSER_CLEAR ok=1" in browser_log_clear
            )

            qmp_mouse(409, 190)
            browser_log_home = (browser_wait_log(lambda t: len(browser_start2_load_re.findall(t)) >= 3, 25.0)
                                if browser_gui_clear_ok else "")
            browser_gui_home_ok = len(browser_start2_load_re.findall(browser_log_home)) >= 3

            browser_closed = False
            browser_back_diff = 1.0
            browser_back_ppm = artifacts / "xyldara-browser-desktop-back.ppm"
            browser_back_png = artifacts / "xyldara-browser-desktop-back.png"
            if browser_proc:
                qmp_key("alt", "f4")
                browser_closed = wait_gone("xyldara-browser", 12.0)
                if not browser_closed:
                    run_cmd("echo; pkill -x xyldara-browser; pkill -f QtWebEngineProcess; sleep 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                time.sleep(1.2)
                if qmp_screendump(str(browser_back_ppm)) and browser_back_ppm.is_file():
                    ppm_to_png(browser_back_ppm, browser_back_png)
                    browser_back_diff = ppm_diff_ratio(ppm, browser_back_ppm)
            run_cmd("echo; rm -f /tmp/xyldara-browser-test.conf; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)

            browser_gui_ok = (
                browser_gui_track_ok and browser_gui_start_ok and browser_gui_priv_ok
                and browser_gui_back_ok and browser_gui_fwd_ok and browser_gui_about_ok
                and browser_gui_clear_ok and browser_gui_home_ok and browser_closed
                and browser_back_diff < 0.02
            )
            browser_gui_detail = (
                f"Xyldara Browser window (frame {browser_frame}, Qt WebEngine): a data: page with a blocked tracker request "
                f"loaded (blocked=1, XYLDARA_BROWSER_BLOCKED marker, page green pixels {browser_track_green}, diff "
                f"{browser_track_diff:.1%} vs desktop); Home (screen 409,190) opened xyldara://start (red bar "
                f"{browser_start_red}, green badge {browser_start_badge}, address text {browser_start_addr}, diff "
                f"{browser_start_diff:.1%}); Privacy (1068,137) opened the privacy dashboard (blue bar {browser_priv_blue}, "
                f"diff {browser_priv_diff:.1%}); Back (192,190) and Forward (262,190) reloaded start and privacy; a click in "
                f"the address bar with the typed address xyldara://about and Enter opened the about page (amber bar brightness "
                f"{browser_about_bright}, diff {browser_about_diff:.1%}); Clear (964,137) printed XYLDARA_BROWSER_CLEAR and the "
                f"status line stayed green ({browser_clear_green}); Alt+F4 closed the window and returned to the desktop "
                f"(diff {browser_back_diff:.1%})"
                if browser_gui_ok else
                f"Browser window mismatch: proc={browser_proc} track={browser_gui_track_ok} (shot={browser_track_shot}, "
                f"diff={browser_track_diff:.1%}, frame={browser_frame}, green={browser_track_green}, log={browser_log_track_ok}) "
                f"start={browser_gui_start_ok} (red={browser_start_red}, badge={browser_start_badge}, addr={browser_start_addr}, diff={browser_start_diff:.1%}) "
                f"privacy={browser_gui_priv_ok} (blue={browser_priv_blue}, diff={browser_priv_diff:.1%}) back={browser_gui_back_ok} "
                f"(red={browser_backbtn_red}, green={browser_backbtn_green}) forward={browser_gui_fwd_ok} (blue={browser_fwd_blue}) "
                f"about={browser_gui_about_ok} (bright={browser_about_bright}, diff={browser_about_diff:.1%}) "
                f"clear={browser_gui_clear_ok} (green={browser_clear_green}) home={browser_gui_home_ok} "
                f"closed={browser_closed} back_diff={browser_back_diff:.1%}"
            )
            check(names[81], browser_gui_ok, browser_gui_detail)

            # ---- Xyldara Defender 0.1 CLI check: signed signature database
            # and signed integrity baseline, clean and bad scans, non-root
            # quarantine refusal, quarantine/restore/delete, tamper detection,
            # audit log, and usage errors.
            defender_files_out = strip_ansi(run_cmd(
                "echo; xyldara-defender version; echo version_rc=$?; "
                "xyldara-defender info; echo info_rc=$?; "
                "xyldara-defender signatures; echo signatures_rc=$?; "
                "test -x /usr/local/bin/xyldara-defender && test -L /usr/local/bin/yee-defender && "
                "test -f /usr/share/applications/xyldara-defender.desktop && "
                "test -f /usr/share/xyldara/defender/main.qml && "
                "test -f /etc/xyldara/defender/signatures.json && "
                "test -f /etc/xyldara/defender/signatures.json.sig && "
                "test -f /etc/xyldara/defender/trusted/xyldara-defender-live.pem && "
                "test -f /usr/share/xyldara/defender/integrity.sha256 && "
                "test -f /usr/share/xyldara/defender/integrity.sha256.sig && "
                "echo defender_files=yes || echo defender_files=no; echo DEFENDER_FILES_END",
                "DEFENDER_FILES_END", timeout=20.0))
            defender_info_out = strip_ansi(run_cmd(
                "echo; xyldara-defender info --json; echo; echo DEFENDER_INFO_END",
                "DEFENDER_INFO_END", timeout=15.0))
            defender_info = extract_json(defender_info_out)
            run_cmd(
                "echo; rm -rf /tmp/xyldara-defender-test /var/lib/xyldara/defender; "
                "mkdir -p /tmp/xyldara-defender-test/clean /tmp/xyldara-defender-test/bad; "
                "printf 'hello clean\\n' > /tmp/xyldara-defender-test/clean/note.txt; "
                "printf 'XYLDARA_DEFENDER_TEST_MARKER payload\\n' > /tmp/xyldara-defender-test/bad/marker.txt; "
                "printf 'XYLDARA_DEFENDER_HASH_TEST_FILE\\n' > /tmp/xyldara-defender-test/bad/hash.txt; "
                "echo DEFENDER_SETUP_END", "DEFENDER_SETUP_END", timeout=10.0)
            defender_clean_out = strip_ansi(run_cmd(
                "echo; xyldara-defender scan /tmp/xyldara-defender-test/clean; echo clean_rc=$?; "
                "runuser -l xyldara -c 'xyldara-defender scan /tmp/xyldara-defender-test/clean'; echo user_scan_rc=$?; "
                "echo DEFENDER_CLEAN_END", "DEFENDER_CLEAN_END", timeout=20.0))
            defender_bad_out = strip_ansi(run_cmd(
                "echo; xyldara-defender scan /tmp/xyldara-defender-test/bad; echo bad_rc=$?; echo DEFENDER_BAD_END",
                "DEFENDER_BAD_END", timeout=20.0))
            defender_json_out = strip_ansi(run_cmd(
                "echo; xyldara-defender scan --json /tmp/xyldara-defender-test/bad; echo json_rc=$?; echo DEFENDER_JSON_END",
                "DEFENDER_JSON_END", timeout=20.0))
            defender_json = extract_json(defender_json_out)
            defender_user_q_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-defender scan --quarantine /tmp/xyldara-defender-test/bad'; "
                "echo user_q_rc=$?; "
                "test -f /tmp/xyldara-defender-test/bad/marker.txt && test -f /tmp/xyldara-defender-test/bad/hash.txt "
                "&& echo files_kept=yes || echo files_kept=no; echo DEFENDER_USERQ_END",
                "DEFENDER_USERQ_END", timeout=20.0))
            defender_q_out = strip_ansi(run_cmd(
                "echo; xyldara-defender scan --quarantine /tmp/xyldara-defender-test/bad; echo quarantine_rc=$?; "
                "test ! -e /tmp/xyldara-defender-test/bad/marker.txt && test ! -e /tmp/xyldara-defender-test/bad/hash.txt "
                "&& echo files_gone=yes || echo files_gone=no; "
                "stat -c 'mode=%a' /var/lib/xyldara/defender/quarantine/*.bin | sort | uniq -c; "
                "stat -c 'dirmode=%a' /var/lib/xyldara/defender/quarantine; "
                "xyldara-defender quarantine list; echo qlist_rc=$?; echo DEFENDER_Q_END",
                "DEFENDER_Q_END", timeout=20.0))
            defender_ids = {m.group(2): m.group(1) for m in re.finditer(
                r"^XYLDARA_DEFENDER_QUARANTINE id=(\S+) original=/tmp/xyldara-defender-test/bad/(\S+) rule=(\S+)",
                defender_q_out, re.M)}
            marker_qid = defender_ids.get("marker.txt", "")
            hash_qid = defender_ids.get("hash.txt", "")
            defender_restore_out = strip_ansi(run_cmd(
                "echo; xyldara-defender quarantine restore " + marker_qid + "; echo restore_rc=$?; "
                "test -f /tmp/xyldara-defender-test/bad/marker.txt && grep -q XYLDARA_DEFENDER_TEST_MARKER "
                "/tmp/xyldara-defender-test/bad/marker.txt && echo marker_back=yes || echo marker_back=no; "
                "xyldara-defender quarantine restore " + marker_qid + "; echo restore_again_rc=$?; "
                "echo DEFENDER_RESTORE_END", "DEFENDER_RESTORE_END", timeout=15.0))
            defender_delete_out = strip_ansi(run_cmd(
                "echo; xyldara-defender quarantine delete " + hash_qid + "; echo delete_rc=$?; "
                "test ! -e /var/lib/xyldara/defender/quarantine/" + hash_qid + ".bin && echo bin_gone=yes || echo bin_gone=no; "
                "xyldara-defender quarantine list; echo qlist2_rc=$?; echo DEFENDER_DELETE_END",
                "DEFENDER_DELETE_END", timeout=15.0))
            defender_int_out = strip_ansi(run_cmd(
                "echo; xyldara-defender integrity; echo integrity_rc=$?; "
                "cp /etc/os-release /tmp/xyldara-defender-test/os-release.bak; "
                "echo '# defender tamper' >> /etc/os-release; "
                "xyldara-defender integrity; echo tamper_rc=$?; "
                "cp /tmp/xyldara-defender-test/os-release.bak /etc/os-release; "
                "xyldara-defender integrity; echo fixed_rc=$?; "
                "cp /etc/xyldara/defender/signatures.json /tmp/xyldara-defender-test/sig.bak; "
                "echo ' ' >> /etc/xyldara/defender/signatures.json; "
                "xyldara-defender scan /tmp/xyldara-defender-test/clean; echo badsig_rc=$?; "
                "cp /tmp/xyldara-defender-test/sig.bak /etc/xyldara/defender/signatures.json; "
                "xyldara-defender scan /tmp/xyldara-defender-test/clean; echo fixedscan_rc=$?; "
                "echo DEFENDER_INT_END", "DEFENDER_INT_END", timeout=25.0))
            defender_log_out = strip_ansi(run_cmd(
                "echo; xyldara-defender log; echo log_rc=$?; "
                "xyldara-defender bogus; echo bogus_rc=$?; "
                "xyldara-defender scan; echo nopath_rc=$?; "
                "xyldara-defender quarantine restore q-does-not-exist; echo missing_rc=$?; "
                "rm -rf /tmp/xyldara-defender-test /var/lib/xyldara/defender; echo DEFENDER_LOG_END",
                "DEFENDER_LOG_END", timeout=20.0))

            defender_files_ok = (
                has_output_line(defender_files_out, "xyldara-defender 0.1.0 (Xyldara Defender, XYLDARA OS)")
                and has_output_line(defender_files_out, "version_rc=0")
                and has_output_line(defender_files_out, "info_rc=0")
                and has_output_line(defender_files_out, "signatures_rc=0")
                and has_output_line(defender_files_out, "defender_files=yes")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_INFO name=Xyldara Defender version=0.1.0")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_INFO signatures=/etc/xyldara/defender/signatures.json name=\"XYLDARA Defender Test Signatures\" rules=3 key=xyldara-defender-live.pem")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_INFO integrity=/usr/share/xyldara/defender/integrity.sha256 files=29 key=xyldara-defender-live.pem")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_INFO quarantine=/var/lib/xyldara/defender/quarantine entries=0")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_SIGNATURES file=/etc/xyldara/defender/signatures.json name=\"XYLDARA Defender Test Signatures\" rules=3 key=xyldara-defender-live.pem")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_RULE id=XYD-TEST-MARKER kind=pattern name=\"XYLDARA Defender test marker\"")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_RULE id=XYD-TEST-HASH kind=sha256 name=\"XYLDARA Defender test file (hash)\"")
                and has_output_line(defender_files_out, "XYLDARA_DEFENDER_RULE id=XYD-EICAR kind=sha256 name=\"EICAR antivirus test file\"")
            )
            defender_info_ok = False
            if isinstance(defender_info, dict):
                sig = defender_info.get("signatures") if isinstance(defender_info.get("signatures"), dict) else {}
                integ = defender_info.get("integrity") if isinstance(defender_info.get("integrity"), dict) else {}
                quar = defender_info.get("quarantine") if isinstance(defender_info.get("quarantine"), dict) else {}
                defender_info_ok = (
                    defender_info.get("name") == "Xyldara Defender"
                    and defender_info.get("version") == "0.1.0"
                    and sig.get("name") == "XYLDARA Defender Test Signatures"
                    and sig.get("rules") == 3
                    and sig.get("trustedKey") == "xyldara-defender-live.pem"
                    and integ.get("files") == 29
                    and integ.get("trustedKey") == "xyldara-defender-live.pem"
                    and quar.get("entries") == 0
                )
            defender_clean_ok = (
                has_output_line(defender_clean_out, "XYLDARA_DEFENDER_SCAN files=1 threats=0 clean=1 path=/tmp/xyldara-defender-test/clean")
                and has_output_line(defender_clean_out, "clean_rc=0")
                and "XYLDARA_DEFENDER_THREAT" not in defender_clean_out
                and has_output_line(defender_clean_out, "user_scan_rc=0")
            )
            defender_bad_ok = (
                re.search(r'^XYLDARA_DEFENDER_THREAT path=/tmp/xyldara-defender-test/bad/hash\.txt rule=XYD-TEST-HASH kind=sha256 name="XYLDARA Defender test file \(hash\)" sha256=[0-9a-f]{64}\r?$',
                          defender_bad_out, re.M) is not None
                and re.search(r'^XYLDARA_DEFENDER_THREAT path=/tmp/xyldara-defender-test/bad/marker\.txt rule=XYD-TEST-MARKER kind=pattern name="XYLDARA Defender test marker" sha256=[0-9a-f]{64}\r?$',
                              defender_bad_out, re.M) is not None
                and has_output_line(defender_bad_out, "XYLDARA_DEFENDER_SCAN files=2 threats=2 clean=0 path=/tmp/xyldara-defender-test/bad")
                and has_output_line(defender_bad_out, "bad_rc=4")
            )
            defender_json_ok = (
                isinstance(defender_json, dict)
                and defender_json.get("clean") is False
                and defender_json.get("files") == 2
                and isinstance(defender_json.get("threats"), list)
                and len(defender_json["threats"]) == 2
                and {t.get("rule") for t in defender_json["threats"]} == {"XYD-TEST-HASH", "XYD-TEST-MARKER"}
                and has_output_line(defender_json_out, "json_rc=4")
            )
            defender_userq_ok = (
                has_output_line(defender_user_q_out, "user_q_rc=3")
                and has_output_line(defender_user_q_out, "files_kept=yes")
                and "xyldara-defender: cannot" in defender_user_q_out
                and "XYLDARA_DEFENDER_QUARANTINE id=" not in defender_user_q_out
            )
            defender_q_ok = (
                bool(marker_qid) and bool(hash_qid) and marker_qid != hash_qid
                and has_output_line(defender_q_out, "quarantine_rc=4")
                and has_output_line(defender_q_out, "files_gone=yes")
                and "2 mode=600" in defender_q_out
                and has_output_line(defender_q_out, "dirmode=700")
                and has_output_line(defender_q_out, "XYLDARA_DEFENDER_QUARANTINE_LIST entries=2")
                and has_output_line(defender_q_out, "qlist_rc=0")
                and ("XYLDARA_DEFENDER_QUARANTINE id=" + marker_qid + " original=/tmp/xyldara-defender-test/bad/marker.txt rule=XYD-TEST-MARKER ") in defender_q_out
                and ("XYLDARA_DEFENDER_QUARANTINE id=" + hash_qid + " original=/tmp/xyldara-defender-test/bad/hash.txt rule=XYD-TEST-HASH ") in defender_q_out
            )
            defender_restore_ok = (
                bool(marker_qid)
                and has_output_line(defender_restore_out, "restore_rc=0")
                and has_output_line(defender_restore_out, "XYLDARA_DEFENDER_RESTORE ok=1 id=" + marker_qid + " path=/tmp/xyldara-defender-test/bad/marker.txt")
                and has_output_line(defender_restore_out, "marker_back=yes")
                and has_output_line(defender_restore_out, "restore_again_rc=3")
                and "quarantine entry not found" in defender_restore_out
            )
            defender_delete_ok = (
                bool(hash_qid)
                and has_output_line(defender_delete_out, "delete_rc=0")
                and has_output_line(defender_delete_out, "XYLDARA_DEFENDER_DELETE ok=1 id=" + hash_qid + " path=/tmp/xyldara-defender-test/bad/hash.txt")
                and has_output_line(defender_delete_out, "bin_gone=yes")
                and has_output_line(defender_delete_out, "XYLDARA_DEFENDER_QUARANTINE_LIST entries=0")
                and has_output_line(defender_delete_out, "qlist2_rc=0")
            )
            defender_integrity_ok = (
                has_output_line(defender_int_out, "XYLDARA_DEFENDER_INTEGRITY ok=1 checked=29 mismatches=0 missing=0")
                and has_output_line(defender_int_out, "integrity_rc=0")
                and re.search(r"^XYLDARA_DEFENDER_MISMATCH path=/usr/lib/os-release expected=[0-9a-f]{64} actual=[0-9a-f]{64}\r?$",
                              defender_int_out, re.M) is not None
                and has_output_line(defender_int_out, "XYLDARA_DEFENDER_INTEGRITY ok=0 checked=29 mismatches=1 missing=0")
                and has_output_line(defender_int_out, "tamper_rc=4")
                and has_output_line(defender_int_out, "fixed_rc=0")
                and "signature database is not trusted" in defender_int_out
                and has_output_line(defender_int_out, "badsig_rc=3")
                and has_output_line(defender_int_out, "fixedscan_rc=0")
            )
            defender_log_ok = (
                has_output_line(defender_log_out, "log_rc=0")
                and '"action":"quarantine"' in defender_log_out
                and '"action":"restore"' in defender_log_out
                and '"action":"delete"' in defender_log_out
                and '"action":"integrity"' in defender_log_out
                and "unknown command: bogus" in defender_log_out
                and has_output_line(defender_log_out, "bogus_rc=2")
                and has_output_line(defender_log_out, "nopath_rc=2")
                and has_output_line(defender_log_out, "missing_rc=3")
                and "quarantine entry not found" in defender_log_out
            )
            defender_cli_ok = (
                defender_files_ok and defender_info_ok and defender_clean_ok and defender_bad_ok
                and defender_json_ok and defender_userq_ok and defender_q_ok and defender_restore_ok
                and defender_delete_ok and defender_integrity_ok and defender_log_ok
            )
            defender_cli_detail = (
                "Xyldara Defender CLI: signed signature database (3 rules: pattern, test-file hash, EICAR "
                "hash) and signed integrity baseline (29 files) verified; clean scan 1 file (rc 0) as root "
                "and as xyldara; bad scan found 2 threats (XYD-TEST-HASH, XYD-TEST-MARKER; rc 4, JSON scan "
                "too); non-root scan --quarantine refused (rc 3, files kept); root scan --quarantine moved "
                "both files (mode 600 in a 0700 directory); restore returned marker.txt (rc 0, second "
                "restore rc 3); delete removed hash.txt; tampered /usr/lib/os-release detected (ok=0 "
                "checked=29 mismatches=1, rc 4) and the restored file verified again; a tampered "
                "signatures.json was refused (rc 3); the audit log records scan, quarantine, restore, "
                "delete, and integrity events; unknown command and missing scan path exited 2, missing "
                "quarantine id exited 3"
                if defender_cli_ok else
                f"Defender CLI mismatch: files={defender_files_ok} info={defender_info_ok} "
                f"clean={defender_clean_ok} bad={defender_bad_ok} json={defender_json_ok} "
                f"userq={defender_userq_ok} q={defender_q_ok} restore={defender_restore_ok} "
                f"delete={defender_delete_ok} integrity={defender_integrity_ok} log={defender_log_ok}"
            )
            check(names[82], defender_cli_ok, defender_cli_detail)

            # ---- Xyldara Defender window: 1000x560 Qt Quick window on the
            # root desktop. Content origin screen (140,108); header 58 px;
            # action bar y 58..106 -> Integrity check (screen 936,190), Scan
            # (screen 1068,190); detections panel x 16..616, rows at window
            # y 158+64i -> row 0 Quarantine (screen 676,294), row 1
            # (676,358); quarantine panel x 632..984, row 0 Restore (screen
            # 1054,294); footer status text screen (164..900, 626..666).
            send("echo; rm -rf /var/lib/xyldara/defender /home/xyldara/defender-demo; "
                 "mkdir -p /home/xyldara/defender-demo/clean; "
                 "printf 'clean note\\n' > /home/xyldara/defender-demo/clean/note.txt; "
                 "printf 'XYLDARA_DEFENDER_TEST_MARKER payload\\n' > /home/xyldara/defender-demo/marker.txt; "
                 "printf 'XYLDARA_DEFENDER_HASH_TEST_FILE\\n' > /home/xyldara/defender-demo/hash.txt; "
                 f"XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                 "XYLDARA_DEFENDER_SCAN_PATH=/home/xyldara/defender-demo "
                 "/usr/local/bin/xyldara-defender >/tmp/xyldara-defender-gui.log 2>&1 & echo XYLDARA_DEFENDER_BG")
            defender_proc = wait_proc("xyldara-defender", 15.0)

            def defender_log() -> str:
                return strip_ansi(run_cmd(
                    "echo; cat /tmp/xyldara-defender-gui.log 2>/dev/null; echo; echo DEFENDER_LOG_END",
                    "DEFENDER_LOG_END", timeout=8.0))

            def defender_wait_log(predicate, timeout: float = 25.0) -> str:
                deadline = time.monotonic() + timeout
                log = ""
                while time.monotonic() < deadline:
                    log = defender_log()
                    if predicate(log):
                        return log
                    time.sleep(0.8)
                return log

            defender_ready_re = re.compile(
                r"^XYLDARA_DEFENDER_READY version=0\.1\.0 signatureRules=3 integrityFiles=29 "
                r"scanPath=/home/xyldara/defender-demo\r?$", re.M)
            defender_log_ready = (defender_wait_log(lambda t: defender_ready_re.search(t) is not None, 25.0)
                                  if defender_proc else "")
            time.sleep(1.0)
            defender_init_ppm = artifacts / "xyldara-defender.ppm"
            defender_init_png = artifacts / "xyldara-defender.png"
            defender_init_shot = (qmp_screendump(str(defender_init_ppm)) and defender_init_ppm.is_file()
                                  if defender_proc else False)
            defender_init_diff = 0.0
            defender_frame = None
            defender_frame_ok = False
            if defender_init_shot:
                ppm_to_png(defender_init_ppm, defender_init_png)
                defender_init_diff = ppm_diff_ratio(ppm, defender_init_ppm)
                defender_frame = window_frame(defender_init_ppm)
                defender_frame_ok = (
                    defender_frame is not None
                    and 995 <= defender_frame[2] - defender_frame[0] <= 1005
                    and 580 <= defender_frame[3] - defender_frame[1] <= 590
                )
            defender_ready_ok = (
                defender_proc and defender_ready_re.search(defender_log_ready) is not None
                and defender_init_shot and defender_init_png.is_file()
                and defender_init_png.stat().st_size > 8000 and defender_init_diff >= 0.05
                and defender_frame_ok
            )

            defender_scan_ppm = artifacts / "xyldara-defender-scan.ppm"
            defender_scan_png = artifacts / "xyldara-defender-scan.png"
            defender_scan_re = re.compile(
                r"^XYLDARA_DEFENDER_SCAN files=3 threats=2 clean=0 path=/home/xyldara/defender-demo\r?$", re.M)
            qmp_mouse(1068, 190)
            defender_log_scan = (defender_wait_log(lambda t: defender_scan_re.search(t) is not None, 20.0)
                                 if defender_ready_ok else "")
            time.sleep(1.0)
            defender_scan_shot = (qmp_screendump(str(defender_scan_ppm)) and defender_scan_ppm.is_file()
                                  if defender_ready_ok else False)
            defender_scan_diff = 0.0
            defender_scan_red0 = defender_scan_red1 = -1
            if defender_scan_shot:
                ppm_to_png(defender_scan_ppm, defender_scan_png)
                defender_scan_diff = ppm_diff_ratio(defender_init_ppm, defender_scan_ppm)
                defender_scan_red0 = color_pixels(defender_scan_ppm, 620, 278, 732, 310, "red")
                defender_scan_red1 = color_pixels(defender_scan_ppm, 620, 342, 732, 374, "red")
            defender_gui_scan_ok = (
                defender_scan_shot and defender_scan_png.is_file() and defender_scan_png.stat().st_size > 8000
                and defender_scan_diff >= 0.01
                and defender_scan_red0 > 300 and defender_scan_red1 > 300
                and defender_scan_re.search(defender_log_scan) is not None
            )

            defender_q_ppm = artifacts / "xyldara-defender-quarantined.ppm"
            defender_q_png = artifacts / "xyldara-defender-quarantined.png"
            defender_q_re = re.compile(
                r"^XYLDARA_DEFENDER_QUARANTINE id=(\S+) original=/home/xyldara/defender-demo/hash\.txt rule=XYD-TEST-HASH\r?$", re.M)
            qmp_mouse(676, 294)
            defender_log_q = (defender_wait_log(lambda t: defender_q_re.search(t) is not None, 20.0)
                              if defender_gui_scan_ok else "")
            m_def_q = defender_q_re.search(defender_log_q)
            defender_qid = m_def_q.group(1) if m_def_q else ""
            time.sleep(0.8)
            defender_q_shot = (qmp_screendump(str(defender_q_ppm)) and defender_q_ppm.is_file()
                               if defender_gui_scan_ok else False)
            defender_q_red1 = -1
            defender_q_green = -1
            defender_q_diff = 0.0
            if defender_q_shot:
                ppm_to_png(defender_q_ppm, defender_q_png)
                defender_q_diff = ppm_diff_ratio(defender_scan_ppm, defender_q_ppm)
                defender_q_red1 = color_pixels(defender_q_ppm, 620, 342, 732, 374, "red")
                defender_q_green = color_pixels(defender_q_ppm, 164, 626, 900, 666, "green")
            defender_gui_q_ok = (
                defender_q_shot and defender_q_png.is_file() and defender_q_png.stat().st_size > 8000
                and bool(defender_qid) and defender_q_red1 < 60 and defender_q_green > 20
                and defender_q_diff >= 0.002
            )

            defender_r_ppm = artifacts / "xyldara-defender-restored.ppm"
            defender_r_png = artifacts / "xyldara-defender-restored.png"
            defender_r_re = (re.compile(
                r"^XYLDARA_DEFENDER_RESTORE ok=1 id=" + re.escape(defender_qid)
                + r" path=/home/xyldara/defender-demo/hash\.txt\r?$", re.M) if defender_qid else None)
            qmp_mouse(1054, 294)
            defender_log_r = (defender_wait_log(lambda t: defender_r_re.search(t) is not None, 20.0)
                              if defender_gui_q_ok and defender_r_re else "")
            time.sleep(0.8)
            defender_r_shot = (qmp_screendump(str(defender_r_ppm)) and defender_r_ppm.is_file()
                               if defender_gui_q_ok else False)
            defender_r_green = -1
            defender_r_diff = 0.0
            defender_restored_file = False
            if defender_r_shot:
                ppm_to_png(defender_r_ppm, defender_r_png)
                defender_r_diff = ppm_diff_ratio(defender_q_ppm, defender_r_ppm)
                defender_r_green = color_pixels(defender_r_ppm, 164, 626, 900, 666, "green")
                defender_restored_file = has_output_line(strip_ansi(run_cmd(
                    "echo; test -f /home/xyldara/defender-demo/hash.txt && echo returned=yes || echo returned=no; "
                    "echo DEF_R_END", "DEF_R_END", timeout=8.0)), "returned=yes")
            defender_gui_r_ok = (
                defender_r_shot and defender_r_png.is_file() and defender_r_png.stat().st_size > 8000
                and defender_restored_file and defender_r_green > 20 and defender_r_diff >= 0.002
                and defender_r_re is not None and defender_r_re.search(defender_log_r) is not None
            )

            defender_i_ppm = artifacts / "xyldara-defender-integrity.ppm"
            defender_i_png = artifacts / "xyldara-defender-integrity.png"
            defender_i_re = re.compile(
                r"^XYLDARA_DEFENDER_INTEGRITY ok=1 checked=29 mismatches=0 missing=0\r?$", re.M)
            qmp_mouse(936, 190)
            defender_log_i = (defender_wait_log(lambda t: defender_i_re.search(t) is not None, 20.0)
                              if defender_gui_r_ok else "")
            time.sleep(0.8)
            defender_i_shot = (qmp_screendump(str(defender_i_ppm)) and defender_i_ppm.is_file()
                               if defender_gui_r_ok else False)
            defender_i_green = -1
            defender_i_changed = -1
            if defender_i_shot:
                ppm_to_png(defender_i_ppm, defender_i_png)
                defender_i_green = color_pixels(defender_i_ppm, 164, 626, 900, 666, "green")
                defender_i_changed = changed_pixels(defender_r_ppm, defender_i_ppm, 164, 626, 900, 666)
            defender_gui_i_ok = (
                defender_i_shot and defender_i_png.is_file() and defender_i_png.stat().st_size > 8000
                and defender_i_green > 20 and defender_i_changed > 10
                and defender_i_re.search(defender_log_i) is not None
            )

            defender_closed = False
            defender_back_diff = 1.0
            defender_back_ppm = artifacts / "xyldara-defender-desktop-back.ppm"
            defender_back_png = artifacts / "xyldara-defender-desktop-back.png"
            if defender_proc:
                qmp_key("alt", "f4")
                defender_closed = wait_gone("xyldara-defender", 12.0)
                if not defender_closed:
                    run_cmd("echo; pkill -x xyldara-defender; sleep 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                time.sleep(1.2)
                if qmp_screendump(str(defender_back_ppm)) and defender_back_ppm.is_file():
                    ppm_to_png(defender_back_ppm, defender_back_png)
                    defender_back_diff = ppm_diff_ratio(ppm, defender_back_ppm)
            run_cmd("echo; rm -rf /home/xyldara/defender-demo /var/lib/xyldara/defender "
                    "/tmp/xyldara-defender-gui.log; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)

            defender_gui_ok = (
                defender_ready_ok and defender_gui_scan_ok and defender_gui_q_ok
                and defender_gui_r_ok and defender_gui_i_ok and defender_closed
                and defender_back_diff < 0.02
            )
            defender_gui_detail = (
                f"Xyldara Defender window (frame {defender_frame}, Qt Quick): ready; Scan (screen 1068,190) "
                f"checked 3 files and listed 2 detections (red Quarantine buttons {defender_scan_red0}/"
                f"{defender_scan_red1}, diff {defender_scan_diff:.1%} vs initial); Quarantine (676,294) moved "
                f"hash.txt to quarantine (id {defender_qid}, row 1 button red {defender_q_red1}, green status "
                f"{defender_q_green}, diff {defender_q_diff:.1%}); Restore (1054,294) returned hash.txt to the scan "
                f"folder (green status {defender_r_green}, diff {defender_r_diff:.1%}); Integrity check (936,190) "
                f"printed ok=1 checked=29 (green status {defender_i_green}, footer changed pixels "
                f"{defender_i_changed}); Alt+F4 closed the window and returned to the desktop "
                f"(diff {defender_back_diff:.1%})"
                if defender_gui_ok else
                f"Defender window mismatch: proc={defender_proc} ready={defender_ready_ok} "
                f"(log={defender_ready_re.search(defender_log_ready) is not None}, shot={defender_init_shot}, "
                f"diff={defender_init_diff:.1%}, frame={defender_frame}) scan={defender_gui_scan_ok} "
                f"(red0={defender_scan_red0}, red1={defender_scan_red1}, diff={defender_scan_diff:.1%}) "
                f"q={defender_gui_q_ok} (id={defender_qid}, red1={defender_q_red1}, green={defender_q_green}, "
                f"diff={defender_q_diff:.1%}) r={defender_gui_r_ok} (file={defender_restored_file}, "
                f"green={defender_r_green}, diff={defender_r_diff:.1%}) i={defender_gui_i_ok} "
                f"(green={defender_i_green}, changed={defender_i_changed}) closed={defender_closed} "
                f"back_diff={defender_back_diff:.1%}"
            )
            check(names[83], defender_gui_ok, defender_gui_detail)

            # ---- Xyldara AI OS integration 0.1 CLI check: the Xyldara AI 0.2.0
            # Python backend ships in the image with a read-only OS bridge.
            # Offline answers cover OS facts, time, arithmetic, text counts,
            # capability limits, and honest no-model fallback; local only.
            ai_files_out = strip_ansi(run_cmd(
                "echo; xyldara-ai version; echo version_rc=$?; "
                "xyldara-ai info; echo info_rc=$?; "
                "test -x /usr/local/bin/xyldara-ai && test -L /usr/local/bin/yee-ai && "
                "test -f /usr/share/applications/xyldara-ai.desktop && "
                "test -f /usr/share/xyldara/ai/main.qml && test -f /usr/share/xyldara/ai/AiButton.qml && "
                "test -f /usr/share/xyldara/ai/XyldaraEmblem.qml && test -x /usr/share/xyldara/ai/xyai && "
                "test -f /usr/share/xyldara/ai/xyldara_ai/os_integration.py && test -x /usr/bin/python3 && "
                "echo ai_files=yes || echo ai_files=no; echo AI_FILES_END",
                "AI_FILES_END", timeout=25.0))
            ai_status_out = strip_ansi(run_cmd(
                "echo; xyldara-ai status --json; echo; echo AI_STATUS_END", "AI_STATUS_END", timeout=20.0))
            ai_status = extract_json(ai_status_out)
            ai_math_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask --json 'What is 17 * 23?'; echo; echo AI_MATH_END",
                "AI_MATH_END", timeout=20.0))
            ai_math = extract_json(ai_math_out)
            ai_system_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask --json 'System info'; echo; echo AI_SYSTEM_END",
                "AI_SYSTEM_END", timeout=20.0))
            ai_system = extract_json(ai_system_out)
            ai_time_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask --json 'What time is it in UTC?'; echo; echo AI_TIME_END",
                "AI_TIME_END", timeout=20.0))
            ai_time = extract_json(ai_time_out)
            ai_count_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask --json 'Count words in: Xyldara AI is local today'; echo; echo AI_COUNT_END",
                "AI_COUNT_END", timeout=20.0))
            ai_count = extract_json(ai_count_out)
            ai_guard_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask --json 'Can Xyldara AI install drivers or control my computer?'; "
                "echo; echo AI_GUARD_END", "AI_GUARD_END", timeout=20.0))
            ai_guard = extract_json(ai_guard_out)
            ai_fallback_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask --json 'tell me a story about a dragon'; echo; echo AI_FALLBACK_END",
                "AI_FALLBACK_END", timeout=20.0))
            ai_fallback = extract_json(ai_fallback_out)
            ai_user_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-ai ask --json \"What is 6 * 7?\"'; echo user_ask_rc=$?; "
                "runuser -l xyldara -c 'xyldara-ai ask \"System info\"'; echo user_sys_rc=$?; echo AI_USER_END",
                "AI_USER_END", timeout=25.0))
            ai_user_json = extract_json(ai_user_out)
            ai_cli_out = strip_ansi(run_cmd(
                "echo; xyldara-ai ask 'What is 17 * 23?'; echo plain_rc=$?; "
                "xyldara-ai ask; echo empty_rc=$?; "
                "xyldara-ai bogus; echo bogus_rc=$?; "
                "xyldara-ai status --bogus; echo badopt_rc=$?; echo AI_CLI_END",
                "AI_CLI_END", timeout=20.0))

            ai_files_ok = (
                has_output_line(ai_files_out, "xyldara-ai 0.1.0 (Xyldara AI OS Integration, XYLDARA OS)")
                and has_output_line(ai_files_out, "version_rc=0")
                and has_output_line(ai_files_out, "info_rc=0")
                and has_output_line(ai_files_out, "ai_files=yes")
                and has_output_line(ai_files_out, "XYLDARA_AI_STATUS version=0.1.0 assistant=0.2.0 provider=offline model=none model_installed=0 runtime_installed=0 tools=5")
                and re.search(r'^XYLDARA_AI_OS name="XYLDARA OS" version=0\.7\.0 pretty="XYLDARA OS 0\.7\.0 Developer Preview" id=xyldara kernel=\S+ arch=x86_64\r?$', ai_files_out, re.M) is not None
                and re.search(r'^XYLDARA_AI_HOST hostname=xyldara-live user=root session=tty cpu_model="[^"]+" cpu_count=2 memory_total_mib=\d+ memory_available_mib=\d+ disk_total_gib=[\d.]+ disk_free_gib=[\d.]+ uptime_seconds=\d+ hardware_report=yes\r?$', ai_files_out, re.M) is not None
            )
            ai_status_ok = False
            if isinstance(ai_status, dict):
                ai_integ = ai_status.get("integration") if isinstance(ai_status.get("integration"), dict) else {}
                ai_asst = ai_status.get("assistant") if isinstance(ai_status.get("assistant"), dict) else {}
                ai_os = ai_status.get("os") if isinstance(ai_status.get("os"), dict) else {}
                ai_hw = ai_os.get("hardware_report") if isinstance(ai_os.get("hardware_report"), dict) else {}
                ai_status_ok = (
                    ai_status.get("ok") is True
                    and ai_integ.get("name") == "Xyldara AI OS Integration"
                    and ai_integ.get("version") == "0.1.0"
                    and ai_integ.get("mode") == "local-only"
                    and ai_integ.get("offline_only") is True
                    and ai_integ.get("read_only") is True
                    and ai_asst.get("product") == "Xyldara AI"
                    and ai_asst.get("version") == "0.2.0"
                    and ai_asst.get("provider") == "offline"
                    and ai_asst.get("model") == "none"
                    and ai_asst.get("model_installed") is False
                    and ai_asst.get("runtime_installed") is False
                    and ai_asst.get("cloud") is False
                    and ai_asst.get("tools") == ["calculate", "count_text", "get_current_time", "get_os_status", "get_system_info"]
                    and ai_os.get("name") == "XYLDARA OS"
                    and ai_os.get("version") == "0.7.0"
                    and ai_os.get("id") == "xyldara"
                    and ai_os.get("id_like") == "arch"
                    and ai_os.get("os_release_file") == "/etc/os-release"
                    and bool(ai_os.get("kernel"))
                    and ai_os.get("architecture") == "x86_64"
                    and ai_os.get("hostname") == "xyldara-live"
                    and ai_os.get("user") == "root"
                    and ai_os.get("session") == "tty"
                    and int(ai_os.get("cpu_count", 0)) >= 2
                    and int(ai_os.get("memory_total_mib", 0)) >= 512
                    and float(ai_os.get("disk_total_gib", 0)) > 0
                    and int(ai_os.get("uptime_seconds", 0)) > 0
                    and ai_os.get("read_only") is True
                    and ai_hw.get("present") is True
                    and len(ai_hw.get("gpus") or []) >= 1
                )
            ai_math_ok = (
                isinstance(ai_math, dict)
                and ai_math.get("ok") is True
                and ai_math.get("route") == "offline"
                and ai_math.get("kind") == "math"
                and ai_math.get("tool") == "calculate"
                and ai_math.get("text") == "17 * 23 = 391"
                and ai_math.get("provider") == "offline"
            )
            ai_system_text = str(ai_system.get("text", "")) if isinstance(ai_system, dict) else ""
            ai_system_ok = (
                isinstance(ai_system, dict)
                and ai_system.get("route") == "offline"
                and ai_system.get("kind") == "system_info"
                and ai_system.get("tool") == "get_os_status"
                and has_output_line(ai_system_text, "System: XYLDARA OS 0.7.0 Developer Preview (arch base)")
                and "Kernel: " in ai_system_text
                and "CPU: " in ai_system_text
                and "Memory: " in ai_system_text
                and "Storage: " in ai_system_text
                and "Session: root on tty" in ai_system_text
                and re.search(r"^Hardware report: present \(\d+ GPU\(s\), \d+ network interface\(s\), \d+ audio card\(s\)\)$", ai_system_text, re.M) is not None
            )
            ai_time_ok = (
                isinstance(ai_time, dict)
                and ai_time.get("route") == "offline"
                and ai_time.get("kind") == "time"
                and ai_time.get("tool") == "get_current_time"
                and re.match(r"^Current time: \d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} \S+ \(UTC: \d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z, [A-Za-z]+\)\.$", str(ai_time.get("text", ""))) is not None
            )
            ai_count_ok = (
                isinstance(ai_count, dict)
                and ai_count.get("route") == "offline"
                and ai_count.get("kind") == "text_count"
                and ai_count.get("tool") == "count_text"
                and ai_count.get("text") == "That text has 5 words, 25 characters, 1 line, 1 sentence."
            )
            ai_guard_ok = (
                isinstance(ai_guard, dict)
                and ai_guard.get("route") == "offline"
                and ai_guard.get("kind") == "capability_guard"
                and str(ai_guard.get("text", "")).startswith("No. Xyldara AI has only read-only tools")
            )
            ai_fallback_ok = (
                isinstance(ai_fallback, dict)
                and ai_fallback.get("ok") is True
                and ai_fallback.get("route") == "fallback"
                and ai_fallback.get("kind") == "freeform"
                and ai_fallback.get("provider") == "offline"
                and "No local language model is installed" in str(ai_fallback.get("text", ""))
                and "System info" in str(ai_fallback.get("text", ""))
            )
            ai_user_ok = (
                isinstance(ai_user_json, dict)
                and ai_user_json.get("route") == "offline"
                and ai_user_json.get("kind") == "math"
                and ai_user_json.get("text") == "6 * 7 = 42"
                and "user_ask_rc=0" in ai_user_out
                and "user_sys_rc=0" in ai_user_out
                and "XYLDARA_AI_ANSWER route=offline kind=system_info tool=get_os_status" in ai_user_out
                and "System: XYLDARA OS 0.7.0 Developer Preview (arch base)" in ai_user_out
            )
            ai_cli_ok = (
                has_output_line(ai_cli_out, "XYLDARA_AI_ANSWER route=offline kind=math tool=calculate")
                and has_output_line(ai_cli_out, "17 * 23 = 391")
                and has_output_line(ai_cli_out, "plain_rc=0")
                and has_output_line(ai_cli_out, "empty_rc=2")
                and "unknown command: bogus" in ai_cli_out
                and has_output_line(ai_cli_out, "bogus_rc=2")
                and "unknown option: --bogus" in ai_cli_out
                and has_output_line(ai_cli_out, "badopt_rc=2")
            )
            ai_cli_all_ok = (
                ai_files_ok and ai_status_ok and ai_math_ok and ai_system_ok and ai_time_ok
                and ai_count_ok and ai_guard_ok and ai_fallback_ok and ai_user_ok and ai_cli_ok
            )
            ai_cli_detail = (
                "Xyldara AI OS integration CLI: Xyldara AI 0.2.0 backend installed (Python 3 standard "
                "library); status reports XYLDARA OS 0.7.0, kernel, 2 CPUs, memory/disk, root console "
                "session, xyldara-hwd report present, local-only offline provider, 5 read-only tools; "
                "offline answers: math '17 * 23 = 391' (calculate), system facts (get_os_status), UTC "
                "time (get_current_time), text count (count_text), capability guard and no-model "
                "fallback; xyldara user math '6 * 7 = 42' and system info; usage errors exit 2"
                if ai_cli_all_ok else
                f"Xyldara AI CLI mismatch: files={ai_files_ok} status={ai_status_ok} math={ai_math_ok} "
                f"system={ai_system_ok} time={ai_time_ok} count={ai_count_ok} guard={ai_guard_ok} "
                f"fallback={ai_fallback_ok} user={ai_user_ok} usage={ai_cli_ok}"
            )
            check(names[84], ai_cli_all_ok, ai_cli_detail)

            # ---- Xyldara AI window: 1000x560 Qt Quick window on the root
            # desktop. Content origin screen (140,108); header 58 px; panels
            # y 70..502; quick prompts (window x 82.5/235.5/388.5/541.5, y 394)
            # -> screen (583,502), (736,502), (889,502), (1042,502); input
            # field screen (512..1012, 530..562); Ask screen (1068,546);
            # footer status screen (164..900, 626..666).
            send("echo; rm -rf /var/lib/xyldara/ai /tmp/xyldara-ai-gui.log; "
                 f"XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                 "/usr/local/bin/xyldara-ai >/tmp/xyldara-ai-gui.log 2>&1 & echo XYLDARA_AI_BG")
            ai_proc = wait_proc("xyldara-ai", 15.0)

            def ai_log() -> str:
                return strip_ansi(run_cmd("echo; cat /tmp/xyldara-ai-gui.log 2>/dev/null; echo; echo AI_LOG_END",
                                          "AI_LOG_END", timeout=8.0))

            def ai_wait_log(predicate, timeout: float = 25.0) -> str:
                deadline = time.monotonic() + timeout
                log = ""
                while time.monotonic() < deadline:
                    log = ai_log()
                    if predicate(log):
                        return log
                    time.sleep(0.8)
                return log

            def ai_replies(log: str) -> list:
                replies = []
                for m in re.finditer(r"^XYLDARA_AI_REPLY (\{.*\})\r?$", log, re.M):
                    try:
                        parsed = json.loads(m.group(1))
                    except json.JSONDecodeError:
                        continue
                    if isinstance(parsed, dict):
                        replies.append(parsed)
                return replies

            def ai_has_reply(log: str, kind: str, needle: str = "", route: str = "") -> bool:
                for reply in ai_replies(log):
                    if reply.get("kind") != kind:
                        continue
                    if route and reply.get("route") != route:
                        continue
                    if needle and needle not in str(reply.get("text", "")):
                        continue
                    return True
                return False

            ai_ready_re = re.compile(
                r'^XYLDARA_AI_READY version=0\.1\.0 assistant=0\.2\.0 provider=offline model=none tools=5 '
                r'os="XYLDARA OS 0\.7\.0" kernel=\S+ user=root session=wayland\r?$', re.M)
            ai_log_ready = (ai_wait_log(lambda t: ai_ready_re.search(t) is not None, 25.0)
                            if ai_proc else "")
            time.sleep(1.0)
            ai_init_ppm = artifacts / "xyldara-ai.ppm"
            ai_init_png = artifacts / "xyldara-ai.png"
            ai_init_shot = (qmp_screendump(str(ai_init_ppm)) and ai_init_ppm.is_file()
                            if ai_proc else False)
            ai_init_diff = 0.0
            ai_frame = None
            ai_init_green = -1
            if ai_init_shot:
                ppm_to_png(ai_init_ppm, ai_init_png)
                ai_init_diff = ppm_diff_ratio(ppm, ai_init_ppm)
                ai_frame = window_frame(ai_init_ppm)
                ai_init_green = color_pixels(ai_init_ppm, 164, 626, 900, 666, "green")
            ai_frame_ok = (
                ai_frame is not None
                and 995 <= ai_frame[2] - ai_frame[0] <= 1005
                and 580 <= ai_frame[3] - ai_frame[1] <= 590
            )
            ai_ready_ok = (
                ai_proc and ai_ready_re.search(ai_log_ready) is not None
                and ai_init_shot and ai_init_png.is_file()
                and ai_init_png.stat().st_size > 8000 and ai_init_diff >= 0.05
                and ai_frame_ok and ai_init_green > 20
            )

            ai_sys_ppm = artifacts / "xyldara-ai-system.ppm"
            ai_sys_png = artifacts / "xyldara-ai-system.png"
            qmp_mouse(583, 502)
            ai_log_sys = (ai_wait_log(lambda t: ai_has_reply(t, "system_info", "XYLDARA OS 0.7.0 Developer Preview"), 20.0)
                          if ai_ready_ok else "")
            time.sleep(0.8)
            ai_sys_shot = (qmp_screendump(str(ai_sys_ppm)) and ai_sys_ppm.is_file()
                           if ai_ready_ok else False)
            ai_sys_diff = 0.0
            ai_sys_green = -1
            ai_sys_reply = False
            if ai_sys_shot:
                ppm_to_png(ai_sys_ppm, ai_sys_png)
                ai_sys_diff = ppm_diff_ratio(ai_init_ppm, ai_sys_ppm)
                ai_sys_green = color_pixels(ai_sys_ppm, 164, 626, 900, 666, "green")
                ai_sys_reply = ai_has_reply(ai_log_sys, "system_info", "Hardware report: present")
            ai_gui_sys_ok = (
                ai_sys_shot and ai_sys_png.is_file() and ai_sys_png.stat().st_size > 8000
                and ai_sys_diff >= 0.002 and ai_sys_green > 20 and ai_sys_reply
            )

            ai_calc_ppm = artifacts / "xyldara-ai-calc.ppm"
            ai_calc_png = artifacts / "xyldara-ai-calc.png"
            qmp_mouse(889, 502)
            ai_log_calc = (ai_wait_log(lambda t: ai_has_reply(t, "math", "17 * 23 = 391"), 20.0)
                           if ai_gui_sys_ok else "")
            time.sleep(0.8)
            ai_calc_shot = (qmp_screendump(str(ai_calc_ppm)) and ai_calc_ppm.is_file()
                            if ai_gui_sys_ok else False)
            ai_calc_diff = 0.0
            ai_calc_green = -1
            ai_calc_reply = False
            if ai_calc_shot:
                ppm_to_png(ai_calc_ppm, ai_calc_png)
                ai_calc_diff = ppm_diff_ratio(ai_sys_ppm, ai_calc_ppm)
                ai_calc_green = color_pixels(ai_calc_ppm, 164, 626, 900, 666, "green")
                ai_calc_reply = any(r.get("kind") == "math" and r.get("text") == "17 * 23 = 391"
                                    for r in ai_replies(ai_log_calc))
            ai_gui_calc_ok = (
                ai_calc_shot and ai_calc_png.is_file() and ai_calc_png.stat().st_size > 8000
                and ai_calc_diff >= 0.002 and ai_calc_green > 20 and ai_calc_reply
            )

            ai_free_ppm = artifacts / "xyldara-ai-offline.ppm"
            ai_free_png = artifacts / "xyldara-ai-offline.png"
            if ai_gui_calc_ok:
                qmp_mouse(700, 546)
                time.sleep(0.4)
                qmp_type("tell me a joke about cats")
                time.sleep(0.4)
                qmp_mouse(1068, 546)
            ai_log_free = (ai_wait_log(lambda t: ai_has_reply(t, "freeform", "No local language model is installed", "fallback"), 20.0)
                           if ai_gui_calc_ok else "")
            time.sleep(0.8)
            ai_free_shot = (qmp_screendump(str(ai_free_ppm)) and ai_free_ppm.is_file()
                            if ai_gui_calc_ok else False)
            ai_free_diff = 0.0
            ai_free_green = -1
            ai_free_reply = False
            if ai_free_shot:
                ppm_to_png(ai_free_ppm, ai_free_png)
                ai_free_diff = ppm_diff_ratio(ai_calc_ppm, ai_free_ppm)
                ai_free_green = color_pixels(ai_free_ppm, 164, 626, 900, 666, "green")
                ai_free_reply = any(
                    r.get("kind") == "freeform" and r.get("route") == "fallback"
                    and "No local language model is installed" in str(r.get("text", ""))
                    and "System info" in str(r.get("text", ""))
                    for r in ai_replies(ai_log_free))
            ai_gui_free_ok = (
                ai_free_shot and ai_free_png.is_file() and ai_free_png.stat().st_size > 8000
                and ai_free_diff >= 0.002 and ai_free_green > 20 and ai_free_reply
            )

            ai_closed = False
            ai_back_diff = 1.0
            ai_back_ppm = artifacts / "xyldara-ai-desktop-back.ppm"
            ai_back_png = artifacts / "xyldara-ai-desktop-back.png"
            if ai_proc:
                qmp_key("alt", "f4")
                ai_closed = wait_gone("xyldara-ai", 12.0)
                if not ai_closed:
                    run_cmd("echo; pkill -x xyldara-ai; sleep 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                time.sleep(1.2)
                if qmp_screendump(str(ai_back_ppm)) and ai_back_ppm.is_file():
                    ppm_to_png(ai_back_ppm, ai_back_png)
                    ai_back_diff = ppm_diff_ratio(ppm, ai_back_ppm)
            run_cmd("echo; rm -rf /var/lib/xyldara/ai /tmp/xyldara-ai-gui.log; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)

            ai_gui_ok = (
                ai_ready_ok and ai_gui_sys_ok and ai_gui_calc_ok and ai_gui_free_ok
                and ai_closed and ai_back_diff < 0.02
            )
            ai_gui_detail = (
                f"Xyldara AI window (frame {ai_frame}, Qt Quick): ready (offline, 5 tools, XYLDARA OS "
                f"0.7.0 facts, green status {ai_init_green}); System info (screen 583,502) answered with OS "
                f"and hardware facts (green {ai_sys_green}, diff {ai_sys_diff:.1%}); 17 * 23 (889,502) "
                f"answered '17 * 23 = 391' (green {ai_calc_green}, diff {ai_calc_diff:.1%}); typed 'tell me "
                f"a joke about cats' + Ask (1068,546) gave the honest no-local-model answer (green "
                f"{ai_free_green}, diff {ai_free_diff:.1%}); Alt+F4 closed the window and returned to the "
                f"desktop (diff {ai_back_diff:.1%})"
                if ai_gui_ok else
                f"Xyldara AI window mismatch: proc={ai_proc} ready={ai_ready_ok} "
                f"(log={ai_ready_re.search(ai_log_ready) is not None}, shot={ai_init_shot}, "
                f"diff={ai_init_diff:.1%}, frame={ai_frame}, green={ai_init_green}) "
                f"sys={ai_gui_sys_ok} (reply={ai_sys_reply}, green={ai_sys_green}, diff={ai_sys_diff:.1%}) "
                f"calc={ai_gui_calc_ok} (reply={ai_calc_reply}, green={ai_calc_green}, diff={ai_calc_diff:.1%}) "
                f"free={ai_gui_free_ok} (reply={ai_free_reply}, green={ai_free_green}, diff={ai_free_diff:.1%}) "
                f"closed={ai_closed} back_diff={ai_back_diff:.1%}"
            )
            check(names[85], ai_gui_ok, ai_gui_detail)

            # ---- Xyldara Performance 0.1 CLI check: boot breakdown
            # (systemd-analyze), system snapshot, and 8 local benchmarks with
            # low sanity thresholds. Read-only; the only writes are temporary
            # files under /tmp that the tool removes.
            perf_files_out = strip_ansi(run_cmd(
                "echo; xyldara-perf version; echo perf_version_rc=$?; "
                "test -x /usr/local/bin/xyldara-perf && test -L /usr/local/bin/yee-perf && "
                "test -f /usr/share/applications/xyldara-perf.desktop && "
                "test -f /usr/share/xyldara/perf/main.qml && test -f /usr/share/xyldara/perf/PerfButton.qml && "
                "test -f /usr/share/xyldara/perf/XyldaraEmblem.qml && echo perf_files=yes || echo perf_files=no; "
                "echo PERF_FILES_END", "PERF_FILES_END", timeout=15.0))
            perf_info_out = strip_ansi(run_cmd(
                "echo; xyldara-perf info --json; echo; echo PERF_INFO_END", "PERF_INFO_END", timeout=30.0))
            perf_info = extract_json(perf_info_out)
            perf_report_out = strip_ansi(run_cmd(
                "echo; xyldara-perf report --json; echo perf_report_rc=$?; echo; echo PERF_REPORT_END",
                "PERF_REPORT_END", timeout=120.0))
            perf_report = extract_json(perf_report_out)
            perf_text_out = strip_ansi(run_cmd(
                "echo; xyldara-perf report; echo perf_text_rc=$?; echo PERF_TEXT_END",
                "PERF_TEXT_END", timeout=120.0))
            perf_user_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-perf report --json' > /tmp/xyldara-perf-user.json; "
                "echo perf_user_rc=$?; cat /tmp/xyldara-perf-user.json; echo; rm -f /tmp/xyldara-perf-user.json; "
                "xyldara-perf bogus >/dev/null 2>&1; echo perf_bogus_rc=$?; "
                "xyldara-perf report --bogus >/dev/null 2>&1; echo perf_badopt_rc=$?; "
                "echo tmp_leftover=$(ls /tmp/xyldara-perf-*.tmp 2>/dev/null | wc -l); echo PERF_USER_END",
                "PERF_USER_END", timeout=150.0))
            perf_user = extract_json(perf_user_out)
            perf_files_ok = (
                has_output_line(perf_files_out, "xyldara-perf 0.2.0 (Xyldara Performance, XYLDARA OS)")
                and has_output_line(perf_files_out, "perf_version_rc=0")
                and has_output_line(perf_files_out, "perf_files=yes")
            )
            perf_expected_bench = {
                "cpu_int": ("Mops/s", "min"), "cpu_float": ("Mflop/s", "min"),
                "memory_copy": ("MiB/s", "min"), "tmpfs_write": ("MiB/s", "min"),
                "tmpfs_read": ("MiB/s", "min"), "iso_read": ("MiB/s", "min"),
                "process_spawn": ("ms", "max"), "app_start": ("ms", "max"),
            }
            perf_info_ok = False
            if isinstance(perf_info, dict):
                p_tool = perf_info.get("tool") if isinstance(perf_info.get("tool"), dict) else {}
                p_sys = perf_info.get("system") if isinstance(perf_info.get("system"), dict) else {}
                p_boot = perf_info.get("boot") if isinstance(perf_info.get("boot"), dict) else {}
                p_hist = perf_info.get("history") if isinstance(perf_info.get("history"), dict) else {}
                p_services = p_boot.get("services") if isinstance(p_boot.get("services"), list) else []
                try:
                    perf_info_ok = (
                        perf_info.get("ok") is True
                        and p_tool.get("name") == "Xyldara Performance"
                        and p_tool.get("version") == "0.2.0"
                        and p_tool.get("preview") is True
                        and p_tool.get("read_only") is True
                        and p_tool.get("local_only") is True
                        and p_tool.get("history") is True
                        and p_hist.get("path") == "/var/lib/xyldara/performance/history.jsonl"
                        and p_hist.get("total") == 0
                        and p_hist.get("last") is None
                        and p_sys.get("hostname") == "xyldara-live"
                        and bool(p_sys.get("kernel"))
                        and p_sys.get("architecture") == "x86_64"
                        and bool(p_sys.get("cpu_model"))
                        and p_sys.get("cpu_count") == 2
                        and 1200 <= int(p_sys.get("memory_total_mib", 0)) <= 1600
                        and 0 < int(p_sys.get("memory_available_mib", 0)) <= int(p_sys.get("memory_total_mib", 0))
                        and int(p_sys.get("memory_used_mib", 0)) > 0
                        and int(p_sys.get("uptime_seconds", 0)) > 0
                        and float(p_sys.get("root_total_gib", 0)) > 0
                        and 0 <= float(p_sys.get("load1", -1)) < 100
                        and p_boot.get("analyze_ok") is True
                        and float(p_boot.get("kernel_s", 0)) > 0
                        and float(p_boot.get("userspace_s", 0)) > 0
                        and float(p_boot.get("total_s", 0)) > 0
                        and float(p_boot.get("total_s", 0)) >= float(p_boot.get("kernel_s", 0)) + float(p_boot.get("userspace_s", 0)) - 0.2
                        and float(p_boot.get("graphical_target_s", 0)) > 0
                        and len(p_services) >= 3
                        and all(isinstance(s, dict) and "." in str(s.get("name", "")) and float(s.get("seconds", 0)) > 0
                                for s in p_services[:3])
                    )
                except (TypeError, ValueError):
                    perf_info_ok = False
            perf_bench_ok = False
            perf_bench = {}
            if isinstance(perf_report, dict):
                pb = perf_report.get("benchmarks") if isinstance(perf_report.get("benchmarks"), list) else []
                perf_bench = {b.get("name"): b for b in pb if isinstance(b, dict)}
                p_tool = perf_report.get("tool") if isinstance(perf_report.get("tool"), dict) else {}
                p_boot = perf_report.get("boot") if isinstance(perf_report.get("boot"), dict) else {}
                try:
                    perf_bench_ok = (
                        perf_report.get("ok") is True
                        and perf_report.get("passed") == 8 and perf_report.get("failed") == 0
                        and float(perf_report.get("duration_ms", 0)) > 0
                        and p_tool.get("name") == "Xyldara Performance"
                        and p_boot.get("analyze_ok") is True
                        and set(perf_bench) == set(perf_expected_bench)
                        and has_output_line(perf_report_out, "perf_report_rc=0")
                        and all(
                            perf_bench[n].get("ok") is True
                            and perf_bench[n].get("unit") == u
                            and perf_bench[n].get("direction") == d
                            and float(perf_bench[n].get("value", 0)) > 0
                            and float(perf_bench[n].get("threshold", 0)) > 0
                            and float(perf_bench[n].get("ms", -1)) >= 0
                            and (float(perf_bench[n]["value"]) >= float(perf_bench[n]["threshold"]) if d == "min"
                                 else float(perf_bench[n]["value"]) <= float(perf_bench[n]["threshold"]))
                            for n, (u, d) in perf_expected_bench.items()
                        )
                    )
                except (TypeError, ValueError, KeyError):
                    perf_bench_ok = False
            if isinstance(perf_report, dict):
                (artifacts / "xyldara-perf-report.json").write_text(json.dumps(perf_report, indent=2) + "\n")
            perf_text_ok = (
                has_output_line(perf_text_out, 'XYLDARA_PERF_INFO name="Xyldara Performance" version=0.2.0')
                and re.search(r'^XYLDARA_PERF_SYSTEM hostname=xyldara-live kernel=\S+ arch=x86_64 cpu="[^"]+" cpu_count=2 '
                              r'memory_total_mib=\d+ memory_available_mib=\d+ memory_used_mib=\d+ swap_total_mib=\d+ '
                              r'uptime_seconds=\d+ load1=[\d.]+ root_total_gib=[\d.]+ root_free_gib=[\d.]+\r?$',
                              perf_text_out, re.M) is not None
                and re.search(r'^XYLDARA_PERF_BOOT analyze=1 kernel_s=[\d.]+ userspace_s=[\d.]+ initrd_s=[\d.-]+ '
                              r'firmware_s=[\d.-]+ loader_s=[\d.-]+ total_s=[\d.]+ graphical_target_s=[\d.]+ services=[1-5]\r?$',
                              perf_text_out, re.M) is not None
                and len(re.findall(r'^XYLDARA_PERF_BENCH name=', perf_text_out, re.M)) == 8
                and re.search(r'^XYLDARA_PERF_REPORT ok=1 passed=8 failed=0 duration_ms=[\d.]+\r?$', perf_text_out, re.M) is not None
                and has_output_line(perf_text_out, "perf_text_rc=0")
            )
            perf_user_ok = (
                isinstance(perf_user, dict) and perf_user.get("ok") is True
                and perf_user.get("passed") == 8 and perf_user.get("failed") == 0
                and isinstance(perf_user.get("tool"), dict) and perf_user["tool"].get("name") == "Xyldara Performance"
                and "perf_user_rc=0" in perf_user_out and "tmp_leftover=0" in perf_user_out
            )
            perf_usage_ok = "perf_bogus_rc=2" in perf_user_out and "perf_badopt_rc=2" in perf_user_out
            perf_cli_ok = (
                perf_files_ok and perf_info_ok and perf_bench_ok and perf_text_ok and perf_user_ok and perf_usage_ok
            )
            if perf_cli_ok:
                _ps = perf_info["system"]
                _pb = perf_info["boot"]
                _psvc = _pb["services"][0]
                _bv = {n: float(perf_bench[n]["value"]) for n in perf_expected_bench}
                perf_cli_detail = (
                    f"Xyldara Performance CLI: boot kernel {_pb['kernel_s']} s + userspace {_pb['userspace_s']} s = "
                    f"{_pb['total_s']} s (graphical target {_pb['graphical_target_s']} s, slowest {_psvc['name']} "
                    f"{_psvc['seconds']} s); {_ps['cpu_count']} CPUs, {int(_ps['memory_total_mib'])} MiB RAM, load1 "
                    f"{_ps['load1']}; 8 benchmarks within thresholds in {perf_report['duration_ms']} ms: CPU integer "
                    f"{_bv['cpu_int']} Mops/s, CPU float {_bv['cpu_float']} Mflop/s, memory copy {_bv['memory_copy']} MiB/s, "
                    f"tmpfs write {_bv['tmpfs_write']} MiB/s, tmpfs read {_bv['tmpfs_read']} MiB/s, ISO image read "
                    f"{_bv['iso_read']} MiB/s, process spawn {_bv['process_spawn']} ms, app start {_bv['app_start']} ms; "
                    f"non-root xyldara report ok; /tmp clean; usage errors exit 2"
                )
            else:
                perf_cli_detail = (
                    f"Xyldara Performance CLI mismatch: files={perf_files_ok} info={perf_info_ok} "
                    f"report={perf_bench_ok} text={perf_text_ok} user={perf_user_ok} usage={perf_usage_ok}"
                )
            check(names[86], perf_cli_ok, perf_cli_detail)

            # ---- Xyldara Performance window: 1000x560 Qt Quick window on the
            # root desktop. Content origin screen (140,108); header 58 px;
            # left panel x 16..344; right panel x 360..984, y 70..502;
            # Run benchmarks button center window (462, 423) -> screen (602, 531).
            # Footer status screen (164..900, 626..666).
            send("echo; rm -f /tmp/xyldara-perf-gui.log; "
                 f"XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                 "/usr/local/bin/xyldara-perf >/tmp/xyldara-perf-gui.log 2>&1 & echo XYLDARA_PERF_BG")
            perf_proc = wait_proc("xyldara-perf", 15.0)

            def perf_log() -> str:
                return strip_ansi(run_cmd("echo; cat /tmp/xyldara-perf-gui.log 2>/dev/null; echo; echo PERF_LOG_END",
                                          "PERF_LOG_END", timeout=8.0))

            def perf_wait_log(predicate, timeout: float = 25.0) -> str:
                deadline = time.monotonic() + timeout
                log = ""
                while time.monotonic() < deadline:
                    log = perf_log()
                    if predicate(log):
                        return log
                    time.sleep(0.8)
                return log

            perf_ready_re = re.compile(
                r'^XYLDARA_PERF_READY version=0\.2\.0 boot_total_s=[\d.]+ cpu_count=2 memory_total_mib=\d+ benchmarks=8 history=0\r?$',
                re.M)
            perf_log_ready = (perf_wait_log(lambda t: perf_ready_re.search(t) is not None, 25.0)
                              if perf_proc else "")
            time.sleep(1.0)
            perf_init_ppm = artifacts / "xyldara-perf.ppm"
            perf_init_png = artifacts / "xyldara-perf.png"
            perf_init_shot = (qmp_screendump(str(perf_init_ppm)) and perf_init_ppm.is_file()
                              if perf_proc else False)
            perf_init_diff = 0.0
            perf_frame = None
            perf_init_green = -1
            if perf_init_shot:
                ppm_to_png(perf_init_ppm, perf_init_png)
                perf_init_diff = ppm_diff_ratio(ppm, perf_init_ppm)
                perf_frame = window_frame(perf_init_ppm)
                perf_init_green = color_pixels(perf_init_ppm, 164, 626, 900, 666, "green")
            perf_frame_ok = (
                perf_frame is not None
                and 995 <= perf_frame[2] - perf_frame[0] <= 1005
                and 580 <= perf_frame[3] - perf_frame[1] <= 590
            )
            perf_ready_ok = (
                perf_proc and perf_ready_re.search(perf_log_ready) is not None
                and perf_init_shot and perf_init_png.is_file()
                and perf_init_png.stat().st_size > 8000 and perf_init_diff >= 0.05
                and perf_frame_ok and perf_init_green > 20
            )

            perf_run_ppm = artifacts / "xyldara-perf-run.ppm"
            perf_run_png = artifacts / "xyldara-perf-run.png"
            qmp_mouse(602, 531)
            perf_run_re = re.compile(r'^XYLDARA_PERF_RUN ok=1 passed=8 failed=0 duration_ms=[\d.]+ history=1\r?$', re.M)
            perf_log_run = (perf_wait_log(lambda t: perf_run_re.search(t) is not None, 45.0)
                            if perf_ready_ok else "")
            time.sleep(0.8)
            perf_run_shot = (qmp_screendump(str(perf_run_ppm)) and perf_run_ppm.is_file()
                             if perf_ready_ok else False)
            perf_run_diff = 0.0
            perf_run_green = -1
            perf_badge_changed = -1
            perf_value_changed = -1
            perf_history_changed = -1
            if perf_run_shot:
                ppm_to_png(perf_run_ppm, perf_run_png)
                perf_run_diff = ppm_diff_ratio(perf_init_ppm, perf_run_ppm)
                perf_run_green = color_pixels(perf_run_ppm, 164, 626, 900, 666, "green")
                perf_badge_changed = changed_pixels(perf_init_ppm, perf_run_ppm, 1052, 226, 1108, 414)
                perf_value_changed = changed_pixels(perf_init_ppm, perf_run_ppm, 870, 226, 1042, 414)
                perf_history_changed = changed_pixels(perf_init_ppm, perf_run_ppm, 172, 552, 468, 604)
            perf_gui_run_ok = (
                perf_run_shot and perf_run_png.is_file() and perf_run_png.stat().st_size > 8000
                and perf_run_re.search(perf_log_run) is not None
                and perf_run_diff >= 0.003 and perf_run_green > 20
                and perf_badge_changed > 80 and perf_value_changed > 80
                and perf_history_changed > 40
            )

            perf_closed = False
            perf_back_diff = 1.0
            perf_back_ppm = artifacts / "xyldara-perf-desktop-back.ppm"
            perf_back_png = artifacts / "xyldara-perf-desktop-back.png"
            if perf_proc:
                qmp_key("alt", "f4")
                perf_closed = wait_gone("xyldara-perf", 12.0)
                if not perf_closed:
                    run_cmd("echo; pkill -x xyldara-perf; sleep 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                time.sleep(1.2)
                if qmp_screendump(str(perf_back_ppm)) and perf_back_ppm.is_file():
                    ppm_to_png(perf_back_ppm, perf_back_png)
                    perf_back_diff = ppm_diff_ratio(ppm, perf_back_ppm)
            run_cmd("echo; rm -f /tmp/xyldara-perf-gui.log; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)

            perf_gui_ok = (
                perf_ready_ok and perf_gui_run_ok and perf_closed and perf_back_diff < 0.02
            )
            perf_gui_detail = (
                f"Xyldara Performance window (frame {perf_frame}, Qt Quick): ready (boot total and system facts, "
                f"8 benchmark rows pending, green status {perf_init_green}, diff {perf_init_diff:.1%} vs desktop); "
                f"Run benchmarks (screen 602,531) filled all 8 rows with OK badges (badge pixels changed "
                f"{perf_badge_changed}, value pixels changed {perf_value_changed}, history rows pixels changed "
                f"{perf_history_changed}, green status {perf_run_green}, diff "
                f"{perf_run_diff:.1%} vs initial); Alt+F4 closed the window and returned to the desktop (diff "
                f"{perf_back_diff:.1%})"
                if perf_gui_ok else
                f"Xyldara Performance window mismatch: proc={perf_proc} ready={perf_ready_ok} "
                f"(log={perf_ready_re.search(perf_log_ready) is not None}, shot={perf_init_shot}, "
                f"diff={perf_init_diff:.1%}, frame={perf_frame}, green={perf_init_green}) run={perf_gui_run_ok} "
                f"(marker={perf_run_re.search(perf_log_run) is not None}, shot={perf_run_shot}, "
                f"diff={perf_run_diff:.1%}, green={perf_run_green}, badge={perf_badge_changed}, "
                f"value={perf_value_changed}, history_rows={perf_history_changed}) closed={perf_closed} "
                f"back_diff={perf_back_diff:.1%}"
            )
            check(names[87], perf_gui_ok, perf_gui_detail)

            # ---- Xyldara Performance 0.2 history check: the window run saved
            # entry 1; CLI bench saves entry 2; history lists newest first,
            # limits, clears, --no-save skips, a non-root run does not save,
            # info reports history, and bad usage exits 2.
            perf2_h1_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --json; echo; echo PERF2_H1_END", "PERF2_H1_END", timeout=20.0))
            perf2_h1 = extract_json(perf2_h1_out)
            perf2_bench_out = strip_ansi(run_cmd(
                "echo; xyldara-perf bench --json; echo perf2_bench_rc=$?; echo; echo PERF2_BENCH_END",
                "PERF2_BENCH_END", timeout=120.0))
            perf2_bench = extract_json(perf2_bench_out)
            perf2_h2_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --json; echo; echo PERF2_H2_END", "PERF2_H2_END", timeout=20.0))
            perf2_h2 = extract_json(perf2_h2_out)
            if isinstance(perf2_h2, dict):
                (artifacts / "xyldara-perf-history.json").write_text(json.dumps(perf2_h2, indent=2) + "\n")
            perf2_limit_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --json --limit 1; echo; echo PERF2_LIMIT_END", "PERF2_LIMIT_END", timeout=20.0))
            perf2_limit = extract_json(perf2_limit_out)
            perf2_text_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history; echo; echo PERF2_TEXT_END", "PERF2_TEXT_END", timeout=20.0))
            perf2_nosave_out = strip_ansi(run_cmd(
                "echo; xyldara-perf bench --no-save --json; echo perf2_nosave_rc=$?; echo; echo PERF2_NOSAVE_END",
                "PERF2_NOSAVE_END", timeout=120.0))
            perf2_nosave = extract_json(perf2_nosave_out)
            perf2_h3_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --json; echo; echo PERF2_H3_END", "PERF2_H3_END", timeout=20.0))
            perf2_h3 = extract_json(perf2_h3_out)
            perf2_info_out = strip_ansi(run_cmd(
                "echo; xyldara-perf info --json; echo; echo PERF2_INFO_END", "PERF2_INFO_END", timeout=30.0))
            perf2_info = extract_json(perf2_info_out)
            perf2_user_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-perf bench --json' > /tmp/xyldara-perf-user-bench.json; "
                "echo perf2_user_rc=$?; cat /tmp/xyldara-perf-user-bench.json; echo; "
                "rm -f /tmp/xyldara-perf-user-bench.json; echo PERF2_USER_END",
                "PERF2_USER_END", timeout=120.0))
            perf2_user_bench = extract_json(perf2_user_out)
            perf2_usage_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --bogus >/dev/null 2>&1; echo perf2_bogus_rc=$?; "
                "xyldara-perf history --limit x >/dev/null 2>&1; echo perf2_limit_bad_rc=$?; "
                "xyldara-perf history --limit >/dev/null 2>&1; echo perf2_limit_missing_rc=$?; "
                "xyldara-perf report --no-save >/dev/null 2>&1; echo perf2_report_nosave_rc=$?; "
                "xyldara-perf bench --bogus >/dev/null 2>&1; echo perf2_bench_bogus_rc=$?; "
                "echo PERF2_USAGE_END", "PERF2_USAGE_END", timeout=30.0))
            perf2_clear_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --clear; echo perf2_clear_rc=$?; "
                "echo perf2_file=$(test -e /var/lib/xyldara/performance/history.jsonl && echo yes || echo no); "
                "echo; echo PERF2_CLEAR_END", "PERF2_CLEAR_END", timeout=20.0))
            perf2_after_out = strip_ansi(run_cmd(
                "echo; xyldara-perf history --json; echo; echo PERF2_AFTER_END", "PERF2_AFTER_END", timeout=20.0))
            perf2_after = extract_json(perf2_after_out)
            perf2_h1_ok = (
                isinstance(perf2_h1, dict) and perf2_h1.get("ok") is True
                and perf2_h1.get("path") == "/var/lib/xyldara/performance/history.jsonl"
                and perf2_h1.get("total") == 1 and perf2_h1.get("count") == 1
                and isinstance(perf2_h1.get("entries"), list) and len(perf2_h1["entries"]) == 1
                and perf2_h1["entries"][0].get("source") == "window"
                and perf2_h1["entries"][0].get("passed") == 8 and perf2_h1["entries"][0].get("failed") == 0
                and perf2_h1["entries"][0].get("ok") is True
                and float(perf2_h1["entries"][0].get("duration_ms", 0)) > 0
                and float(perf2_h1["entries"][0].get("boot_total_s", 0)) > 0
                and isinstance(perf2_h1["entries"][0].get("benchmarks"), dict)
                and len(perf2_h1["entries"][0]["benchmarks"]) == 8
                and all(float(v) > 0 for v in perf2_h1["entries"][0]["benchmarks"].values())
            )
            pb2_h = perf2_bench.get("history") if isinstance(perf2_bench, dict) else None
            perf2_bench_ok = (
                isinstance(perf2_bench, dict) and perf2_bench.get("ok") is True
                and perf2_bench.get("passed") == 8 and perf2_bench.get("failed") == 0
                and isinstance(pb2_h, dict) and pb2_h.get("saved") is True and pb2_h.get("no_save") is False
                and pb2_h.get("entries") == 2 and pb2_h.get("source") == "cli"
                and has_output_line(perf2_bench_out, "perf2_bench_rc=0")
            )
            perf2_h2_ok = (
                isinstance(perf2_h2, dict) and perf2_h2.get("total") == 2 and perf2_h2.get("count") == 2
                and isinstance(perf2_h2.get("entries"), list) and len(perf2_h2["entries"]) == 2
                and perf2_h2["entries"][0].get("source") == "cli"
                and perf2_h2["entries"][1].get("source") == "window"
                and all(bool(e.get("time")) and e.get("passed") == 8 and e.get("ok") is True
                        and isinstance(e.get("benchmarks"), dict) and len(e["benchmarks"]) == 8
                        for e in perf2_h2["entries"])
            )
            perf2_limit_ok = (
                isinstance(perf2_limit, dict) and perf2_limit.get("total") == 2 and perf2_limit.get("count") == 1
                and isinstance(perf2_limit.get("entries"), list) and len(perf2_limit["entries"]) == 1
                and perf2_limit["entries"][0].get("source") == "cli"
            )
            perf2_text_ok = (
                re.search(r'^XYLDARA_PERF_HISTORY entries=2 shown=2\r?$', perf2_text_out, re.M) is not None
                and re.search(r'^XYLDARA_PERF_HISTORY_ENTRY index=1 time=\d{4}-\d{2}-\d{2}T[\d:]+Z source=cli '
                              r'passed=8 failed=0 ok=1 duration_ms=[\d.]+ boot_total_s=[\d.]+\r?$', perf2_text_out, re.M) is not None
                and re.search(r'^XYLDARA_PERF_HISTORY_ENTRY index=2 time=\d{4}-\d{2}-\d{2}T[\d:]+Z source=window '
                              r'passed=8 failed=0 ok=1 duration_ms=[\d.]+ boot_total_s=[\d.]+\r?$', perf2_text_out, re.M) is not None
                and re.search(r'^XYLDARA_PERF_HISTORY_END entries=2\r?$', perf2_text_out, re.M) is not None
            )
            pn2_h = perf2_nosave.get("history") if isinstance(perf2_nosave, dict) else None
            perf2_nosave_ok = (
                isinstance(perf2_nosave, dict) and perf2_nosave.get("ok") is True
                and isinstance(pn2_h, dict) and pn2_h.get("saved") is False and pn2_h.get("no_save") is True
                and pn2_h.get("entries") == 2
                and has_output_line(perf2_nosave_out, "perf2_nosave_rc=0")
            )
            perf2_h3_ok = isinstance(perf2_h3, dict) and perf2_h3.get("total") == 2 and perf2_h3.get("count") == 2
            pi2_h = perf2_info.get("history") if isinstance(perf2_info, dict) else None
            perf2_info_ok = (
                isinstance(perf2_info, dict) and perf2_info.get("ok") is True
                and isinstance(perf2_info.get("tool"), dict) and perf2_info["tool"].get("history") is True
                and isinstance(pi2_h, dict)
                and pi2_h.get("path") == "/var/lib/xyldara/performance/history.jsonl"
                and pi2_h.get("total") == 2
                and isinstance(pi2_h.get("last"), dict) and pi2_h["last"].get("source") == "cli"
            )
            pu2_h = perf2_user_bench.get("history") if isinstance(perf2_user_bench, dict) else None
            perf2_user_ok = (
                isinstance(perf2_user_bench, dict) and perf2_user_bench.get("ok") is True
                and perf2_user_bench.get("passed") == 8 and perf2_user_bench.get("failed") == 0
                and isinstance(pu2_h, dict) and pu2_h.get("saved") is False and pu2_h.get("no_save") is False
                and pu2_h.get("entries") == 2 and pu2_h.get("source") == "cli"
                and has_output_line(perf2_user_out, "perf2_user_rc=0")
            )
            perf2_usage_ok = (
                has_output_line(perf2_usage_out, "perf2_bogus_rc=2")
                and has_output_line(perf2_usage_out, "perf2_limit_bad_rc=2")
                and has_output_line(perf2_usage_out, "perf2_limit_missing_rc=2")
                and has_output_line(perf2_usage_out, "perf2_report_nosave_rc=2")
                and has_output_line(perf2_usage_out, "perf2_bench_bogus_rc=2")
            )
            perf2_clear_ok = (
                has_output_line(perf2_clear_out, 'XYLDARA_PERF_HISTORY_CLEARED ok=1 path="/var/lib/xyldara/performance/history.jsonl"')
                and has_output_line(perf2_clear_out, "perf2_clear_rc=0")
                and has_output_line(perf2_clear_out, "perf2_file=no")
            )
            perf2_after_ok = (
                isinstance(perf2_after, dict) and perf2_after.get("total") == 0
                and perf2_after.get("count") == 0 and perf2_after.get("entries") == []
            )
            perf2_ok = (
                perf2_h1_ok and perf2_bench_ok and perf2_h2_ok and perf2_limit_ok and perf2_text_ok
                and perf2_nosave_ok and perf2_h3_ok and perf2_info_ok and perf2_user_ok and perf2_usage_ok
                and perf2_clear_ok and perf2_after_ok
            )
            if perf2_ok:
                perf2_detail = (
                    "Xyldara Performance 0.2 benchmark history: the window run saved entry 1 (source window, "
                    "8/8 passed); bench --json saved entry 2 (source cli, 8/8 passed, rc 0); "
                    "history --json returned total 2 newest first (cli, window) with 8 benchmark values per entry; "
                    "--limit 1 returned the newest entry; text history listed 2 entries; bench --no-save did not save "
                    "(total stayed 2); non-root bench passed 8/8 and did not save (saved=false, total 2); info --json "
                    "reports history total 2, last source cli, tool history=true; history --clear removed the file "
                    "(total 0); usage errors exit 2"
                )
            else:
                perf2_detail = (
                    f"Xyldara Performance history mismatch: h1={perf2_h1_ok} bench={perf2_bench_ok} "
                    f"h2={perf2_h2_ok} limit={perf2_limit_ok} text={perf2_text_ok} nosave={perf2_nosave_ok} "
                    f"h3={perf2_h3_ok} info={perf2_info_ok} user={perf2_user_ok} usage={perf2_usage_ok} "
                    f"clear={perf2_clear_ok} after={perf2_after_ok}"
                )
            check(names[93], perf2_ok, perf2_detail)

            # ---- Xyldara Security 0.1 CLI check: read-only security audit of
            # accounts, file permissions, kernel hardening settings, TCP
            # listeners, trusted signing keys, and remote login tools.
            security_files_out = strip_ansi(run_cmd(
                "echo; xyldara-security version; echo security_version_rc=$?; "
                "test -x /usr/local/bin/xyldara-security && test -L /usr/local/bin/yee-security && "
                "test -f /usr/share/applications/xyldara-security.desktop && "
                "test -f /usr/share/xyldara/security/main.qml && test -f /usr/share/xyldara/security/SecurityButton.qml && "
                "test -f /usr/share/xyldara/security/XyldaraEmblem.qml && "
                "grep -q '^kernel.kptr_restrict = 1' /etc/sysctl.d/80-xyldara-security.conf && "
                "echo security_files=yes || echo security_files=no; echo SECURITY_FILES_END",
                "SECURITY_FILES_END", timeout=15.0))
            security_info_out = strip_ansi(run_cmd(
                "echo; xyldara-security info --json; echo; echo SECURITY_INFO_END",
                "SECURITY_INFO_END", timeout=30.0))
            security_info = extract_json(security_info_out)
            security_report_out = strip_ansi(run_cmd(
                "echo; xyldara-security report --json; echo security_report_rc=$?; echo; echo SECURITY_REPORT_END",
                "SECURITY_REPORT_END", timeout=60.0))
            security_report = extract_json(security_report_out)
            security_text_out = strip_ansi(run_cmd(
                "echo; xyldara-security report; echo security_text_rc=$?; echo SECURITY_TEXT_END",
                "SECURITY_TEXT_END", timeout=60.0))
            security_user_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-security info --json' > /tmp/xyldara-security-user-info.json; "
                "echo security_user_info_rc=$?; "
                "runuser -l xyldara -c 'xyldara-security report --json' > /tmp/xyldara-security-user.json 2>/dev/null; "
                "echo security_user_report_rc=$?; cat /tmp/xyldara-security-user.json; echo; "
                "rm -f /tmp/xyldara-security-user-info.json /tmp/xyldara-security-user.json; "
                "xyldara-security bogus >/dev/null 2>&1; echo security_bogus_rc=$?; "
                "xyldara-security report --bogus >/dev/null 2>&1; echo security_badopt_rc=$?; "
                "xyldara-security audit --bogus >/dev/null 2>&1; echo security_badaudit_rc=$?; "
                "echo SECURITY_USER_END", "SECURITY_USER_END", timeout=60.0))
            security_user = extract_json(security_user_out)
            security_expected = {
                "root_password": "accounts", "empty_passwords": "accounts", "uid0_accounts": "accounts",
                "shadow_permissions": "accounts", "xyldara_groups": "accounts",
                "world_writable": "files", "suid_safe": "files", "home_permissions": "files",
                "trusted_keys": "keys",
                "aslr": "kernel", "dmesg_restrict": "kernel", "kptr_restrict": "kernel",
                "listening_sockets": "network", "remote_login": "network",
            }
            security_files_ok = (
                has_output_line(security_files_out, "xyldara-security 0.2.0 (Xyldara Security, XYLDARA OS)")
                and has_output_line(security_files_out, "security_version_rc=0")
                and has_output_line(security_files_out, "security_files=yes")
            )
            security_info_ok = False
            if isinstance(security_info, dict):
                s_tool = security_info.get("tool") if isinstance(security_info.get("tool"), dict) else {}
                s_sys = security_info.get("system") if isinstance(security_info.get("system"), dict) else {}
                security_info_ok = (
                    security_info.get("ok") is True
                    and s_tool.get("name") == "Xyldara Security"
                    and s_tool.get("version") == "0.2.0"
                    and s_tool.get("preview") is True
                    and s_tool.get("read_only") is True
                    and s_tool.get("local_only") is True
                    and s_tool.get("history") is True
                    and s_tool.get("scheduled") is True
                    and s_sys.get("hostname") == "xyldara-live"
                    and s_sys.get("architecture") == "x86_64"
                    and bool(str(s_sys.get("kernel", "")))
                    and "XYLDARA OS" in str(s_sys.get("os", ""))
                    and s_sys.get("accounts") == 2
                    and s_sys.get("uid0_accounts") == 1
                    and s_sys.get("suid_files") == 15
                    and s_sys.get("trusted_keys") == 3
                )
            security_checks = {}
            security_report_ok = False
            if isinstance(security_report, dict):
                sc = security_report.get("checks") if isinstance(security_report.get("checks"), list) else []
                security_checks = {c.get("name"): c for c in sc if isinstance(c, dict)}
                s_tool = security_report.get("tool") if isinstance(security_report.get("tool"), dict) else {}
                s_sys = security_report.get("system") if isinstance(security_report.get("system"), dict) else {}
                security_report_ok = (
                    security_report.get("ok") is True
                    and security_report.get("passed") == 14
                    and security_report.get("failed") == 0
                    and float(security_report.get("duration_ms", 0)) > 0
                    and s_tool.get("name") == "Xyldara Security"
                    and s_sys.get("accounts") == 2
                    and s_sys.get("uid0_accounts") == 1
                    and s_sys.get("suid_files") == 15
                    and s_sys.get("trusted_keys") == 3
                    and set(security_checks) == set(security_expected)
                    and has_output_line(security_report_out, "security_report_rc=0")
                    and all(
                        security_checks[n].get("ok") is True
                        and security_checks[n].get("category") == cat
                        and isinstance(security_checks[n].get("label"), str)
                        and bool(security_checks[n].get("label"))
                        and isinstance(security_checks[n].get("detail"), str)
                        and bool(security_checks[n].get("detail"))
                        for n, cat in security_expected.items()
                    )
                    and security_checks["root_password"].get("detail") == "yescrypt"
                    and security_checks["empty_passwords"].get("detail", "").endswith("empty of 23")
                    and security_checks["uid0_accounts"].get("detail") == "root only"
                    and security_checks["shadow_permissions"].get("detail") == "mode 600, root"
                    and security_checks["xyldara_groups"].get("detail") == "not in wheel/sudo"
                    and security_checks["world_writable"].get("detail") == "0 files"
                    and security_checks["suid_safe"].get("detail") == "15 binaries"
                    and security_checks["home_permissions"].get("detail") == "mode 700, xyldara"
                    and security_checks["trusted_keys"].get("detail") == "3 public keys"
                    and security_checks["aslr"].get("detail") == "value 2"
                    and security_checks["dmesg_restrict"].get("detail") == "value 1"
                    and security_checks["kptr_restrict"].get("detail") == "value 1"
                    and "non-loopback" in str(security_checks["listening_sockets"].get("detail", ""))
                    and security_checks["remote_login"].get("detail") == "no sshd binary"
                )
            if isinstance(security_report, dict):
                (artifacts / "xyldara-security-report.json").write_text(
                    json.dumps(security_report, indent=2) + "\n")
            security_text_ok = (
                has_output_line(security_text_out, 'XYLDARA_SECURITY_INFO name="Xyldara Security" version=0.2.0')
                and re.search(r'^XYLDARA_SECURITY_SYSTEM hostname=xyldara-live kernel=\S+ arch=x86_64 '
                              r'os="[^"]+" accounts=2 uid0=1 suid=15 trusted_keys=3\r?$',
                              security_text_out, re.M) is not None
                and len(re.findall(r'^XYLDARA_SECURITY_CHECK name=', security_text_out, re.M)) == 14
                and has_output_line(security_text_out, 'XYLDARA_SECURITY_CHECK name=aslr category=kernel state=pass detail="value 2"')
                and has_output_line(security_text_out, 'XYLDARA_SECURITY_CHECK name=kptr_restrict category=kernel state=pass detail="value 1"')
                and has_output_line(security_text_out, 'XYLDARA_SECURITY_CHECK name=remote_login category=network state=pass detail="no sshd binary"')
                and re.search(r'^XYLDARA_SECURITY_REPORT ok=1 passed=14 failed=0 duration_ms=[\d.]+\r?$',
                              security_text_out, re.M) is not None
                and has_output_line(security_text_out, "security_text_rc=0")
            )
            security_user_ok = False
            if isinstance(security_user, dict):
                sc_u = {c.get("name"): c for c in security_user.get("checks", []) if isinstance(c, dict)}
                security_user_ok = (
                    security_user.get("ok") is False
                    and security_user.get("passed") == 12
                    and security_user.get("failed") == 2
                    and isinstance(security_user.get("tool"), dict)
                    and security_user["tool"].get("name") == "Xyldara Security"
                    and set(n for n, c in sc_u.items() if c.get("ok") is False) == {"root_password", "empty_passwords"}
                    and "security_user_info_rc=0" in security_user_out
                    and "security_user_report_rc=4" in security_user_out
                )
            security_usage_ok = (
                "security_bogus_rc=2" in security_user_out
                and "security_badopt_rc=2" in security_user_out
                and "security_badaudit_rc=2" in security_user_out
            )
            security_cli_ok = (
                security_files_ok and security_info_ok and security_report_ok and security_text_ok
                and security_user_ok and security_usage_ok
            )
            if security_cli_ok:
                _ss = security_info["system"]
                _sd = {n: security_checks[n]["detail"] for n in security_expected}
                security_cli_detail = (
                    f"Xyldara Security CLI: 14 checks passed in {security_report['duration_ms']} ms on "
                    f"2 login accounts (UID 0: root), {_ss['suid_files']} SUID/SGID binaries, "
                    f"{_ss['trusted_keys']} trusted keys: {_sd['root_password']}, shadow {_sd['shadow_permissions']}, "
                    f"{_sd['world_writable']}, {_sd['home_permissions']}, kernel {_sd['aslr']}/"
                    f"{_sd['dmesg_restrict']}/{_sd['kptr_restrict']}, listeners {_sd['listening_sockets']}, "
                    f"{_sd['remote_login']}; non-root report: 12 passed, 2 shadow checks failed (rc 4); "
                    f"usage errors exit 2"
                )
            else:
                security_cli_detail = (
                    f"Xyldara Security CLI mismatch: files={security_files_ok} info={security_info_ok} "
                    f"report={security_report_ok} text={security_text_ok} user={security_user_ok} "
                    f"usage={security_usage_ok}"
                )
            check(names[88], security_cli_ok, security_cli_detail)

            # ---- Xyldara Security window: 1000x560 Qt Quick window on the
            # root desktop. Content origin screen (140,108); header 58 px;
            # left panel x 16..344; right panel x 360..984, y 70..502; Run
            # audit button center window (462, 445) -> screen (602, 553).
            # Footer status screen (164..900, 626..666). Check badges screen
            # x 1056..1112, details screen x 900..1044, rows screen y 216..524.
            send("echo; rm -f /tmp/xyldara-security-gui.log; "
                 f"XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                 "/usr/local/bin/xyldara-security >/tmp/xyldara-security-gui.log 2>&1 & echo XYLDARA_SECURITY_BG")
            security_proc = wait_proc("xyldara-security", 15.0)

            def security_log() -> str:
                return strip_ansi(run_cmd("echo; cat /tmp/xyldara-security-gui.log 2>/dev/null; echo; echo SECURITY_LOG_END",
                                          "SECURITY_LOG_END", timeout=8.0))

            def security_wait_log(predicate, timeout: float = 25.0) -> str:
                deadline = time.monotonic() + timeout
                log = ""
                while time.monotonic() < deadline:
                    log = security_log()
                    if predicate(log):
                        return log
                    time.sleep(0.8)
                return log

            security_ready_re = re.compile(
                r'^XYLDARA_SECURITY_READY version=0\.2\.0 checks=14 accounts=2 uid0=1 suid=15 trusted_keys=3 '
                r'history=0 schedule=enabled\r?$',
                re.M)
            security_log_ready = (security_wait_log(lambda t: security_ready_re.search(t) is not None, 25.0)
                                  if security_proc else "")
            time.sleep(1.0)
            security_init_ppm = artifacts / "xyldara-security.ppm"
            security_init_png = artifacts / "xyldara-security.png"
            security_init_shot = (qmp_screendump(str(security_init_ppm)) and security_init_ppm.is_file()
                                  if security_proc else False)
            security_init_diff = 0.0
            security_frame = None
            security_init_green = -1
            if security_init_shot:
                ppm_to_png(security_init_ppm, security_init_png)
                security_init_diff = ppm_diff_ratio(ppm, security_init_ppm)
                security_frame = window_frame(security_init_ppm)
                security_init_green = color_pixels(security_init_ppm, 164, 626, 900, 666, "green")
            security_frame_ok = (
                security_frame is not None
                and 995 <= security_frame[2] - security_frame[0] <= 1005
                and 580 <= security_frame[3] - security_frame[1] <= 590
            )
            security_ready_ok = (
                security_proc and security_ready_re.search(security_log_ready) is not None
                and security_init_shot and security_init_png.is_file()
                and security_init_png.stat().st_size > 8000 and security_init_diff >= 0.05
                and security_frame_ok and security_init_green > 20
            )

            security_run_ppm = artifacts / "xyldara-security-run.ppm"
            security_run_png = artifacts / "xyldara-security-run.png"
            qmp_mouse(602, 553)
            security_run_re = re.compile(r'^XYLDARA_SECURITY_RUN ok=1 passed=14 failed=0 duration_ms=[\d.]+ history=1\r?$', re.M)
            security_log_run = (security_wait_log(lambda t: security_run_re.search(t) is not None, 30.0)
                                if security_ready_ok else "")
            time.sleep(0.8)
            security_run_shot = (qmp_screendump(str(security_run_ppm)) and security_run_ppm.is_file()
                                 if security_ready_ok else False)
            security_run_diff = 0.0
            security_run_green = -1
            security_badge_changed = -1
            security_detail_changed = -1
            security_history_changed = -1
            if security_run_shot:
                ppm_to_png(security_run_ppm, security_run_png)
                security_run_diff = ppm_diff_ratio(security_init_ppm, security_run_ppm)
                security_run_green = color_pixels(security_run_ppm, 164, 626, 900, 666, "green")
                security_badge_changed = changed_pixels(security_init_ppm, security_run_ppm, 1056, 216, 1112, 524)
                security_detail_changed = changed_pixels(security_init_ppm, security_run_ppm, 900, 216, 1044, 524)
                # Left panel SCHEDULE / HISTORY / LAST AUDIT rows (screen
                # x 160..456, y 540..608): "0 recorded"/"—" change to
                # "1 recorded"/"All passed · 14/14" after Run audit.
                security_history_changed = changed_pixels(security_init_ppm, security_run_ppm, 160, 540, 456, 608)
            security_gui_run_ok = (
                security_run_shot and security_run_png.is_file() and security_run_png.stat().st_size > 8000
                and security_run_re.search(security_log_run) is not None
                and security_run_diff >= 0.003 and security_run_green > 20
                and security_badge_changed > 100 and security_detail_changed > 100
                and security_history_changed > 40
            )

            security_closed = False
            security_back_diff = 1.0
            security_back_ppm = artifacts / "xyldara-security-desktop-back.ppm"
            security_back_png = artifacts / "xyldara-security-desktop-back.png"
            if security_proc:
                qmp_key("alt", "f4")
                security_closed = wait_gone("xyldara-security", 12.0)
                if not security_closed:
                    run_cmd("echo; pkill -f '^([^ ]*/)?xyldara-security( |$)'; sleep 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                time.sleep(1.2)
                if qmp_screendump(str(security_back_ppm)) and security_back_ppm.is_file():
                    ppm_to_png(security_back_ppm, security_back_png)
                    security_back_diff = ppm_diff_ratio(ppm, security_back_ppm)
            run_cmd("echo; rm -f /tmp/xyldara-security-gui.log; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)

            security_gui_ok = (
                security_ready_ok and security_gui_run_ok and security_closed and security_back_diff < 0.02
            )
            security_gui_detail = (
                f"Xyldara Security window (frame {security_frame}, Qt Quick): ready (system facts, 14 check rows "
                f"pending, green status {security_init_green}, diff {security_init_diff:.1%} vs desktop); "
                f"Run audit (screen 602,553) passed all 14 checks with PASS badges (badge pixels changed "
                f"{security_badge_changed}, detail pixels changed {security_detail_changed}, history rows pixels "
                f"changed {security_history_changed}, green status {security_run_green}, diff "
                f"{security_run_diff:.1%} vs initial); Alt+F4 closed the window and "
                f"returned to the desktop (diff {security_back_diff:.1%})"
                if security_gui_ok else
                f"Xyldara Security window mismatch: proc={security_proc} ready={security_ready_ok} "
                f"(log={security_ready_re.search(security_log_ready) is not None}, shot={security_init_shot}, "
                f"diff={security_init_diff:.1%}, frame={security_frame}, green={security_init_green}) "
                f"run={security_gui_run_ok} (marker={security_run_re.search(security_log_run) is not None}, "
                f"shot={security_run_shot}, diff={security_run_diff:.1%}, green={security_run_green}, "
                f"badge={security_badge_changed}, detail={security_detail_changed}, "
                f"history_rows={security_history_changed}) closed={security_closed} "
                f"back_diff={security_back_diff:.1%}"
            )
            check(names[89], security_gui_ok, security_gui_detail)

            # ---- Xyldara Security 0.2: daily scheduled audit (systemd timer +
            # oneshot service) and audit history (newest first, limit, clear,
            # no-save, non-root run cannot write history).
            sec2_units_out = strip_ansi(run_cmd(
                "echo; test -f /etc/systemd/system/xyldara-security-audit.service && "
                "test -f /etc/systemd/system/xyldara-security-audit.timer && "
                "test -L /etc/systemd/system/timers.target.wants/xyldara-security-audit.timer && "
                "echo sec2_units=yes || echo sec2_units=no; "
                "echo sec2_enabled=$(systemctl is-enabled xyldara-security-audit.timer 2>/dev/null); "
                "echo sec2_active=$(systemctl is-active xyldara-security-audit.timer 2>/dev/null); "
                "echo sec2_timer_listed=$(systemctl list-timers --all --no-pager 2>/dev/null | "
                "grep -c 'xyldara-security-audit.timer'); "
                "echo sec2_service_unit=$(systemctl show xyldara-security-audit.timer -p Unit --value 2>/dev/null); "
                "echo SEC2_UNITS_END", "SEC2_UNITS_END", timeout=20.0))
            sec2_hist0_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --json; echo sec2_hist0_rc=$?; echo SEC2_H0_END",
                "SEC2_H0_END", timeout=30.0))
            sec2_h0 = extract_json(sec2_hist0_out)
            sec2_sched_out = strip_ansi(run_cmd(
                "echo; systemctl start xyldara-security-audit.service; echo sec2_start_rc=$?; sleep 1; "
                "echo sec2_report=$(journalctl -b -u xyldara-security-audit.service --no-pager 2>/dev/null | "
                "grep -c 'XYLDARA_SECURITY_REPORT ok=1 passed=14 failed=0'); "
                "echo sec2_saved=$(journalctl -b -u xyldara-security-audit.service --no-pager 2>/dev/null | "
                "grep -c 'XYLDARA_SECURITY_HISTORY_SAVED saved=1 entries=2 source=scheduled'); "
                "echo sec2_svc_status=$(systemctl show xyldara-security-audit.service -p ExecMainStatus --value 2>/dev/null); "
                "echo sec2_svc_result=$(systemctl show xyldara-security-audit.service -p Result --value 2>/dev/null); "
                "echo SEC2_SCHED_END", "SEC2_SCHED_END", timeout=45.0))
            sec2_hist1_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --json; echo; echo SEC2_H1_END", "SEC2_H1_END", timeout=30.0))
            sec2_h1 = extract_json(sec2_hist1_out)
            sec2_audit_out = strip_ansi(run_cmd(
                "echo; xyldara-security audit --json; echo sec2_audit_rc=$?; echo; echo SEC2_AUDIT_END",
                "SEC2_AUDIT_END", timeout=60.0))
            sec2_audit = extract_json(sec2_audit_out)
            sec2_hist3_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --json; echo; echo SEC2_H3_END", "SEC2_H3_END", timeout=30.0))
            sec2_h3 = extract_json(sec2_hist3_out)
            if isinstance(sec2_h3, dict):
                (artifacts / "xyldara-security-history.json").write_text(
                    json.dumps(sec2_h3, indent=2) + "\n")
            sec2_limit_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --json --limit 1; echo sec2_limit_rc=$?; echo; echo SEC2_LIMIT_END",
                "SEC2_LIMIT_END", timeout=30.0))
            sec2_limit = extract_json(sec2_limit_out)
            sec2_text_out = strip_ansi(run_cmd(
                "echo; xyldara-security history; echo sec2_text_rc=$?; echo SEC2_TEXT_END",
                "SEC2_TEXT_END", timeout=30.0))
            sec2_clear_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --clear; echo sec2_clear_rc=$?; "
                "test ! -e /var/lib/xyldara/security/history.jsonl && echo sec2_file_gone=yes || echo sec2_file_gone=no; "
                "xyldara-security history; echo sec2_list_rc=$?; echo SEC2_CLEAR_END",
                "SEC2_CLEAR_END", timeout=30.0))
            sec2_afterclear_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --json; echo; echo SEC2_AC_END", "SEC2_AC_END", timeout=30.0))
            sec2_ac = extract_json(sec2_afterclear_out)
            sec2_nosave_out = strip_ansi(run_cmd(
                "echo; xyldara-security audit --json --no-save; echo sec2_nosave_rc=$?; echo; echo SEC2_NOSAVE_END",
                "SEC2_NOSAVE_END", timeout=60.0))
            sec2_nosave = extract_json(sec2_nosave_out)
            sec2_info_out = strip_ansi(run_cmd(
                "echo; xyldara-security info --json; echo; echo SEC2_INFO_END", "SEC2_INFO_END", timeout=30.0))
            sec2_info = extract_json(sec2_info_out)
            sec2_user_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-security audit --json' > /tmp/sec2-user-audit.json 2>/dev/null; "
                "echo sec2_user_rc=$?; cat /tmp/sec2-user-audit.json; echo; "
                "rm -f /tmp/sec2-user-audit.json; echo SEC2_USER_END", "SEC2_USER_END", timeout=60.0))
            sec2_user = extract_json(sec2_user_out)
            sec2_userhist_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --json; echo; echo SEC2_UH_END", "SEC2_UH_END", timeout=30.0))
            sec2_uh = extract_json(sec2_userhist_out)
            sec2_usage_out = strip_ansi(run_cmd(
                "echo; xyldara-security history --bogus >/dev/null 2>&1; echo sec2_bogus_rc=$?; "
                "xyldara-security history --limit x >/dev/null 2>&1; echo sec2_limit_bad_rc=$?; "
                "xyldara-security history --limit >/dev/null 2>&1; echo sec2_limit_missing_rc=$?; "
                "xyldara-security audit --source bogus >/dev/null 2>&1; echo sec2_source_bad_rc=$?; "
                "echo SEC2_USAGE_END", "SEC2_USAGE_END", timeout=20.0))

            sec2_units_ok = (
                has_output_line(sec2_units_out, "sec2_units=yes")
                and has_output_line(sec2_units_out, "sec2_enabled=enabled")
                and has_output_line(sec2_units_out, "sec2_active=active")
                and re.search(r"^sec2_timer_listed=[1-9]\d*\r?$", sec2_units_out, re.M) is not None
                and has_output_line(sec2_units_out, "sec2_service_unit=xyldara-security-audit.service")
            )

            def sec2_entry_ok(e, source: str) -> bool:
                return (isinstance(e, dict) and e.get("source") == source
                        and e.get("ok") is True and e.get("passed") == 14 and e.get("failed") == 0
                        and float(e.get("duration_ms", 0)) > 0
                        and re.match(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$", str(e.get("time", ""))) is not None)

            sec2_h0_ok = (
                isinstance(sec2_h0, dict) and sec2_h0.get("ok") is True
                and sec2_h0.get("total") == 1 and sec2_h0.get("count") == 1
                and isinstance(sec2_h0.get("entries"), list) and len(sec2_h0["entries"]) == 1
                and sec2_entry_ok(sec2_h0["entries"][0], "window")
                and has_output_line(sec2_hist0_out, "sec2_hist0_rc=0")
            )
            sec2_sched_ok = (
                has_output_line(sec2_sched_out, "sec2_start_rc=0")
                and has_output_line(sec2_sched_out, "sec2_report=1")
                and has_output_line(sec2_sched_out, "sec2_saved=1")
                and has_output_line(sec2_sched_out, "sec2_svc_status=0")
                and has_output_line(sec2_sched_out, "sec2_svc_result=success")
            )
            sec2_h1_ok = (
                isinstance(sec2_h1, dict) and sec2_h1.get("ok") is True
                and sec2_h1.get("total") == 2 and sec2_h1.get("count") == 2
                and isinstance(sec2_h1.get("entries"), list) and len(sec2_h1["entries"]) == 2
                and sec2_entry_ok(sec2_h1["entries"][0], "scheduled")
                and sec2_entry_ok(sec2_h1["entries"][1], "window")
            )
            sec2_audit_ok = (
                isinstance(sec2_audit, dict) and sec2_audit.get("ok") is True
                and sec2_audit.get("passed") == 14 and sec2_audit.get("failed") == 0
                and isinstance(sec2_audit.get("history"), dict)
                and sec2_audit["history"].get("saved") is True
                and sec2_audit["history"].get("no_save") is False
                and sec2_audit["history"].get("entries") == 3
                and sec2_audit["history"].get("source") == "cli"
                and has_output_line(sec2_audit_out, "sec2_audit_rc=0")
            )
            sec2_h3_ok = (
                isinstance(sec2_h3, dict) and sec2_h3.get("total") == 3 and sec2_h3.get("count") == 3
                and isinstance(sec2_h3.get("entries"), list) and len(sec2_h3["entries"]) == 3
                and sec2_entry_ok(sec2_h3["entries"][0], "cli")
                and sec2_entry_ok(sec2_h3["entries"][1], "scheduled")
                and sec2_entry_ok(sec2_h3["entries"][2], "window")
            )
            sec2_limit_ok = (
                isinstance(sec2_limit, dict) and sec2_limit.get("total") == 3
                and sec2_limit.get("count") == 1
                and isinstance(sec2_limit.get("entries"), list) and len(sec2_limit["entries"]) == 1
                and sec2_entry_ok(sec2_limit["entries"][0], "cli")
                and has_output_line(sec2_limit_out, "sec2_limit_rc=0")
            )
            sec2_text_ok = (
                has_output_line(sec2_text_out, "XYLDARA_SECURITY_HISTORY entries=3 shown=3")
                and len(re.findall(r"^XYLDARA_SECURITY_HISTORY_ENTRY ", sec2_text_out, re.M)) == 3
                and re.search(r"^XYLDARA_SECURITY_HISTORY_ENTRY index=1 time=\S+ source=cli passed=14 failed=0 "
                              r"ok=1 duration_ms=[\d.]+\r?$", sec2_text_out, re.M) is not None
                and re.search(r"^XYLDARA_SECURITY_HISTORY_ENTRY index=2 time=\S+ source=scheduled passed=14 failed=0 "
                              r"ok=1 duration_ms=[\d.]+\r?$", sec2_text_out, re.M) is not None
                and re.search(r"^XYLDARA_SECURITY_HISTORY_ENTRY index=3 time=\S+ source=window passed=14 failed=0 "
                              r"ok=1 duration_ms=[\d.]+\r?$", sec2_text_out, re.M) is not None
                and has_output_line(sec2_text_out, "XYLDARA_SECURITY_HISTORY_END entries=3")
                and has_output_line(sec2_text_out, "sec2_text_rc=0")
            )
            sec2_clear_ok = (
                re.search(r'^XYLDARA_SECURITY_HISTORY_CLEARED ok=1 path="[^"]+"\r?$', sec2_clear_out, re.M) is not None
                and has_output_line(sec2_clear_out, "sec2_clear_rc=0")
                and has_output_line(sec2_clear_out, "sec2_file_gone=yes")
                and has_output_line(sec2_clear_out, "XYLDARA_SECURITY_HISTORY entries=0 shown=0")
                and has_output_line(sec2_clear_out, "XYLDARA_SECURITY_HISTORY_END entries=0")
                and has_output_line(sec2_clear_out, "sec2_list_rc=0")
            )
            sec2_afterclear_ok = (
                isinstance(sec2_ac, dict) and sec2_ac.get("total") == 0 and sec2_ac.get("count") == 0
                and sec2_ac.get("entries") == []
            )
            sec2_nosave_ok = (
                isinstance(sec2_nosave, dict) and sec2_nosave.get("ok") is True
                and sec2_nosave.get("passed") == 14 and sec2_nosave.get("failed") == 0
                and isinstance(sec2_nosave.get("history"), dict)
                and sec2_nosave["history"].get("saved") is False
                and sec2_nosave["history"].get("no_save") is True
                and sec2_nosave["history"].get("entries") == 0
                and has_output_line(sec2_nosave_out, "sec2_nosave_rc=0")
            )
            sec2_info_ok = False
            if isinstance(sec2_info, dict):
                s2_tool = sec2_info.get("tool") if isinstance(sec2_info.get("tool"), dict) else {}
                s2_sched = sec2_info.get("schedule") if isinstance(sec2_info.get("schedule"), dict) else {}
                s2_hist = sec2_info.get("history") if isinstance(sec2_info.get("history"), dict) else {}
                s2_sys = sec2_info.get("system") if isinstance(sec2_info.get("system"), dict) else {}
                sec2_info_ok = (
                    sec2_info.get("ok") is True
                    and s2_tool.get("name") == "Xyldara Security" and s2_tool.get("version") == "0.2.0"
                    and s2_tool.get("history") is True and s2_tool.get("scheduled") is True
                    and s2_sys.get("hostname") == "xyldara-live"
                    and s2_sched.get("unit") == "xyldara-security-audit.timer"
                    and s2_sched.get("service") == "xyldara-security-audit.service"
                    and s2_sched.get("calendar") == "daily"
                    and s2_sched.get("enabled") is True and s2_sched.get("active") is True
                    and bool(str(s2_sched.get("next", "")))
                    and s2_hist.get("total") == 0
                    and s2_hist.get("path") == "/var/lib/xyldara/security/history.jsonl"
                )
            sec2_user_ok = False
            if isinstance(sec2_user, dict):
                u_hist = sec2_user.get("history") if isinstance(sec2_user.get("history"), dict) else {}
                sec2_user_ok = (
                    sec2_user.get("ok") is False
                    and sec2_user.get("passed") == 12 and sec2_user.get("failed") == 2
                    and u_hist.get("saved") is False and u_hist.get("entries") == 0
                    and has_output_line(sec2_user_out, "sec2_user_rc=4")
                    and isinstance(sec2_uh, dict) and sec2_uh.get("total") == 0
                )
            sec2_usage_ok = (
                has_output_line(sec2_usage_out, "sec2_bogus_rc=2")
                and has_output_line(sec2_usage_out, "sec2_limit_bad_rc=2")
                and has_output_line(sec2_usage_out, "sec2_limit_missing_rc=2")
                and has_output_line(sec2_usage_out, "sec2_source_bad_rc=2")
            )
            sec2_ok = (
                sec2_units_ok and sec2_h0_ok and sec2_sched_ok and sec2_h1_ok and sec2_audit_ok
                and sec2_h3_ok and sec2_limit_ok and sec2_text_ok and sec2_clear_ok
                and sec2_afterclear_ok and sec2_nosave_ok and sec2_info_ok and sec2_user_ok
                and sec2_usage_ok
            )
            if sec2_ok:
                sec2_detail = (
                    "Xyldara Security 0.2 scheduled audit and history: xyldara-security-audit.timer "
                    "enabled and active (daily, next "
                    f"{sec2_info['schedule']['next']}); starting xyldara-security-audit.service exited 0 and "
                    "logged REPORT ok=1 passed=14 failed=0 and HISTORY_SAVED saved=1 entries=2 source=scheduled; "
                    "history after the window run and the timer: total 2 (newest scheduled, then window); "
                    "CLI audit saved entry 3 (source cli); history --limit 1 returned the newest entry; "
                    "text history listed 3 entries newest first; non-root audit: 12 passed, 2 failed, rc 4, "
                    "no history saved; audit --no-save: rc 0, not saved; history --clear removed the file "
                    "(total 0); info --json reports schedule daily/active and history path; usage errors exit 2"
                )
            else:
                sec2_detail = (
                    f"Xyldara Security schedule/history mismatch: units={sec2_units_ok} hist0={sec2_h0_ok} "
                    f"sched={sec2_sched_ok} hist1={sec2_h1_ok} audit={sec2_audit_ok} hist3={sec2_h3_ok} "
                    f"limit={sec2_limit_ok} text={sec2_text_ok} clear={sec2_clear_ok} "
                    f"afterclear={sec2_afterclear_ok} nosave={sec2_nosave_ok} info={sec2_info_ok} "
                    f"user={sec2_user_ok} usage={sec2_usage_ok}"
                )
            check(names[92], sec2_ok, sec2_detail)

            # ---- Xyldara Recovery 0.1 CLI check: recovery diagnostics (boot
            # mode, live root, memory, components, trusted keys, Defender
            # database and integrity, security sysctl baseline, enabled
            # network services), report export, non-root run, usage errors.
            recovery_files_out = strip_ansi(run_cmd(
                "echo; xyldara-recovery version; echo recovery_version_rc=$?; "
                "test -x /usr/local/bin/xyldara-recovery && test -L /usr/local/bin/yee-recovery && "
                "test -f /run/archiso/bootmnt/loader/entries/02-xyldara-recovery.conf && "
                "grep -q 'XYLDARA OS Recovery' /run/archiso/bootmnt/loader/entries/02-xyldara-recovery.conf && "
                "grep -q 'xyldara.recovery=1' /run/archiso/bootmnt/loader/entries/02-xyldara-recovery.conf && "
                "grep -q 'sort-key 02' /run/archiso/bootmnt/loader/entries/02-xyldara-recovery.conf && "
                "echo recovery_files=yes || echo recovery_files=no; echo RECOVERY_FILES_END",
                "RECOVERY_FILES_END", timeout=15.0))
            recovery_info_out = strip_ansi(run_cmd(
                "echo; xyldara-recovery info --json; echo; echo RECOVERY_INFO_END",
                "RECOVERY_INFO_END", timeout=30.0))
            recovery_info = extract_json(recovery_info_out)
            recovery_diag_out = strip_ansi(run_cmd(
                "echo; xyldara-recovery diagnose --json; echo recovery_diag_rc=$?; echo; echo RECOVERY_DIAG_END",
                "RECOVERY_DIAG_END", timeout=60.0))
            recovery_diag = extract_json(recovery_diag_out)
            recovery_text_out = strip_ansi(run_cmd(
                "echo; xyldara-recovery report; echo recovery_text_rc=$?; echo RECOVERY_TEXT_END",
                "RECOVERY_TEXT_END", timeout=60.0))
            recovery_export_out = strip_ansi(run_cmd(
                "echo; rm -rf /tmp/xyldara-recovery-test; xyldara-recovery export /tmp/xyldara-recovery-test; "
                "echo recovery_export_rc=$?; ls /tmp/xyldara-recovery-test; echo ---; "
                "cat /tmp/xyldara-recovery-test/recovery-report.json; echo; echo ---; "
                "cat /tmp/xyldara-recovery-test/recovery-report.txt; echo RECOVERY_EXPORT_END",
                "RECOVERY_EXPORT_END", timeout=45.0))
            recovery_export = extract_json(recovery_export_out)
            recovery_user_out = strip_ansi(run_cmd(
                "echo; runuser -l xyldara -c 'xyldara-recovery info --json' > /tmp/xyldara-recovery-user-info.json; "
                "echo recovery_user_info_rc=$?; "
                "runuser -l xyldara -c 'xyldara-recovery diagnose --json' > /tmp/xyldara-recovery-user.json 2>/dev/null; "
                "echo recovery_user_diag_rc=$?; cat /tmp/xyldara-recovery-user.json; echo; "
                "rm -f /tmp/xyldara-recovery-user-info.json /tmp/xyldara-recovery-user.json; "
                "rm -rf /tmp/xyldara-recovery-test; "
                "xyldara-recovery bogus >/dev/null 2>&1; echo recovery_bogus_rc=$?; "
                "xyldara-recovery report --bogus >/dev/null 2>&1; echo recovery_badopt_rc=$?; "
                "xyldara-recovery diagnose --bogus >/dev/null 2>&1; echo recovery_baddiag_rc=$?; "
                "xyldara-recovery export >/dev/null 2>&1; echo recovery_nodir_rc=$?; "
                "runuser -l xyldara -c 'xyldara-recovery export /root/xyldara-recovery-denied' >/dev/null 2>&1; "
                "echo recovery_denied_rc=$?; echo RECOVERY_USER_END", "RECOVERY_USER_END", timeout=60.0))
            recovery_user = extract_json(recovery_user_out)
            recovery_expected = {
                "boot_mode": "system", "live_root": "system", "memory": "system",
                "components": "files", "desktop_config": "files", "trusted_keys": "files",
                "defender_db": "integrity", "integrity": "integrity",
                "security_baseline": "config", "network_services": "config",
            }
            recovery_files_ok = (
                has_output_line(recovery_files_out, "xyldara-recovery 0.1.0 (Xyldara Recovery, XYLDARA OS)")
                and has_output_line(recovery_files_out, "recovery_version_rc=0")
                and has_output_line(recovery_files_out, "recovery_files=yes")
            )
            recovery_info_ok = False
            if isinstance(recovery_info, dict):
                r_tool = recovery_info.get("tool") if isinstance(recovery_info.get("tool"), dict) else {}
                r_sys = recovery_info.get("system") if isinstance(recovery_info.get("system"), dict) else {}
                recovery_info_ok = (
                    recovery_info.get("ok") is True
                    and r_tool.get("name") == "Xyldara Recovery"
                    and r_tool.get("version") == "0.1.0"
                    and r_tool.get("preview") is True
                    and r_tool.get("read_only") is True
                    and r_tool.get("local_only") is True
                    and r_sys.get("mode") == "normal"
                    and r_sys.get("recovery") is False
                    and "archisobasedir=xyldara" in str(r_sys.get("cmdline", ""))
                    and "xyldara.recovery=1" not in str(r_sys.get("cmdline", ""))
                    and r_sys.get("hostname") == "xyldara-live"
                    and r_sys.get("architecture") == "x86_64"
                    and bool(str(r_sys.get("kernel", "")))
                    and "XYLDARA OS" in str(r_sys.get("os", ""))
                    and isinstance(r_sys.get("memory_total_mib"), int) and r_sys["memory_total_mib"] >= 1024
                    and isinstance(r_sys.get("memory_available_mib"), int) and r_sys["memory_available_mib"] >= 256
                    and r_sys.get("root_filesystem") == "overlay"
                    and isinstance(r_sys.get("uptime_seconds"), int) and r_sys["uptime_seconds"] >= 0
                )
            recovery_checks = {}
            recovery_diag_ok = False
            if isinstance(recovery_diag, dict):
                rc_checks = recovery_diag.get("checks") if isinstance(recovery_diag.get("checks"), list) else []
                recovery_checks = {c.get("name"): c for c in rc_checks if isinstance(c, dict)}
                r_tool = recovery_diag.get("tool") if isinstance(recovery_diag.get("tool"), dict) else {}
                recovery_diag_ok = (
                    recovery_diag.get("ok") is True
                    and recovery_diag.get("passed") == 10
                    and recovery_diag.get("failed") == 0
                    and float(recovery_diag.get("duration_ms", 0)) > 0
                    and r_tool.get("name") == "Xyldara Recovery"
                    and set(recovery_checks) == set(recovery_expected)
                    and has_output_line(recovery_diag_out, "recovery_diag_rc=0")
                    and all(
                        recovery_checks[n].get("ok") is True
                        and recovery_checks[n].get("category") == cat
                        and isinstance(recovery_checks[n].get("label"), str)
                        and bool(recovery_checks[n].get("label"))
                        and isinstance(recovery_checks[n].get("detail"), str)
                        and bool(recovery_checks[n].get("detail"))
                        for n, cat in recovery_expected.items()
                    )
                    and recovery_checks["boot_mode"].get("detail") == "normal"
                    and recovery_checks["live_root"].get("detail") == "overlay on squashfs"
                    and re.search(r"^\d+ MiB available$", str(recovery_checks["memory"].get("detail", ""))) is not None
                    and recovery_checks["components"].get("detail") == "13 binaries"
                    and recovery_checks["desktop_config"].get("detail") == "4 files"
                    and recovery_checks["trusted_keys"].get("detail") == "3 public keys"
                    and recovery_checks["defender_db"].get("detail") == "3 rules, 29 files"
                    and recovery_checks["integrity"].get("detail") == "29 files verified"
                    and recovery_checks["security_baseline"].get("detail") == "kptr_restrict=1"
                    and recovery_checks["network_services"].get("detail") == "3 units enabled"
                )
            if isinstance(recovery_export, dict) and recovery_export.get("ok") is True:
                (artifacts / "xyldara-recovery-report.json").write_text(
                    json.dumps(recovery_export, indent=2) + "\n")
            recovery_text_ok = (
                has_output_line(recovery_text_out, 'XYLDARA_RECOVERY_INFO name="Xyldara Recovery" version=0.1.0')
                and re.search(r'^XYLDARA_RECOVERY_SYSTEM hostname=xyldara-live kernel=\S+ arch=x86_64 mode=normal '
                              r'os="[^"]+" memory_total_mib=\d+ memory_available_mib=\d+ root=overlay\r?$',
                              recovery_text_out, re.M) is not None
                and len(re.findall(r'^XYLDARA_RECOVERY_CHECK name=', recovery_text_out, re.M)) == 10
                and has_output_line(recovery_text_out, 'XYLDARA_RECOVERY_CHECK name=boot_mode category=system state=pass detail="normal"')
                and has_output_line(recovery_text_out, 'XYLDARA_RECOVERY_CHECK name=integrity category=integrity state=pass detail="29 files verified"')
                and has_output_line(recovery_text_out, 'XYLDARA_RECOVERY_CHECK name=network_services category=config state=pass detail="3 units enabled"')
                and re.search(r'^XYLDARA_RECOVERY_REPORT ok=1 passed=10 failed=0 duration_ms=[\d.]+\r?$',
                              recovery_text_out, re.M) is not None
                and has_output_line(recovery_text_out, "recovery_text_rc=0")
            )
            recovery_export_ok = False
            if isinstance(recovery_export, dict):
                ex_tool = recovery_export.get("tool") if isinstance(recovery_export.get("tool"), dict) else {}
                ex_sys = recovery_export.get("system") if isinstance(recovery_export.get("system"), dict) else {}
                recovery_export_ok = (
                    recovery_export.get("ok") is True
                    and recovery_export.get("passed") == 10
                    and recovery_export.get("failed") == 0
                    and ex_tool.get("name") == "Xyldara Recovery"
                    and ex_sys.get("mode") == "normal"
                    and has_output_line(recovery_export_out, "recovery_export_rc=0")
                    and has_output_line(recovery_export_out, "XYLDARA_RECOVERY_EXPORT dir=/tmp/xyldara-recovery-test files=2")
                    and "recovery-report.json" in recovery_export_out
                    and "recovery-report.txt" in recovery_export_out
                    and 'XYLDARA_RECOVERY_INFO name="Xyldara Recovery" version=0.1.0' in recovery_export_out
                    and 'XYLDARA_RECOVERY_CHECK name=integrity category=integrity state=pass detail="29 files verified"' in recovery_export_out
                    and re.search(r'^XYLDARA_RECOVERY_REPORT ok=1 passed=10 failed=0 duration_ms=[\d.]+\r?$',
                                  recovery_export_out, re.M) is not None
                )
            recovery_user_ok = False
            if isinstance(recovery_user, dict):
                rc_u = {c.get("name"): c for c in recovery_user.get("checks", []) if isinstance(c, dict)}
                recovery_user_ok = (
                    recovery_user.get("ok") is True
                    and recovery_user.get("passed") == 10
                    and recovery_user.get("failed") == 0
                    and len(rc_u) == 10
                    and isinstance(recovery_user.get("tool"), dict)
                    and recovery_user["tool"].get("name") == "Xyldara Recovery"
                    and has_output_line(recovery_user_out, "recovery_user_info_rc=0")
                    and has_output_line(recovery_user_out, "recovery_user_diag_rc=0")
                )
            recovery_usage_ok = (
                has_output_line(recovery_user_out, "recovery_bogus_rc=2")
                and has_output_line(recovery_user_out, "recovery_badopt_rc=2")
                and has_output_line(recovery_user_out, "recovery_baddiag_rc=2")
                and has_output_line(recovery_user_out, "recovery_nodir_rc=2")
                and has_output_line(recovery_user_out, "recovery_denied_rc=3")
            )
            recovery_cli_ok = (
                recovery_files_ok and recovery_info_ok and recovery_diag_ok and recovery_text_ok
                and recovery_export_ok and recovery_user_ok and recovery_usage_ok
            )
            if recovery_cli_ok:
                _rs = recovery_info["system"]
                _rd = {n: recovery_checks[n]["detail"] for n in recovery_expected}
                recovery_cli_detail = (
                    f"Xyldara Recovery CLI: 10 checks passed in {recovery_diag['duration_ms']} ms in normal mode "
                    f"({_rd['live_root']}, {_rs['memory_available_mib']} MiB available, {_rd['components']}, "
                    f"{_rd['desktop_config']}, {_rd['trusted_keys']}, {_rd['defender_db']}, {_rd['integrity']}, "
                    f"{_rd['security_baseline']}, {_rd['network_services']}); boot entry 02-xyldara-recovery.conf "
                    f"present on the ISO; export wrote 2 files; non-root xyldara diagnose 10/10; usage errors "
                    f"exit 2 and a non-root export to /root fails with exit 3"
                )
            else:
                recovery_cli_detail = (
                    f"Xyldara Recovery CLI mismatch: files={recovery_files_ok} info={recovery_info_ok} "
                    f"diag={recovery_diag_ok} text={recovery_text_ok} export={recovery_export_ok} "
                    f"user={recovery_user_ok} usage={recovery_usage_ok}"
                )
            check(names[90], recovery_cli_ok, recovery_cli_detail)

            # ---- Xyldara Installer 0.1: CLI. Read-only info/disks/plan, and
            # refusals (unsafe device, partition node, confirmation mismatch,
            # missing confirmation, unknown command, non-root install) before
            # anything is written to /dev/vda.
            installer_boot_ready = False
            inst_info_region = strip_ansi(run_cmd("echo; xyldara-installer info --json; echo; echo INST_INFO_END",
                                                  "INST_INFO_END", timeout=20.0))
            inst_info = extract_json(inst_info_region)
            inst_disks_region = strip_ansi(run_cmd("echo; xyldara-installer disks --json; echo; echo INST_DISKS_END",
                                                   "INST_DISKS_END", timeout=20.0))
            inst_disks = extract_json(inst_disks_region)
            inst_plan_region = strip_ansi(run_cmd("echo; xyldara-installer plan --disk /dev/vda --json; echo; echo INST_PLAN_END",
                                                  "INST_PLAN_END", timeout=20.0))
            inst_plan = extract_json(inst_plan_region)
            inst_cli_text = strip_ansi(run_cmd(
                "echo; xyldara-installer version; "
                "xyldara-installer plan >/tmp/inst-plan.txt 2>&1; echo plan_auto_rc=$?; "
                "grep -q '^XYLDARA_INSTALLER_PLAN ok=1 disk=/dev/vda ' /tmp/inst-plan.txt && echo plan_auto_line=yes || echo plan_auto_line=no; "
                "xyldara-installer disks | grep -q '^XYLDARA_INSTALLER_DISKS total=1 eligible=1 target=/dev/vda' && echo disks_text=yes || echo disks_text=no; "
                "xyldara-installer plan --disk /dev/sr0 >/dev/null 2>&1; echo plan_sr0_rc=$?; "
                "xyldara-installer plan --disk /dev/vda1 >/dev/null 2>&1; echo plan_part_rc=$?; "
                "xyldara-installer plan --disk /dev/vda --confirm-erase /dev/vda >/dev/null 2>&1; echo plan_confirm_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/sdb >/dev/null 2>&1; echo mismatch_rc=$?; "
                "xyldara-installer install --disk /dev/vda >/dev/null 2>&1; echo missing_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase >/dev/null 2>&1; echo novalue_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda >/dev/null 2>&1; echo needs_user_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user alice >/dev/null 2>&1; echo needs_pass_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user alice --password >/dev/null 2>&1; echo novalue_pass_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user >/dev/null 2>&1; echo novalue_user_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user root --password alicepass9 >/dev/null 2>&1; echo bad_user_root_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user 'Bad Name' --password alicepass9 >/dev/null 2>&1; echo bad_user_chars_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user daemon --password alicepass9 >/dev/null 2>&1; echo bad_user_taken_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user alice --password short >/dev/null 2>&1; echo bad_pass_short_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user alice --password xyldarauser >/dev/null 2>&1; echo bad_pass_preview_rc=$?; "
                "xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user alice --password 'bad:password' >/dev/null 2>&1; echo bad_pass_char_rc=$?; "
                "xyldara-installer plan --disk /dev/vda --user alice >/dev/null 2>&1; echo plan_user_rc=$?; "
                "xyldara-installer bogus >/dev/null 2>&1; echo bogus_rc=$?; "
                "xyldara-installer help >/dev/null 2>&1; echo help_rc=$?; "
                "runuser -l xyldara -c 'xyldara-installer install --disk /dev/vda --confirm-erase /dev/vda --user alice --password alicepass9' >/dev/null 2>&1; echo nonroot_rc=$?; "
                "echo before_vda_parts=$(sfdisk -d /dev/vda 2>/dev/null | grep -c '^/dev/vda[12]'); "
                "rm -f /tmp/inst-plan.txt; echo INST_CLI_END", "INST_CLI_END", timeout=40.0))
            inst_info_ok = False
            if isinstance(inst_info, dict) and isinstance(inst_info.get("system"), dict) and isinstance(inst_info.get("tool"), dict):
                isys = inst_info["system"]
                inst_info_ok = (
                    inst_info.get("ok") is True
                    and inst_info["tool"].get("name") == "Xyldara Installer"
                    and inst_info["tool"].get("version") == "0.1.0"
                    and inst_info["tool"].get("preview") is True
                    and inst_info["tool"].get("erases_target") is True
                    and isys.get("rootfs") == "/run/archiso/airootfs"
                    and isys.get("rootfs_ready") is True
                    and isys.get("is_root") is True
                    and isys.get("uefi") is True
                    and isys.get("boot_medium") == "/dev/sr0"
                    and isys.get("hostname") == "xyldara-live"
                    and bool(isys.get("kernel_version"))
                    and inst_info.get("target") == "/dev/vda"
                    and inst_info.get("eligible") == 1
                )
            inst_kver = inst_info["system"].get("kernel_version") if isinstance(inst_info, dict) and isinstance(inst_info.get("system"), dict) else ""
            inst_disks_ok = False
            if isinstance(inst_disks, dict) and isinstance(inst_disks.get("disks"), list):
                dlist = inst_disks["disks"]
                vda = next((d for d in dlist if isinstance(d, dict) and d.get("path") == "/dev/vda"), None)
                inst_disks_ok = (
                    inst_disks.get("ok") is True
                    and inst_disks.get("total") == 1
                    and inst_disks.get("eligible") == 1
                    and inst_disks.get("target") == "/dev/vda"
                    and isinstance(vda, dict)
                    and vda.get("name") == "vda"
                    and vda.get("size_bytes") == 8 * 1024 * 1024 * 1024
                    and abs(float(vda.get("size_gib", 0)) - 8.0) < 0.01
                    and vda.get("eligible") is True
                    and vda.get("reason") == "ready"
                    and vda.get("target") is True
                    and vda.get("mounted") is False
                    and vda.get("live_medium") is False
                    and bool(vda.get("model"))
                    and all(not str(d.get("path", "")).startswith(("/dev/sr", "/dev/loop")) for d in dlist if isinstance(d, dict))
                )
            inst_plan_ok = False
            if isinstance(inst_plan, dict) and isinstance(inst_plan.get("esp"), dict) and isinstance(inst_plan.get("root"), dict):
                ipe = inst_plan["esp"]
                ipr = inst_plan["root"]
                inst_plan_ok = (
                    inst_plan.get("ok") is True
                    and inst_plan.get("disk") == "/dev/vda"
                    and inst_plan.get("partition_table") == "gpt"
                    and ipe.get("partition") == "/dev/vda1"
                    and ipe.get("size_mib") == 512
                    and ipe.get("filesystem") == "vfat"
                    and ipe.get("label") == "XYLDARA_ESP"
                    and ipr.get("partition") == "/dev/vda2"
                    and ipr.get("filesystem") == "ext4"
                    and ipr.get("label") == "xyldara-root"
                    and abs(float(ipr.get("size_gib", 0)) - 7.5) < 0.05
                    and inst_plan.get("bootloader") == "systemd-boot"
                    and inst_plan.get("rootfs") == "/run/archiso/airootfs"
                    and inst_plan.get("kernel") == inst_kver
                    and inst_plan.get("hostname") == "xyldara"
                    and inst_plan.get("destructive") is True
                )
            inst_cli_refuse_ok = (
                re.search(r"^xyldara-installer 0\.1\.0\r?$", inst_cli_text, re.M) is not None
                and has_output_line(inst_cli_text, "plan_auto_rc=0")
                and has_output_line(inst_cli_text, "plan_auto_line=yes")
                and has_output_line(inst_cli_text, "disks_text=yes")
                and has_output_line(inst_cli_text, "plan_sr0_rc=3")
                and has_output_line(inst_cli_text, "plan_part_rc=3")
                and has_output_line(inst_cli_text, "plan_confirm_rc=2")
                and has_output_line(inst_cli_text, "mismatch_rc=2")
                and has_output_line(inst_cli_text, "missing_rc=2")
                and has_output_line(inst_cli_text, "novalue_rc=2")
                and has_output_line(inst_cli_text, "needs_user_rc=2")
                and has_output_line(inst_cli_text, "needs_pass_rc=2")
                and has_output_line(inst_cli_text, "novalue_pass_rc=2")
                and has_output_line(inst_cli_text, "novalue_user_rc=2")
                and has_output_line(inst_cli_text, "bad_user_root_rc=2")
                and has_output_line(inst_cli_text, "bad_user_chars_rc=2")
                and has_output_line(inst_cli_text, "bad_user_taken_rc=2")
                and has_output_line(inst_cli_text, "bad_pass_short_rc=2")
                and has_output_line(inst_cli_text, "bad_pass_preview_rc=2")
                and has_output_line(inst_cli_text, "bad_pass_char_rc=2")
                and has_output_line(inst_cli_text, "plan_user_rc=2")
                and has_output_line(inst_cli_text, "bogus_rc=2")
                and has_output_line(inst_cli_text, "help_rc=0")
                and has_output_line(inst_cli_text, "nonroot_rc=3")
                and has_output_line(inst_cli_text, "before_vda_parts=0")
            )
            inst_cli_ok = inst_info_ok and inst_disks_ok and inst_plan_ok and inst_cli_refuse_ok
            inst_cli_detail = (
                f"Xyldara Installer CLI: info (live rootfs ready, root, UEFI, boot medium /dev/sr0, kernel {inst_kver}); "
                f"disks: /dev/vda 8.0 GiB eligible ready, sr0/loop excluded, target /dev/vda; "
                f"plan: GPT, /dev/vda1 512 MiB vfat XYLDARA_ESP, /dev/vda2 7.5 GiB ext4 xyldara-root, "
                f"systemd-boot, hostname xyldara; refusals: plan /dev/sr0 and /dev/vda1 exit 3, "
                f"plan with --confirm-erase/--user, --confirm-erase mismatch, missing value, missing disk, "
                f"missing --user or --password, reserved user root/daemon, invalid user name, short/preview/colon "
                f"password, unknown command exit 2, help exit 0, non-root install with valid credentials exit 3, "
                f"/dev/vda still has no partitions"
                if inst_cli_ok else
                f"Xyldara Installer CLI mismatch: info={inst_info_ok} disks={inst_disks_ok} plan={inst_plan_ok} "
                f"refusals={inst_cli_refuse_ok} (info={inst_info}, plan={inst_plan})"
            )
            check(names[94], inst_cli_ok, inst_cli_detail)

            # ---- Xyldara Installer 0.1 window: 1000x560 Qt Quick window on the
            # root desktop. Content origin screen (140,108). Disk row /dev/vda;
            # Install XYLDARA OS button center screen (612, 564). Confirm
            # dialog: user name field (513, 343), password field (744, 343),
            # confirm password field (513, 399), Cancel (520, 510), Erase and
            # install (740, 510). The window creates the typed user account,
            # installs the live system to /dev/vda (13 steps) and Alt+F4 returns
            # to the desktop.
            send("echo; rm -f /tmp/xyldara-installer-gui.log /run/xyldara/installer-report.json; "
                 f"XDG_RUNTIME_DIR={sess_rt} WAYLAND_DISPLAY={sess_wd} QT_QUICK_BACKEND=software "
                 "/usr/local/bin/xyldara-installer >/tmp/xyldara-installer-gui.log 2>&1 & echo XYLDARA_INSTALLER_BG")
            inst_proc = wait_proc("xyldara-installer", 15.0)

            def inst_gui_log() -> str:
                return strip_ansi(run_cmd("echo; cat /tmp/xyldara-installer-gui.log 2>/dev/null; echo; echo INST_GUI_LOG_END",
                                          "INST_GUI_LOG_END", timeout=8.0))

            def inst_gui_wait(predicate, timeout: float = 20.0) -> str:
                deadline = time.monotonic() + timeout
                log = ""
                while time.monotonic() < deadline:
                    log = inst_gui_log()
                    if predicate(log):
                        return log
                    time.sleep(0.8)
                return log

            inst_ready_re = re.compile(
                r'^XYLDARA_INSTALLER_READY version=0\.1\.0 disks=1 eligible=1 target=/dev/vda esp_mib=512\r?$',
                re.M)
            inst_log_ready = (inst_gui_wait(lambda t: inst_ready_re.search(t) is not None, 25.0)
                              if inst_proc else "")
            time.sleep(1.0)
            inst_init_ppm = artifacts / "xyldara-installer.ppm"
            inst_init_png = artifacts / "xyldara-installer.png"
            inst_init_shot = (qmp_screendump(str(inst_init_ppm)) and inst_init_ppm.is_file()) if inst_proc else False
            inst_init_diff = 0.0
            inst_frame = None
            inst_init_green = -1
            if inst_init_shot:
                ppm_to_png(inst_init_ppm, inst_init_png)
                inst_init_diff = ppm_diff_ratio(ppm, inst_init_ppm)
                inst_frame = window_frame(inst_init_ppm)
                inst_init_green = color_pixels(inst_init_ppm, 164, 626, 900, 666, "green")
            inst_frame_ok = (
                inst_frame is not None
                and 995 <= inst_frame[2] - inst_frame[0] <= 1005
                and 580 <= inst_frame[3] - inst_frame[1] <= 590
            )
            inst_ready_ok = (
                bool(inst_proc) and inst_ready_re.search(inst_log_ready) is not None
                and inst_init_shot and inst_init_png.is_file()
                and inst_init_png.stat().st_size > 8000 and inst_init_diff >= 0.05
                and inst_frame_ok and inst_init_green > 20
            )

            # Install -> confirmation dialog (no disk write yet).
            inst_confirm_ppm = artifacts / "xyldara-installer-confirm.ppm"
            inst_confirm_png = artifacts / "xyldara-installer-confirm.png"
            if inst_ready_ok:
                qmp_mouse(612, 564)
                time.sleep(0.9)
            inst_confirm_shot = (qmp_screendump(str(inst_confirm_ppm)) and inst_confirm_ppm.is_file()) if inst_ready_ok else False
            inst_confirm_diff = 0.0
            inst_confirm_red = -1
            inst_cancel_back_diff = 1.0
            if inst_confirm_shot:
                ppm_to_png(inst_confirm_ppm, inst_confirm_png)
                inst_confirm_diff = ppm_diff_ratio(inst_init_ppm, inst_confirm_ppm)
                inst_confirm_red = color_pixels(inst_confirm_ppm, 630, 492, 850, 528, "red")
            inst_confirm_ok = (
                inst_confirm_shot and inst_confirm_png.is_file() and inst_confirm_png.stat().st_size > 8000
                and inst_confirm_diff >= 0.05 and inst_confirm_red > 300
                and "XYLDARA_INSTALLER_START" not in inst_log_ready
            )
            # Cancel closes the dialog without installing.
            inst_cancel_ppm = artifacts / "xyldara-installer-cancelled.ppm"
            inst_cancel_png = artifacts / "xyldara-installer-cancelled.png"
            inst_cancel_log = inst_log_ready
            if inst_confirm_ok:
                qmp_mouse(520, 510)
                time.sleep(0.9)
                if qmp_screendump(str(inst_cancel_ppm)) and inst_cancel_ppm.is_file():
                    ppm_to_png(inst_cancel_ppm, inst_cancel_png)
                    inst_cancel_back_diff = ppm_diff_ratio(inst_init_ppm, inst_cancel_ppm)
                inst_cancel_log = inst_gui_log()
            inst_cancel_ok = (
                inst_confirm_ok and inst_cancel_ppm.is_file() and inst_cancel_back_diff < 0.02
                and "XYLDARA_INSTALLER_START" not in inst_cancel_log
            )
            # Install again -> type the account in the dialog -> Erase and
            # install creates the user and runs the 13 install steps.
            cred_user = "alice"
            cred_pass = "alicepass9"
            inst_cred_ppm = artifacts / "xyldara-installer-account.ppm"
            inst_cred_png = artifacts / "xyldara-installer-account.png"
            inst_cred_shot = False
            inst_cred_changed = -1
            if inst_cancel_ok:
                qmp_mouse(612, 564)
                time.sleep(0.9)
                qmp_mouse(513, 343)
                time.sleep(0.3)
                qmp_type(cred_user)
                qmp_mouse(744, 343)
                time.sleep(0.3)
                qmp_type(cred_pass)
                qmp_mouse(513, 399)
                time.sleep(0.3)
                qmp_type(cred_pass)
                time.sleep(0.4)
                inst_cred_shot = qmp_screendump(str(inst_cred_ppm)) and inst_cred_ppm.is_file()
                if inst_cred_shot:
                    ppm_to_png(inst_cred_ppm, inst_cred_png)
                    inst_cred_changed = changed_pixels(inst_confirm_ppm, inst_cred_ppm, 270, 328, 730, 415)
                qmp_mouse(740, 510)
            inst_run_re = re.compile(
                r'^XYLDARA_INSTALLER_RUN ok=1 disk=/dev/vda steps=13/13 duration_s=[\d.]+ '
                r'root_uuid=[0-9a-f-]{36} esp_uuid=(?:[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}|[0-9a-f-]{36}) '
                r'user=alice\r?$', re.M)
            inst_log_run = (inst_gui_wait(lambda t: inst_run_re.search(t) is not None, 480.0)
                            if inst_cancel_ok else "")
            time.sleep(1.2)
            inst_run_ppm = artifacts / "xyldara-installer-done.ppm"
            inst_run_png = artifacts / "xyldara-installer-done.png"
            inst_run_shot = (qmp_screendump(str(inst_run_ppm)) and inst_run_ppm.is_file()) if inst_cancel_ok else False
            inst_run_green = -1
            inst_run_steps_changed = -1
            inst_run_footer_changed = -1
            if inst_run_shot:
                ppm_to_png(inst_run_ppm, inst_run_png)
                inst_run_green = color_pixels(inst_run_ppm, 164, 626, 900, 666, "green")
                inst_run_steps_changed = changed_pixels(inst_init_ppm, inst_run_ppm, 516, 386, 1106, 520)
                inst_run_footer_changed = changed_pixels(inst_init_ppm, inst_run_ppm, 164, 626, 900, 666)
            inst_report_region = strip_ansi(run_cmd(
                "echo; cat /run/xyldara/installer-report.json 2>/dev/null; echo; echo INST_REPORT_END",
                "INST_REPORT_END", timeout=15.0)) if inst_cancel_ok else ""
            inst_report = extract_json(inst_report_region)
            inst_report_ok = False
            inst_step_names = ["validate", "wipe", "partition", "mkfs_esp", "mkfs_root", "mount",
                               "copy_rootfs", "configure", "user", "initramfs", "bootloader", "manifest", "unmount"]
            if isinstance(inst_report, dict):
                rsteps = inst_report.get("steps") if isinstance(inst_report.get("steps"), list) else []
                rman = inst_report.get("manifest") if isinstance(inst_report.get("manifest"), dict) else {}
                rtool = inst_report.get("tool") if isinstance(inst_report.get("tool"), dict) else {}
                inst_report_ok = (
                    inst_report.get("ok") is True
                    and inst_report.get("mode") == "window"
                    and inst_report.get("disk") == "/dev/vda"
                    and inst_report.get("bootloader") == "systemd-boot"
                    and inst_report.get("hostname") == "xyldara"
                    and inst_report.get("kernel") == inst_kver
                    and inst_report.get("user") == "alice"
                    and inst_report.get("preview_credentials") is False
                    and inst_report.get("steps_ok") == 13
                    and inst_report.get("steps_total") == 13
                    and len(rsteps) == 13
                    and [s.get("name") for s in rsteps if isinstance(s, dict)] == inst_step_names
                    and all(isinstance(s, dict) and s.get("ok") is True for s in rsteps)
                    and re.fullmatch(r"[0-9a-f-]{36}", str(inst_report.get("root_uuid", ""))) is not None
                    and re.fullmatch(r"(?:[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}|[0-9a-f-]{36})", str(inst_report.get("esp_uuid", ""))) is not None
                    and rtool.get("name") == "Xyldara Installer"
                    and rman.get("installer_version") == "0.1.0"
                    and rman.get("hostname") == "xyldara"
                    and rman.get("disk") == "/dev/vda"
                    and rman.get("root_uuid") == inst_report.get("root_uuid")
                    and rman.get("esp_uuid") == inst_report.get("esp_uuid")
                    and rman.get("root_filesystem") == "ext4"
                    and rman.get("esp_filesystem") == "vfat"
                    and rman.get("bootloader") == "systemd-boot"
                    and rman.get("user") == "alice"
                    and rman.get("user_uid") == 1000
                    and rman.get("user_admin_group") == "wheel"
                    and rman.get("root_locked") is True
                    and rman.get("preview_credentials") is False
                )
            if isinstance(inst_report, dict):
                (artifacts / "xyldara-installer-report.json").write_text(
                    json.dumps(inst_report, indent=2) + "\n", encoding="utf-8")
            inst_disk_region = strip_ansi(run_cmd(
                "echo; mkdir -p /mnt/instcheck /mnt/instcheck/efi; "
                "mount -o ro /dev/vda2 /mnt/instcheck && echo root_ro_mount=ok; "
                "mount -o ro /dev/vda1 /mnt/instcheck/efi && echo esp_ro_mount=ok; "
                "echo disk_hostname=$(cat /mnt/instcheck/etc/hostname); "
                "echo disk_fstab_root=$(grep -c '^UUID=.* / *ext4 ' /mnt/instcheck/etc/fstab); "
                "echo disk_fstab_efi=$(grep -c '^UUID=.* /efi *vfat ' /mnt/instcheck/etc/fstab); "
                "echo disk_archiso_conf=$(test -f /mnt/instcheck/etc/mkinitcpio.conf.d/archiso.conf && echo yes || echo no); "
                "echo disk_machine_id_chars=$(tr -d '\\n' < /mnt/instcheck/etc/machine-id | wc -c); "
                "echo disk_initramfs=$(test -s /mnt/instcheck/boot/initramfs-linux.img && echo present || echo missing); "
                "echo disk_entry_root=$(grep -c 'root=UUID=' /mnt/instcheck/efi/loader/entries/xyldara.conf); "
                "echo disk_loader_default=$(grep -c '^default xyldara.conf' /mnt/instcheck/efi/loader/loader.conf); "
                "echo esp_boot=$(test -f /mnt/instcheck/efi/EFI/BOOT/BOOTX64.EFI && echo yes || echo no); "
                "echo esp_systemd_boot=$(test -f /mnt/instcheck/efi/EFI/systemd/systemd-bootx64.efi && echo yes || echo no); "
                "echo esp_kernel=$(test -s /mnt/instcheck/efi/xyldara/vmlinuz-linux && echo yes || echo no); "
                "echo esp_initramfs=$(test -s /mnt/instcheck/efi/xyldara/initramfs-linux.img && echo yes || echo no); "
                "echo disk_manifest=$(test -s /mnt/instcheck/etc/xyldara/install.json && echo present || echo missing); "
                "echo disk_user=$(grep -c '^alice:' /mnt/instcheck/etc/passwd); "
                "echo disk_preview_user=$(grep -c '^xyldara:' /mnt/instcheck/etc/passwd); "
                "echo disk_preview_home=$(test -e /mnt/instcheck/home/xyldara && echo yes || echo no); "
                "echo disk_root_locked=$(grep -c '^root:!' /mnt/instcheck/etc/shadow); "
                "echo disk_user_hash=$(grep -c '^alice:\\$' /mnt/instcheck/etc/shadow); "
                "echo disk_supp_groups=$(grep -E '^(wheel|seat|audio|video|input|render):' /mnt/instcheck/etc/group | grep -c alice); "
                "echo disk_sudoers=$(grep -c '^%wheel ALL=(ALL:ALL) ALL' /mnt/instcheck/etc/sudoers.d/10-xyldara-wheel); "
                "echo disk_home=$(stat -c '%u %a' /mnt/instcheck/home/alice); "
                "echo disk_manifest_user=$(grep -c '\"user\": \"alice\"' /mnt/instcheck/etc/xyldara/install.json); "
                "echo disk_manifest_preview=$(grep -c '\"preview_credentials\": false' /mnt/instcheck/etc/xyldara/install.json); "
                "echo disk_manifest_rootlock=$(grep -c '\"root_locked\": true' /mnt/instcheck/etc/xyldara/install.json); "
                "echo disk_parts=$(ls /sys/class/block | grep -c '^vda[0-9]'); "
                "umount /mnt/instcheck/efi; umount /mnt/instcheck; rmdir /mnt/instcheck/efi /mnt/instcheck 2>/dev/null; "
                "echo INST_DISK_END", "INST_DISK_END", timeout=40.0)) if inst_cancel_ok else ""
            inst_disk_ok = (
                has_output_line(inst_disk_region, "root_ro_mount=ok")
                and has_output_line(inst_disk_region, "esp_ro_mount=ok")
                and has_output_line(inst_disk_region, "disk_hostname=xyldara")
                and has_output_line(inst_disk_region, "disk_fstab_root=1")
                and has_output_line(inst_disk_region, "disk_fstab_efi=1")
                and has_output_line(inst_disk_region, "disk_archiso_conf=no")
                and has_output_line(inst_disk_region, "disk_machine_id_chars=32")
                and has_output_line(inst_disk_region, "disk_initramfs=present")
                and has_output_line(inst_disk_region, "disk_entry_root=1")
                and has_output_line(inst_disk_region, "disk_loader_default=1")
                and has_output_line(inst_disk_region, "esp_boot=yes")
                and has_output_line(inst_disk_region, "esp_systemd_boot=yes")
                and has_output_line(inst_disk_region, "esp_kernel=yes")
                and has_output_line(inst_disk_region, "esp_initramfs=yes")
                and has_output_line(inst_disk_region, "disk_manifest=present")
                and has_output_line(inst_disk_region, "disk_user=1")
                and has_output_line(inst_disk_region, "disk_preview_user=0")
                and has_output_line(inst_disk_region, "disk_preview_home=no")
                and has_output_line(inst_disk_region, "disk_root_locked=1")
                and has_output_line(inst_disk_region, "disk_user_hash=1")
                and has_output_line(inst_disk_region, "disk_supp_groups=6")
                and has_output_line(inst_disk_region, "disk_sudoers=1")
                and has_output_line(inst_disk_region, "disk_home=1000 700")
                and has_output_line(inst_disk_region, "disk_manifest_user=1")
                and has_output_line(inst_disk_region, "disk_manifest_preview=1")
                and has_output_line(inst_disk_region, "disk_manifest_rootlock=1")
                and has_output_line(inst_disk_region, "disk_parts=2")
            )
            installer_boot_ready = inst_ready_ok and inst_report_ok and inst_disk_ok
            inst_cred_ok = (
                inst_cred_shot and inst_cred_png.is_file() and inst_cred_png.stat().st_size > 8000
                and inst_cred_changed > 40
            )
            inst_run_ok = (
                inst_run_re.search(inst_log_run) is not None
                and inst_run_shot and inst_run_png.is_file() and inst_run_png.stat().st_size > 8000
                and inst_run_green > 20 and inst_run_steps_changed > 200 and inst_run_footer_changed > 100
            )
            inst_closed = False
            inst_back_diff = 1.0
            inst_back_ppm = artifacts / "xyldara-installer-desktop-back.ppm"
            inst_back_png = artifacts / "xyldara-installer-desktop-back.png"
            if inst_proc:
                qmp_key("alt", "f4")
                inst_closed = wait_gone("xyldara-installer", 12.0)
                if not inst_closed:
                    run_cmd("echo; pkill -f '^([^ ]*/)?xyldara-installer( |$)'; sleep 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                time.sleep(1.2)
                if qmp_screendump(str(inst_back_ppm)) and inst_back_ppm.is_file():
                    ppm_to_png(inst_back_ppm, inst_back_png)
                    inst_back_diff = ppm_diff_ratio(ppm, inst_back_ppm)
            run_cmd("echo; rm -f /tmp/xyldara-installer-gui.log; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
            inst_gui_ok = (
                inst_ready_ok and inst_confirm_ok and inst_cancel_ok and inst_cred_ok and inst_run_ok
                and inst_report_ok and inst_disk_ok and inst_closed and inst_back_diff < 0.02
            )
            inst_gui_detail = (
                f"Xyldara Installer window (frame {inst_frame}, Qt Quick): ready (target /dev/vda 8.0 GiB READY, "
                f"13 steps pending, green status {inst_init_green}, diff {inst_init_diff:.1%} vs desktop); "
                f"Install XYLDARA OS -> confirmation dialog with user name and password fields (red Erase and "
                f"install button pixels {inst_confirm_red}, diff {inst_confirm_diff:.1%}, no START marker); "
                f"Cancel returned to the plan (diff {inst_cancel_back_diff:.1%}, no START marker); "
                f"typed user {cred_user!r} and password (field pixels changed {inst_cred_changed}); "
                f"Erase and install ran 13/13 steps in "
                f"{inst_report.get('duration_ms', 0) / 1000.0:.1f} s (footer green {inst_run_green}, step pixels "
                f"changed {inst_run_steps_changed}, footer pixels changed {inst_run_footer_changed}); "
                f"install.json root UUID {inst_report.get('root_uuid')}, ESP UUID {inst_report.get('esp_uuid')}, "
                f"user {inst_report.get('user')!r}, preview_credentials={inst_report.get('preview_credentials')}; "
                f"on-disk check: /dev/vda2 ext4 hostname xyldara, user alice with password hash and six groups, "
                f"home 1000/700, root locked, preview account and home gone, wheel sudoers, fstab UUID root+ESP, "
                f"archiso hook config removed, new machine-id, initramfs + systemd-boot + kernel on the ESP, "
                f"manifest present; Alt+F4 closed the window and returned to the desktop (diff {inst_back_diff:.1%})"
                if inst_gui_ok else
                f"Xyldara Installer window mismatch: proc={inst_proc} ready={inst_ready_ok} "
                f"(marker={inst_ready_re.search(inst_log_ready) is not None}, shot={inst_init_shot}, frame={inst_frame}, "
                f"green={inst_init_green}, diff={inst_init_diff:.1%}) confirm={inst_confirm_ok} "
                f"(diff={inst_confirm_diff:.1%}, red={inst_confirm_red}) cancel={inst_cancel_ok} "
                f"(back_diff={inst_cancel_back_diff:.1%}) cred={inst_cred_ok} (shot={inst_cred_shot}, "
                f"changed={inst_cred_changed}) run={inst_run_ok} "
                f"(marker={inst_run_re.search(inst_log_run) is not None}, green={inst_run_green}, "
                f"steps_changed={inst_run_steps_changed}, footer_changed={inst_run_footer_changed}) "
                f"report={inst_report_ok} disk={inst_disk_ok} closed={inst_closed} back_diff={inst_back_diff:.1%}"
            )
            check(names[95], inst_gui_ok, inst_gui_detail)

            # Start launcher search box: F10 opens the launcher with the search
            # field focused (screen box 342..937, 628..659). Typing "fil"
            # replaces the two rows with the single matching Files row in the
            # first row slot (row 1 box 342..937, 464..535 stays bright; row 2
            # box 342..937, 546..617 becomes empty); Enter opens Xyldara Files.
            search_ppm = artifacts / "xyldara-start-panel-search.ppm"
            search_png = artifacts / "xyldara-start-panel-search.png"
            search_files_ppm = artifacts / "xyldara-files-from-search.ppm"
            search_files_png = artifacts / "xyldara-files-from-search.png"
            search_closed_ppm = artifacts / "xyldara-desktop-after-search.ppm"
            SEARCH_ROW1_BOX = (342, 464, 937, 535)
            SEARCH_ROW2_BOX = (342, 546, 937, 617)
            search_ok = False
            search_detail = "Alt+F4 close check not passed"
            if close_ok:
                qmp_key("f10")
                time.sleep(1.5)
                qmp_type("fil")
                time.sleep(0.8)
                s_shot = qmp_screendump(str(search_ppm)) and search_ppm.is_file()
                s_diff = 0.0
                row1_plain = row1_filt = row2_plain = row2_filt = -1
                if s_shot and panel_ppm.is_file():
                    ppm_to_png(search_ppm, search_png)
                    s_diff = ppm_diff_ratio(panel_ppm, search_ppm)
                    row1_plain = bright_pixels(panel_ppm, *SEARCH_ROW1_BOX)
                    row2_plain = bright_pixels(panel_ppm, *SEARCH_ROW2_BOX)
                    row1_filt = bright_pixels(search_ppm, *SEARCH_ROW1_BOX)
                    row2_filt = bright_pixels(search_ppm, *SEARCH_ROW2_BOX)
                qmp_key("ret")
                files_search_open = wait_proc("xyldara-files", 8.0) if s_shot else False
                sf_shot = False
                sf_diff = 0.0
                search_closed = False
                back_s = 1.0
                if files_search_open:
                    time.sleep(1.8)
                    sf_shot = qmp_screendump(str(search_files_ppm)) and search_files_ppm.is_file()
                    if sf_shot:
                        ppm_to_png(search_files_ppm, search_files_png)
                        sf_diff = ppm_diff_ratio(ppm, search_files_ppm)
                        qmp_key("alt", "f4")
                        search_closed = wait_gone("xyldara-files", 10.0)
                        if search_closed:
                            time.sleep(1.2)
                            if qmp_screendump(str(search_closed_ppm)) and search_closed_ppm.is_file():
                                back_s = ppm_diff_ratio(ppm, search_closed_ppm)
                search_ok = (
                    s_shot and s_diff >= 0.001
                    and row1_plain >= 300 and row1_filt >= 300
                    and row2_plain >= 60 and row2_filt <= 6
                    and files_search_open and sf_shot and sf_diff >= 0.05
                    and search_closed and back_s < 0.02
                    and search_png.stat().st_size > 8000 and search_files_png.stat().st_size > 8000
                )
                search_detail = (
                    f"F10 + typed 'fil' -> launcher row 1 bright pixels {row1_plain} -> {row1_filt} "
                    f"(Files row in the first slot), row 2 {row2_plain} -> {row2_filt} (filtered "
                    f"launcher diff {s_diff:.1%} vs the full launcher); Enter opened Xyldara Files "
                    f"(diff {sf_diff:.1%} vs desktop) and Alt+F4 returned to the desktop "
                    f"(diff {back_s:.1%})")
            check(names[26], search_ok, search_detail if search_ok else f"Start launcher search failed ({search_detail})")

            # Super+E launches Xyldara Files.
            files_ppm = artifacts / "xyldara-files.ppm"
            files_png = artifacts / "xyldara-files.png"
            files_open = False
            files_detail = "desktop not restored"
            if close_ok:
                qmp_key("meta_l", "e")
                files_open = wait_proc("xyldara-files", 10.0)
                if files_open:
                    time.sleep(1.8)
                    shot = qmp_screendump(str(files_ppm)) and files_ppm.is_file()
                    if shot:
                        try:
                            diff = ppm_diff_ratio(ppm, files_ppm)
                            ppm_to_png(files_ppm, files_png)
                            files_ok = diff >= 0.05 and files_png.stat().st_size > 8000
                            files_detail = f"window rendered, screen diff {diff:.1%} vs desktop"
                            files_open = files_ok
                        except Exception as exc:  # noqa: BLE001
                            files_open = False
                            files_detail = f"screendump error: {exc}"
                if not files_open and files_detail == "desktop not restored":
                    files_detail = "xyldara-files did not start"
                # Close the Files window to leave a clean desktop before locking.
                if files_open:
                    qmp_key("alt", "f4")
                    wait_gone("xyldara-files", 8.0)
                    time.sleep(1.0)
            check(names[27], files_open,
                  files_detail if files_open else f"Xyldara Files did not open ({files_detail})")

            # Super+L locks the session (ext-session-lock lock screen).
            lock_ppm = artifacts / "xyldara-lockscreen.ppm"
            lock_png = artifacts / "xyldara-lockscreen.png"
            lock_ok = False
            lock_detail = "Files window not closed"
            lock_fail_base = journal_count("XYLDARA_LOCK_FAILED") if files_open else 0
            lock_unlock_base = journal_count("XYLDARA_LOCK_UNLOCKED") if files_open else 0
            if files_open:
                qmp_key("meta_l", "l")
                locked = wait_journal_count("XYLDARA_LOCK_ACTIVE version=0.7.0", 1, 12.0)
                lock_running = wait_proc("xyldara-lockscreen", 6.0) if locked else False
                time.sleep(1.0)
                if locked and lock_running and qmp_screendump(str(lock_ppm)) and lock_ppm.is_file():
                    try:
                        lock_stats = ppm_stats(lock_ppm)
                        lock_diff = ppm_diff_ratio(ppm, lock_ppm)
                        ppm_to_png(lock_ppm, lock_png)
                        shell_hidden = proc_running("xyldara-shell")
                        lock_ok = (
                            lock_diff >= 0.20
                            and lock_stats["lit_ratio"] >= 0.08
                            and lock_stats["accent_ratio"] >= 0.0004
                            and lock_stats["bright_ratio"] >= 0.003
                            and lock_png.stat().st_size > 8000
                            and shell_hidden
                        )
                        lock_detail = (
                            f"lock screen active, screen diff {lock_diff:.1%} vs desktop, "
                            f"lit={lock_stats['lit_ratio']:.2%}, accent={lock_stats['accent_ratio']:.2%}"
                        )
                    except Exception as exc:  # noqa: BLE001
                        lock_detail = f"screendump error: {exc}"
                elif not locked:
                    lock_detail = "lock screen did not start on Super+L"
            check(names[28], lock_ok,
                  lock_detail if lock_ok else f"Lock screen failed ({lock_detail})")

            # Lock screen: typing is ignored until the field is clicked, a
            # wrong password stays locked, the correct one unlocks. Keybinds
            # stay blocked.
            lock_auth_ok = False
            lock_auth_detail = "lock screen not active"
            if lock_ok:
                qmp_key("f10")  # labwc keybinds must not reach the hidden shell
                time.sleep(0.4)
                qmp_mouse(200, 620)  # click outside the password field
                time.sleep(0.6)
                lunf_ppm = artifacts / "xyldara-lockscreen-unfocused.ppm"
                lunf_png = artifacts / "xyldara-lockscreen-unfocused.png"
                lunf_ok, lunf_diff = grab(lunf_ppm, lunf_png, lock_ppm, 0.0005)
                qmp_type("wrong")  # must be ignored while the field is unfocused
                qmp_key("ret")
                time.sleep(1.2)
                lock_ignored = (
                    journal_count("XYLDARA_LOCK_FAILED") == lock_fail_base
                    and proc_running("xyldara-lockscreen")
                )
                qmp_mouse(640, 431)  # click the password field to focus it
                time.sleep(0.5)
                qmp_type("wrong")
                qmp_key("ret")
                lock_failed = wait_journal_count("XYLDARA_LOCK_FAILED", lock_fail_base + 1, 12.0)
                time.sleep(0.5)
                still_locked = proc_running("xyldara-lockscreen")
                err_ppm = artifacts / "xyldara-lockscreen-error.ppm"
                err_png = artifacts / "xyldara-lockscreen-error.png"
                err_ok = False
                err_diff = 0.0
                if lock_failed and still_locked:
                    err_ok, err_diff = grab(err_ppm, err_png, lock_ppm, 0.0005)
                qmp_mouse(640, 431)  # click the password field before typing
                time.sleep(0.4)
                qmp_type("xyldara")
                qmp_key("ret")
                unlocked = wait_journal_count("XYLDARA_LOCK_UNLOCKED", lock_unlock_base + 1, 12.0)
                gone = wait_gone("xyldara-lockscreen", 8.0) if unlocked else False
                restored_ppm = artifacts / "xyldara-desktop-unlocked.ppm"
                restored_png = artifacts / "xyldara-desktop-unlocked.png"
                back_diff = 1.0
                if unlocked and gone:
                    time.sleep(1.2)
                    if qmp_screendump(str(restored_ppm)) and restored_ppm.is_file():
                        ppm_to_png(restored_ppm, restored_png)
                        back_diff = ppm_diff_ratio(ppm, restored_ppm)
                lock_auth_ok = (
                    lunf_ok and lock_ignored and lock_failed and still_locked and err_ok
                    and unlocked and gone and back_diff < 0.02
                )
                lock_auth_detail = (
                    f"click outside unfocused (diff {lunf_diff:.2%}), typing ignored={lock_ignored}; "
                    f"click on field + wrong password rejected by PAM (error diff {err_diff:.2%}), "
                    f"still locked={still_locked}; click on field + correct password unlocked, "
                    f"desktop restored (diff {back_diff:.1%})"
                )
            check(names[29], lock_auth_ok,
                  lock_auth_detail if lock_auth_ok else f"Lock screen authentication failed ({lock_auth_detail})")

            # Power panel via mouse: click the dock Power button, then Lock.
            power_ppm = artifacts / "xyldara-power-panel.ppm"
            power_png = artifacts / "xyldara-power-panel.png"
            power_ok = False
            power_detail = "desktop not restored after Super+L unlock"
            power_lock_ok = False
            power_lock_detail = "Power panel did not open by mouse click"
            if lock_auth_ok:
                lock_active_base = journal_count("XYLDARA_LOCK_ACTIVE version=0.7.0")
                lock_unlock_base2 = journal_count("XYLDARA_LOCK_UNLOCKED")
                qmp_mouse(814, 749)  # Power button in the dock
                time.sleep(0.8)
                power_ok, power_diff = grab(power_ppm, power_png, ppm, 0.02)
                power_detail = (
                    f"Power panel open (screen diff {power_diff:.1%} vs desktop)"
                    if power_ok else f"Power panel did not open (diff {power_diff:.1%} vs desktop)"
                )
                if power_ok:
                    qmp_mouse(724, 627)  # Lock button in the Power panel
                    locked2 = wait_journal_count("XYLDARA_LOCK_ACTIVE version=0.7.0", lock_active_base + 1, 12.0)
                    lock_running2 = wait_proc("xyldara-lockscreen", 6.0) if locked2 else False
                    time.sleep(1.0)
                    relock_ppm = artifacts / "xyldara-lockscreen-power.ppm"
                    relock_png = artifacts / "xyldara-lockscreen-power.png"
                    relock_ok = False
                    relock_diff = 0.0
                    if locked2 and lock_running2 and qmp_screendump(str(relock_ppm)) and relock_ppm.is_file():
                        ppm_to_png(relock_ppm, relock_png)
                        relock_diff = ppm_diff_ratio(ppm, relock_ppm)
                        relock_stats = ppm_stats(relock_ppm)
                        relock_ok = (
                            relock_diff >= 0.20 and relock_stats["lit_ratio"] >= 0.08
                            and relock_png.stat().st_size > 8000
                        )
                    if relock_ok:
                        qmp_mouse(640, 431)  # click the password field before typing
                        time.sleep(0.4)
                        qmp_type("xyldara")
                        qmp_key("ret")
                        unlocked2 = wait_journal_count("XYLDARA_LOCK_UNLOCKED", lock_unlock_base2 + 1, 12.0)
                        gone2 = wait_gone("xyldara-lockscreen", 8.0) if unlocked2 else False
                        restored2_ppm = artifacts / "xyldara-desktop-power-unlocked.ppm"
                        restored2_png = artifacts / "xyldara-desktop-power-unlocked.png"
                        back2_diff = 1.0
                        if unlocked2 and gone2:
                            time.sleep(1.2)
                            if qmp_screendump(str(restored2_ppm)) and restored2_ppm.is_file():
                                ppm_to_png(restored2_ppm, restored2_png)
                                back2_diff = ppm_diff_ratio(ppm, restored2_ppm)
                        power_lock_ok = unlocked2 and gone2 and back2_diff < 0.02
                        power_lock_detail = (
                            f"Lock click -> lock screen active (diff {relock_diff:.1%} vs desktop); "
                            f"password unlock -> desktop restored (diff {back2_diff:.1%})"
                        )
                    else:
                        power_lock_detail = (
                            f"Lock click did not show the lock screen (active={locked2}, running={lock_running2})"
                        )
            check(names[30], power_ok and power_lock_ok,
                  f"{power_detail}; {power_lock_detail}" if (power_ok and power_lock_ok)
                  else f"Power panel Lock failed ({power_detail}; {power_lock_detail})")

            # Dock Start button + Start launcher row click open Xyldara Control.
            # Coordinates on the 1280x800 screen: dock Start (472, 749),
            # Settings row in the launcher (640, 502).
            row_panel_ppm = artifacts / "xyldara-start-panel-mouse.ppm"
            row_panel_png = artifacts / "xyldara-start-panel-mouse.png"
            row_settings_ppm = artifacts / "xyldara-control-row-click.ppm"
            row_settings_png = artifacts / "xyldara-control-row-click.png"
            start_row_ok = False
            start_row_detail = "Power panel Lock check not passed"
            if power_ok and power_lock_ok:
                qmp_mouse(472, 749)  # Start button in the dock
                time.sleep(1.0)
                panel_open, panel_diff = grab(row_panel_ppm, row_panel_png, ppm, 0.05)
                start_row_detail = f"dock Start click did not open the launcher (diff {panel_diff:.1%} vs desktop)"
                if panel_open:
                    qmp_mouse(640, 502)  # Settings row in the Start launcher
                    opened = wait_proc("xyldara-control", 8.0)
                    start_row_detail = "Settings row click did not start xyldara-control"
                    if opened:
                        time.sleep(1.8)
                        win_ok, win_diff = grab(row_settings_ppm, row_settings_png, ppm, 0.20)
                        start_row_ok = win_ok
                        start_row_detail = (
                            f"Start click opened the launcher (diff {panel_diff:.1%} vs desktop); "
                            f"Settings row click opened Xyldara Control (diff {win_diff:.1%} vs desktop)"
                        )
                        if win_ok:
                            qmp_key("alt", "f4")
                            wait_gone("xyldara-control", 10.0)
                            time.sleep(1.0)
            check(names[31], start_row_ok,
                  start_row_detail if start_row_ok else f"Dock Start / launcher row failed ({start_row_detail})")

            # Dock Settings button opens Xyldara Control.
            dock_settings_ppm = artifacts / "xyldara-control-dock-click.ppm"
            dock_settings_png = artifacts / "xyldara-control-dock-click.png"
            dock_settings_ok = False
            dock_settings_detail = "Start launcher row check not passed"
            if start_row_ok:
                qmp_mouse(595, 749)  # Settings button in the dock
                opened = wait_proc("xyldara-control", 8.0)
                dock_settings_detail = "dock Settings click did not start xyldara-control"
                if opened:
                    time.sleep(1.8)
                    win_ok, win_diff = grab(dock_settings_ppm, dock_settings_png, ppm, 0.20)
                    dock_settings_ok = win_ok
                    dock_settings_detail = f"dock Settings click opened Xyldara Control (diff {win_diff:.1%} vs desktop)"
            check(names[32], dock_settings_ok,
                  dock_settings_detail if dock_settings_ok else f"Dock Settings button failed ({dock_settings_detail})")

            # Titlebar buttons (labwc server-side decoration, Xyldara theme):
            # maximize, restore, minimize, and restore from the labwc window
            # switcher (Alt+Tab), because the desktop has no taskbar. The
            # focused window has a red 1 px border; button centers are x1-75
            # (iconify), x1-45 (maximize), x1-15 (close) at y0+13 of the
            # measured window frame.
            tb_base = window_frame(dock_settings_ppm) if dock_settings_ok else None
            titlebar_buttons_ok = False
            titlebar_buttons_detail = "Settings window not open"
            tb_frame: tuple[int, int, int, int] | None = tb_base
            if dock_settings_ok and tb_base is not None:
                bx, by = titlebar_button(tb_base, "iconify")
                mx, my = titlebar_button(tb_base, "max")
                # Maximize. A maximized labwc window has no red border, so the
                # check uses the screen diff and the three titlebar glyphs at
                # the top-right of the usable area (below the top bar, above
                # the dock).
                qmp_mouse(mx, my)
                time.sleep(1.0)
                max_ppm = artifacts / "xyldara-control-maximized.ppm"
                max_png = artifacts / "xyldara-control-maximized.png"
                max_ok = False
                max_diff = 0.0
                max_detail = "maximize screendump failed"
                if qmp_screendump(str(max_ppm)) and max_ppm.is_file():
                    ppm_to_png(max_ppm, max_png)
                    max_diff = ppm_diff_ratio(dock_settings_ppm, max_ppm)
                    max_glyphs = [
                        bright_pixels(max_ppm, gx - 8, 64 - 8, gx + 8, 64 + 8)
                        for gx in (1205, 1235, 1265)
                    ]
                    max_ok = (
                        max_diff >= 0.15
                        and all(n >= 3 for n in max_glyphs)
                        and max_png.stat().st_size > 8000
                    )
                    max_detail = (f"maximize -> screen diff {max_diff:.1%} vs the window, "
                                  f"titlebar button glyph pixels {max_glyphs}")
                # Restore: click the maximize button at its new top-right place.
                restore_ok = False
                restore_detail = "maximize failed"
                if max_ok:
                    qmp_mouse(1235, 64)
                    time.sleep(1.0)
                    rest_ppm = artifacts / "xyldara-control-restored.ppm"
                    if qmp_screendump(str(rest_ppm)) and rest_ppm.is_file():
                        rest_diff = ppm_diff_ratio(dock_settings_ppm, rest_ppm)
                        rest_frame = window_frame(rest_ppm)
                        restore_ok = (
                            rest_frame is not None
                            and all(abs(a - b) <= 3 for a, b in zip(rest_frame, tb_base))
                            and rest_diff < 0.02
                        )
                        restore_detail = (f"maximize click again -> frame {rest_frame} "
                                          f"(diff {rest_diff:.2%} vs the window)")
                        if rest_frame is not None:
                            tb_frame = rest_frame
                    else:
                        restore_detail = "restore screendump failed"
                # Minimize (iconify) hides the window; Alt+Tab brings it back.
                min_ok = False
                min_detail = "restore failed"
                if restore_ok:
                    qmp_mouse(bx, by)
                    time.sleep(1.0)
                    min_ppm = artifacts / "xyldara-control-minimized.ppm"
                    min_png = artifacts / "xyldara-control-minimized.png"
                    if qmp_screendump(str(min_ppm)) and min_ppm.is_file():
                        ppm_to_png(min_ppm, min_png)
                        min_diff = ppm_diff_ratio(ppm, min_ppm)
                        still_running = proc_running("xyldara-control")
                        qmp_key("alt", "tab")
                        time.sleep(1.5)
                        minback_ppm = artifacts / "xyldara-control-restored-from-minimize.ppm"
                        minback_frame = None
                        minback_diff = 1.0
                        if qmp_screendump(str(minback_ppm)) and minback_ppm.is_file():
                            minback_diff = ppm_diff_ratio(dock_settings_ppm, minback_ppm)
                            minback_frame = window_frame(minback_ppm)
                            if minback_frame is not None:
                                tb_frame = minback_frame
                        min_ok = (
                            min_diff < 0.02 and still_running
                            and minback_frame is not None
                            and all(abs(a - b) <= 3 for a, b in zip(minback_frame, tb_base))
                            and minback_diff < 0.02
                        )
                        min_detail = (
                            f"minimize -> hidden (diff {min_diff:.2%} vs desktop), running={still_running}; "
                            f"Alt+Tab -> frame {minback_frame} (diff {minback_diff:.2%})"
                        )
                    else:
                        min_detail = "minimize screendump failed"
                titlebar_buttons_ok = max_ok and restore_ok and min_ok
                titlebar_buttons_detail = f"{max_detail}; {restore_detail}; {min_detail}"
            check(names[33], titlebar_buttons_ok,
                  titlebar_buttons_detail if titlebar_buttons_ok
                  else f"Titlebar maximize/minimize buttons failed ({titlebar_buttons_detail})")

            # Window drag and resize with the mouse: drag the titlebar (the
            # labwc Title context covers the whole titlebar except buttons)
            # 60 px right and 15 px down, then drag the right edge (labwc adds
            # an 8 px invisible resize border outside the frame) 120 px left.
            # The move keeps the bottom edge 16 px above the dock, so the
            # window does not snap to the usable-area edge.
            move_resize_ok = False
            move_resize_detail = "Titlebar button check not passed"
            final_frame: tuple[int, int, int, int] | None = None
            if titlebar_buttons_ok and tb_frame is not None:
                x0, y0, x1, y1 = tb_frame
                qmp_drag((x0 + x1) // 2, y0 + 13, (x0 + x1) // 2 + 60, y0 + 13 + 15)
                time.sleep(0.8)
                moved_ppm = artifacts / "xyldara-control-moved.ppm"
                moved_png = artifacts / "xyldara-control-moved.png"
                moved_ok = False
                moved_frame = None
                moved_diff = 0.0
                moved_detail = "move screendump failed"
                if qmp_screendump(str(moved_ppm)) and moved_ppm.is_file():
                    ppm_to_png(moved_ppm, moved_png)
                    moved_frame = window_frame(moved_ppm)
                    if moved_frame is not None:
                        moved_diff = ppm_diff_ratio(dock_settings_ppm, moved_ppm)
                        expect = (x0 + 60, y0 + 15, x1 + 60, y1 + 15)
                        moved_ok = (
                            all(abs(a - b) <= 3 for a, b in zip(moved_frame, expect))
                            and moved_diff >= 0.08 and moved_png.stat().st_size > 8000
                        )
                        moved_detail = (f"titlebar drag (+60,+15) -> frame {moved_frame} "
                                        f"(diff {moved_diff:.1%} vs before)")
                    else:
                        moved_detail = "window frame not found after the titlebar drag"
                resize_ok = False
                resize_detail = "move failed"
                if moved_ok and moved_frame is not None:
                    fx0, fy0, fx1, fy1 = moved_frame
                    mid_y = (fy0 + fy1) // 2
                    qmp_drag(fx1 + 2, mid_y, fx1 + 2 - 120, mid_y)
                    time.sleep(0.8)
                    resized_ppm = artifacts / "xyldara-control-resized.ppm"
                    resized_png = artifacts / "xyldara-control-resized.png"
                    if qmp_screendump(str(resized_ppm)) and resized_ppm.is_file():
                        ppm_to_png(resized_ppm, resized_png)
                        resized_frame = window_frame(resized_ppm)
                        if resized_frame is not None:
                            resized_diff = ppm_diff_ratio(moved_ppm, resized_ppm)
                            # The 120 px strip the window gave up must show the
                            # desktop again: many pixels change vs the moved
                            # window and the strip matches the desktop shot.
                            vac_x0 = fx1 - 118
                            vac_x1 = fx1 - 2
                            vac_changed = changed_pixels(moved_ppm, resized_ppm, vac_x0, fy0 + 3, vac_x1, fy1 - 3)
                            vac_desktop = changed_pixels(resized_ppm, ppm, vac_x0, fy0 + 3, vac_x1, fy1 - 3)
                            resize_ok = (
                                abs(resized_frame[0] - fx0) <= 3
                                and abs(resized_frame[1] - fy0) <= 3
                                and abs(resized_frame[2] - (fx1 - 120)) <= 4
                                and abs(resized_frame[3] - fy1) <= 3
                                and vac_changed >= 5000 and 0 <= vac_desktop <= 200
                                and resized_png.stat().st_size > 8000
                            )
                            resize_detail = (f"right-edge drag (-120,0) -> frame {resized_frame} "
                                             f"(diff {resized_diff:.1%}; vacated strip {vac_changed} px "
                                             f"changed vs the moved window, {vac_desktop} px vs the desktop)")
                            final_frame = resized_frame
                        else:
                            resize_detail = "window frame not found after the resize drag"
                    else:
                        resize_detail = "resize screendump failed"
                move_resize_ok = moved_ok and resize_ok
                move_resize_detail = f"{moved_detail}; {resize_detail}"
                if not move_resize_ok and proc_running("xyldara-control"):
                    qmp_key("alt", "f4")  # leave a clean desktop for later checks
                    wait_gone("xyldara-control", 8.0)
                    time.sleep(1.0)
            check(names[34], move_resize_ok,
                  move_resize_detail if move_resize_ok else f"Window move/resize failed ({move_resize_detail})")

            # Titlebar Close button: a mouse click closes the Settings window.
            tb_close_ok = False
            tb_close_detail = "Window move/resize check not passed"
            if move_resize_ok and final_frame is not None:
                cx, cy = titlebar_button(final_frame, "close")
                qmp_mouse(cx, cy)
                gone = wait_gone("xyldara-control", 10.0)
                time.sleep(1.2)
                closed_ppm = artifacts / "xyldara-control-titlebar-close.ppm"
                closed_png = artifacts / "xyldara-control-titlebar-close.png"
                if gone and qmp_screendump(str(closed_ppm)) and closed_ppm.is_file():
                    ppm_to_png(closed_ppm, closed_png)
                    back_diff = ppm_diff_ratio(ppm, closed_ppm)
                    tb_close_ok = back_diff < 0.02 and closed_png.stat().st_size > 8000
                    tb_close_detail = (f"Close button click -> xyldara-control exited, "
                                       f"screen diff {back_diff:.1%} vs desktop")
                elif not gone:
                    tb_close_detail = "xyldara-control still running after the titlebar Close click"
                else:
                    tb_close_detail = "screendump failed after the titlebar Close click"
                if not gone:
                    qmp_key("alt", "f4")
                    wait_gone("xyldara-control", 8.0)
                    time.sleep(1.0)
            check(names[35], tb_close_ok,
                  tb_close_detail if tb_close_ok else f"Titlebar Close button failed ({tb_close_detail})")

            # labwc drag-to-edge snapping and corner resizing with the mouse.
            # The usable area between the 52 px top bar and the 102 px dock is
            # (0, 52)-(1279, 697). A titlebar drag that ends within 10 px of
            # the left or right edge snaps the window to that half of the
            # usable area; within cornerRange (50 px) of a usable-area corner
            # it snaps to that quarter instead, and at the top edge it
            # maximizes (topMaximize yes). Dragging the 8 px invisible border
            # at the bottom-right or top-left corner resizes width and height
            # together. Unsnapping keeps the grab offset from the old window
            # origin: dragging the snapped titlebar center to (458, 95) (or
            # (458, 85) from the quarter) puts the window back at its centered
            # place. The Settings window has minimumWidth 820 and
            # minimumHeight 460 (QML), so the corner drags shrink it by 80x40
            # and 40x20 to stay above that limit.
            snap_resize_ok = False
            snap_resize_detail = "Titlebar Close check not passed"
            if tb_close_ok:
                qmp_key("meta_l", "ret")  # Super+Return opens Xyldara Control
                opened = wait_proc("xyldara-control", 8.0)
                snap_resize_detail = "Super+Return did not start xyldara-control"
                if opened:
                    time.sleep(1.8)
                    sb_ppm = artifacts / "xyldara-control-snap-base.ppm"
                    sb_png = artifacts / "xyldara-control-snap-base.png"
                    sb_ok, sb_diff = grab(sb_ppm, sb_png, ppm, 0.20)
                    sb_frame = window_frame(sb_ppm) if sb_ok else None

                    def snap_shot(name: str, keep: bool = True) -> tuple[Path, tuple[int, int, int, int] | None, float]:
                        spp = artifacts / f"{name}.ppm"
                        spn = artifacts / f"{name}.png"
                        if not (qmp_screendump(str(spp)) and spp.is_file()):
                            return spp, None, 1.0
                        if keep:
                            ppm_to_png(spp, spn)
                        return spp, window_frame(spp), ppm_diff_ratio(ppm, spp)

                    def near_frame(frame, expect, tol: int = 3) -> bool:
                        return (frame is not None and len(frame) == 4
                                and all(abs(a - b) <= tol for a, b in zip(frame, expect)))

                    right_ok = unsnap_ok = left_ok = unsnap_left_ok = corner_ok = False
                    unsnap_quarter_ok = top_ok = restored_ok = br_ok = tl_ok = snap_closed = False
                    notes: list[str] = []
                    if sb_frame is None:
                        notes.append(f"reopen diff {sb_diff:.1%} vs desktop, no window frame")
                    else:
                        base_exp = sb_frame
                        right_half = (640, 52, 1279, 697)
                        left_half = (0, 52, 639, 697)
                        quarter = (0, 52, 639, 374)
                        cur: tuple[int, int, int, int] | None = sb_frame

                        # 1. Right-edge snap -> right half of the usable area.
                        qmp_drag((cur[0] + cur[2]) // 2, cur[1] + 13, 1276, 250)
                        time.sleep(0.8)
                        r_ppm, r_frame, r_diff = snap_shot("xyldara-control-snap-right")
                        right_ok = (near_frame(r_frame, right_half)
                                    and (artifacts / "xyldara-control-snap-right.png").stat().st_size > 8000)
                        notes.append(f"right edge -> frame {r_frame} (diff {r_diff:.1%} vs desktop)")
                        cur = None

                        # 2. Unsnap from the right half -> centered window again.
                        if right_ok:
                            qmp_drag(959, 65, 458, 95)
                            time.sleep(0.8)
                            u_ppm, u_frame, _ = snap_shot("xyldara-control-snap-unsnapped")
                            u_back = ppm_diff_ratio(sb_ppm, u_ppm)
                            unsnap_ok = near_frame(u_frame, base_exp) and u_back < 0.06
                            notes.append(f"unsnap -> frame {u_frame} (diff {u_back:.2%})")
                            if unsnap_ok:
                                cur = u_frame

                        # 3. Left-edge snap -> left half of the usable area.
                        if cur is not None:
                            qmp_drag((cur[0] + cur[2]) // 2, cur[1] + 13, 4, 250)
                            time.sleep(0.8)
                            l_ppm, l_frame, l_diff = snap_shot("xyldara-control-snap-left")
                            left_ok = (near_frame(l_frame, left_half)
                                       and (artifacts / "xyldara-control-snap-left.png").stat().st_size > 8000)
                            notes.append(f"left edge -> frame {l_frame} (diff {l_diff:.1%} vs desktop)")
                            cur = None

                        # 4. Unsnap from the left half.
                        if left_ok:
                            qmp_drag(319, 65, 458, 95)
                            time.sleep(0.8)
                            _, ul_frame, _ = snap_shot("xyldara-control-snap-verify", keep=False)
                            unsnap_left_ok = near_frame(ul_frame, base_exp)
                            notes.append(f"unsnap left -> frame {ul_frame}")
                            if unsnap_left_ok:
                                cur = ul_frame

                        # 5. Top-left corner snap -> top-left quarter.
                        if cur is not None:
                            qmp_drag((cur[0] + cur[2]) // 2, cur[1] + 13, 4, 56)
                            time.sleep(0.8)
                            c_ppm, c_frame, c_diff = snap_shot("xyldara-control-snap-corner")
                            corner_ok = (near_frame(c_frame, quarter)
                                         and (artifacts / "xyldara-control-snap-corner.png").stat().st_size > 8000)
                            notes.append(f"top-left corner -> frame {c_frame} (diff {c_diff:.1%} vs desktop)")
                            cur = None

                        # 6. Unsnap from the quarter (ending at y 85 restores the
                        #    top edge to the reopened window position).
                        if corner_ok:
                            qmp_drag(319, 65, 458, 85)
                            time.sleep(0.8)
                            _, uq_frame, _ = snap_shot("xyldara-control-snap-verify", keep=False)
                            unsnap_quarter_ok = near_frame(uq_frame, base_exp)
                            notes.append(f"unsnap quarter -> frame {uq_frame}")
                            if unsnap_quarter_ok:
                                cur = uq_frame

                        # 7. Top-edge snap maximizes the window (topMaximize yes).
                        if cur is not None:
                            qmp_drag((cur[0] + cur[2]) // 2, cur[1] + 13, 640, 56)
                            time.sleep(0.8)
                            t_ppm, t_frame, t_diff = snap_shot("xyldara-control-snap-top")
                            t_png = artifacts / "xyldara-control-snap-top.png"
                            t_glyphs = [bright_pixels(t_ppm, gx - 8, 56, gx + 8, 72)
                                        for gx in (1205, 1235, 1265)]
                            top_ok = (t_frame is None and t_diff >= 0.15
                                      and all(n >= 3 for n in t_glyphs)
                                      and t_png.stat().st_size > 8000)
                            notes.append(f"top edge -> no red border={t_frame is None}, "
                                         f"diff {t_diff:.1%} vs desktop, glyph px {t_glyphs}")
                            cur = None

                        # 8. Restore with the maximize button at the top right.
                        rs_ppm = rs_frame = None
                        if top_ok:
                            qmp_mouse(1235, 64)
                            time.sleep(1.0)
                            rs_ppm, rs_frame, rs_diff = snap_shot("xyldara-control-snap-restored")
                            restored_ok = near_frame(rs_frame, base_exp)
                            notes.append(f"maximize button -> frame {rs_frame} (diff {rs_diff:.1%} vs desktop)")
                            if restored_ok:
                                cur = rs_frame

                        # 9. Bottom-right corner resize (-80, -40): both the
                        #    width and the height shrink; the vacated strips
                        #    show the desktop again.
                        br_ppm = br_frame = None
                        if cur is not None and rs_ppm is not None:
                            sx0, sy0, sx1, sy1 = cur
                            qmp_drag(sx1 + 2, sy1 + 2, sx1 + 2 - 80, sy1 + 2 - 40, steps=10, settle=0.06)
                            time.sleep(0.8)
                            br_ppm, br_frame, _ = snap_shot("xyldara-control-corner-resized")
                            br_png = artifacts / "xyldara-control-corner-resized.png"
                            if br_frame is not None:
                                geo_ok = near_frame(br_frame, (sx0, sy0, sx1 - 80, sy1 - 40), tol=4)
                                nx0, ny0, nx1, ny1 = br_frame
                                r_chg = changed_pixels(rs_ppm, br_ppm, nx1 + 2, ny0 + 3, sx1 - 2, ny1 - 3)
                                r_desk = changed_pixels(br_ppm, ppm, nx1 + 2, ny0 + 3, sx1 - 2, ny1 - 3)
                                b_chg = changed_pixels(rs_ppm, br_ppm, nx0 + 3, ny1 + 2, nx1 - 3, sy1 - 2)
                                b_desk = changed_pixels(br_ppm, ppm, nx0 + 3, ny1 + 2, nx1 - 3, sy1 - 2)
                                br_ok = (geo_ok and r_chg >= 3000 and b_chg >= 3000
                                         and 0 <= r_desk <= 200 and 0 <= b_desk <= 200
                                         and br_png.stat().st_size > 8000)
                                notes.append(f"bottom-right corner (-80,-40) -> frame {br_frame} "
                                             f"(strips changed {r_chg}/{b_chg} px, vs desktop {r_desk}/{b_desk} px)")
                            else:
                                notes.append("bottom-right corner drag: no window frame")

                        # 10. Top-left corner resize (+40, +20): the opposite
                        #     corner moves in; the right and bottom edges stay.
                        if br_ok and br_frame is not None and br_ppm is not None:
                            gx0, gy0, gx1, gy1 = br_frame
                            qmp_drag(gx0 - 2, gy0 - 2, gx0 - 2 + 40, gy0 - 2 + 20, steps=10, settle=0.06)
                            time.sleep(0.8)
                            tl_ppm, tl_frame, _ = snap_shot("xyldara-control-corner-resized-tl")
                            tl_png = artifacts / "xyldara-control-corner-resized-tl.png"
                            if tl_frame is not None:
                                geo_ok = near_frame(tl_frame, (gx0 + 40, gy0 + 20, gx1, gy1), tol=4)
                                nx0, ny0, nx1, ny1 = tl_frame
                                t_chg = changed_pixels(br_ppm, tl_ppm, nx0 + 3, gy0 + 2, nx1 - 3, ny0 - 2)
                                t_desk = changed_pixels(tl_ppm, ppm, nx0 + 3, gy0 + 2, nx1 - 3, ny0 - 2)
                                l_chg = changed_pixels(br_ppm, tl_ppm, gx0 + 2, ny0 + 2, nx0 - 2, ny1 - 3)
                                l_desk = changed_pixels(tl_ppm, ppm, gx0 + 2, ny0 + 2, nx0 - 2, ny1 - 3)
                                tl_ok = (geo_ok and t_chg >= 300 and l_chg >= 1000
                                         and 0 <= t_desk <= 200 and 0 <= l_desk <= 200
                                         and tl_png.stat().st_size > 8000)
                                notes.append(f"top-left corner (+40,+20) -> frame {tl_frame} "
                                             f"(strips changed {t_chg}/{l_chg} px, vs desktop {t_desk}/{l_desk} px)")
                            else:
                                notes.append("top-left corner drag: no window frame")

                        # 11. Close the window so the Files check starts from a
                        #     clean desktop.
                        if proc_running("xyldara-control"):
                            qmp_key("alt", "f4")
                            snap_closed = wait_gone("xyldara-control", 10.0)
                            time.sleep(1.0)
                        else:
                            snap_closed = True
                    snap_resize_ok = (right_ok and unsnap_ok and left_ok and unsnap_left_ok
                                      and corner_ok and unsnap_quarter_ok and top_ok
                                      and restored_ok and br_ok and tl_ok and snap_closed)
                    snap_resize_detail = "; ".join(notes) + f"; closed={snap_closed}"
            check(names[36], snap_resize_ok,
                  snap_resize_detail if snap_resize_ok else f"Window snapping/corner resize failed ({snap_resize_detail})")

            # Dock Files button opens Xyldara Files.
            dock_files_ppm = artifacts / "xyldara-files-dock-click.ppm"
            dock_files_png = artifacts / "xyldara-files-dock-click.png"
            dock_files_ok = False
            dock_files_detail = "Titlebar Close check not passed"
            if tb_close_ok:
                qmp_mouse(707, 749)  # Files button in the dock
                opened = wait_proc("xyldara-files", 8.0)
                dock_files_detail = "dock Files click did not start xyldara-files"
                if opened:
                    time.sleep(1.8)
                    win_ok, win_diff = grab(dock_files_ppm, dock_files_png, ppm, 0.05)
                    dock_files_ok = win_ok
                    dock_files_detail = f"dock Files click opened Xyldara Files (diff {win_diff:.1%} vs desktop)"
            check(names[37], dock_files_ok,
                  dock_files_detail if dock_files_ok else f"Dock Files button failed ({dock_files_detail})")

            # Xyldara Files operations: rename with F2, copy with the Copy…
            # button and a typed destination, move with the Move… button and
            # Enter, and delete with the Delete key and a mouse click on the
            # dialog Delete button. The live session runs as root in RAM (home
            # /root); the fixture comes from the serial shell, all operations
            # go through the Files window with mouse and keyboard input.
            # Coordinates on the 1280x800 screen (Files window 1000x560 at
            # 140,108; header 58 px; toolbar 44 px; list header 30 px; rows
            # 38 px + 2 px spacing): Home button (425, 135); first list row
            # center y 259; toolbar buttons at y 188; dialog primary button
            # at (803, 460); status text on the right of the toolbar.
            FILES_NAV_HOME = (425, 135)
            FILES_LIST_X = 450
            FILES_ROW0_Y = 259
            FILES_ROW_PITCH = 40
            FILES_COPY_BTN = (193, 188)
            FILES_MOVE_BTN = (271, 188)
            FILES_RENAME_BTN = (356, 188)
            FILES_DELETE_BTN = (439, 188)
            FILES_DIALOG_OK = (803, 460)
            FILES_STATUS_BOX = (660, 168, 1120, 208)
            FILES_DIALOG_BTN_BOX = (740, 438, 866, 482)
            FILES_PREVIEW_BOX = (828, 218, 1136, 290)   # preview title + first text line

            def files_row(index: int) -> tuple[int, int]:
                return (FILES_LIST_X, FILES_ROW0_Y + index * FILES_ROW_PITCH)

            def files_probe(command: str) -> bool:
                out = run_cmd("echo; " + command + " && echo xyldara_probe=yes || echo xyldara_probe=no; echo XYLDARA_END",
                              "XYLDARA_END", timeout=6.0)
                return has_output_line(out, "xyldara_probe=yes")

            lab_ppm = artifacts / "xyldara-files-lab.ppm"
            lab_png = artifacts / "xyldara-files-lab.png"
            rename_dialog_ppm = artifacts / "xyldara-files-rename-dialog.ppm"
            rename_dialog_png = artifacts / "xyldara-files-rename-dialog.png"
            renamed_ppm = artifacts / "xyldara-files-renamed.ppm"
            renamed_png = artifacts / "xyldara-files-renamed.png"
            copy_dialog_ppm = artifacts / "xyldara-files-copy-dialog.ppm"
            copy_dialog_png = artifacts / "xyldara-files-copy-dialog.png"
            copied_file_ppm = artifacts / "xyldara-files-copied-file.ppm"
            copied_file_png = artifacts / "xyldara-files-copied-file.png"
            copied_folder_ppm = artifacts / "xyldara-files-copied-folder.ppm"
            copied_folder_png = artifacts / "xyldara-files-copied-folder.png"
            move_dialog_ppm = artifacts / "xyldara-files-move-dialog.ppm"
            move_dialog_png = artifacts / "xyldara-files-move-dialog.png"
            moved_ppm = artifacts / "xyldara-files-moved.ppm"
            moved_png = artifacts / "xyldara-files-moved.png"
            delete_dialog_ppm = artifacts / "xyldara-files-delete-dialog.ppm"
            delete_dialog_png = artifacts / "xyldara-files-delete-dialog.png"
            deleted_ppm = artifacts / "xyldara-files-deleted.ppm"
            deleted_png = artifacts / "xyldara-files-deleted.png"

            lab_ok = False
            rename_ok = False
            copy_ok = False
            move_ok = False
            delete_ok = False
            lab_detail = "dock Files check not passed or the Files window was not open"
            rename_detail = "Files lab fixture not ready"
            copy_detail = "Rename check not passed"
            move_detail = "Copy check not passed"
            delete_detail = "Move check not passed"
            if dock_files_ok and proc_running("xyldara-files"):
                setup = run_cmd(
                    "echo; rm -rf /root/lab /root/docs; mkdir -p /root/lab/docs; "
                    "printf 'hello from xyldara-files\\n' > /root/lab/notes.txt; "
                    "printf 'move me\\n' > /root/lab/draft.txt; "
                    "printf 'delete me\\n' > /root/lab/temp.txt; "
                    "printf 'trash me\\n' > /root/lab/trashme.txt; "
                    "printf 'undo me\\n' > /root/lab/undo.txt; "
                    "printf 'inside docs\\n' > /root/lab/docs/inner.txt; "
                    "test -f /root/lab/notes.txt && test -f /root/lab/docs/inner.txt "
                    "&& echo xyldara_probe=yes || echo xyldara_probe=no; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                if not has_output_line(setup, "xyldara_probe=yes"):
                    lab_detail = "fixture setup in /root/lab failed"
                else:
                    # Re-list home from the mouse (Home button in the header),
                    # click the lab folder row, open it with Enter, and click
                    # the notes.txt row to select it and show its preview.
                    qmp_mouse(*FILES_NAV_HOME)
                    time.sleep(0.8)
                    qmp_mouse(*files_row(0))    # "lab" folder in /root
                    time.sleep(0.5)
                    qmp_key("ret")
                    time.sleep(0.9)
                    qmp_mouse(*files_row(2))    # notes.txt in /root/lab
                    time.sleep(0.8)
                    lab_shot = qmp_screendump(str(lab_ppm)) and lab_ppm.is_file()
                    preview_bright = 0
                    lab_diff = 0.0
                    if lab_shot:
                        ppm_to_png(lab_ppm, lab_png)
                        preview_bright = bright_pixels(lab_ppm, *FILES_PREVIEW_BOX)
                        lab_diff = ppm_diff_ratio(dock_files_ppm, lab_ppm)
                    lab_ok = (
                        lab_shot and preview_bright >= 120 and lab_diff >= 0.01
                        and lab_png.stat().st_size > 8000
                    )
                    lab_detail = (
                        f"Home click + 'lab' row click + Enter opened /root/lab, notes.txt row click "
                        f"shows a text preview ({preview_bright} bright pixels in the preview pane), "
                        f"UI diff {lab_diff:.1%} vs the empty home window")
                if lab_ok:
                    # Rename notes.txt from the keyboard: F2, type the new name
                    # over the selected old name, Enter.
                    qmp_key("f2")
                    time.sleep(0.8)
                    qmp_type("renamed.txt")
                    time.sleep(0.4)
                    rd_shot = qmp_screendump(str(rename_dialog_ppm)) and rename_dialog_ppm.is_file()
                    rd_red = 0
                    rd_diff = 0.0
                    if rd_shot:
                        ppm_to_png(rename_dialog_ppm, rename_dialog_png)
                        rd_red = color_pixels(rename_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                        rd_diff = ppm_diff_ratio(lab_ppm, rename_dialog_ppm)
                    qmp_key("ret")
                    time.sleep(1.0)
                    probe = files_probe(
                        "test -f /root/lab/renamed.txt && grep -qx 'hello from xyldara-files' "
                        "/root/lab/renamed.txt && test ! -e /root/lab/notes.txt")
                    rn_shot = qmp_screendump(str(renamed_ppm)) and renamed_ppm.is_file()
                    rn_green = 0
                    if rn_shot:
                        ppm_to_png(renamed_ppm, renamed_png)
                        rn_green = color_pixels(renamed_ppm, *FILES_STATUS_BOX, "green")
                    rename_ok = (
                        rd_shot and rd_red >= 250 and rd_diff >= 0.05
                        and probe and rn_shot and rn_green >= 20
                        and rename_dialog_png.stat().st_size > 8000
                        and renamed_png.stat().st_size > 8000
                    )
                    rename_detail = (
                        f"notes.txt row click + F2 -> rename dialog (UI diff {rd_diff:.1%}, red button "
                        f"pixels {rd_red}); typed 'renamed.txt' + Enter -> /root/lab/renamed.txt has the old "
                        f"content and notes.txt is gone; green status pixels {rn_green}")
                else:
                    rename_detail = f"files lab fixture not ready ({lab_detail})"
                if rename_ok:
                    # Copy renamed.txt (selected after the rename) into the
                    # docs folder: mouse click on Copy…, type the destination,
                    # mouse click on the Copy button in the dialog.
                    qmp_mouse(*FILES_COPY_BTN)
                    time.sleep(0.8)
                    qmp_type("/root/lab/docs")
                    time.sleep(0.4)
                    cd_shot = qmp_screendump(str(copy_dialog_ppm)) and copy_dialog_ppm.is_file()
                    cd_red = 0
                    cd_diff = 0.0
                    if cd_shot:
                        ppm_to_png(copy_dialog_ppm, copy_dialog_png)
                        cd_red = color_pixels(copy_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                        cd_diff = ppm_diff_ratio(renamed_ppm, copy_dialog_ppm)
                    qmp_mouse(*FILES_DIALOG_OK)  # Copy button in the dialog
                    time.sleep(1.0)
                    probe_file = files_probe(
                        "test -f /root/lab/docs/renamed.txt && grep -qx 'hello from xyldara-files' "
                        "/root/lab/docs/renamed.txt && test -f /root/lab/renamed.txt")
                    cf_shot = qmp_screendump(str(copied_file_ppm)) and copied_file_ppm.is_file()
                    cf_green = 0
                    if cf_shot:
                        ppm_to_png(copied_file_ppm, copied_file_png)
                        cf_green = color_pixels(copied_file_ppm, *FILES_STATUS_BOX, "green")
                    # Copy the docs folder (with its files) to /root: select the
                    # folder row, click Copy…, type /root, click Copy.
                    qmp_mouse(*files_row(0))    # docs folder
                    time.sleep(0.6)
                    qmp_mouse(*FILES_COPY_BTN)
                    time.sleep(0.8)
                    qmp_type("/root")
                    time.sleep(0.4)
                    qmp_mouse(*FILES_DIALOG_OK)  # Copy button in the dialog
                    time.sleep(1.0)
                    probe_folder = files_probe(
                        "test -f /root/docs/inner.txt && grep -qx 'inside docs' /root/docs/inner.txt "
                        "&& test -f /root/docs/renamed.txt && grep -qx 'hello from xyldara-files' "
                        "/root/docs/renamed.txt && test -d /root/lab/docs && test -f /root/lab/docs/inner.txt")
                    cg_shot = qmp_screendump(str(copied_folder_ppm)) and copied_folder_ppm.is_file()
                    cg_green = 0
                    cg_diff = 0.0
                    if cg_shot:
                        ppm_to_png(copied_folder_ppm, copied_folder_png)
                        cg_green = color_pixels(copied_folder_ppm, *FILES_STATUS_BOX, "green")
                        cg_diff = ppm_diff_ratio(copied_file_ppm, copied_folder_ppm)
                    copy_ok = (
                        cd_shot and cd_red >= 250 and cd_diff >= 0.05
                        and probe_file and cf_shot and cf_green >= 20
                        and probe_folder and cg_shot and cg_green >= 20 and cg_diff >= 0.0002
                        and copy_dialog_png.stat().st_size > 8000
                        and copied_file_png.stat().st_size > 8000
                        and copied_folder_png.stat().st_size > 8000
                    )
                    copy_detail = (
                        f"renamed.txt selected; Copy… click + typed '/root/lab/docs' -> dialog (UI diff "
                        f"{cd_diff:.1%}, red button pixels {cd_red}); Copy button click -> "
                        f"/root/lab/docs/renamed.txt has the content, green status pixels {cf_green}; "
                        f"docs folder row click + Copy… + '/root' + Copy click -> /root/docs has inner.txt "
                        f"and renamed.txt (recursive copy), green status pixels {cg_green}, UI diff "
                        f"{cg_diff:.2%} vs after the file copy")
                if copy_ok:
                    # Move draft.txt into the docs folder: mouse click on the
                    # row and Move…, type the destination, Enter from the
                    # keyboard.
                    qmp_mouse(*files_row(1))    # draft.txt
                    time.sleep(0.6)
                    qmp_mouse(*FILES_MOVE_BTN)
                    time.sleep(0.8)
                    qmp_type("/root/lab/docs")
                    time.sleep(0.4)
                    md_shot = qmp_screendump(str(move_dialog_ppm)) and move_dialog_ppm.is_file()
                    md_red = 0
                    if md_shot:
                        ppm_to_png(move_dialog_ppm, move_dialog_png)
                        md_red = color_pixels(move_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                    qmp_key("ret")
                    time.sleep(1.0)
                    probe = files_probe(
                        "test -f /root/lab/docs/draft.txt && grep -qx 'move me' /root/lab/docs/draft.txt "
                        "&& test ! -e /root/lab/draft.txt")
                    mv_shot = qmp_screendump(str(moved_ppm)) and moved_ppm.is_file()
                    mv_green = 0
                    mv_diff = 0.0
                    if mv_shot:
                        ppm_to_png(moved_ppm, moved_png)
                        mv_green = color_pixels(moved_ppm, *FILES_STATUS_BOX, "green")
                        mv_diff = ppm_diff_ratio(copied_folder_ppm, moved_ppm)
                    move_ok = (
                        md_shot and md_red >= 250 and probe and mv_shot and mv_green >= 20
                        and mv_diff >= 0.001
                        and move_dialog_png.stat().st_size > 8000
                        and moved_png.stat().st_size > 8000
                    )
                    move_detail = (
                        f"draft.txt row click + Move… click + typed '/root/lab/docs' (red button pixels "
                        f"{md_red}) + Enter -> /root/lab/docs/draft.txt has 'move me' and "
                        f"/root/lab/draft.txt is gone; green status pixels {mv_green}, UI diff "
                        f"{mv_diff:.2%} vs before the move")
                if move_ok:
                    # Delete temp.txt: mouse click on the row (row 2 after the
                    # move), Delete key, mouse click on Delete in the dialog.
                    qmp_mouse(*files_row(2))    # temp.txt
                    time.sleep(0.6)
                    qmp_key("delete")
                    time.sleep(0.8)
                    dd_shot = qmp_screendump(str(delete_dialog_ppm)) and delete_dialog_ppm.is_file()
                    dd_red = 0
                    if dd_shot:
                        ppm_to_png(delete_dialog_ppm, delete_dialog_png)
                        dd_red = color_pixels(delete_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                    qmp_mouse(*FILES_DIALOG_OK)  # Delete button in the dialog
                    time.sleep(1.0)
                    probe = files_probe(
                        "test ! -e /root/lab/temp.txt && test -f /root/lab/renamed.txt "
                        "&& test -d /root/lab/docs && test -f /root/lab/docs/inner.txt")
                    dl_shot = qmp_screendump(str(deleted_ppm)) and deleted_ppm.is_file()
                    dl_green = 0
                    dl_diff = 0.0
                    if dl_shot:
                        ppm_to_png(deleted_ppm, deleted_png)
                        dl_green = color_pixels(deleted_ppm, *FILES_STATUS_BOX, "green")
                        dl_diff = ppm_diff_ratio(moved_ppm, deleted_ppm)
                    delete_ok = (
                        dd_shot and dd_red >= 250 and probe and dl_shot and dl_green >= 20
                        and dl_diff >= 0.001
                        and delete_dialog_png.stat().st_size > 8000
                        and deleted_png.stat().st_size > 8000
                    )
                    delete_detail = (
                        f"temp.txt row click + Delete key -> confirmation dialog (red button pixels "
                        f"{dd_red}), mouse click on Delete -> /root/lab/temp.txt is gone and the other "
                        f"entries remain; green status pixels {dl_green}, UI diff {dl_diff:.2%} vs "
                        f"before the delete")
            check(names[38], rename_ok,
                  rename_detail if rename_ok else f"F2 rename in Xyldara Files failed ({rename_detail})")
            check(names[39], copy_ok,
                  copy_detail if copy_ok else f"Copy in Xyldara Files failed ({copy_detail})")
            check(names[40], move_ok,
                  move_detail if move_ok else f"Move in Xyldara Files failed ({move_detail})")
            check(names[41], delete_ok,
                  delete_detail if delete_ok else f"Delete in Xyldara Files failed ({delete_detail})")

            # Remaining Files actions: Trash + Undo, multi-select with a
            # replace prompt + Undo, and drag and drop onto a folder row.
            # Files client origin (140,108); toolbar Trash button center
            # (514,188), Undo button center (590,188). Rows now: docs (0),
            # renamed.txt (1), trashme.txt (2), undo.txt (3).
            FILES_TRASH_BTN = (514, 188)
            FILES_UNDO_BTN = (590, 188)
            trash_ppm = artifacts / "xyldara-files-trash.ppm"
            trash_png = artifacts / "xyldara-files-trash.png"
            untrash_ppm = artifacts / "xyldara-files-undo-trash.ppm"
            untrash_png = artifacts / "xyldara-files-undo-trash.png"
            replace_dialog_ppm = artifacts / "xyldara-files-replace-dialog.ppm"
            replace_dialog_png = artifacts / "xyldara-files-replace-dialog.png"
            replaced_ppm = artifacts / "xyldara-files-replaced.ppm"
            replaced_png = artifacts / "xyldara-files-replaced.png"
            undo_replace_ppm = artifacts / "xyldara-files-undo-replace.ppm"
            undo_replace_png = artifacts / "xyldara-files-undo-replace.png"
            drag_ppm = artifacts / "xyldara-files-dragged.ppm"
            drag_png = artifacts / "xyldara-files-dragged.png"
            trash_undo_ok = replace_ok = drag_ok = False
            trash_detail = "Delete check not passed"
            replace_detail = "Trash check not passed"
            drag_detail = "Replace check not passed"
            if delete_ok:
                # Trash trashme.txt with the Trash button; check the freedesktop
                # Trash entry, then click Undo to restore it.
                qmp_mouse(*files_row(2))    # trashme.txt
                time.sleep(0.6)
                qmp_mouse(*FILES_TRASH_BTN)
                time.sleep(1.1)
                probe_trash = files_probe(
                    "test ! -e /root/lab/trashme.txt "
                    "&& grep -qx 'trash me' /root/.local/share/Trash/files/trashme.txt "
                    "&& grep -qx 'Path=/root/lab/trashme.txt' "
                    "/root/.local/share/Trash/info/trashme.txt.trashinfo "
                    "&& grep -q '^DeletionDate=' /root/.local/share/Trash/info/trashme.txt.trashinfo")
                t_shot = qmp_screendump(str(trash_ppm)) and trash_ppm.is_file()
                t_green = color_pixels(trash_ppm, *FILES_STATUS_BOX, "green") if t_shot else -1
                if t_shot:
                    ppm_to_png(trash_ppm, trash_png)
                qmp_mouse(*FILES_UNDO_BTN)
                time.sleep(1.1)
                probe_untrash = files_probe(
                    "test -f /root/lab/trashme.txt && grep -qx 'trash me' /root/lab/trashme.txt "
                    "&& test ! -e /root/.local/share/Trash/files/trashme.txt "
                    "&& test ! -e /root/.local/share/Trash/info/trashme.txt.trashinfo")
                u_shot = qmp_screendump(str(untrash_ppm)) and untrash_ppm.is_file()
                u_green = color_pixels(untrash_ppm, *FILES_STATUS_BOX, "green") if u_shot else -1
                u_diff = ppm_diff_ratio(trash_ppm, untrash_ppm) if (t_shot and u_shot) else 0.0
                if u_shot:
                    ppm_to_png(untrash_ppm, untrash_png)
                trash_undo_ok = (
                    probe_trash and t_shot and t_green >= 20
                    and probe_untrash and u_shot and u_green >= 20 and u_diff >= 0.0002
                    and trash_png.stat().st_size > 8000
                    and untrash_png.stat().st_size > 8000
                )
                trash_detail = (
                    f"trashme.txt row click + Trash button -> /root/.local/share/Trash/files/trashme.txt "
                    f"with a .trashinfo (Path=/root/lab/trashme.txt), green status pixels {t_green}; "
                    f"Undo click -> file restored and the Trash entry removed, green status pixels "
                    f"{u_green}, UI diff {u_diff:.2%}")
            if trash_undo_ok:
                # Multi-select: click renamed.txt (row 1), hold Ctrl and click
                # undo.txt (row 3), Copy… into /root/lab/docs where renamed.txt
                # already exists. The Replace prompt opens; Replace replaces
                # the old copy and copies undo.txt. Ctrl+Z undoes the batch.
                qmp_mouse(*files_row(1))    # renamed.txt
                time.sleep(0.6)
                qmp_pointer(*files_row(3), settle=0.25)   # undo.txt
                qmp_key_down("ctrl")
                qmp_button(True)
                qmp_button(False, settle=0.4)
                qmp_key_up("ctrl")
                time.sleep(0.6)
                qmp_mouse(*FILES_COPY_BTN)
                time.sleep(0.8)
                qmp_type("/root/lab/docs")
                time.sleep(0.4)
                qmp_mouse(*FILES_DIALOG_OK)  # Copy: the target exists -> Replace prompt
                time.sleep(0.9)
                rd_shot = qmp_screendump(str(replace_dialog_ppm)) and replace_dialog_ppm.is_file()
                rd_red = 0
                rd_diff = 0.0
                if rd_shot:
                    ppm_to_png(replace_dialog_ppm, replace_dialog_png)
                    rd_red = color_pixels(replace_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                    rd_diff = ppm_diff_ratio(untrash_ppm, replace_dialog_ppm)
                qmp_mouse(*FILES_DIALOG_OK)  # Replace button in the prompt
                time.sleep(1.3)
                probe_replace = files_probe(
                    "test -f /root/lab/docs/undo.txt && grep -qx 'undo me' /root/lab/docs/undo.txt "
                    "&& grep -qx 'hello from xyldara-files' /root/lab/docs/renamed.txt "
                    "&& grep -qx 'Path=/root/lab/docs/renamed.txt' "
                    "/root/.local/share/Trash/info/renamed.txt.trashinfo")
                rp_shot = qmp_screendump(str(replaced_ppm)) and replaced_ppm.is_file()
                rp_green = color_pixels(replaced_ppm, *FILES_STATUS_BOX, "green") if rp_shot else -1
                if rp_shot:
                    ppm_to_png(replaced_ppm, replaced_png)
                qmp_key("ctrl", "z")  # Undo the multi-item replace
                time.sleep(1.3)
                probe_undo = files_probe(
                    "test ! -e /root/lab/docs/undo.txt "
                    "&& grep -qx 'hello from xyldara-files' /root/lab/docs/renamed.txt "
                    "&& test ! -e /root/.local/share/Trash/files/renamed.txt "
                    "&& test ! -e /root/.local/share/Trash/info/renamed.txt.trashinfo")
                ur_shot = qmp_screendump(str(undo_replace_ppm)) and undo_replace_ppm.is_file()
                ur_green = color_pixels(undo_replace_ppm, *FILES_STATUS_BOX, "green") if ur_shot else -1
                ur_diff = ppm_diff_ratio(replaced_ppm, undo_replace_ppm) if (rp_shot and ur_shot) else 0.0
                if ur_shot:
                    ppm_to_png(undo_replace_ppm, undo_replace_png)
                replace_ok = (
                    rd_shot and rd_red >= 250 and rd_diff >= 0.05
                    and probe_replace and rp_shot and rp_green >= 20
                    and probe_undo and ur_shot and ur_green >= 20 and ur_diff >= 0.0002
                    and replace_dialog_png.stat().st_size > 8000
                    and replaced_png.stat().st_size > 8000
                    and undo_replace_png.stat().st_size > 8000
                )
                replace_detail = (
                    f"renamed.txt click + Ctrl+click undo.txt + Copy… '/root/lab/docs' + Copy -> "
                    f"Replace prompt (UI diff {rd_diff:.1%}, red button pixels {rd_red}); Replace click -> "
                    f"docs/undo.txt copied and docs/renamed.txt replaced (old copy in Trash), green "
                    f"status pixels {rp_green}; Ctrl+Z -> docs/undo.txt removed and the old "
                    f"docs/renamed.txt restored from Trash, green status pixels {ur_green}, UI diff "
                    f"{ur_diff:.2%}")
            if replace_ok:
                # Drag undo.txt (row 3) onto the docs folder row (row 0): the
                # drop moves the file into /root/lab/docs.
                qmp_drag(FILES_LIST_X, FILES_ROW0_Y + 3 * FILES_ROW_PITCH,
                         FILES_LIST_X, FILES_ROW0_Y)
                time.sleep(1.3)
                probe_drag = files_probe(
                    "test ! -e /root/lab/undo.txt && test -f /root/lab/docs/undo.txt "
                    "&& grep -qx 'undo me' /root/lab/docs/undo.txt "
                    "&& test -f /root/lab/trashme.txt && test -f /root/lab/renamed.txt")
                dg_shot = qmp_screendump(str(drag_ppm)) and drag_ppm.is_file()
                dg_green = color_pixels(drag_ppm, *FILES_STATUS_BOX, "green") if dg_shot else -1
                dg_diff = (ppm_diff_ratio(undo_replace_ppm, drag_ppm)
                           if (dg_shot and undo_replace_ppm.is_file()) else 0.0)
                if dg_shot:
                    ppm_to_png(drag_ppm, drag_png)
                drag_ok = (
                    probe_drag and dg_shot and dg_green >= 20 and dg_diff >= 0.0002
                    and drag_png.stat().st_size > 8000
                )
                drag_detail = (
                    f"drag undo.txt row 3 onto the docs folder row -> /root/lab/docs/undo.txt has "
                    f"'undo me' and /root/lab/undo.txt is gone; green status pixels {dg_green}, UI "
                    f"diff {dg_diff:.2%}")
            check(names[42], trash_undo_ok,
                  trash_detail if trash_undo_ok else f"Trash/Undo in Xyldara Files failed ({trash_detail})")
            check(names[43], replace_ok,
                  replace_detail if replace_ok else f"Replace prompt/Undo in Xyldara Files failed ({replace_detail})")
            check(names[44], drag_ok,
                  drag_detail if drag_ok else f"Drag and drop in Xyldara Files failed ({drag_detail})")

            # Remaining Files limits: rubber-band selection, a Replace prompt
            # for a drag name conflict, and Undo for Delete. Rows after the
            # drag check: docs (0), renamed.txt (1), trashme.txt (2); the
            # empty list area starts below y 360.
            rubber_ppm = artifacts / "xyldara-files-rubber-band.ppm"
            rubber_png = artifacts / "xyldara-files-rubber-band.png"
            rubber_trash_ppm = artifacts / "xyldara-files-rubber-trash.ppm"
            rubber_trash_png = artifacts / "xyldara-files-rubber-trash.png"
            rubber_undo_ppm = artifacts / "xyldara-files-rubber-undo.ppm"
            rubber_undo_png = artifacts / "xyldara-files-rubber-undo.png"
            drag_replace_dialog_ppm = artifacts / "xyldara-files-drag-replace-dialog.ppm"
            drag_replace_dialog_png = artifacts / "xyldara-files-drag-replace-dialog.png"
            drag_replace_done_ppm = artifacts / "xyldara-files-drag-replaced.ppm"
            drag_replace_done_png = artifacts / "xyldara-files-drag-replaced.png"
            drag_replace_undo_ppm = artifacts / "xyldara-files-drag-replace-undo.ppm"
            drag_replace_undo_png = artifacts / "xyldara-files-drag-replace-undo.png"
            delete_undo_dialog_ppm = artifacts / "xyldara-files-delete-undo-dialog.ppm"
            delete_undo_dialog_png = artifacts / "xyldara-files-delete-undo-dialog.png"
            delete_undo_done_ppm = artifacts / "xyldara-files-delete-undo-done.ppm"
            delete_undo_done_png = artifacts / "xyldara-files-delete-undo-done.png"
            delete_undo_restored_ppm = artifacts / "xyldara-files-undo-delete.ppm"
            delete_undo_restored_png = artifacts / "xyldara-files-undo-delete.png"
            rubber_ok = drag_replace_ok = delete_undo_ok = False
            rubber_detail = "Drag check not passed"
            drag_replace_detail = "Rubber-band check not passed"
            delete_undo_detail = "Drag Replace check not passed"
            if drag_ok and drag_ppm.is_file():
                # Rubber band: press on the empty list area below the rows at
                # (380,470), drag to (600,300) so the band covers rows 1 and 2,
                # take a screenshot while the band is visible, then release:
                # renamed.txt and trashme.txt are selected. Trash moves both to
                # the Trash at once; Ctrl+Z restores both.
                qmp_pointer(380, 470, settle=0.3)
                qmp_button(True, settle=0.25)
                for px, py in ((400, 445), (430, 420), (460, 395), (490, 370),
                               (520, 345), (550, 330), (575, 315), (600, 300)):
                    qmp_pointer(px, py, settle=0.03)
                time.sleep(0.4)
                rb_shot = qmp_screendump(str(rubber_ppm)) and rubber_ppm.is_file()
                rb_diff = 0.0
                rb_changed = 0
                if rb_shot:
                    ppm_to_png(rubber_ppm, rubber_png)
                    rb_diff = ppm_diff_ratio(drag_ppm, rubber_ppm)
                    rb_changed = changed_pixels(drag_ppm, rubber_ppm, 360, 285, 620, 480)
                qmp_button(False, settle=0.5)
                time.sleep(0.5)
                qmp_mouse(*FILES_TRASH_BTN)
                time.sleep(1.3)
                probe_rubber_trash = files_probe(
                    "test ! -e /root/lab/renamed.txt && test ! -e /root/lab/trashme.txt "
                    "&& grep -qx 'hello from xyldara-files' /root/.local/share/Trash/files/renamed.txt "
                    "&& grep -qx 'trash me' /root/.local/share/Trash/files/trashme.txt "
                    "&& grep -qx 'Path=/root/lab/renamed.txt' /root/.local/share/Trash/info/renamed.txt.trashinfo "
                    "&& grep -qx 'Path=/root/lab/trashme.txt' /root/.local/share/Trash/info/trashme.txt.trashinfo "
                    "&& test -f /root/lab/docs/renamed.txt && test -d /root/lab/docs")
                rt_shot = qmp_screendump(str(rubber_trash_ppm)) and rubber_trash_ppm.is_file()
                rt_green = color_pixels(rubber_trash_ppm, *FILES_STATUS_BOX, "green") if rt_shot else -1
                rt_diff = ppm_diff_ratio(rubber_ppm, rubber_trash_ppm) if (rb_shot and rt_shot) else 0.0
                if rt_shot:
                    ppm_to_png(rubber_trash_ppm, rubber_trash_png)
                qmp_key("ctrl", "z")
                time.sleep(1.3)
                probe_rubber_undo = files_probe(
                    "grep -qx 'hello from xyldara-files' /root/lab/renamed.txt "
                    "&& grep -qx 'trash me' /root/lab/trashme.txt "
                    "&& test ! -e /root/.local/share/Trash/files/renamed.txt "
                    "&& test ! -e /root/.local/share/Trash/files/trashme.txt "
                    "&& test ! -e /root/.local/share/Trash/info/renamed.txt.trashinfo "
                    "&& test ! -e /root/.local/share/Trash/info/trashme.txt.trashinfo")
                ru_shot = qmp_screendump(str(rubber_undo_ppm)) and rubber_undo_ppm.is_file()
                ru_green = color_pixels(rubber_undo_ppm, *FILES_STATUS_BOX, "green") if ru_shot else -1
                ru_diff = ppm_diff_ratio(rubber_trash_ppm, rubber_undo_ppm) if (rt_shot and ru_shot) else 0.0
                if ru_shot:
                    ppm_to_png(rubber_undo_ppm, rubber_undo_png)
                rubber_ok = (
                    rb_shot and rb_diff >= 0.001 and rb_changed >= 300
                    and probe_rubber_trash and rt_shot and rt_green >= 20 and rt_diff >= 0.002
                    and probe_rubber_undo and ru_shot and ru_green >= 20 and ru_diff >= 0.002
                    and rubber_png.stat().st_size > 8000
                    and rubber_trash_png.stat().st_size > 8000
                    and rubber_undo_png.stat().st_size > 8000
                )
                rubber_detail = (
                    f"rubber band from the empty list area over rows 1-2 (mid-drag UI diff "
                    f"{rb_diff:.2%}, {rb_changed} changed pixels in the band); Trash click -> both "
                    f"files in the Trash with Path= info and docs/renamed.txt still present, green "
                    f"status pixels {rt_green}, UI diff {rt_diff:.2%}; Ctrl+Z -> both files restored "
                    f"and Trash entries removed, green status pixels {ru_green}, UI diff {ru_diff:.2%}")
            if rubber_ok:
                # Drag conflict: give /root/lab/renamed.txt its own content, then
                # drag renamed.txt (row 1) onto the docs folder row (row 0).
                # docs/renamed.txt already exists, so the drop opens the Replace
                # prompt instead of a red status. Replace replaces the old copy
                # (which goes to the Trash); Ctrl+Z restores both files.
                run_cmd("printf 'root copy\\n' > /root/lab/renamed.txt; echo XYLDARA_RENAMED", "XYLDARA_RENAMED",
                        timeout=6.0)
                qmp_drag(FILES_LIST_X, FILES_ROW0_Y + FILES_ROW_PITCH, FILES_LIST_X, FILES_ROW0_Y)
                time.sleep(1.0)
                drd_shot = qmp_screendump(str(drag_replace_dialog_ppm)) and drag_replace_dialog_ppm.is_file()
                drd_red = 0
                drd_diff = 0.0
                if drd_shot:
                    ppm_to_png(drag_replace_dialog_ppm, drag_replace_dialog_png)
                    drd_red = color_pixels(drag_replace_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                    drd_diff = ppm_diff_ratio(rubber_undo_ppm, drag_replace_dialog_ppm)
                qmp_mouse(*FILES_DIALOG_OK)  # Replace button in the prompt
                time.sleep(1.3)
                probe_dr = files_probe(
                    "test ! -e /root/lab/renamed.txt "
                    "&& grep -qx 'root copy' /root/lab/docs/renamed.txt "
                    "&& grep -qx 'hello from xyldara-files' /root/.local/share/Trash/files/renamed.txt "
                    "&& grep -qx 'Path=/root/lab/docs/renamed.txt' /root/.local/share/Trash/info/renamed.txt.trashinfo")
                dr_shot = qmp_screendump(str(drag_replace_done_ppm)) and drag_replace_done_ppm.is_file()
                dr_green = color_pixels(drag_replace_done_ppm, *FILES_STATUS_BOX, "green") if dr_shot else -1
                dr_diff = (ppm_diff_ratio(drag_replace_dialog_ppm, drag_replace_done_ppm)
                           if (drd_shot and dr_shot) else 0.0)
                if dr_shot:
                    ppm_to_png(drag_replace_done_ppm, drag_replace_done_png)
                qmp_key("ctrl", "z")
                time.sleep(1.3)
                probe_dru = files_probe(
                    "grep -qx 'root copy' /root/lab/renamed.txt "
                    "&& grep -qx 'hello from xyldara-files' /root/lab/docs/renamed.txt "
                    "&& test ! -e /root/.local/share/Trash/files/renamed.txt "
                    "&& test ! -e /root/.local/share/Trash/info/renamed.txt.trashinfo")
                dru_shot = qmp_screendump(str(drag_replace_undo_ppm)) and drag_replace_undo_ppm.is_file()
                dru_green = color_pixels(drag_replace_undo_ppm, *FILES_STATUS_BOX, "green") if dru_shot else -1
                dru_diff = (ppm_diff_ratio(drag_replace_done_ppm, drag_replace_undo_ppm)
                            if (dr_shot and dru_shot) else 0.0)
                if dru_shot:
                    ppm_to_png(drag_replace_undo_ppm, drag_replace_undo_png)
                drag_replace_ok = (
                    drd_shot and drd_red >= 250 and drd_diff >= 0.05
                    and probe_dr and dr_shot and dr_green >= 20 and dr_diff >= 0.05
                    and probe_dru and dru_shot and dru_green >= 20 and dru_diff >= 0.002
                    and drag_replace_dialog_png.stat().st_size > 8000
                    and drag_replace_done_png.stat().st_size > 8000
                    and drag_replace_undo_png.stat().st_size > 8000
                )
                drag_replace_detail = (
                    f"drag renamed.txt row 1 onto the docs folder row while docs/renamed.txt exists -> "
                    f"Replace prompt (UI diff {drd_diff:.1%}, red button pixels {drd_red}); Replace click -> "
                    f"docs/renamed.txt has the dragged file ('root copy'), the old copy is in the Trash "
                    f"with Path=/root/lab/docs/renamed.txt, green status pixels {dr_green}, UI diff "
                    f"{dr_diff:.1%}; Ctrl+Z -> both files restored and the Trash entry removed, green "
                    f"status pixels {dru_green}, UI diff {dru_diff:.2%}")
            if drag_replace_ok:
                # Undo for Delete: trashme.txt (row 2) is deleted with the Delete
                # key and the dialog Delete button. The file leaves the folder
                # and waits in ~/.local/share/xyldara-files/undo (not in the Trash);
                # Undo restores it.
                qmp_mouse(*files_row(2))
                time.sleep(0.6)
                qmp_key("delete")
                time.sleep(0.8)
                dud_shot = qmp_screendump(str(delete_undo_dialog_ppm)) and delete_undo_dialog_ppm.is_file()
                dud_red = 0
                dud_diff = 0.0
                if dud_shot:
                    ppm_to_png(delete_undo_dialog_ppm, delete_undo_dialog_png)
                    dud_red = color_pixels(delete_undo_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                    dud_diff = ppm_diff_ratio(drag_replace_undo_ppm, delete_undo_dialog_ppm)
                qmp_mouse(*FILES_DIALOG_OK)  # Delete button in the dialog
                time.sleep(1.2)
                probe_du = files_probe(
                    "test ! -e /root/lab/trashme.txt "
                    "&& test ! -e /root/.local/share/Trash/files/trashme.txt "
                    "&& grep -qx 'trash me' /root/.local/share/xyldara-files/undo/trashme.txt")
                du_shot = qmp_screendump(str(delete_undo_done_ppm)) and delete_undo_done_ppm.is_file()
                du_green = color_pixels(delete_undo_done_ppm, *FILES_STATUS_BOX, "green") if du_shot else -1
                du_diff = (ppm_diff_ratio(delete_undo_dialog_ppm, delete_undo_done_ppm)
                           if (dud_shot and du_shot) else 0.0)
                if du_shot:
                    ppm_to_png(delete_undo_done_ppm, delete_undo_done_png)
                qmp_mouse(*FILES_UNDO_BTN)
                time.sleep(1.3)
                probe_du2 = files_probe(
                    "grep -qx 'trash me' /root/lab/trashme.txt "
                    "&& test ! -e /root/.local/share/xyldara-files/undo/trashme.txt "
                    "&& test -f /root/lab/renamed.txt && test -d /root/lab/docs")
                dur_shot = qmp_screendump(str(delete_undo_restored_ppm)) and delete_undo_restored_ppm.is_file()
                dur_green = color_pixels(delete_undo_restored_ppm, *FILES_STATUS_BOX, "green") if dur_shot else -1
                dur_diff = (ppm_diff_ratio(delete_undo_done_ppm, delete_undo_restored_ppm)
                            if (du_shot and dur_shot) else 0.0)
                if dur_shot:
                    ppm_to_png(delete_undo_restored_ppm, delete_undo_restored_png)
                delete_undo_ok = (
                    dud_shot and dud_red >= 250 and dud_diff >= 0.05
                    and probe_du and du_shot and du_green >= 20 and du_diff >= 0.05
                    and probe_du2 and dur_shot and dur_green >= 20 and dur_diff >= 0.002
                    and delete_undo_dialog_png.stat().st_size > 8000
                    and delete_undo_done_png.stat().st_size > 8000
                    and delete_undo_restored_png.stat().st_size > 8000
                )
                delete_undo_detail = (
                    f"trashme.txt row 2 + Delete key -> confirmation dialog (red button pixels "
                    f"{dud_red}, UI diff {dud_diff:.1%}); Delete click -> file gone from /root/lab, "
                    f"not in the Trash, held in ~/.local/share/xyldara-files/undo, green status pixels "
                    f"{du_green}; Undo click -> file restored with its content and the held copy "
                    f"removed, green status pixels {dur_green}, UI diff {dur_diff:.2%}")

            # Remaining Files features: the New folder button and the file
            # search box in the header. Toolbar New folder button center
            # (676,188); search box center (625,137). After Delete + Undo the
            # folder holds docs (0), renamed.txt (1), trashme.txt (2).
            FILES_NEW_FOLDER_BTN = (676, 188)
            FILES_SEARCH_BOX = (625, 137)
            nf_dialog_ppm = artifacts / "xyldara-files-new-folder-dialog.ppm"
            nf_dialog_png = artifacts / "xyldara-files-new-folder-dialog.png"
            nf_done_ppm = artifacts / "xyldara-files-new-folder.ppm"
            nf_done_png = artifacts / "xyldara-files-new-folder.png"
            nf_undo_ppm = artifacts / "xyldara-files-new-folder-undo.ppm"
            nf_undo_png = artifacts / "xyldara-files-new-folder-undo.png"
            fs_ppm = artifacts / "xyldara-files-search.ppm"
            fs_png = artifacts / "xyldara-files-search.png"
            fs_preview_ppm = artifacts / "xyldara-files-search-preview.ppm"
            fs_preview_png = artifacts / "xyldara-files-search-preview.png"
            fs_revealed_ppm = artifacts / "xyldara-files-search-revealed.ppm"
            fs_revealed_png = artifacts / "xyldara-files-search-revealed.png"
            newfolder_ok = file_search_ok = False
            newfolder_detail = "Delete undo check not passed"
            file_search_detail = "New folder check not passed"
            if delete_undo_ok:
                # New folder: click New folder, type "projects", Enter. The
                # folder appears in /root/lab and in the list; Ctrl+Z removes
                # the empty folder again.
                qmp_mouse(*FILES_NEW_FOLDER_BTN)
                time.sleep(0.8)
                nfd_shot = qmp_screendump(str(nf_dialog_ppm)) and nf_dialog_ppm.is_file()
                nfd_red = 0
                nfd_diff = 0.0
                if nfd_shot:
                    ppm_to_png(nf_dialog_ppm, nf_dialog_png)
                    nfd_red = color_pixels(nf_dialog_ppm, *FILES_DIALOG_BTN_BOX, "red")
                    nfd_diff = (ppm_diff_ratio(delete_undo_restored_ppm, nf_dialog_ppm)
                                if delete_undo_restored_ppm.is_file() else 0.0)
                qmp_type("projects")
                time.sleep(0.4)
                qmp_key("ret")
                time.sleep(1.3)
                probe_nf = files_probe(
                    "test -d /root/lab/projects && test -f /root/lab/renamed.txt "
                    "&& test -f /root/lab/trashme.txt && test -d /root/lab/docs "
                    "&& test -f /root/lab/docs/inner.txt")
                nf_shot = qmp_screendump(str(nf_done_ppm)) and nf_done_ppm.is_file()
                nf_green = color_pixels(nf_done_ppm, *FILES_STATUS_BOX, "green") if nf_shot else -1
                nf_diff = (ppm_diff_ratio(nf_dialog_ppm, nf_done_ppm)
                           if (nfd_shot and nf_shot) else 0.0)
                if nf_shot:
                    ppm_to_png(nf_done_ppm, nf_done_png)
                qmp_key("ctrl", "z")
                time.sleep(1.3)
                probe_nf_undo = files_probe(
                    "test ! -e /root/lab/projects && test -f /root/lab/renamed.txt "
                    "&& test -f /root/lab/trashme.txt && test -d /root/lab/docs")
                nfu_shot = qmp_screendump(str(nf_undo_ppm)) and nf_undo_ppm.is_file()
                nfu_green = color_pixels(nf_undo_ppm, *FILES_STATUS_BOX, "green") if nfu_shot else -1
                nfu_diff = (ppm_diff_ratio(nf_done_ppm, nf_undo_ppm)
                            if (nf_shot and nfu_shot) else 0.0)
                if nfu_shot:
                    ppm_to_png(nf_undo_ppm, nf_undo_png)
                newfolder_ok = (
                    nfd_shot and nfd_red >= 250 and nfd_diff >= 0.05
                    and probe_nf and nf_shot and nf_green >= 20 and nf_diff >= 0.05
                    and probe_nf_undo and nfu_shot and nfu_green >= 20 and nfu_diff >= 0.002
                    and nf_dialog_png.stat().st_size > 8000
                    and nf_done_png.stat().st_size > 8000
                    and nf_undo_png.stat().st_size > 8000
                )
                newfolder_detail = (
                    f"New folder click -> dialog (red button pixels {nfd_red}, UI diff "
                    f"{nfd_diff:.1%}); typed 'projects' + Enter -> /root/lab/projects exists and the "
                    f"other entries remain, green status pixels {nf_green}, UI diff {nf_diff:.1%}; "
                    f"Ctrl+Z -> the empty folder is removed again, green status pixels {nfu_green}, "
                    f"UI diff {nfu_diff:.2%}")
            if newfolder_ok:
                # Search: click the search box, type "inner", Enter. Only
                # /root/lab/docs/inner.txt matches, so the list shows one
                # result with its folder; a click previews it and Enter opens
                # the containing folder with the file selected.
                qmp_mouse(*FILES_SEARCH_BOX)
                time.sleep(0.4)
                qmp_type("inner")
                time.sleep(0.4)
                qmp_key("ret")
                time.sleep(1.3)
                fs_shot = qmp_screendump(str(fs_ppm)) and fs_ppm.is_file()
                fs_green = color_pixels(fs_ppm, *FILES_STATUS_BOX, "green") if fs_shot else -1
                fs_diff = (ppm_diff_ratio(nf_undo_ppm, fs_ppm)
                           if (fs_shot and nf_undo_ppm.is_file()) else 0.0)
                if fs_shot:
                    ppm_to_png(fs_ppm, fs_png)
                qmp_mouse(*files_row(0))
                time.sleep(0.8)
                fsp_shot = qmp_screendump(str(fs_preview_ppm)) and fs_preview_ppm.is_file()
                fsp_bright = bright_pixels(fs_preview_ppm, *FILES_PREVIEW_BOX) if fsp_shot else -1
                if fsp_shot:
                    ppm_to_png(fs_preview_ppm, fs_preview_png)
                qmp_key("ret")
                time.sleep(1.3)
                fsr_shot = qmp_screendump(str(fs_revealed_ppm)) and fs_revealed_ppm.is_file()
                fsr_bright = bright_pixels(fs_revealed_ppm, *FILES_PREVIEW_BOX) if fsr_shot else -1
                fsr_diff = (ppm_diff_ratio(fs_ppm, fs_revealed_ppm)
                            if (fs_shot and fsr_shot) else 0.0)
                if fsr_shot:
                    ppm_to_png(fs_revealed_ppm, fs_revealed_png)
                file_search_ok = (
                    fs_shot and fs_green >= 20 and fs_diff >= 0.002
                    and fsp_shot and fsp_bright >= 100
                    and fsr_shot and fsr_bright >= 100 and fsr_diff >= 0.05
                    and fs_png.stat().st_size > 8000
                    and fs_preview_png.stat().st_size > 8000
                    and fs_revealed_png.stat().st_size > 8000
                )
                file_search_detail = (
                    f"search box click + typed 'inner' + Enter -> one result row listed with its "
                    f"folder (green status pixels {fs_green}, UI diff {fs_diff:.2%}); result click -> "
                    f"preview bright pixels {fsp_bright}; Enter -> /root/lab/docs opened with "
                    f"inner.txt selected (preview bright pixels {fsr_bright}, UI diff {fsr_diff:.1%})")

            # Close the Files window before the Settings checks. Closing Files
            # removes the session undo folder, so earlier deleted items can no
            # longer be restored.
            files_closed = False
            if proc_running("xyldara-files"):
                qmp_key("alt", "f4")
                files_closed = wait_gone("xyldara-files", 10.0)
                time.sleep(1.0)
            undo_area_cleared = files_closed and files_probe("test ! -e /root/.local/share/xyldara-files/undo")
            if delete_undo_ok and not undo_area_cleared:
                delete_undo_detail += "; closing Files did not remove the session undo folder"
            delete_undo_ok = delete_undo_ok and undo_area_cleared

            check(names[45], rubber_ok,
                  rubber_detail if rubber_ok else f"Rubber-band selection in Xyldara Files failed ({rubber_detail})")
            check(names[46], drag_replace_ok,
                  drag_replace_detail if drag_replace_ok else f"Drag Replace prompt in Xyldara Files failed ({drag_replace_detail})")
            check(names[47], delete_undo_ok,
                  (delete_undo_detail + "; closing Files removed the session undo folder")
                  if delete_undo_ok else f"Delete undo in Xyldara Files failed ({delete_undo_detail})")
            check(names[48], newfolder_ok,
                  newfolder_detail if newfolder_ok else f"New folder in Xyldara Files failed ({newfolder_detail})")
            check(names[49], file_search_ok,
                  file_search_detail if file_search_ok else f"File search in Xyldara Files failed ({file_search_detail})")

            # Simulated Wi-Fi access point: mac80211_hwsim radios + hostapd +
            # dnsmasq (xyldara-wifi-sim) give the Network pane a real WPA2 network
            # to scan and join without wireless hardware.
            WIFI_SSID = "Xyldara-Lab"
            WIFI_PASS = "xyldara-wifi-pass"
            WIFI_SCAN_BUTTON = (648, 569)          # Scan button, no message bar
            WIFI_ROW_SCROLLED = (640, 562)         # SSID row scrolled into view
            WIFI_PASSWORD_FIELD = (499, 530)       # password field in the join form
            WIFI_CONNECT_BUTTON = (666, 530)       # Connect button in the join form
            WIFI_MSG_BOX = (360, 240, 1105, 285)   # fixed result-message bar

            def wlan0_device(snap: dict | None) -> dict | None:
                for dev in (snap or {}).get("devices", []):
                    if dev.get("device") == "wlan0":
                        return dev
                return None

            def wifi_entry(snap: dict | None) -> dict | None:
                for net in (snap or {}).get("wifi", []):
                    if net.get("ssid") == WIFI_SSID:
                        return net
                return None

            def wifi_joined(snap: dict) -> bool:
                dev = wlan0_device(snap)
                return (
                    dev is not None
                    and dev.get("state") == "connected"
                    and dev.get("connection") == WIFI_SSID
                    and any(str(addr).startswith("192.168.60.") for addr in dev.get("ip4", []))
                )

            def nmcli_matching(needle: str) -> bool:
                out = run_cmd("echo; pgrep -a -x nmcli 2>/dev/null | grep -c '" + needle + "'; echo XYLDARA_END",
                              "XYLDARA_END", timeout=6.0)
                match = re.search(r"^(\d+)[ \t]*\r?$", out, re.M)
                return bool(match and int(match.group(1)) > 0)

            def wait_nmcli_gone(needle: str, timeout: float) -> bool:
                deadline = time.monotonic() + timeout
                time.sleep(0.7)
                while time.monotonic() < deadline:
                    if not nmcli_matching(needle):
                        return True
                    time.sleep(0.8)
                return not nmcli_matching(needle)

            wifi_list_ppm = artifacts / "xyldara-control-wifi-list.ppm"
            wifi_list_png = artifacts / "xyldara-control-wifi-list.png"
            wifi_scan_ppm = artifacts / "xyldara-control-wifi-scan.ppm"
            wifi_scan_png = artifacts / "xyldara-control-wifi-scan.png"
            scan_ok = False
            scan_detail = "dock Files check not passed"
            wifi_sim_started = False
            wifi_settings_open = False
            if dock_files_ok:
                sim_out = run_cmd("/usr/local/bin/xyldara-wifi-sim start", "xyldara-wifi-sim: ready", timeout=20.0)
                wifi_sim_started = f"xyldara-wifi-sim: ready ssid={WIFI_SSID}" in sim_out
                scan_detail = "xyldara-wifi-sim did not start the simulated access point"
                ready_ok = False
                if wifi_sim_started:
                    ready_ok, _ = wait_network(
                        lambda n: n.get("has_wifi") is True and wlan0_device(n) is not None, 25.0)
                    scan_detail = "NetworkManager did not see the wlan0 Wi-Fi device"
                if ready_ok:
                    qmp_mouse(595, 749)  # Settings button in the dock
                    wifi_settings_open = wait_proc("xyldara-control", 8.0)
                    scan_detail = "dock Settings click did not start xyldara-control"
                    if wifi_settings_open:
                        time.sleep(1.8)
                        qmp_mouse(236, 292)  # Network row in the Settings sidebar
                        time.sleep(1.6)
                        # NM scans on its own when wlan0 appears; the Scan
                        # button runs a rescan through nmcli.
                        wait_network(lambda n: wifi_entry(n) is not None, 12.0)
                        if qmp_screendump(str(wifi_list_ppm)) and wifi_list_ppm.is_file():
                            ppm_to_png(wifi_list_ppm, wifi_list_png)
                            qmp_mouse(*WIFI_SCAN_BUTTON)  # Scan in the Wi-Fi card
                            scan_finished = wait_nmcli_gone("rescan yes", 20.0)
                            if scan_finished:
                                time.sleep(1.3)  # UI update after the scan
                            scan_snap = get_network_json()
                            if qmp_screendump(str(wifi_scan_ppm)) and wifi_scan_ppm.is_file():
                                ppm_to_png(wifi_scan_ppm, wifi_scan_png)
                                entry = wifi_entry(scan_snap)
                                green = color_pixels(wifi_scan_ppm, *WIFI_MSG_BOX, "green")
                                diff = ppm_diff_ratio(wifi_list_ppm, wifi_scan_ppm)
                                scan_ok = (
                                    scan_finished and entry is not None
                                    and 0 < int(entry.get("signal", 0)) <= 100
                                    and "WPA" in str(entry.get("security", "")).upper()
                                    and green >= 20 and diff >= 0.01
                                    and wifi_scan_png.stat().st_size > 8000
                                )
                                if entry is not None:
                                    scan_detail = (
                                        f"Scan click -> '{WIFI_SSID}' listed (signal {entry.get('signal')}%, "
                                        f"security {entry.get('security')}), green result-message pixels "
                                        f"{green}, UI diff {diff:.1%} vs before the scan")
                                else:
                                    scan_detail = (
                                        f"Scan click did not list {WIFI_SSID} (scan finished="
                                        f"{scan_finished}, green result-message pixels {green}, "
                                        f"UI diff {diff:.1%})")
                            else:
                                scan_detail = "screendump failed after the Scan click"
                        else:
                            scan_detail = "screendump failed in the Network pane"
            check(names[50], scan_ok,
                  scan_detail if scan_ok else f"Wi-Fi Scan button failed ({scan_detail})")

            # Wi-Fi join form: scroll the list into view with the mouse wheel,
            # click the listed network, type a wrong password (rejected with an
            # error message), then the right password: NetworkManager joins the
            # simulated access point and wlan0 gets a DHCP lease from it.
            join_form_ppm = artifacts / "xyldara-control-wifi-join.ppm"
            join_form_png = artifacts / "xyldara-control-wifi-join.png"
            join_fail_ppm = artifacts / "xyldara-control-wifi-join-failed.ppm"
            join_fail_png = artifacts / "xyldara-control-wifi-join-failed.png"
            join_ok_ppm = artifacts / "xyldara-control-wifi-joined.ppm"
            join_ok_png = artifacts / "xyldara-control-wifi-joined.png"
            join_ok = False
            join_detail = "Scan check not passed"
            if scan_ok and wifi_settings_open:
                # Scroll to the bottom of the pane so the SSID row (below the
                # message bar) is in view.
                qmp_pointer(700, 450)
                qmp_wheel(4)
                time.sleep(0.8)
                scrolled_ppm = artifacts / "xyldara-control-wifi-scrolled.ppm"
                scrolled_png = artifacts / "xyldara-control-wifi-scrolled.png"
                if qmp_screendump(str(scrolled_ppm)) and scrolled_ppm.is_file():
                    ppm_to_png(scrolled_ppm, scrolled_png)
                qmp_mouse(*WIFI_ROW_SCROLLED)  # select Xyldara-Lab
                time.sleep(1.3)
                form_shot = qmp_screendump(str(join_form_ppm)) and join_form_ppm.is_file()
                form_diff = 0.0
                connect_red = 0
                if form_shot:
                    ppm_to_png(join_form_ppm, join_form_png)
                    form_diff = ppm_diff_ratio(wifi_scan_ppm, join_form_ppm)
                    connect_red = color_pixels(join_form_ppm, 620, 500, 810, 560, "red")
                join_detail = "clicking the network row did not open the join form"
                if form_shot and form_diff >= 0.01 and connect_red >= 100:
                    # Wrong password: rejected, join form stays, error message.
                    qmp_mouse(*WIFI_PASSWORD_FIELD)
                    time.sleep(0.4)
                    qmp_type("wrongpass")
                    time.sleep(0.3)
                    qmp_mouse(*WIFI_CONNECT_BUTTON)
                    wrong_done = wait_nmcli_gone("wifi connect", 40.0)
                    time.sleep(1.0)
                    fail_snap = get_network_json()
                    fail_shot = qmp_screendump(str(join_fail_ppm)) and join_fail_ppm.is_file()
                    fail_red = 0
                    fail_ok = False
                    fail_dev = wlan0_device(fail_snap)
                    if fail_shot:
                        ppm_to_png(join_fail_ppm, join_fail_png)
                        fail_red = color_pixels(join_fail_ppm, *WIFI_MSG_BOX, "red")
                        fail_ok = (
                            wrong_done and fail_dev is not None
                            and fail_dev.get("state") == "disconnected"
                            and fail_dev.get("connection") != WIFI_SSID
                            and fail_red >= 20
                        )
                    join_detail = (
                        f"network row click -> join form (diff {form_diff:.1%}, Connect button pixels "
                        f"{connect_red}); wrong password -> nmcli finished={wrong_done}, wlan0 state "
                        f"{fail_dev.get('state') if fail_dev else 'missing'}, red message pixels {fail_red}")
                    if fail_ok:
                        # Correct password: clear the field, type, Connect.
                        qmp_mouse(*WIFI_PASSWORD_FIELD)
                        time.sleep(0.4)
                        qmp_key("end")
                        for _ in range(len("wrongpass")):
                            qmp_key("backspace")
                            time.sleep(0.05)
                        qmp_type(WIFI_PASS)
                        time.sleep(0.3)
                        qmp_mouse(*WIFI_CONNECT_BUTTON)
                        right_done = wait_nmcli_gone("wifi connect", 40.0)
                        joined_ok = False
                        joined_snap = None
                        if right_done:
                            joined_ok, joined_snap = wait_network(wifi_joined, 12.0)
                        joined_green = 0
                        joined_diff = 0.0
                        joined_shot = qmp_screendump(str(join_ok_ppm)) and join_ok_ppm.is_file()
                        join_dev = wlan0_device(joined_snap)
                        join_net = wifi_entry(joined_snap)
                        if joined_shot:
                            ppm_to_png(join_ok_ppm, join_ok_png)
                            joined_diff = ppm_diff_ratio(join_form_ppm, join_ok_ppm)
                            joined_green = color_pixels(join_ok_ppm, *WIFI_MSG_BOX, "green")
                        join_ok = (
                            right_done and joined_ok and joined_shot
                            and join_dev is not None and join_dev.get("connection") == WIFI_SSID
                            and join_net is not None and join_net.get("in_use") is True
                            and joined_green >= 20 and joined_diff >= 0.01
                            and join_ok_png.stat().st_size > 8000
                        )
                        join_detail += (
                            f"; correct password -> nmcli finished={right_done}, wlan0 "
                            f"{join_dev.get('state') if join_dev else 'missing'} as "
                            f"'{join_dev.get('connection') if join_dev else ''}' ip4 "
                            f"{join_dev.get('ip4') if join_dev else []}, wifi in_use="
                            f"{join_net.get('in_use') if join_net else None}, green message pixels "
                            f"{joined_green}, UI diff {joined_diff:.1%}")
            check(names[51], join_ok,
                  join_detail if join_ok else f"Wi-Fi join form failed ({join_detail})")

            # Audio pane: mouse clicks on Volume down, Volume up, and Mute
            # change the default output sink through WirePlumber (wpctl) and
            # the pane redraws (level meter, percentage, Muted state).
            # Coordinates on the 1280x800 screen: Audio row in the Settings
            # sidebar (236, 340); the three buttons in the volume card.
            AUDIO_ROW = (236, 340)
            AUDIO_VOLUME_DOWN = (420, 316)
            AUDIO_VOLUME_UP = (522, 316)
            AUDIO_MUTE = (627, 314)
            AUDIO_CARD_BOX = (345, 238, 1125, 370)    # volume card (green meter fill only)
            AUDIO_STATE_BOX = (950, 245, 1112, 292)   # "40%" / "Muted" state text
            # Remaining Settings panes and the header Refresh button. Sidebar
            # rows are 46 px apart (System 202 ... Display 386); the selected
            # row shows a red 3x18 px accent bar at x 154-156.
            REFRESH_BUTTON = (1072, 136)
            TIMESTAMP_BOX = (905, 124, 1020, 148)   # "Updated HH:MM:SS"

            # The serial shell has no session environment, so point wpctl at
            # the PipeWire socket of the running desktop session.
            WPCTL_ENV = (
                'for d in /run/user/0 /run/xyldara-session; do '
                '[ -S "$d/pipewire-0" ] && export XDG_RUNTIME_DIR="$d"; done; ')

            def pane_accent(ppm_path: Path, row_y: int) -> int:
                return color_pixels(ppm_path, 152, row_y - 11, 158, row_y + 11, "red")

            def sink_state() -> tuple[float, bool] | None:
                out = run_cmd(
                    "echo; " + WPCTL_ENV + "wpctl get-volume @DEFAULT_AUDIO_SINK@; echo rc=$?; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                plain = strip_ansi(out)
                m = re.search(r"Volume:\s*([0-9]+(?:\.[0-9]+)?)", plain)
                if not m or not has_output_line(plain, "rc=0"):
                    return None
                return float(m.group(1)), "[MUTED]" in plain

            def set_sink_volume(value: float) -> bool:
                out = run_cmd(
                    "echo; " + WPCTL_ENV
                    + f"wpctl set-volume @DEFAULT_AUDIO_SINK@ {value:.2f}; echo rc=$?; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                return has_output_line(strip_ansi(out), "rc=0")

            audio_pane_ppm = artifacts / "xyldara-control-audio-pane.ppm"
            audio_pane_png = artifacts / "xyldara-control-audio-pane.png"
            audio_down_ppm = artifacts / "xyldara-control-audio-volume-down.ppm"
            audio_down_png = artifacts / "xyldara-control-audio-volume-down.png"
            audio_up_ppm = artifacts / "xyldara-control-audio-volume-up.ppm"
            audio_up_png = artifacts / "xyldara-control-audio-volume-up.png"
            audio_mute_ppm = artifacts / "xyldara-control-audio-muted.ppm"
            audio_mute_png = artifacts / "xyldara-control-audio-muted.png"
            audio_unmute_ppm = artifacts / "xyldara-control-audio-unmuted.ppm"
            audio_unmute_png = artifacts / "xyldara-control-audio-unmuted.png"

            def audio_shot(ppm: Path, png: Path) -> bool:
                shot_ok = qmp_screendump(str(ppm)) and ppm.is_file()
                if shot_ok:
                    ppm_to_png(ppm, png)
                return shot_ok

            volume_ok = False
            volume_detail = "Settings window was not open"
            mute_ok = False
            mute_detail = "Audio pane volume check not passed"
            if wifi_settings_open and proc_running("xyldara-control"):
                qmp_mouse(*AUDIO_ROW)  # Audio row in the Settings sidebar
                time.sleep(1.3)
                pane_shot = audio_shot(audio_pane_ppm, audio_pane_png)
                volume_detail = "screendump failed in the Audio pane"
                if pane_shot and audio_pane_png.stat().st_size > 8000:
                    status0 = sink_state()
                    if status0 is None:
                        volume_detail = (
                            "wpctl get-volume @DEFAULT_AUDIO_SINK@ failed after opening the Audio pane")
                    else:
                        v0, _ = status0
                        # Choose the first button so the first click has room
                        # to move (the HDA sink usually starts at 40-100%).
                        first = "up" if v0 < 0.10 else "down"
                        first_pt = AUDIO_VOLUME_UP if first == "up" else AUDIO_VOLUME_DOWN
                        second_pt = AUDIO_VOLUME_DOWN if first == "up" else AUDIO_VOLUME_UP
                        step = 0.05 if first == "up" else -0.05
                        expect1 = round(min(1.0, max(0.0, v0 + step)), 2)
                        expect2 = round(v0, 2)
                        first_ppm, first_png = ((audio_up_ppm, audio_up_png) if first == "up"
                                                else (audio_down_ppm, audio_down_png))
                        second_ppm, second_png = ((audio_down_ppm, audio_down_png) if first == "up"
                                                  else (audio_up_ppm, audio_up_png))
                        green0 = color_pixels(audio_pane_ppm, *AUDIO_CARD_BOX, "green")

                        qmp_mouse(*first_pt)
                        time.sleep(1.2)
                        s1 = sink_state()
                        shot1 = audio_shot(first_ppm, first_png)
                        qmp_mouse(*second_pt)
                        time.sleep(1.2)
                        s2 = sink_state()
                        shot2 = audio_shot(second_ppm, second_png)

                        green1 = color_pixels(first_ppm, *AUDIO_CARD_BOX, "green") if shot1 else -1
                        green2 = color_pixels(second_ppm, *AUDIO_CARD_BOX, "green") if shot2 else -1
                        diff1 = ppm_diff_ratio(audio_pane_ppm, first_ppm) if shot1 else 0.0
                        diff2 = (ppm_diff_ratio(first_ppm, second_ppm) if (shot1 and shot2) else 0.0)
                        # A 5% step moves the ~730 px meter fill by about 36 px
                        # (about 290 fill pixels); allow for rounding.
                        if first == "down":
                            meter_ok = green0 - green1 >= 120 and abs(green2 - green0) <= 90
                        else:
                            meter_ok = green1 - green0 >= 120 and abs(green2 - green0) <= 90
                        volume_ok = (
                            s1 is not None and s2 is not None
                            and abs(s1[0] - expect1) <= 0.011
                            and abs(s2[0] - expect2) <= 0.011
                            and shot1 and shot2 and meter_ok
                            and diff1 >= 0.0002 and diff2 >= 0.0002
                            and first_png.stat().st_size > 8000
                            and second_png.stat().st_size > 8000
                        )
                        first_name = "Volume up" if first == "up" else "Volume down"
                        second_name = "Volume down" if first == "up" else "Volume up"
                        volume_detail = (
                            f"Audio pane opened; wpctl volume {v0:.2f} -> click {first_name} -> "
                            f"{s1[0] if s1 else 'n/a'} (expected {expect1:.2f}), click {second_name} -> "
                            f"{s2[0] if s2 else 'n/a'} (expected {expect2:.2f}); meter green pixels "
                            f"{green0} -> {green1} -> {green2}, UI diff {diff1:.2%} then {diff2:.2%}")
                else:
                    volume_detail = "Audio pane screenshot missing or blank"
            check(names[52], volume_ok,
                  volume_detail if volume_ok else f"Audio pane volume buttons failed ({volume_detail})")

            if volume_ok:
                vol_state = sink_state()
                mute_detail = "wpctl get-volume failed before the Mute click"
                if vol_state is not None:
                    mv0, mm0 = vol_state
                    # First click toggles the current state; the second click
                    # puts it back. Name the shots after the state they show.
                    state1_muted = not mm0
                    mute1_ppm, mute1_png = ((audio_mute_ppm, audio_mute_png) if state1_muted
                                            else (audio_unmute_ppm, audio_unmute_png))
                    mute2_ppm, mute2_png = ((audio_unmute_ppm, audio_unmute_png) if state1_muted
                                            else (audio_mute_ppm, audio_mute_png))
                    qmp_mouse(*AUDIO_MUTE)  # Mute / Unmute
                    time.sleep(1.2)
                    sm1 = sink_state()
                    shot_m1 = audio_shot(mute1_ppm, mute1_png)
                    qmp_mouse(*AUDIO_MUTE)  # back to the starting state
                    time.sleep(1.2)
                    sm2 = sink_state()
                    shot_m2 = audio_shot(mute2_ppm, mute2_png)

                    m1 = sm1[1] if sm1 is not None else None
                    m2 = sm2[1] if sm2 is not None else None
                    green_m1 = color_pixels(mute1_ppm, *AUDIO_CARD_BOX, "green") if shot_m1 else -1
                    green_m2 = color_pixels(mute2_ppm, *AUDIO_CARD_BOX, "green") if shot_m2 else -1
                    red_m1 = color_pixels(mute1_ppm, *AUDIO_STATE_BOX, "red") if shot_m1 else -1
                    red_m2 = color_pixels(mute2_ppm, *AUDIO_STATE_BOX, "red") if shot_m2 else -1
                    diff_m = ppm_diff_ratio(mute1_ppm, mute2_ppm) if (shot_m1 and shot_m2) else 0.0
                    if state1_muted:
                        # Muted: grey meter (no green fill), red "Muted" text.
                        look_ok = (green_m1 <= 5 and red_m1 >= 10
                                   and (mv0 <= 0.05 or green_m2 >= 400) and red_m2 <= 2)
                    else:
                        # Unmuted: green meter fill, no red "Muted" text.
                        look_ok = (red_m1 <= 2 and (mv0 <= 0.05 or green_m1 >= 400)
                                   and green_m2 <= 5 and red_m2 >= 10)
                    mute_ok = (
                        sm1 is not None and sm2 is not None
                        and m1 == (not mm0) and m2 == mm0
                        and abs(sm1[0] - mv0) <= 0.011 and abs(sm2[0] - mv0) <= 0.011
                        and shot_m1 and shot_m2 and look_ok and diff_m >= 0.0002
                        and mute1_png.stat().st_size > 8000
                        and mute2_png.stat().st_size > 8000
                    )
                    mute_detail = (
                        f"wpctl muted {mm0} -> click Mute -> muted {m1}, click again -> muted {m2}; "
                        f"volume {mv0:.2f} kept ({sm1[0] if sm1 else 'n/a'} / {sm2[0] if sm2 else 'n/a'}); "
                        f"card green pixels {green_m1} / {green_m2}, state-text red pixels {red_m1} / "
                        f"{red_m2}, UI diff {diff_m:.2%}")
            check(names[53], mute_ok,
                  mute_detail if mute_ok else f"Audio pane Mute button failed ({mute_detail})")

            # Output-device picker: the emulated machine has one HDA output,
            # so the test adds a second real PipeWire sink: a null sink
            # created with pw-cli from the serial shell (object.linger=true,
            # so the node stays after the short-lived pw-cli process). A mouse
            # click on Refresh in the Settings header re-reads the Audio pane,
            # which must list both outputs; a mouse click on the new row must
            # make it the default output through WirePlumber (wpctl
            # set-default), checked with wpctl and `xyldara-control --audio-json`;
            # a mouse click on the Built-in Audio row must make the HDA sink
            # the default again, and `pw-cli destroy` must remove the null sink.
            # Coordinates on the 1280x800 screen: the two output rows in the
            # Audio card (card top 242; rows at y 364-403 and 410-449).
            AUDIO_OUTPUT_ROW1 = (760, 383)   # Built-in Audio Analog Stereo
            AUDIO_OUTPUT_ROW2 = (760, 430)   # Xyldara Lab Output (added by the test)
            AUDIO_ROW1_BOX = (360, 366, 1110, 401)
            AUDIO_ROW2_BOX = (360, 412, 1110, 447)
            # Title line of the second output row. The old full-row box also
            # covers the INPUT VOLUME heading once the row list shrinks.
            AUDIO_ROW2_TITLE_BOX = (368, 412, 640, 430)
            # pw-cli does not return after the command, so timeout ends it
            # (rc 124); the node lingers because object.linger=true.
            NULL_SINK_CMD = (
                "timeout 3 pw-cli create-node adapter '{ factory.name=support.null-audio-sink "
                "node.name=xyldara_lab_output node.description=\"Xyldara Lab Output\" "
                "media.class=Audio/Sink object.linger=true audio.position=[FL FR] }' "
                ">/tmp/xyldara-lab-output.log 2>&1")

            def get_audio_json() -> dict | None:
                out = run_cmd(
                    "echo; " + WPCTL_ENV + "xyldara-control --audio-json; echo XYLDARA_END",
                    "XYLDARA_END", timeout=15.0)
                data = extract_json(strip_ansi(out))
                return data if isinstance(data, dict) else None

            def default_sink_name() -> str:
                out = run_cmd(
                    "echo; " + WPCTL_ENV + "wpctl inspect @DEFAULT_AUDIO_SINK@ 2>/dev/null; "
                    "echo rc=$?; echo XYLDARA_END", "XYLDARA_END", timeout=10.0)
                plain = strip_ansi(out)
                if not has_output_line(plain, "rc=0"):
                    return ""
                m = re.search(r'node\.name\s*=\s*"([^"]+)"', plain)
                return m.group(1) if m else ""

            def output_rows(data: dict | None) -> list[tuple[str, str, bool, int]]:
                if not data:
                    return []
                rows_out: list[tuple[str, str, bool, int]] = []
                for item in (data.get("outputs") or []):
                    if isinstance(item, dict):
                        rows_out.append((str(item.get("name", "")),
                                         str(item.get("description", "")),
                                         bool(item.get("is_default")),
                                         int(item.get("id", 0))))
                return rows_out

            picker_ok = False
            picker_detail = "Audio pane Mute check not passed"
            if mute_ok and proc_running("xyldara-control"):
                outputs_ppm = artifacts / "xyldara-control-audio-outputs.ppm"
                outputs_png = artifacts / "xyldara-control-audio-outputs.png"
                picked_ppm = artifacts / "xyldara-control-audio-output-picked.ppm"
                picked_png = artifacts / "xyldara-control-audio-output-picked.png"
                back_ppm = artifacts / "xyldara-control-audio-output-back.ppm"
                back_png = artifacts / "xyldara-control-audio-output-back.png"
                before_default = default_sink_name()
                before_json = get_audio_json()
                rows_before = output_rows(before_json)
                if not before_default or len(rows_before) != 1 or not rows_before[0][2]:
                    picker_detail = (
                        f"Audio pane was not on the single built-in output before the picker check "
                        f"(default={before_default!r}, outputs={rows_before})")
                else:
                    run_cmd(
                        "echo; " + WPCTL_ENV + NULL_SINK_CMD
                        + "; sleep 2; echo XYLDARA_END",
                        "XYLDARA_END", timeout=14.0)
                    # No click: the Audio pane's hot-plug watch (1.5 s timer)
                    # must list the new sink by itself.
                    time.sleep(3.6)
                    shot1 = audio_shot(outputs_ppm, outputs_png)
                    after_load = get_audio_json()
                    default_list = default_sink_name()
                    rows_list = output_rows(after_load)
                    lab_rows = [r for r in rows_list if r[0] == "xyldara_lab_output"]
                    builtin_rows = [r for r in rows_list if r[0] == before_default]
                    list_ok = (
                        after_load is not None and after_load.get("available") is True
                        and after_load.get("sink") == before_default
                        and default_list == before_default
                        and len(rows_list) == 2 and len(lab_rows) == 1 and len(builtin_rows) == 1
                        and rows_list[0][0] == before_default
                        and rows_list[1][0] == "xyldara_lab_output"
                        and lab_rows[0][1] == "Xyldara Lab Output"
                        and builtin_rows[0][2] is True and lab_rows[0][2] is False
                        and builtin_rows[0][3] != 0 and lab_rows[0][3] != 0
                    )
                    green_r1_0 = color_pixels(outputs_ppm, *AUDIO_ROW1_BOX, "green") if shot1 else -1
                    green_r2_0 = color_pixels(outputs_ppm, *AUDIO_ROW2_BOX, "green") if shot1 else -1
                    if not (list_ok and shot1 and green_r1_0 >= 20 and green_r2_0 <= 4):
                        picker_detail = (
                            f"output list after hot-plug wait: outputs={rows_list}, "
                            f"default={default_list!r}, badge green row1={green_r1_0} "
                            f"row2={green_r2_0}, shot={shot1}")
                    else:
                        qmp_mouse(*AUDIO_OUTPUT_ROW2)  # Xyldara Lab Output row
                        time.sleep(1.7)
                        default1 = default_sink_name()
                        picked_json = get_audio_json()
                        rows_picked = output_rows(picked_json)
                        shot2 = audio_shot(picked_ppm, picked_png)
                        green_r1_1 = color_pixels(picked_ppm, *AUDIO_ROW1_BOX, "green") if shot2 else -1
                        green_r2_1 = color_pixels(picked_ppm, *AUDIO_ROW2_BOX, "green") if shot2 else -1
                        diff1 = ppm_diff_ratio(outputs_ppm, picked_ppm) if (shot1 and shot2) else 0.0
                        picked_ok = (
                            default1 == "xyldara_lab_output"
                            and picked_json is not None and picked_json.get("available") is True
                            and picked_json.get("sink") == "xyldara_lab_output"
                            and any(r[0] == "xyldara_lab_output" and r[2] is True for r in rows_picked)
                            and any(r[0] == before_default and r[2] is False for r in rows_picked)
                            and shot2 and green_r2_1 >= 20 and green_r1_1 <= 4
                            and diff1 >= 0.0004 and picked_png.stat().st_size > 8000
                        )
                        if not picked_ok:
                            picker_detail = (
                                f"click on the Xyldara Lab Output row: default sink {default1!r} "
                                f"(expected 'xyldara_lab_output'), outputs={rows_picked}, "
                                f"badge green row1={green_r1_1} row2={green_r2_1}, UI diff {diff1:.2%}")
                        else:
                            qmp_mouse(*AUDIO_OUTPUT_ROW1)  # Built-in Audio row
                            time.sleep(1.7)
                            default2 = default_sink_name()
                            back_json = get_audio_json()
                            rows_back = output_rows(back_json)
                            shot3 = audio_shot(back_ppm, back_png)
                            green_r1_2 = color_pixels(back_ppm, *AUDIO_ROW1_BOX, "green") if shot3 else -1
                            green_r2_2 = color_pixels(back_ppm, *AUDIO_ROW2_BOX, "green") if shot3 else -1
                            diff2 = ppm_diff_ratio(picked_ppm, back_ppm) if (shot2 and shot3) else 0.0
                            back_ok = (
                                default2 == before_default
                                and back_json is not None and back_json.get("available") is True
                                and back_json.get("sink") == before_default
                                and any(r[0] == before_default and r[2] is True for r in rows_back)
                                and any(r[0] == "xyldara_lab_output" and r[2] is False for r in rows_back)
                                and shot3 and green_r1_2 >= 20 and green_r2_2 <= 4
                                and diff2 >= 0.0004 and back_png.stat().st_size > 8000
                            )
                            # Remove the null sink again with pw-cli destroy
                            # (the node id comes from the app's output list).
                            lab_id = rows_list[1][3]
                            stop_out = run_cmd(
                                "echo; " + WPCTL_ENV + f"pw-cli destroy {lab_id}; echo rc=$?; "
                                "sleep 3.5; echo XYLDARA_END", "XYLDARA_END", timeout=12.0)
                            final_json = get_audio_json()
                            rows_final = output_rows(final_json)
                            gone_ppm = artifacts / "xyldara-control-audio-output-gone.ppm"
                            gone_png = artifacts / "xyldara-control-audio-output-gone.png"
                            shot4 = audio_shot(gone_ppm, gone_png)
                            bright_r2_3 = bright_pixels(back_ppm, *AUDIO_ROW2_TITLE_BOX) if shot3 else -1
                            bright_r2_4 = bright_pixels(gone_ppm, *AUDIO_ROW2_TITLE_BOX) if shot4 else -1
                            diff3 = ppm_diff_ratio(back_ppm, gone_ppm) if (shot3 and shot4) else 0.0
                            stop_ok = (
                                has_output_line(strip_ansi(stop_out), "rc=0")
                                and final_json is not None and final_json.get("available") is True
                                and final_json.get("sink") == before_default
                                and [r[0] for r in rows_final] == [before_default]
                                and shot4 and bright_r2_3 >= 100 and bright_r2_4 <= 12
                                and diff3 >= 0.0004 and gone_png.stat().st_size > 8000
                            )
                            picker_ok = back_ok and stop_ok
                            picker_detail = (
                                f"null sink xyldara_lab_output (node {lab_id}) listed automatically "
                                f"(hot-plug, no click) with the Default badge on the Built-in row (green pixels "
                                f"{green_r1_0} / {green_r2_0}); mouse click on the Xyldara Lab Output row "
                                f"-> default sink {default1!r}, volume {picked_json.get('volume') if picked_json else 'n/a'}%, "
                                f"Default badge moved (green pixels {green_r1_1} / {green_r2_1}, "
                                f"UI diff {diff1:.2%}); mouse click on the Built-in Audio row -> default "
                                f"sink {default2!r} (green pixels {green_r1_2} / {green_r2_2}, "
                                f"UI diff {diff2:.2%}); pw-cli destroy {lab_id} -> outputs={rows_final}, "
                                f"lab row bright pixels {bright_r2_3} -> {bright_r2_4} (UI diff {diff3:.2%})")
                            if not back_ok:
                                picker_detail = f"click back on the Built-in Audio row failed ({picker_detail})"
                            elif not stop_ok:
                                picker_detail = f"null sink destroy failed ({picker_detail})"
            check(names[54], picker_ok,
                  picker_detail if picker_ok else f"Audio pane output picker failed ({picker_detail})")

            # Input (default source) controls: the emulated HDA duplex codec
            # has a default source (Built-in Audio Analog Stereo). Screen
            # coordinates at scroll 0 with one output row: INPUT VOLUME card
            # buttons (426,497), (543,497), (631,497); the green meter fill is
            # in (360,455)-(1110,478).
            INPUT_VOLUME_DOWN = (426, 497)
            INPUT_VOLUME_UP = (543, 497)
            INPUT_MUTE = (631, 497)
            INPUT_METER_BOX = (360, 455, 1110, 478)
            input_ok = False
            input_detail = "output picker check not passed"

            def get_volume(target: str) -> tuple[float, bool] | None:
                out = run_cmd(
                    "echo; " + WPCTL_ENV + f"wpctl get-volume {target}; echo rc=$?; echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                plain = strip_ansi(out)
                m = re.search(r"Volume:\s*([0-9]+(?:\.[0-9]+)?)", plain)
                if not m or not has_output_line(plain, "rc=0"):
                    return None
                return float(m.group(1)), "[MUTED]" in plain

            input0_ppm = artifacts / "xyldara-control-audio-input.ppm"
            input0_png = artifacts / "xyldara-control-audio-input.png"
            input_down_ppm = artifacts / "xyldara-control-audio-input-down.ppm"
            input_down_png = artifacts / "xyldara-control-audio-input-down.png"
            input_up_ppm = artifacts / "xyldara-control-audio-input-up.ppm"
            input_up_png = artifacts / "xyldara-control-audio-input-up.png"
            input_mute_ppm = artifacts / "xyldara-control-audio-input-muted.ppm"
            input_mute_png = artifacts / "xyldara-control-audio-input-muted.png"
            input_unmute_ppm = artifacts / "xyldara-control-audio-input-unmuted.ppm"
            input_unmute_png = artifacts / "xyldara-control-audio-input-unmuted.png"
            if picker_ok and proc_running("xyldara-control"):
                qmp_mouse(*AUDIO_ROW)  # Audio row: re-open the pane at scroll 0
                time.sleep(1.4)
                in0_shot = audio_shot(input0_ppm, input0_png)
                st0 = get_volume("@DEFAULT_AUDIO_SOURCE@")
                audio_in = (get_audio_json() or {}).get("input") or {}
                if (not in0_shot or st0 is None or audio_in.get("available") is not True
                        or not str(audio_in.get("name", "")).startswith("alsa_input")):
                    input_detail = (
                        f"input card not ready (shot={in0_shot}, wpctl={st0}, input={audio_in})")
                else:
                    v0, _ = st0
                    first = "up" if v0 < 0.10 else "down"
                    step = 0.05 if first == "up" else -0.05
                    expect1 = round(min(1.0, max(0.0, v0 + step)), 2)
                    first_pt = INPUT_VOLUME_UP if first == "up" else INPUT_VOLUME_DOWN
                    second_pt = INPUT_VOLUME_DOWN if first == "up" else INPUT_VOLUME_UP
                    first_ppm, first_png = ((input_up_ppm, input_up_png) if first == "up"
                                            else (input_down_ppm, input_down_png))
                    second_ppm, second_png = ((input_down_ppm, input_down_png) if first == "up"
                                              else (input_up_ppm, input_up_png))
                    green0 = color_pixels(input0_ppm, *INPUT_METER_BOX, "green")
                    qmp_mouse(*first_pt)
                    time.sleep(1.3)
                    s1 = get_volume("@DEFAULT_AUDIO_SOURCE@")
                    shot1 = audio_shot(first_ppm, first_png)
                    qmp_mouse(*second_pt)
                    time.sleep(1.3)
                    s2 = get_volume("@DEFAULT_AUDIO_SOURCE@")
                    shot2 = audio_shot(second_ppm, second_png)
                    green1 = color_pixels(first_ppm, *INPUT_METER_BOX, "green") if shot1 else -1
                    green2 = color_pixels(second_ppm, *INPUT_METER_BOX, "green") if shot2 else -1
                    diff1 = ppm_diff_ratio(input0_ppm, first_ppm) if shot1 else 0.0
                    diff2 = ppm_diff_ratio(first_ppm, second_ppm) if (shot1 and shot2) else 0.0
                    # Mute turns the input meter grey; Unmute restores it.
                    qmp_mouse(*INPUT_MUTE)
                    time.sleep(1.3)
                    s3 = get_volume("@DEFAULT_AUDIO_SOURCE@")
                    shot3 = audio_shot(input_mute_ppm, input_mute_png)
                    qmp_mouse(*INPUT_MUTE)
                    time.sleep(1.3)
                    s4 = get_volume("@DEFAULT_AUDIO_SOURCE@")
                    shot4 = audio_shot(input_unmute_ppm, input_unmute_png)
                    green3 = color_pixels(input_mute_ppm, *INPUT_METER_BOX, "green") if shot3 else -1
                    green4 = color_pixels(input_unmute_ppm, *INPUT_METER_BOX, "green") if shot4 else -1
                    diff3 = ppm_diff_ratio(second_ppm, input_mute_ppm) if (shot2 and shot3) else 0.0
                    diff4 = ppm_diff_ratio(input_mute_ppm, input_unmute_ppm) if (shot3 and shot4) else 0.0
                    if first == "down":
                        meter_ok = green0 - green1 >= 120 and abs(green2 - green0) <= 60
                    else:
                        meter_ok = green1 - green0 >= 120 and abs(green2 - green0) <= 60
                    input_ok = (
                        s1 is not None and abs(s1[0] - expect1) <= 0.011
                        and s2 is not None and abs(s2[0] - v0) <= 0.011
                        and shot1 and shot2 and meter_ok and diff1 >= 0.0001 and diff2 >= 0.0001
                        and s3 is not None and s3[1] is True and abs(s3[0] - v0) <= 0.011
                        and s4 is not None and s4[1] is False and abs(s4[0] - v0) <= 0.011
                        and shot3 and shot4 and green3 <= 4 and abs(green4 - green0) <= 60
                        and diff3 >= 0.0002 and diff4 >= 0.0002
                        and input0_png.stat().st_size > 8000
                        and input_mute_png.stat().st_size > 8000
                        and input_unmute_png.stat().st_size > 8000
                    )
                    input_detail = (
                        f"input source {audio_in.get('name')!r}; wpctl volume {v0:.2f} -> click "
                        f"Input {'up' if first == 'up' else 'down'} -> {s1[0] if s1 else 'n/a'} "
                        f"(expected {expect1:.2f}), click {'down' if first == 'up' else 'up'} -> "
                        f"{s2[0] if s2 else 'n/a'}; meter green pixels {green0} -> {green1} -> {green2} "
                        f"(UI diff {diff1:.2%} / {diff2:.2%}); Mute click -> muted={s3[1] if s3 else 'n/a'} "
                        f"(green pixels {green3}), Unmute click -> muted={s4[1] if s4 else 'n/a'} "
                        f"(green pixels {green4}; UI diff {diff3:.2%} / {diff4:.2%})")

            # Application mixer: start a real playback stream (pw-cat playing
            # a generated 8 MiB / 48 kHz / 16-bit mono WAV of silence for
            # about 87 s). The hot-plug watch must list it under APPLICATIONS
            # within a few seconds. With one output row the 40 px stream row
            # sits at screen y 555-594 (row 496-535 in the 1000x560 layout
            # moved down by the window titlebar and up by the missing second
            # output row); its buttons sit at (921,575) Vol -, (988,575)
            # Vol +, and (1079,575) Mute / (1065,575) Unmute.
            APPS_VOL_DOWN = (921, 575)
            APPS_VOL_UP = (988, 575)
            APPS_MUTE = (1079, 575)
            APPS_UNMUTE = (1065, 575)
            APPS_ROW_BOX = (360, 553, 1110, 596)
            apps_ok = False
            apps_detail = "input check not passed"
            apps0_ppm = artifacts / "xyldara-control-audio-app.ppm"
            apps0_png = artifacts / "xyldara-control-audio-app.png"
            apps_down_ppm = artifacts / "xyldara-control-audio-app-down.ppm"
            apps_down_png = artifacts / "xyldara-control-audio-app-down.png"
            apps_up_ppm = artifacts / "xyldara-control-audio-app-up.ppm"
            apps_up_png = artifacts / "xyldara-control-audio-app-up.png"
            apps_mute_ppm = artifacts / "xyldara-control-audio-app-muted.ppm"
            apps_mute_png = artifacts / "xyldara-control-audio-app-muted.png"
            apps_unmute_ppm = artifacts / "xyldara-control-audio-app-unmuted.ppm"
            apps_unmute_png = artifacts / "xyldara-control-audio-app-unmuted.png"
            apps_empty_ppm = artifacts / "xyldara-control-audio-app-gone.ppm"
            apps_empty_png = artifacts / "xyldara-control-audio-app-gone.png"
            if input_ok and proc_running("xyldara-control"):
                run_cmd(
                    "echo; " + WPCTL_ENV + "printf 'RIFF\\x24\\x00\\x80\\x00WAVEfmt \\x10\\x00\\x00\\x00\\x01\\x00\\x01\\x00"
                    "\\x80\\xbb\\x00\\x00\\x00\\x77\\x01\\x00\\x02\\x00\\x10\\x00"
                    "data\\x00\\x00\\x80\\x00' > /tmp/xyldara-tone.wav; "
                    "head -c 8388608 /dev/zero >> /tmp/xyldara-tone.wav; "
                    "(timeout 80 pw-cat -p /tmp/xyldara-tone.wav >/tmp/xyldara-tone.log 2>&1 &); echo XYLDARA_END",
                    "XYLDARA_END", timeout=10.0)
                stream = None
                for _ in range(6):
                    time.sleep(1.2)
                    cand = [s for s in ((get_audio_json() or {}).get("streams") or [])
                            if isinstance(s, dict) and "pw-cat" in str(s.get("app", "")).lower()]
                    if cand:
                        stream = cand[0]
                        break
                if not stream or int(stream.get("id", 0)) == 0:
                    apps_detail = f"pw-cat playback stream not listed in APPLICATIONS (stream={stream})"
                else:
                    sid = int(stream["id"])
                    time.sleep(1.2)
                    app_shot0 = audio_shot(apps0_ppm, apps0_png)
                    bright0 = bright_pixels(apps0_ppm, *APPS_ROW_BOX) if app_shot0 else -1
                    appear_diff = (ppm_diff_ratio(input_unmute_ppm, apps0_ppm)
                                   if (app_shot0 and input_unmute_ppm.is_file()) else 0.0)
                    sv0 = get_volume(str(sid))
                    if not app_shot0 or sv0 is None or bright0 < 60 or appear_diff < 0.0004:
                        apps_detail = (
                            f"applications row not shown (stream id {sid}, shot={app_shot0}, "
                            f"bright pixels {bright0}, diff {appear_diff:.2%}, wpctl={sv0})")
                    else:
                        v0, _ = sv0
                        first = "up" if v0 < 0.10 else "down"
                        step = 0.05 if first == "up" else -0.05
                        expect1 = round(min(1.0, max(0.0, v0 + step)), 2)
                        first_pt = APPS_VOL_UP if first == "up" else APPS_VOL_DOWN
                        second_pt = APPS_VOL_DOWN if first == "up" else APPS_VOL_UP
                        first_ppm, first_png = ((apps_up_ppm, apps_up_png) if first == "up"
                                                else (apps_down_ppm, apps_down_png))
                        second_ppm, second_png = ((apps_down_ppm, apps_down_png) if first == "up"
                                                  else (apps_up_ppm, apps_up_png))
                        qmp_mouse(*first_pt)
                        time.sleep(1.3)
                        sv1 = get_volume(str(sid))
                        shot1 = audio_shot(first_ppm, first_png)
                        qmp_mouse(*second_pt)
                        time.sleep(1.3)
                        sv2 = get_volume(str(sid))
                        shot2 = audio_shot(second_ppm, second_png)
                        diff1 = ppm_diff_ratio(apps0_ppm, first_ppm) if shot1 else 0.0
                        diff2 = ppm_diff_ratio(first_ppm, second_ppm) if (shot1 and shot2) else 0.0
                        qmp_mouse(*APPS_MUTE)
                        time.sleep(1.3)
                        sv3 = get_volume(str(sid))
                        shot3 = audio_shot(apps_mute_ppm, apps_mute_png)
                        qmp_mouse(*APPS_UNMUTE)
                        time.sleep(1.3)
                        sv4 = get_volume(str(sid))
                        shot4 = audio_shot(apps_unmute_ppm, apps_unmute_png)
                        diff3 = ppm_diff_ratio(second_ppm, apps_mute_ppm) if (shot2 and shot3) else 0.0
                        diff4 = ppm_diff_ratio(apps_mute_ppm, apps_unmute_ppm) if (shot3 and shot4) else 0.0
                        # Stop the stream; the hot-plug watch drops the row.
                        run_cmd("echo; pkill -x pw-cat; sleep 3.6; echo XYLDARA_END", "XYLDARA_END", timeout=10.0)
                        json_after = get_audio_json() or {}
                        streams_after = [s for s in (json_after.get("streams") or [])
                                         if isinstance(s, dict)]
                        empty_shot = audio_shot(apps_empty_ppm, apps_empty_png)
                        gone_diff = (ppm_diff_ratio(apps0_ppm, apps_empty_ppm)
                                     if (app_shot0 and empty_shot) else 0.0)
                        apps_ok = (
                            sv1 is not None and abs(sv1[0] - expect1) <= 0.011
                            and sv2 is not None and abs(sv2[0] - v0) <= 0.011
                            and shot1 and shot2 and diff1 >= 0.0001 and diff2 >= 0.0001
                            and sv3 is not None and sv3[1] is True and abs(sv3[0] - v0) <= 0.011
                            and sv4 is not None and sv4[1] is False and abs(sv4[0] - v0) <= 0.011
                            and shot3 and shot4 and diff3 >= 0.0002 and diff4 >= 0.0002
                            and streams_after == [] and empty_shot and gone_diff >= 0.0004
                            and apps_unmute_png.stat().st_size > 8000
                            and apps_empty_png.stat().st_size > 8000
                        )
                        apps_detail = (
                            f"pw-cat stream (node {sid}, app {stream.get('app')!r}) listed under "
                            f"APPLICATIONS without a click (bright pixels {bright0}, UI diff "
                            f"{appear_diff:.2%}); Vol {'up' if first == 'up' else 'down'} click -> "
                            f"{sv1[0] if sv1 else 'n/a'} (expected {expect1:.2f}), back -> "
                            f"{sv2[0] if sv2 else 'n/a'}; Mute click -> muted={sv3[1] if sv3 else 'n/a'}, "
                            f"Unmute click -> muted={sv4[1] if sv4 else 'n/a'}; after pkill the list is "
                            f"empty again and the UI diff vs the listed row is {gone_diff:.2%}")
            check(names[55], input_ok,
                  input_detail if input_ok else f"Audio pane input controls failed ({input_detail})")
            check(names[56], apps_ok,
                  apps_detail if apps_ok else f"Audio pane application mixer failed ({apps_detail})")

            # Remaining Settings panes: mouse clicks on the sidebar System,
            # Hardware, and Display rows. Each click must move the red
            # selection accent to that row and redraw the pane content.
            system_ppm = artifacts / "xyldara-control-system.ppm"
            system_png = artifacts / "xyldara-control-system.png"
            hardware_ppm = artifacts / "xyldara-control-hardware.ppm"
            hardware_png = artifacts / "xyldara-control-hardware.png"
            display_ppm = artifacts / "xyldara-control-display.ppm"
            display_png = artifacts / "xyldara-control-display.png"
            pane_ref = (audio_unmute_ppm if (mute_ok and audio_unmute_ppm.is_file())
                        else (audio_pane_ppm if audio_pane_ppm.is_file() else settings_ppm))
            system_ok = hardware_ok = display_ok = False
            system_detail = "Settings window was not open"
            hardware_detail = "System pane check not passed"
            display_detail = "Hardware pane check not passed"
            region_ok = False
            region_detail = "System pane computer name check not passed"
            if wifi_settings_open and proc_running("xyldara-control"):
                def check_pane(label: str, row_y: int, prev_y: int, prev_ppm: Path,
                               ppm_path: Path, png_path: Path) -> tuple[bool, str]:
                    qmp_mouse(AUDIO_ROW[0], row_y)  # sidebar row
                    time.sleep(1.1)
                    shot_ok = audio_shot(ppm_path, png_path)
                    if not shot_ok or not ppm_path.is_file():
                        return False, f"click on the {label} row: screendump failed"
                    diff = ppm_diff_ratio(prev_ppm, ppm_path) if prev_ppm.is_file() else 0.0
                    accent = pane_accent(ppm_path, row_y)
                    prev_accent = pane_accent(ppm_path, prev_y)
                    pane_ok = (diff >= 0.01 and accent >= 30 and prev_accent <= 5
                               and png_path.stat().st_size > 8000)
                    pane_detail = (
                        f"{label} row click -> pane redrawn (screen diff {diff:.1%} vs previous pane), "
                        f"selection accent pixels {accent} on the {label} row, "
                        f"{prev_accent} on the previous row")
                    return pane_ok, pane_detail

                system_ok, system_detail = check_pane(
                    "System", 202, AUDIO_ROW[1], pane_ref, system_ppm, system_png)
                if system_ok:
                    hardware_ok, hardware_detail = check_pane(
                        "Hardware", 248, 202, system_ppm, hardware_ppm, hardware_png)
                if hardware_ok:
                    display_ok, display_detail = check_pane(
                        "Display", 386, 248, hardware_ppm, display_ppm, display_png)
            check(names[57], system_ok,
                  system_detail if system_ok else f"Settings System pane click failed ({system_detail})")

            # System pane control: COMPUTER NAME field (500,300), Apply button
            # (672,294), and the message line below the field. Applying sets
            # the hostname through hostnamectl; the CLI restores xyldara-live.
            SYSTEM_FIELD = (500, 300)
            SYSTEM_APPLY = (672, 294)
            SYSTEM_MSG_BOX = (360, 322, 900, 346)
            hostname_ppm = artifacts / "xyldara-control-system-hostname.ppm"
            hostname_png = artifacts / "xyldara-control-system-hostname.png"
            hostname_ok = False
            hostname_detail = "System pane check not passed"
            if system_ok and proc_running("xyldara-control"):
                # The pane clicks for System, Hardware, and Display were already
                # taken in order above, so the window shows Display now: click
                # the System sidebar row again to show the COMPUTER NAME card.
                qmp_mouse(AUDIO_ROW[0], 202)
                time.sleep(1.1)
                qmp_mouse(*SYSTEM_FIELD)
                time.sleep(0.5)
                qmp_key("ctrl", "a")
                time.sleep(0.25)
                qmp_type("xyldara-lab")
                time.sleep(0.5)
                qmp_mouse(*SYSTEM_APPLY)
                time.sleep(1.6)
                hs_out = run_cmd(
                    "echo; echo xyldara_host=$(cat /proc/sys/kernel/hostname); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                hs_plain = strip_ansi(hs_out)
                hs_json = extract_json(hs_plain)
                hs_host = hs_json.get("hostname") if isinstance(hs_json, dict) else "n/a"
                hs_shot = audio_shot(hostname_ppm, hostname_png)
                hs_green = color_pixels(hostname_ppm, *SYSTEM_MSG_BOX, "green") if hs_shot else -1
                hs_diff = (ppm_diff_ratio(system_ppm, hostname_ppm)
                           if (hs_shot and system_ppm.is_file()) else 0.0)
                probe_ok = has_output_line(hs_plain, "xyldara_host=xyldara-lab") and hs_host == "xyldara-lab"
                rs_out = run_cmd(
                    "echo; xyldara-control --system-action set-hostname xyldara-live; echo rc=$?; "
                    "echo xyldara_host=$(cat /proc/sys/kernel/hostname); echo XYLDARA_END",
                    "XYLDARA_END", timeout=8.0)
                rs_plain = strip_ansi(rs_out)
                restored = (has_output_line(rs_plain, "rc=0")
                            and has_output_line(rs_plain, "xyldara_host=xyldara-live"))
                hostname_ok = (
                    probe_ok and hs_shot and hs_green >= 10 and hs_diff >= 0.0005
                    and hostname_png.stat().st_size > 8000 and restored
                )
                hostname_detail = (
                    f"click field + Ctrl+A + typed 'xyldara-lab' + Apply click -> kernel hostname "
                    f"{'xyldara-lab' if probe_ok else 'not changed'}, xyldara-control --system-json hostname "
                    f"{hs_host!r}, green message pixels {hs_green}, UI diff {hs_diff:.2%}; CLI restore "
                    f"to xyldara-live: {'ok' if restored else 'failed'}")
            check(names[58], hostname_ok,
                  hostname_detail if hostname_ok else f"System pane computer name control failed ({hostname_detail})")

            # System pane regional controls: the REGIONAL card sits below the
            # COMPUTER NAME card and holds TIME ZONE chips (UTC,
            # Europe/Berlin, America/New_York, America/Chicago, Asia/Tokyo)
            # and LANGUAGE chips (C.UTF-8, English (US), Deutsch). A click
            # runs timedatectl or localectl and shows a green message in the
            # card. The CLI rejects unknown ids and restores UTC / C.UTF-8 at
            # the end.
            REGION_ZONE_BERLIN = (458, 429)
            REGION_ZONE_CHICAGO = (718, 429)
            REGION_LOCALE_DE = (614, 482)
            REGION_MSG_BOX = (360, 498, 900, 522)
            zone_ppm = artifacts / "xyldara-control-system-timezone.ppm"
            zone_png = artifacts / "xyldara-control-system-timezone.png"
            cst_ppm = artifacts / "xyldara-control-system-cst.ppm"
            cst_png = artifacts / "xyldara-control-system-cst.png"
            locale_ppm = artifacts / "xyldara-control-system-locale.ppm"
            locale_png = artifacts / "xyldara-control-system-locale.png"
            if hostname_ok and proc_running("xyldara-control"):
                # The hostname check left the System pane open: click the
                # Europe/Berlin chip in the TIME ZONE row.
                qmp_mouse(*REGION_ZONE_BERLIN)
                time.sleep(1.8)
                tz_out = run_cmd(
                    "echo; echo tz=$(timedatectl show -p Timezone --value 2>&1 | tr -d '\\n'); "
                    "echo tzname=$(date +%Z); echo tzlink=$(readlink /etc/localtime); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                tz_plain = strip_ansi(tz_out)
                tz_json = extract_json(tz_plain)
                tz_json = tz_json if isinstance(tz_json, dict) else {}
                zone_shot = audio_shot(zone_ppm, zone_png)
                zone_green = color_pixels(zone_ppm, *REGION_MSG_BOX, "green") if zone_shot else -1
                zone_diff = (ppm_diff_ratio(hostname_ppm, zone_ppm)
                             if (zone_shot and hostname_ppm.is_file()) else 0.0)
                zone_ok = (
                    zone_shot and zone_green >= 10 and zone_diff >= 0.0005
                    and zone_png.stat().st_size > 8000
                    and has_output_line(tz_plain, "tz=Europe/Berlin")
                    and (has_output_line(tz_plain, "tzname=CET")
                         or has_output_line(tz_plain, "tzname=CEST"))
                    and bool(re.search(r"^tzlink=.*zoneinfo/Europe/Berlin\r?$", tz_plain, re.M))
                    and tz_json.get("timezone") == "Europe/Berlin"
                    and tz_json.get("locale") == "C.UTF-8"
                )
                # Click the America/Chicago chip (US Central time: CST in
                # winter, CDT in summer) in the TIME ZONE row.
                qmp_mouse(*REGION_ZONE_CHICAGO)
                time.sleep(1.8)
                cst_out = run_cmd(
                    "echo; echo tz=$(timedatectl show -p Timezone --value 2>&1 | tr -d '\\n'); "
                    "echo tzname=$(date +%Z); echo tzlink=$(readlink /etc/localtime); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                cst_plain = strip_ansi(cst_out)
                cst_json = extract_json(cst_plain)
                cst_json = cst_json if isinstance(cst_json, dict) else {}
                cst_shot = audio_shot(cst_ppm, cst_png)
                cst_green = color_pixels(cst_ppm, *REGION_MSG_BOX, "green") if cst_shot else -1
                cst_diff = (ppm_diff_ratio(zone_ppm, cst_ppm)
                            if (cst_shot and zone_shot) else 0.0)
                cst_ok = (
                    cst_shot and cst_green >= 10 and cst_diff >= 0.0005
                    and cst_png.stat().st_size > 8000
                    and has_output_line(cst_plain, "tz=America/Chicago")
                    and (has_output_line(cst_plain, "tzname=CST")
                         or has_output_line(cst_plain, "tzname=CDT"))
                    and bool(re.search(r"^tzlink=.*zoneinfo/America/Chicago\r?$", cst_plain, re.M))
                    and cst_json.get("timezone") == "America/Chicago"
                    and cst_json.get("locale") == "C.UTF-8"
                )
                # Click the Deutsch chip in the LANGUAGE row.
                qmp_mouse(*REGION_LOCALE_DE)
                time.sleep(1.8)
                loc_out = run_cmd(
                    "echo; echo lang=$(grep '^LANG=' /etc/locale.conf); "
                    "echo locavail=$(locale -a 2>/dev/null | grep -ci '^de_DE'); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                loc_plain = strip_ansi(loc_out)
                loc_json = extract_json(loc_plain)
                loc_json = loc_json if isinstance(loc_json, dict) else {}
                locale_shot = audio_shot(locale_ppm, locale_png)
                locale_green = (color_pixels(locale_ppm, *REGION_MSG_BOX, "green")
                                if locale_shot else -1)
                locale_diff = (ppm_diff_ratio(cst_ppm, locale_ppm)
                               if (locale_shot and cst_shot) else 0.0)
                locale_ok = (
                    locale_shot and locale_green >= 10 and locale_diff >= 0.0005
                    and locale_png.stat().st_size > 8000
                    and has_output_line(loc_plain, "lang=LANG=de_DE.UTF-8")
                    and has_output_line(loc_plain, "locavail=1")
                    and loc_json.get("locale") == "de_DE.UTF-8"
                    and loc_json.get("timezone") == "America/Chicago"
                )
                # The CLI rejects ids outside the list and keeps the state.
                neg_out = run_cmd(
                    "echo; xyldara-control --system-action set-timezone Mars/Olympus; echo tzrc=$?; "
                    "xyldara-control --system-action set-locale xx_XX.UTF-8; echo locrc=$?; "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=15.0)
                neg_plain = strip_ansi(neg_out)
                neg_json = extract_json(neg_plain)
                neg_json = neg_json if isinstance(neg_json, dict) else {}
                neg_ok = (
                    has_output_line(neg_plain, "tzrc=1")
                    and has_output_line(neg_plain, "locrc=1")
                    and neg_json.get("timezone") == "America/Chicago"
                    and neg_json.get("locale") == "de_DE.UTF-8"
                )
                # Restore the live defaults with the CLI.
                rs_out = run_cmd(
                    "echo; xyldara-control --system-action set-locale C.UTF-8; echo locok=$?; "
                    "xyldara-control --system-action set-timezone UTC; echo tzok=$?; "
                    "echo lang=$(grep '^LANG=' /etc/locale.conf); "
                    "echo tzname=$(date +%Z); echo tzlink=$(readlink /etc/localtime); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=15.0)
                rs_plain = strip_ansi(rs_out)
                rs_json = extract_json(rs_plain)
                rs_json = rs_json if isinstance(rs_json, dict) else {}
                restored = (
                    has_output_line(rs_plain, "locok=0")
                    and has_output_line(rs_plain, "tzok=0")
                    and has_output_line(rs_plain, "lang=LANG=C.UTF-8")
                    and has_output_line(rs_plain, "tzname=UTC")
                    and bool(re.search(r"^tzlink=.*zoneinfo/UTC\r?$", rs_plain, re.M))
                    and rs_json.get("timezone") == "UTC"
                    and rs_json.get("locale") == "C.UTF-8"
                )
                region_ok = (zone_ok and cst_ok and locale_ok and neg_ok and restored)
                region_detail = (
                    f"Europe/Berlin chip click -> timedatectl tz='{tz_json.get('timezone', 'n/a')}', "
                    f"date %Z=CET/CEST, /etc/localtime links to Europe/Berlin, green message pixels "
                    f"{zone_green}, UI diff {zone_diff:.2%}; America/Chicago chip click -> "
                    f"tz='{cst_json.get('timezone', 'n/a')}', date %Z=CST/CDT, /etc/localtime links "
                    f"to America/Chicago, green message pixels {cst_green}, UI diff {cst_diff:.2%}; "
                    f"Deutsch chip click -> /etc/locale.conf LANG=de_DE.UTF-8, locale -a lists de_DE, "
                    f"JSON locale {loc_json.get('locale', 'n/a')!r}, green message pixels "
                    f"{locale_green}, UI diff {locale_diff:.2%}; CLI rejects unknown zone/locale: "
                    f"{'ok' if neg_ok else 'failed'}; CLI restore to UTC / C.UTF-8: "
                    f"{'ok' if restored else 'failed'}")
            check(names[59], region_ok,
                  region_detail if region_ok else f"System pane time zone and language controls failed ({region_detail})")

            # System pane keyboard layout: the KEYBOARD card sits below the
            # REGIONAL card with chips for English (US) and Deutsch. A click
            # runs localectl set-keymap and writes XKB_DEFAULT_LAYOUT into
            # /etc/xdg/labwc/environment (the labwc desktop layout applies to
            # new sessions). The CLI rejects unknown layouts and restores us.
            KB_CHIP_DE = (499, 591)
            KB_MSG_BOX = (360, 604, 900, 626)
            kb_ppm = artifacts / "xyldara-control-system-keyboard.ppm"
            kb_png = artifacts / "xyldara-control-system-keyboard.png"
            keyboard_ok = False
            keyboard_detail = "System pane regional check not passed"
            if region_ok and proc_running("xyldara-control"):
                qmp_mouse(*KB_CHIP_DE)
                time.sleep(1.8)
                kb_out = run_cmd(
                    "echo; echo keymap=$(grep '^KEYMAP=' /etc/vconsole.conf 2>/dev/null); "
                    "echo xkbvar=$(grep -c '^XKB_DEFAULT_LAYOUT=de$' /etc/xdg/labwc/environment 2>/dev/null); "
                    "echo kbdloc=$(localectl status 2>/dev/null | grep -i 'VC Keymap' | tr -s ' '); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                kb_plain = strip_ansi(kb_out)
                kb_json = extract_json(kb_plain)
                kb_json = kb_json if isinstance(kb_json, dict) else {}
                kb_shot = audio_shot(kb_ppm, kb_png)
                kb_green = color_pixels(kb_ppm, *KB_MSG_BOX, "green") if kb_shot else -1
                kb_diff = (ppm_diff_ratio(locale_ppm, kb_ppm)
                           if (kb_shot and locale_ppm.is_file()) else 0.0)
                kb_state_ok = (
                    has_output_line(kb_plain, "keymap=KEYMAP=de")
                    and has_output_line(kb_plain, "xkbvar=1")
                    and kb_json.get("keyboard") == "de"
                )
                # The CLI rejects a layout outside the list and keeps de.
                kb_neg_out = run_cmd(
                    "echo; xyldara-control --system-action set-keymap xx; echo kbkrc=$?; "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=10.0)
                kb_neg_plain = strip_ansi(kb_neg_out)
                kb_neg_json = extract_json(kb_neg_plain)
                kb_neg_json = kb_neg_json if isinstance(kb_neg_json, dict) else {}
                kb_neg_ok = (has_output_line(kb_neg_plain, "kbkrc=1")
                             and kb_neg_json.get("keyboard") == "de")
                # Restore the live default with the CLI.
                kb_rs_out = run_cmd(
                    "echo; xyldara-control --system-action set-keymap us; echo kbok=$?; "
                    "echo keymap=$(grep '^KEYMAP=' /etc/vconsole.conf 2>/dev/null); "
                    "echo xkbvar=$(grep -c '^XKB_DEFAULT_LAYOUT=us$' /etc/xdg/labwc/environment 2>/dev/null); "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=10.0)
                kb_rs_plain = strip_ansi(kb_rs_out)
                kb_rs_json = extract_json(kb_rs_plain)
                kb_rs_json = kb_rs_json if isinstance(kb_rs_json, dict) else {}
                kb_restored = (
                    has_output_line(kb_rs_plain, "kbok=0")
                    and has_output_line(kb_rs_plain, "keymap=KEYMAP=us")
                    and has_output_line(kb_rs_plain, "xkbvar=1")
                    and kb_rs_json.get("keyboard") == "us"
                )
                keyboard_ok = (
                    kb_shot and kb_green >= 10 and kb_diff >= 0.0005
                    and kb_png.stat().st_size > 8000
                    and kb_state_ok and kb_neg_ok and kb_restored
                )
                keyboard_detail = (
                    f"Deutsch keyboard chip click -> /etc/vconsole.conf KEYMAP=de, "
                    f"XKB_DEFAULT_LAYOUT=de in the labwc env, JSON keyboard "
                    f"{kb_json.get('keyboard', 'n/a')!r}, green message pixels {kb_green}, "
                    f"UI diff {kb_diff:.2%}; CLI rejects unknown layout: "
                    f"{'ok' if kb_neg_ok else 'failed'}; CLI restore to us: "
                    f"{'ok' if kb_restored else 'failed'}")
            check(names[60], keyboard_ok,
                  keyboard_detail if keyboard_ok else f"System pane keyboard layout control failed ({keyboard_detail})")

            # System pane network proxy: the NETWORK PROXY card sits below the
            # KEYBOARD card, below the fold; the mouse wheel scrolls the System
            # pane to it. Apply writes /etc/xyldara/proxy.conf and
            # /etc/profile.d/xyldara-proxy.sh (new login shells get http_proxy,
            # https_proxy, HTTP_PROXY, HTTPS_PROXY and no_proxy). Clear removes
            # both files.
            PROXY_SCROLL_TO = (700, 450)
            PROXY_FIELD = (495, 408)
            PROXY_APPLY = (670, 408)
            PROXY_CLEAR = (742, 408)
            PROXY_MSG_BOX = (360, 432, 900, 452)
            proxy_before_ppm = artifacts / "xyldara-control-system-proxy-before.ppm"
            proxy_before_png = artifacts / "xyldara-control-system-proxy-before.png"
            proxy_ppm = artifacts / "xyldara-control-system-proxy.ppm"
            proxy_png = artifacts / "xyldara-control-system-proxy.png"
            proxy_cleared_ppm = artifacts / "xyldara-control-system-proxy-cleared.ppm"
            proxy_cleared_png = artifacts / "xyldara-control-system-proxy-cleared.png"
            proxy_ok = False
            proxy_detail = "System pane keyboard check not passed"
            if keyboard_ok and proc_running("xyldara-control"):
                qmp_pointer(*PROXY_SCROLL_TO)
                qmp_wheel(4)
                time.sleep(0.9)
                pb_shot = audio_shot(proxy_before_ppm, proxy_before_png)
                qmp_mouse(*PROXY_FIELD)
                time.sleep(0.5)
                qmp_key("ctrl", "a")
                time.sleep(0.25)
                qmp_type("proxy.lab:8080")
                time.sleep(0.5)
                qmp_mouse(*PROXY_APPLY)
                time.sleep(1.6)
                px_out = run_cmd(
                    "echo; echo pconf=$(grep -c '^http_proxy=http://proxy.lab:8080$' /etc/xyldara/proxy.conf 2>/dev/null); "
                    "echo sconf=$(grep -c '^https_proxy=http://proxy.lab:8080$' /etc/xyldara/proxy.conf 2>/dev/null); "
                    "echo script=$(test -f /etc/profile.d/xyldara-proxy.sh && echo yes || echo no); "
                    "bash -lc 'echo envp=$http_proxy; echo envq=$https_proxy; echo envP=$HTTPS_PROXY; echo envn=$no_proxy' 2>/dev/null; "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                px_plain = strip_ansi(px_out)
                px_json = extract_json(px_plain)
                px_json = px_json if isinstance(px_json, dict) else {}
                px_shot = audio_shot(proxy_ppm, proxy_png)
                px_green = color_pixels(proxy_ppm, *PROXY_MSG_BOX, "green") if px_shot else -1
                px_diff = (ppm_diff_ratio(proxy_before_ppm, proxy_ppm)
                           if (px_shot and pb_shot) else 0.0)
                px_state_ok = (
                    has_output_line(px_plain, "pconf=1")
                    and has_output_line(px_plain, "sconf=1")
                    and has_output_line(px_plain, "script=yes")
                    and has_output_line(px_plain, "envp=http://proxy.lab:8080")
                    and has_output_line(px_plain, "envq=http://proxy.lab:8080")
                    and has_output_line(px_plain, "envP=http://proxy.lab:8080")
                    and has_output_line(px_plain, "envn=localhost,127.0.0.1,::1")
                    and px_json.get("proxy") == "http://proxy.lab:8080"
                )
                # The CLI rejects non-http(s) values and keeps the saved proxy.
                px_neg_out = run_cmd(
                    "echo; xyldara-control --system-action set-proxy ftp://proxy.lab:8080; echo pxrc1=$?; "
                    "xyldara-control --system-action set-proxy; echo pxrc2=$?; "
                    "xyldara-control --system-action set-proxy 'not a url'; echo pxrc3=$?; "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=12.0)
                px_neg_plain = strip_ansi(px_neg_out)
                px_neg_json = extract_json(px_neg_plain)
                px_neg_json = px_neg_json if isinstance(px_neg_json, dict) else {}
                px_neg_ok = (
                    has_output_line(px_neg_plain, "pxrc1=1")
                    and has_output_line(px_neg_plain, "pxrc2=1")
                    and has_output_line(px_neg_plain, "pxrc3=1")
                    and px_neg_json.get("proxy") == "http://proxy.lab:8080"
                )
                # Clear button: both files go away and new login shells have no proxy.
                qmp_mouse(*PROXY_CLEAR)
                time.sleep(1.6)
                pc_out = run_cmd(
                    "echo; echo conf=$(test -f /etc/xyldara/proxy.conf && echo yes || echo no); "
                    "echo script=$(test -f /etc/profile.d/xyldara-proxy.sh && echo yes || echo no); "
                    "bash -lc 'echo envp=[$http_proxy]; echo envn=[$no_proxy]' 2>/dev/null; "
                    "xyldara-control --system-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                pc_plain = strip_ansi(pc_out)
                pc_json = extract_json(pc_plain)
                pc_json = pc_json if isinstance(pc_json, dict) else {}
                pc_shot = audio_shot(proxy_cleared_ppm, proxy_cleared_png)
                pc_green = (color_pixels(proxy_cleared_ppm, *PROXY_MSG_BOX, "green")
                            if pc_shot else -1)
                pc_diff = (ppm_diff_ratio(proxy_ppm, proxy_cleared_ppm)
                           if (pc_shot and px_shot) else 0.0)
                pc_state_ok = (
                    has_output_line(pc_plain, "conf=no")
                    and has_output_line(pc_plain, "script=no")
                    and has_output_line(pc_plain, "envp=[]")
                    and has_output_line(pc_plain, "envn=[]")
                    and pc_json.get("proxy") == ""
                )
                proxy_ok = (
                    pb_shot and px_shot and pc_shot and px_green >= 10 and pc_green >= 10
                    and px_diff >= 0.0005 and pc_diff >= 0.0005
                    and proxy_png.stat().st_size > 8000
                    and proxy_cleared_png.stat().st_size > 8000
                    and px_state_ok and px_neg_ok and pc_state_ok
                )
                proxy_detail = (
                    f"scroll + proxy field (typed 'proxy.lab:8080') + Apply click -> "
                    f"/etc/xyldara/proxy.conf http_proxy/https_proxy set, /etc/profile.d/xyldara-proxy.sh "
                    f"present, new login shell env http_proxy={px_json.get('proxy', 'n/a')!r}, "
                    f"green message pixels {px_green}, UI diff {px_diff:.2%}; CLI rejects ftp/empty/bad: "
                    f"{'ok' if px_neg_ok else 'failed'}; Clear click -> files removed, new login shell "
                    f"proxy empty, JSON proxy {pc_json.get('proxy', 'n/a')!r}, green message pixels "
                    f"{pc_green}, UI diff {pc_diff:.2%}")
            check(names[61], proxy_ok,
                  proxy_detail if proxy_ok else f"System pane network proxy control failed ({proxy_detail})")
            check(names[62], hardware_ok,
                  hardware_detail if hardware_ok else f"Settings Hardware pane click failed ({hardware_detail})")
            check(names[63], display_ok,
                  display_detail if display_ok else f"Settings Display pane click failed ({display_detail})")

            # Display pane controls: TOP BAR CLOCK buttons (they sit below
            # the SCREEN card: button row y 558-587). Seconds button center
            # (580,572), 24-hour clock button center (442,572). The shell
            # re-reads /etc/xyldara/display.conf every 1 s, so wait ~2.3 s
            # after each click. The top bar is right-aligned: the clock text
            # sits in (1090,6)-(1172,46) just left of the date, and the
            # "Wayland · labwc" pill at its left moves when the clock text gets
            # wider (seconds add 3 characters; 12-hour adds " AM"/" PM").
            CLOCK_BOX = (1090, 6, 1172, 46)
            PILL_BOX = (900, 8, 1110, 44)
            DISPLAY_SECONDS = (580, 572)
            DISPLAY_24H = (442, 572)
            clock_on_ppm = artifacts / "xyldara-control-display-clock-seconds.ppm"
            clock_on_png = artifacts / "xyldara-control-display-clock-seconds.png"
            clock_off_ppm = artifacts / "xyldara-control-display-clock-off.ppm"
            clock_off_png = artifacts / "xyldara-control-display-clock-off.png"
            clock_12_ppm = artifacts / "xyldara-control-display-clock-12h.ppm"
            clock_12_png = artifacts / "xyldara-control-display-clock-12h.png"
            clock_24_ppm = artifacts / "xyldara-control-display-clock-24h.ppm"
            clock_24_png = artifacts / "xyldara-control-display-clock-24h.png"
            display_clock_ok = False
            display_clock_detail = "Display pane check not passed"

            def display_state() -> dict:
                # wlr-randr needs the session socket, which the serial shell lacks.
                out = run_cmd("echo; XDG_RUNTIME_DIR=/run/user/0 WAYLAND_DISPLAY=wayland-0 "
                              "xyldara-control --display-json; echo XYLDARA_END", "XYLDARA_END", timeout=8.0)
                data = extract_json(strip_ansi(out))
                return data if isinstance(data, dict) else {}

            if display_ok and proc_running("xyldara-control"):
                # The hostname check switched the window back to System: click
                # the Display sidebar row so the TOP BAR CLOCK buttons are live.
                qmp_mouse(AUDIO_ROW[0], 386)
                time.sleep(1.1)
                d0 = display_state()
                base_clock = bright_pixels(display_ppm, *CLOCK_BOX) if display_ppm.is_file() else -1
                base_pill = left_bright_x(display_ppm, *PILL_BOX) if display_ppm.is_file() else -1
                qmp_mouse(*DISPLAY_SECONDS)
                time.sleep(2.3)
                d1 = display_state()
                shot_s = audio_shot(clock_on_ppm, clock_on_png)
                clock_s = bright_pixels(clock_on_ppm, *CLOCK_BOX) if shot_s else -1
                pill_s = left_bright_x(clock_on_ppm, *PILL_BOX) if shot_s else -1
                pane_diff_s = (ppm_diff_ratio(display_ppm, clock_on_ppm)
                               if (shot_s and display_ppm.is_file()) else 0.0)
                qmp_mouse(*DISPLAY_SECONDS)
                time.sleep(2.3)
                d2 = display_state()
                shot_o = audio_shot(clock_off_ppm, clock_off_png)
                clock_o = bright_pixels(clock_off_ppm, *CLOCK_BOX) if shot_o else -1
                pill_o = left_bright_x(clock_off_ppm, *PILL_BOX) if shot_o else -1
                qmp_mouse(*DISPLAY_24H)
                time.sleep(2.3)
                d3 = display_state()
                shot_12 = audio_shot(clock_12_ppm, clock_12_png)
                clock_12 = bright_pixels(clock_12_ppm, *CLOCK_BOX) if shot_12 else -1
                pill_12 = left_bright_x(clock_12_ppm, *PILL_BOX) if shot_12 else -1
                qmp_mouse(*DISPLAY_24H)
                time.sleep(2.3)
                d4 = display_state()
                shot_24 = audio_shot(clock_24_ppm, clock_24_png)
                clock_24 = bright_pixels(clock_24_ppm, *CLOCK_BOX) if shot_24 else -1
                pill_24 = left_bright_x(clock_24_ppm, *PILL_BOX) if shot_24 else -1
                # The date text width changes with the calendar (for example
                # "Thu 31 Dec" vs "Fri 1 Jan"), which shifts the clock and the
                # Wayland pill left or right. The pill left edge and the number
                # of changed pixels in the top bar are stable signals for a
                # wider clock text (seconds or 12-hour AM/PM) across dates and
                # times of day; the fixed clock box brightness is only a sanity
                # check.
                top_changed_seconds = (changed_pixels(clock_off_ppm, clock_on_ppm, 1000, 6, 1279, 46)
                                       if (shot_s and shot_o) else -1)
                top_changed_12 = (changed_pixels(clock_24_ppm, clock_12_ppm, 1000, 6, 1279, 46)
                                  if (shot_12 and shot_24) else -1)
                display_clock_ok = (
                    d0.get("clock24") is True and d0.get("clock_seconds") is False
                    and d1.get("clock_seconds") is True and d2.get("clock_seconds") is False
                    and d3.get("clock24") is False and d4.get("clock24") is True
                    and base_clock >= 150 and base_pill >= 0
                    and clock_s >= 150 and pill_s >= 0 and pill_s <= base_pill - 15
                    and clock_o >= 150 and abs(pill_o - base_pill) <= 4
                    and clock_12 >= 150 and pill_12 >= 0 and pill_12 <= pill_o - 15
                    and clock_24 >= 150 and abs(pill_24 - base_pill) <= 4
                    and top_changed_seconds >= 60 and top_changed_12 >= 60
                    and shot_s and shot_o and shot_12 and shot_24
                    and pane_diff_s >= 0.0002
                    and clock_on_png.stat().st_size > 8000
                    and clock_off_png.stat().st_size > 8000
                    and clock_12_png.stat().st_size > 8000
                    and clock_24_png.stat().st_size > 8000
                )
                display_clock_detail = (
                    f"Display TOP BAR CLOCK: Seconds click -> clock_seconds={d1.get('clock_seconds')}, "
                    f"clock bright pixels {base_clock} -> {clock_s}, pill left x {base_pill} -> {pill_s} "
                    f"(top bar changed pixels {top_changed_seconds}, pane diff {pane_diff_s:.2%}); second "
                    f"click -> {clock_o} pixels, pill x {pill_o}; 24-hour click -> "
                    f"clock24={d3.get('clock24')} ({clock_12} pixels, pill x {pill_12}, top bar changed "
                    f"pixels {top_changed_12}); click again -> clock24={d4.get('clock24')} "
                    f"({clock_24} pixels, pill x {pill_24})")
            check(names[64], display_clock_ok,
                  display_clock_detail if display_clock_ok
                  else f"Display pane top-bar clock controls failed ({display_clock_detail})")

            # Display output controls: resolution chips and scale buttons in
            # the SCREEN card above the TOP BAR CLOCK card. A click on the
            # 1024 × 768 chip changes the labwc output mode through wlr-randr:
            # the screendump becomes 1024x768, the message line turns green,
            # and the window keeps its screen position, so the 1280 × 800 chip
            # is clicked again at the same position with the pointer mapped
            # over the 1024x768 screen. A click on 75% redraws the desktop at
            # 0.75 size (window coordinates scale by 0.75); 100% at the scaled
            # position restores 1280x800 at scale 1.
            DISPLAY_MODE_1024 = (588, 316)   # 1024 × 768 chip, first chip row
            DISPLAY_MODE_1280 = (778, 316)   # 1280 × 800 chip, first chip row
            DISPLAY_SCALE_75 = (468, 462)    # 75% button
            DISPLAY_SCALE_100 = (400, 462)   # 100% button
            SCREEN_MSG_BOX = (360, 480, 900, 504)
            screen_mode_ppm = artifacts / "xyldara-control-display-mode-1024.ppm"
            screen_mode_png = artifacts / "xyldara-control-display-mode-1024.png"
            screen_back_ppm = artifacts / "xyldara-control-display-mode-back.ppm"
            screen_back_png = artifacts / "xyldara-control-display-mode-back.png"
            screen_scaled_ppm = artifacts / "xyldara-control-display-scale-75.ppm"
            screen_scaled_png = artifacts / "xyldara-control-display-scale-75.png"
            screen_rest_ppm = artifacts / "xyldara-control-display-scale-back.ppm"
            screen_rest_png = artifacts / "xyldara-control-display-scale-back.png"
            display_screen_ok = False
            display_screen_detail = "Display pane check not passed"

            def screen_output(state: dict) -> dict:
                out = state.get("output") if isinstance(state, dict) else None
                return out if isinstance(out, dict) else {}

            def ppm_size(path: Path) -> tuple[int, int] | None:
                if not path.is_file():
                    return None
                try:
                    width, height, _ = read_ppm(path)
                    return width, height
                except ValueError:
                    return None

            def output_scale(out: dict) -> float:
                try:
                    return float(out.get("scale", 0) or 0)
                except (TypeError, ValueError):
                    return 0.0

            if display_ok and proc_running("xyldara-control"):
                # The clock check left the Display pane open.
                s0 = display_state()
                o0 = screen_output(s0)
                qmp_mouse(*DISPLAY_MODE_1024)
                time.sleep(2.4)
                s1 = display_state()
                o1 = screen_output(s1)
                shot_m = audio_shot(screen_mode_ppm, screen_mode_png)
                size_m = ppm_size(screen_mode_ppm) if shot_m else None
                msg_m = (color_pixels(screen_mode_ppm, *SCREEN_MSG_BOX, "green")
                         if shot_m and screen_mode_ppm.is_file() else -1)
                screen_dims[0], screen_dims[1] = 1024, 768
                qmp_mouse(*DISPLAY_MODE_1280)
                time.sleep(2.4)
                screen_dims[0], screen_dims[1] = 1280, 800
                s2 = display_state()
                o2 = screen_output(s2)
                shot_b = audio_shot(screen_back_ppm, screen_back_png)
                size_b = ppm_size(screen_back_ppm) if shot_b else None
                msg_b = (color_pixels(screen_back_ppm, *SCREEN_MSG_BOX, "green")
                         if shot_b and screen_back_ppm.is_file() else -1)
                qmp_mouse(*DISPLAY_SCALE_75)
                time.sleep(2.4)
                s3 = display_state()
                o3 = screen_output(s3)
                shot_s = audio_shot(screen_scaled_ppm, screen_scaled_png)
                size_s = ppm_size(screen_scaled_ppm) if shot_s else None
                box_s = tuple(int(round(v * 0.75)) for v in SCREEN_MSG_BOX)
                msg_s = (color_pixels(screen_scaled_ppm, *box_s, "green")
                         if shot_s and screen_scaled_ppm.is_file() else -1)
                scale_diff = (ppm_diff_ratio(screen_back_ppm, screen_scaled_ppm)
                              if (shot_b and shot_s and screen_back_ppm.is_file()
                                  and screen_scaled_ppm.is_file()) else 0.0)
                qmp_mouse(int(round(DISPLAY_SCALE_100[0] * 0.75)),
                          int(round(DISPLAY_SCALE_100[1] * 0.75)))
                time.sleep(2.4)
                s4 = display_state()
                o4 = screen_output(s4)
                shot_r = audio_shot(screen_rest_ppm, screen_rest_png)
                size_r = ppm_size(screen_rest_ppm) if shot_r else None
                rest_diff = (ppm_diff_ratio(screen_back_ppm, screen_rest_ppm)
                             if (shot_b and shot_r and screen_back_ppm.is_file()
                                 and screen_rest_ppm.is_file()) else 1.0)
                test_diff = (ppm_diff_ratio(display_ppm, screen_back_ppm)
                             if (display_ppm.is_file() and screen_back_ppm.is_file()) else 1.0)
                modes0 = o0.get("modes") if isinstance(o0.get("modes"), list) else []
                scale0 = output_scale(o0)
                scale3 = output_scale(o3)
                scale4 = output_scale(o4)
                display_screen_ok = (
                    o0.get("available") is True and o0.get("name") == "Virtual-1"
                    and o0.get("width") == 1280 and o0.get("height") == 800
                    and abs(scale0 - 1.0) < 0.001 and [1024, 768] in modes0
                    and o1.get("width") == 1024 and o1.get("height") == 768
                    and size_m == (1024, 768) and msg_m >= 10
                    and screen_mode_png.stat().st_size > 8000
                    and o2.get("width") == 1280 and o2.get("height") == 800
                    and size_b == (1280, 800) and msg_b >= 10
                    and abs(scale3 - 0.75) < 0.001 and size_s == (1280, 800)
                    and scale_diff >= 0.2 and msg_s >= 10
                    and screen_scaled_png.stat().st_size > 8000
                    and abs(scale4 - 1.0) < 0.001 and size_r == (1280, 800)
                    and rest_diff <= 0.02 and test_diff <= 0.05
                    and screen_rest_png.stat().st_size > 8000
                )
                display_screen_detail = (
                    f"Display SCREEN: {o0.get('name')} {o0.get('width')}x{o0.get('height')} "
                    f"scale {scale0} with {len(modes0)} modes; 1024 × 768 click -> "
                    f"{o1.get('width')}x{o1.get('height')}, screendump {size_m}, "
                    f"green message px {msg_m}; 1280 × 800 click -> "
                    f"{o2.get('width')}x{o2.get('height')}, screendump {size_b}, "
                    f"green message px {msg_b}; 75% click -> scale {scale3}, "
                    f"UI diff {scale_diff:.1%}, green message px {msg_s}; "
                    f"100% click -> scale {scale4}, screendump {size_r}, "
                    f"diff vs restored mode {rest_diff:.2%}, "
                    f"diff vs pane screenshot {test_diff:.2%}")
                # Safety: if the UI clicks left another mode or scale, set the
                # output back so the later checks run on 1280x800 at scale 1.
                if not (o2.get("width") == 1280 and o2.get("height") == 800
                        and abs(scale4 - 1.0) < 0.001):
                    run_cmd("echo; XDG_RUNTIME_DIR=/run/user/0 WAYLAND_DISPLAY=wayland-0 "
                            "wlr-randr --output Virtual-1 --mode 1280x800 --scale 1; echo XYLDARA_END",
                            "XYLDARA_END", timeout=8.0)
                    time.sleep(1.5)
            check(names[65], display_screen_ok,
                  display_screen_detail if display_screen_ok
                  else f"Display pane resolution/scale controls failed ({display_screen_detail})")

            # Refresh button in the Settings header: selecting the Audio pane
            # reads the volume; then change the sink out-of-band with wpctl
            # (the pane still shows the old value), click Refresh, and the meter
            # must show the new volume. Put the sink back and refresh again.
            refresh_before_ppm = artifacts / "xyldara-control-audio-refresh-before.ppm"
            refresh_before_png = artifacts / "xyldara-control-audio-refresh-before.png"
            refresh_after_ppm = artifacts / "xyldara-control-audio-refresh.ppm"
            refresh_after_png = artifacts / "xyldara-control-audio-refresh.png"
            refresh_back_ppm = artifacts / "xyldara-control-audio-refresh-restored.ppm"
            refresh_back_png = artifacts / "xyldara-control-audio-refresh-restored.png"
            refresh_ok = False
            refresh_detail = "Display pane check not passed"
            if display_ok and proc_running("xyldara-control"):
                qmp_mouse(*AUDIO_ROW)  # Audio row in the Settings sidebar
                time.sleep(1.3)
                before_shot = audio_shot(refresh_before_ppm, refresh_before_png)
                s0 = sink_state()
                if not before_shot or s0 is None:
                    refresh_detail = "Audio pane screenshot or wpctl get-volume failed before Refresh"
                else:
                    v0, _ = s0
                    target = 0.25 if v0 >= 0.30 else min(1.0, round(v0 + 0.15, 2))
                    green0 = color_pixels(refresh_before_ppm, *AUDIO_CARD_BOX, "green")
                    set_ok = set_sink_volume(target)
                    s_set = sink_state() if set_ok else None
                    time.sleep(0.3)
                    qmp_mouse(*REFRESH_BUTTON)  # Refresh in the Settings header
                    time.sleep(1.5)
                    after_shot = audio_shot(refresh_after_ppm, refresh_after_png)
                    s1 = sink_state()
                    green1 = color_pixels(refresh_after_ppm, *AUDIO_CARD_BOX, "green") if after_shot else -1
                    stamp1 = (changed_pixels(refresh_before_ppm, refresh_after_ppm, *TIMESTAMP_BOX)
                              if (before_shot and after_shot) else -1)
                    pane_diff1 = ppm_diff_ratio(refresh_before_ppm, refresh_after_ppm)
                    # Put the sink back and refresh again so the pane and the
                    # sink return to the starting volume.
                    back_set_ok = set_sink_volume(v0)
                    time.sleep(0.3)
                    qmp_mouse(*REFRESH_BUTTON)
                    time.sleep(1.5)
                    back_shot = audio_shot(refresh_back_ppm, refresh_back_png)
                    s2 = sink_state()
                    green2 = color_pixels(refresh_back_ppm, *AUDIO_CARD_BOX, "green") if back_shot else -1
                    stamp2 = (changed_pixels(refresh_after_ppm, refresh_back_ppm, *TIMESTAMP_BOX)
                              if (after_shot and back_shot) else -1)
                    # A 15% step moves the meter fill by about 870 pixels;
                    # allow for rounding.
                    if target > v0:
                        meter_ok = green1 - green0 >= 250 and abs(green2 - green0) <= 90
                    else:
                        meter_ok = green0 - green1 >= 250 and abs(green2 - green0) <= 90
                    refresh_ok = (
                        set_ok and s_set is not None and abs(s_set[0] - target) <= 0.011
                        and after_shot and s1 is not None and abs(s1[0] - target) <= 0.011
                        and back_set_ok and s2 is not None and abs(s2[0] - v0) <= 0.011
                        and back_shot and meter_ok and stamp1 >= 8 and stamp2 >= 8
                        and 0.0002 <= pane_diff1 < 0.02
                        and refresh_after_png.stat().st_size > 8000
                        and refresh_back_png.stat().st_size > 8000
                    )
                    refresh_detail = (
                        f"wpctl volume {v0:.2f} -> set {target:.2f} out-of-band, click Refresh -> pane shows "
                        f"{s1[0] if s1 else 'n/a'}; meter green pixels {green0} -> {green1} -> {green2} "
                        f"(restored {v0:.2f}); timestamp pixels changed {stamp1} / {stamp2}; "
                        f"screen diff {pane_diff1:.2%}")
            check(names[66], refresh_ok,
                  refresh_detail if refresh_ok else f"Settings Refresh click failed ({refresh_detail})")

            # F5 in the Settings window: the key calls the same refresh() as
            # the Refresh button. Change the sink out-of-band again, press F5,
            # and compare the pane with refresh_after_ppm (the Refresh-button
            # screenshot at the same volume): inside the Settings window
            # frame every pixel outside the "Updated" time box must match
            # (the desktop clock in the top bar is outside the frame and can
            # tick between the two screenshots). Then set the sink back and
            # press F5 again.
            f5_before_ppm = artifacts / "xyldara-control-audio-f5-before.ppm"
            f5_before_png = artifacts / "xyldara-control-audio-f5-before.png"
            f5_after_ppm = artifacts / "xyldara-control-audio-f5.ppm"
            f5_after_png = artifacts / "xyldara-control-audio-f5.png"
            f5_back_ppm = artifacts / "xyldara-control-audio-f5-restored.ppm"
            f5_back_png = artifacts / "xyldara-control-audio-f5-restored.png"
            f5_ok = False
            f5_detail = "Refresh button check not passed"
            if refresh_ok and proc_running("xyldara-control"):
                before_shot = audio_shot(f5_before_ppm, f5_before_png)
                s0 = sink_state()
                if not before_shot or s0 is None:
                    f5_detail = "Audio pane screenshot or wpctl get-volume failed before F5"
                else:
                    v0, _ = s0
                    target = 0.25 if v0 >= 0.30 else min(1.0, round(v0 + 0.15, 2))
                    green0 = color_pixels(f5_before_ppm, *AUDIO_CARD_BOX, "green")
                    accent0 = pane_accent(f5_before_ppm, AUDIO_ROW[1])
                    set_ok = set_sink_volume(target)
                    s_set = sink_state() if set_ok else None
                    time.sleep(0.3)
                    qmp_key("f5")  # F5 in the Settings window
                    time.sleep(1.5)
                    after_shot = audio_shot(f5_after_ppm, f5_after_png)
                    s1 = sink_state()
                    green1 = color_pixels(f5_after_ppm, *AUDIO_CARD_BOX, "green") if after_shot else -1
                    accent1 = pane_accent(f5_after_ppm, AUDIO_ROW[1]) if after_shot else 0
                    stamp1 = (changed_pixels(f5_before_ppm, f5_after_ppm, *TIMESTAMP_BOX)
                              if (before_shot and after_shot) else -1)
                    pane_diff1 = ppm_diff_ratio(f5_before_ppm, f5_after_ppm)
                    # Same data as the Refresh button: refresh_after_ppm shows
                    # the same target volume after a Refresh click.
                    if after_shot and refresh_after_ppm.is_file():
                        # Settings window frame (139, 82, 1140, 667): the
                        # top-bar clock ticks once a minute and is not part
                        # of the Settings pane.
                        same_changed = changed_pixels(refresh_after_ppm, f5_after_ppm, 139, 82, 1140, 667)
                        same_stamp = changed_pixels(refresh_after_ppm, f5_after_ppm, *TIMESTAMP_BOX)
                        same_other = same_changed - same_stamp if same_changed >= 0 else -1
                    else:
                        same_stamp = -1
                        same_other = -1
                    # Put the sink back and press F5 again.
                    back_set_ok = set_sink_volume(v0)
                    time.sleep(0.3)
                    qmp_key("f5")
                    time.sleep(1.5)
                    back_shot = audio_shot(f5_back_ppm, f5_back_png)
                    s2 = sink_state()
                    green2 = color_pixels(f5_back_ppm, *AUDIO_CARD_BOX, "green") if back_shot else -1
                    stamp2 = (changed_pixels(f5_after_ppm, f5_back_ppm, *TIMESTAMP_BOX)
                              if (after_shot and back_shot) else -1)
                    if target > v0:
                        meter_ok = green1 - green0 >= 250 and abs(green2 - green0) <= 90
                    else:
                        meter_ok = green0 - green1 >= 250 and abs(green2 - green0) <= 90
                    f5_ok = (
                        set_ok and s_set is not None and abs(s_set[0] - target) <= 0.011
                        and after_shot and s1 is not None and abs(s1[0] - target) <= 0.011
                        and back_set_ok and s2 is not None and abs(s2[0] - v0) <= 0.011
                        and back_shot and meter_ok and stamp1 >= 8 and stamp2 >= 8
                        and 0.0002 <= pane_diff1 < 0.02
                        and accent0 >= 30 and accent1 >= 30
                        and 0 <= same_other <= 2
                        and f5_after_png.stat().st_size > 8000
                        and f5_back_png.stat().st_size > 8000
                    )
                    f5_detail = (
                        f"wpctl volume {v0:.2f} -> set {target:.2f} out-of-band, press F5 -> pane shows "
                        f"{s1[0] if s1 else 'n/a'}; meter green pixels {green0} -> {green1} -> {green2} "
                        f"(restored {v0:.2f}); timestamp pixels changed {stamp1} / {stamp2}; "
                        f"screen diff {pane_diff1:.2%}; vs Refresh-button result: {same_stamp} timestamp "
                        f"pixels differ, {same_other} other pixels differ")
            check(names[67], f5_ok,
                  f5_detail if f5_ok else f"Settings F5 key failed ({f5_detail})")

            # Close Settings and stop the simulated radios before Restart.
            if wifi_settings_open and proc_running("xyldara-control"):
                qmp_key("alt", "f4")
                wait_gone("xyldara-control", 10.0)
                time.sleep(1.0)
            if wifi_sim_started:
                run_cmd("/usr/local/bin/xyldara-wifi-sim stop", "xyldara-wifi-sim: stopped", timeout=10.0)
                time.sleep(0.5)

            # Hardware test kit: getty@tty2 gives a real-hardware tester a text
            # console next to the tty1 desktop, and xyldara-hw-report collects
            # xyldara-hwd, network, audio, and rendering facts into a report
            # bundle. Run it now, while the desktop session (and its PipeWire
            # socket) is up, and read the bundle back over the serial console.
            hwkit_ok = False
            # Use explicit markers and substring checks: the serial console
            # prefixes output lines with OSC 3008 shell-integration escapes.
            tty2_raw = run_cmd("echo; echo TTY2_STATE=$(systemctl is-active getty@tty2.service); echo XYLDARA_END",
                               "XYLDARA_END", timeout=6.0)
            tty2_active = "TTY2_STATE=active" in strip_ansi(tty2_raw)
            tty2_note = "active" if tty2_active else f"inactive ({strip_ansi(tty2_raw)[-60:]!r})"
            run_cmd("rm -rf /tmp/xyldara-hw-kit; echo XYLDARA_END", "XYLDARA_END", timeout=6.0)
            kit_out = run_cmd(
                "echo; /usr/local/bin/xyldara-hw-report --tone /tmp/xyldara-hw-kit; echo HWKIT_RC=$?; echo XYLDARA_END",
                "XYLDARA_END", timeout=45.0)
            kit_plain = strip_ansi(kit_out)
            kit_match = re.search(r"report bundle written to (\S+)", kit_plain)
            bundle = kit_match.group(1) if kit_match else ""
            if "HWKIT_RC=0" in kit_plain and bundle.startswith("/tmp/xyldara-hw-kit/xyldara-hw-report-"):
                json_region = run_cmd(f"cat {bundle}/hardware.json; echo; echo XYLDARA_END", "XYLDARA_END", timeout=10.0)
                kit_json = extract_json(strip_ansi(json_region))
                rep_region = strip_ansi(run_cmd(
                    f"cat {bundle}/report.md; echo; echo XYLDARA_REPORT_END", "XYLDARA_REPORT_END", timeout=15.0))
                rep_start = rep_region.find("# XYLDARA OS hardware test report")
                tail_marker = "`logs/dmesg.txt`"
                rep_end = rep_region.rfind(tail_marker)
                report_md = (rep_region[rep_start:rep_end + len(tail_marker)]
                             if (rep_start >= 0 and rep_end > rep_start) else "")
                if report_md:
                    (artifacts / "hardware-kit-report.md").write_text(
                        report_md.replace("\r\n", "\n").replace("\r", "\n") + "\n", encoding="utf-8")
                files_out = strip_ansi(run_cmd(
                    f"cd {bundle} && for f in logs/*; do echo FILE_$(basename $f); done; "
                    "test -s hardware.json && echo STATE_JSON_OK; "
                    "test -s report.md && echo STATE_REPORT_OK; echo XYLDARA_END", "XYLDARA_END", timeout=8.0))
                want_logs = ("xyldara-hwd-summary.txt", "lspci.txt", "lsusb.txt", "dmesg.txt", "system.txt", "firmware.txt",
                             "kernel-errors.txt", "network-devices.txt", "network-ip.txt",
                             "network-nmcli-show.txt", "network-wifi.txt", "network-probe.txt",
                             "network-dmesg.txt", "audio-alsa.txt", "audio-dmesg.txt",
                             "audio-wpctl-status.txt", "audio-wpctl-volume.txt", "audio-tone.txt",
                             "render-gpu.txt", "render-drm.txt", "render-session.txt",
                             "render-journal.txt", "render-dmesg.txt")
                logs_found = [n for n in want_logs if ("FILE_" + n) in files_out]
                files_ok = "STATE_JSON_OK" in files_out and "STATE_REPORT_OK" in files_out
                want_sections = (
                    "## Tester notes", "## Hardware: xyldara-hwd --summary", "## System: identity",
                    "## PCI devices (lspci -nnk)", "## USB devices (lsusb)",
                    "## Network: devices (nmcli device status)", "## Network: addresses and routes (ip)",
                    "## Network: Wi-Fi radio and scan (nmcli)", "## Network: DNS and connectivity probe",
                    "## Audio: ALSA cards and devices", "## Audio: PipeWire status (wpctl status)",
                    "## Audio: default output and input (wpctl)", "## Audio: test tone (--tone)",
                    "## Rendering: GPU devices (lspci)", "## Rendering: DRM devices and connectors",
                    "## Rendering: compositor and session processes",
                    "## Rendering: DRM kernel messages (dmesg)",
                    "## Bundle files",
                )
                j = kit_json if isinstance(kit_json, dict) else {}
                product = str(j.get("system", {}).get("product", ""))
                json_ok = (
                    j.get("tool") == "xyldara-hwd" and j.get("schema") == 1
                    and bool(j.get("system", {}).get("vendor")) and bool(product)
                    and bool(j.get("cpu", {}).get("cores"))
                    and len(j.get("gpus", [])) >= 1 and len(j.get("audio", {}).get("cards", [])) >= 1
                    and product in report_md
                )
                hwkit_ok = (
                    tty2_active
                    and json_ok
                    and bool(report_md)
                    and files_ok
                    and len(logs_found) == len(want_logs)
                    and all(s in report_md for s in want_sections)
                    and "XYLDARA OS hardware report" in report_md
                    and "  Machine: " in report_md
                    and "enp0s2" in report_md and "10.0.2.15" in report_md
                    and "Built-in Audio Analog Stereo" in report_md
                    and "pw-play rc=0" in report_md and "440 Hz" in report_md
                    and "WLR_RENDERER=pixman" in report_md and "/dev/dri" in report_md
                    and "status=connected" in report_md and "1280x800" in report_md
                )
                hwkit_detail = (
                    f"getty@tty2={tty2_note}; bundle {bundle}; "
                    f"report {len(report_md)} chars, {sum(1 for s in want_sections if s in report_md)}"
                    f"/{len(want_sections)} sections; hardware.json tool={j.get('tool')}, "
                    f"vendor={j.get('system', {}).get('vendor')!r}, product={product!r}, "
                    f"cpu={j.get('cpu', {}).get('cores')}, gpus={len(j.get('gpus', []))}, "
                    f"audio_cards={len(j.get('audio', {}).get('cards', []))}; "
                    f"logs {len(logs_found)}/{len(want_logs)}; files_ok={files_ok}; "
                    f"tone={'pw-play rc=0' if 'pw-play rc=0' in report_md else 'missing'}; "
                    f"render={'pixman' if 'WLR_RENDERER=pixman' in report_md else 'missing'}/"
                    f"{'connected 1280x800' if ('status=connected' in report_md and '1280x800' in report_md) else 'no connected mode'}"
                )
            else:
                hwkit_detail = (
                    f"getty@tty2={tty2_note}; "
                    f"bundle={bundle or 'none'}; HWKIT_RC={'0' if 'HWKIT_RC=0' in kit_plain else 'nonzero or missing'}"
                )
            check(names[68], hwkit_ok, hwkit_detail if hwkit_ok else f"hardware test kit failed ({hwkit_detail})")

            # Restart via mouse: dock Power -> Restart -> systemctl reboot.
            # QEMU runs without -no-reboot, so the guest resets and boots the
            # live ISO again. The check requires the systemd reboot target and
            # kernel "reboot: Restarting system" lines, a second boot to the
            # login screen, a second sign-in (mouse click on the password field
            # plus root/xyldara), and the desktop again before Power off.
            # Coordinates on the 1280x800 screen: dock Power (814, 749),
            # Restart button in the Power panel (814, 627).
            restart_ok = False
            restart_detail = "Files, search, Wi-Fi, audio, mixer, pane, clock, screen, refresh, F5, hardware-kit, regional, keyboard, proxy, and window snapping checks not passed"
            if (rename_ok and copy_ok and move_ok and delete_ok and trash_undo_ok and replace_ok
                    and drag_ok and rubber_ok and drag_replace_ok and delete_undo_ok
                    and newfolder_ok and file_search_ok
                    and search_ok and scan_ok and join_ok and volume_ok and mute_ok
                    and picker_ok and input_ok and apps_ok and system_ok and hostname_ok
                    and region_ok and keyboard_ok and proxy_ok and hardware_ok and display_ok
                    and display_clock_ok and display_screen_ok
                    and refresh_ok and f5_ok and hwkit_ok and snap_resize_ok):
                rs_panel_ppm = artifacts / "xyldara-power-panel-restart.ppm"
                rs_panel_png = artifacts / "xyldara-power-panel-restart.png"
                boot2_ppm = artifacts / "xyldara-desktop-restarted.ppm"
                boot2_png = artifacts / "xyldara-desktop-restarted.png"
                qmp_mouse(814, 749)  # Power button in the dock
                time.sleep(0.9)
                panel_open, panel_diff = grab(rs_panel_ppm, rs_panel_png, ppm, 0.02)
                if not panel_open:
                    restart_detail = f"Power panel did not open (diff {panel_diff:.1%} vs desktop)"
                else:
                    reboot_offset = len(text())
                    t_click = time.monotonic()
                    qmp_mouse(814, 627)  # "Restart" button in the Power panel
                    systemd_reboot: list[str] = []
                    kernel_reboot = False
                    reboot_secs = 0.0
                    deadline = time.monotonic() + 30.0
                    while time.monotonic() < deadline:
                        reboot_log = strip_ansi(text()[reboot_offset:])
                        systemd_reboot = [
                            m for m in ("Reached target System Reboot",
                                        "Finished System Reboot")
                            if m in reboot_log
                        ]
                        kernel_reboot = "reboot: Restarting system" in reboot_log
                        if kernel_reboot and systemd_reboot:
                            break
                        if proc.poll() is not None:
                            break
                        time.sleep(0.2)
                    reboot_secs = time.monotonic() - t_click
                    qemu_alive = proc.poll() is None
                    # Second boot: release marker, serial shell, login screen.
                    boot2 = False
                    if kernel_reboot and qemu_alive:
                        deadline = time.monotonic() + 90.0
                        while time.monotonic() < deadline:
                            if boot_marker in text()[reboot_offset:]:
                                boot2 = True
                                break
                            if proc.poll() is not None:
                                break
                            time.sleep(0.2)
                    banner2 = wait_for(banner, 30.0, start=reboot_offset) if boot2 else False
                    shell2 = False
                    if banner2:
                        for _ in range(3):
                            out2 = run_cmd("echo XYLDARA_REBOOT_SHELL_OK", "XYLDARA_REBOOT_SHELL_OK", timeout=6.0)
                            if "XYLDARA_REBOOT_SHELL_OK" in out2:
                                shell2 = True
                                break
                            time.sleep(1.0)
                    greeter_ppm = artifacts / "xyldara-login-restarted.ppm"
                    greeter_png = artifacts / "xyldara-login-restarted.png"
                    greeter2 = login2 = desktop2 = False
                    login2_ready = wait_journal_count(
                        "XYLDARA_LOGIN_READY version=0.7.0", 1, 60.0) if shell2 else False
                    if login2_ready:
                        time.sleep(1.0)
                        greeter2 = proc_running("xyldara-lockscreen") and not proc_running("xyldara-shell")
                        if greeter2 and qmp_screendump(str(greeter_ppm)) and greeter_ppm.is_file():
                            ppm_to_png(greeter_ppm, greeter_png)
                            greeter2 = greeter_png.stat().st_size > 8000
                        else:
                            greeter2 = False
                        qmp_mouse(640, 448)  # click the password field
                        time.sleep(0.5)
                        qmp_type("xyldara")
                        qmp_key("ret")
                        login2 = wait_journal_count("XYLDARA_LOGIN_SUCCESS", 1, 12.0)
                    shell2_up = wait_proc("xyldara-shell", 25.0) if login2 else False
                    lockscreen2_gone = wait_gone("xyldara-lockscreen", 10.0) if login2 else False
                    desktop2_diff = 1.0
                    if login2 and shell2_up and lockscreen2_gone:
                        time.sleep(2.0)
                        if qmp_screendump(str(boot2_ppm)) and boot2_ppm.is_file():
                            ppm_to_png(boot2_ppm, boot2_png)
                            desktop2_diff = ppm_diff_ratio(ppm, boot2_ppm)
                            desktop2 = desktop2_diff < 0.02 and boot2_png.stat().st_size > 8000
                    restart_ok = (
                        kernel_reboot and bool(systemd_reboot) and qemu_alive and boot2
                        and shell2 and login2_ready and greeter2 and login2
                        and shell2_up and lockscreen2_gone and desktop2
                    )
                    restart_detail = (
                        f"Restart click -> systemd [{', '.join(systemd_reboot) or 'none'}], "
                        f"kernel 'reboot: Restarting system'={kernel_reboot}, "
                        f"QEMU still running={qemu_alive} (reboot in {reboot_secs:.1f} s); "
                        f"second boot={boot2}, serial shell={shell2}, login screen={greeter2}, "
                        f"second sign-in={login2}, desktop restored (diff {desktop2_diff:.1%})"
                    )
            check(names[69], restart_ok,
                  restart_detail if restart_ok else f"Power panel Restart failed ({restart_detail})")

            # Final check: dock Power -> Power off button -> clean VM shutdown.
            # Coordinates on the 1280x800 screen: dock Power (814, 749),
            # Power off button in the Power panel (923, 627).
            po_panel_ppm = artifacts / "xyldara-power-panel-poweroff.ppm"
            po_panel_png = artifacts / "xyldara-power-panel-poweroff.png"
            poweroff_ok = False
            poweroff_detail = "Power panel Restart check not passed"
            recovery_oneshot_rc = 1
            if restart_ok:
                # Mark the recovery boot entry as the one-shot next boot in the
                # OVMF variables; the recovery check later boots the same ISO
                # with these variables and must come up in recovery mode.
                oneshot_out = strip_ansi(run_cmd(
                    "echo; bootctl set-oneshot 02-xyldara-recovery.conf; echo recovery_oneshot_rc=$?; "
                    "ls /sys/firmware/efi/efivars 2>/dev/null | grep -c LoaderEntryOneShot; "
                    "echo RECOVERY_ONESHOT_END", "RECOVERY_ONESHOT_END", timeout=10.0))
                m_one = re.search(r"^recovery_oneshot_rc=(\d+)", oneshot_out, re.M)
                oneshot_loaded = re.search(r"^1\r?$", oneshot_out, re.M) is not None
                recovery_oneshot_rc = 0 if (m_one and m_one.group(1) == "0" and oneshot_loaded) else 1
                qmp_mouse(814, 749)  # Power button in the dock
                time.sleep(0.9)
                panel_open, panel_diff = grab(po_panel_ppm, po_panel_png, ppm, 0.02)
                if not panel_open:
                    poweroff_detail = f"Power panel did not open (diff {panel_diff:.1%} vs desktop)"
                else:
                    po_offset = len(text())
                    t_click = time.monotonic()
                    qmp_mouse(923, 627)  # "Power off" button in the Power panel
                    deadline = time.monotonic() + 45.0
                    while time.monotonic() < deadline and proc.poll() is None:
                        time.sleep(0.2)
                    shutdown_secs = time.monotonic() - t_click
                    rc = proc.poll()
                    if rc is None:
                        poweroff_detail = "VM did not power off within 45 s after the Power off click"
                    else:
                        thread.join(timeout=3.0)
                        # systemd colors its messages on a serial console, so the
                        # raw log has escapes inside words (for example "Reached
                        # target <color>System Power Off"). Match plain text.
                        shutdown_log = strip_ansi(text()[po_offset:])
                        systemd_markers = [
                            m for m in ("Reached target System Power Off",
                                        "Finished System Power Off", "systemd-shutdown")
                            if m in shutdown_log
                        ]
                        kernel_down = "reboot: Power down" in shutdown_log
                        poweroff_ok = rc == 0 and kernel_down and bool(systemd_markers)
                        markers = (["reboot: Power down"] if kernel_down else []) + systemd_markers
                        poweroff_detail = (
                            f"Power off click -> QEMU exited in {shutdown_secs:.1f} s with code {rc}; "
                            f"serial shutdown markers: {', '.join(markers) or 'none'}"
                        )
            check(names[70], poweroff_ok,
                  poweroff_detail if poweroff_ok else f"Power off failed ({poweroff_detail})")

            # Xyldara Recovery boot: the power-off left the OVMF variables with
            # LoaderEntryOneShot=02-xyldara-recovery.conf, so a second QEMU boot
            # of the same ISO starts the recovery entry: kernel cmdline
            # xyldara.recovery=1, tty1 text recovery console instead of the
            # login manager and desktop, serial shell for diagnostics.
            recovery_boot_ok = False
            recovery_boot_detail = "Power off or the recovery one-shot entry was not ready"
            if restart_ok and poweroff_ok and recovery_oneshot_rc == 0 and proc.poll() is not None:
                recovery_boot_ok, recovery_boot_detail = run_recovery_boot(
                    qemu, iso, ovmf_dir, use_kvm, vars_path, artifacts)
            elif proc.poll() is None:
                recovery_boot_detail = "first VM still running; recovery boot skipped"
            check(names[91], recovery_boot_ok,
                  recovery_boot_detail if recovery_boot_ok else f"Xyldara Recovery boot failed ({recovery_boot_detail})")

            # Xyldara Installer installed boot: the target disk written by the
            # installer window check boots alone (no ISO, fresh OVMF variables)
            # into the installed ext4 root with systemd-boot, login screen, and
            # desktop services, then powers off cleanly.
            installed_boot_ok = False
            installed_boot_detail = "Installer window check or recovery boot was not ready"
            if installer_boot_ready and proc.poll() is not None and installer_target.is_file():
                installed_boot_ok, installed_boot_detail = run_installed_boot(
                    qemu, installer_target, ovmf_dir, use_kvm, artifacts, ppm)
            elif proc.poll() is None:
                installed_boot_detail = "first VM still running; installed boot skipped"
            check(names[96], installed_boot_ok,
                  installed_boot_detail if installed_boot_ok else f"Installed boot failed ({installed_boot_detail})")
            try:
                installer_target.unlink()
            except OSError:
                pass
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
    parser.add_argument("--iso", default=str(ROOT / "build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/iso-test-artifacts"))
    parser.add_argument("--keep", action="store_true")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
