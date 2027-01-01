# Xyldara Installer 0.1 (preview)

Xyldara Installer is the **Graphical installer** roadmap item of 0.9.0. It is a
0.1 preview: it installs the running XYLDARA OS live system to a blank whole
disk, from a Qt Quick window or from the command line. It erases the selected
disk.

The installer is local only. It writes nothing to the network, uses no remote
repository, and installs only the files that are in the running live image.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/installer/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-installer` |
| `linux/installer/src/main.cpp` | CLI, disk list and safety checks, account validation, 13 install steps, report JSON, Qt Quick backend |
| `linux/installer/qml/main.qml` | 1000×560 window: live system facts, install plan, target disk list, progress, account confirmation overlay (user name, password, confirm password) |
| `linux/installer/qml/InstallerButton.qml` | action button used by the window |
| `linux/installer/qml/XyldaraEmblem.qml` | brand emblem in the header |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-installer.desktop` | desktop entry `Xyldara Installer` |

## What an install writes

The installer writes **only** to the selected whole disk (`--disk DEV`). It
needs a whole disk of at least 8 GiB that is not mounted, not the live boot
medium, not read-only, and not a loop, RAM, zram, optical, floppy, network,
device-mapper, or software-RAID device or a partition. A mounted disk, the
live boot medium (`/dev/sr0` in QEMU), a partition node, a read-only disk, and
a disk smaller than 8 GiB are refused with exit code 3 before any write.

| # | Step | Action |
| --- | --- | --- |
| 1 | `validate` | root check, disk path and eligibility check, live rootfs check (`/run/archiso/airootfs`), kernel version |
| 2 | `wipe` | `wipefs -a <disk>` |
| 3 | `partition` | `sfdisk`: GPT, partition 1 from sector 2048, 512 MiB EFI System, partition 2 the rest as Linux root; waits for the partition devices and runs `udevadm settle` |
| 4 | `mkfs_esp` | `mkfs.fat -F 32 -n XYLDARA_ESP <disk>1` |
| 5 | `mkfs_root` | `mkfs.ext4 -F -q -L xyldara-root <disk>2`; reads both partition UUIDs with `blkid` |
| 6 | `mount` | mounts the ext4 root at `/run/xyldara-installer/target`, then the ESP at `.../target/efi` |
| 7 | `copy_rootfs` | `cp -a /run/archiso/airootfs/. <target>/`; recreates the `/etc/os-release -> ../usr/lib/os-release` symlink when the read-only base does not have it |
| 8 | `configure` | writes `/etc/hostname` (`xyldara`) and `/etc/motd` (installed system text), removes `/etc/mkinitcpio.conf.d/archiso.conf` and `/etc/machine-id`, writes `/etc/fstab` with the root and ESP UUIDs |
| 9 | `user` | `arch-chroot <target>`: removes the preview account `xyldara` and `/home/xyldara`; `useradd -m -s /bin/bash -G wheel,seat,audio,video,input,render <name>`; `chmod 700 /home/<name>`; `passwd -l root`; writes `/etc/sudoers.d/10-xyldara-wheel` (`%wheel ALL=(ALL:ALL) ALL`, mode 0440) and ensures `@includedir /etc/sudoers.d`; sets the password with `chpasswd` on stdin (the password is not in the shell script, report, or manifest); checks the new hash and the locked root entry in `/etc/shadow` |
| 10 | `initramfs` | `arch-chroot <target> /bin/bash -c 'systemd-machine-id-setup && mkinitcpio -k <kver> -S autodetect -g /boot/initramfs-linux.img'` |
| 11 | `bootloader` | writes systemd-boot (`/EFI/BOOT/BOOTX64.EFI`, `/EFI/systemd/systemd-bootx64.efi`), the kernel (`/xyldara/vmlinuz-linux`), the initramfs (`/xyldara/initramfs-linux.img`), `/loader/loader.conf` (`default xyldara.conf`, `timeout 2`), and `/loader/entries/xyldara.conf` |
| 12 | `manifest` | writes `/etc/xyldara/install.json` |
| 13 | `unmount` | `sync`, unmounts the ESP and the root, removes the work directory |

