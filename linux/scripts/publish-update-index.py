#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
"""Build and sign the XYLDARA OS whole-OS update index.

Reads the GitHub releases of the XYLDARA OS repository (public API, optional
GITHUB_TOKEN for a higher rate limit), finds every non-draft release with a
published asset named xyldaraos-<version>-x86_64.iso plus its .sha256 file,
and writes a strict index.json (format 1) and its Ed25519 signature
index.json.sig.

The index fields match linux/updater/src/main.cpp:
  root:    format, name, channel, updated_at, releases
  release: version, tag, iso, url, sha256, size, released_at, release_url, notes

Usage:
  publish-update-index.py --key PRIVATE_KEY_PEM --out DIR [--repo OWNER/NAME]
                          [--pubkey PUBLIC_KEY_PEM]

Environment:
  GITHUB_TOKEN   optional; sent as Bearer token to the GitHub API.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

ISO_RE = re.compile(r"^xyldaraos-([0-9]+(?:\.[0-9]+)*)-x86_64\.iso$")
SHA_RE = re.compile(r"^([0-9a-f]{64})\b")
API = "https://api.github.com"


def fail(msg):
    print("publish-update-index: error: %s" % msg, file=sys.stderr)
    sys.exit(1)


def api_get(url, token):
    req = urllib.request.Request(url)
    req.add_header("Accept", "application/vnd.github+json")
    req.add_header("X-GitHub-Api-Version", "2022-11-28")
    req.add_header("User-Agent", "xyldara-updater-publish")
    if token:
        req.add_header("Authorization", "Bearer " + token)
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            return resp.read()
    except urllib.error.HTTPError as exc:
        fail("GitHub API %s failed: HTTP %s %s" % (url, exc.code, exc.reason))
    except urllib.error.URLError as exc:
        fail("GitHub API %s failed: %s" % (url, exc.reason))


def fetch_releases(repo, token):
    releases = []
    page = 1
    while True:
        url = "%s/repos/%s/releases?per_page=100&page=%d" % (API, repo, page)
        batch = json.loads(api_get(url, token).decode("utf-8"))
        if not isinstance(batch, list):
            fail("unexpected releases response for page %d" % page)
        releases.extend(batch)
        if len(batch) < 100:
            break
        page += 1
    return releases


def fetch_sha_file(asset, token):
    """Download a .sha256 asset and return the lowercase hex digest."""
    url = asset.get("browser_download_url", "")
    if not url.startswith("https://"):
        fail("invalid download URL for %s" % asset.get("name"))
    req = urllib.request.Request(url)
    req.add_header("User-Agent", "xyldara-updater-publish")
    if token:
        req.add_header("Authorization", "Bearer " + token)
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            data = resp.read(4096)
    except (urllib.error.HTTPError, urllib.error.URLError) as exc:
        fail("cannot download %s: %s" % (url, exc))
    match = SHA_RE.match(data.decode("utf-8", "replace").strip().lower())
    if not match:
        fail("invalid SHA-256 file for %s" % asset.get("name"))
    return match.group(1)


def version_key(version):
    return tuple(int(p) for p in version.split("."))


def one_line(text, limit=280):
    fallback = ""
    for raw in (text or "").splitlines():
        stripped = raw.strip()
        if not stripped or stripped.startswith("!["):
            continue
        line = " ".join(stripped.lstrip("#").strip().split())
        if not line:
            continue
        if not stripped.startswith("#"):
            return line[: limit - 3] + "..." if len(line) > limit else line
        if not fallback:
            fallback = line
    return fallback[: limit - 3] + "..." if len(fallback) > limit else fallback


def collect_releases(releases, token):
    entries = []
    for rel in releases:
        if rel.get("draft"):
            continue
        if rel.get("published_at") in (None, ""):
            continue
        assets = [a for a in rel.get("assets") or [] if a.get("state", "uploaded") == "uploaded"]
        by_name = {a.get("name", ""): a for a in assets}
        for name, iso_asset in by_name.items():
            m = ISO_RE.match(name)
            if not m:
                continue
            version = m.group(1)
            tag = rel.get("tag_name", "")
            if tag != "v" + version:
                print("publish-update-index: skip %s in %s (tag must be v%s)" % (name, tag, version),
                      file=sys.stderr)
                continue
            sha_asset = by_name.get(name + ".sha256")
            if sha_asset is None:
                print("publish-update-index: skip %s in %s (no .sha256 asset)" % (name, tag),
                      file=sys.stderr)
                continue
            sha256 = fetch_sha_file(sha_asset, token)
            # GitHub reports the server-side digest for uploaded assets; it
            # must agree with the .sha256 file when present.
            digest = iso_asset.get("digest") or ""
            if digest.startswith("sha256:"):
                if digest.split(":", 1)[1].lower() != sha256:
                    fail("%s: GitHub digest %s does not match .sha256 %s" % (name, digest, sha256))
            size = iso_asset.get("size")
            if not isinstance(size, int) or size <= 0:
                fail("%s: invalid asset size" % name)
            url = iso_asset.get("browser_download_url", "")
            if not url.startswith("https://"):
                fail("%s: invalid asset URL" % name)
            entries.append({
                "version": version,
                "tag": tag,
                "iso": name,
                "url": url,
                "sha256": sha256,
                "size": size,
                "released_at": rel.get("published_at") or "",
                "release_url": rel.get("html_url") or "",
                "notes": one_line(rel.get("body")),
            })
    entries.sort(key=lambda e: version_key(e["version"]), reverse=True)
    return entries


def run_openssl(args, what):
    proc = subprocess.run(["openssl"] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        fail("%s failed: %s" % (what, proc.stderr.decode("utf-8", "replace").strip()))
    return proc


def main():
    parser = argparse.ArgumentParser(description="Build and sign the XYLDARA OS update index")
    parser.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", "TTvDaggerFN/XyldaraOS-Official"))
    parser.add_argument("--key", required=True, help="Ed25519 private key (PEM)")
    parser.add_argument("--pubkey", default="", help="trusted Ed25519 public key (PEM) for self-check")
    parser.add_argument("--out", required=True, help="output directory for index.json and index.json.sig")
    args = parser.parse_args()

    if not os.path.isfile(args.key):
        fail("signing key not found: %s" % args.key)
    token = os.environ.get("GITHUB_TOKEN", "").strip()
    releases = fetch_releases(args.repo, token)
    entries = collect_releases(releases, token)
    if not entries:
        fail("no published release with xyldaraos-<version>-x86_64.iso and .sha256 found in %s" % args.repo)

    now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z")
    index = {
        "format": 1,
        "name": "xyldara-os",
        "channel": "stable",
        "updated_at": now,
        "releases": entries,
    }
    data = (json.dumps(index, indent=2, ensure_ascii=False) + "\n").encode("utf-8")

    os.makedirs(args.out, exist_ok=True)
    index_path = os.path.join(args.out, "index.json")
    sig_path = os.path.join(args.out, "index.json.sig")
    with open(index_path, "wb") as f:
        f.write(data)
    run_openssl(["pkeyutl", "-sign", "-inkey", args.key, "-rawin", "-in", index_path, "-out", sig_path],
                "Ed25519 signing")
    sig = open(sig_path, "rb").read()
    if len(sig) != 64:
        fail("unexpected Ed25519 signature size %d" % len(sig))

    pub = args.pubkey
    if not pub:
        here = os.path.dirname(os.path.abspath(__file__))
        pub = os.path.normpath(os.path.join(here, "..", "archiso", "profile", "airootfs",
                                            "etc", "xyldara", "updater", "trusted",
                                            "xyldara-updates.pem"))
    if os.path.isfile(pub):
        run_openssl(["pkeyutl", "-verify", "-pubin", "-inkey", pub, "-rawin",
                     "-in", index_path, "-sigfile", sig_path], "signature self-check")
    else:
        print("publish-update-index: warning: public key %s not found; skipped self-check" % pub,
              file=sys.stderr)

    readme = (
        "# XYLDARA OS updates\n\n"
        "This orphan branch is the signed whole-OS update repository for XYLDARA OS.\n\n"
        "- `index.json`: release index (format 1)\n"
        "- `index.json.sig`: Ed25519 signature over the exact bytes of `index.json`\n\n"
        "Do not edit by hand. The `Publish Updates` GitHub Actions workflow rebuilds\n"
        "and signs these files from the GitHub releases of the repository.\n\n"
        "Latest release: %s (%s, %d bytes, SHA-256 `%s`)\n" %
        (entries[0]["version"], entries[0]["iso"], entries[0]["size"], entries[0]["sha256"])
    )
    with open(os.path.join(args.out, "README.md"), "w", encoding="utf-8") as f:
        f.write(readme)

    print("publish-update-index: wrote %s with %d release(s); latest %s; signature sha256 %s" %
          (index_path, len(entries), entries[0]["version"],
           hashlib.sha256(sig).hexdigest()[:16]))


if __name__ == "__main__":
    main()
