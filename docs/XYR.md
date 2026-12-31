# Xyldara Runtime (XYR) 0.1

Status: preview, done in QEMU (2026-12-31). XYR is the Xyldara application
runtime for `.xyldara` packages. It reads a package, validates its format,
verifies its Ed25519 signature and file checksums, and runs the entry point
inside a `bubblewrap` sandbox with only the permissions the manifest declares.

XYR 0.1 has no installer, no store, and no authoring tool; packages are
built by the OS build (`linux/scripts/build-xyr-packages.sh`) or with `tar`
and `openssl`. It is not a Windows compatibility layer and does not claim to
be one.

## Sources

- `linux/xyr/` — `xyldara-xyr` (Qt 6 Core): verify, info, and run.
- `linux/xyr-sample/` — `xyldara-xyr-sample` (Qt 6 Quick): the signed GUI
  sample application.
- `linux/xyr/packages/` — manifests and the console sandbox probe.
- `linux/scripts/build-xyr-packages.sh` — packs and signs the sample
  packages during the ISO build and installs the build's trusted public key.
- Installed in the live image: `/usr/local/bin/xyldara-xyr`,
  `/usr/local/bin/xyldara-xyr-sample`, `/usr/share/xyldara/apps/*.xyldara`,
  `/etc/xyldara/xyr/trusted/xyldara-live.pem`, `bubblewrap`, `openssl`.

## Package format (`.xyldara`)

An uncompressed tar archive with these top-level entries and no others:

| Entry | Required | Content |
| --- | --- | --- |
| `xyldara.json` | yes | UTF-8 JSON manifest, at most 64 KiB |
| `files.sha256` | yes | `sha256sum` output (`<64 hex>  app/...`) for every payload file |
| `manifest.sig` | no | detached Ed25519 signature over the exact `xyldara.json` bytes |
| `app/` | yes | payload directory |

Manifest fields (anything else is rejected):

| Field | Rule |
| --- | --- |
| `format` | number `1` |
| `id` | string matching `^[a-z0-9][a-z0-9._-]{2,63}$` |
| `name` | string, 1 to 80 characters after trimming |
| `version` | string matching `^[A-Za-z0-9][A-Za-z0-9.+_-]{0,31}$` |
| `description` | optional string, at most 240 characters |
| `entry` | relative path under `app/` to an executable regular file |
| `permissions` | optional array, each one of `graphics`, `network`, `storage`, no duplicates |

`validateArchiveEntries` runs `tar -tf` and `tar -tvf` before extraction and
rejects symbolic links, hard links, devices, FIFOs, absolute paths, `..`
segments, backslashes, duplicate names, and unknown top-level entries.
Extraction runs with `--no-same-owner --no-same-permissions` into a private
staging directory `/tmp/xyr-<pid>-<random>` (mode 0700), which is removed
when the command ends. After extraction XYR checks that every listed file
exists as a regular file with a matching SHA-256 hash, that no unlisted,
symlinked, or special payload entry exists under `app/`, and that the entry
point is executable.

## Signatures

`manifest.sig` is an Ed25519 signature over the raw `xyldara.json` bytes.
XYR tries every `*.pem` public key in `/etc/xyldara/xyr/trusted/` with
`openssl pkeyutl -verify -pubin -inkey <key> -rawin -in xyldara.json -sigfile
manifest.sig`. The package is trusted when one key verifies; the output names
that key (`signature=trusted:<file>`).

- Missing `manifest.sig`: the package is `unsigned`. `verify` and `run`
  reject it with exit code 4 unless `--allow-unsigned` is given (local
  development). `info` always shows the manifest and signature state.
- Present but invalid `manifest.sig`: always rejected (exit code 4), even
  with `--allow-unsigned`.
- No trusted keys: a signed package cannot be verified and is rejected.

The ISO build generates one ephemeral Ed25519 key, signs the sample packages
with it, installs only the public key as `xyldara-live.pem`, and discards
the private key. There is no key rotation, revocation list, or user key
management yet.

## Sandbox

XYR runs the entry point through `bwrap` (bubblewrap 0.13). If `bwrap` is
missing, `run` fails with exit code 5; XYR never falls back to running a
package without the sandbox.

Always applied:

- `--unshare-all` (user, mount, PID, IPC, UTS, cgroup, network namespaces),
  `--die-with-parent`, `--new-session`. `--share-net` is added only for the
  `network` permission.
- Read-only host system: `--ro-bind /usr /usr`, symlinks `/bin`, `/lib`,
  `/lib64` into `/usr`, and read-only binds of `/etc/ld.so.cache`,
  `/etc/fonts`, `/etc/ssl`, and `/etc/ca-certificates` when present. `/etc`
  otherwise stays empty, so `/etc/shadow`, `/etc/hostname`, and host
  configuration are not visible.
- Fresh `/proc`, `/dev`, `/tmp` (tmpfs), and `/dev/shm` (tmpfs); empty `/run`
  and `/home`.
