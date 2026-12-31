# Xyldara Store 0.1

Status: preview, done in QEMU (2026-12-31). Xyldara Store discovers, installs,
updates, and removes `.xyldara` applications from signed repositories. It
builds on Xyldara Runtime (XYR) 0.1 (`docs/XYR.md`): a package reaches the
catalog only after `xyldara-xyr verify` accepts it, and installed packages run
through `xyldara-store run` → `xyldara-xyr run` inside the bubblewrap sandbox.
No installer is part of this work.

## Sources

- `linux/store/` — `xyldara-store` (Qt 6 Core/Gui/Qml/Quick): `src/main.cpp`,
  `CMakeLists.txt`, `qml/main.qml`, `qml/StoreButton.qml`,
  `qml/XyldaraEmblem.qml`. The ISO installs the binary at
  `/usr/local/bin/xyldara-store` (with the `yee-store` alias) and the QML at
  `/usr/share/xyldara/store/`.
- `linux/archiso/profile/airootfs/usr/share/applications/xyldara-store.desktop`
  — desktop entry (the Start launcher does not list Store yet; start it from a
  shell or a desktop launcher).
- `linux/scripts/build-xyr-packages.sh` — fills the live repository, copies
  the trusted index key, writes `sources.conf`, and runs
  `xyldara-store build-index --sign` inside the live rootfs;
  `linux/scripts/build-iso.sh` — builds the component, adds the alias, and
  verifies the installed files.

## Paths and configuration

| Path | Purpose |
| --- | --- |
| `/etc/xyldara/store/sources.conf` | repository directories, one per line; blank lines and lines starting with `#` or `;` are ignored; when no directory is listed the default is `/usr/share/xyldara/store/repo` |
| `/etc/xyldara/store/trusted/*.pem` | Ed25519 public keys trusted to sign repository indexes |
| `/var/lib/xyldara/store/installed.json` | installed state: `{"format":1,"installed":[{"id","version","sha256"}]}` (RAM-only on the live ISO) |
| `/var/lib/xyldara/store/apps/<id>.xyldara` | installed package copies, mode 0644 |

## Repository format

A repository is a directory with three parts:

- `index.json` — `{"format":1,"name":"...","packages":[...]}`. Each package
  entry has `id`, `name`, `version`, optional `description`, `permissions`
  (an array of `graphics`, `network`, `storage`), `file`
  (`packages/<name>.xyldara`), `sha256`, and `size`. Packages are sorted by
  id. Unknown fields, unsafe paths, bad ids/versions/permissions, and
  duplicate ids make the index invalid (exit 3).
- `index.json.sig` — detached Ed25519 signature over the exact bytes of
  `index.json`.
- `packages/*.xyldara` — XYR 0.1 packages. `build-index` verifies every
  package with `xyldara-xyr verify` before writing the index, so every
  indexed package has a trusted XYR signature and a manifest checksum list.
  For the same id the highest version wins; equal id and version in two files
  is an error. A package that fails verification (including an unsigned
  package) makes `build-index` fail with exit 4.

The live ISO repository `/usr/share/xyldara/store/repo` (name
`XYLDARA OS Live Repository`, index signed with the build's ephemeral
`live-key.pem`, index key installed as `xyldara-live.pem`) ships three
packages:

| Package | Version | Permissions | Signature |
| --- | --- | --- | --- |
| `XYR Sandbox Probe` (`org.xyldara.xyr-probe`) | 0.1.0 | none | trusted (XYR) |
| `XYR Open Probe` (`org.xyldara.xyr-probe-open`) | 0.1.0 | network, storage | trusted (signed store copy) |
| `XYR Sample` (`org.xyldara.xyr-sample`) | 0.1.0 | graphics | trusted (XYR) |

The standalone `/usr/share/xyldara/apps/xyldara-xyr-probe-open.xyldara` stays
unsigned for the XYR `--allow-unsigned` test; the Store repository receives a
separately packed signed copy of the same manifest and probe binary.

## Trust model

- Every catalog read (`refresh`, `list`, `info`, install/update/remove,
  `build-index`, and the Store window load) verifies `index.json.sig` with
  `openssl pkeyutl -verify -pubin -rawin` against each `*.pem` in
  `/etc/xyldara/store/trusted/`. The first valid key names the source
  `trusted:<key>.pem`.
- Before install or update, the Store checks the package file size and
  SHA-256 against the signed index and then runs `xyldara-xyr verify` on the
  package. A package signed by a key that is not in
  `/etc/xyldara/xyr/trusted/` is refused even when the repository index is
  signed.
- Installs, updates, and removals need root. `refresh`, `list`, `info`,
  `run`, and `build-index` work as a normal user; the window reports
  "installing packages needs the root account" (or the matching update/remove
  message) in red when a normal user clicks a row button.
