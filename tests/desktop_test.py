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
    r"panel=(\d+) dock=(\d+) backbuffer=(0x[0-9a-f]+) bytes=(\d+) free_before=(\d+) "
    r"mouse=(ready|off) accel=(burst|linear|off)"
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
MOUSE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_MOUSE x=(-?\d+) y=(-?\d+) dx=(-?\d+) dy=(-?\d+) buttons=(\d+) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) mouse_events=(\d+) "
    r"raw_dx=(-?\d+) raw_dy=(-?\d+) gain=(\d+) wheel=(-?\d+)"
)
CLICK_RE = re.compile(
    r"YEEYEEOS_DESKTOP_CLICK target=(\S+) x=(-?\d+) y=(-?\d+) title=(\d+) focus=(\w+) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) clicks=(\d+)"
)
DRAG_RE = re.compile(
    r"YEEYEEOS_DESKTOP_DRAG window=(\w+) x=(-?\d+) y=(-?\d+) dx=(-?\d+) dy=(-?\d+) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) drags=(\d+)"
)
RESULT_RE = re.compile(
    r"YEEYEEOS_DESKTOP result=(PASS|FAIL) windows=(\d+) frames=(\d+) moves=(\d+) "
    r"focus_changes=(\d+) rects_total=(\d+) flushed_pixels=(\d+) full_pixels=(\d+) "
    r"free_before=(\d+) free_after=(\d+) pixcheck=(ok|fail) bad=(\d+) "
    r"mouse_events=(\d+) clicks=(\d+) drags=(\d+) minimizes=(\d+) maximizes=(\d+) "
    r"restores=(\d+) closes=(\d+) opens=(\d+) resizes=(\d+) "
    r"raster_pixels=(\d+) rastercheck=(ok|fail) wheels=(\d+) scrolls=(\d+) "
    r"sides=(\d+) accel_events=(\d+) max_gain=(\d+) curve=(burst|linear|off) "
    r"accel_cycles=(\d+)"
)
MINIMIZE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_MINIMIZE window=(\w+) frame=(\d+) damage_rects=(\d+) "
    r"flushed_pixels=(\d+) focus=(\w+) minimized=(\d+)"
)
MAXIMIZE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_MAXIMIZE window=(\w+) x=(-?\d+) y=(-?\d+) w=(\d+) h=(\d+) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) focus=(\w+) maximized=(\d+)"
)
RESTORE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_RESTORE window=(\w+) x=(-?\d+) y=(-?\d+) w=(\d+) h=(\d+) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) focus=(\w+) restores=(\d+)"
)
CLOSE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_CLOSE window=(\w+) frame=(\d+) damage_rects=(\d+) "
    r"flushed_pixels=(\d+) focus=(\w+) closed=(\d+)"
)
OPEN_RE = re.compile(
    r"YEEYEEOS_DESKTOP_OPEN window=(\w+) state=(normal|maximized) x=(-?\d+) y=(-?\d+) "
    r"w=(\d+) h=(\d+) frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) opens=(\d+)"
)
RESIZE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_RESIZE window=(\w+) x=(-?\d+) y=(-?\d+) w=(\d+) h=(\d+) "
    r"dw=(-?\d+) dh=(-?\d+) frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) resizes=(\d+)"
)
WHEEL_RE = re.compile(
    r"YEEYEEOS_DESKTOP_WHEEL target=(\w+|none) scroll=(-?\d+) max_scroll=(\d+) "
    r"delta=(-?\d+) frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) "
    r"wheels=(\d+) scrolls=(\d+)"
)
SIDE_RE = re.compile(
    r"YEEYEEOS_DESKTOP_SIDE button=(back|forward) target=(\w+) frame=(\d+) "
    r"damage_rects=(\d+) flushed_pixels=(\d+) sides=(\d+) hist_back=(\d+) "
    r"hist_forward=(\d+)"
)
ACCEL_RE = re.compile(
    r"YEEYEEOS_DESKTOP_ACCEL prev=(burst|linear|off) current=(burst|linear|off) "
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) accel_cycles=(\d+)"
)