- The payload `app/` directory read-only at `/app`.
- `--clearenv` with only `PATH=/usr/bin:/bin`, `HOME=/home/app`,
  `LANG=C.UTF-8`, `XYR_SANDBOX=1`, `XYR_APP_ID`, `XYR_APP_NAME`,
  `XYR_APP_VERSION`, `XYR_PERMISSIONS` (comma list or empty), and
  `XYR_SIGNED` (`trusted` or `unsigned`). Host variables (proxies, tokens,
  display variables) do not enter the sandbox unless listed here.
- Working directory `/home/app`.

Permissions:

| Permission | Effect |
| --- | --- |
| none | `/home/app` is a tmpfs; no network; no Wayland socket |
| `graphics` | binds the session's Wayland socket into the sandbox as `/run/xyr/wayland-0` and sets `XDG_RUNTIME_DIR=/run/xyr`, `WAYLAND_DISPLAY=/run/xyr/wayland-0`, `QT_QPA_PLATFORM=wayland`, `XDG_SESSION_TYPE=wayland` (and forwards `QT_QUICK_BACKEND` when set) |
| `network` | adds `--share-net` (host network namespace) and read-only `/etc/resolv.conf`, `/etc/hosts`, `/etc/nsswitch.conf` |
| `storage` | bind-mounts `/home/app` to `$XDG_DATA_HOME/xyldara/data/<id>` (default `$HOME/.local/share/xyldara/data/<id>`, mode 0700), created on first run |

`graphics` needs a running Wayland session (`XDG_RUNTIME_DIR` and the
`WAYLAND_DISPLAY` socket, default name `wayland-0`); without one `run` fails
with exit code 5.

## CLI

```
xyldara-xyr version
xyldara-xyr info [--allow-unsigned] <package.xyldara>
xyldara-xyr verify [--allow-unsigned] <package.xyldara>
xyldara-xyr run [--allow-unsigned] <package.xyldara> [-- <app args>...]
```

Exit codes: `0` ok, `2` usage error, `3` invalid package (layout, manifest,
checksum), `4` untrusted (unsigned without `--allow-unsigned`, bad signature,
no trusted key), `5` sandbox could not start. The sandboxed process's own
exit code is returned by `run` when it exits normally.

Output lines (stdout): `XYR_VERIFY_OK id=<id> version=<version>
permissions=<csv|none> signature=<trusted:key|unsigned>`, `XYR_INFO
key=value` lines for `info`, and before the process starts `XYR_RUN_READY
id=<id> version=<version> permissions=<csv|none> signature=<trusted:key|unsigned>
sandbox=bwrap pid=<bwrap pid>`. Errors go to stderr as `xyldara-xyr: <message>`.

`xyldara-xyr` needs no root privileges: bubblewrap uses unprivileged user
namespaces (or setuid `bwrap` when installed setuid).

## Sample packages in the live image

| Package | Id | Permissions | Signature | Purpose |
| --- | --- | --- | --- | --- |
| `/usr/share/xyldara/apps/xyldara-xyr-sample.xyldara` | `org.xyldara.xyr-sample` | `graphics` | signed | Qt Quick sample window showing its XYR identity, permissions, and signature state |
| `/usr/share/xyldara/apps/xyldara-xyr-probe.xyldara` | `org.xyldara.xyr-probe` | none | signed | console probe that reports `/etc/shadow`, hostname, host home, `/usr` and `/app` writes, interfaces, `/proc` count, and Wayland socket |
| `/usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara` | `org.xyldara.xyr-probe-open` | `network`, `storage` | unsigned | exercises the network namespace, the persistent per-app data directory, and `--allow-unsigned` |

## Design decisions and limits

- **Sandbox is bubblewrap, not a custom kernel layer.** The roadmap asked to
  decide the sandbox before implementing and to make no fake isolation claims.
  XYR uses Linux features through `bubblewrap` (user, mount, PID, IPC, UTS,
  cgroup, and network namespaces; `no_new_privs`). It is process isolation
  for native Linux applications, not a virtual machine and not a security
  boundary against kernel bugs. A package approved with `graphics`,
  `network`, or `storage` receives exactly those resources while running as
  the calling user (inside the user namespace root maps to that user).
- **No stealth permissions.** The manifest is a closed allow-list. Unknown
  fields and unknown permissions are format errors. There is no permission
  prompt UI, no per-app revocation store, and no fine-grained filesystem or
  network filtering.
- **No Windows compatibility.** XYR 0.1 runs native Linux (x86_64) entry
  points only. Any Windows backend is a separate, optional, untested item.
- **No secrets in packages.** Signatures protect integrity and origin
  relative to the trusted keys in the image; the build key is ephemeral per
  build, so packages signed by an older build do not verify in a newer ISO.
- **Limits:** the archive is unpacked into `/tmp` (RAM-backed on the live
  image) with no size quota; package builds are not reproducible across keys;
  `--allow-unsigned` is intended for local development only; the test runs
  XYR as root on the serial console and the root desktop, and as the non-root
  `xyldara` account from the serial console and on the `xyldara` desktop
  session (bubblewrap user namespaces); a hostile package that exploits a
  kernel or bubblewrap flaw is out of scope.

## How to build and verify

