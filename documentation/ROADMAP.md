# YeeYeeOS Development Roadmap

Version numbers reflect actual progress, not planned features. The current
release is **0.2.0 Developer Preview** (2026-12-27). The previous release was
0.1.0 Developer Preview (bootable foundation).

| Phase | Target version | Scope | Current status (0.2.0) |
| --- | --- | --- | --- |
| 1. Bootable foundation | 0.1.0 | Repo, toolchain, UEFI loader, kernel entry, framebuffer, diagnostics, QEMU/OVMF image | **Done in QEMU/OVMF.** Secure Boot and physical hardware not done. |
| 2. Kernel | 0.2.0–0.3.0 | Virtual memory hardening, interrupts/APIC, scheduler, threads, processes, syscalls, IPC | **Partial.** 0.2.0 adds TSS/IST1, per-process user page tables, ring-3 mode, 5 syscalls, preemptive single-CPU round-robin scheduling, user fault isolation, and resource reaping. No priorities, blocking queues, kernel threads, IPC, fork/exec, FPU save, SMEP/SMAP, APIC, or SMP. |
| 3. Hardware | 0.3.x–0.4.x | PCI, ACPI, timers, storage, USB, Ethernet | **Partial.** A post-0.2.0 increment adds read-only legacy PCI inventory and an `hw` shell command. No PCIe resource assignment, ACPI AML, storage, USB, or network drivers. |
| 4. Graphics | 0.4.0 | Compositor, window manager, YeeYee Shell, Launcher, Explorer, Settings | Not started. Kernel console UI is only a diagnostic interface. |
| 5. Native ecosystem | 0.4.0–0.5.0 | YEF spec, loader, SDK, packaging, YeeYee Store | Partial: YEF 1.0-draft spec + host tool 0.1.0 + 17 tests. No in-OS loader, SDK runtime, or store. |
| 6. Security | 0.5.0 | YeeYee Defender, scanning, quarantine, behavior monitoring, permissions, secure updates | Not started. |
| 7. Compatibility | 0.6.0 / 0.7.0 | Linux ABI/runtime; Wine-based Windows layer; unified Bridge UI | Not started. |
| 8. Installation/release | 0.8.0–1.0.0 | Installer, recovery, updates, hardware validation, docs, stable release | Not started. No installer, recovery environment, or update system. |

## Completed in 0.2.0 (2026-12-27)

- TSS with RSP0 per task and an IST1 stack for double fault; ring-3 code/data
  selectors; I/O map denying ring-3 port access.
- Per-process PML4 at 512 GiB, RX image pages, RW/NX stack with guard page, W^X
  user mappings, CR0.WP and EFER.NXE.
- `SYSCALL`/`SYSRET` entry/exit, `exit`, `write`, `yield`, `getpid`, `ticks`,
  pointer and syscall-number validation.
- Single-CPU preemptive round-robin scheduler (2-tick slice, 8 slots, kernel
  shell task 0 + up to 7 user processes), PIT preemption of ring-3 code,
  context switch assembly, zombie reaping, and free-page return.
- Ring-3 fault isolation: RX write and NX stack faults kill only the faulting
  process; healthy siblings exit 0; shell continues.
- Embedded native user demo (1,341 bytes) and 29-check QEMU test; reproducible
  build; 0.2.0 documentation and screenshots.
- **Post-0.2.0 hardware discovery increment:** read-only PCI configuration-space
  inventory (`kernel/drivers/pci.c`), hardware report and serial markers
  (`kernel/core/hw.c`), `hw` shell command, and 2 additional QEMU checks (now
  31/31). Read-only inventory only; no device drivers or resource assignment.

## Immediate next milestone — 0.3.0 Application platform and hardening

The next milestone turns the demo-only process model into a platform that can
run real user programs and survive untrusted input. Planned work, in order:

1. **Scheduler depth:** priority scheduling with aging, blocking/wait queues,
   an idle task, general kernel threads, and a documented locking/synchronisation
   model. Decide whether to add kernel preemption now or after SMP.
2. **Process lifecycle:** `fork`, `exec`, `waitpid`, exit-status delivery, file
   descriptor table, user `read`/`write` with a console input path, per-process
   user heap/`brk`.
3. **Program loading:** strict ELF64 loader for static user programs, then a
   user runtime/SDK sufficient to build programs outside the kernel tree.
   Keep the embedded demo as a smoke test.
4. **CPU state and isolation:** FXSAVE/XSAVE (or XSAVE) context switching with
   initialized FPU/SSE state; SMEP/SMAP when CPUID reports them; checked
   `copy_from_user`/`copy_to_user`; guard pages for kernel stacks and IST;
   kernel stack canaries; a plan for KASLR and a W^X kernel mapping.
5. **IPC:** pipes and message queues (and a shared-memory primitive if needed
   by the shell/SDK), with blocking receive and clear ownership rules.
6. **Platform:** ACPI MADT parsing, LAPIC timer and IOAPIC replacing the
   8259/PIT path when present, then initial SMP bring-up. Keep the PIC/PIT
   fallback where needed.
7. **Hardening and hardware:** negative tests/fuzzing for syscalls and loaders;
   map framebuffer cache attributes; attempt physical hardware boot on at least
   one UEFI PC and document the result in the hardware database.

## Later phase gates

- **0.4.0 Graphics:** a real compositor and window manager using the YeeYee
  visual identity, pixel backbuffer with damage tracking, keyboard/mouse input
  abstraction, multi-window shell. No imitation of existing desktops.
- **0.4.0–0.5.0 Native ecosystem:** kernel YEF loader with strict validation,
  developer-mode trust switch, ring-3 native apps (`Explorer.yee`,
  `Terminal.yee`, etc.), SDK headers and build templates, package signing with
  a vetted Ed25519 implementation, Store metadata verification.
- **0.5.0 Security:** YeeYee Defender services, harmless test-file detection
  framework, quarantine with explicit restore, behavior observation, permission
  prompts, audit log, signed update manifests. Claims must remain bounded; no
  guaranteed protection claims.
- **0.6.0 Linux ABI:** ELF64 loader and Linux syscall translation layer, runtime
  dependency handling, `.deb`/`.rpm`/AppImage package adapters where feasible.
  ELF loading alone is not compatibility.
- **0.7.0 Windows layer:** Bridge application launcher and Windows runtime
  management, with Wine-based components where legally and technically suitable;
  application-specific compatibility profiles, no universal compatibility claim.
- **0.8.0 Installer/recovery:** UEFI bootable installer image, disk selection
  with explicit destructive-action approval, YeeYeeFS creation, boot entry
  installation, user creation, recovery environment, rollback-capable updates.
- **0.9.0 Stabilization:** hardware compatibility testing, fuzzing, performance
  and power work, documentation and SBOM completion.
- **1.0.0:** stable public release only after the above is implemented, tested,
  and documented.

## Feature tracks that run in parallel when interfaces are stable

- YeeYeeFS research/prototype and host-side format tooling (before making it
  the default filesystem).
- YeeYee Desktop visual language and UI toolkit design once compositor
  interfaces exist.
- Documentation, threat modeling, and hardware database maintenance.
- YEF specification evolution and SDK tooling (host tool remains 0.1.0 until
  signatures and the loader contract are designed).
