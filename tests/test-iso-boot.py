#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF boot test for the YeeYeeOS Linux 0.7.0 development ISO.

Checks the Linux foundation, the labwc Wayland desktop + Qt 6/QML shell,
window management, the Start launcher, YeeYee Settings, YeeYee Files,
the yee-hwd hardware detection service, PipeWire, and the firmware set.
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


def extract_json(region: str) -> dict | list | None:
    start = region.find("{")
    end = region.rfind("}")
    if start < 0 or end <= start:
        return None
    try:
        return json.loads(region[start:end + 1])
    except json.JSONDecodeError:
        return None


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
        "ISO boots under UEFI/OVMF to systemd and prints the YeeYeeOS Linux 0.7.0 release marker",
        "Serial autologin reaches a root shell and the YeeYeeOS welcome banner",
        "os-release identifies YeeYeeOS Linux 0.7.0 (Arch Linux base)",
        "Linux kernel and x86_64 userland are running from the live ISO",
        "Hostname, live-ISO kernel command line, and YeeYeeOS tools are installed",
        "Firmware, microcode, networking services, labwc, layer-shell-qt and PipeWire are in the image",
        "yee-hwd reports CPU, memory, GPU, network, storage, audio and firmware data",
        "yee-files lists folders from the live image",
        "labwc and the layer-shell yee-shell run on tty1 with Wayland + software Qt Quick",
        "PipeWire and WirePlumber audio services are running",
        "The YeeYeeOS desktop renders over labwc (1280x800 screendump)",
        "Start launcher opens with F10 (labwc keybind -> yee-shell)",
        "Enter in the Start launcher opens YeeYee Settings as a labwc window",
        "Alt+F4 closes the Settings window and returns to the desktop",
        "Super+E launches YeeYee Files and its window renders",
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

    def qmp_key(*qcodes: str) -> bool:
        keys = [{"type": "qcode", "data": q} for q in qcodes]
        return qmp_command({"execute": "send-key", "arguments": {"keys": keys}})

    def has_output_line(region: str, line: str) -> bool:
        return bool(re.search(r"^" + re.escape(line) + r"\r?$", region, re.M))

    def proc_running(name: str) -> bool:
        out = run_cmd(
            f"echo; pgrep -x {name} >/dev/null && echo yee_proc_{name}=yes || echo yee_proc_{name}=no; echo YEE_END",
            "YEE_END", timeout=5.0)
        return has_output_line(out, f"yee_proc_{name}=yes")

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

    try:
        boot_marker = "YEEYEEOS_LINUX_BOOT_OK version=0.7.0 arch=x86_64 init=systemd base=archlinux"
        booted = wait_for(boot_marker, 120.0)
        tx = text()
        check(names[0], booted and ("[  OK  ]" in tx or "systemd" in tx),
              "marker seen" if booted else "boot marker missing")

        banner = "YeeYeeOS Linux 0.7.0 - Developer Preview"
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
                and "VERSION_ID=0.7.0" in osr
                and 'PRETTY_NAME="YeeYeeOS Linux 0.7.0 Developer Preview"' in osr
            )
            check(names[2], osr_ok, "os-release matches YeeYeeOS Linux 0.7.0" if osr_ok else "os-release mismatch")

            kern = run_cmd("uname -sm; cat /proc/version; echo YEE_END", "YEE_END")
            kern_ok = bool(re.search(r"Linux x86_64", kern)) and "Linux version " in kern
            check(names[3], kern_ok, "uname Linux x86_64 + /proc/version" if kern_ok else "kernel evidence missing")

            ident = run_cmd(
                "hostname; cat /proc/cmdline; for t in yee-welcome yee-release yee-session yee-shell "
                "yee-hwd yee-settings yee-files; do command -v $t; done; echo YEE_END", "YEE_END")
            ident_ok = (
                "yee-live" in ident
                and "archisobasedir=yee" in ident
                and "console=ttyS0" in ident
                and all(f"/usr/local/bin/{t}" in ident for t in
                        ("yee-welcome", "yee-release", "yee-session", "yee-shell",
                         "yee-hwd", "yee-settings", "yee-files"))
            )
            check(names[4], ident_ok,
                  "hostname=yee-live, archisobasedir=yee, YeeYee tools present" if ident_ok else "identity mismatch")

            # Firmware, microcode, network services, desktop and audio stack.
            fwcmd = (
                "echo; for p in iwlwifi rtl brcm amdgpu radeon nouveau nvidia ath mt76; do "
                "n=$(ls /usr/lib/firmware 2>/dev/null | grep -c \"^$p\"); echo \"$p=$n\"; done; "
                "echo ---; for d in intel-ucode amd-ucode; do test -d /usr/lib/firmware/$d && echo \"$d=yes\" || echo \"$d=no\"; done; "
                "echo \"fw_mb=$(du -sm /usr/lib/firmware 2>/dev/null | cut -f1)\"; "
                "for s in iwd systemd-networkd yee-hwd; do "
                "systemctl is-enabled $s >/dev/null 2>&1 && echo \"$s=enabled\" || echo \"$s=disabled\"; done; "
                "for b in labwc yee-shell yee-hwd yee-settings yee-files pipewire wireplumber wpctl; do "
                "command -v $b >/dev/null && echo \"bin_$b=yes\" || echo \"bin_$b=no\"; done; "
                "ldconfig -p | grep -q libLayerShellQtInterface && echo layershell=yes || echo layershell=no; echo YEE_END"
            )
            fw = run_cmd(fwcmd, "YEE_END", timeout=25.0)
            vendor_counts = {m.group(1): int(m.group(2)) for m in re.finditer(r"^([a-z0-9]+)=(\d+)[ \t]*\r?$", fw, re.M)}
            fw_hits = sum(1 for count in vendor_counts.values() if count > 0)
            m_fw = re.search(r"^fw_mb=(\d+)", fw, re.M)
            fw_mb = int(m_fw.group(1)) if m_fw else 0
            bins_ok = all(has_output_line(fw, f"bin_{b}=yes") for b in
                          ("labwc", "yee-shell", "yee-hwd", "yee-settings", "yee-files",
                           "pipewire", "wireplumber", "wpctl"))
            fw_ok = (
                fw_hits >= 7 and fw_mb >= 200
                and has_output_line(fw, "intel-ucode=yes") and has_output_line(fw, "amd-ucode=yes")
                and has_output_line(fw, "iwd=enabled") and has_output_line(fw, "systemd-networkd=enabled")
                and has_output_line(fw, "yee-hwd=enabled")
                and bins_ok and has_output_line(fw, "layershell=yes")
            )
            check(names[5], fw_ok,
                  f"firmware {fw_mb} MiB, {fw_hits}/9 vendor sets, ucode, iwd+networkd+yee-hwd enabled, labwc/layer-shell/PipeWire tools"
                  if fw_ok else f"image content incomplete ({vendor_counts}, mb={fw_mb}, bins_ok={bins_ok})")

            # yee-hwd: service active, report valid and complete.
            hwd_region = run_cmd("echo; echo hwd_file=yes; test -s /run/yeeyee/hardware.json || echo hwd_file=no; "
                                 "echo hwd_state=$(systemctl is-active yee-hwd); "
                                 "yee-hwd --json; echo YEE_END", "YEE_END", timeout=15.0)
            hwd = extract_json(hwd_region)
            hwd_ok = False
            hwd_detail = "yee-hwd output not valid JSON"
            if isinstance(hwd, dict):
                try:
                    ifaces = hwd.get("network", {}).get("interfaces", [])
                    cards = hwd.get("audio", {}).get("cards", [])
                    disks = hwd.get("storage", [])
                    gpus = hwd.get("gpus", [])
                    ucode = hwd.get("firmware", {}).get("ucode", [])
                    hwd_ok = (
                        has_output_line(hwd_region, "hwd_state=active") and has_output_line(hwd_region, "hwd_file=yes")
                        and hwd.get("tool") == "yee-hwd"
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
                    hwd_detail = f"yee-hwd report parse error: {exc}"
            check(names[6], hwd_ok, hwd_detail if hwd_ok else f"yee-hwd report incomplete ({hwd_detail})")

            # yee-files backend.
            lr = run_cmd("yee-files --list /usr/share/yeeyee; echo YEE_END", "YEE_END", timeout=10.0)
            listing = extract_json(lr)
            files_ok = False
            if isinstance(listing, dict):
                names_list = [e.get("name") for e in listing.get("entries", [])]
                files_ok = (listing.get("path") == "/usr/share/yeeyee"
                            and all(n in names_list for n in ("shell", "settings", "files")))
            check(names[7], files_ok,
                  "yee-files backend lists /usr/share/yeeyee (shell, settings, files)" if files_ok else "yee-files backend listing incomplete")

            # Wait for the graphical session started on tty1 (labwc + yee-shell).
            procs = ""
            procs_ok = False
            poll_deadline = time.monotonic() + 90.0
            while time.monotonic() < poll_deadline:
                procs = run_cmd(
                    "echo; pgrep -x labwc >/dev/null && echo proc_labwc=yes || echo proc_labwc=no; "
                    "pgrep -x yee-shell >/dev/null && echo proc_shell=yes || echo proc_shell=no; "
                    "pid=$(pidof yee-shell | awk '{print $1}'); "
                    "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(WAYLAND_DISPLAY|XDG_SESSION_TYPE|QT_QPA_PLATFORM|QT_QUICK_BACKEND)='; fi; "
                    "journalctl -b -t yee-shell --no-pager 2>/dev/null | grep -q 'YEEYEEOS_SHELL_READY version=0.7.0' && echo shell_marker=yes || echo shell_marker=no; "
                    "echo YEE_END",
                    "YEE_END", timeout=10.0)
                procs_ok = (
                    has_output_line(procs, "proc_labwc=yes") and has_output_line(procs, "proc_shell=yes")
                    and has_output_line(procs, "shell_marker=yes")
                    and any(re.search(r"^WAYLAND_DISPLAY=.+\r?$", procs, re.M) for _ in [0])
                    and has_output_line(procs, "XDG_SESSION_TYPE=wayland")
                    and has_output_line(procs, "QT_QPA_PLATFORM=wayland")
                    and has_output_line(procs, "QT_QUICK_BACKEND=software")
                )
                if procs_ok:
                    break
                time.sleep(1.0)
            check(names[8], procs_ok,
                  "labwc + layer-shell yee-shell on Wayland (software Qt Quick), ready marker seen"
                  if procs_ok else "desktop session evidence missing")

            # PipeWire + WirePlumber.
            audio_ok = False
            audio_detail = "pipewire/wireplumber not running"
            audio_deadline = time.monotonic() + 30.0
            while time.monotonic() < audio_deadline:
                aout = run_cmd(
                    "echo; pgrep -x pipewire >/dev/null && echo pw=yes || echo pw=no; "
                    "pgrep -x wireplumber >/dev/null && echo wp=yes || echo wp=no; echo YEE_END",
                    "YEE_END", timeout=6.0)
                if has_output_line(aout, "pw=yes") and has_output_line(aout, "wp=yes"):
                    audio_ok = True
                    audio_detail = "pipewire + wireplumber running"
                    break
                time.sleep(1.0)
            check(names[9], audio_ok, audio_detail)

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
            check(names[10], desktop_ok, detail if desktop_ok else f"desktop screendump invalid ({detail})")

            # F10 opens the Start launcher (labwc keybind -> SIGUSR1 -> yee-shell).
            panel_ppm = artifacts / "yee-start-panel.ppm"
            panel_png = artifacts / "yee-start-panel.png"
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
            check(names[11], menu_ok, menu_detail if menu_ok else f"Start launcher failed ({menu_detail})")

            # Enter in the Start launcher launches YeeYee Settings.
            settings_ppm = artifacts / "yee-settings.ppm"
            settings_png = artifacts / "yee-settings.png"
            settings_open = False
            settings_detail = "Start launcher not open"
            if menu_ok:
                qmp_key("ret")
                settings_open = wait_proc("yee-settings", 10.0)
                if not settings_open:
                    # Retry: the keyboard focus may have needed a moment after the panel opened.
                    qmp_key("ret")
                    settings_open = wait_proc("yee-settings", 6.0)
                if settings_open:
                    time.sleep(1.8)
                    shot = qmp_screendump(str(settings_ppm)) and settings_ppm.is_file()
                    if shot:
                        try:
                            diff = ppm_diff_ratio(ppm, settings_ppm)
                            ppm_to_png(settings_ppm, settings_png)
                            senv = run_cmd(
                                "echo; pid=$(pidof yee-settings | awk '{print $1}'); "
                                "if [ -n \"$pid\" ]; then tr '\\0' '\\n' < /proc/$pid/environ | grep -E '^(WAYLAND_DISPLAY|QT_QPA_PLATFORM)='; fi; echo YEE_END",
                                "YEE_END", timeout=6.0)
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
            check(names[12], settings_open,
                  settings_detail if settings_open else f"YeeYee Settings did not open from the Start launcher ({settings_detail})")

            # Alt+F4 closes the Settings window and returns to the desktop.
            closed_ppm = artifacts / "yee-settings-closed.ppm"
            close_ok = False
            close_detail = "Settings window not open"
            if settings_open:
                qmp_key("alt", "f4")
                gone = wait_gone("yee-settings", 10.0)
                if gone:
                    time.sleep(1.2)
                    if qmp_screendump(str(closed_ppm)) and closed_ppm.is_file():
                        try:
                            back_diff = ppm_diff_ratio(ppm, closed_ppm)
                            close_ok = back_diff < 0.02
                            close_detail = f"yee-settings exited; screen diff {back_diff:.1%} vs desktop"
                        except Exception as exc:  # noqa: BLE001
                            close_detail = f"screendump error: {exc}"
                if not gone:
                    close_detail = "yee-settings still running after Alt+F4"
            check(names[13], close_ok, close_detail if close_ok else f"Alt+F4 close failed ({close_detail})")

            # Super+E launches YeeYee Files.
            files_ppm = artifacts / "yee-files.ppm"
            files_png = artifacts / "yee-files.png"
            files_open = False
            files_detail = "desktop not restored"
            if close_ok:
                qmp_key("meta_l", "e")
                files_open = wait_proc("yee-files", 10.0)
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
                    files_detail = "yee-files did not start"
                # Close the Files window to leave a clean session.
                if files_open:
                    qmp_key("alt", "f4")
                    wait_gone("yee-files", 8.0)
            check(names[14], files_open,
                  files_detail if files_open else f"YeeYee Files did not open ({files_detail})")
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
    parser.add_argument("--iso", default=str(ROOT / "build/iso-out/yeeyeeos-0.7.0-dev-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/iso-test-artifacts"))
    parser.add_argument("--keep", action="store_true")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