The account rules (checked in `validate` and before the CLI runs any step):

- user name: 1-32 characters, lowercase letters, digits, `_` or `-`, starts
  with a letter; not `root` and not an existing live account name (the live
  preview account name `xyldara` is allowed because the installer removes and
  recreates it with the chosen password);
- password: 8-128 printable ASCII characters, no space and no `:` (it is
  passed to `chpasswd` as `name:password`), not equal to the user name, and
  not the live preview passwords `xyldara` or `xyldarauser`;
- the window also requires the confirm password field to match.

The installed system:

- uses the ext4 root by UUID: `root=UUID=<root> rw console=tty0
  console=ttyS0,115200 quiet loglevel=3` (no `archisobasedir`, no
  `xyldara.recovery=1`);
- hostname `xyldara`, new `/etc/machine-id`, `/efi` mounted from the ESP by
  UUID with `umask=0077`;
- boots through systemd-boot from the ESP; the loader entry title is
  `XYLDARA OS 0.7.0 (installed)`;
- has one real login account with the chosen user name and password (uid
  1000, home `/home/<name>` mode 0700, groups `wheel`, `seat`, `audio`,
  `video`, `input`, `render`, `sudo` through `wheel`), the live preview
  account `xyldara` and `/home/xyldara` removed, and the root password locked
  (`passwd -l root`). It keeps the live image's other services;
- shows its own login screen hint, `Installed system · sign in with your
  account`, instead of the live-image hint `Developer preview live image ·
  root: xyldara · xyldara: xyldarauser`. The hint is chosen from the manifest
  `/etc/xyldara/install.json`: `XYLDARA_LOGIN_READY` logs `image=installed` on
  the installed system and `image=live` on the live ISO. Because root is
  locked, the login screen's session picker lists only the created user
  (`accounts=<name>`).

### Partition UUID formats

The installer reads the partition UUIDs after formatting. The ext4 root UUID
is a 36-character UUID. The FAT32 ESP volume ID is `XXXX-XXXX` (for example
`CF23-09B6`). Both formats are accepted and written to `/etc/fstab` and the
loader entry.

## Command line

```
xyldara-installer version
xyldara-installer help
xyldara-installer info [--json]                 live system facts and disks (read-only)
xyldara-installer disks [--json]                disk list with eligibility (read-only)
xyldara-installer plan [--disk DEV] [--json]    install plan (read-only)
xyldara-installer install --disk DEV --confirm-erase DEV --user NAME --password PASS [--json]
xyldara-installer                               (no arguments: open the window)
```

Exit codes: 0 ok, 2 usage error (unknown command, missing option value,
`--confirm-erase` not equal to `--disk`, missing `--disk`, `--confirm-erase`,
`--user`, or `--password`, invalid user name or password), 3 operation failed
(not root, unsafe or ineligible disk, a failed install step). `info`, `disks`,
and `plan` are read-only. `plan` without `--disk` selects the only eligible
disk. `--user`, `--password`, and `--confirm-erase` are refused with `plan`.

Markers (one line each):

