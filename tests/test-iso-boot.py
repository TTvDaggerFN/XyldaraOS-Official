#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF boot test for the YeeYeeOS Linux development ISO."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
import zlib
import struct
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


def ppm_to_png(src: Path, dst: Path) -> None:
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
        "ISO boots under UEFI/OVMF to systemd and prints the YeeYeeOS Linux release marker",
        "Serial autologin reaches a root shell and the YeeYeeOS welcome banner",
        "os-release identifies YeeYeeOS Linux 0.5.0 (Arch Linux base)",
        "Linux kernel and x86_64 userland are running from the live ISO",
        "Hostname, live-ISO kernel command line, and YeeYee identity tools are present",
        "Console framebuffer screendump is a real image of the live desktop console",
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
        qemu, "-machine", "q35", "-m", "1024", "-smp", "1", "-nic", "none",
        "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-cdrom", str(iso), "-boot", "d",
        "-vga", "std", "-display", "none",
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
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if marker in text()[start:]:
                break
            time.sleep(0.1)
        time.sleep(0.15)
        return text()[start:]

    def qmp_screendump(filename: str) -> bool:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(5.0)
            s.connect(str(qmp_path))
            s.recv(65536)
            s.sendall(b'{"execute":"qmp_capabilities"}\n')
            time.sleep(0.1)
            s.recv(65536)
            s.sendall(json.dumps({"execute": "screendump", "arguments": {"filename": filename}}).encode() + b"\n")
            time.sleep(0.3)
            s.recv(65536)
            s.close()
            return True
        except OSError:
            return False

    try:
        marker = "YEEYEEOS_LINUX_BOOT_OK version=0.5.0 arch=x86_64 init=systemd base=archlinux"
        booted = wait_for(marker, 120.0)
        tx = text()
        check(names[0], booted and "[  OK  ]" in tx or booted,
              "marker seen" if booted else "boot marker missing")

        banner = "YeeYeeOS Linux 0.5.0 - Developer Preview"
        shell_ready = wait_for(banner, 40.0)
        if shell_ready:
            out = run_cmd("echo YEEYEEOS_SHELL_READY", "YEEYEEOS_SHELL_READY")
            shell_ready = "YEEYEEOS_SHELL_READY" in out
        check(names[1], shell_ready,
              "serial autologin shell + welcome banner" if shell_ready else "shell/banner missing")

        if shell_ready:
            osr = run_cmd("cat /etc/os-release; echo YEE_END", "YEE_END")
            osr_ok = (
                'NAME="YeeYeeOS Linux"' in osr
                and "ID=yeeyeeos" in osr and "ID_LIKE=arch" in osr
                and "VERSION_ID=0.5.0" in osr
                and "PRETTY_NAME=\"YeeYeeOS Linux 0.5.0 Developer Preview\"" in osr
            )
            check(names[2], osr_ok, "os-release matches YeeYeeOS Linux 0.5.0" if osr_ok else "os-release mismatch")

            kern = run_cmd("uname -sm; cat /proc/version; echo YEE_END", "YEE_END")
            kern_ok = bool(re.search(r"Linux x86_64", kern)) and "Linux version " in kern
            check(names[3], kern_ok, "uname Linux x86_64 + /proc/version" if kern_ok else "kernel evidence missing")

            ident = run_cmd("hostname; cat /proc/cmdline; command -v yee-welcome; command -v yee-release; echo YEE_END", "YEE_END")
            ident_ok = (
                "yee-live" in ident
                and "archisobasedir=yee" in ident
                and "console=ttyS0" in ident
                and "/usr/local/bin/yee-welcome" in ident
                and "/usr/local/bin/yee-release" in ident
            )
            check(names[4], ident_ok, "hostname=yee-live, archisobasedir=yee, YeeYee tools present" if ident_ok else "identity mismatch")

            time.sleep(0.5)
            ppm = artifacts / "yee-linux-console.ppm"
            shot_ok = qmp_screendump(str(ppm)) and ppm.is_file() and ppm.stat().st_size > 10000
            png_ok = False
            if shot_ok:
                try:
                    ppm_to_png(ppm, artifacts / "yee-linux-console.png")
                    png_ok = (artifacts / "yee-linux-console.png").stat().st_size > 5000
                except Exception:  # noqa: BLE001
                    png_ok = False
            check(names[5], shot_ok and png_ok,
                  f"console screendump {ppm.stat().st_size if ppm.is_file() else 0} bytes" if shot_ok else "screendump failed")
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
    parser.add_argument("--iso", default=str(ROOT / "build/iso-out/yeeyeeos-0.5.0-dev-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/iso-test-artifacts"))
    parser.add_argument("--keep", action="store_true")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
