# YeeYeeOS Security Model and Known Gaps (0.2.0)

YeeYeeOS 0.2.0 is a developer preview. It now has a real ring-3/user-mode
boundary, but it is **not** a hardened or production-ready system, and it has
not been security-audited. This document lists what is enforced, what the tests
actually exercise, and what is still missing.

## Trust boundaries

```text
Firmware (OVMF)  ->  UEFI bootloader  ->  Kernel (ring 0)  ->  User processes (ring 3)
```

- The firmware and bootloader are trusted. The boot chain is unsigned.
- The kernel is trusted. It contains the shell, drivers, scheduler, and syscalls.
- User processes are untrusted. In 0.2.0 the only user program is the embedded
  native test image, but the kernel paths are written as if it were untrusted.
- There are no user accounts, logins, permissions, or multi-user isolation. The
  console is a local diagnostic interface.

## Controls present in 0.2.0

**Address-space separation**

- Each user process has its own PML4. User pages live only at 512 GiB
  (`0x0000008000000000`), inside a 2 MiB region.
- The low 4 GiB kernel identity map is copied into user page tables with
  supervisor-only entries, so ring-3 code cannot access kernel memory or page
  tables.
- User image pages are read-only and executable (RX). User stack pages are
  writable and non-executable (RW/NX, guarded by CR0.WP and EFER.NXE when the
  CPU reports NX). A CPU without NX support gets NX stripped; the automated NX
  stack test would fail on such a CPU, and the tested target reports NX.
- The page below the user stack is unmapped; the rest of the user region is
  unmapped unless explicitly mapped by the kernel.
- Every user address space and its page-table pages are freed on process reap.
  A failed spawn unwinds its partial allocations.

**Privilege and CPU state**

- Ring-3 code uses selectors `0x1B` (data) and `0x23` (code). The TSS I/O map
  base is set beyond the TSS limit, so ring-3 port I/O causes a fault.
- The only kernel entry points from ring 3 are the IDT gates and `SYSCALL`.
  The syscall entry sets `FMASK = 0x40700`, clearing IF, TF, DF, and AC, and
  loads kernel CS/SS via STAR before running C code.
- The syscall stub switches from the user stack to the current task's kernel
  stack before pushing its frame. The saved user RSP/RIP/RFLAGS live on that
  kernel stack, not on user memory.
- `SYSRET` restores RIP from RCX and RFLAGS from R11. R11 holds the RFLAGS
  captured by `SYSCALL` (user RFLAGS, IOPL 0), not a value from user memory.
- Unknown syscall numbers are logged and return `-1`; they do not panic.
- A ring-3 exception kills only the faulting process. Ring-0 exceptions panic
  and halt the machine.
- Task switches update TSS RSP0 and the syscall kernel-stack top for the next
  task. The slot-0 kernel stack is the boot kernel stack.

**User-pointer and argument validation**

- `sys_write` accepts only fd 1 or 2, rejects lengths above 256 bytes, and
  returns `0` for length 0.
- `vmm_user_range_ok()` requires the whole range to lie inside the 2 MiB user
  region, not wrap, and be present, user-accessible, and non-huge at every
  paging level in the current process's PML4. It rejects any page without the
  `USER` bit. With `write = 1` it also requires writable pages.
- The validated bytes are copied into a 256-byte kernel buffer before being sent
  to COM1. The kernel never writes to a user pointer.
- The demo probes this: a bad user pointer and syscall 99 both return `-1`
  (`badptr=rejected`, `badcall=rejected`), an RX code write faults with error
  `0x7`, and an NX stack jump faults with error `0x15`; the sibling processes
  still exit with status 0 and the shell continues.

**Build and test controls**

- `-Wall -Wextra -Werror` for bootloader, kernel, user demo, and YEF tool.
- Reproducible builds from a fixed `SOURCE_DATE_EPOCH`; two clean builds matched
  byte for byte (see [PROJECT_STATUS.md](../PROJECT_STATUS.md)).
- The automated QEMU test checks 31 behaviours, including fault isolation,
  hardware inventory markers, and the kernel panic path. It is a functional
  suite, not a fuzzer or a penetration test.

## What is not verified