- Exit codes: 0 ok, 2 usage, 3 invalid repository/index or package mismatch
  (missing or malformed index, package size or checksum mismatch, XYR
  verification failure, unknown fields, unsafe paths, duplicate ids), 4
  untrusted signature (unsigned or invalid index signature, no trusted index
  key, untrusted package signature, unsigned package in `build-index`), 5
  operation failed (not root, package not found or not installed, state or
  I/O error). Errors go to stderr as `xyldara-store: <message>`.

## Command line

```
xyldara-store version
xyldara-store refresh
xyldara-store list [--json]
xyldara-store info <id> [--json]
xyldara-store install <id>
xyldara-store update [<id>]
xyldara-store remove <id>
xyldara-store run <id> [-- <app args>...]
xyldara-store build-index [--sign KEY.pem] [--name NAME] <repo-dir>
```

- `refresh` re-reads every repository index and prints one `XYR_STORE_REPO`
  line per repository and a summary.
- `list` prints the merged catalog sorted by id, with each package's status:
  `available`, `installed`, or `update` (signed catalog version is newer than
  the installed version). `info` prints `XYR_STORE_INFO key=value` lines.
  `--json` switches both to compact JSON (`repos`, `packages` / a package
  object).
- `install <id>` copies the verified package to
  `/var/lib/xyldara/store/apps/<id>.xyldara` and records id, version, and
  SHA-256 in `installed.json`. Running `install` on an installed package
  installs the catalog version (this is also what the window's Update button
  calls).
- `update [<id>]` replaces installed packages for which the catalog has a
  newer version (dot-separated numeric comparison; missing parts count as 0).
  It prints `XYR_STORE_UPDATED` for each replacement, `XYR_STORE_UPTODATE`
  for each installed package that is current or absent from the catalog, and
  a final `XYR_STORE_UPDATE updated=N uptodate=N`. With `<id>`, only that
  installed package is considered.
- `remove <id>` deletes the installed copy and its state entry.
- `run <id>` forwards to `xyldara-xyr run /var/lib/xyldara/store/apps/<id>.xyldara`
  (arguments after `--` are passed to the package) and returns the package's
  exit code. It refuses packages that are not installed (exit 5).
- `build-index` scans `<repo-dir>/packages/*.xyldara`, verifies each package,
  reads its name and description from `xyldara-xyr info`, picks the highest
  version per id, writes `index.json`, and signs it into `index.json.sig`
  with `--sign KEY.pem` (without `--sign` it writes the index and removes any
  old signature, so the repository fails index trust checks).
- Repositories are read in `sources.conf` order; if two repositories carry the
  same package id, the first repository's entry stays in the catalog.

Markers on stdout:

| Marker | When |
| --- | --- |
| `XYR_STORE_REPO repo=… name=… entries=N signature=trusted:<key>` | `refresh`, one per repository |
| `XYR_STORE_REFRESH repos=N packages=N` | `refresh` summary |
| `XYR_STORE_CATALOG repos=N packages=N` | `list` header |
| `XYR_STORE_PACKAGE id=… name=… version=… permissions=<csv\|none> status=<available\|installed\|update> installed_version=<ver\|none> signature=…` | `list`, one per package |
| `XYR_STORE_INFO key=value` (`id`, `name`, `version`, `description`, `permissions`, `size`, `sha256`, `status`, `installed_version`, `signature`, `repo`) | `info` |
| `XYR_STORE_INSTALLED id=… version=… signature=… file=/var/lib/xyldara/store/apps/<id>.xyldara` | `install` |
| `XYR_STORE_UPDATED id=… from=… to=… file=…` | `update`, one per replacement |
| `XYR_STORE_UPTODATE id=… version=…` | `update`, one per current package |
| `XYR_STORE_UPDATE updated=N uptodate=N` | `update` summary |
| `XYR_STORE_REMOVED id=…` | `remove` |
| `XYR_STORE_INDEX entries=N signature=<signed:key.pem\|unsigned> file=… sha256=…` | `build-index` |

## Store window

`xyldara-store` with no arguments opens a 1000×560 Qt Quick window on the
labwc desktop (frame `(139, 82, 1140, 667)`; content origin `(140, 108)` on
the 1280×800 screen). The window lists the catalog from the signed
repositories:

- Header with emblem, "Xyldara Store", the `0.1.0 Developer Preview` pill, the
  last refresh time, and a **Refresh** button.
- Summary bar: signed repository and package counts, and the index signature
  and trusted key directory.
- One row per package (96 px high): emblem tile, package name, description,
  id and version/permission chips, a state badge (`Available`,
  `Installed <version>`, or `Update <version>`), and a 112×36 row button
  (`Install` in crimson for available packages, `Update` in crimson when a
  newer catalog version exists, `Remove` in grey when installed).
- A green or red status line under the list, and a footer with the root
  requirement and `sources.conf` path.

`Refresh` re-reads the signed repositories and shows "Catalog refreshed from
signed repositories." (green) or the error (red). A row button runs the
install, update, or remove action and shows the backend message; the list
then reloads from the catalog and installed state. The C++ backend exposes
`store.refresh()` and `store.act(id, action)` to QML as compact JSON strings.

