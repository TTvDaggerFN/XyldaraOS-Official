# YeeYee Development — YeeYeeOS and YeeYee AI

This repository contains two proprietary products developed by YeeYeeDevelopment:

- **YeeYee AI 0.2.0** — the core AI engine and a working local AI connection in
  [`YeeYeeAI/`](YeeYeeAI/README.md): real llama.cpp inference with a pinned
  Qwen2.5-0.5B model, CLI, read-only tools with permissions, advisory planning,
  a deterministic capability-limit guard, an opt-in OpenAI-compatible cloud
  provider with `local-only` / `auto` / `cloud-preferred` routing, and an
  original black/gold/white local web interface. Verified with 90 unit tests,
  7/7 live local tests, `yyai doctor` 10/10, and real-browser review. The cloud
  adapter is stub-tested only (no live external cloud test); OS keychain
  storage, consent dialog, complexity/cost routing, in-UI switching, persistent
  memory, voice, files, image generation, AutoPilot, and OS control are **not**
  in 0.2.0. See the
  [implementation checklist](YeeYeeAI/docs/IMPLEMENTATION_CHECKLIST.md),
  [test evidence](YeeYeeAI/docs/TEST_EVIDENCE.md), and
  [roadmap](YeeYeeAI/docs/ROADMAP.md).
- **YeeYeeOS 0.2.0 Developer Preview** — the original x86-64 UEFI operating
  system below. A post-0.2.0 hardware-discovery increment adds read-only PCI
  inventory and an `hw` shell command. A CPU-state hardening increment adds
  per-task x87/SSE/AVX state (XSAVE when available, FXSAVE fallback), SMEP/SMAP,
  and checked user-copy helpers. A blocking console-input increment adds the
  `read(0, ...)` system call, scheduler wait/wake, and the first use of
  `copy_to_user`. An XSAVE/AVX increment adds YMM state switching (36/36 QEMU
  checks).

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
  When CPUID reports them, the kernel enables FXSR/SSE (CR0.EM/TS cleared,
  CR4.OSFXSR/OSXMMEXCPT set), XSAVE/AVX (CR4.OSXSAVE, XCR0 = x87|SSE|AVX), SMEP
  (CR4.SMEP), and SMAP (CR4.SMAP). The boot log reports
  `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` on the tested
  host; CPUs without XSAVE/AVX fall back to FXSAVE.
- **Ring-3 processes and scheduler**: a single-CPU preemptive round-robin
  scheduler with a 2-tick (20 ms) time slice. The PIT IRQ preempts running user
  code; the shell is kernel task 0 and blocks while user processes run. Up to
  seven user processes can exist at once. A user fault kills only the current
  process and logs the cause; sibling processes keep running. Exited and faulted
  processes are reaped with their address spaces, stacks, and kernel stacks
  returned to the physical allocator. Each task has a 64-byte-aligned 4096-byte
  state area; it is reset to a clean state on spawn and saved/restored with
  XSAVE/XRSTOR (x87, SSE, YMM0-15) when AVX is active, or FXSAVE/FXRSTOR
  otherwise.
- **System calls**: `exit`, `write`, `read`, `yield`, `getpid`, and `ticks`
  through the x86-64 `syscall` instruction. `write` validates the range against
  the current process page tables, then copies with `copy_from_user()`. `read`
  reads up to 64 bytes from the keyboard queue into a checked user buffer with
  `copy_to_user()`; when the queue is empty it blocks until a keyboard IRQ wakes
  the task. Both copy helpers open a short `stac`/`clac` window when SMAP is
  active. See [documentation/SYSCALLS.md](documentation/SYSCALLS.md).
- **Ring-3 demo command** (`user` in the shell): starts five user processes from
  an embedded 2.3 KiB (2,353-byte) native test program. Two processes exercise
  the syscalls and timer preemption, hold distinct XMM0/XMM1 and YMM2 values
  across preemption and yield, and report `sse=ok` and `avx=ok` (`avx=skip` if
  AVX is not active); one writes to its RX code page;
  one jumps to its NX stack; one blocks in `read(0, ...)`, echoes the typed
  line, and reports `read=ok`. The automated test types `hi` through the
  emulated keyboard, checks that both faults stay isolated, that SSE state is
  preserved, and that the three healthy processes exit with status 0.
