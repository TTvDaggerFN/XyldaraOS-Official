# XYLDARA OS QEMU hardware profile matrix

Status date: 2027-01-01. Scope: the XYLDARA OS 0.7.0 development ISO.

`tests/test-hw-matrix.py` boots the live ISO under several QEMU hardware
profiles. Each profile is a fresh VM with fresh OVMF variables and changes
one or more emulated hardware items: memory size, CPU count, machine chipset,
CD-ROM bus, display adapter, network card, and CPU acceleration (KVM or TCG).
The test does not replace real-hardware testing; see
[HARDWARE_TEST_KIT.md](HARDWARE_TEST_KIT.md) for the Lenovo B50 run and
[HARDWARE_COMPATIBILITY.md](HARDWARE_COMPATIBILITY.md) for the full
compatibility record.

## Profiles

| Profile | Changed hardware | DMI product | Visible facts (`xyldara-hwd --json`) | Result |
| --- | --- | --- | --- | --- |
| `q35-1536-2cpu` | Baseline: q35, 1536 MiB, 2 vCPU, KVM, virtio VGA, virtio-net, default (SATA/AHCI) CD-ROM | Standard PC (Q35 + ICH9, 2009) | 2 cores, 1447 MiB, `virtio-pci`, `/dev/sr0`, `enp0s2` (`virtio_net`) | PASS |
| `q35-1024-2cpu` | 1024 MiB memory | Standard PC (Q35 + ICH9, 2009) | 2 cores, 945 MiB, `virtio-pci`, `/dev/sr0`, `enp0s2` (`virtio_net`) | PASS |
| `q35-2048-2cpu` | 2048 MiB memory | Standard PC (Q35 + ICH9, 2009) | 2 cores, 1951 MiB, `virtio-pci`, `/dev/sr0`, `enp0s2` (`virtio_net`) | PASS |
| `q35-1536-1cpu` | 1 vCPU | Standard PC (Q35 + ICH9, 2009) | 1 core, 1448 MiB, `virtio-pci`, `/dev/sr0`, `enp0s2` (`virtio_net`) | PASS |
| `pc-1536-2cpu` | i440FX (`-machine pc`), IDE CD-ROM | Standard PC (i440FX + PIIX, 1996) | 2 cores, 1447 MiB, `virtio-pci`, `/dev/fd0` + `/dev/sr0`, `ens3` (`virtio_net`) | PASS |
| `q35-scsi-1536-2cpu` | virtio-scsi CD-ROM instead of SATA/AHCI | Standard PC (Q35 + ICH9, 2009) | 2 cores, 1447 MiB, `virtio-pci`, `/dev/sr0`, `enp0s2` (`virtio_net`) | PASS |
| `q35-stdvga-e1000-1536-2cpu` | std VGA instead of virtio-gpu; Intel `e1000` NIC instead of virtio-net | Standard PC (Q35 + ICH9, 2009) | 2 cores, 1448 MiB, `bochs-drm`, `/dev/sr0`, `enp0s2` (`e1000`) | PASS |
| `q35-tcg-1536-2cpu` | TCG software emulation, no KVM, `qemu64` CPU model | Standard PC (Q35 + ICH9, 2009) | 2 cores, 1448 MiB, `virtio-pci`, `/dev/sr0`, `enp0s2` (`virtio_net`) | PASS |

All profiles use OVMF 2024.02 UEFI firmware (`OVMF_CODE_4M.fd` + a fresh copy
of `OVMF_VARS_4M.fd`), an Intel HDA audio device with `-audiodev none`, a
virtio keyboard and tablet, 1280x800 display output, and QEMU user-mode
networking (DHCP).

## Checks per profile

Each profile runs 21 checks:

- **Boot**: kernel boot marker
  `XYLDARA_LINUX_BOOT_OK version=0.7.0 arch=x86_64 init=systemd base=archlinux`,
  serial root shell, kernel command line with `archisobasedir=xyldara`.
- **Hardware facts** from `xyldara-hwd --json`: JSON parses; DMI product
  matches the chipset (`Q35` or `i440FX`); CPU cores match `-smp`; memory
  total is in the expected range for `-m`; GPU driver is `virtio-pci` or
  `bochs-drm`; the CD-ROM is visible as `/dev/sr0`; a network interface
  exists and uses the expected driver (`virtio_net` or `e1000`); an HDA
  audio card exists (`HDA-Intel`); both `intel` and `amd` microcode files
  are present; `linux-firmware` is present.
- **System services**: `xyldara-hwd.service` is active; `systemctl --failed`
  lists 0 units.
- **Network**: NetworkManager reports the Ethernet device connected and an
  IPv4 address is assigned by DHCP.
- **Login screen on tty1**: journal marker
  `XYLDARA_LOGIN_READY version=0.7.0`, `xyldara-lockscreen` and `labwc`
  processes running, and a QMP screendump of the login screen (1280x800,
  lit 55.9%, accent and bright pixel thresholds, PNG larger than 8 KB).
- **Power off**: `systemctl poweroff` exits QEMU with code 0 and the serial
  log ends with `reboot: Power down`.

## Recorded result (2027-01-01)

