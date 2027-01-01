#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
"""QEMU hardware-profile matrix test for the XYLDARA OS 0.7.0 development ISO.

Boots the live ISO under several QEMU hardware profiles (memory size, CPU
count, machine/chipset, CD-ROM bus, display adapter, NIC model, and TCG
software emulation without KVM). Each profile is a fresh VM with fresh OVMF
variables. The test checks the boot marker, the serial root shell, the kernel
command line, the hardware detection report `xyldara-hwd --json` (DMI product,
CPU cores, memory, GPU, storage, network, audio, microcode), DHCP on the
emulated NIC, the login screen on tty1 (journal marker, processes, QMP
screendump), and a clean power-off.

Usage: source ~/toolchain/env.sh; python3 tests/test-hw-matrix.py \
           --iso build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso

Exit codes: 0 all profiles passed, 1 a profile failed, 2 usage/setup error.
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
ANSI_ESCAPE_RE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")

# Hardware profiles. `expect` holds the facts that xyldara-hwd must report.
PROFILES: list[dict] = [
    {
        "name": "q35-1536-2cpu",
        "desc": "q35 chipset, 1536 MiB, 2 vCPU, KVM, virtio VGA, virtio-net, SATA CD-ROM (baseline)",
        "machine": "q35", "mem": 1536, "cpus": 2, "accel": "kvm",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "default",
        "expect": {"chipset": "Q35", "mem_min": 1376, "mem_max": 1516, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
    {
        "name": "q35-1024-2cpu",
        "desc": "q35 chipset, 1024 MiB (low memory), 2 vCPU, KVM, virtio VGA, virtio-net, SATA CD-ROM",
        "machine": "q35", "mem": 1024, "cpus": 2, "accel": "kvm",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "default",
        "expect": {"chipset": "Q35", "mem_min": 864, "mem_max": 1004, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
    {
        "name": "q35-2048-2cpu",
        "desc": "q35 chipset, 2048 MiB, 2 vCPU, KVM, virtio VGA, virtio-net, SATA CD-ROM",
        "machine": "q35", "mem": 2048, "cpus": 2, "accel": "kvm",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "default",
        "expect": {"chipset": "Q35", "mem_min": 1888, "mem_max": 2028, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
    {
        "name": "q35-1536-1cpu",
        "desc": "q35 chipset, 1536 MiB, 1 vCPU, KVM, virtio VGA, virtio-net, SATA CD-ROM",
        "machine": "q35", "mem": 1536, "cpus": 1, "accel": "kvm",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "default",
        "expect": {"chipset": "Q35", "mem_min": 1376, "mem_max": 1516, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
    {
        "name": "pc-1536-2cpu",
        "desc": "i440FX (pc) chipset, 1536 MiB, 2 vCPU, KVM, virtio VGA, virtio-net, IDE CD-ROM",
        "machine": "pc", "mem": 1536, "cpus": 2, "accel": "kvm",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "default",
        "expect": {"chipset": "i440FX", "mem_min": 1376, "mem_max": 1516, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
    {
        "name": "q35-scsi-1536-2cpu",
        "desc": "q35 chipset, 1536 MiB, 2 vCPU, KVM, virtio VGA, virtio-net, virtio-scsi CD-ROM",
        "machine": "q35", "mem": 1536, "cpus": 2, "accel": "kvm",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "scsi",
        "expect": {"chipset": "Q35", "mem_min": 1376, "mem_max": 1516, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
    {
        "name": "q35-stdvga-e1000-1536-2cpu",
        "desc": "q35 chipset, 1536 MiB, 2 vCPU, KVM, std VGA (bochs-drm), Intel e1000 NIC, SATA CD-ROM",
        "machine": "q35", "mem": 1536, "cpus": 2, "accel": "kvm",
        "vga": "std", "nic": "e1000", "cdrom": "default",
        "expect": {"chipset": "Q35", "mem_min": 1376, "mem_max": 1516, "gpu": "std",
                   "storage_needle": "/dev/sr0", "nic_driver": "e1000"},
    },
    {
        "name": "q35-tcg-1536-2cpu",
        "desc": "q35 chipset, 1536 MiB, 2 vCPU, TCG software emulation (no KVM, qemu64 CPU), virtio VGA, virtio-net, SATA CD-ROM",
        "machine": "q35", "mem": 1536, "cpus": 2, "accel": "tcg",
        "vga": "virtio", "nic": "virtio-net-pci", "cdrom": "default",
        "expect": {"chipset": "Q35", "mem_min": 1376, "mem_max": 1516, "gpu": "virtio",
                   "storage_needle": "/dev/sr0", "nic_driver": "virtio_net"},
    },
]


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


def strip_ansi(text: str) -> str:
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
            if max(r, g, b) >= 24:
                lit += 1
            if r >= 96 and r >= 2 * g and r >= 2 * b:
                accent += 1
            if min(r, g, b) >= 168:
                bright += 1
    return {
        "width": width,
        "height": height,
        "lit_ratio": lit / samples if samples else 0.0,
        "accent_ratio": accent / samples if samples else 0.0,
        "bright_ratio": bright / samples if samples else 0.0,
    }


def profile_qemu_args(profile: dict, qemu: str, iso: Path, ovmf_dir: Path,
                      vars_path: Path, qmp_path: Path) -> list[str]:
    kvm = profile["accel"] == "kvm"
    cmd = [
        qemu, "-machine", profile["machine"], "-m", str(profile["mem"]),
        "-smp", str(profile["cpus"]),
        "-nic", f"user,model={profile['nic']}",
        "-audiodev", "none,id=snd0", "-device", "intel-hda",
        "-device", "hda-duplex,audiodev=snd0",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-boot", "d",
        "-vga", profile["vga"],
        "-device", "virtio-tablet-pci", "-device", "virtio-keyboard-pci",
        "-display", "none",
        "-serial", "stdio", "-monitor", "none",
        "-qmp", f"unix:{qmp_path},server=on,wait=off",
    ]
    if profile["cdrom"] == "scsi":
        cmd += [
            "-drive", f"if=none,id=cd0,media=cdrom,format=raw,file={iso}",
            "-device", "virtio-scsi-pci,id=scsi0",
            "-device", "scsi-cd,drive=cd0,bus=scsi0.0",
        ]
    else:
        cmd += ["-cdrom", str(iso)]
    if os.environ.get("QEMU_DATADIR"):
        cmd += ["-L", os.environ["QEMU_DATADIR"]]
    if kvm:
        cmd += ["-accel", "kvm", "-cpu", "host"]
    else:
        cmd += ["-accel", "tcg", "-cpu", "qemu64"]
    return cmd


def wait_pattern(text_fn, proc, pattern: str, timeout: float) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if pattern in text_fn():
            return True
        if proc.poll() is not None:
            return pattern in text_fn()
        time.sleep(0.2)
    return pattern in text_fn()


def run_profile(profile: dict, qemu: str, iso: Path, ovmf_dir: Path,
                artifacts: Path) -> dict:
    name = profile["name"]
    kvm = profile["accel"] == "kvm"
    scale = 1.0 if kvm else 5.0
    qmp_path = artifacts / f"qmp-{name}.sock"
    vars_path = artifacts / f"OVMF_VARS-{name}.fd"
    for p in (qmp_path, vars_path):
        try:
            p.unlink()
        except OSError:
            pass
    shutil.copyfile(ovmf_dir / "OVMF_VARS_4M.fd", vars_path)
    cmd = profile_qemu_args(profile, qemu, iso, ovmf_dir, vars_path, qmp_path)
    started = time.monotonic()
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
        return wait_pattern(text, proc, pattern, timeout)

    def send(line: str) -> None:
        proc.stdin.write(line.encode() + b"\r")
        proc.stdin.flush()

    def run_cmd(line: str, marker: str, timeout: float = 15.0) -> str:
        start = len(text())
        send(line)
        needle = "\n" + marker
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in text()[start:] or proc.poll() is not None:
                break
            time.sleep(0.1)
        time.sleep(0.15)
        return text()[start:]

    def qmp(command: dict) -> bool:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(8.0)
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

    def has_line(region: str, line: str) -> bool:
        return bool(re.search(r"^" + re.escape(line) + r"\r?$", region, re.M))

    checks: dict[str, bool] = {}
    facts: dict = {}
    details: list[str] = []
    result: dict = {
        "name": name,
        "description": profile["desc"],
        "config": {
            "machine": profile["machine"], "memory_mib": profile["mem"],
            "cpus": profile["cpus"], "acceleration": profile["accel"],
            "cpu_model": "host" if kvm else "qemu64",
            "vga": profile["vga"], "nic_model": profile["nic"],
            "cdrom_bus": "virtio-scsi" if profile["cdrom"] == "scsi" else "default",
        },
        "ok": False,
    }
    ok = False
    detail = "VM did not reach the serial shell"
    try:
        boot_marker = ("XYLDARA_LINUX_BOOT_OK version=0.7.0 arch=x86_64 "
                       "init=systemd base=archlinux")
        banner = "XYLDARA OS 0.7.0 - Developer Preview"
        booted = wait_for(boot_marker, 150.0 * scale)
        boot_seconds = time.monotonic() - started if booted else 0.0
        checks["boot_marker"] = booted
        shell_ready = wait_for(banner, 60.0 * scale)
        shell_ok = False
        if shell_ready:
            for _ in range(5 if not kvm else 3):
                out = run_cmd("echo XYLDARA_HW_SHELL_OK", "XYLDARA_HW_SHELL_OK",
                              timeout=10.0 * scale)
                if "XYLDARA_HW_SHELL_OK" in out:
                    shell_ok = True
                    break
                time.sleep(1.0 * scale)
        checks["serial_shell"] = shell_ok

        cmdline_out = strip_ansi(run_cmd("echo; cat /proc/cmdline; echo HW_CMDLINE_END",
                                         "HW_CMDLINE_END", 10.0)) if shell_ok else ""
        checks["cmdline"] = "archisobasedir=xyldara" in cmdline_out

        hwd_out = strip_ansi(run_cmd(
            "echo; xyldara-hwd --json; echo; echo HW_HWD_END", "HW_HWD_END",
            30.0 * scale)) if shell_ok else ""
        hwd = extract_json(hwd_out)
        hwd_ok = isinstance(hwd, dict) and isinstance(hwd.get("cpu"), dict)
        checks["hwd_json"] = hwd_ok
        if hwd_ok:
            system = hwd.get("system", {})
            cpu = hwd.get("cpu", {})
            memory = hwd.get("memory", {})
            gpus = hwd.get("gpus", [])
            storage = hwd.get("storage", [])
            network = hwd.get("network", {})
            ifaces = network.get("interfaces", []) if isinstance(network, dict) else []
            audio = hwd.get("audio", {})
            firmware = hwd.get("firmware", {})
            facts = {
                "product": system.get("product", ""),
                "vendor": system.get("vendor", ""),
                "bios": system.get("bios", ""),
                "cpu_model": cpu.get("model", ""),
                "cpu_vendor": cpu.get("vendor", ""),
                "cpu_cores": cpu.get("cores"),
                "memory_mib": memory.get("total_mib"),
                "gpus": [{"name": g.get("name", ""), "driver": g.get("driver", "")}
                         for g in gpus if isinstance(g, dict)],
                "storage": [{"name": s.get("name", ""), "type": s.get("type", ""),
                             "transport": s.get("transport", ""),
                             "size_bytes": s.get("size_bytes")}
                            for s in storage if isinstance(s, dict)],
                "network": [{"name": i.get("name", ""), "driver": i.get("driver", ""),
                             "state": i.get("state", "")}
                            for i in ifaces if isinstance(i, dict)],
                "audio_drivers": [c.get("driver", "") for c in audio.get("cards", [])
                                  if isinstance(c, dict)],
                "ucode": firmware.get("ucode", []),
                "linux_firmware": firmware.get("linux_firmware"),
            }
            exp = profile["expect"]
            product = str(facts["product"])
            checks["dmi_product"] = ("Standard PC" in product
                                     and exp["chipset"] in product)
            facts["failed_units"] = None
        else:
            exp = profile["expect"]
        if hwd_ok:
            checks["cpu_cores"] = facts.get("cpu_cores") == profile["cpus"]
            mem = facts.get("memory_mib") or 0
            checks["memory_size"] = exp["mem_min"] <= mem <= exp["mem_max"]
            gpu_text = " ".join(str(g.get("name", "")) + " " + str(g.get("driver", ""))
                                for g in facts.get("gpus", [])).lower()
            want = exp["gpu"]
            if want == "std":
                checks["gpu"] = bool(facts.get("gpus")) and (
                    "bochs" in gpu_text or "std" in gpu_text or "simpledrm" in gpu_text
                    or "efifb" in gpu_text or "vga" in gpu_text)
            else:
                checks["gpu"] = bool(facts.get("gpus")) and "virtio" in gpu_text
            checks["storage"] = any(s.get("name") == exp["storage_needle"]
                                    for s in facts.get("storage", []))
            net_names = [i.get("name", "") for i in facts.get("network", [])]
            checks["network_interface"] = bool(net_names)
            checks["network_driver"] = any(exp["nic_driver"] in str(i.get("driver", ""))
                                           for i in facts.get("network", []))
            checks["audio_device"] = bool(facts.get("audio_drivers"))
            ucode = facts.get("ucode") or []
            checks["microcode_files"] = "intel" in ucode and "amd" in ucode
            checks["linux_firmware"] = facts.get("linux_firmware") is True
        else:
            for key in ("dmi_product", "cpu_cores", "memory_size", "gpu", "storage",
                        "network_interface", "network_driver", "audio_device",
                        "microcode_files", "linux_firmware"):
                checks[key] = False

        svc_out = strip_ansi(run_cmd(
            "echo; echo hwd_state=$(systemctl is-active xyldara-hwd); "
            "echo failed_units=$(systemctl --failed --no-legend --plain 2>/dev/null | wc -l); "
            "echo HW_SVC_END", "HW_SVC_END", 15.0)) if shell_ok else ""
        checks["hwd_service"] = has_line(svc_out, "hwd_state=active")
        m_failed = re.search(r"^failed_units=(\d+)\r?$", svc_out, re.M)
        failed_units = int(m_failed.group(1)) if m_failed else -1
        facts["failed_units"] = failed_units
        checks["no_failed_units"] = failed_units == 0

        net_out = strip_ansi(run_cmd(
            "echo; echo ethernet=$(nmcli -t -f TYPE,STATE device status 2>/dev/null | "
            "grep -c '^ethernet:connected'); "
            "echo ipv4=$(ip -4 -o addr show scope global 2>/dev/null | wc -l); "
            "echo HW_NET_END", "HW_NET_END", 15.0)) if shell_ok else ""
        checks["network_dhcp"] = (has_line(net_out, "ethernet=1")
                                  and not has_line(net_out, "ipv4=0"))

        login_ready = False
        if shell_ok:
            deadline = time.monotonic() + 90.0 * scale
            while time.monotonic() < deadline:
                j_out = strip_ansi(run_cmd(
                    "echo; echo login_ready=$(journalctl -b --no-pager 2>/dev/null | "
                    "grep -c 'XYLDARA_LOGIN_READY version=0.7.0'); echo HW_J_END",
                    "HW_J_END", 12.0 * scale))
                m = re.search(r"^login_ready=(\d+)\r?$", j_out, re.M)
                if m and int(m.group(1)) >= 1:
                    login_ready = True
                    break
                time.sleep(1.5)
        login_seconds = time.monotonic() - started if login_ready else 0.0
        checks["login_ready"] = login_ready
        proc_out = strip_ansi(run_cmd(
            "echo; echo lockscreen=$(pgrep -f 'xyldara-lockscreen' | wc -l); "
            "echo shellprocs=$(pgrep -f '(^|/)(xyldara-shell|labwc)( |$)' | wc -l); "
            "echo HW_PROC_END", "HW_PROC_END", 10.0)) if login_ready else ""
        checks["login_processes"] = (not has_line(proc_out, "lockscreen=0")
                                     and not has_line(proc_out, "shellprocs=0"))

        shot_ok = False
        png_name = f"xyldara-hw-matrix-{name}.png"
        stats: dict = {}
        if login_ready:
            time.sleep(1.0 * scale)
            ppm = artifacts / f"xyldara-hw-matrix-{name}.ppm"
            png = artifacts / png_name
            if qmp({"execute": "screendump", "arguments": {"filename": str(ppm)}}) and ppm.is_file():
                try:
                    stats = ppm_stats(ppm)
                    ppm_to_png(ppm, png)
                    shot_ok = (stats["width"] >= 800 and stats["height"] >= 600
                               and stats["lit_ratio"] >= 0.08
                               and stats["accent_ratio"] >= 0.0004
                               and stats["bright_ratio"] >= 0.003
                               and png.stat().st_size > 8000)
                    result["login_png"] = png_name
                except Exception as exc:  # noqa: BLE001
                    details.append(f"screendump: {exc}")
        checks["login_screen_draws"] = shot_ok
        result["login_screen_stats"] = stats

        off_start = len(text())
        t_down = time.monotonic()
        if shell_ok:
            send("systemctl poweroff")
        deadline = time.monotonic() + 45.0 * scale
        while time.monotonic() < deadline and proc.poll() is None:
            time.sleep(0.2)
        shutdown_secs = time.monotonic() - t_down
        rc = proc.poll()
        shutdown_log = strip_ansi(text()[off_start:])
        checks["poweroff"] = rc == 0 and "reboot: Power down" in shutdown_log

        failed = [k for k, v in checks.items() if not v]
        ok = not failed
        detail = (f"{profile['desc']}: boot {boot_seconds:.1f} s, login screen "
                  f"{login_seconds:.1f} s; product={facts.get('product', '?')!r}, "
                  f"cores={facts.get('cpu_cores')}, memory={facts.get('memory_mib')} MiB, "
                  f"gpu={[g.get('driver') for g in facts.get('gpus', [])]}, "
                  f"storage={[s.get('name') for s in facts.get('storage', [])]}, "
                  f"nic={[i.get('name') + ':' + str(i.get('driver')) for i in facts.get('network', [])]}, "
                  f"audio={facts.get('audio_drivers')}; "
                  f"login screen {stats.get('width', '?')}x{stats.get('height', '?')} "
                  f"lit {stats.get('lit_ratio', 0):.1%}; "
                  f"poweroff rc {rc} in {shutdown_secs:.1f} s; "
                  + ("all checks passed" if ok else "failed checks: " + ", ".join(failed)))
        if details:
            detail += " (" + "; ".join(details) + ")"
        result.update({
            "ok": ok,
            "detail": detail,
            "checks": checks,
            "facts": facts,
            "boot_seconds": round(boot_seconds, 2),
            "login_seconds": round(login_seconds, 2),
            "poweroff_rc": rc,
            "poweroff_seconds": round(shutdown_secs, 2),
        })
    except Exception as exc:  # noqa: BLE001
        result["detail"] = f"error: {exc}"
        ok = False
        detail = result["detail"]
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
        (artifacts / f"serial-{name}.log").write_text(text(), encoding="utf-8",
                                                      errors="replace")
        try:
            qmp_path.unlink()
        except OSError:
            pass
        try:
            vars_path.unlink()
        except OSError:
            pass
    return {"ok": ok, "name": name, "detail": detail, "result": result}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/hw-matrix-artifacts"))
    parser.add_argument("--profiles", default="", help="comma-separated profile names (default: all)")
    parser.add_argument("--list", action="store_true", help="list profile names and exit")
    args = parser.parse_args()
    if args.list:
        for p in PROFILES:
            print(f"{p['name']}: {p['desc']}")
        return 0
    iso = Path(args.iso)
    if not iso.is_file():
        print(f"FAIL: ISO not found: {iso}")
        return 2
    qemu = shutil.which("qemu-system-x86_64")
    if not qemu:
        print("FAIL: qemu-system-x86_64 not found (source the toolchain env)")
        return 2
    ovmf_dir = find_ovmf_dir()
    artifacts = Path(args.artifacts)
    artifacts.mkdir(parents=True, exist_ok=True)
    selected = PROFILES
    if args.profiles:
        wanted = [p.strip() for p in args.profiles.split(",") if p.strip()]
        selected = [p for p in PROFILES if p["name"] in wanted]
        if not selected:
            print(f"FAIL: no profile matches {args.profiles}")
            return 2
    kvm_ok = os.access("/dev/kvm", os.R_OK | os.W_OK) and any(
        "kvm" in p["accel"] for p in selected) and os.environ.get("HW_MATRIX_TCG_ONLY") != "1"
    for p in selected:
        if p["accel"] == "kvm" and not kvm_ok:
            print(f"WARN: /dev/kvm not available; profile {p['name']} will use TCG timing")
    print(f"XYLDARA OS hardware matrix: {len(selected)} QEMU profile(s), ISO {iso.name}, "
          f"KVM {'yes' if kvm_ok else 'no'}, OVMF {ovmf_dir}", flush=True)
    qemu_version = subprocess.run([qemu, "--version"], capture_output=True, text=True,
                                  timeout=15).stdout.strip().splitlines()[0]
    run_started = time.monotonic()
    results = []
    for p in selected:
        print(f"RUN: {p['name']} — {p['desc']}", flush=True)
        r = run_profile(p, qemu, iso, ovmf_dir, artifacts)
        results.append(r["result"])
        print(("PASS: " if r["ok"] else "FAIL: ") + r["name"] + " — " + r["detail"], flush=True)
    duration = time.monotonic() - run_started
    passed = sum(1 for r in results if r["ok"])
    total = len(results)
    evidence = {
        "schema": 1,
        "tool": "xyldara-hw-matrix",
        "version": "0.1.0",
        "iso": {"name": iso.name, "size_bytes": iso.stat().st_size, "sha256": sha256_file(iso)},
        "qemu_version": qemu_version,
        "ovmf_dir": str(ovmf_dir),
        "kvm": kvm_ok,
        "passed": passed,
        "total": total,
        "ok": passed == total,
        "duration_seconds": round(duration, 2),
        "profiles": results,
    }
    out = artifacts / "hardware-qemu-matrix-0.7.0.json"
    out.write_text(json.dumps(evidence, indent=2) + "\n")
    print(f"{passed}/{total} QEMU hardware profiles passed in {duration:.2f}s", flush=True)
    print(f"Evidence: {out}", flush=True)
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
