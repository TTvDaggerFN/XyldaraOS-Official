# Xyldara Updater (whole-OS updates)

Xyldara Updater (`xyldara-updater`, version 0.1.0 preview) updates an installed
XYLDARA OS system to a newer release. It is a Qt 6/QML window and a CLI.
Updates come from a signed update repository hosted on GitHub. Each update is
the release ISO, so the system is updated as a whole: kernel, desktop, apps,
and OS files.

## Quick start

On an installed XYLDARA OS system (not the live ISO):

```sh
# Check the signed update repository
xyldara-updater check

# Install the newest release (root, replaces OS files, keeps user data)
sudo xyldara-updater install --confirm

# Then restart to use the new kernel
```

Open the window with `xyldara-updater` (no arguments), from the desktop
entry `Xyldara Updater`, or from the Start launcher **Updater** quick app
(Super+U also opens it). The window shows this system, the newest release,
**Check for updates**, and **Install update**.

The live ISO runs from RAM only. `install` refuses to run there (it needs
`/etc/xyldara/install.json` and no `/run/archiso`). `check` and `download`
work everywhere.

## CLI

```text
xyldara-updater [help | version]
xyldara-updater status [--json]
xyldara-updater check [--repo PATH|URL] [--json]
xyldara-updater download [--repo PATH|URL] [--iso FILE] [--out DIR] [--json]
xyldara-updater install [--repo PATH|URL] [--iso FILE] [--reinstall] [--keep-iso] [--confirm] [--json]
xyldara-updater                  (no arguments: open the Xyldara Updater window)
```

- `status` prints OS version, kernel, installed state, host, and trusted keys.
- `check` fetches `index.json` and `index.json.sig`, checks the Ed25519
  signature with the trusted keys in `/etc/xyldara/updater/trusted`, and
  compares the newest release version with the installed version.
- `download` downloads the newest release ISO and checks its size and SHA-256.
- `install` needs root and `--confirm`. It runs 9 steps: validate, check,
  space, verify, unpack, apply, initramfs, boot, record.
  - `--reinstall` applies the release even when its version equals the
    installed version.
  - `--iso FILE` uses a local ISO file instead of downloading.
  - `--keep-iso` keeps a downloaded ISO after the update.

Exit codes: 0 ok, 2 usage error, 3 operation failed, 4 untrusted signature.

Machine-readable markers on stdout: `XYLDARA_UPDATER_INFO`, `_CHECK`,
`_DOWNLOAD`, `_STEP`, `_DONE`, `_UPTODATE`, `_READY`, `_RELEASE`,
`_RESULT`, `_ERROR`.

Environment overrides: `XYLDARA_UPDATER_REPO` (default repository URL or
local directory), `XYLDARA_UPDATER_TRUSTED` (trusted key directory),
`XYLDARA_UPDATER_QML` (QML directory).

## Install steps

| Step | Action |
|---|---|
| validate | root account, installed system, complete `/etc/xyldara/install.json` |
| check | fetch and verify the signed index; pick the newest release; refuse to downgrade |
| space | require about 3x the ISO size free in `/var/tmp` |
| verify | download the ISO (or use `--iso`) and check size and SHA-256 against the signed index |
| unpack | loop-mount the ISO, `unsquashfs` `airootfs.sfs`, check the ISO version matches the index, find the kernel |
| apply | copy the new root filesystem over `/` (atomic file replace; new files first, symlinks replaced); protected paths stay |
| initramfs | `chroot / mkinitcpio -k <kernel> -S autodetect -g /boot/initramfs-linux.img` |
| boot | mount `/efi` if needed; write systemd-boot, kernel, initramfs under `/xyldara/`, `loader.conf`, and `loader/entries/xyldara.conf` |
| record | update `/etc/xyldara/install.json` and `/var/lib/xyldara/updater/last-update.json` |

Kept from the installed system: accounts and passwords (`/etc/passwd`,
`shadow`, `group`, `gshadow`, sudoers), `/home`, `/root`, `/etc/hostname`,
`/etc/fstab`, `/etc/machine-id`, `/etc/adjtime`, NetworkManager connections,
`/etc/vconsole.conf`, `/etc/locale.conf`, `/etc/ssh`, `/etc/xyldara/install.json`,
`/etc/xyldara/updater`, `/var/lib/xyldara`, `/var/lib/NetworkManager`, logs,
and `/var/tmp`.

After `boot` the system writes `XYLDARA OS <version> (installed)` as the boot
title. Restart to boot the new kernel. If the new kernel or initramfs fails to
boot, the previous kernel is not kept on the ESP: reinstall from the release
ISO with `xyldara-installer`.

## Update repository (GitHub `updates` branch)

