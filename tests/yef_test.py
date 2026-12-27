#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
"""Host-side tests for the YEF container tool (no kernel required)."""
from __future__ import annotations

import hashlib
import json
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
YEF = ROOT / "build" / "yef"
WORK = ROOT / "build" / "yef-test"
CHECKS: list[dict[str, object]] = []
FAILURES: list[str] = []


def check(name: str, ok: bool, detail: str = "") -> bool:
    CHECKS.append({"name": name, "ok": bool(ok), "detail": detail})
    print(f"{'PASS' if ok else 'FAIL'}: {name}" + (f" ({detail})" if detail else ""))
    if not ok:
        FAILURES.append(name)
    return ok


def run(*args: str, env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(YEF), *args], capture_output=True, text=True, env=env)


def main() -> int:
    if not YEF.is_file():
        print(f"FAIL: {YEF} not found; run 'make yef'")
        return 1
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True)

    # Minimal x86-64 payload: mov eax, 42; ret  (not executed by this host test).
    code = bytes.fromhex("b82a000000c3")
    resource = b"YeeYeeOS resource blob\n\x00\x01\x02\x03"
    (WORK / "hello.bin").write_bytes(code)
    (WORK / "hello.rsrc").write_bytes(resource)
    env = {"SOURCE_DATE_EPOCH": "1767225600", "PATH": "/usr/bin:/bin"}

    r = run("version")
    check("yef version prints 0.1.0", r.returncode == 0 and "yef 0.1.0" in r.stdout)

    a = WORK / "hello-a.yee"
    b = WORK / "hello-b.yee"
    r1 = run("create", str(a), "--code", str(WORK / "hello.bin"), "--resource", str(WORK / "hello.rsrc"),
             "--name", "HelloYee", "--version", "0.1.0", "--capabilities", "0x3", env=env)
    r2 = run("create", str(b), "--code", str(WORK / "hello.bin"), "--resource", str(WORK / "hello.rsrc"),
             "--name", "HelloYee", "--version", "0.1.0", "--capabilities", "0x3", env=env)
    check("yef create succeeds", r1.returncode == 0 and a.is_file(), r1.stdout.strip() or r1.stderr.strip())
    check("YEF build is reproducible", r1.returncode == 0 and r2.returncode == 0 and a.read_bytes() == b.read_bytes(),
          hashlib.sha256(a.read_bytes()).hexdigest()[:16] if a.exists() else "")

    raw = a.read_bytes()
    check("YEF header magic/size/arch", raw[:8] == b"YEEYEF\r\n" and struct.unpack_from("<I", raw, 8)[0] == 160
          and struct.unpack_from("<H", raw, 0x14)[0] == 0x8664)
    check("YEF flags mark unsigned developer image", struct.unpack_from("<H", raw, 0x16)[0] == 0x0002)
    check("YEF contains no PE/ELF magic", b"MZ" not in raw[:0x1000] and raw[:4] != b"\x7fELF")

    r = run("verify", str(a))
    check("yef verify accepts valid developer image", r.returncode == 0 and "integrity: OK" in r.stdout
          and "unsigned developer image" in r.stdout, r.stdout.replace("\n", " | ")[:180])

    r = run("inspect", str(a))
    check("yef inspect lists sections and manifest",
          r.returncode == 0 and "YEF 1.0" in r.stdout and ".text" in r.stdout and ".rsrc" in r.stdout
          and "HelloYee" in r.stdout and "integrity: OK" in r.stdout)

    # Verify the SHA-256 implementation against Python's hashlib: the digest
    # covers bytes [0x00,0x78) followed by [0x98,EOF) (digest field excluded).
    python_digest = hashlib.sha256(raw[:0x78] + raw[0x98:]).digest()
    stored_digest = raw[0x78:0x98]
    check("YEF SHA-256 content digest matches independent hashlib and test vector",
          python_digest == stored_digest
          and python_digest.hex() == "43ac112c83459e7c064b746287756fed64becf00aa2bd773773d368241a8bc46")

    r = run("extract", str(a), "--code", str(WORK / "out.bin"), "--resource", str(WORK / "out.rsrc"),
            "--manifest", str(WORK / "out.manifest"))
    check("yef extract recovers payloads",
          r.returncode == 0 and (WORK / "out.bin").read_bytes() == code
          and (WORK / "out.rsrc").read_bytes() == resource
          and b"name=HelloYee" in (WORK / "out.manifest").read_bytes())

    # Corrupt one byte inside the code section payload.
    bad = bytearray(raw)
    foff = struct.unpack_from("<Q", bad, 160 + 24)[0]
    bad[foff] ^= 0x01
    (WORK / "corrupt.yee").write_bytes(bad)
    r = run("verify", str(WORK / "corrupt.yee"))
    check("tampered payload is rejected", r.returncode != 0 and "digest mismatch" in (r.stdout + r.stderr))

    # Truncation.
    (WORK / "truncated.yee").write_bytes(raw[: len(raw) // 2])
    r = run("verify", str(WORK / "truncated.yee"))
    check("truncated image is rejected", r.returncode != 0 and "INVALID" in (r.stdout + r.stderr))

    # Bad section table offset.
    bad = bytearray(raw)
    struct.pack_into("<I", bad, 0x34, 200)
    (WORK / "badtable.yee").write_bytes(bad)
    r = run("verify", str(WORK / "badtable.yee"))
    check("nonzero section table offset is rejected", r.returncode != 0 and "INVALID" in (r.stdout + r.stderr))

    # Bad architecture.
    bad = bytearray(raw)
    struct.pack_into("<H", bad, 0x14, 0x3E)
    (WORK / "badarch.yee").write_bytes(bad)
    r = run("verify", str(WORK / "badarch.yee"))
    check("wrong architecture is rejected", r.returncode != 0 and "architecture" in (r.stdout + r.stderr))

    # Signed flag must not be presented as verified.
    bad = bytearray(raw)
    struct.pack_into("<H", bad, 0x16, 0x0001)
    (WORK / "signed.yee").write_bytes(bad)
    r = run("verify", str(WORK / "signed.yee"))
    check("signed flag is refused while verifier is absent",
          r.returncode != 0 and "signature" in (r.stdout + r.stderr).lower())

    # Wrong entry point.
    r = run("create", str(WORK / "badentry.yee"), "--code", str(WORK / "hello.bin"), "--entry-rva", "0x9999")
    check("entry outside code is rejected by create", r.returncode != 0)

    # Custom manifest missing required keys.
    (WORK / "bad.manifest").write_text("name=x\n")
    r = run("create", str(WORK / "badmanifest.yee"), "--code", str(WORK / "hello.bin"),
            "--manifest", str(WORK / "bad.manifest"))
    check("manifest missing required keys is rejected", r.returncode != 0)

    summary = {"tool": str(YEF), "checks": CHECKS, "failures": FAILURES}
    (WORK / "test-results.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(f"\n{len(CHECKS) - len(FAILURES)}/{len(CHECKS)} YEF checks passed")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
