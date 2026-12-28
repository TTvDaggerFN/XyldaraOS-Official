# Migration from the custom kernel to YeeYeeOS Linux

Date: 2026-12-28
Branch: `linux-foundation` (development branch for YeeYeeOS Linux)

## Decision

YeeYeeOS is now a Linux-based desktop operating system. Arch Linux is the
foundation: the Linux kernel handles hardware, memory, scheduling, and device
drivers; systemd is the init system; Wayland, Qt 6, and QML are the planned
desktop stack. The earlier custom kernel is no longer the primary OS kernel.

## Where the old kernel is preserved

| Ref | Content |
| --- | --- |
| `main` (commit `99d51f3` at migration time) | 0.3.0 developer preview: custom x86-64 kernel, SMP/scheduler/hardening work, 0.4.0 kernel-mode desktop preview, evidence, screenshots, docs |
| tag `kernel-0.4.0-preview` | Points at the same `99d51f3` commit |
| `kernel-vfs-wip` (commit `8ee210d`) | Paused, unbuilt work from the 0.4.0 development package: RAM VFS copied into `kernel/fs`, shell commands, boot init, host and QEMU tests |
| `freebuff/8207515a5ea64b463d6ad46a` | Pointer-depth increment history and the same VFS WIP commit |

The new Linux tree does not include the old kernel sources at the root. Use
`git show main:<path>` or `git switch main` to inspect the old kernel project.

## Reused work

| Old work | Where it is now / how it is reused |
| --- | --- |
| YeeYee AI 0.2.0 (`YeeYeeAI/`, 90 unit tests) | Kept unchanged at `YeeYeeAI/`; planned as the basis of YeeYee AI in the OS |
| Desktop look and visual direction | Captured as design tokens in `docs/BRANDING.md` (graphite/black, silver/metal, red accent, glass, industrial styling) |
| Desktop preview behavior concepts | Used as requirements for the 0.6.0 QML shell: Start Menu, dock, window management, Control Center, widgets, notifications |
| Hardware inventory approach | Replaced by Linux drivers and a new detection service; compatibility notes in `docs/HARDWARE_COMPATIBILITY.md` |
| Documentation style and evidence discipline | Reused: every claim in docs matches a build, test result, or explicit "not built" note |
| Screenshots and demo images | Remain on the old-kernel branch; new screenshots will come from the live ISO and desktop |

## New layout

```
linux/archiso/profile/   archiso profile: packages, branding, boot config, live root overlay
linux/scripts/           build environment and ISO build scripts
tests/                   QEMU boot test for the built ISO (test-iso-boot.py)
docs/                    architecture, migration, roadmap, build, branding, licensing, hardware
YeeYeeAI/                existing YeeYee AI project (kept for later integration)
```

## What is deliberately not done yet

- No full desktop environment, window management, login manager, Settings,
  or installer yet (0.6.0 has a Wayland session and the first Qt 6/QML shell
  screen).
- No YeeYee Runtime (YYR), `.yee` packages, Store, Browser, or Defender.
- No persistent installed system: the live image is RAM-only.
- No claim of complete Windows compatibility; no Wine/Proton backend yet.

## Milestones

See [ROADMAP.md](ROADMAP.md). The 0.5.0 milestone covers the build
environment, bootable development ISO, Linux kernel/boot configuration, and
repository migration. 0.6.0 adds the desktop foundation (Wayland session,
Qt 6/QML shell screen, firmware/microcode/network tools for real hardware).
Later milestones add system integration, ecosystem applications, the
installer, and the 1.0.0 release.