```
XYLDARA_INSTALLER_INFO version=0.1.0 hostname=... kernel=... kernel_version=... rootfs=/run/archiso/airootfs rootfs_ready=1 boot_medium=/dev/sr0 root=1 uefi=1 disks=N eligible=N min_gib=8
XYLDARA_INSTALLER_DISK name=vda path=/dev/vda size_bytes=... size_gib=8.0 model="..." removable=0 read_only=0 eligible=1 reason="ready" target=1
XYLDARA_INSTALLER_DISKS total=N eligible=N target=/dev/vda
XYLDARA_INSTALLER_PLAN ok=1 disk=/dev/vda size_bytes=... size_gib=8.0 esp_partition=/dev/vda1 esp_mib=512 esp_fs=vfat root_partition=/dev/vda2 root_gib=7.5 root_fs=ext4 bootloader=systemd-boot rootfs=/run/archiso/airootfs kernel=... hostname=xyldara destructive=1
XYLDARA_INSTALLER_STEP name=<step> status=ok|failed duration_ms=<D> detail="..."
XYLDARA_INSTALLER_DONE ok=1 disk=/dev/vda root_uuid=<uuid> esp_uuid=<XXXX-XXXX> steps=13 user=<name> duration_s=<S>
XYLDARA_INSTALLER_DONE ok=0 disk=/dev/vda failed_step=<step> error="..."
```

The window prints on start:

```
XYLDARA_INSTALLER_READY version=0.1.0 disks=<N> eligible=<N> target=<path|none> esp_mib=512
```

When **Erase and install** runs it prints:

```
XYLDARA_INSTALLER_START disk=/dev/vda user=<name>
XYLDARA_INSTALLER_RUN ok=1 disk=/dev/vda steps=13/13 duration_s=<S> root_uuid=<uuid> esp_uuid=<XXXX-XXXX> user=<name>
XYLDARA_INSTALLER_ERROR <message>          (only on failure)
```

### Report JSON

Every install run (CLI or window) writes `/run/xyldara/installer-report.json`.
The object has `ok`, `tool` (`name: "Xyldara Installer"`, `version: "0.1.0"`,
`preview: true`, `erases_target: true`, `local_only: true`), `mode` (`cli` or
`window`), `disk`, `size_bytes`, `esp_partition`, `root_partition`,
`esp_uuid`, `root_uuid`, `kernel`, `hostname`, `bootloader`, `steps_ok`,
`steps_total`, `steps` (name, ok, detail, duration_ms), `duration_ms`,
`user`, `preview_credentials: false`, and `manifest` (the
`/etc/xyldara/install.json` object). A failed run also has `failed_step` and
`error`. No password is written to the report or the manifest. `install
--json` and `info/disks/plan --json` print JSON on stdout.

`/etc/xyldara/install.json` records `installer`, `installer_version`,
`installed_at` (UTC ISO time), `disk`, `size_bytes`, `esp_partition`,
`root_partition`, `esp_uuid`, `root_uuid`, `partition_table` (`gpt`),
`root_filesystem` (`ext4`), `esp_filesystem` (`vfat`), `bootloader`
(`systemd-boot`), `kernel`, `hostname`, `live_rootfs`, `user`, `user_uid`
(1000), `user_admin_group` (`wheel`), `root_locked: true`, and
`preview_credentials: false`.

## Window

The Qt Quick window is 1000×560 (screen content origin (140, 108) on the
1280×800 desktop):

- header: `Xyldara Installer`, `0.1.0 Preview` badge, `Erases the selected
  disk` notice;
- left panel: `THIS LIVE SYSTEM` facts (host, kernel, rootfs, boot media,
  disks, eligible, user, minimum disk) and `INSTALL PLAN` (target, size, ESP
  512 MiB FAT32, root ext4, systemd-boot, hostname `xyldara`);
- right panel: `TARGET DISK` list (up to 3 disks; eligible disks show a green
  `READY` badge and the first eligible disk is selected; other disks show
  `SKIP` and the reason) and `INSTALL PROGRESS` with the 13 steps in two
  columns;
- **Install XYLDARA OS** opens the account confirmation overlay: `USER NAME`,
  `PASSWORD`, and `CONFIRM PASSWORD` fields plus the plan warning; `Cancel`
  returns to the plan without any disk write; `Erase and install` validates
  the account, runs the install, and updates every step to `OK` (or `FAIL`)
  and the footer to a green or red status (a rejected account shows the red
  footer message and writes nothing);