Screenshots from the QEMU run: `docs/screenshots/xyldara-store-0.7.0.png`
(catalog, three available packages), `xyldara-store-installed-0.7.0.png`
(probe installed, badge `Installed 0.1.0`, grey Remove, green
`Installed org.xyldara.xyr-probe 0.1.0.`),
`xyldara-store-refreshed-0.7.0.png` (green
`Catalog refreshed from signed repositories.`), and
`xyldara-store-removed-0.7.0.png` (Install button back, green
`Removed org.xyldara.xyr-probe.`).

## Build integration

`linux/scripts/build-iso.sh` compiles `linux/store` with CMake in the Arch
build environment (`build_component linux/store xyldara-store store`), installs
`/usr/local/bin/xyldara-store` and the QML files, adds the `yee-store` alias,
and checks the installed paths before packing the ISO.
`linux/scripts/build-xyr-packages.sh` then packs the signed store copy of
`probe-open`, copies the three packages to
`/usr/share/xyldara/store/repo/packages/`, copies the build's public key to
`/etc/xyldara/store/trusted/xyldara-live.pem`, writes
`/etc/xyldara/store/sources.conf`, and runs
`xyldara-store build-index --sign live-key.pem --name "XYLDARA OS Live Repository"`
inside the live rootfs through proot. The build log shows
`XYR_STORE_INDEX entries=3 signature=signed:live-key.pem ...`.

## Tests

The QEMU/OVMF test `tests/test-iso-boot.py` has two Store checks; both passed
in the 82/82 run (`1230.15 s`, ISO SHA-256
`bfa82215c4bf8faa820bc179af3754e8cebe4b57ca4c1203dd69ca10ef52b69d`):

1. **Store CLI** — lists the live repository (3 packages,
   `trusted:xyldara-live.pem`) and a temporary repository signed by its own
   key (`trusted:store-test.pem`) in text and JSON; a non-root `install` is
   refused (exit 5) while non-root `refresh` and `list` work; root installs
   `org.xyldara.store.hello` 0.1.0 (file `root:root 644`, state recorded, and
   `xyldara-store run` prints `STORE_APP version=0.1.0` inside the sandbox);
   rebuilding the index with 0.2.0 makes `list` show `status=update`, `update`
   replaces it (`updated=1`) and a second `update` reports `uptodate=1`, and
   `run` prints version 0.2.0; a tampered index, an unsigned index, an
   unsigned package in `build-index`, and a package whose signer key was
   removed from trust are rejected (exit 4); a same-size package tamper is
   rejected (exit 3, checksum mismatch); non-root remove and update are
   refused (exit 5); remove deletes the file and state, a second remove and a
   run of the removed package fail (exit 5); cleanup restores the live
   catalog (1 repository, 3 packages).
2. **Store window** — opens on the root labwc desktop (diff 28.4% vs the
   desktop), a mouse click on row 0 **Install** (screen 1044, 264) installs
   `org.xyldara.xyr-probe` (button red pixels 3706 → 0, green status pixels
   440, screenshot diff 0.9% vs the catalog); `xyldara-store list` reports
   `status=installed` and `xyldara-store run` runs the installed probe in the
   sandbox (`XYR_RUN_READY`, `XYR_PROBE_DONE`, exit 0); a click on **Refresh**
   (screen 1068, 137) shows the green refresh message (green pixels 541); a
   second click on row 0 **Remove** removes the probe (file absent,
   `status=available`, red button pixels 3707, green 404); Alt+F4 closes the
   window and returns to the desktop (diff 0.0%).

Evidence: `docs/test-evidence/linux-iso-boot-0.7.0.json` and
`docs/test-evidence/linux-iso-boot-0.7.0-serial.log`. A separate local smoke
test of the same CLI sequence ran in a proot sandbox before the QEMU run.

## Limits (0.1)

- Repositories are local directories listed in `sources.conf`; there is no
  HTTP/remote transport, download progress, repository metadata refresh
  daemon, or mirrored index. The repository is read fresh on every command
  and on every window load/Refresh.
- The live ISO runs from RAM: installed packages, `installed.json`, and
  `apps/` exist only for the session.
- No Start launcher row or dock button yet; start `xyldara-store` from a
  shell (`xyldara-store`) or the desktop entry.
- No dependency resolution, no file conflict tracking, no rollback, no
  uninstall hooks, and no package size quota. Version comparison is a simple
  dot-separated comparison (numeric parts as numbers, others as text).
- No key rotation or revocation list; the ISO build key is ephemeral per
  build, so an index signed by an older build does not verify in a newer ISO
  unless its public key is copied to `/etc/xyldara/store/trusted/`.
- No permission prompt UI: package permissions come from the signed manifest
  and are enforced by XYR when the package runs.
- The window shows one row per package without scrolling; more than three
  rows in the catalog need a larger window model (the live catalog has three).
- Not tested: GUI install of a package with an update badge (the CLI update
  path is tested), non-root GUI actions, large packages, and real hardware.
