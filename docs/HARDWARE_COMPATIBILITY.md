# YeeYeeOS Linux hardware compatibility

Status date: 2026-12-28. Only tested configurations are listed as verified.

## Verified with the YeeYeeOS Linux 0.5.0 development ISO

| Item | Value | Status | Evidence |
| --- | --- | --- | --- |
| Machine | QEMU `q35`, `-m 1024`, `-smp 1`, KVM when available | Verified | `tests/test-iso-boot.py` results |
| Firmware | OVMF 2024.02 (`OVMF_CODE_4M.fd` + fresh `OVMF_VARS_4M.fd`), UEFI | Verified | Boot marker, serial log, screendump |
| Boot media | El Torito UEFI CD-ROM (ISO with attached FAT EFI system partition, systemd-boot) | Verified | ISO boot test |
| CPU | x86_64 virtual CPU (host passthrough under KVM) | Verified | `uname -sm`, kernel log |

## Target hardware (not yet verified with the Linux ISO)

- Desktop PCs and laptops with UEFI.
- Intel and AMD x86_64 processors.
- Intel, AMD, and (where supported) NVIDIA graphics.
- Wi-Fi, Bluetooth, USB peripherals, audio devices, multiple displays.

These rely on Linux kernel drivers. The current live image omits
`linux-firmware` and desktop/NetworkManager/user-space driver helpers, so
physical laptops (including the Lenovo B50 notebook that booted the earlier
custom-kernel preview) are **not** verified with this ISO.

## Previous kernel compatibility note

The old custom-kernel 0.3.0 preview had one user report that it booted on a
Lenovo B50 notebook (kept on the `main` branch documentation). That report
does not apply to the Linux-based ISO and is not carried over as a Linux
verification.

## Planned compatibility work

- Hardware detection service and compatibility database (0.7.0).
- Driver recommendations in YeeYee Setup with explicit user approval only.
- Physical-machine test reports with serial logs and photos before any
  hardware row is marked verified.
