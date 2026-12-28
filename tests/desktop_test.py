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
    r"mouse=(ready|off)"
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
    r"frame=(\d+) damage_rects=(\d+) flushed_pixels=(\d+) mouse_events=(\d+)"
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
    r"mouse_events=(\d+) clicks=(\d+) drags=(\d+)"
)

FULL_PIXELS = 1280 * 800
CHARCOAL = (27, 31, 30)
BLACK = (11, 13, 12)
PANEL = (20, 24, 23)
PANEL2 = (31, 37, 35)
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
                and e2m.group(9) == "ready"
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
                and click["damage_rects"] == 3
                and click["flushed_pixels"] == 449377
                and click["clicks"] == 1
                and focus2["prev"] == "shell" and focus2["current"] == "explorer"
                and focus2["window"] == 2 and focus2["frame"] == 7
                and focus2["damage_rects"] == 3
                and focus2["flushed_pixels"] == 449377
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
                and dock_click["flushed_pixels"] == 393430
                and dock_click["clicks"] == 3
                and dock_focus["prev"] == "explorer"
                and dock_focus["current"] == "settings"
                and dock_focus["window"] == 3 and dock_focus["frame"] == 14
                and dock_focus["damage_rects"] == 3
                and dock_focus["flushed_pixels"] == 393430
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
                and result2["rects_total"] == 31
                and result2["flushed_pixels"] == 2039471
                and result2["full_pixels"] == FULL_PIXELS
                and result2["free_before"] > 1000
                and result2["free_after"] == result2["free_before"]
                and result2["pixcheck"] == "ok"
                and result2["bad"] == 0
                and result2["mouse_events"] == 21
                and result2["clicks"] == 4
                and result2["drags"] == 1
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
