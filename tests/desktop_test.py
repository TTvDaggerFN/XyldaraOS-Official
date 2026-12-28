#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""QEMU/OVMF tests for the 0.4.0 desktop compositor/window-manager preview."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import time
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))

from boot_test import QemuSession, find_ovmf_dir, ppm_to_png  # noqa: E402

ENTER_RE = re.compile(
    r"YEEYEEOS_DESKTOP_ENTER mode=preview windows=(\d+) width=(\d+) height=(\d+) "
    r"panel=(\d+) dock=(\d+) backbuffer=(0x[0-9a-f]+) bytes=(\d+) free_before=(\d+)"
)
FRAME_RE = re.compile(
    r"YEEYEEOS_DESKTOP_FRAME kind=initial frame=(\d+) damage_rects=(\d+) "
    r"flushed_pixels=(\d+) full_pixels=(\d+) pixcheck=(ok|fail)"
)
FOCUS_RE = re.compile(
    r"YEEYEEOS_DESKTOP_FOCUS prev=(\w+) current=(\w+) window=(\d+) frame=(\d+) "
    r"damage_rects=(\d+) flushed_pixels=(\d+) focus_changes=(\d+)"
)
MOVE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_MOVE window=(\w+) x=(-?\d+) y=(-?\d+) dx=(-?\d+) dy=(-?\d+) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) moves=(\d+)"
)
RESULT_RE = re.compile(
    r"YEEYEEOS_DESKTOP result=(PASS|FAIL) windows=(\d+) frames=(\d+) moves=(\d+) "
    r"focus_changes=(\d+) rects_total=(\d+) flushed_pixels=(\d+) full_pixels=(\d+) "
    r"free_before=(\d+) free_after=(\d+) pixcheck=(ok|fail) bad=(\d+)"
)

FULL_PIXELS = 1280 * 800
CHARCOAL = (27, 31, 30)
BLACK = (11, 13, 12)
PANEL = (20, 24, 23)
PANEL2 = (31, 37, 35)
GREEN = (60, 255, 80)
GOLD = (212, 175, 55)