**8/8 QEMU hardware profiles passed in 526.79 s** with QEMU 8.2.2
(`qemu-system-x86_64`, Debian 1:8.2.2+ds-0ubuntu1.20), KVM on `/dev/kvm`,
and OVMF 2024.02.

| Profile | Boot marker (s) | Login screen (s) | Power off (s) | Result |
| --- | --- | --- | --- | --- |
| `q35-1536-2cpu` | 22.9 | 38.7 | 1.8 | PASS |
| `q35-1024-2cpu` | 29.3 | 42.7 | 2.4 | PASS |
| `q35-2048-2cpu` | 27.5 | 41.2 | 1.8 | PASS |
| `q35-1536-1cpu` | 25.0 | 38.7 | 1.8 | PASS |
| `pc-1536-2cpu` | 28.2 | 41.6 | 2.0 | PASS |
| `q35-scsi-1536-2cpu` | 21.0 | 34.8 | 2.2 | PASS |
| `q35-stdvga-e1000-1536-2cpu` | 25.0 | 38.4 | 1.8 | PASS |
| `q35-tcg-1536-2cpu` | 138.0 | 203.5 | 13.4 | PASS |

In every profile the live system had 0 failed systemd units, a DHCP lease on
the emulated Ethernet device, `HDA-Intel` audio, `intel` and `amd` microcode,
and the login screen drew at 1280x800 with 55.9% lit pixels.

- ISO: `xyldaraos-0.7.0-dev-x86_64.iso`, 1,357,256,704 bytes, SHA-256
  `0c6454443a838a79df0726cee5474e472c5c4106779fc5da928dcf3ea8ba7c7c`.
- Evidence: `docs/test-evidence/hardware-qemu-matrix-0.7.0.json` (per-profile
  configuration, checks, facts, timings, and login screen statistics).
- Serial logs per profile are in `build/hw-matrix-artifacts/serial-<profile>.log`
  (build output, not in the repository).

Screenshots from that run:

- `docs/screenshots/xyldara-hw-matrix-q35-stdvga-e1000-0.7.0.png`: login
  screen with the std VGA / `bochs-drm` driver and the Intel `e1000` NIC
  profile.
- `docs/screenshots/xyldara-hw-matrix-pc-i440fx-0.7.0.png`: login screen on
  the i440FX (`pc`) chipset with IDE CD-ROM and `ens3`.
- `docs/screenshots/xyldara-hw-matrix-q35-1024-0.7.0.png`: login screen with
  1024 MiB memory (945 MiB visible).

![QEMU std VGA / e1000 login screen](screenshots/xyldara-hw-matrix-q35-stdvga-e1000-0.7.0.png)

![QEMU i440FX login screen](screenshots/xyldara-hw-matrix-pc-i440fx-0.7.0.png)

![QEMU 1024 MiB login screen](screenshots/xyldara-hw-matrix-q35-1024-0.7.0.png)

## How to run

```sh
source ~/toolchain/env.sh
python3 tests/test-hw-matrix.py --iso build/iso-out/xyldaraos-0.7.0-dev-x86_64.iso
```

Options: `--profiles a,b` runs only the named profiles, `--list` prints the
profile names, `--artifacts DIR` sets the output directory (default
`build/hw-matrix-artifacts`). Exit codes: 0 all profiles passed, 1 a profile
failed, 2 usage or setup error. The full matrix takes about 9 minutes with
KVM; the TCG profile alone takes about 5 minutes.

To see the limits of the profiles, read `PROFILES` at the top of
`tests/test-hw-matrix.py`.

## Limits

- **Emulated hardware only.** Real hardware (Lenovo B50 notebook and other
  physical machines) is **not tested**. The matrix shows that the live ISO
  boots on the listed QEMU models; it does not show real laptop support.
- **Scope per profile.** Each profile checks boot, the hardware report, the
  login screen on tty1, and a clean power-off. Full desktop interaction
  (sign-in, windows, audio, files, network controls) is tested only on the
  baseline q35 / 1536 MiB / 2 vCPU profile by `tests/test-iso-boot.py`.
- **No legacy BIOS.** The ISO is UEFI only; all profiles use OVMF. BIOS/CSM
  boot is not supported and not tested.
- **Models.** Only the listed QEMU 8.2.2 models are tested: q35 and i440FX
  chipsets, 1024-2048 MiB, 1-2 vCPUs, SATA/AHCI, IDE, and virtio-scsi
  CD-ROM, virtio-gpu and std VGA, virtio-net and e1000. Physical GPUs, real
  Wi-Fi adapters, real sound hardware, PCI passthrough, USB boot, disks, and
  installation are not tested. The host has 2 CPUs and about 3.5 GiB free
  memory, so larger VMs are not tested.
- **Memory.** 1024 MiB is the lowest memory size tested (login screen
  reached, 945 MiB visible). The full desktop test runs at 1536 MiB only.
- **TCG profile.** The TCG profile has no KVM acceleration and is slow
  (boot 138.0 s, login screen 203.5 s, power off 13.4 s). TCG timing is not
  a performance result.
- **One run.** The matrix ran once on 2027-01-01 with QEMU 8.2.2 and OVMF
  2024.02; no other QEMU or OVMF versions are tested.
