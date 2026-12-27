# YeeYee Development — YeeYeeOS and YeeYee AI

This repository contains two proprietary products developed by YeeYeeDevelopment:

- **YeeYee AI 0.1.0** — the core AI engine and a working local AI connection in
  [`YeeYeeAI/`](YeeYeeAI/README.md): real llama.cpp inference with a pinned
  Qwen2.5-0.5B model, CLI, read-only tools with permissions, advisory planning,
  and an original local web interface. Verified with 77 unit tests, 7 live
  local tests, and `yyai doctor` 9/9. Cloud AI, persistent memory, voice, file
  and image intelligence, AutoPilot, and OS control are **not** in 0.1.0. See
  the [implementation checklist](YeeYeeAI/docs/IMPLEMENTATION_CHECKLIST.md),
  [test evidence](YeeYeeAI/docs/TEST_EVIDENCE.md), and
  [roadmap](YeeYeeAI/docs/ROADMAP.md).
- **YeeYeeOS 0.2.0 Developer Preview** — the original x86-64 UEFI operating
  system below. A post-0.2.0 hardware-discovery increment adds read-only PCI
  inventory and an `hw` shell command (31/31 QEMU checks).

---

## YeeYeeOS

**Codename: Down South** · **Version 0.2.0 Developer Preview** · **Architecture: x86-64 UEFI**

YeeYeeOS is an original, proprietary operating system project. It is not a Linux
distribution, a Windows theme, a web simulator, or a modified existing system.
The 0.2.0 Developer Preview adds ring-3 user mode, system calls, and a preemptive
round-robin scheduler on top of the 0.1.0 bootable UEFI kernel foundation.

The project is still early. It does **not** yet contain YeeYee Desktop, YeeYeeFS,
a YEF application loader, YeeYee Defender, YeeYee Bridge, YeeYee Store, an
installer, or networking. See [PROJECT_STATUS.md](PROJECT_STATUS.md) for the exact,
tested state and known limits.

![YeeYeeOS ring-3 scheduler demo](documentation/screenshots/kernel-processes.png)

## What works in 0.2.0

All items below are implemented and tested in QEMU with OVMF unless marked
otherwise:

- **Original UEFI bootloader** (`boot/uefi/boot.c`): a self-contained PE32+
  UEFI application. It initialises GOP graphics, draws the YeeYeeOS boot screen,
  reads `boot.cfg`, validates and loads the ELF64 kernel at `0x100000`, captures
  the UEFI memory map and ACPI RSDP, exits boot services, and passes a versioned
  `BootInfo` structure using the System V AMD64 calling convention.
- **Original kernel** (`kernel/`): C17 + x86-64 assembly, linked at `0x100000`.
  It copies the boot handoff, builds its own 4-level page tables, and runs
  independently of the firmware page tables.
- **Memory management**: UEFI-map-backed physical page bitmap allocator for the
  low 4 GiB, a 128 KiB kernel heap with self-tests, and per-process page tables.
  Each user process gets a private 2 MiB user region at 512 GiB: code is mapped
  read-only and executable (RX), the stack is mapped writable and
  non-executable (RW/NX) with an unmapped guard page below it, and the low 4 GiB
  kernel identity map is supervisor-only.
- **CPU, TSS, and interrupts**: new GDT with ring-3 selectors, a 64-bit TSS with
  the RSP0 kernel stack and IST1 double-fault stack, 256-entry IDT, 8259 PIC,
  100 Hz PIT, `SYSCALL`/`SYSRET` MSRs, EFER.NXE, CR0.WP, and a panic screen.
- **Ring-3 processes and scheduler**: a single-CPU preemptive round-robin
  scheduler with a 2-tick (20 ms) time slice. The PIT IRQ preempts running user
  code; the shell is kernel task 0 and blocks while user processes run. Up to
  seven user processes can exist at once. A user fault kills only the current
  process and logs the cause; sibling processes keep running. Exited and faulted
  processes are reaped with their address spaces, stacks, and kernel stacks
  returned to the physical allocator.
- **System calls**: `exit`, `write`, `yield`, `getpid`, and `ticks` through the
  x86-64 `syscall` instruction. Pointers are checked against the current
  process page tables before `write` copies from user memory. See
  [documentation/SYSCALLS.md](documentation/SYSCALLS.md).
- **Ring-3 demo command** (`user` in the shell): starts four user processes from
  an embedded 1.3 KiB native test program. Two processes exercise the syscalls
  and timer preemption; one writes to its RX code page; one jumps to its NX
  stack. The automated test checks that both faults stay isolated and that the
  two healthy processes exit with status 0.
- **Hardware-discovery increment** (`hw` command): read-only legacy PCI
  configuration-space inventory (ports `0xCF8`/`0xCFC`, up to 64 functions)
  plus CPU, RAM, framebuffer, and ACPI RSDP facts. Boot and `hw` emit
  `YEEYEEOS_HW_*` / `YEEYEEOS_PCI` serial markers. QEMU q35 reports 5 PCI devices.
  This is inventory only, not a driver framework.
- **YEF host tool** (`yef/tools/yef.c`, tool version 0.1.0): creates, inspects,
  verifies, and extracts YeeYee Executable Format containers (`.yee`). The
  format and digest rules are in
  [yef/specification/YEF-1.0-draft.md](yef/specification/YEF-1.0-draft.md).
  Signatures are specified but **not yet verified**; signed images are refused
  by `yef verify`. There is no in-OS YEF loader yet.