FULL_PIXELS = 1280 * 800
CHARCOAL = (27, 31, 30)
BLACK = (11, 13, 12)
PANEL = (20, 24, 23)
PANEL2 = (31, 37, 35)
LINE = (48, 57, 53)
GREEN = (60, 255, 80)
GOLD = (212, 175, 55)
WHITE = (236, 242, 238)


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
        "PS/2 mouse moves the cursor with bounded cursor-rectangle damage and the screendump shows the arrow",
        "left click on the Explorer title bar focuses and raises it and updates title-bar colours",
        "dragging the Explorer title bar moves the window with merged damage and restored old pixels",
        "clicking the Settings dock tile focuses and raises Settings and updates title and dock colours",
        "body click does not drag, ESC exits with PASS, frees the backbuffer, and the shell answers",
        "minimize button hides the unfocused Explorer window and dims its dock tile",
        "dock click reopens the minimized Explorer window, focuses and raises it, and restores its pixels",
        "maximize button fills the work area and the same button restores the previous geometry",
        "close button hides the focused Explorer window and moves focus to Settings",
        "dock click reopens the closed Explorer window and restores its focus and pixels",
        "corner drag resizes Explorer with merged damage, restores old pixels, and ESC exits with PASS",
        "damage-region rasterization redraws only damaged rectangles and matches a full-scene redraw",
        "mouse wheel scrolls the hovered Explorer and Settings lists, clamps at both ends, and is ignored by windows without lists",
        "side buttons navigate focus history backward and forward and a new focus change clears forward",
        "cursor acceleration ramps inside a fast motion burst and resets after a pause",
        "accel=linear ramps 1x/2x/3x and C switches linear->off with 1x moves",
        "C switches off->burst (1x/1x/2x/2x/3x) and ESC reports the selected curve with PASS",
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
                    "mouse": enter_m.group(9),
                    "accel": enter_m.group(10),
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
                and enter["mouse"] == "ready"
                and enter["accel"] == "burst"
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
                f"pixcheck={initial['pixcheck'] if initial else 'missing'}, "
                f"mouse={enter['mouse'] if enter else 'missing'}",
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
                    "mouse_events": int(rm.group(13)), "clicks": int(rm.group(14)),
                    "drags": int(rm.group(15)),
                    "raster_pixels": int(rm.group(22)),
                    "rastercheck": rm.group(23),
                    "wheels": int(rm.group(24)), "scrolls": int(rm.group(25)),
                    "sides": int(rm.group(26)),
                    "accel_events": int(rm.group(27)),
                    "max_gain": int(rm.group(28)),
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
                and result["mouse_events"] == 0
                and result["clicks"] == 0
                and result["drags"] == 0
                and result["raster_pixels"] == 1771604
                and result["raster_pixels"] < result["frames"] * FULL_PIXELS
                and result["rastercheck"] == "ok"
                and result["wheels"] == 0 and result["scrolls"] == 0
                and result["sides"] == 0 and result["accel_events"] == 0
                and result["max_gain"] == 0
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
                f"bad={result['bad'] if result else 'missing'}, "
                f"mouse_events={result['mouse_events'] if result else 'missing'}",
            )

            # Second session: PS/2 mouse cursor, click, drag, dock click, exit.
            def send_mouse(command: str, wait: str = "YEEYEEOS_DESKTOP_MOUSE",
                           timeout: float = 4.0) -> tuple[bool, str]:
                pos = len(q.serial_text())
                q.monitor(command, settle=0.1)
                ok = q.wait_for(wait, timeout, start=pos)
                time.sleep(0.08)
                return ok, q.serial_text()[pos:]

            sp = len(q.serial_text())
            q.send_text("desktop")
            enter2_wait = q.wait_for("YEEYEEOS_DESKTOP_ENTER", 8.0, start=sp)
            frame2_wait = q.wait_for("YEEYEEOS_DESKTOP_FRAME", 4.0, start=sp)
            time.sleep(0.2)
            tx2 = q.serial_text()[sp:]
            e2m = ENTER_RE.search(tx2)
            f2m = FRAME_RE.search(tx2)
            enter2_ok = bool(
                enter2_wait and frame2_wait and e2m and f2m
                and e2m.group(9) == "ready" and e2m.group(10) == "burst"
                and f2m.group(1) == "1" and f2m.group(5) == "ok"
            )
            mouse_init_ppm = artifacts / "desktop-mouse-initial.ppm"
            miw, mih, mi_px = capture_ppm(q, mouse_init_ppm)
            ppm_to_png(mouse_init_ppm, shots / "desktop-mouse-initial.png")
            initial_cursor_ok = (
                miw == 1280 and mih == 800
                and pixel(mi_px, miw, 640 + 3, 400 + 5) == WHITE
                and pixel(mi_px, miw, 640, 400) == BLACK
            )
            move_wait, move_tx = send_mouse("mouse_move 60 40")
            mm = MOUSE_RE.search(move_tx)
            mouse_move = None
            if mm:
                mouse_move = {
                    "x": int(mm.group(1)), "y": int(mm.group(2)),
                    "dx": int(mm.group(3)), "dy": int(mm.group(4)),
                    "buttons": int(mm.group(5)), "frame": int(mm.group(6)),
                    "damage_rects": int(mm.group(7)),
                    "flushed_pixels": int(mm.group(8)),
                    "mouse_events": int(mm.group(9)),
                }
            move_ppm = artifacts / "desktop-mouse-move.ppm"
            mw2, mh2, move_px = capture_ppm(q, move_ppm)
            ppm_to_png(move_ppm, shots / "desktop-mouse-move.png")
            cursor_ok = (
                enter2_ok and initial_cursor_ok
                and move_wait and mouse_move is not None
                and mouse_move["x"] == 700 and mouse_move["y"] == 440
                and mouse_move["dx"] == 60 and mouse_move["dy"] == 40
                and mouse_move["buttons"] == 0
                and mouse_move["frame"] == 2
                and mouse_move["damage_rects"] == 2
                and mouse_move["flushed_pixels"] == 456
                and mouse_move["flushed_pixels"] < FULL_PIXELS
                and mouse_move["mouse_events"] == 1
                and mw2 == 1280 and mh2 == 800
                and pixel(move_px, mw2, 700 + 3, 440 + 5) == WHITE
                and pixel(move_px, mw2, 700, 440) == BLACK
                and pixel(move_px, mw2, 640 + 3, 400 + 5) == PANEL
            )
            check(
                names[5], cursor_ok,
                f"enter_ok={enter2_ok}, initial_cursor={initial_cursor_ok}, "
                f"pos=({mouse_move['x'] if mouse_move else 'missing'},"
                f"{mouse_move['y'] if mouse_move else 'missing'}), "
                f"delta=({mouse_move['dx'] if mouse_move else 'missing'},"
                f"{mouse_move['dy'] if mouse_move else 'missing'}), "
                f"rects={mouse_move['damage_rects'] if mouse_move else 'missing'}, "
                f"pixels={mouse_move['flushed_pixels'] if mouse_move else 'missing'}, "
                f"new_fill={pixel(move_px, mw2, 703, 445)}, "
                f"old_spot={pixel(move_px, mw2, 643, 405)}",
            )

            # Move the cursor to the Explorer title bar, then click to focus.
            steps_ok = True
            for cmd in ("mouse_move -100 -55", "mouse_move -100 0",
                        "mouse_move -100 0", "mouse_move -100 0"):
                step_ok, _ = send_mouse(cmd)
                steps_ok = steps_ok and step_ok
            press_pos = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            click_wait = q.wait_for("YEEYEEOS_DESKTOP_CLICK", 4.0, start=press_pos)
            focus2_wait = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 2.0, start=press_pos)
            time.sleep(0.12)
            stx = q.serial_text()[press_pos:]
            cm = CLICK_RE.search(stx)
            fm2 = FOCUS_RE.search(stx)
            click = None
            focus2 = None
            if cm:
                click = {
                    "target": cm.group(1), "x": int(cm.group(2)), "y": int(cm.group(3)),
                    "title": int(cm.group(4)), "focus": cm.group(5),
                    "frame": int(cm.group(6)), "damage_rects": int(cm.group(7)),
                    "flushed_pixels": int(cm.group(8)), "clicks": int(cm.group(9)),
                }
            if fm2:
                focus2 = {
                    "prev": fm2.group(1), "current": fm2.group(2),
                    "window": int(fm2.group(3)), "frame": int(fm2.group(4)),
                    "damage_rects": int(fm2.group(5)),
                    "flushed_pixels": int(fm2.group(6)),
                    "focus_changes": int(fm2.group(7)),
                }
            focus_ppm = artifacts / "desktop-mouse-focus.ppm"
            fw2, fh2, focus_px = capture_ppm(q, focus_ppm)
            ppm_to_png(focus_ppm, shots / "desktop-mouse-focus.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            click_ok = (
                steps_ok and click_wait and focus2_wait
                and click is not None and focus2 is not None
                and click["target"] == "explorer" and click["x"] == 300
                and click["y"] == 385 and click["title"] == 1
                and click["focus"] == "explorer" and click["frame"] == 7
                and click["damage_rects"] == 4
                and click["flushed_pixels"] == 593797
                and click["clicks"] == 1
                and focus2["prev"] == "shell" and focus2["current"] == "explorer"
                and focus2["window"] == 2 and focus2["frame"] == 7
                and focus2["damage_rects"] == 4
                and focus2["flushed_pixels"] == 593797
                and focus2["focus_changes"] == 1
                and fw2 == 1280 and fh2 == 800
                and pixel(focus_px, fw2, 500, 385) == GREEN
                and pixel(focus_px, fw2, 336, 104) == PANEL2
            )
            check(
                names[6], click_ok,
                f"steps_ok={steps_ok}, click_target={click['target'] if click else 'missing'}, "
                f"focus={focus2['prev'] if focus2 else 'missing'}->"
                f"{focus2['current'] if focus2 else 'missing'}, "
                f"rects={click['damage_rects'] if click else 'missing'}, "
                f"pixels={click['flushed_pixels'] if click else 'missing'}, "
                f"explorer_title={pixel(focus_px, fw2, 500, 385)}, "
                f"shell_title={pixel(focus_px, fw2, 336, 104)}",
            )

            # Press again on the Explorer title bar, drag, and release.
            p3 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            press2_wait = q.wait_for("YEEYEEOS_DESKTOP_CLICK", 4.0, start=p3)
            time.sleep(0.1)
            p3b = len(q.serial_text())
            q.monitor("mouse_move 64 32", settle=0.1)
            drag_wait = q.wait_for("YEEYEEOS_DESKTOP_DRAG", 4.0, start=p3b)
            time.sleep(0.12)
            dm = DRAG_RE.search(q.serial_text()[p3b:])
            drag = None
            if dm:
                drag = {
                    "window": dm.group(1), "x": int(dm.group(2)), "y": int(dm.group(3)),
                    "dx": int(dm.group(4)), "dy": int(dm.group(5)),
                    "frame": int(dm.group(6)), "damage_rects": int(dm.group(7)),
                    "flushed_pixels": int(dm.group(8)), "drags": int(dm.group(9)),
                }
            drag_ppm = artifacts / "desktop-mouse-drag.ppm"
            dw, dh, drag_px = capture_ppm(q, drag_ppm)
            ppm_to_png(drag_ppm, shots / "desktop-mouse-drag.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            drag_ok = (
                press2_wait and drag_wait and drag is not None
                and drag["window"] == "explorer"
                and drag["x"] == 204 and drag["y"] == 402
                and drag["dx"] == 64 and drag["dy"] == 32
                and drag["frame"] == 8 and drag["damage_rects"] == 1
                and drag["flushed_pixels"] == 167211
                and drag["flushed_pixels"] < FULL_PIXELS
                and drag["drags"] == 1
                and dw == 1280 and dh == 800
                and pixel(drag_px, dw, 400, 415) == GREEN
                and pixel(drag_px, dw, 200, 600) == BLACK
                and pixel(drag_px, dw, 364 + 3, 417 + 5) == WHITE
            )
            check(
                names[7], drag_ok,
                f"window={drag['window'] if drag else 'missing'}, "
                f"pos=({drag['x'] if drag else 'missing'},{drag['y'] if drag else 'missing'}), "
                f"delta=({drag['dx'] if drag else 'missing'},{drag['dy'] if drag else 'missing'}), "
                f"rects={drag['damage_rects'] if drag else 'missing'}, "
                f"pixels={drag['flushed_pixels'] if drag else 'missing'}, "
                f"new_title={pixel(drag_px, dw, 400, 415)}, "
                f"old_body={pixel(drag_px, dw, 200, 600)}, "
                f"cursor={pixel(drag_px, dw, 367, 422)}",
            )

            # Move the cursor to the Settings dock tile and click it.
            dock_steps_ok = True
            for cmd in ("mouse_move 120 120", "mouse_move 120 120",
                        "mouse_move 120 107", "mouse_move 127 0",
                        "mouse_move 11 0"):
                step_ok, _ = send_mouse(cmd)
                dock_steps_ok = dock_steps_ok and step_ok
            p4 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            dock_click_wait = q.wait_for("YEEYEEOS_DESKTOP_CLICK", 4.0, start=p4)
            dock_focus_wait = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 2.0, start=p4)
            time.sleep(0.12)
            dtx2 = q.serial_text()[p4:]
            dcm = CLICK_RE.search(dtx2)
            dfm = FOCUS_RE.search(dtx2)
            dock_click = None
            dock_focus = None
            if dcm:
                dock_click = {
                    "target": dcm.group(1), "x": int(dcm.group(2)),
                    "y": int(dcm.group(3)), "title": int(dcm.group(4)),
                    "focus": dcm.group(5), "frame": int(dcm.group(6)),
                    "damage_rects": int(dcm.group(7)),
                    "flushed_pixels": int(dcm.group(8)), "clicks": int(dcm.group(9)),
                }
            if dfm:
                dock_focus = {
                    "prev": dfm.group(1), "current": dfm.group(2),
                    "window": int(dfm.group(3)), "frame": int(dfm.group(4)),
                    "damage_rects": int(dfm.group(5)),
                    "flushed_pixels": int(dfm.group(6)),
                    "focus_changes": int(dfm.group(7)),
                }
            dock_ppm = artifacts / "desktop-mouse-dock.ppm"
            kw, kh, dock_px = capture_ppm(q, dock_ppm)
            ppm_to_png(dock_ppm, shots / "desktop-mouse-dock.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            dock_ok = (
                dock_steps_ok and dock_click_wait and dock_focus_wait
                and dock_click is not None and dock_focus is not None
                and dock_click["target"] == "dock:settings"
                and dock_click["x"] == 862 and dock_click["y"] == 764
                and dock_click["title"] == 0 and dock_click["focus"] == "settings"
                and dock_click["frame"] == 14 and dock_click["damage_rects"] == 3
                and dock_click["flushed_pixels"] == 653082
                and dock_click["clicks"] == 3
                and dock_focus["prev"] == "explorer"
                and dock_focus["current"] == "settings"
                and dock_focus["window"] == 3 and dock_focus["frame"] == 14
                and dock_focus["damage_rects"] == 3
                and dock_focus["flushed_pixels"] == 653082
                and dock_focus["focus_changes"] == 2
                and kw == 1280 and kh == 800
                and pixel(dock_px, kw, 900, 435) == GOLD
                and pixel(dock_px, kw, 400, 415) == PANEL2
            )
            check(
                names[8], dock_ok,
                f"click_target={dock_click['target'] if dock_click else 'missing'}, "
                f"focus={dock_focus['prev'] if dock_focus else 'missing'}->"
                f"{dock_focus['current'] if dock_focus else 'missing'}, "
                f"rects={dock_click['damage_rects'] if dock_click else 'missing'}, "
                f"pixels={dock_click['flushed_pixels'] if dock_click else 'missing'}, "
                f"settings_title={pixel(dock_px, kw, 900, 435)}, "
                f"explorer_title={pixel(dock_px, kw, 400, 415)}",
            )

            # Click the Settings body (no drag), then exit with ESC.
            body_steps_ok = True
            for cmd in ("mouse_move -62 -100", "mouse_move 0 -104"):
                step_ok, _ = send_mouse(cmd)
                body_steps_ok = body_steps_ok and step_ok
            p5 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            body_click_wait = q.wait_for("YEEYEEOS_DESKTOP_CLICK", 4.0, start=p5)
            time.sleep(0.1)
            bcm = CLICK_RE.search(q.serial_text()[p5:])
            body_click = None
            if bcm:
                body_click = {
                    "target": bcm.group(1), "x": int(bcm.group(2)),
                    "y": int(bcm.group(3)), "title": int(bcm.group(4)),
                    "focus": bcm.group(5), "frame": int(bcm.group(6)),
                    "damage_rects": int(bcm.group(7)),
                    "flushed_pixels": int(bcm.group(8)), "clicks": int(bcm.group(9)),
                }
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            xp = len(q.serial_text())
            q.monitor("sendkey esc 12", settle=0.1)
            exit2_wait = q.wait_for("DESKTOP: PASS", 5.0, start=xp)
            result2_wait = q.wait_for("YEEYEEOS_DESKTOP result=PASS", 2.0, start=xp)
            time.sleep(0.2)
            etx2 = q.serial_text()[xp:]
            rm2 = RESULT_RE.search(etx2)
            result2 = None
            if rm2:
                result2 = {
                    "result": rm2.group(1), "windows": int(rm2.group(2)),
                    "frames": int(rm2.group(3)), "moves": int(rm2.group(4)),
                    "focus_changes": int(rm2.group(5)), "rects_total": int(rm2.group(6)),
                    "flushed_pixels": int(rm2.group(7)), "full_pixels": int(rm2.group(8)),
                    "free_before": int(rm2.group(9)), "free_after": int(rm2.group(10)),
                    "pixcheck": rm2.group(11), "bad": int(rm2.group(12)),
                    "mouse_events": int(rm2.group(13)), "clicks": int(rm2.group(14)),
                    "drags": int(rm2.group(15)),
                    "raster_pixels": int(rm2.group(22)),
                    "rastercheck": rm2.group(23),
                    "wheels": int(rm2.group(24)), "scrolls": int(rm2.group(25)),
                    "sides": int(rm2.group(26)),
                    "accel_events": int(rm2.group(27)),
                    "max_gain": int(rm2.group(28)),
                }
            console2_ppm = artifacts / "desktop-mouse-console-after.ppm"
            cw2, ch2, cpx2 = capture_ppm(q, console2_ppm)
            shell2_pos = len(q.serial_text())
            q.send_text("echo mouse alive")
            shell2_wait = q.wait_for("\nmouse alive\n", 5.0, start=shell2_pos)
            shell2_tx = q.serial_text()[shell2_pos:]
            body_exit_ok = (
                body_steps_ok and body_click_wait and body_click is not None
                and body_click["target"] == "settings"
                and body_click["x"] == 800 and body_click["y"] == 560
                and body_click["title"] == 0 and body_click["focus"] == "settings"
                and body_click["frame"] == 16
                and body_click["damage_rects"] == 0
                and body_click["flushed_pixels"] == 0
                and body_click["clicks"] == 4
                and "YEEYEEOS_DESKTOP_DRAG" not in q.serial_text()[p5:]
                and exit2_wait and result2_wait and result2 is not None
                and "YEEYEEOS_KERNEL_PANIC" not in etx2
                and result2["result"] == "PASS"
                and result2["windows"] == 4
                and result2["frames"] == 16
                and result2["moves"] == 0
                and result2["focus_changes"] == 2
                and result2["rects_total"] == 32
                and result2["flushed_pixels"] == 2443543
                and result2["full_pixels"] == FULL_PIXELS
                and result2["free_before"] > 1000
                and result2["free_after"] == result2["free_before"]
                and result2["pixcheck"] == "ok"
                and result2["bad"] == 0
                and result2["mouse_events"] == 21
                and result2["clicks"] == 4
                and result2["drags"] == 1
                and result2["raster_pixels"] == 2443543
                and result2["raster_pixels"] < result2["frames"] * FULL_PIXELS
                and result2["rastercheck"] == "ok"
                and result2["wheels"] == 0 and result2["scrolls"] == 0
                and result2["sides"] == 0 and result2["accel_events"] == 0
                and result2["max_gain"] == 1
                and cw2 == 1280 and ch2 == 800
                and pixel(cpx2, cw2, 10, 50) == CHARCOAL
                and shell2_wait
                and "yee> echo mouse alive" in shell2_tx
            )
            check(
                names[9], body_exit_ok,
                f"body_click={body_click['target'] if body_click else 'missing'}"
                f" title={body_click['title'] if body_click else 'missing'}"
                f" rects={body_click['damage_rects'] if body_click else 'missing'}, "
                f"result={result2['result'] if result2 else 'missing'}, "
                f"frames={result2['frames'] if result2 else 'missing'}, "
                f"rects_total={result2['rects_total'] if result2 else 'missing'}, "
                f"flushed_total={result2['flushed_pixels'] if result2 else 'missing'}, "
                f"mouse_events={result2['mouse_events'] if result2 else 'missing'}, "
                f"clicks={result2['clicks'] if result2 else 'missing'}, "
                f"drags={result2['drags'] if result2 else 'missing'}, "
                f"free={result2['free_before'] if result2 else 'missing'}->"
                f"{result2['free_after'] if result2 else 'missing'}, "
                f"bad={result2['bad'] if result2 else 'missing'}",
            )

            # Third session: window controls (minimize, dock reopen, maximize,
            # restore, close, reopen, corner resize) and final exit.
            ctl_sp = len(q.serial_text())
            q.send_text("desktop")
            ctl_enter_wait = q.wait_for("YEEYEEOS_DESKTOP_ENTER", 8.0, start=ctl_sp)
            ctl_frame_wait = q.wait_for("YEEYEEOS_DESKTOP_FRAME", 4.0, start=ctl_sp)
            time.sleep(0.2)
            ctl_enter_tx = q.serial_text()[ctl_sp:]
            ctl_em = ENTER_RE.search(ctl_enter_tx)
            ctl_fm = FRAME_RE.search(ctl_enter_tx)
            ctl_enter_ok = bool(
                ctl_enter_wait and ctl_frame_wait and ctl_em and ctl_fm
                and ctl_em.group(9) == "ready" and ctl_em.group(10) == "burst"
                and ctl_fm.group(1) == "1" and ctl_fm.group(5) == "ok"
            )
            ctl_init_ppm = artifacts / "desktop-controls-initial.ppm"
            ctl_iw, ctl_ih, ctl_init_px = capture_ppm(q, ctl_init_ppm)
            ppm_to_png(ctl_init_ppm, shots / "desktop-controls-initial.png")
            ctl_init_ok = (
                ctl_iw == 1280 and ctl_ih == 800
                and pixel(ctl_init_px, ctl_iw, 336, 104) == GREEN
                and pixel(ctl_init_px, ctl_iw, 400, 385) == PANEL2
            )

            def ctl_move(dx: int, dy: int) -> bool:
                ok = True
                while dx != 0 or dy != 0:
                    sx = max(-127, min(127, dx))
                    sy = max(-127, min(127, dy))
                    step_ok, _ = send_mouse(f"mouse_move {sx} {sy}")
                    ok = ok and step_ok
                    dx -= sx
                    dy -= sy
                return ok

            # Minimize Explorer through its title-bar minimize button.
            ctl_min_move_wait = ctl_move(-47, -16)
            ctl_p10 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_min_wait = q.wait_for("YEEYEEOS_DESKTOP_MINIMIZE", 4.0, start=ctl_p10)
            time.sleep(0.1)
            ctl_min_tx = q.serial_text()[ctl_p10:]
            ctl_mm = MINIMIZE_RE.search(ctl_min_tx)
            ctl_mcm = CLICK_RE.search(ctl_min_tx)
            ctl_min = None
            ctl_min_click = None
            if ctl_mm:
                ctl_min = {
                    "window": ctl_mm.group(1), "frame": int(ctl_mm.group(2)),
                    "damage_rects": int(ctl_mm.group(3)),
                    "flushed_pixels": int(ctl_mm.group(4)),
                    "focus": ctl_mm.group(5), "minimized": int(ctl_mm.group(6)),
                }
            if ctl_mcm:
                ctl_min_click = {
                    "target": ctl_mcm.group(1), "x": int(ctl_mcm.group(2)),
                    "y": int(ctl_mcm.group(3)), "title": int(ctl_mcm.group(4)),
                    "focus": ctl_mcm.group(5), "frame": int(ctl_mcm.group(6)),
                    "damage_rects": int(ctl_mcm.group(7)),
                    "flushed_pixels": int(ctl_mcm.group(8)),
                    "clicks": int(ctl_mcm.group(9)),
                }
            ctl_min_ppm = artifacts / "desktop-controls-minimize.ppm"
            ctl_mnw, ctl_mnh, ctl_min_px = capture_ppm(q, ctl_min_ppm)
            ppm_to_png(ctl_min_ppm, shots / "desktop-controls-minimize.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_min_ok = (
                ctl_enter_ok and ctl_init_ok and ctl_min_move_wait and ctl_min_wait
                and ctl_min is not None and ctl_min_click is not None
                and "YEEYEEOS_DESKTOP_FOCUS" not in ctl_min_tx
                and ctl_min["window"] == "explorer" and ctl_min["frame"] == 3
                and ctl_min["damage_rects"] == 2
                and ctl_min["flushed_pixels"] == 224395
                and ctl_min["focus"] == "shell" and ctl_min["minimized"] == 1
                and ctl_min_click["target"] == "explorer"
                and ctl_min_click["x"] == 593 and ctl_min_click["y"] == 384
                and ctl_min_click["title"] == 1 and ctl_min_click["focus"] == "shell"
                and ctl_min_click["frame"] == 3 and ctl_min_click["clicks"] == 1
                and ctl_mnw == 1280 and ctl_mnh == 800
                and pixel(ctl_min_px, ctl_mnw, 400, 385) == PANEL
                and pixel(ctl_min_px, ctl_mnw, 600, 620) == BLACK
                and pixel(ctl_min_px, ctl_mnw, 655, 745) == BLACK
                and pixel(ctl_min_px, ctl_mnw, 356, 745) == PANEL2
                and pixel(ctl_min_px, ctl_mnw, 550, 300) == PANEL
            )
            check(
                names[10], ctl_min_ok,
                f"enter_ok={ctl_enter_ok}, "
                f"window={ctl_min['window'] if ctl_min else 'missing'}, "
                f"rects={ctl_min['damage_rects'] if ctl_min else 'missing'}, "
                f"pixels={ctl_min['flushed_pixels'] if ctl_min else 'missing'}, "
                f"focus={ctl_min['focus'] if ctl_min else 'missing'}, "
                f"minimized={ctl_min['minimized'] if ctl_min else 'missing'}, "
                f"hidden_spot={pixel(ctl_min_px, ctl_mnw, 600, 620)}, "
                f"dock_tile={pixel(ctl_min_px, ctl_mnw, 655, 745)}, "
                f"behind={pixel(ctl_min_px, ctl_mnw, 400, 385)}",
            )

            # Click the Explorer dock tile to reopen and focus it.
            ctl_reopen_move_wait = ctl_move(121, 380)
            ctl_p11 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_open_wait = q.wait_for("YEEYEEOS_DESKTOP_OPEN", 4.0, start=ctl_p11)
            ctl_open_focus_wait = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 2.0, start=ctl_p11)
            time.sleep(0.1)
            ctl_open_tx = q.serial_text()[ctl_p11:]
            ctl_om = OPEN_RE.search(ctl_open_tx)
            ctl_ofm = FOCUS_RE.search(ctl_open_tx)
            ctl_ocm = CLICK_RE.search(ctl_open_tx)
            ctl_open = None
            ctl_open_focus = None
            ctl_open_click = None
            if ctl_om:
                ctl_open = {
                    "window": ctl_om.group(1), "state": ctl_om.group(2),
                    "x": int(ctl_om.group(3)), "y": int(ctl_om.group(4)),
                    "w": int(ctl_om.group(5)), "h": int(ctl_om.group(6)),
                    "frame": int(ctl_om.group(7)),
                    "damage_rects": int(ctl_om.group(8)),
                    "flushed_pixels": int(ctl_om.group(9)),
                    "opens": int(ctl_om.group(10)),
                }
            if ctl_ofm:
                ctl_open_focus = {
                    "prev": ctl_ofm.group(1), "current": ctl_ofm.group(2),
                    "window": int(ctl_ofm.group(3)), "frame": int(ctl_ofm.group(4)),
                    "damage_rects": int(ctl_ofm.group(5)),
                    "flushed_pixels": int(ctl_ofm.group(6)),
                    "focus_changes": int(ctl_ofm.group(7)),
                }
            if ctl_ocm:
                ctl_open_click = {
                    "target": ctl_ocm.group(1), "x": int(ctl_ocm.group(2)),
                    "y": int(ctl_ocm.group(3)), "title": int(ctl_ocm.group(4)),
                    "focus": ctl_ocm.group(5), "frame": int(ctl_ocm.group(6)),
                    "damage_rects": int(ctl_ocm.group(7)),
                    "flushed_pixels": int(ctl_ocm.group(8)),
                    "clicks": int(ctl_ocm.group(9)),
                }
            ctl_open_ppm = artifacts / "desktop-controls-reopen.ppm"
            ctl_ow, ctl_oh, ctl_open_px = capture_ppm(q, ctl_open_ppm)
            ppm_to_png(ctl_open_ppm, shots / "desktop-controls-reopen.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_reopen_ok = (
                ctl_reopen_move_wait and ctl_open_wait and ctl_open_focus_wait
                and ctl_open is not None and ctl_open_focus is not None
                and ctl_open_click is not None
                and ctl_open["window"] == "explorer" and ctl_open["state"] == "normal"
                and ctl_open["x"] == 140 and ctl_open["y"] == 370
                and ctl_open["w"] == 499 and ctl_open["h"] == 265
                and ctl_open["frame"] == 7 and ctl_open["damage_rects"] == 4
                and ctl_open["flushed_pixels"] == 593797 and ctl_open["opens"] == 1
                and ctl_open_focus["prev"] == "shell"
                and ctl_open_focus["current"] == "explorer"
                and ctl_open_focus["window"] == 2
                and ctl_open_focus["frame"] == 7
                and ctl_open_focus["focus_changes"] == 1
                and ctl_open_click["target"] == "dock:explorer"
                and ctl_open_click["x"] == 714 and ctl_open_click["y"] == 764
                and ctl_open_click["title"] == 0
                and ctl_open_click["focus"] == "explorer"
                and ctl_open_click["clicks"] == 2
                and ctl_ow == 1280 and ctl_oh == 800
                and pixel(ctl_open_px, ctl_ow, 400, 385) == GREEN
                and pixel(ctl_open_px, ctl_ow, 336, 104) == PANEL2
                and pixel(ctl_open_px, ctl_ow, 600, 620) == PANEL
                and pixel(ctl_open_px, ctl_ow, 655, 745) == PANEL2
            )
            check(
                names[11], ctl_reopen_ok,
                f"state={ctl_open['state'] if ctl_open else 'missing'}, "
                f"geometry=({ctl_open['x'] if ctl_open else 'missing'},"
                f"{ctl_open['y'] if ctl_open else 'missing'},"
                f"{ctl_open['w'] if ctl_open else 'missing'},"
                f"{ctl_open['h'] if ctl_open else 'missing'}), "
                f"rects={ctl_open['damage_rects'] if ctl_open else 'missing'}, "
                f"pixels={ctl_open['flushed_pixels'] if ctl_open else 'missing'}, "
                f"focus={ctl_open_focus['prev'] if ctl_open_focus else 'missing'}->"
                f"{ctl_open_focus['current'] if ctl_open_focus else 'missing'}, "
                f"title={pixel(ctl_open_px, ctl_ow, 400, 385)}, "
                f"body={pixel(ctl_open_px, ctl_ow, 600, 620)}, "
                f"dock_tile={pixel(ctl_open_px, ctl_ow, 655, 745)}",
            )

            # Maximize Explorer, then click the same button to restore it.
            ctl_max_move_wait = ctl_move(-105, -380)
            ctl_p12 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_max_wait = q.wait_for("YEEYEEOS_DESKTOP_MAXIMIZE", 4.0, start=ctl_p12)
            time.sleep(0.1)
            ctl_max_tx = q.serial_text()[ctl_p12:]
            ctl_xm = MAXIMIZE_RE.search(ctl_max_tx)
            ctl_xcm = CLICK_RE.search(ctl_max_tx)
            ctl_max = None
            ctl_max_click = None
            if ctl_xm:
                ctl_max = {
                    "window": ctl_xm.group(1), "x": int(ctl_xm.group(2)),
                    "y": int(ctl_xm.group(3)), "w": int(ctl_xm.group(4)),
                    "h": int(ctl_xm.group(5)), "frame": int(ctl_xm.group(6)),
                    "damage_rects": int(ctl_xm.group(7)),
                    "flushed_pixels": int(ctl_xm.group(8)),
                    "focus": ctl_xm.group(9), "maximized": int(ctl_xm.group(10)),
                }
            if ctl_xcm:
                ctl_max_click = {
                    "target": ctl_xcm.group(1), "x": int(ctl_xcm.group(2)),
                    "y": int(ctl_xcm.group(3)), "title": int(ctl_xcm.group(4)),
                    "focus": ctl_xcm.group(5), "frame": int(ctl_xcm.group(6)),
                    "clicks": int(ctl_xcm.group(9)),
                }
            ctl_max_ppm = artifacts / "desktop-controls-maximize.ppm"
            ctl_xw, ctl_xh, ctl_max_px = capture_ppm(q, ctl_max_ppm)
            ppm_to_png(ctl_max_ppm, shots / "desktop-controls-maximize.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_max_ok = (
                ctl_max_move_wait and ctl_max_wait
                and ctl_max is not None and ctl_max_click is not None
                and ctl_max["window"] == "explorer"
                and ctl_max["x"] == 8 and ctl_max["y"] == 42
                and ctl_max["w"] == 1264 and ctl_max["h"] == 684
                and ctl_max["frame"] == 11 and ctl_max["damage_rects"] == 1
                and ctl_max["flushed_pixels"] == 864576
                and ctl_max["focus"] == "explorer" and ctl_max["maximized"] == 1
                and ctl_max_click["x"] == 609 and ctl_max_click["y"] == 384
                and ctl_max_click["title"] == 1 and ctl_max_click["clicks"] == 3
                and ctl_xw == 1280 and ctl_xh == 800
                and pixel(ctl_max_px, ctl_xw, 20, 200) == PANEL
                and pixel(ctl_max_px, ctl_xw, 1000, 48) == GREEN
                and pixel(ctl_max_px, ctl_xw, 609, 384) == BLACK
                and pixel(ctl_max_px, ctl_xw, 612, 389) == WHITE
            )
            ctl_rest_move_wait = ctl_move(633, -328)
            ctl_p12b = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_rest_wait = q.wait_for("YEEYEEOS_DESKTOP_RESTORE", 4.0, start=ctl_p12b)
            time.sleep(0.1)
            ctl_rest_tx = q.serial_text()[ctl_p12b:]
            ctl_rm = RESTORE_RE.search(ctl_rest_tx)
            ctl_rcm = CLICK_RE.search(ctl_rest_tx)
            ctl_rest = None
            ctl_rest_click = None
            if ctl_rm:
                ctl_rest = {
                    "window": ctl_rm.group(1), "x": int(ctl_rm.group(2)),
                    "y": int(ctl_rm.group(3)), "w": int(ctl_rm.group(4)),
                    "h": int(ctl_rm.group(5)), "frame": int(ctl_rm.group(6)),
                    "damage_rects": int(ctl_rm.group(7)),
                    "flushed_pixels": int(ctl_rm.group(8)),
                    "focus": ctl_rm.group(9), "restores": int(ctl_rm.group(10)),
                }
            if ctl_rcm:
                ctl_rest_click = {
                    "target": ctl_rcm.group(1), "x": int(ctl_rcm.group(2)),
                    "y": int(ctl_rcm.group(3)), "title": int(ctl_rcm.group(4)),
                    "clicks": int(ctl_rcm.group(9)),
                }
            ctl_rest_ppm = artifacts / "desktop-controls-restore.ppm"
            ctl_rw, ctl_rh, ctl_rest_px = capture_ppm(q, ctl_rest_ppm)
            ppm_to_png(ctl_rest_ppm, shots / "desktop-controls-restore.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_rest_ok = (
                ctl_rest_move_wait and ctl_rest_wait
                and ctl_rest is not None and ctl_rest_click is not None
                and ctl_rest["window"] == "explorer"
                and ctl_rest["x"] == 140 and ctl_rest["y"] == 370
                and ctl_rest["w"] == 499 and ctl_rest["h"] == 265
                and ctl_rest["frame"] == 17 and ctl_rest["damage_rects"] == 1
                and ctl_rest["flushed_pixels"] == 864576
                and ctl_rest["focus"] == "explorer" and ctl_rest["restores"] == 1
                and ctl_rest_click["x"] == 1242 and ctl_rest_click["y"] == 56
                and ctl_rest_click["title"] == 1 and ctl_rest_click["clicks"] == 4
                and ctl_rw == 1280 and ctl_rh == 800
                and pixel(ctl_rest_px, ctl_rw, 20, 200) == BLACK
                and pixel(ctl_rest_px, ctl_rw, 400, 385) == GREEN
                and pixel(ctl_rest_px, ctl_rw, 654, 166) == LINE
            )
            check(
                names[12], ctl_max_ok and ctl_rest_ok,
                f"max=({ctl_max['x'] if ctl_max else 'missing'},"
                f"{ctl_max['y'] if ctl_max else 'missing'},"
                f"{ctl_max['w'] if ctl_max else 'missing'},"
                f"{ctl_max['h'] if ctl_max else 'missing'}) "
                f"rects={ctl_max['damage_rects'] if ctl_max else 'missing'} "
                f"pixels={ctl_max['flushed_pixels'] if ctl_max else 'missing'}; "
                f"restore=({ctl_rest['x'] if ctl_rest else 'missing'},"
                f"{ctl_rest['y'] if ctl_rest else 'missing'},"
                f"{ctl_rest['w'] if ctl_rest else 'missing'},"
                f"{ctl_rest['h'] if ctl_rest else 'missing'}) "
                f"rects={ctl_rest['damage_rects'] if ctl_rest else 'missing'} "
                f"pixels={ctl_rest['flushed_pixels'] if ctl_rest else 'missing'}; "
                f"max_body={pixel(ctl_max_px, ctl_xw, 20, 200)}, "
                f"restore_bg={pixel(ctl_rest_px, ctl_rw, 20, 200)}, "
                f"restore_tile={pixel(ctl_rest_px, ctl_rw, 654, 166)}",
            )

            # Close the focused Explorer window: focus moves to Settings.
            ctl_close_move_wait = ctl_move(-617, 328)
            ctl_p13 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_close_wait = q.wait_for("YEEYEEOS_DESKTOP_CLOSE", 4.0, start=ctl_p13)
            ctl_close_focus_wait = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 2.0, start=ctl_p13)
            time.sleep(0.1)
            ctl_close_tx = q.serial_text()[ctl_p13:]
            ctl_clm = CLOSE_RE.search(ctl_close_tx)
            ctl_clfm = FOCUS_RE.search(ctl_close_tx)
            ctl_clcm = CLICK_RE.search(ctl_close_tx)
            ctl_close = None
            ctl_close_focus = None
            ctl_close_click = None
            if ctl_clm:
                ctl_close = {
                    "window": ctl_clm.group(1), "frame": int(ctl_clm.group(2)),
                    "damage_rects": int(ctl_clm.group(3)),
                    "flushed_pixels": int(ctl_clm.group(4)),
                    "focus": ctl_clm.group(5), "closed": int(ctl_clm.group(6)),
                }
            if ctl_clfm:
                ctl_close_focus = {
                    "prev": ctl_clfm.group(1), "current": ctl_clfm.group(2),
                    "window": int(ctl_clfm.group(3)), "frame": int(ctl_clfm.group(4)),
                    "focus_changes": int(ctl_clfm.group(7)),
                }
            if ctl_clcm:
                ctl_close_click = {
                    "target": ctl_clcm.group(1), "x": int(ctl_clcm.group(2)),
                    "y": int(ctl_clcm.group(3)), "title": int(ctl_clcm.group(4)),
                    "focus": ctl_clcm.group(5), "clicks": int(ctl_clcm.group(9)),
                }
            ctl_close_ppm = artifacts / "desktop-controls-close.ppm"
            ctl_cw, ctl_ch, ctl_close_px = capture_ppm(q, ctl_close_ppm)
            ppm_to_png(ctl_close_ppm, shots / "desktop-controls-close.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_close_ok = (
                ctl_close_move_wait and ctl_close_wait and ctl_close_focus_wait
                and ctl_close is not None and ctl_close_focus is not None
                and ctl_close_click is not None
                and ctl_close["window"] == "explorer" and ctl_close["frame"] == 23
                and ctl_close["damage_rects"] == 4
                and ctl_close["flushed_pixels"] == 546079
                and ctl_close["focus"] == "settings" and ctl_close["closed"] == 1
                and ctl_close_focus["prev"] == "explorer"
                and ctl_close_focus["current"] == "settings"
                and ctl_close_focus["window"] == 3
                and ctl_close_focus["frame"] == 23
                and ctl_close_focus["focus_changes"] == 2
                and ctl_close_click["target"] == "explorer"
                and ctl_close_click["x"] == 625 and ctl_close_click["y"] == 384
                and ctl_close_click["title"] == 1
                and ctl_close_click["focus"] == "settings"
                and ctl_close_click["clicks"] == 5
                and ctl_cw == 1280 and ctl_ch == 800
                and pixel(ctl_close_px, ctl_cw, 600, 620) == BLACK
                and pixel(ctl_close_px, ctl_cw, 400, 385) == PANEL
                and pixel(ctl_close_px, ctl_cw, 900, 435) == GOLD
                and pixel(ctl_close_px, ctl_cw, 336, 104) == PANEL2
                and pixel(ctl_close_px, ctl_cw, 655, 745) == BLACK
                and pixel(ctl_close_px, ctl_cw, 800, 745) == PANEL2
            )
            check(
                names[13], ctl_close_ok,
                f"window={ctl_close['window'] if ctl_close else 'missing'}, "
                f"rects={ctl_close['damage_rects'] if ctl_close else 'missing'}, "
                f"pixels={ctl_close['flushed_pixels'] if ctl_close else 'missing'}, "
                f"focus={ctl_close_focus['prev'] if ctl_close_focus else 'missing'}->"
                f"{ctl_close_focus['current'] if ctl_close_focus else 'missing'}, "
                f"closed={ctl_close['closed'] if ctl_close else 'missing'}, "
                f"hidden_spot={pixel(ctl_close_px, ctl_cw, 600, 620)}, "
                f"settings_title={pixel(ctl_close_px, ctl_cw, 900, 435)}, "
                f"dock_tile={pixel(ctl_close_px, ctl_cw, 655, 745)}",
            )

            # Click the dock tile of the closed window to reopen and focus it.
            ctl_reopen2_move_wait = ctl_move(89, 380)
            ctl_p14 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_open2_wait = q.wait_for("YEEYEEOS_DESKTOP_OPEN", 4.0, start=ctl_p14)
            ctl_open2_focus_wait = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 2.0, start=ctl_p14)
            time.sleep(0.1)
            ctl_open2_tx = q.serial_text()[ctl_p14:]
            ctl_o2m = OPEN_RE.search(ctl_open2_tx)
            ctl_o2fm = FOCUS_RE.search(ctl_open2_tx)
            ctl_o2cm = CLICK_RE.search(ctl_open2_tx)
            ctl_reopen2 = None
            ctl_reopen2_focus = None
            ctl_reopen2_click = None
            if ctl_o2m:
                ctl_reopen2 = {
                    "window": ctl_o2m.group(1), "state": ctl_o2m.group(2),
                    "x": int(ctl_o2m.group(3)), "y": int(ctl_o2m.group(4)),
                    "w": int(ctl_o2m.group(5)), "h": int(ctl_o2m.group(6)),
                    "frame": int(ctl_o2m.group(7)),
                    "damage_rects": int(ctl_o2m.group(8)),
                    "flushed_pixels": int(ctl_o2m.group(9)),
                    "opens": int(ctl_o2m.group(10)),
                }
            if ctl_o2fm:
                ctl_reopen2_focus = {
                    "prev": ctl_o2fm.group(1), "current": ctl_o2fm.group(2),
                    "window": int(ctl_o2fm.group(3)), "frame": int(ctl_o2fm.group(4)),
                    "focus_changes": int(ctl_o2fm.group(7)),
                }
            if ctl_o2cm:
                ctl_reopen2_click = {
                    "target": ctl_o2cm.group(1), "x": int(ctl_o2cm.group(2)),
                    "y": int(ctl_o2cm.group(3)), "title": int(ctl_o2cm.group(4)),
                    "focus": ctl_o2cm.group(5), "clicks": int(ctl_o2cm.group(9)),
                }
            ctl_open2_ppm = artifacts / "desktop-controls-reopen-closed.ppm"
            ctl_o2w, ctl_o2h, ctl_open2_px = capture_ppm(q, ctl_open2_ppm)
            ppm_to_png(ctl_open2_ppm, shots / "desktop-controls-reopen-closed.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_reopen2_ok = (
                ctl_reopen2_move_wait and ctl_open2_wait and ctl_open2_focus_wait
                and ctl_reopen2 is not None and ctl_reopen2_focus is not None
                and ctl_reopen2_click is not None
                and ctl_reopen2["window"] == "explorer"
                and ctl_reopen2["state"] == "normal"
                and ctl_reopen2["x"] == 140 and ctl_reopen2["y"] == 370
                and ctl_reopen2["w"] == 499 and ctl_reopen2["h"] == 265
                and ctl_reopen2["frame"] == 27
                and ctl_reopen2["damage_rects"] == 4
                and ctl_reopen2["flushed_pixels"] == 546079
                and ctl_reopen2["opens"] == 2
                and ctl_reopen2_focus["prev"] == "settings"
                and ctl_reopen2_focus["current"] == "explorer"
                and ctl_reopen2_focus["window"] == 2
                and ctl_reopen2_focus["frame"] == 27
                and ctl_reopen2_focus["focus_changes"] == 3
                and ctl_reopen2_click["target"] == "dock:explorer"
                and ctl_reopen2_click["x"] == 714
                and ctl_reopen2_click["y"] == 764
                and ctl_reopen2_click["title"] == 0
                and ctl_reopen2_click["focus"] == "explorer"
                and ctl_reopen2_click["clicks"] == 6
                and ctl_o2w == 1280 and ctl_o2h == 800
                and pixel(ctl_open2_px, ctl_o2w, 400, 385) == GREEN
                and pixel(ctl_open2_px, ctl_o2w, 900, 435) == PANEL2
                and pixel(ctl_open2_px, ctl_o2w, 600, 620) == PANEL
                and pixel(ctl_open2_px, ctl_o2w, 655, 745) == PANEL2
            )
            check(
                names[14], ctl_reopen2_ok,
                f"state={ctl_reopen2['state'] if ctl_reopen2 else 'missing'}, "
                f"geometry=({ctl_reopen2['x'] if ctl_reopen2 else 'missing'},"
                f"{ctl_reopen2['y'] if ctl_reopen2 else 'missing'},"
                f"{ctl_reopen2['w'] if ctl_reopen2 else 'missing'},"
                f"{ctl_reopen2['h'] if ctl_reopen2 else 'missing'}), "
                f"rects={ctl_reopen2['damage_rects'] if ctl_reopen2 else 'missing'}, "
                f"pixels={ctl_reopen2['flushed_pixels'] if ctl_reopen2 else 'missing'}, "
                f"focus={ctl_reopen2_focus['prev'] if ctl_reopen2_focus else 'missing'}->"
                f"{ctl_reopen2_focus['current'] if ctl_reopen2_focus else 'missing'}, "
                f"title={pixel(ctl_open2_px, ctl_o2w, 400, 385)}, "
                f"body={pixel(ctl_open2_px, ctl_o2w, 600, 620)}, "
                f"dock_tile={pixel(ctl_open2_px, ctl_o2w, 655, 745)}",
            )

            # Drag Explorer's bottom-right grip to shrink it, then exit.
            ctl_grip_move_wait = ctl_move(-81, -135)
            ctl_p15 = len(q.serial_text())
            q.monitor("mouse_button 1", settle=0.1)
            ctl_grip_wait = q.wait_for("YEEYEEOS_DESKTOP_CLICK", 4.0, start=ctl_p15)
            time.sleep(0.08)
            ctl_gcm = CLICK_RE.search(q.serial_text()[ctl_p15:])
            ctl_grip_click = None
            if ctl_gcm:
                ctl_grip_click = {
                    "target": ctl_gcm.group(1), "x": int(ctl_gcm.group(2)),
                    "y": int(ctl_gcm.group(3)), "title": int(ctl_gcm.group(4)),
                    "focus": ctl_gcm.group(5), "frame": int(ctl_gcm.group(6)),
                    "damage_rects": int(ctl_gcm.group(7)),
                    "flushed_pixels": int(ctl_gcm.group(8)),
                    "clicks": int(ctl_gcm.group(9)),
                }
            ctl_p15b = len(q.serial_text())
            q.monitor("mouse_move -40 -30", settle=0.1)
            ctl_resize_wait = q.wait_for("YEEYEEOS_DESKTOP_RESIZE", 4.0, start=ctl_p15b)
            time.sleep(0.1)
            ctl_rsm = RESIZE_RE.search(q.serial_text()[ctl_p15b:])
            ctl_resize = None
            if ctl_rsm:
                ctl_resize = {
                    "window": ctl_rsm.group(1), "x": int(ctl_rsm.group(2)),
                    "y": int(ctl_rsm.group(3)), "w": int(ctl_rsm.group(4)),
                    "h": int(ctl_rsm.group(5)), "dw": int(ctl_rsm.group(6)),
                    "dh": int(ctl_rsm.group(7)), "frame": int(ctl_rsm.group(8)),
                    "damage_rects": int(ctl_rsm.group(9)),
                    "flushed_pixels": int(ctl_rsm.group(10)),
                    "resizes": int(ctl_rsm.group(11)),
                }
            ctl_resize_ppm = artifacts / "desktop-controls-resize.ppm"
            ctl_rzw, ctl_rzh, ctl_resize_px = capture_ppm(q, ctl_resize_ppm)
            ppm_to_png(ctl_resize_ppm, shots / "desktop-controls-resize.png")
            q.monitor("mouse_button 0", settle=0.1)
            time.sleep(0.08)
            ctl_xp = len(q.serial_text())
            q.monitor("sendkey esc 12", settle=0.1)
            ctl_exit_wait = q.wait_for("DESKTOP: PASS", 5.0, start=ctl_xp)
            ctl_result_wait = q.wait_for("YEEYEEOS_DESKTOP result=PASS", 2.0, start=ctl_xp)
            time.sleep(0.2)
            ctl_etx = q.serial_text()[ctl_xp:]
            ctl_rm3 = RESULT_RE.search(ctl_etx)
            ctl_result = None
            if ctl_rm3:
                ctl_result = {
                    "result": ctl_rm3.group(1), "windows": int(ctl_rm3.group(2)),
                    "frames": int(ctl_rm3.group(3)), "moves": int(ctl_rm3.group(4)),
                    "focus_changes": int(ctl_rm3.group(5)),
                    "rects_total": int(ctl_rm3.group(6)),
                    "flushed_pixels": int(ctl_rm3.group(7)),
                    "full_pixels": int(ctl_rm3.group(8)),
                    "free_before": int(ctl_rm3.group(9)),
                    "free_after": int(ctl_rm3.group(10)),
                    "pixcheck": ctl_rm3.group(11), "bad": int(ctl_rm3.group(12)),
                    "mouse_events": int(ctl_rm3.group(13)),
                    "clicks": int(ctl_rm3.group(14)),
                    "drags": int(ctl_rm3.group(15)),
                    "minimizes": int(ctl_rm3.group(16)),
                    "maximizes": int(ctl_rm3.group(17)),
                    "restores": int(ctl_rm3.group(18)),
                    "closes": int(ctl_rm3.group(19)),
                    "opens": int(ctl_rm3.group(20)),
                    "resizes": int(ctl_rm3.group(21)),
                    "raster_pixels": int(ctl_rm3.group(22)),
                    "rastercheck": ctl_rm3.group(23),
                    "wheels": int(ctl_rm3.group(24)),
                    "scrolls": int(ctl_rm3.group(25)),
                    "sides": int(ctl_rm3.group(26)),
                    "accel_events": int(ctl_rm3.group(27)),
                    "max_gain": int(ctl_rm3.group(28)),
                }
            ctl_console_ppm = artifacts / "desktop-controls-console-after.ppm"
            ctl_c3w, ctl_c3h, ctl_console_px = capture_ppm(q, ctl_console_ppm)
            ctl_shell_pos = len(q.serial_text())
            q.send_text("echo controls alive")
            ctl_shell_wait = q.wait_for("\ncontrols alive\n", 5.0, start=ctl_shell_pos)
            ctl_shell_tx = q.serial_text()[ctl_shell_pos:]
            ctl_resize_ok = (
                ctl_grip_move_wait and ctl_grip_wait
                and ctl_grip_click is not None
                and ctl_grip_click["target"] == "explorer"
                and ctl_grip_click["x"] == 633 and ctl_grip_click["y"] == 629
                and ctl_grip_click["title"] == 0
                and ctl_grip_click["focus"] == "explorer"
                and ctl_grip_click["frame"] == 29
                and ctl_grip_click["damage_rects"] == 0
                and ctl_grip_click["flushed_pixels"] == 0
                and ctl_grip_click["clicks"] == 7
                and ctl_resize_wait and ctl_resize is not None
                and ctl_resize["window"] == "explorer"
                and ctl_resize["x"] == 140 and ctl_resize["y"] == 370
                and ctl_resize["w"] == 459 and ctl_resize["h"] == 235
                and ctl_resize["dw"] == -40 and ctl_resize["dh"] == -30
                and ctl_resize["frame"] == 30
                and ctl_resize["damage_rects"] == 1
                and ctl_resize["flushed_pixels"] == 140390
                and ctl_resize["resizes"] == 1
                and ctl_rzw == 1280 and ctl_rzh == 800
                and pixel(ctl_resize_px, ctl_rzw, 400, 385) == GREEN
                and pixel(ctl_resize_px, ctl_rzw, 633, 629) == BLACK
                and pixel(ctl_resize_px, ctl_rzw, 600, 620) == BLACK
                and pixel(ctl_resize_px, ctl_rzw, 589, 599) == GREEN
                and ctl_exit_wait and ctl_result_wait and ctl_result is not None
                and "YEEYEEOS_KERNEL_PANIC" not in ctl_etx
                and ctl_result["result"] == "PASS" and ctl_result["windows"] == 4
                and ctl_result["frames"] == 30 and ctl_result["moves"] == 0
                and ctl_result["focus_changes"] == 3
                and ctl_result["rects_total"] == 61
                and ctl_result["flushed_pixels"] == 4813792
                and ctl_result["full_pixels"] == FULL_PIXELS
                and ctl_result["free_before"] > 1000
                and ctl_result["free_after"] == ctl_result["free_before"]
                and ctl_result["pixcheck"] == "ok" and ctl_result["bad"] == 0
                and ctl_result["mouse_events"] == 37 and ctl_result["clicks"] == 7
                and ctl_result["drags"] == 0 and ctl_result["minimizes"] == 1
                and ctl_result["maximizes"] == 1 and ctl_result["restores"] == 1
                and ctl_result["closes"] == 1 and ctl_result["opens"] == 2
                and ctl_result["resizes"] == 1
                and ctl_result["raster_pixels"] == 4813792
                and ctl_result["raster_pixels"] < ctl_result["frames"] * FULL_PIXELS
                and ctl_result["rastercheck"] == "ok"
                and ctl_result["wheels"] == 0 and ctl_result["scrolls"] == 0
                and ctl_result["sides"] == 0 and ctl_result["accel_events"] == 0
                and ctl_result["max_gain"] == 1
                and ctl_c3w == 1280 and ctl_c3h == 800
                and pixel(ctl_console_px, ctl_c3w, 10, 50) == CHARCOAL
                and ctl_shell_wait
                and "yee> echo controls alive" in ctl_shell_tx
            )
            check(
                names[15], ctl_resize_ok,
                f"grip_click=({ctl_grip_click['x'] if ctl_grip_click else 'missing'},"
                f"{ctl_grip_click['y'] if ctl_grip_click else 'missing'}) "
                f"title={ctl_grip_click['title'] if ctl_grip_click else 'missing'}, "
                f"resize=({ctl_resize['x'] if ctl_resize else 'missing'},"
                f"{ctl_resize['y'] if ctl_resize else 'missing'},"
                f"{ctl_resize['w'] if ctl_resize else 'missing'},"
                f"{ctl_resize['h'] if ctl_resize else 'missing'}) "
                f"rects={ctl_resize['damage_rects'] if ctl_resize else 'missing'}, "
                f"pixels={ctl_resize['flushed_pixels'] if ctl_resize else 'missing'}, "
                f"result={ctl_result['result'] if ctl_result else 'missing'}, "
                f"frames={ctl_result['frames'] if ctl_result else 'missing'}, "
                f"rects_total={ctl_result['rects_total'] if ctl_result else 'missing'}, "
                f"flushed_total={ctl_result['flushed_pixels'] if ctl_result else 'missing'}, "
                f"opens={ctl_result['opens'] if ctl_result else 'missing'}, "
                f"resizes={ctl_result['resizes'] if ctl_result else 'missing'}, "
                f"old_corner={pixel(ctl_resize_px, ctl_rzw, 633, 629)}, "
                f"new_grip={pixel(ctl_resize_px, ctl_rzw, 589, 599)}, "
                f"bad={ctl_result['bad'] if ctl_result else 'missing'}",
            )

            # All three preview sessions must report that the rasterized area
            # equals the flushed damage area, is smaller than full-screen
            # per-frame redraws, and matches a full-scene redraw at exit.
            raster_ok = (
                result is not None and result2 is not None
                and ctl_result is not None
                and result["raster_pixels"] == result["flushed_pixels"]
                and result2["raster_pixels"] == result2["flushed_pixels"]
                and ctl_result["raster_pixels"] == ctl_result["flushed_pixels"]
                and result["raster_pixels"] < result["frames"] * FULL_PIXELS
                and result2["raster_pixels"] < result2["frames"] * FULL_PIXELS
                and ctl_result["raster_pixels"] < ctl_result["frames"] * FULL_PIXELS
                and result["rastercheck"] == "ok"
                and result2["rastercheck"] == "ok"
                and ctl_result["rastercheck"] == "ok"
            )
            check(
                names[16], raster_ok,
                f"keyboard={result['raster_pixels'] if result else 'missing'}"
                f"/{result['frames'] * FULL_PIXELS if result else 'missing'} "
                f"pixels, mouse={result2['raster_pixels'] if result2 else 'missing'}"
                f"/{result2['frames'] * FULL_PIXELS if result2 else 'missing'} "
                f"pixels, controls={ctl_result['raster_pixels'] if ctl_result else 'missing'}"
                f"/{ctl_result['frames'] * FULL_PIXELS if ctl_result else 'missing'} "
                f"pixels, rastercheck={result['rastercheck'] if result else 'missing'}"
                f"/{result2['rastercheck'] if result2 else 'missing'}"
                f"/{ctl_result['rastercheck'] if ctl_result else 'missing'}",
            )
            # Fourth session: mouse wheel scrolling, side-button focus steps,
            # and burst cursor acceleration.
            ptr_sp = len(q.serial_text())
            q.send_text("desktop")
            ptr_enter_wait = q.wait_for("YEEYEEOS_DESKTOP_ENTER", 8.0, start=ptr_sp)
            ptr_frame_wait = q.wait_for("YEEYEEOS_DESKTOP_FRAME", 4.0, start=ptr_sp)
            time.sleep(0.2)
            ptr_tx = q.serial_text()[ptr_sp:]
            ptr_em = ENTER_RE.search(ptr_tx)
            ptr_fm = FRAME_RE.search(ptr_tx)
            ptr_enter_ok = bool(
                ptr_enter_wait and ptr_frame_wait and ptr_em and ptr_fm
                and ptr_em.group(9) == "ready" and ptr_em.group(10) == "burst"
                and ptr_fm.group(1) == "1" and ptr_fm.group(5) == "ok"
            )
            ptr_boot_protocol = "YEEYEEOS_MOUSE detected=1 protocol=imex" in q.serial_text()

            def parse_mouse(m: re.Match[str]) -> dict[str, int]:
                return {
                    "x": int(m.group(1)), "y": int(m.group(2)),
                    "dx": int(m.group(3)), "dy": int(m.group(4)),
                    "buttons": int(m.group(5)), "frame": int(m.group(6)),
                    "damage_rects": int(m.group(7)),
                    "flushed_pixels": int(m.group(8)),
                    "mouse_events": int(m.group(9)),
                    "raw_dx": int(m.group(10)), "raw_dy": int(m.group(11)),
                    "gain": int(m.group(12)), "wheel": int(m.group(13)),
                }

            def wait_mouse_event(pos: int, want_events: int,
                                 timeout: float = 4.0) -> dict[str, int] | None:
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    for m in MOUSE_RE.finditer(q.serial_text()[pos:]):
                        if int(m.group(9)) == want_events:
                            return parse_mouse(m)
                    if not q.alive():
                        return None
                    time.sleep(0.01)
                return None

            def wheel_step(dz: int, timeout: float = 4.0) -> tuple[bool, dict[str, int] | None]:
                pos = len(q.serial_text())
                q.monitor(f"mouse_move 0 0 {dz}", settle=0.1)
                deadline = time.monotonic() + timeout
                w = None
                while time.monotonic() < deadline:
                    m = WHEEL_RE.search(q.serial_text()[pos:])
                    if m:
                        w = {
                            "target": m.group(1), "scroll": int(m.group(2)),
                            "max_scroll": int(m.group(3)), "delta": int(m.group(4)),
                            "frame": int(m.group(5)), "damage_rects": int(m.group(6)),
                            "flushed_pixels": int(m.group(7)),
                            "wheels": int(m.group(8)), "scrolls": int(m.group(9)),
                        }
                        break
                    if not q.alive():
                        break
                    time.sleep(0.02)
                return w is not None, w

            def qmp_btn(button: str, down: bool) -> None:
                q.qmp("input-send-event", {"events": [
                    {"type": "btn", "data": {"down": down, "button": button}}]})

            # Move the cursor from (640,400) into the Explorer content area.
            ptr_moves_ok = True
            for cmd in ("mouse_move -127 50", "mouse_move -127 0", "mouse_move -86 0"):
                step_ok, _ = send_mouse(cmd)
                ptr_moves_ok = ptr_moves_ok and step_ok

            # Wheel down 8 notches: 7 scroll changes, the 8th clamps at row 7.
            wheel_down: list[dict[str, int] | None] = []
            wheel_ok = True
            for _ in range(8):
                ok, w = wheel_step(-1)
                wheel_ok = wheel_ok and ok
                wheel_down.append(w)
            wheel_scroll_ppm = artifacts / "desktop-wheel-scroll.ppm"
            wheel_sw, wheel_sh, wheel_scroll_px = capture_ppm(q, wheel_scroll_ppm)
            ppm_to_png(wheel_scroll_ppm, shots / "desktop-wheel-scroll.png")
            # Wheel up 8 notches: back to row 0, then clamp with zero damage.
            wheel_up: list[dict[str, int] | None] = []
            for _ in range(8):
                ok, w = wheel_step(1)
                wheel_ok = wheel_ok and ok
                wheel_up.append(w)
            wheel_top_ppm = artifacts / "desktop-wheel-top.ppm"
            wheel_tw, wheel_th, wheel_top_px = capture_ppm(q, wheel_top_ppm)
            ppm_to_png(wheel_top_ppm, shots / "desktop-wheel-top.png")

            # Move over the Settings window: its 16-row list scrolls with the
            # wheel (max_scroll=8) and clamps at both ends.
            ptr_settle_ok = True
            for cmd in ("mouse_move 127 110", "mouse_move 127 0", "mouse_move 127 0",
                        "mouse_move 127 0", "mouse_move 92 0"):
                step_ok, _ = send_mouse(cmd)
                ptr_settle_ok = ptr_settle_ok and step_ok
            settings_down: list[dict[str, int] | None] = []
            for _ in range(9):
                ok, w = wheel_step(-1)
                wheel_ok = wheel_ok and ok
                settings_down.append(w)
            settings_scroll_ppm = artifacts / "desktop-settings-scroll.ppm"
            settings_sw, settings_sh, settings_scroll_px = capture_ppm(
                q, settings_scroll_ppm)
            ppm_to_png(settings_scroll_ppm, shots / "desktop-settings-scroll.png")
            settings_up: list[dict[str, int] | None] = []
            for _ in range(9):
                ok, w = wheel_step(1)
                wheel_ok = wheel_ok and ok
                settings_up.append(w)

            wheel_ok = (
                ptr_enter_ok and ptr_boot_protocol and ptr_moves_ok
                and wheel_ok and ptr_settle_ok
                and len(settings_down) == 9 and len(settings_up) == 9
                and all(w is not None for w in settings_down + settings_up)
                and settings_down[0] is not None and settings_down[7] is not None
                and settings_down[8] is not None and settings_up[0] is not None
                and settings_up[7] is not None and settings_up[8] is not None
                and len(wheel_down) == 8 and len(wheel_up) == 8
                and all(w is not None for w in wheel_down + wheel_up)
                and wheel_down[0] is not None and wheel_up[0] is not None
                and wheel_down[6] is not None and wheel_down[7] is not None
                and wheel_up[6] is not None and wheel_up[7] is not None
                and wheel_down[0]["target"] == "explorer"
                and wheel_down[0]["scroll"] == 1 and wheel_down[0]["max_scroll"] == 7
                and wheel_down[0]["delta"] == 1 and wheel_down[0]["frame"] == 5
                and wheel_down[0]["damage_rects"] == 1
                and wheel_down[0]["flushed_pixels"] == 132235
                and wheel_down[0]["wheels"] == 1 and wheel_down[0]["scrolls"] == 1
                and wheel_down[6]["scroll"] == 7 and wheel_down[6]["frame"] == 11
                and wheel_down[6]["wheels"] == 7 and wheel_down[6]["scrolls"] == 7
                and wheel_down[7]["scroll"] == 7 and wheel_down[7]["delta"] == 0
                and wheel_down[7]["frame"] == 11
                and wheel_down[7]["damage_rects"] == 0
                and wheel_down[7]["flushed_pixels"] == 0
                and wheel_down[7]["wheels"] == 8 and wheel_down[7]["scrolls"] == 7
                and wheel_up[0]["scroll"] == 6 and wheel_up[0]["delta"] == -1
                and wheel_up[0]["frame"] == 12
                and wheel_up[0]["damage_rects"] == 1
                and wheel_up[0]["flushed_pixels"] == 132235
                and wheel_up[0]["wheels"] == 9 and wheel_up[0]["scrolls"] == 8
                and wheel_up[6]["scroll"] == 0 and wheel_up[6]["frame"] == 18
                and wheel_up[6]["wheels"] == 15 and wheel_up[6]["scrolls"] == 14
                and wheel_up[7]["scroll"] == 0 and wheel_up[7]["delta"] == 0
                and wheel_up[7]["frame"] == 18
                and wheel_up[7]["damage_rects"] == 0
                and wheel_up[7]["flushed_pixels"] == 0
                and wheel_up[7]["wheels"] == 16 and wheel_up[7]["scrolls"] == 14
                and settings_down[0]["target"] == "settings"
                and settings_down[0]["scroll"] == 1
                and settings_down[0]["max_scroll"] == 8
                and settings_down[0]["delta"] == 1
                and settings_down[0]["frame"] == 24
                and settings_down[0]["damage_rects"] == 1
                and settings_down[0]["flushed_pixels"] == 109940
                and settings_down[0]["wheels"] == 17
                and settings_down[0]["scrolls"] == 15
                and settings_down[7]["scroll"] == 8
                and settings_down[7]["frame"] == 31
                and settings_down[7]["wheels"] == 24
                and settings_down[7]["scrolls"] == 22
                and settings_down[8]["scroll"] == 8
                and settings_down[8]["delta"] == 0
                and settings_down[8]["frame"] == 31
                and settings_down[8]["damage_rects"] == 0
                and settings_down[8]["flushed_pixels"] == 0
                and settings_down[8]["wheels"] == 25
                and settings_down[8]["scrolls"] == 22
                and settings_up[0]["scroll"] == 7
                and settings_up[0]["delta"] == -1
                and settings_up[0]["frame"] == 32
                and settings_up[0]["damage_rects"] == 1
                and settings_up[0]["flushed_pixels"] == 109940
                and settings_up[0]["wheels"] == 26
                and settings_up[0]["scrolls"] == 23
                and settings_up[7]["scroll"] == 0
                and settings_up[7]["frame"] == 39
                and settings_up[7]["wheels"] == 33
                and settings_up[7]["scrolls"] == 30
                and settings_up[8]["scroll"] == 0
                and settings_up[8]["delta"] == 0
                and settings_up[8]["frame"] == 39
                and settings_up[8]["damage_rects"] == 0
                and settings_up[8]["flushed_pixels"] == 0
                and settings_up[8]["wheels"] == 34
                and settings_up[8]["scrolls"] == 30
                and settings_sw == 1280 and settings_sh == 800
                and pixel(settings_scroll_px, settings_sw, 1126, 475) == LINE
                and pixel(settings_scroll_px, settings_sw, 1126, 640) == GOLD
                and wheel_sw == 1280 and wheel_sh == 800
                and wheel_tw == 1280 and wheel_th == 800
                and pixel(wheel_scroll_px, wheel_sw, 621, 444) == LINE
                and pixel(wheel_scroll_px, wheel_sw, 621, 600) == GOLD
                and pixel(wheel_top_px, wheel_tw, 621, 444) == GOLD
                and pixel(wheel_top_px, wheel_tw, 621, 600) == LINE
            )
            check(
                names[17], wheel_ok,
                f"target={wheel_down[0]['target'] if wheel_down and wheel_down[0] else 'missing'}, "
                f"scroll=1->{wheel_down[6]['scroll'] if wheel_down and wheel_down[6] else 'missing'} "
                f"clamp={wheel_down[7]['scroll'] if wheel_down and wheel_down[7] else 'missing'}, "
                f"rects={wheel_down[0]['damage_rects'] if wheel_down and wheel_down[0] else 'missing'}, "
                f"pixels={wheel_down[0]['flushed_pixels'] if wheel_down and wheel_down[0] else 'missing'}, "
                f"wheels={settings_up[8]['wheels'] if settings_up[8] else 'missing'}, "
                f"scrolls={settings_up[8]['scrolls'] if settings_up[8] else 'missing'}, "
                f"settings_scroll={settings_down[0]['scroll'] if settings_down[0] else 'missing'}"
                f"->{settings_down[7]['scroll'] if settings_down[7] else 'missing'}, "
                f"settings_max={settings_down[0]['max_scroll'] if settings_down[0] else 'missing'}, "
                f"settings_bar={pixel(settings_scroll_px, settings_sw, 1126, 475)}/"
                f"{pixel(settings_scroll_px, settings_sw, 1126, 640)}, "
                f"scrollbar={pixel(wheel_scroll_px, wheel_sw, 621, 600)}/"
                f"{pixel(wheel_top_px, wheel_tw, 621, 600)}",
            )

            # Side buttons navigate the focus history. First build history with
            # keys: shell -> launcher -> explorer -> shell (frames 40-42).
            def key_focus(name: str) -> dict[str, object]:
                pos = len(q.serial_text())
                q.monitor(f"sendkey {name} 12", settle=0.1)
                kw = q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 4.0, start=pos)
                time.sleep(0.1)
                tx = q.serial_text()[pos:]
                km = FOCUS_RE.search(tx)
                focus = None
                if km:
                    focus = {
                        "prev": km.group(1), "current": km.group(2),
                        "window": int(km.group(3)), "frame": int(km.group(4)),
                        "damage_rects": int(km.group(5)),
                        "flushed_pixels": int(km.group(6)),
                        "focus_changes": int(km.group(7)),
                    }
                return {"wait": kw, "focus": focus}

            def side_press(button: str, expect_focus: bool) -> dict[str, object]:
                pos = len(q.serial_text())
                qmp_btn(button, True)
                sw = q.wait_for("YEEYEEOS_DESKTOP_SIDE", 4.0, start=pos)
                if expect_focus:
                    q.wait_for("YEEYEEOS_DESKTOP_FOCUS", 2.0, start=pos)
                q.wait_for("YEEYEEOS_DESKTOP_MOUSE", 2.0, start=pos)
                time.sleep(0.1)
                tx = q.serial_text()[pos:]
                sm = SIDE_RE.search(tx)
                fm2 = FOCUS_RE.search(tx)
                side = None
                focus = None
                if sm:
                    side = {
                        "button": sm.group(1), "target": sm.group(2),
                        "frame": int(sm.group(3)),
                        "damage_rects": int(sm.group(4)),
                        "flushed_pixels": int(sm.group(5)),
                        "sides": int(sm.group(6)),
                        "hist_back": int(sm.group(7)),
                        "hist_forward": int(sm.group(8)),
                    }
                if fm2:
                    focus = {
                        "prev": fm2.group(1), "current": fm2.group(2),
                        "window": int(fm2.group(3)), "frame": int(fm2.group(4)),
                        "damage_rects": int(fm2.group(5)),
                        "flushed_pixels": int(fm2.group(6)),
                        "focus_changes": int(fm2.group(7)),
                    }
                rel_pos = len(q.serial_text())
                qmp_btn(button, False)
                rw = q.wait_for("YEEYEEOS_DESKTOP_MOUSE", 4.0, start=rel_pos)
                time.sleep(0.08)
                rm2 = MOUSE_RE.search(q.serial_text()[rel_pos:])
                rel = parse_mouse(rm2) if rm2 else None
                return {
                    "wait": sw and rw,
                    "tx": tx,
                    "side": side,
                    "focus": focus,
                    "release": rel,
                }

            key_setup = [key_focus("2"), key_focus("3"), key_focus("1")]

            def side_fields(r: dict[str, object]) -> dict[str, int | str | None]:
                s = r["side"]
                f = r["focus"]
                rel = r["release"]
                out: dict[str, int | str | None] = {}
                if s:
                    out.update(s)  # type: ignore[arg-type]
                out["focus"] = None if f is None else (
                    f"{f['prev']}->{f['current']}" if isinstance(f, dict) else None)
                out["focus_changes"] = None if not isinstance(f, dict) else f["focus_changes"]
                out["release_buttons"] = None if not isinstance(rel, dict) else rel["buttons"]
                out["release_dx"] = None if not isinstance(rel, dict) else rel["dx"]
                out["release_rects"] = None if not isinstance(rel, dict) else rel["damage_rects"]
                out["release_pixels"] = None if not isinstance(rel, dict) else rel["flushed_pixels"]
                out["mouse_events"] = None if not isinstance(rel, dict) else rel["mouse_events"]
                return out

            hb1 = side_press("side", True)   # back -> explorer
            side_back_ppm = artifacts / "desktop-side-back.ppm"
            sbbw, sbbh, side_back_px = capture_ppm(q, side_back_ppm)
            ppm_to_png(side_back_ppm, shots / "desktop-side-back.png")
            hb2 = side_press("side", True)   # back -> launcher
            hb3 = side_press("side", True)   # back -> shell
            hb4 = side_press("side", False)  # back -> none (empty back stack)
            hf1 = side_press("extra", True)  # forward -> launcher
            side_fwd_ppm = artifacts / "desktop-side-forward.ppm"
            sfbw, sfbh, side_fwd_px = capture_ppm(q, side_fwd_ppm)
            ppm_to_png(side_fwd_ppm, shots / "desktop-side-forward.png")
            key4 = key_focus("4")            # new focus change clears forward
            hf2 = side_press("extra", False)  # forward -> none (cleared)
            hb5 = side_press("side", True)   # back -> launcher
            hb6 = side_press("side", True)   # back -> shell

            f1 = side_fields(hb1)
            f2 = side_fields(hb2)
            f3 = side_fields(hb3)
            f4 = side_fields(hb4)
            f5 = side_fields(hf1)
            f6 = side_fields(hf2)
            f7 = side_fields(hb5)
            f8 = side_fields(hb6)

            def key_fields(k: dict[str, object], prev: str, cur: str, win: int,
                           frame: int, rects: int, pixels: int, fc: int) -> bool:
                focus = k["focus"]
                return bool(
                    k["wait"] and isinstance(focus, dict)
                    and focus["prev"] == prev and focus["current"] == cur
                    and focus["window"] == win and focus["frame"] == frame
                    and focus["damage_rects"] == rects
                    and focus["flushed_pixels"] == pixels
                    and focus["focus_changes"] == fc
                )

            def side_rows_ok(fields: dict[str, int | str | None], r: dict[str, object],
                             button: str, target: str, frame: int, rects: int,
                             pixels: int, sides: int, hb: int, hf: int,
                             focus: str | None, focus_changes: int | None,
                             mouse_events: int) -> bool:
                rel = r["release"]
                return bool(
                    r["wait"] and isinstance(rel, dict)
                    and "YEEYEEOS_DESKTOP_CLICK" not in str(r["tx"])
                    and fields["button"] == button and fields["target"] == target
                    and fields["frame"] == frame and fields["damage_rects"] == rects
                    and fields["flushed_pixels"] == pixels and fields["sides"] == sides
                    and fields["hist_back"] == hb and fields["hist_forward"] == hf
                    and fields["focus"] == focus and fields["focus_changes"] == focus_changes
                    and fields["release_buttons"] == 0 and fields["release_dx"] == 0
                    and fields["release_rects"] == 0 and fields["release_pixels"] == 0
                    and fields["mouse_events"] == mouse_events
                )

            side_ok = (
                key_fields(key_setup[0], "shell", "launcher", 1, 40, 4, 446492, 1)
                and key_fields(key_setup[1], "launcher", "explorer", 2, 41, 4, 422575, 2)
                and key_fields(key_setup[2], "explorer", "shell", 0, 42, 4, 593797, 3)
                and side_rows_ok(f1, hb1, "back", "explorer", 43, 4, 593797, 1, 2, 1,
                                 "shell->explorer", 4, 44)
                and side_rows_ok(f2, hb2, "back", "launcher", 44, 4, 422575, 2, 1, 2,
                                 "explorer->launcher", 5, 46)
                and side_rows_ok(f3, hb3, "back", "shell", 45, 4, 446492, 3, 0, 3,
                                 "launcher->shell", 6, 48)
                and side_rows_ok(f4, hb4, "back", "none", 45, 0, 0, 4, 0, 3,
                                 None, None, 50)
                and side_rows_ok(f5, hf1, "forward", "launcher", 46, 4, 446492, 5, 1, 2,
                                 "shell->launcher", 7, 52)
                and key_fields(key4, "launcher", "settings", 3, 47, 3, 413844, 8)
                and side_rows_ok(f6, hf2, "forward", "none", 47, 0, 0, 6, 2, 0,
                                 None, None, 54)
                and side_rows_ok(f7, hb5, "back", "launcher", 48, 3, 413844, 7, 1, 1,
                                 "settings->launcher", 9, 56)
                and side_rows_ok(f8, hb6, "back", "shell", 49, 4, 446492, 8, 0, 2,
                                 "launcher->shell", 10, 58)
                and sbbw == 1280 and sbbh == 800
                and sfbw == 1280 and sfbh == 800
                and pixel(side_back_px, sbbw, 560, 396) == GREEN
                and pixel(side_back_px, sbbw, 900, 435) == PANEL2
                and pixel(side_back_px, sbbw, 336, 104) == PANEL2
                and pixel(side_fwd_px, sfbw, 840, 132) == GOLD
                and pixel(side_fwd_px, sfbw, 560, 396) == PANEL2
                and pixel(side_fwd_px, sfbw, 336, 104) == PANEL2
            )
            check(
                names[18], side_ok,
                f"back={f1['target']} ({f1['focus']}), then={f2['target']}/{f3['target']}/"
                f"{f4['target']}, forward={f5['target']} ({f5['focus']}), "
                f"key4={f5['focus_changes']}->8, forward_cleared={f6['target']}, "
                f"back2={f7['target']}/{f8['target']}, "
                f"hist={f1['hist_back']}/{f1['hist_forward']}->"
                f"{f8['hist_back']}/{f8['hist_forward']}, "
                f"rects={f1['damage_rects']}, pixels={f1['flushed_pixels']}, "
                f"events={f8['mouse_events']}, "
                f"back_explorer_title={pixel(side_back_px, sbbw, 560, 396)}, "
                f"fwd_launcher_title={pixel(side_fwd_px, sfbw, 840, 132)}",
            )

            # Acceleration: six rapid +10 rel events ramp 1x,1x,2x,2x,3x,3x,
            # then a pause resets the gain to 1x for the next move.
            accel_burst: list[dict[str, int] | None] = []
            accel_ok = True
            for _ in range(6):
                pos = len(q.serial_text())
                count = len(re.findall(r"YEEYEEOS_DESKTOP_MOUSE ", q.serial_text()[ptr_sp:]))
                q.qmp("input-send-event", {"events": [
                    {"type": "rel", "data": {"axis": "x", "value": 10}}]})
                ev = wait_mouse_event(pos, count + 1)
                accel_ok = accel_ok and ev is not None
                accel_burst.append(ev)
            time.sleep(0.4)
            pos = len(q.serial_text())
            count = len(re.findall(r"YEEYEEOS_DESKTOP_MOUSE ", q.serial_text()[ptr_sp:]))
            q.qmp("input-send-event", {"events": [
                {"type": "rel", "data": {"axis": "x", "value": 10}}]})
            accel_after = wait_mouse_event(pos, count + 1)

            ptr_xp = len(q.serial_text())
            q.monitor("sendkey esc 12", settle=0.1)
            ptr_exit_wait = q.wait_for("DESKTOP: PASS", 5.0, start=ptr_xp)
            ptr_result_wait = q.wait_for("YEEYEEOS_DESKTOP result=PASS", 2.0, start=ptr_xp)
            time.sleep(0.2)
            ptr_etx = q.serial_text()[ptr_xp:]
            ptr_rm = RESULT_RE.search(ptr_etx)
            ptr_result = None
            if ptr_rm:
                ptr_result = {
                    "result": ptr_rm.group(1), "windows": int(ptr_rm.group(2)),
                    "frames": int(ptr_rm.group(3)), "moves": int(ptr_rm.group(4)),
                    "focus_changes": int(ptr_rm.group(5)),
                    "rects_total": int(ptr_rm.group(6)),
                    "flushed_pixels": int(ptr_rm.group(7)),
                    "full_pixels": int(ptr_rm.group(8)),
                    "free_before": int(ptr_rm.group(9)),
                    "free_after": int(ptr_rm.group(10)),
                    "pixcheck": ptr_rm.group(11), "bad": int(ptr_rm.group(12)),
                    "mouse_events": int(ptr_rm.group(13)),
                    "clicks": int(ptr_rm.group(14)),
                    "drags": int(ptr_rm.group(15)),
                    "minimizes": int(ptr_rm.group(16)),
                    "maximizes": int(ptr_rm.group(17)),
                    "restores": int(ptr_rm.group(18)),
                    "closes": int(ptr_rm.group(19)),
                    "opens": int(ptr_rm.group(20)),
                    "resizes": int(ptr_rm.group(21)),
                    "raster_pixels": int(ptr_rm.group(22)),
                    "rastercheck": ptr_rm.group(23),
                    "wheels": int(ptr_rm.group(24)),
                    "scrolls": int(ptr_rm.group(25)),
                    "sides": int(ptr_rm.group(26)),
                    "accel_events": int(ptr_rm.group(27)),
                    "max_gain": int(ptr_rm.group(28)),
                    "curve": ptr_rm.group(29),
                    "accel_cycles": int(ptr_rm.group(30)),
                }
            ptr_console_ppm = artifacts / "desktop-pointer-console-after.ppm"
            pcw, pch, ptr_console_px = capture_ppm(q, ptr_console_ppm)
            ptr_shell_pos = len(q.serial_text())
            q.send_text("echo pointer alive")
            ptr_shell_wait = q.wait_for("\npointer alive\n", 5.0, start=ptr_shell_pos)
            ptr_shell_tx = q.serial_text()[ptr_shell_pos:]
            expected_burst = [
                (1, 10, 910, 50, 1, 418),
                (1, 10, 920, 51, 1, 418),
                (2, 20, 940, 52, 2, 456),
                (2, 20, 960, 53, 2, 456),
                (3, 30, 990, 54, 2, 456),
                (3, 30, 1020, 55, 2, 456),
            ]
            burst_match = accel_ok and len(accel_burst) == 6 and all(
                ev is not None
                and ev["gain"] == g and ev["dx"] == dx and ev["raw_dx"] == 10
                and ev["dy"] == 0 and ev["raw_dy"] == 0 and ev["wheel"] == 0
                and ev["buttons"] == 0 and ev["y"] == 560 and ev["x"] == x
                and ev["frame"] == f and ev["damage_rects"] == r
                and ev["flushed_pixels"] == p
                for ev, (g, dx, x, f, r, p) in zip(accel_burst, expected_burst)
            )
            accel_after_ok = (
                accel_after is not None
                and accel_after["gain"] == 1 and accel_after["dx"] == 10
                and accel_after["raw_dx"] == 10 and accel_after["x"] == 1030
                and accel_after["frame"] == 56
                and accel_after["damage_rects"] == 1
                and accel_after["flushed_pixels"] == 418
            )
            ptr_result_ok = (
                ptr_exit_wait and ptr_result_wait and ptr_result is not None
                and "YEEYEEOS_KERNEL_PANIC" not in ptr_etx
                and ptr_result["result"] == "PASS"
                and ptr_result["windows"] == 4
                and ptr_result["frames"] == 56
                and ptr_result["moves"] == 0
                and ptr_result["focus_changes"] == 10
                and ptr_result["rects_total"] == 96
                and ptr_result["flushed_pixels"] == 9287456
                and ptr_result["full_pixels"] == FULL_PIXELS
                and ptr_result["free_before"] > 1000
                and ptr_result["free_after"] == ptr_result["free_before"]
                and ptr_result["pixcheck"] == "ok" and ptr_result["bad"] == 0
                and ptr_result["mouse_events"] == 65
                and ptr_result["clicks"] == 0 and ptr_result["drags"] == 0
                and ptr_result["minimizes"] == 0 and ptr_result["maximizes"] == 0
                and ptr_result["restores"] == 0 and ptr_result["closes"] == 0
                and ptr_result["opens"] == 0 and ptr_result["resizes"] == 0
                and ptr_result["raster_pixels"] == 9287456
                and ptr_result["raster_pixels"] == ptr_result["flushed_pixels"]
                and ptr_result["raster_pixels"] < ptr_result["frames"] * FULL_PIXELS
                and ptr_result["rastercheck"] == "ok"
                and ptr_result["wheels"] == 34 and ptr_result["scrolls"] == 30
                and ptr_result["sides"] == 8 and ptr_result["accel_events"] == 4
                and ptr_result["max_gain"] == 3
                and ptr_result["curve"] == "burst"
                and ptr_result["accel_cycles"] == 0
                and pcw == 1280 and pch == 800
                and pixel(ptr_console_px, pcw, 10, 50) == CHARCOAL
                and ptr_shell_wait
                and "yee> echo pointer alive" in ptr_shell_tx
            )
            check(
                names[19], burst_match and accel_after_ok and ptr_result_ok,
                f"gains={[ev['gain'] if ev else 'missing' for ev in accel_burst]} "
                f"dxs={[ev['dx'] if ev else 'missing' for ev in accel_burst]} "
                f"after={accel_after['x'] if accel_after else 'missing'}"
                f"/gain={accel_after['gain'] if accel_after else 'missing'}, "
                f"result={ptr_result['result'] if ptr_result else 'missing'}, "
                f"frames={ptr_result['frames'] if ptr_result else 'missing'}, "
                f"flushed={ptr_result['flushed_pixels'] if ptr_result else 'missing'}, "
                f"wheels={ptr_result['wheels'] if ptr_result else 'missing'}, "
                f"sides={ptr_result['sides'] if ptr_result else 'missing'}, "
                f"accel_events={ptr_result['accel_events'] if ptr_result else 'missing'}, "
                f"max_gain={ptr_result['max_gain'] if ptr_result else 'missing'}, "
                f"rastercheck={ptr_result['rastercheck'] if ptr_result else 'missing'}, "
                f"bad={ptr_result['bad'] if ptr_result else 'missing'}",
            )

            # Fifth session: configurable acceleration curves. `desktop
            # accel=linear` starts on the linear curve (1x/2x/3x); C cycles
            # linear -> off -> burst and redraws the Settings ACCEL CURVE row.
            s5 = len(q.serial_text())
            q.send_text("desktop accel=linear")
            s5_enter_wait = q.wait_for("YEEYEEOS_DESKTOP_ENTER", 8.0, start=s5)
            s5_frame_wait = q.wait_for("YEEYEEOS_DESKTOP_FRAME", 4.0, start=s5)
            time.sleep(0.2)
            s5_tx = q.serial_text()[s5:]
            s5_em = ENTER_RE.search(s5_tx)
            s5_fm = FRAME_RE.search(s5_tx)
            s5_enter_ok = bool(
                s5_enter_wait and s5_frame_wait and s5_em and s5_fm
                and s5_em.group(9) == "ready" and s5_em.group(10) == "linear"
                and s5_fm.group(1) == "1" and s5_fm.group(5) == "ok"
            )
            accel_linear_ppm = artifacts / "desktop-accel-linear.ppm"
            alw, alh, accel_linear_px = capture_ppm(q, accel_linear_ppm)
            ppm_to_png(accel_linear_ppm, shots / "desktop-accel-linear.png")

            def s5_move() -> dict[str, int] | None:
                pos = len(q.serial_text())
                count = len(re.findall(r"YEEYEEOS_DESKTOP_MOUSE ", q.serial_text()[s5:]))
                q.qmp("input-send-event", {"events": [
                    {"type": "rel", "data": {"axis": "x", "value": 10}}]})
                return wait_mouse_event(pos, count + 1)

            def s5_cycle() -> tuple[bool, dict[str, object] | None]:
                pos = len(q.serial_text())
                q.monitor("sendkey c 12", settle=0.1)
                ok = q.wait_for("YEEYEEOS_DESKTOP_ACCEL", 4.0, start=pos)
                time.sleep(0.1)
                m = ACCEL_RE.search(q.serial_text()[pos:])
                a = None
                if m:
                    a = {
                        "prev": m.group(1), "current": m.group(2),
                        "frame": int(m.group(3)), "damage_rects": int(m.group(4)),
                        "flushed_pixels": int(m.group(5)),
                        "accel_cycles": int(m.group(6)),
                    }
                return ok, a

            linear_burst: list[dict[str, int] | None] = []
            s5_ok = True
            for _ in range(6):
                ev = s5_move()
                s5_ok = s5_ok and ev is not None
                linear_burst.append(ev)
            time.sleep(0.4)
            linear_after = s5_move()
            cyc1_ok, cyc1 = s5_cycle()
            off_burst: list[dict[str, int] | None] = []
            for _ in range(6):
                ev = s5_move()
                s5_ok = s5_ok and ev is not None
                off_burst.append(ev)
            cyc2_ok, cyc2 = s5_cycle()
            burst_burst: list[dict[str, int] | None] = []
            for _ in range(6):
                ev = s5_move()
                s5_ok = s5_ok and ev is not None
                burst_burst.append(ev)
            time.sleep(0.4)
            burst_after = s5_move()

            def curve_burst_ok(events: list[dict[str, int] | None],
                               rows: list[tuple[int, int, int, int, int, int]]) -> bool:
                return len(events) == len(rows) and all(
                    ev is not None
                    and ev["gain"] == g and ev["dx"] == dx and ev["raw_dx"] == 10
                    and ev["dy"] == 0 and ev["raw_dy"] == 0 and ev["wheel"] == 0
                    and ev["buttons"] == 0 and ev["y"] == 400 and ev["x"] == x
                    and ev["frame"] == f and ev["damage_rects"] == r
                    and ev["flushed_pixels"] == p
                    for ev, (g, dx, x, f, r, p) in zip(events, rows)
                )

            linear_rows = [
                (1, 10, 650, 2, 1, 418), (2, 20, 670, 3, 2, 456),
                (3, 30, 700, 4, 2, 456), (3, 30, 730, 5, 2, 456),
                (3, 30, 760, 6, 2, 456), (3, 30, 790, 7, 2, 456),
            ]
            off_rows = [
                (1, 10, 810, 10, 1, 418), (1, 10, 820, 11, 1, 418),
                (1, 10, 830, 12, 1, 418), (1, 10, 840, 13, 1, 418),
                (1, 10, 850, 14, 1, 418), (1, 10, 860, 15, 1, 418),
            ]
            burst_rows = [
                (1, 10, 870, 17, 1, 418), (1, 10, 880, 18, 1, 418),
                (2, 20, 900, 19, 2, 456), (2, 20, 920, 20, 2, 456),
                (3, 30, 950, 21, 2, 456), (3, 30, 980, 22, 2, 456),
            ]
            linear_ok = (
                s5_enter_ok and s5_ok
                and curve_burst_ok(linear_burst, linear_rows)
                and linear_after is not None
                and linear_after["gain"] == 1 and linear_after["dx"] == 10
                and linear_after["raw_dx"] == 10 and linear_after["x"] == 800
                and linear_after["frame"] == 8 and linear_after["damage_rects"] == 1
                and linear_after["flushed_pixels"] == 418
                and linear_after["mouse_events"] == 7
                and cyc1_ok and isinstance(cyc1, dict)
                and cyc1["prev"] == "linear" and cyc1["current"] == "off"
                and cyc1["frame"] == 9 and cyc1["damage_rects"] == 1
                and cyc1["flushed_pixels"] == 109940 and cyc1["accel_cycles"] == 1
                and curve_burst_ok(off_burst, off_rows)
                and alw == 1280 and alh == 800
                and pixel(accel_linear_px, alw, 1126, 475) == GOLD
                and pixel(accel_linear_px, alw, 1126, 640) == LINE
            )
            check(
                names[20], linear_ok,
                f"enter_accel={s5_em.group(10) if s5_em else 'missing'}, "
                f"linear_gains={[ev['gain'] if ev else 'missing' for ev in linear_burst]}, "
                f"after_gain={linear_after['gain'] if linear_after else 'missing'}, "
                f"cycle={cyc1['prev'] if isinstance(cyc1, dict) else 'missing'}->"
                f"{cyc1['current'] if isinstance(cyc1, dict) else 'missing'} "
                f"frame={cyc1['frame'] if isinstance(cyc1, dict) else 'missing'} "
                f"pixels={cyc1['flushed_pixels'] if isinstance(cyc1, dict) else 'missing'}, "
                f"off_gains={[ev['gain'] if ev else 'missing' for ev in off_burst]}, "
                f"scrollbar={pixel(accel_linear_px, alw, 1126, 475)}/"
                f"{pixel(accel_linear_px, alw, 1126, 640)}",
            )

            s5_xp = len(q.serial_text())
            q.monitor("sendkey esc 12", settle=0.1)
            s5_exit_wait = q.wait_for("DESKTOP: PASS", 5.0, start=s5_xp)
            s5_result_wait = q.wait_for("YEEYEEOS_DESKTOP result=PASS", 2.0, start=s5_xp)
            time.sleep(0.2)
            s5_etx = q.serial_text()[s5_xp:]
            s5_rm = RESULT_RE.search(s5_etx)
            s5_result = None
            if s5_rm:
                s5_result = {
                    "result": s5_rm.group(1), "windows": int(s5_rm.group(2)),
                    "frames": int(s5_rm.group(3)), "moves": int(s5_rm.group(4)),
                    "focus_changes": int(s5_rm.group(5)),
                    "rects_total": int(s5_rm.group(6)),
                    "flushed_pixels": int(s5_rm.group(7)),
                    "full_pixels": int(s5_rm.group(8)),
                    "free_before": int(s5_rm.group(9)),
                    "free_after": int(s5_rm.group(10)),
                    "pixcheck": s5_rm.group(11), "bad": int(s5_rm.group(12)),
                    "mouse_events": int(s5_rm.group(13)),
                    "clicks": int(s5_rm.group(14)), "drags": int(s5_rm.group(15)),
                    "minimizes": int(s5_rm.group(16)), "maximizes": int(s5_rm.group(17)),
                    "restores": int(s5_rm.group(18)), "closes": int(s5_rm.group(19)),
                    "opens": int(s5_rm.group(20)), "resizes": int(s5_rm.group(21)),
                    "raster_pixels": int(s5_rm.group(22)),
                    "rastercheck": s5_rm.group(23),
                    "wheels": int(s5_rm.group(24)), "scrolls": int(s5_rm.group(25)),
                    "sides": int(s5_rm.group(26)),
                    "accel_events": int(s5_rm.group(27)),
                    "max_gain": int(s5_rm.group(28)),
                    "curve": s5_rm.group(29),
                    "accel_cycles": int(s5_rm.group(30)),
                }
            s5_console_ppm = artifacts / "desktop-accel-console-after.ppm"
            s5_cw, s5_ch, s5_console_px = capture_ppm(q, s5_console_ppm)
            s5_shell_pos = len(q.serial_text())
            q.send_text("echo accel alive")
            s5_shell_wait = q.wait_for("\naccel alive\n", 5.0, start=s5_shell_pos)
            s5_shell_tx = q.serial_text()[s5_shell_pos:]
            burst_ok = (
                cyc2_ok and isinstance(cyc2, dict)
                and cyc2["prev"] == "off" and cyc2["current"] == "burst"
                and cyc2["frame"] == 16 and cyc2["damage_rects"] == 1
                and cyc2["flushed_pixels"] == 109940 and cyc2["accel_cycles"] == 2
                and curve_burst_ok(burst_burst, burst_rows)
                and burst_after is not None
                and burst_after["gain"] == 1 and burst_after["dx"] == 10
                and burst_after["raw_dx"] == 10 and burst_after["x"] == 990
                and burst_after["frame"] == 23 and burst_after["damage_rects"] == 1
                and burst_after["flushed_pixels"] == 418
                and burst_after["mouse_events"] == 20
            )
            s5_result_ok = (
                s5_exit_wait and s5_result_wait and s5_result is not None
                and "YEEYEEOS_KERNEL_PANIC" not in s5_etx
                and s5_result["result"] == "PASS" and s5_result["windows"] == 4
                and s5_result["frames"] == 23 and s5_result["moves"] == 0
                and s5_result["focus_changes"] == 0 and s5_result["rects_total"] == 32
                and s5_result["flushed_pixels"] == 1252582
                and s5_result["full_pixels"] == FULL_PIXELS
                and s5_result["free_before"] > 1000
                and s5_result["free_after"] == s5_result["free_before"]
                and s5_result["pixcheck"] == "ok" and s5_result["bad"] == 0
                and s5_result["mouse_events"] == 20
                and s5_result["clicks"] == 0 and s5_result["drags"] == 0
                and s5_result["minimizes"] == 0 and s5_result["maximizes"] == 0
                and s5_result["restores"] == 0 and s5_result["closes"] == 0
                and s5_result["opens"] == 0 and s5_result["resizes"] == 0
                and s5_result["raster_pixels"] == 1252582
                and s5_result["raster_pixels"] == s5_result["flushed_pixels"]
                and s5_result["raster_pixels"] < s5_result["frames"] * FULL_PIXELS
                and s5_result["rastercheck"] == "ok"
                and s5_result["wheels"] == 0 and s5_result["scrolls"] == 0
                and s5_result["sides"] == 0 and s5_result["accel_events"] == 9
                and s5_result["max_gain"] == 3
                and s5_result["curve"] == "burst" and s5_result["accel_cycles"] == 2
                and s5_cw == 1280 and s5_ch == 800
                and pixel(s5_console_px, s5_cw, 10, 50) == CHARCOAL
                and s5_shell_wait and "yee> echo accel alive" in s5_shell_tx
            )
            check(
                names[21], burst_ok and s5_result_ok,
                f"cycle2={cyc2['prev'] if isinstance(cyc2, dict) else 'missing'}->"
                f"{cyc2['current'] if isinstance(cyc2, dict) else 'missing'}, "
                f"burst_gains={[ev['gain'] if ev else 'missing' for ev in burst_burst]}, "
                f"after={burst_after['x'] if burst_after else 'missing'}"
                f"/gain={burst_after['gain'] if burst_after else 'missing'}, "
                f"result={s5_result['result'] if s5_result else 'missing'}, "
                f"frames={s5_result['frames'] if s5_result else 'missing'}, "
                f"flushed={s5_result['flushed_pixels'] if s5_result else 'missing'}, "
                f"accel_events={s5_result['accel_events'] if s5_result else 'missing'}, "
                f"curve={s5_result['curve'] if s5_result else 'missing'}, "
                f"cycles={s5_result['accel_cycles'] if s5_result else 'missing'}, "
                f"rastercheck={s5_result['rastercheck'] if s5_result else 'missing'}, "
                f"bad={s5_result['bad'] if s5_result else 'missing'}",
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
