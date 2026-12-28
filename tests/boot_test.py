#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""Automated QEMU + OVMF boot, shell, ring-3 scheduler, framebuffer, and panic test."""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def find_ovmf_dir() -> Path:
    candidates = []
    if os.environ.get("OVMF_DIR"):
        candidates.append(Path(os.environ["OVMF_DIR"]))
    candidates += [
        Path("/usr/share/OVMF"),
        Path("/usr/share/ovmf"),
        Path("/usr/share/edk2/ovmf"),
        Path.home() / "toolchain/root/usr/share/OVMF",
    ]
    for candidate in candidates:
        if (candidate / "OVMF_CODE_4M.fd").is_file() and (candidate / "OVMF_VARS_4M.fd").is_file():
            return candidate
    raise RuntimeError("OVMF_CODE_4M.fd / OVMF_VARS_4M.fd not found; set OVMF_DIR")


def ppm_to_png(ppm_path: Path, png_path: Path) -> None:
    data = ppm_path.read_bytes()
    if not data.startswith(b"P6"):
        raise RuntimeError(f"unexpected screendump format in {ppm_path}")
    pos = 0
    tokens: list[bytes] = []
    while len(tokens) < 4:
        while pos < len(data) and data[pos : pos + 1].isspace():
            pos += 1
        if data[pos : pos + 1] == b"#":
            while pos < len(data) and data[pos : pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos : pos + 1].isspace():
            pos += 1
        tokens.append(data[start:pos])
    if tokens[0] != b"P6" or int(tokens[3]) != 255:
        raise RuntimeError(f"unsupported PPM header {tokens[:4]!r}")
    width, height = int(tokens[1]), int(tokens[2])
    pos += 1  # single whitespace byte after maxval
    pixels = data[pos : pos + width * height * 3]
    if len(pixels) != width * height * 3:
        raise RuntimeError("PPM pixel payload is truncated")

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(
            ">I", zlib.crc32(tag + payload) & 0xFFFFFFFF
        )

    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * stride : (y + 1) * stride])
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    png += chunk(b"IEND", b"")
    png_path.write_bytes(png)