All future XYLDARA OS upgrades and improvements go through this update
repository: publish a new signed release ISO to the GitHub releases, then the
`Publish Updates` workflow rebuilds `index.json` and `index.json.sig` on the
`updates` branch. Installed systems pick it up with Xyldara Updater.

The update repository is the orphan branch `updates` of
`TTvDaggerFN/XyldaraOS-Official`:

- `index.json`: release index, format 1
- `index.json.sig`: Ed25519 signature over the exact bytes of `index.json`
- `README.md`: short description

Default URL:
`https://raw.githubusercontent.com/TTvDaggerFN/XyldaraOS-Official/updates/index.json`

`index.json` fields (strict; the updater rejects unknown fields):

```json
{
  "format": 1,
  "name": "xyldara-os",
  "channel": "stable",
  "updated_at": "2027-01-02T00:00:00Z",
  "releases": [
    {
      "version": "1.0.3",
      "tag": "v1.0.3",
      "iso": "xyldaraos-1.0.3-x86_64.iso",
      "url": "https://github.com/TTvDaggerFN/XyldaraOS-Official/releases/download/v1.0.3/xyldaraos-1.0.3-x86_64.iso",
      "sha256": "<64 lowercase hex>",
      "size": 1358579712,
      "released_at": "2027-01-02T00:00:00Z",
      "release_url": "https://github.com/TTvDaggerFN/XyldaraOS-Official/releases/tag/v1.0.3",
      "notes": "First line of the release notes"
    }
  ]
}
```

Releases are sorted newest version first. A release is listed only when it
is published (not a draft) and has a tag `v<version>` with uploaded assets
`xyldaraos-<version>-x86_64.iso` and `xyldaraos-<version>-x86_64.iso.sha256`.
The `.sha256` file must match the GitHub asset digest when GitHub reports one.

### Publishing

`.github/workflows/publish-updates.yml` runs on `release` events
(`published`, `edited`, `released`, `deleted`) and on manual dispatch. It runs
`linux/scripts/publish-update-index.py`, signs the index with the repository
secret `XYLDARA_UPDATER_SIGNING_KEY`, checks the signature against the
committed public key, and force-pushes `index.json`, `index.json.sig`, and
`README.md` to the `updates` branch.

To publish an update by hand:

```sh
GITHUB_TOKEN=... python3 linux/scripts/publish-update-index.py \
  --key build/updater-signing-key.pem --out build/updates-out
```

### Signing keys

- Public key (trusted by the OS):
  `linux/archiso/profile/airootfs/etc/xyldara/updater/trusted/xyldara-updates.pem`
  → `/etc/xyldara/updater/trusted/xyldara-updates.pem` in the image.
- Private key (Ed25519, not committed, in `.gitignore`):
  `build/updater-signing-key.pem` → GitHub Actions secret
  `XYLDARA_UPDATER_SIGNING_KEY`.

The updater trusts every `*.pem` file in `/etc/xyldara/updater/trusted`.
To rotate a key, add the new public key to that directory in a release and
sign the index with the new private key.

## Files

| Path | Purpose |
|---|---|
| `linux/updater/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-updater` |
| `linux/updater/src/main.cpp` | CLI, repository fetch/signature check, ISO verify, update steps, QML backend |
| `linux/updater/qml/main.qml` | window layout (1000x560): system facts, release card, Check and Install buttons, status footer |
| `linux/updater/qml/UpdaterButton.qml` | action button |
| `linux/updater/qml/XyldaraEmblem.qml` | XYLDARA emblem |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-updater.desktop` | desktop entry `Xyldara Updater` |
| `linux/archiso/profile/airootfs/etc/xyldara/updater/trusted/xyldara-updates.pem` | trusted update signing public key |
| `linux/scripts/publish-update-index.py` | build and sign `index.json` from GitHub releases (stdlib only) |
| `.github/workflows/publish-updates.yml` | publish `updates` branch on release changes |
| `linux/scripts/build-iso.sh` | builds `xyldara-updater`, installs QML + desktop entry, adds the `yee-updater` alias and verification entries |
| `linux/archiso/profile/packages.x86_64` | adds `squashfs-tools` (`unsquashfs`) |

## Limits

- UEFI + systemd-boot only, like the installer. The ESP must be mounted at
  `/efi` or mountable as `/efi` (from `/etc/fstab`).
- Needs root and about 3x the ISO size free in `/var/tmp` (about 4 GiB for a
  1.3 GiB ISO).
- The window runs `check` and `install` synchronously (the window waits while
  the work runs).
- No delta updates, no rollback slot, no automatic background check, no
  signature check of the ISO file itself (the signed index carries the ISO
  size and SHA-256).
- The `updates` branch is force-pushed on each publish.
- No QEMU or real-hardware test of an installed-system update has been run
  yet; only CLI checks and the build are verified.