def parse_ppm(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if not data.startswith(b"P6"):
        raise RuntimeError(f"unexpected screendump format in {path}")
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
    pos += 1
    pixels = data[pos : pos + width * height * 3]
    if len(pixels) != width * height * 3:
        raise RuntimeError("PPM pixel payload is truncated")
    return width, height, pixels


def capture_ppm(q: QemuSession, path: Path) -> tuple[int, int, bytes]:
    try:
        path.unlink()
    except FileNotFoundError:
        pass
    q.monitor(f"screendump {path}", settle=0.4)
    deadline = time.monotonic() + 5.0
    while time.monotonic() < deadline and (not path.exists() or path.stat().st_size == 0):
        time.sleep(0.03)
    if not path.exists() or path.stat().st_size == 0:
        raise RuntimeError(f"screendump did not create {path}")
    time.sleep(0.05)
    return parse_ppm(path)


def pixel(pixels: bytes, width: int, x: int, y: int) -> tuple[int, int, int]:
    i = (y * width + x) * 3
    return pixels[i], pixels[i + 1], pixels[i + 2]


def palette_counts(pixels: bytes, width: int, height: int) -> Counter[tuple[int, int, int]]:
    counts: Counter[tuple[int, int, int]] = Counter()
    for y in range(0, height, 4):
        row = y * width * 3
        for x in range(0, width, 4):
            i = row + x * 3
            counts[(pixels[i], pixels[i + 1], pixels[i + 2])] += 1
    return counts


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
    t0 = time.monotonic()

    def check(name: str, ok: bool, detail: str = "") -> bool:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})
        print(f"{'PASS' if ok else 'FAIL'}: {name}" + (f" ({detail})" if detail else ""))
        if not ok:
            failures.append(name)
        return ok

    names = [
        "desktop enters preview with 4 windows, 4 MiB backbuffer, full initial flush, and pixel check",
        "desktop screendump shows the YeeYee palette, top bar, dock, and focused/unfocused windows",
        "TAB moves focus to Launcher with bounded damage rectangles and updated title-bar colours",
        "WASD moves the focused window with merged damage, exact coordinates, and restored old pixels",
        "ESC exits with PASS, frees the backbuffer, restores the console, and keeps the shell responsive",
    ]

    def fail_rest(reason: str) -> None:
        done = {str(c["name"]) for c in checks}
        for name in names:
            if name not in done:
                check(name, False, reason)

    q = QemuSession(iso, artifacts / "run", qemu, ovmf_dir, use_kvm)
    try:
        q.start()
        if not q.wait_for("YEEYEEOS_BOOT_OK", 30.0):
            fail_rest("boot failed")
        else:
            time.sleep(0.3)
            p = len(q.serial_text())
            q.send_text("desktop")
            enter_wait = q.wait_for("YEEYEEOS_DESKTOP_ENTER", 8.0, start=p)
            frame_wait = q.wait_for("YEEYEEOS_DESKTOP_FRAME", 4.0, start=p)
            time.sleep(0.2)
            tx = q.serial_text()[p:]
            enter_m = ENTER_RE.search(tx)
            frame_m = FRAME_RE.search(tx)
            enter = None
            initial = None
            if enter_m:
                enter = {
                    "windows": int(enter_m.group(1)),
                    "width": int(enter_m.group(2)),
                    "height": int(enter_m.group(3)),
                    "panel": int(enter_m.group(4)),
                    "dock": int(enter_m.group(5)),
                    "backbuffer": int(enter_m.group(6), 16),
                    "bytes": int(enter_m.group(7)),
                    "free_before": int(enter_m.group(8)),
                }
            if frame_m:
                initial = {
                    "frame": int(frame_m.group(1)),
                    "damage_rects": int(frame_m.group(2)),
                    "flushed_pixels": int(frame_m.group(3)),
                    "full_pixels": int(frame_m.group(4)),
                    "pixcheck": frame_m.group(5),
                }
            enter_ok = (
                enter_wait
                and frame_wait
                and enter is not None
                and initial is not None
                and "yee> desktop" in tx
                and "DESKTOP PREVIEW" in tx
                and "YEEYEEOS_KERNEL_PANIC" not in tx
                and enter["windows"] == 4
                and enter["width"] == 1280
                and enter["height"] == 800
                and enter["panel"] == 40
                and enter["dock"] == 72
                and enter["backbuffer"] != 0
                and enter["bytes"] == 4096000
                and enter["free_before"] > 1000
                and initial["frame"] == 1
                and initial["damage_rects"] == 1
                and initial["flushed_pixels"] == FULL_PIXELS
                and initial["full_pixels"] == FULL_PIXELS
                and initial["pixcheck"] == "ok"
            )
            check(
                names[0], enter_ok,
                f"windows={enter['windows'] if enter else 'missing'}, "
                f"backbuffer={hex(enter['backbuffer']) if enter else 'missing'}, "
                f"bytes={enter['bytes'] if enter else 'missing'}, "
                f"initial_flush={initial['flushed_pixels'] if initial else 'missing'}, "
                f"pixcheck={initial['pixcheck'] if initial else 'missing'}",
            )

            preview_ppm = artifacts / "desktop-preview.ppm"
            pw, ph, preview_px = capture_ppm(q, preview_ppm)
            preview_png = shots / "desktop-preview.png"
            ppm_to_png(preview_ppm, preview_png)
            counts = palette_counts(preview_px, pw, ph)
            shot_ok = (
                pw == 1280 and ph == 800
                and pixel(preview_px, pw, 4, 4) == CHARCOAL
                and pixel(preview_px, pw, 10, 50) == BLACK
                and pixel(preview_px, pw, 336, 104) == GREEN
                and pixel(preview_px, pw, 840, 132) == PANEL2
                and pixel(preview_px, pw, 336, 296) == PANEL
                and counts[GREEN] >= 500
                and counts[GOLD] >= 100
                and counts[CHARCOAL] >= 2000
                and counts[PANEL] >= 5000
                and counts[PANEL2] >= 2000
                and preview_png.is_file() and preview_png.stat().st_size > 10000
            )
            check(
                names[1], shot_ok,
                f"size={pw}x{ph}, topbar={pixel(preview_px, pw, 4, 4)}, "
                f"background={pixel(preview_px, pw, 10, 50)}, "
                f"focused_title={pixel(preview_px, pw, 336, 104)}, "
                f"unfocused_title={pixel(preview_px, pw, 840, 132)}, "
                f"palette_green={counts[GREEN]}, gold={counts[GOLD]}",
            )

            # TAB focuses Launcher.
            fp = len(q.serial_text())
            q.monitor("sendkey tab 12", settle=0.1)
            focus_wait = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 4.0, start=fp)
            time.sleep(0.15)
            ftx = q.serial_text()[fp:]
            fm = FOCUS_RE.search(ftx)
            focus = None
            if fm:
                focus = {
                    "prev": fm.group(1),
                    "current": fm.group(2),
                    "window": int(fm.group(3)),
                    "frame": int(fm.group(4)),
                    "damage_rects": int(fm.group(5)),
                    "flushed_pixels": int(fm.group(6)),
                    "focus_changes": int(fm.group(7)),
                }
            focus_ppm = artifacts / "desktop-focus.ppm"
            fw, fh, focus_px = capture_ppm(q, focus_ppm)
            focus_ok = (
                focus_wait
                and focus is not None
                and focus["prev"] == "shell"
                and focus["current"] == "launcher"
                and focus["window"] == 1
                and focus["frame"] == 2
                and 1 <= focus["damage_rects"] <= 4
                and focus["flushed_pixels"] == 446492
                and focus["flushed_pixels"] < FULL_PIXELS
                and focus["focus_changes"] == 1
                and fw == 1280 and fh == 800
                and pixel(focus_px, fw, 840, 132) == GOLD
                and pixel(focus_px, fw, 336, 104) == PANEL2
            )
            check(
                names[2], focus_ok,
                f"prev={focus['prev'] if focus else 'missing'}, "
                f"current={focus['current'] if focus else 'missing'}, "
                f"damage_rects={focus['damage_rects'] if focus else 'missing'}, "
                f"flushed_pixels={focus['flushed_pixels'] if focus else 'missing'} "
                f"(full={FULL_PIXELS}), "
                f"launcher_title={pixel(focus_px, fw, 840, 132)}, "
                f"shell_title={pixel(focus_px, fw, 336, 104)}",
            )

            # D moves Launcher right; S moves it down.
            mp1 = len(q.serial_text())
            q.monitor("sendkey d 12", settle=0.1)
            move1_wait = q.wait_for("YEEYEEOS_DESKTOP_MOVE", 4.0, start=mp1)
            time.sleep(0.12)
            m1 = MOVE_RE.search(q.serial_text()[mp1:])
            time.sleep(0.1)
            mp2 = len(q.serial_text())
            q.monitor("sendkey s 12", settle=0.1)
            move2_wait = q.wait_for("YEEYEEOS_DESKTOP_MOVE", 4.0, start=mp2)
            time.sleep(0.15)
            m2 = MOVE_RE.search(q.serial_text()[mp2:])
            move1 = None
            move2 = None
            if m1:
                move1 = {
                    "window": m1.group(1), "x": int(m1.group(2)), "y": int(m1.group(3)),
                    "dx": int(m1.group(4)), "dy": int(m1.group(5)),
                    "frame": int(m1.group(6)), "damage_rects": int(m1.group(7)),
                    "flushed_pixels": int(m1.group(8)), "moves": int(m1.group(9)),
                }
            if m2:
                move2 = {
                    "window": m2.group(1), "x": int(m2.group(2)), "y": int(m2.group(3)),
                    "dx": int(m2.group(4)), "dy": int(m2.group(5)),
                    "frame": int(m2.group(6)), "damage_rects": int(m2.group(7)),
                    "flushed_pixels": int(m2.group(8)), "moves": int(m2.group(9)),
                }
            moved_ppm = artifacts / "desktop-moved.ppm"
            mw, mh, moved_px = capture_ppm(q, moved_ppm)
            move_ok = (
                move1_wait and move2_wait
                and move1 is not None and move2 is not None
                and move1["window"] == "launcher"
                and move1["x"] == 656 and move1["y"] == 124
                and move1["dx"] == 16 and move1["dy"] == 0
                and move1["frame"] == 3 and move1["damage_rects"] == 1
                and move1["flushed_pixels"] == 149732
                and move1["flushed_pixels"] < FULL_PIXELS
                and move1["moves"] == 1
                and move2["window"] == "launcher"
                and move2["x"] == 656 and move2["y"] == 140
                and move2["dx"] == 0 and move2["dy"] == 16
                and move2["frame"] == 4 and move2["damage_rects"] == 1
                and move2["flushed_pixels"] == 151380
                and move2["flushed_pixels"] < FULL_PIXELS
                and move2["moves"] == 2
                and mw == 1280 and mh == 800
                and pixel(moved_px, mw, 1051, 148) == GOLD
                and pixel(moved_px, mw, 1051, 132) == BLACK
                and pixel(moved_px, mw, 645, 300) == BLACK
            )
            check(
                names[3], move_ok,
                f"move1=({move1['x'] if move1 else 'missing'},{move1['y'] if move1 else 'missing'}) "
                f"rects={move1['damage_rects'] if move1 else 'missing'} "
                f"pixels={move1['flushed_pixels'] if move1 else 'missing'}; "
                f"move2=({move2['x'] if move2 else 'missing'},{move2['y'] if move2 else 'missing'}) "
                f"rects={move2['damage_rects'] if move2 else 'missing'} "
                f"pixels={move2['flushed_pixels'] if move2 else 'missing'}; "
                f"old_pixels={pixel(moved_px, mw, 1051, 132)}/{pixel(moved_px, mw, 645, 300)}",
            )

            # ESC exits, frees the backbuffer, restores the kernel console.
            ep = len(q.serial_text())
            q.monitor("sendkey esc 12", settle=0.1)
            exit_wait = q.wait_for("DESKTOP: PASS", 5.0, start=ep)
            result_wait = q.wait_for("YEEYEEOS_DESKTOP result=PASS", 2.0, start=ep)
            time.sleep(0.2)
            etx = q.serial_text()[ep:]
            rm = RESULT_RE.search(etx)
            result = None
            if rm:
                result = {
                    "result": rm.group(1), "windows": int(rm.group(2)),
                    "frames": int(rm.group(3)), "moves": int(rm.group(4)),
                    "focus_changes": int(rm.group(5)), "rects_total": int(rm.group(6)),
                    "flushed_pixels": int(rm.group(7)), "full_pixels": int(rm.group(8)),
                    "free_before": int(rm.group(9)), "free_after": int(rm.group(10)),
                    "pixcheck": rm.group(11), "bad": int(rm.group(12)),
                }
            console_ppm = artifacts / "desktop-console-after.ppm"
            cw, ch, console_px = capture_ppm(q, console_ppm)
            shell_pos = len(q.serial_text())
            q.send_text("echo desktop alive")
            shell_wait = q.wait_for("\ndesktop alive\n", 5.0, start=shell_pos)
            shell_tx = q.serial_text()[shell_pos:]
            # The console top bar fills y=0..55, so pixel (10,50) is charcoal
            # again after ui_ready() replaces the preview's black background.
            exit_ok = (
                exit_wait and result_wait
                and result is not None
                and "YEEYEEOS_KERNEL_PANIC" not in etx
                and result["result"] == "PASS"
                and result["windows"] == 4
                and result["frames"] == 4
                and result["moves"] == 2
                and result["focus_changes"] == 1
                and result["rects_total"] == 7
                and result["flushed_pixels"] == 1771604
                and result["full_pixels"] == FULL_PIXELS
                and result["free_before"] > 1000
                and result["free_after"] == result["free_before"]
                and result["pixcheck"] == "ok"
                and result["bad"] == 0
                and cw == 1280 and ch == 800
                and pixel(console_px, cw, 10, 50) == CHARCOAL
                and shell_wait
                and "yee> echo desktop alive" in shell_tx
            )
            check(
                names[4], exit_ok,
                f"result={result['result'] if result else 'missing'}, "
                f"frames={result['frames'] if result else 'missing'}, "
                f"moves={result['moves'] if result else 'missing'}, "
                f"focus_changes={result['focus_changes'] if result else 'missing'}, "
                f"rects_total={result['rects_total'] if result else 'missing'}, "
                f"flushed_total={result['flushed_pixels'] if result else 'missing'}, "
                f"free={result['free_before'] if result else 'missing'}->"
                f"{result['free_after'] if result else 'missing'}, "
                f"bad={result['bad'] if result else 'missing'}",
            )
    except Exception as exc:  # noqa: BLE001 - report any test harness failure
        fail_rest(str(exc))
    finally:
        q.stop()
        (artifacts / "serial.log").write_text(q.serial_text(), encoding="utf-8")
        (artifacts / "qemu.log").write_bytes(q.log.read_bytes() if q.log.exists() else b"")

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
    print(f"\n{len(checks) - len(failures)}/{len(checks)} checks passed in {summary['duration_seconds']}s")
    print(f"Artifacts: {artifacts}")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=str(ROOT / "build/YeeYeeOS-0.3.0-devpreview-x86_64.iso"))
    parser.add_argument("--artifacts", default=str(ROOT / "build/desktop-artifacts"))
    parser.add_argument("--keep", action="store_true", help="keep existing artifacts directory")
    return run_test(parser.parse_args())


if __name__ == "__main__":
    sys.exit(main())