- No fuzzing of syscall arguments, page-table edge cases, or the bootloader's
  ELF/Config parsing.
- No privilege-escalation testing beyond the deliberate RX/NX/bad-pointer/unknown
  syscall probes.
- The double-fault IST1 path is installed but not triggered in the test suite.
- No testing on physical hardware, with untrusted YEF files, or with user
  programs other than the embedded demo.
- No static analysis, code-coverage measurement, or third-party security audit.

## Known gaps and risks

**High-priority gaps for any untrusted user code**

- **No SMEP or SMAP.** The kernel runs with the user PML4 loaded and does not
  block supervisor execution of user pages or supervisor access to user pages.
  `sys_write` is safe only because it validates and bounds the range and copies
  into a kernel buffer. Any future kernel bug that dereferences a user pointer
  without validation, or jumps to a user address, is directly exploitable.
  SMEP/SMAP (and a `stac`/`clac` copy helper) are required before running
  arbitrary programs.
- **No FPU/SSE/AVX context switching.** The kernel and the demo avoid SSE/MMX
  and no floating-point state is saved on switch. Correctness aside, if SSE were
  used, register contents could leak between processes across preemption.
- **Kernel stacks have no guard page.** Each user task gets 16 KiB of kernel
  stack from the PMM, mapped in the shared identity map; an overflow silently
  corrupts neighboring physical pages. The double-fault stack (IST1, 4 KiB) is
  also unguarded.
- **No kernel preemption or locking model.** Timer preemption is limited to
  ring-3 code, and scheduler critical sections use interrupt disable. This
  avoids many races on one CPU but will not scale to multiple CPUs or to
  preemptible kernel code without a real locking design.
- **No KASLR, stack canaries, CFI, or heap hardening.** Kernel addresses are
  fixed and visible (panic output and page tables), and the kernel image is
  readable by ring 0. The kernel identity map is RWX for supervisor code.
- **Single embedded program only.** There is no loader for untrusted images, so
  loader validation risks (malformed ELF/YEF, segment overlap, relocation abuse)
  are deferred, not solved. The future YEF/ELF loader must treat images as
  hostile.
- **Syscall checks happen before the copy.** Because a single CPU has no other
  thread modifying the caller's page tables, the validation cannot race today.
  When threads/shared address spaces or COW arrive, the copy path needs a
  design that is safe against concurrent unmapping (and ideally SMAP).

**Platform and boot-chain gaps**

- The ISO, bootloader, kernel, and user demo are unsigned. There is no Secure
  Boot integration, TPM measurement, rollback protection, or update signing.
  Anyone who can replace the ISO or the FAT boot image can run code as ring 0.
- Firmware is trusted completely; the kernel relies on the UEFI memory map and
  framebuffer supplied by it.
- Only QEMU + OVMF is tested. No physical hardware, SMM, DMA, or device-attack
  surface has been considered.
- YEF signature verification is unimplemented. `yef verify` refuses signed
  images, and there is no in-OS YEF loader or trust store.

**Limits of the isolation test**

- The demo image is linked into the kernel and built without writable data. It
  is not an independent, disk-loaded binary, so the test demonstrates the
  paging and fault paths but not a complete untrusted-program lifecycle.
- User `write` output goes to COM1; there is no terminal input path for user
  processes, no filesystem, and no network, so there is no I/O attack surface
  beyond the five syscalls yet.

## Hardening roadmap

Before running arbitrary user programs or loading YEF images from disk:

1. Enable SMEP/SMAP when CPUID reports them, add a checked `copy_from_user`
   helper with `stac`/`clac`, and validate the CR4 feature bits at boot.
2. Add FXSAVE/XSAVE areas per task and initialize the FPU/SSE state.
3. Add guard pages for kernel stacks and the IST stack.
4. Implement a unit-tested ELF64 loader with strict bounds checks, then the YEF
   loader with real signature verification and a trusted-key store.
5. Add kernel stack canaries, KASLR, and a W^X kernel mapping plan.
6. Fuzz syscalls and loaders; add explicit negative tests for every boundary.

`reboot` (keyboard-controller reset) in the shell is a QA convenience and is
available only in kernel mode; there is no unprivileged path to it.