class QemuSession:
    def __init__(self, iso: Path, work: Path, qemu: str, ovmf_dir: Path, use_kvm: bool, smp: int = 1):
        self.iso = iso
        self.work = work
        self.work.mkdir(parents=True, exist_ok=True)
        self.serial = work / "serial.log"
        self.monitor_sock = work / "monitor.sock"
        self.qmp_sock = work / "qmp.sock"
        self.vars = work / "OVMF_VARS.fd"
        self.log = work / "qemu.log"
        for p in (self.serial, self.monitor_sock, self.qmp_sock, self.vars, self.log):
            try:
                p.unlink()
            except FileNotFoundError:
                pass
        shutil.copyfile(ovmf_dir / "OVMF_VARS_4M.fd", self.vars)

        cmd = [
            qemu, "-machine", "q35", "-m", "256M", "-smp", str(smp), "-nic", "none",
            "-drive", f"if=pflash,format=raw,unit=0,readonly=on,file={ovmf_dir / 'OVMF_CODE_4M.fd'}",
            "-drive", f"if=pflash,format=raw,unit=1,file={self.vars}",
            "-cdrom", str(iso), "-boot", "d", "-vga", "std", "-display", "none",
            "-serial", f"file:{self.serial}",
            "-monitor", f"unix:{self.monitor_sock},server=on,wait=off",
            "-qmp", f"unix:{self.qmp_sock},server=on,wait=off",
            "-no-reboot",
        ]
        if os.environ.get("QEMU_DATADIR"):
            cmd += ["-L", os.environ["QEMU_DATADIR"]]
        if use_kvm:
            cmd += ["-accel", "kvm", "-cpu", "host"]
        else:
            cmd += ["-accel", "tcg", "-cpu", "qemu64"]
        self.qemu_cmd = cmd
        self.proc: subprocess.Popen[bytes] | None = None
        self._log_file = None
        self._qmp: socket.socket | None = None
        self._qmp_file = None

    def start(self) -> None:
        self._log_file = open(self.log, "wb")
        self.proc = subprocess.Popen(self.qemu_cmd, stdout=self._log_file, stderr=subprocess.STDOUT)

    def stop(self) -> None:
        if self.proc is not None and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                try:
                    self.proc.wait(timeout=6)
                except subprocess.TimeoutExpired:
                    pass
        if self._qmp_file is not None:
            try:
                self._qmp_file.close()
            except OSError:
                pass
            self._qmp_file = None
        if self._qmp is not None:
            try:
                self._qmp.close()
            except OSError:
                pass
            self._qmp = None
        if self._log_file is not None:
            self._log_file.close()
            self._log_file = None

    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    def serial_text(self) -> str:
        try:
            return self.serial.read_bytes().decode("utf-8", "replace").replace("\r", "")
        except FileNotFoundError:
            return ""

    def wait_for(self, needle: str, timeout: float, start: int = 0) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in self.serial_text()[start:]:
                return True
            if not self.alive():
                return False
            time.sleep(0.02)
        return needle in self.serial_text()[start:]

    def monitor(self, command: str, settle: float = 0.05) -> None:
        for _ in range(50):
            if self.monitor_sock.exists():
                break
            time.sleep(0.05)
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(5)
        s.connect(str(self.monitor_sock))
        time.sleep(0.04)
        try:
            s.recv(65536)
        except OSError:
            pass
        s.sendall((command + "\n").encode())
        time.sleep(settle)
        try:
            s.recv(65536)
        except OSError:
            pass
        s.close()

    def qmp(self, execute: str, arguments: dict | None = None) -> dict:
        """Send one QMP command over a persistent socket and return its reply."""
        if self._qmp is None:
            for _ in range(50):
                if self.qmp_sock.exists():
                    break
                time.sleep(0.05)
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(5)
            s.connect(str(self.qmp_sock))
            f = s.makefile("rwb", buffering=0)
            f.readline()  # QMP greeting
            f.write((json.dumps({"execute": "qmp_capabilities"}) + "\n").encode())
            while True:
                resp = json.loads(f.readline())
                if "event" not in resp:
                    break
            if "error" in resp:
                raise RuntimeError(f"QMP capabilities failed: {resp['error']}")
            self._qmp = s
            self._qmp_file = f
        command: dict[str, object] = {"execute": execute}
        if arguments is not None:
            command["arguments"] = arguments
        self._qmp_file.write((json.dumps(command) + "\n").encode())
        while True:
            resp = json.loads(self._qmp_file.readline())
            if "event" not in resp:
                break
        if "error" in resp:
            raise RuntimeError(f"QMP {execute} failed: {resp['error']}")
        return resp

    def capture(self, name: str, screenshots: Path) -> Path:
        screenshots.mkdir(parents=True, exist_ok=True)
        ppm = screenshots / f"{name}.ppm"
        png = screenshots / f"{name}.png"
        try:
            ppm.unlink()
        except FileNotFoundError:
            pass
        self.monitor(f"screendump {ppm}", settle=0.35)
        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline and (not ppm.exists() or ppm.stat().st_size == 0):
            time.sleep(0.03)
        if not ppm.exists():
            raise RuntimeError(f"screendump did not create {ppm}")
        time.sleep(0.05)
        ppm_to_png(ppm, png)
        ppm.unlink()
        return png

    def send_text(self, text: str, enter: bool = True) -> None:
        keymap = {" ": "spc", "-": "minus", ".": "dot", "/": "slash", "=": "equal"}
        for ch in text:
            key = keymap.get(ch, ch)
            self.monitor(f"sendkey {key} 12", settle=0.045)
        if enter:
            self.monitor("sendkey ret 12", settle=0.06)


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
    shots = artifacts / "screenshots"
    shots.mkdir(parents=True, exist_ok=True)

    checks: list[dict[str, object]] = []
    failures: list[str] = []

    def check(name: str, ok: bool, detail: str = "") -> bool:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})
        print(f"{'PASS' if ok else 'FAIL'}: {name}" + (f" ({detail})" if detail else ""))
        if not ok:
            failures.append(name)
        return ok

    q = QemuSession(iso, artifacts / "run", qemu, ovmf_dir, use_kvm)
    t0 = time.monotonic()
    try:
        q.start()
        ok = q.wait_for("YEEYEE_SPLASH_READY", 30.0)
        check("UEFI bootloader reaches splash", ok, f"{time.monotonic() - t0:.2f}s")
        if not ok:
            raise RuntimeError("splash marker missing; see serial.log")
        splash_at = time.monotonic()
        splash_png = q.capture("boot-splash", shots)
        check("UEFI splash screendump captured", splash_png.is_file() and splash_png.stat().st_size > 10000,
              f"{splash_png.stat().st_size} bytes")

        ok = q.wait_for("YEEYEEOS_BOOT_OK", 20.0)
        if ok:
            # The serial marker is written character by character; wait for the
            # rest of the BOOT_OK line before matching its fields.
            q.wait_for("mode=1280x800 ticks=", 2.0)
        tx = q.serial_text()
        check("Kernel hands off and reports BOOT_OK", ok)
        m = re.search(r"YEEYEEOS_BOOT_OK version=([0-9.]+) codename=(\S+) arch=x86-64 mode=(\d+x\d+)", tx)
        check("BOOT_OK reports version 0.3.0 and 1280x800", bool(m and m.group(1) == "0.3.0" and m.group(3) == "1280x800"),
              m.group(0) if m else "no match")
        check("BootInfo copied from UEFI loader", "[KERNEL] BootInfo copied" in tx)
        check("Private page tables active", "Private 4 GiB identity page tables active" in tx)
        check("CPU identification works", "[KERNEL] CPU:" in tx)
        check("PMM self-test passes", "PMM alloc/write/free self-test: PASS" in tx)
        check("Kernel heap self-test passes", "self-test: PASS" in tx)
        check("System timer delivers interrupts", bool(re.search(r"timer ticks after IRQ test: ([1-9]\d*)", tx)))
        check("Bootloader log shows config load", "config loaded: kernel=EFI\\YEEYEE\\kernel.elf" in tx)
        check("TSS, syscall MSRs and scheduler initialise",
              "TSS/IST, syscall MSRs and scheduler ready (syscall=yes nx=yes)" in tx)
        check("Kernel ELF64 loader rejects malformed headers",
              "[KERNEL] ELF64 loader self-test: PASS" in tx)
        check("Scheduler priority aging self-test passes",
              "[KERNEL] Scheduler priority aging self-test: PASS" in tx)
        check("IPC subsystem initialises (pipes and message queues)",
              "[KERNEL] IPC ready: pipes and message queues; kworker + idle tasks" in tx)
        check("Kernel stack canary is active",
              "[KERNEL] Stack canary: active (global guard, stack-protector-strong)" in tx)
        cpu_state = re.search(r"YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on", tx)
        check("CPU state hardening: XSAVE, AVX, SMEP and SMAP active",
              bool(cpu_state),
              cpu_state.group(0) if cpu_state else "expected fpu=xsave sse=on smep=on smap=on avx=on")

        hw_blocks = re.findall(r"YEEYEEOS_HW_BEGIN\n(.*?)YEEYEEOS_HW_END devices=(\d+)", tx, re.S)
        hw_body = hw_blocks[0][0] if hw_blocks else ""
        hw_count = int(hw_blocks[0][1]) if hw_blocks else -1
        hw_devices = re.findall(
            r"YEEYEEOS_PCI bus=(\d+) slot=(\d+) func=(\d+) vendor=0x([0-9a-fA-F]{4}) "
            r"device=0x([0-9a-fA-F]{4}) class=0x([0-9a-fA-F]{6})",
            hw_body,
        )
        hw_has_host = any(bus == "0" and slot == "0" and cls.lower().startswith("06")
                          for bus, slot, _, _, _, cls in hw_devices)
        hw_has_display = any(cls.lower().startswith("03") for _, _, _, _, _, cls in hw_devices)
        check("Boot hardware inventory lists PCI devices",
              bool(hw_blocks) and hw_count == len(hw_devices) and hw_count >= 2
              and "YEEYEEOS_HW cpu_vendor=" in hw_body and "YEEYEEOS_HW ram_mib=" in hw_body
              and "YEEYEEOS_HW fb=1280x800" in hw_body and "YEEYEEOS_HW rsdp=" in hw_body
              and hw_has_host and hw_has_display,
              f"{len(hw_devices)} PCI device(s), markers={bool(hw_blocks)}")

        time.sleep(0.35)
        kernel_png = q.capture("kernel-console", shots)
        check("Kernel console screendump captured", kernel_png.is_file() and kernel_png.stat().st_size > 10000,
              f"{kernel_png.stat().st_size} bytes")
        kworker_ok = q.wait_for("YEEYEEOS_KTHREAD name=kworker ready", 5.0)
        check("Kernel idle task and kworker kernel thread run", kworker_ok)

        # Interactive PS/2 keyboard and shell command tests.
        serial_pos = len(q.serial_text())
        q.send_text("help")
        ok = q.wait_for("panic   - trigger UD2 diagnostic (QA only)", 5.0, start=serial_pos)
        check("Keyboard input reaches shell: help", ok and "yee> help" in q.serial_text()[serial_pos:])

        serial_pos = len(q.serial_text())
        q.send_text("mem")
        ok = q.wait_for("cr3: 0x", 5.0, start=serial_pos)
        tx2 = q.serial_text()[serial_pos:]
        check("Shell command: mem", ok and "MEMORY DIAGNOSTICS" in tx2 and "free pages:" in tx2)

        serial_pos = len(q.serial_text())
        q.send_text("echo yee yee")
        ok = q.wait_for("\nyee yee\n", 5.0, start=serial_pos)
        check("Shell command: echo", ok and "yee> echo yee yee" in q.serial_text()[serial_pos:])

        serial_pos = len(q.serial_text())
        q.send_text("status")
        ok = q.wait_for("pmm_test=pass heap_test=pass interrupts=active", 5.0, start=serial_pos)
        check("Shell command: status", ok)

        serial_pos = len(q.serial_text())
        q.send_text("hw")
        ok = q.wait_for(f"YEEYEEOS_HW_END devices={hw_count}\n", 8.0, start=serial_pos)
        tx_hw = q.serial_text()[serial_pos:]
        hw_pci_again = re.findall(r"YEEYEEOS_PCI bus=", tx_hw)
        check("Shell command: hw",
              ok and "yee> hw" in tx_hw and "HARDWARE INVENTORY" in tx_hw
              and "CPU:" in tx_hw and "RAM:" in tx_hw and "FRAMEBUFFER:" in tx_hw
              and "ACPI RSDP:" in tx_hw and "PCI DEVICES:" in tx_hw
              and len(hw_pci_again) == hw_count,
              f"{len(hw_pci_again)} PCI device(s)")

        serial_pos = len(q.serial_text())
        q.send_text("sched")
        ok = q.wait_for("kworker: prio=2 loops=", 5.0, start=serial_pos)
        tx_sched = q.serial_text()[serial_pos:]
        loops_m = re.search(r"kworker: prio=2 loops=(\d+) state=", tx_sched)
        check("Shell command: sched shows priority scheduler and kworker loops",
              ok and "SCHEDULER (multi-CPU, priority + aging)" in tx_sched
              and "idle: prio=0" in tx_sched and bool(loops_m) and int(loops_m.group(1)) >= 1
              and "YEEYEEOS_SCHED cpu=0 switches=" in tx_sched,
              f"kworker loops={loops_m.group(1) if loops_m else 'missing'}")

        time.sleep(0.25)
        shell_png = q.capture("kernel-shell", shots)
        check("Shell session screendump captured", shell_png.is_file() and shell_png.stat().st_size > 10000,
              f"{shell_png.stat().st_size} bytes")

        # Ring-3 process, syscall, scheduler and fault-isolation demo.
        serial_pos = len(q.serial_text())
        q.send_text("user")
        waiting = q.wait_for("YEEYEEOS_USER pid=5 read-wait", 15.0, start=serial_pos)
        if waiting:
            q.send_text("hi")
        ok = q.wait_for("YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2", 25.0, start=serial_pos)
        tx_user = q.serial_text()[serial_pos:]
        check("Ring-3 user demo completes", ok and "YEEYEEOS_PROC_DONE spawned=7 exited=5 faults=2" in tx_user,
              "7 spawned, 5 exited, 2 faults" if ok else "timeout")

        step_lines = [(int(a), int(b), int(c)) for a, b, c in
                      re.findall(r"YEEYEEOS_USER pid=(\d+) step=(\d+) tick=(\d+)", tx_user)]
        steps_ok = len(step_lines) == 10 and all(
            any(p == pid and st == step for p, st, _ in step_lines)
            for pid in (1, 2) for step in range(5)
        )
        check("User write/getpid/ticks/exit syscalls work",
              steps_ok and "YEEYEEOS_USER pid=1 exit" in tx_user and "YEEYEEOS_USER pid=2 exit" in tx_user,
              f"{len(step_lines)} step reports")
        seq = [p for p, _, _ in step_lines]
        transitions = sum(1 for a, b in zip(seq, seq[1:]) if a != b)
        check("PIT timer preempts ring-3 processes (interleaved steps)", transitions >= 4,
              f"{transitions} pid transitions across {len(seq)} steps")
        check("Syscall pointer, number, and descriptor validation",
              "YEEYEEOS_USER pid=1 badptr=rejected" in tx_user
              and "YEEYEEOS_USER pid=1 badcall=rejected" in tx_user
              and "YEEYEEOS_USER pid=1 badread=rejected" in tx_user
              and "YEEYEEOS_USER pid=1 badfd=rejected" in tx_user,
              "bad pointer, unknown call, bad read pointer, and bad fd rejected")
        check("fork creates a child and exec loads the static ELF64 program",
              "YEEYEEOS_PROC_FORK parent=1 pid=7" in tx_user
              and bool(re.search(r"YEEYEEOS_PROC_EXEC pid=7 entry=0x8000000000", tx_user))
              and "YEEYEEOS_USER pid=7 exec=ok" in tx_user
              and "exec=fail" not in tx_user,
              "parent=1, child pid=7, ELF entry 0x8000000000")
        check("Pipe blocks the reader and carries data from the child",
              "YEEYEEOS_TASK_BLOCK pid=1 wait=pipe-read" in tx_user
              and "YEEYEEOS_USER pid=1 pipe=ok" in tx_user
              and "pipe=fail" not in tx_user,
              "blocking pipe-read wake path and hello-pipe payload")
        check("Message queue carries data between processes",
              "YEEYEEOS_USER pid=1 msg=ok" in tx_user and "msg=fail" not in tx_user,
              "key=1 queue delivered hello-msg")
        check("waitpid reaps the child and delivers exit status 7",
              "YEEYEEOS_USER pid=1 waitpid=ok status=7" in tx_user
              and "YEEYEEOS_PROC_EXIT pid=7 status=7" in tx_user
              and "waitpid=fail" not in tx_user,
              "child exit status delivered to parent")
        check("brk grows the per-process heap and rejects guard overflow",
              "YEEYEEOS_USER pid=6 brk=ok" in tx_user
              and "YEEYEEOS_USER pid=6 brkguard=rejected" in tx_user
              and "brk=fail" not in tx_user,
              "writable heap page plus out-of-range brk rejected")
        check("setprio and sleep syscalls work in ring 3",
              "YEEYEEOS_USER pid=6 prio=ok" in tx_user
              and "YEEYEEOS_USER pid=6 sleep=ok" in tx_user
              and "prio=fail" not in tx_user and "sleep=fail" not in tx_user,
              "priority 8 accepted, priority 0 rejected, 5-tick sleep observed")
        block_at = tx_user.find("YEEYEEOS_TASK_BLOCK pid=5 wait=console")
        wake_at = tx_user.find("YEEYEEOS_TASK_WAKE pid=5 wait=console")
        read_ok_at = tx_user.find("YEEYEEOS_USER pid=5 read=ok line=hi")
        check("Blocking console read waits for keyboard input",
              waiting and "YEEYEEOS_USER pid=5 read-wait" in tx_user
              and block_at >= 0 and wake_at > block_at,
              f"block_at={block_at} wake_at={wake_at}")
        check("Keyboard IRQ wakes read and copy_to_user delivers bytes",
              read_ok_at > wake_at >= 0
              and "YEEYEEOS_PROC_EXIT pid=5 status=0" in tx_user
              and "read=error" not in tx_user,
              f"read_ok_at={read_ok_at}")
        check("User write to RX code page faults only that process",
              "YEEYEEOS_USER pid=3 fault-test" in tx_user
              and bool(re.search(r"YEEYEEOS_PROC_FAULT pid=3 vector=14 [^\n]*error=0x7\b", tx_user))
              and "fault-test-survived" not in tx_user)
        check("NX stack blocks code execution and kills only that process",
              "YEEYEEOS_USER pid=4 nx-test" in tx_user
              and bool(re.search(r"YEEYEEOS_PROC_FAULT pid=4 vector=14 [^\n]*error=0x15\b", tx_user))
              and "nx-test-survived" not in tx_user)
        check("Healthy user processes exit cleanly after sibling faults",
              "YEEYEEOS_PROC_EXIT pid=1 status=0" in tx_user
              and "YEEYEEOS_PROC_EXIT pid=2 status=0" in tx_user
              and "YEEYEEOS_PROC_EXIT pid=5 status=0" in tx_user
              and "YEEYEEOS_PROC_EXIT pid=6 status=0" in tx_user
              and "YEEYEEOS_KERNEL_PANIC" not in tx_user)
        check("XSAVE/XRSTOR preserves SSE state across preemption",
              "YEEYEEOS_USER pid=1 sse=ok" in tx_user
              and "YEEYEEOS_USER pid=2 sse=ok" in tx_user
              and "sse=corrupt" not in tx_user,
              "both healthy processes kept distinct XMM values")
        check("XSAVE/XRSTOR preserves AVX YMM state across preemption",
              "YEEYEEOS_USER pid=1 avx=ok" in tx_user
              and "YEEYEEOS_USER pid=2 avx=ok" in tx_user
              and "avx=corrupt" not in tx_user
              and "avx=skip" not in tx_user,
              "both healthy processes kept distinct 256-bit YMM values")

        time.sleep(0.25)
        proc_png = q.capture("kernel-processes", shots)
        check("Kernel process scheduler screendump captured",
              proc_png.is_file() and proc_png.stat().st_size > 10000, f"{proc_png.stat().st_size} bytes")

        serial_pos = len(q.serial_text())
        q.send_text("echo scheduler alive")
        ok = q.wait_for("\nscheduler alive\n", 5.0, start=serial_pos)
        check("Shell resumes after user demo", ok and "yee> echo scheduler alive" in q.serial_text()[serial_pos:])

        # Exception path: UD2 must enter the #UD handler and halt with a panic report.
        serial_pos = len(q.serial_text())
        q.send_text("panic")
        ok = q.wait_for("YEEYEEOS_KERNEL_PANIC vector=6 name=INVALID OPCODE", 5.0, start=serial_pos)
        tx3 = q.serial_text()[serial_pos:]
        check("UD2 triggers exception #6 panic handler", ok and "YEEYEEOS_KERNEL_PANIC_DETAIL RIP 0x" in tx3)
        time.sleep(0.25)
        panic_png = q.capture("kernel-panic", shots)
        check("Kernel panic screendump captured", panic_png.is_file() and panic_png.stat().st_size > 10000,
              f"{panic_png.stat().st_size} bytes")
    except Exception as exc:  # noqa: BLE001 - report any test harness failure
        check("Test harness completed all stages", False, str(exc))
    finally:
        q.stop()
        (artifacts / "serial.log").write_text(q.serial_text(), encoding="utf-8")
        (artifacts / "qemu.log").write_bytes(q.log.read_bytes() if q.log.exists() else b"")

    summary = {
        "iso": str(iso),
        "iso_sha256": __import__("hashlib").sha256(iso.read_bytes()).hexdigest(),
        "emulator": "qemu-system-x86_64",
        "firmware": str(ovmf_dir),
        "acceleration": "kvm" if use_kvm else "tcg",
        "duration_seconds": round(time.monotonic() - t0, 2),
        "failures": failures,
        "checks": checks,
    }
    (artifacts / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"\n{len(checks) - len(failures)}/{len(checks)} checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/test-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