- after a successful install the button reads **Install again**, and Alt+F4
  closes the window back to the desktop.

The window runs the install synchronously in the GUI thread; the overlay
blocks clicks while it is open.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/installer` with
  `build_component`, installs `/usr/local/bin/xyldara-installer`, adds the
  `yee-installer` compatibility alias, installs the QML files under
  `/usr/share/xyldara/installer/`, and verifies the binary, alias, desktop
  entry, and QML files.
- `getty.target.wants/getty@tty1.service` is now part of the live rootfs
  overlay, so the installed system starts the login manager on tty1 (the live
  ISO previously got this link from systemd's first-boot presets, which do
  not run when `/etc/machine-id` is already set).
- The Defender signed integrity baseline is unchanged at 29 files; the
  installer binary and QML files are not in it (open item).

## Tests

`tests/test-iso-boot.py` adds an 8 GiB sparse target disk to the main QEMU VM
and three checks (97 checks in total):

1. **Installer CLI check** (`names[94]`, read-only and refusals): `info
   --json`, `disks --json`, `plan --disk /dev/vda --json`, text output,
   `version`, `help`, plan for `/dev/sr0` and `/dev/vda1` (exit 3), `plan
   --confirm-erase` and `plan --user`, confirmation mismatch, missing
   disk/value, missing `--user` or `--password`, reserved user names `root`
   and `daemon`, an invalid user name, a short password, the preview password
   `xyldarauser`, a password with `:`, and an unknown command (exit 2),
   non-root install with valid credentials (exit 3), and the disk still has no
   partitions.
2. **Installer window check** (`names[95]`): opens the window on the root
   desktop, checks the frame (1000×560), the ready marker, the green status
   and the screenshot; clicks **Install XYLDARA OS** and checks the account
   confirmation dialog (no `START` marker yet); clicks **Cancel** and checks
   the plan returns; clicks **Install XYLDARA OS**, types user name `alice`
   and password `alicepass9` in both password fields (account screenshot),
   then **Erase and install** and checks the `RUN ok=1 ... steps=13/13 user=alice`
   marker, the report JSON, the on-disk result (ext4 root mounted read-only,
   vfat ESP, hostname `xyldara`, user `alice` with password hash and six
   groups, home 1000/700, root locked, preview account and home gone, wheel
   sudoers, fstab UUID lines, archiso hook config removed, new machine-id,
   initramfs, systemd-boot files, loader entry, manifest with `user` and
   `preview_credentials: false`), the step/footer screenshot change, then
   Alt+F4 and the desktop return.
3. **Installed boot check** (`names[96]`): boots the target disk alone with
   fresh OVMF variables (no ISO), waits for the installed system (`root=UUID`
   cmdline, ext4 root `/dev/vda2`, vfat `/efi`, hostname `xyldara`, new
   machine-id, no `/run/archiso`), checks `/etc/xyldara/install.json`, the
   services (`getty@tty1`, `xyldara-hwd`, `NetworkManager`,
   `systemd-resolved`, `seatd`, the security audit timer, no failed units,
   the login manager ready), checks the account (alice password set, uid
   1000, six groups, home 1000/700, root locked, preview account and home
   gone, wheel sudoers, `sudo` accepts the new password and rejects the
   preview password `xyldarauser`), checks that the login screen hint is the
   installed label and the picker lists only `alice` (`XYLDARA_LOGIN_READY ...
   accounts=alice image=installed`), takes a tty1 screendump (login screen),
   and powers off cleanly.

Recorded result (2027-01-01, 97/97 checks passed in 1639.99 s, ISO SHA-256
`f818a6b8a60f6b1606a052f89505b239deacfb5d983eb65e931ebfd7d7dd9c80`):

- **Installer CLI** (`names[94]`): `info --json` reported `version=0.1.0`,
  live rootfs ready, root, UEFI, boot medium `/dev/sr0`, kernel
  `7.3.11-arch1-2`; `disks --json` listed `/dev/vda` 8.0 GiB eligible and
  ready (sr0 and loop excluded, target `/dev/vda`); `plan --disk /dev/vda
  --json` gave GPT, `/dev/vda1` 512 MiB vfat `XYLDARA_ESP`, `/dev/vda2` 7.5
  GiB ext4 `xyldara-root`, systemd-boot, hostname `xyldara`; refusals: plan
  for `/dev/sr0` and `/dev/vda1` exit 3, `plan --confirm-erase/--user`, the
  confirmation mismatch, missing value, missing disk, missing `--user` or
  `--password`, reserved user `root`/`daemon`, invalid user name,
  short/preview/colon password, and an unknown command exit 2, `help` exit
  0, non-root install with valid credentials exit 3, and `/dev/vda` still
  had no partitions.
- **Installer window** (`names[95]`): the window opened on the root desktop
  (frame (139, 82, 1140, 667), 1000×560 inner size, `READY` target
  `/dev/vda` 8.0 GiB, 13 steps pending, green status 1877 pixels, diff 26.5%
  vs the desktop); **Install XYLDARA OS** opened the account confirmation
  dialog with user name, password, and confirm password fields (red Erase
  and install button pixels 7251, diff 38.2%, no `START` marker); **Cancel**
  returned to the plan (diff 0.5%, no `START` marker); **Install XYLDARA
  OS** again, typed user `alice` and password `alicepass9` in both password
  fields (field pixels changed 2340), and **Erase and install** ran 13/13
  steps in 87.4 s (footer green 2144, step pixels changed 5035, footer
  pixels changed 4359; step `user` 1.3 s, `copy_rootfs` 39.9 s, `initramfs`
  43.9 s), root UUID `fafd2f17-32e0-4622-912a-d6752459cbc0`, ESP UUID
  `000C-72D1`, report `user='alice'`, `preview_credentials=False`; the
  report JSON and the on-disk check passed (ext4 root mounted read-only with
  hostname `xyldara`, `alice` in `/etc/passwd` with a password hash and the
  six groups wheel/seat/audio/video/input/render, home 1000/700, root locked
  in `/etc/shadow`, no `xyldara` account or `/home/xyldara`, wheel sudoers
  file, fstab UUID lines for root and ESP, archiso hook config removed, new
  machine-id, initramfs, systemd-boot, kernel, loader entry, manifest with
  `user`, `user_uid: 1000`, `user_admin_group: wheel`, `root_locked: true`,
  `preview_credentials: false`); Alt+F4 closed the window and returned to
  the desktop (diff 0.0%).
- **Installed boot** (`names[96]`): the target disk alone with fresh OVMF
  variables (no ISO) booted through systemd-boot; cmdline `initrd=\xyldara\
  initramfs-linux.img root=UUID=fafd2f17-32e0-4622-912a-d6752459cbc0 rw
  console=tty0 console=ttyS0,115200 quiet loglevel=3`; `/dev/vda2` ext4,
  `/efi` vfat, hostname `xyldara`, new 32-character machine-id, no
  `/run/archiso`; `/etc/xyldara/install.json` matched (user `alice`,
  `preview_credentials: false`, `root_locked: true`); account `alice` has a
  password hash, uid 1000, groups alice/audio/input/render/seat/video/wheel,
  home 1000/700, root locked, preview account `xyldara` and `/home/xyldara`
  gone, wheel sudoers file present, `sudo` accepts the new password and
  rejects the preview password `xyldarauser`; services `getty@tty1`,
  `xyldara-hwd`, `NetworkManager`, `systemd-resolved`, `seatd`, and
  `xyldara-security-audit.timer` active, 0 failed units, login manager
  ready=2, login processes=4; login screen hint label `installed`
  (`XYLDARA_LOGIN_READY ... accounts=alice image=installed`, not
  `image=live`; only `alice` in the picker); tty1 login screen screendump
  bright pixels 11760, diff 55.1% vs the live desktop; serial poweroff exit
  0 in 2.2 s.

Evidence and screenshots:

- `docs/test-evidence/linux-iso-boot-0.7.0.json` (all 97 checks) and
  `docs/test-evidence/linux-iso-boot-0.7.0-serial.log`.
- `docs/test-evidence/installer-0.7.0.json` (the installer report JSON from
  the window install: 13/13 steps, duration_ms 87413.2, user `alice`).
- `docs/screenshots/xyldara-installer-0.7.0.png`: the window on the root
  desktop with the `/dev/vda` `disk · 8.0 GiB` row (green `READY` badge,
  `selected target`), the install plan, 13 pending steps, and the green
  status line.
- `docs/screenshots/xyldara-installer-confirm-0.7.0.png`: the account
  confirmation overlay `Erase /dev/vda and install XYLDARA OS?` with the
  USER NAME, PASSWORD, and CONFIRM PASSWORD fields and the **Cancel** and
  **Erase and install** buttons.
- `docs/screenshots/xyldara-installer-account-0.7.0.png`: the same overlay
  with `alice` typed in the user name field and masked password dots in both
  password fields.
- `docs/screenshots/xyldara-installer-done-0.7.0.png`: after the install,
  all 13 steps `OK` (including `9. Create user account`), **Install again**,
  and the green footer `XYLDARA OS is installed on /dev/vda. Sign in as
  alice. Remove the live medium and boot from the disk.`
- `docs/screenshots/xyldara-installed-login-0.7.0.png`: the tty1 login screen
  of the installed system booted from the target disk, with only the `alice`
  account in the picker and the hint `Installed system · sign in with your
  account` (the live ISO keeps `Developer preview live image · root:
  xyldara · xyldara: xyldarauser`).

## Limits (0.1 preview)

- The installer erases the selected whole disk and writes only the live
  image's contents. There is no disk selection for free space, no
  partitioning UI, no encryption, no dual boot, no swap, no LUKS, and no
  custom hostname. It creates one real user account with the chosen name and
  password, removes the preview account `xyldara`, and locks the root
  password (`sudo` through `wheel`). There is no password change, second
  user, or account recovery UI; a forgotten password needs the root serial
  console or recovery work.
- The security audit reads `/etc/xyldara/install.json` and switches the
  account checks to the installed policy: `root_password` accepts the locked
  root recorded by the installer, `xyldara_groups` checks that the chosen
  user is in `wheel` and that no other regular user is in an admin group, and
  `home_permissions` checks the chosen user's home directory. The installed
  boot test runs `xyldara-security report --json` and confirms 14/14 checks
  pass for user `alice` (details `locked (user alice)`, `alice in wheel`,
  `mode 700, alice`).
- UEFI only (systemd-boot on a GPT ESP). Legacy BIOS boot is not supported.
  The boot entry uses the kernel command line above; the installed system
  has no graphical boot menu beyond the 2-second systemd-boot default entry.
- The window shows at most 3 disks and runs the install synchronously (the
  window does not respond while the install runs, about 55 s in QEMU).
- Only ext4 root and FAT32 ESP, a fixed 512 MiB ESP, and the live kernel are
  installed. There is no package download or update during install.
- The installer is not in the Defender signed integrity baseline (29 files)
  and has no Start launcher row; it starts from `/usr/local/bin/
  xyldara-installer`, the `yee-installer` alias, or the desktop entry.
- Tested only in QEMU/OVMF with an 8 GiB virtio target disk. Real disks, real
  firmware, USB install, and data migration from an older system are not
  tested. The installed system was booted once in QEMU and checked for
  services, login screen, and power-off; the full desktop interaction test
  runs on the live ISO only.
- The installed system does not run systemd's first-boot presets (it has a
  real machine-id). Only the units enabled in the live rootfs (and
  `getty@tty1`) start; other preset units stay disabled.