- **Hardware-discovery increment** (`hw` command): read-only legacy PCI
  configuration-space inventory (ports `0xCF8`/`0xCFC`, up to 64 functions)
  plus CPU, RAM, framebuffer, and ACPI RSDP facts. Boot and `hw` emit
  `YEEYEEOS_HW_*` / `YEEYEEOS_PCI` serial markers. QEMU q35 reports 5 PCI devices.
  This is inventory only, not a driver framework.
- **CPU-state hardening increment**: CPUID leaf 1/7 and 0xD checks; per-task
  XSAVE/XRSTOR areas (FXSAVE fallback) for x87, SSE, and AVX YMM state;
  CR4.OSXSAVE and XCR0 = x87|SSE|AVX when supported; SMEP and SMAP enabled when
  supported; checked `copy_from_user`/`copy_to_user` helpers with `stac`/`clac`;
  SSE and AVX preservation checks in the ring-3 demo; `YEEYEEOS_CPU_STATE`,
  `sse=ok`, and `avx=ok` serial markers. The kernel C code remains built with
  `-mno-sse -mno-mmx`. AVX-512 is not enabled.
- **Blocking console-input increment**: `read(0, buf, len)` copies up to 64
  keyboard bytes to user memory; `TASK_BLOCKED_CONSOLE` tasks wait until a
  keyboard IRQ marks them ready. The waiting shell task idles with interrupts
  enabled and `hlt` when only blocked readers remain. New markers:
  `YEEYEEOS_TASK_BLOCK`, `YEEYEEOS_TASK_WAKE`, `read-wait`, and `read=ok`. No
  read timeout, nonblocking mode, line editing, or general wait queue yet.
- **YEF host tool** (`yef/tools/yef.c`, tool version 0.1.0): creates, inspects,
  verifies, and extracts YeeYee Executable Format containers (`.yee`). The
  format and digest rules are in
  [yef/specification/YEF-1.0-draft.md](yef/specification/YEF-1.0-draft.md).
  Signatures are specified but **not yet verified**; signed images are refused
  by `yef verify`. There is no in-OS YEF loader yet.
- **Build and QA**: reproducible source build with Make, a FAT12 El Torito boot
  image inside an ISO, 36 automated QEMU/OVMF checks, and 17 host YEF checks.

## Not built yet

Do not expect these in 0.2.0:

- YeeYee Desktop, compositor, window manager, and `.yee` application loading
- YeeYeeFS, block devices, SATA/NVMe/USB storage, partitions, installer, recovery
- Priority scheduling, general wait queues and timeouts (only console `read`
  blocks), kernel threads, IPC
- File descriptors, `open`/`close`, nonblocking or line-edited input
- `fork`/`exec`, ELF or YEF user program loading, dynamic linking, user heap
- AVX-512 and other XCR0 state components (XSAVE covers x87, SSE, and AVX
  YMM0-15 only; AVX-512 and XSAVE compaction are not enabled)
- Kernel stack guard pages, KASLR, stack canaries, demand paging, ASLR, swap
- SMEP/SMAP on CPUs that do not report them in CPUID (the tested KVM host
  enables both; the boot marker reports the actual state)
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
kernel/arch/x86_64/ Entry assembly, GDT/TSS, CPUID/XSAVE/AVX/FXSAVE/SMEP/SMAP, uaccess, interrupt stubs
kernel/core/        Kernel main, log ring, panic, string runtime, UI, shell
kernel/memory/      VMM and user address spaces, physical allocator, kernel heap
kernel/interrupts/  IDT and PIC dispatch
kernel/scheduler/   Tasks, preemptive round-robin scheduler, console wait/wake, context switch asm
kernel/syscalls/    SYSCALL entry/exit and six-call dispatcher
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

YeeYee AI 0.2.0 is a separate product in [YeeYeeAI/](YeeYeeAI/README.md). It
runs as a local user-space process on the development host today; it is **not**
yet a YeeYeeOS kernel service and has no OS control. Local inference stays the
default; an OpenAI-compatible cloud provider is used only when explicitly
enabled with an environment key (stub-tested, not live-tested). Its default
local cache is `YeeYeeAI/.cache/` (git-ignored) and its own license is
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
