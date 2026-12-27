# YeeYeeOS

**Codename: Down South** · **Version 0.1.0 Developer Preview** · **Architecture: x86-64 UEFI**

YeeYeeOS is an original, proprietary operating system project. It is not a Linux
distribution, a Windows theme, a web simulator, or a modified existing system.
This repository contains the first real bootable foundation: an original UEFI
bootloader, an original x86-64 kernel, a framebuffer console, memory and
interrupt subsystems, and a YEF executable container tool.

The project is at the start of its roadmap. It does **not** yet contain YeeYee
Desktop, YeeYeeFS, YeeYee Defender, YeeYee Bridge, YeeYee Store, an installer, or
networking. See [PROJECT_STATUS.md](PROJECT_STATUS.md) for the exact, tested state.

![YeeYeeOS kernel console](documentation/screenshots/kernel-console.png)

## What works in 0.1.0

These items are implemented and were tested in QEMU with OVMF (see evidence below):

- **Original UEFI bootloader** (`boot/uefi/boot.c`): a minimal, self-contained
  PE32+ UEFI application. It initialises GOP graphics, draws the YeeYeeOS boot
  screen, reads `boot.cfg`, validates and loads the ELF64 kernel at `0x100000`,
  captures the UEFI memory map and ACPI RSDP, exits boot services, and passes a
  versioned `BootInfo` structure using the System V AMD64 calling convention.
- **Original kernel** (`kernel/`): C17 + x86-64 assembly, linked at `0x100000`.
  It copies the boot handoff, builds its own 4-level page tables, and runs
  independently of the firmware page tables.
- **Memory management**: UEFI-map-backed physical page bitmap allocator for the
  low 4 GiB, reserved kernel/framebuffer/low-memory ranges, and a 128 KiB
  first-fit kernel heap with coalescing. Both have boot-time self-tests.
- **CPU and interrupts**: new GDT, 256-entry IDT, 48 exception/IRQ stubs, 8259
  PIC remap, 8253/8254 PIT at 100 Hz, and exception reporting through COM1 and a
  panic screen. The QA `panic` shell command executes `UD2` to test exception #6.
- **PS/2 keyboard**: IRQ1 scancode set 1, US layout, shift and caps lock.
- **Framebuffer kernel console**: matte black, charcoal, electric green, and
  metallic gold palette; live system status panel, mirrored kernel log, command
  prompt, and clock.
- **Diagnostic shell**: `help`, `about`, `status`, `mem`, `heap`, `cpu`, `fb`,
  `ticks`, `clear`, `echo`, `reboot`, `halt`, and the QA command `panic`.
- **YEF host tool** (`yef/tools/yef.c`): creates, inspects, verifies, and
  extracts YeeYee Executable Format containers (`.yee`). The format, digest
  rules, and signature record layout are in
  [yef/specification/YEF-1.0-draft.md](yef/specification/YEF-1.0-draft.md).
  Integrity uses SHA-256. Signatures are specified but **not yet verified**;
  signed images are refused by `yef verify` with `SIGNED_UNAVAILABLE`.
- **Build and QA**: reproducible source build with Make, a FAT12 El Torito boot
  image inside an ISO, and automated tests for boot, shell input, panic, and YEF.

## Not built yet

Do not expect these in 0.1.0:

- YeeYee Desktop, compositor, window manager, and `.yee` application loading
- YeeYeeFS, block devices, SATA/NVMe/USB storage, partitions, installer, recovery
- User mode, processes, threads, scheduler, system calls, IPC
- PCI, ACPI AML, APIC, SMP, mouse, USB, Ethernet, TCP/IP, Wi-Fi, audio, GPU acceleration
- YeeYee Defender, YeeYee Bridge, YeeYee Store, update system, Secure Boot
- Physical PC hardware validation. Only QEMU + OVMF is verified.

The kernel console is **not** YeeYee Desktop. It is a phase-1 diagnostic interface.

## Screenshots from the automated test

| UEFI boot screen | Kernel console |
| --- | --- |
| ![UEFI boot screen](documentation/screenshots/boot-splash.png) | ![Kernel console](documentation/screenshots/kernel-console.png) |

| Interactive shell | Kernel panic path |
| --- | --- |
| ![Interactive shell](documentation/screenshots/kernel-shell.png) | ![Kernel panic](documentation/screenshots/kernel-panic.png) |

All four images are real QEMU screendumps from `tests/boot_test.py`.

## Build, run, and test

On Ubuntu 24.04 or a similar Debian-based host:

```bash
sudo apt-get update
sudo apt-get install -y build-essential gcc-mingw-w64-x86-64 dosfstools mtools \
    xorriso qemu-system-x86 ovmf python3
make check-tools
make image
make test-all
make run        # interactive QEMU window with serial output in the terminal
```

Outputs:

- `build/YeeYeeOS-0.1.0-devpreview-x86_64.iso` — UEFI bootable ISO
- `build/efiboot.img` — FAT12 El Torito boot image (bootloader + kernel + config)
- `build/kernel.elf` — kernel ELF64 image
- `build/BOOTX64.EFI` — UEFI bootloader
- `build/yef` — host YEF packager/validator tool
- `build/test-artifacts/` — serial log, QEMU log, screenshots, JSON results

See [documentation/BUILD.md](documentation/BUILD.md) for details and tool versions.

## Repository map

```text
boot/uefi/          Original UEFI bootloader and its minimal UEFI ABI header
boot/boot.cfg       Bootloader configuration
shared/             BootInfo contract, shared drawing helpers, mini formatter, font
kernel/arch/x86_64/ Entry assembly, GDT, CPUID, interrupt stubs
kernel/core/        Kernel main, log ring, panic, string runtime, UI, shell
kernel/memory/      VMM bootstrap, physical page allocator, kernel heap
kernel/interrupts/  IDT and PIC dispatch
kernel/drivers/     Serial, framebuffer, PIT, PS/2 keyboard
yef/specification/  YEF 1.0-draft binary format specification
yef/tools/          YEF create / inspect / verify / extract host tool
tests/              Automated QEMU+OVMF boot test and YEF format tests
scripts/            QEMU launcher and toolchain check
documentation/      Architecture, build, security, licensing, hardware database
PROJECT_STATUS.md   Evidence-based status, limitations, and next milestone
```

## Documentation

- [Architecture](documentation/ARCHITECTURE.md)
- [Build guide](documentation/BUILD.md)
- [Project status](PROJECT_STATUS.md)
- [YEF 1.0-draft specification](yef/specification/YEF-1.0-draft.md)
- [Security model and gaps](documentation/SECURITY.md)
- [Hardware compatibility database](documentation/HARDWARE_COMPATIBILITY.md)
- [Roadmap](documentation/ROADMAP.md)
- [Licensing](documentation/LICENSING.md) and [third-party inventory](THIRD_PARTY.md)

## License and ownership

Original YeeYeeOS code and documentation are proprietary. See [LICENSE](LICENSE)
and [documentation/LICENSING.md](documentation/LICENSING.md). The bundled 8x8
bitmap font is public domain and is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
YeeYeeOS does not include Linux, Windows NT, or XNU kernel code.

**YEEYEEOS — BUILT DIFFERENT. BUILT INDEPENDENT. BUILT TO LAST.**