- **Build and QA**: reproducible source build with Make, a FAT12 El Torito boot
  image inside an ISO, 31 automated QEMU/OVMF checks, and 17 host YEF checks.

## Not built yet

Do not expect these in 0.2.0:

- YeeYee Desktop, compositor, window manager, and `.yee` application loading
- YeeYeeFS, block devices, SATA/NVMe/USB storage, partitions, installer, recovery
- Priority scheduling, blocking/wait primitives, general kernel threads, IPC
- `fork`/`exec`, ELF or YEF user program loading, dynamic linking, user heap
- Floating-point/SSE context switching (the demo is compiled without SSE/MMX)
- SMEP/SMAP, KASLR, stack canaries, demand paging, ASLR, swap
- PCI/PCIe drivers, BAR/MMIO assignment, MSI/MSI-X, ACPI AML, APIC, SMP, mouse,
  USB, Ethernet, TCP/IP, Wi-Fi, audio, GPU acceleration
- YeeYee Defender, YeeYee Bridge, YeeYee Store, update system, Secure Boot
- Physical PC hardware validation. Only QEMU + OVMF is verified.

The kernel console is **not** YeeYee Desktop. It is a diagnostic interface.

## Screenshots from the automated test

| UEFI boot screen | Kernel console |
| --- | --- |
| ![UEFI boot screen](documentation/screenshots/boot-splash.png) | ![Kernel console](documentation/screenshots/kernel-console.png) |

| Interactive shell | Ring-3 scheduler demo |
| --- | --- |
| ![Interactive shell](documentation/screenshots/kernel-shell.png) | ![Ring-3 scheduler demo](documentation/screenshots/kernel-processes.png) |

Kernel panic path:

![Kernel panic](documentation/screenshots/kernel-panic.png)

All five images are real QEMU screendumps from `tests/boot_test.py`.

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

- `build/YeeYeeOS-0.2.0-devpreview-x86_64.iso` — UEFI bootable ISO
- `build/efiboot.img` — FAT12 El Torito boot image (bootloader + kernel + config)
- `build/kernel.elf` — kernel ELF64 image (with the user demo embedded)
- `build/BOOTX64.EFI` — UEFI bootloader
- `build/user/demo.elf`, `build/user/demo.bin` — ring-3 demo ELF and flat binary
- `build/yef` — host YEF packager/validator tool
- `build/test-artifacts/` — serial log, QEMU log, screenshots, JSON results

See [documentation/BUILD.md](documentation/BUILD.md) for details and tool versions.

## Repository map

```text
boot/uefi/          Original UEFI bootloader and its minimal UEFI ABI header
boot/boot.cfg       Bootloader configuration
shared/             BootInfo and syscall contracts, drawing helpers, formatter, font
kernel/arch/x86_64/ Entry assembly, GDT/TSS, CPUID/NX, interrupt stubs
kernel/core/        Kernel main, log ring, panic, string runtime, UI, shell
kernel/memory/      VMM and user address spaces, physical allocator, kernel heap
kernel/interrupts/  IDT and PIC dispatch
kernel/scheduler/   Tasks, preemptive round-robin scheduler, context switch asm
kernel/syscalls/    SYSCALL entry/exit and dispatcher
kernel/drivers/     Serial, framebuffer, PIT, PS/2 keyboard, read-only PCI inventory
user/               Ring-3 demo source and user linker script
yef/specification/  YEF 1.0-draft binary format specification
yef/tools/          YEF create / inspect / verify / extract host tool
tests/              Automated QEMU+OVMF boot/process test and YEF format tests
scripts/            QEMU launcher and toolchain check
documentation/      Architecture, build, syscalls, security, licensing, hardware
PROJECT_STATUS.md   Evidence-based status, limitations, and next milestone
```

## Documentation

- [Architecture](documentation/ARCHITECTURE.md)
- [Build guide](documentation/BUILD.md)
- [System call interface](documentation/SYSCALLS.md)
- [Project status](PROJECT_STATUS.md)
- [YEF 1.0-draft specification](yef/specification/YEF-1.0-draft.md)
- [Security model and gaps](documentation/SECURITY.md)
- [Hardware compatibility database](documentation/HARDWARE_COMPATIBILITY.md)
- [Roadmap](documentation/ROADMAP.md)
- [Licensing](documentation/LICENSING.md) and [third-party inventory](THIRD_PARTY.md)

## Related product: YeeYee AI

YeeYee AI 0.1.0 is a separate product in [YeeYeeAI/](YeeYeeAI/README.md). It
runs as a local user-space process on the development host today; it is **not**
yet a YeeYeeOS kernel service and has no OS control. Its default local cache is
`YeeYeeAI/.cache/` (git-ignored) and its own license is
[YeeYeeAI/LICENSE](YeeYeeAI/LICENSE). YeeYeeOS provides a read-only PCI/hardware
inventory foundation (`hw` command and `YEEYEEOS_HW_*` serial markers) that a
future AutoPilot integration can use.

## License and ownership

Original YeeYeeOS code and documentation are proprietary. See [LICENSE](LICENSE)
and [documentation/LICENSING.md](documentation/LICENSING.md). YeeYee AI code has
its own proprietary license at [YeeYeeAI/LICENSE](YeeYeeAI/LICENSE). The bundled
8x8 bitmap font is public domain and is listed in
[THIRD_PARTY.md](THIRD_PARTY.md), together with YeeYee AI's runtime/model
notices. YeeYeeOS does not include Linux, Windows NT, or XNU kernel code.

**YEEYEEOS — BUILT DIFFERENT. BUILT INDEPENDENT. BUILT TO LAST.**