The ISO build (`linux/scripts/build-iso.sh`) compiles `xyldara-xyr` and
`xyldara-xyr-sample`, runs `linux/scripts/build-xyr-packages.sh`, and checks
that the binaries, `bwrap`, `openssl`, the three packages, and the trusted
key are in the live root.

`tests/test-iso-boot.py` checks (names 71 to 76):

1. `xyldara-xyr version`, `info`, and `verify` for the signed sample and
   probe; the unsigned `probe-open` rejected with exit code 4 and accepted
   with `--allow-unsigned`; a payload-tampered copy rejected with exit code 3
   (`checksum mismatch`); a manifest-tampered copy rejected with exit code 4
   (signature not valid for any trusted key).
2. `xyldara-xyr run` of the signed no-permission probe: `XYR_RUN_READY ...
   sandbox=bwrap`, `/etc/shadow`, `/etc/hostname`, host home, `/usr` and
   `/app` writes blocked, only `lo`, no Wayland socket, few processes in the
   PID namespace, tmpfs `$HOME` writable, and no per-app data directory.
3. `xyldara-xyr run --allow-unsigned` of `probe-open`: interfaces include
   `enp0s2` (host network), the persistent data directory
   `~/.local/share/xyldara/data/org.xyldara.xyr-probe-open` (mode 700)
   contains the probe's note after the run, `/etc/shadow` still blocked.
4. The signed Qt Quick sample runs from the serial console as a labwc window
   (`XYR_SAMPLE_READY ... platform=wayland`), the window differs from the
   desktop, the sandboxed process environment shows `HOME=/home/app`,
   `WAYLAND_DISPLAY=/run/xyr/wayland-0`, `XYR_PERMISSIONS=graphics`, and
   `XYR_SIGNED=trusted`, and Alt+F4 closes the app and `xyldara-xyr` and
   returns to the desktop. Screenshot: `docs/screenshots/xyldara-xyr-sample-0.7.0.png`.
5. XYR as the non-root `xyldara` user (`runuser -l xyldara`): `verify` of the
   signed sample succeeds; `run` of the signed no-permission probe reports
   uid 1000 inside the sandbox, blocked `/etc/shadow`, hostname, host home,
   `/usr` and `/app` writes, only `lo`, no Wayland socket, 5 processes in the
   PID namespace, a writable tmpfs `$HOME`, and no per-app data directory;
   `run --allow-unsigned` of `probe-open` reports uid 1000, `lo,enp0s2`,
   keeps `/etc/shadow` blocked, and persists its note in
   `/home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open`
   (owned `xyldara:xyldara`, mode 700; the note is owned `xyldara:xyldara`).
6. The signed Qt Quick sample started as `xyldara` with the xyldara session's
   Wayland socket (`/run/user/1000`, `wayland-0`) opens a xyldara-owned labwc
   window on the xyldara desktop; the sandboxed process environment shows
   `HOME=/home/app`, `WAYLAND_DISPLAY=/run/xyr/wayland-0`,
   `XDG_RUNTIME_DIR=/run/xyr`, `QT_QPA_PLATFORM=wayland`,
   `QT_QUICK_BACKEND=software`, `XYR_PERMISSIONS=graphics`, and
   `XYR_SIGNED=trusted`; Alt+F4 closes the app and `xyldara-xyr` and returns to
   the xyldara desktop. Screenshot:
   `docs/screenshots/xyldara-xyr-sample-xyldara-0.7.0.png`.

Recorded result (2026-12-31): **77/77 checks passed in 1167.46 s** with the
XYR checks above (checks 71 to 76 in the run order), ISO
`xyldaraos-0.7.0-dev-x86_64.iso` SHA-256
`7be411dd033545766c3ac3d74ef7fd1c6d08a695b2fc2b131c1285520849a0de`; evidence in
`docs/test-evidence/linux-iso-boot-0.7.0.json` and
`docs/test-evidence/linux-iso-boot-0.7.0-serial.log`. In that run the
root no-permission probe reported `shadow=blocked`, `hostname=blocked`,
`host_home=blocked`, `usr_write=blocked`, `app_write=blocked`,
`ifaces=lo`, `wayland=none`, and 5 processes in the PID namespace; the
root `probe-open` run saw `lo,enp0s2` and persisted its note in
`/root/.local/share/xyldara/data/org.xyldara.xyr-probe-open` (mode 700); the
root sample window differed 14.8% from the desktop and Alt+F4 restored the
desktop (diff 0.0%). The non-root `xyldara` probe reported the same blocks
with uid 1000 and `ifaces=lo` (5 processes, no data dir); the `xyldara`
`probe-open` run saw `lo,enp0s2` and owned
`/home/xyldara/.local/share/xyldara/data/org.xyldara.xyr-probe-open`
(`xyldara:xyldara`, mode 700). The sample started as `xyldara` on the xyldara
desktop differed 14.8% from that desktop; the sample and `xyldara-xyr`
processes were owned by `xyldara`, and Alt+F4 restored the desktop (diff
0.0%).

Not tested: packages larger than a few KiB, malformed archives beyond the
tamper cases above (for example symlink/hardlink entries, path traversal,
oversized manifests), concurrent runs, and real hardware.
