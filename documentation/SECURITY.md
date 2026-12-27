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

**CPU state and isolation (post-0.2.0 increment)**

- CPUID leaf 1 detects FXSR/SSE, XSAVE, and AVX; leaf 7 detects SMEP/SMAP;
  leaf 0xD verifies XCR0 support for x87, SSE, and AVX. The kernel clears
  CR0.EM/TS, sets CR0.MP, enables CR4.OSFXSR/OSXMMEXCPT, and when available sets
  CR4.OSXSAVE and XCR0 = 0x7 (x87, SSE, AVX; AVX-512 stays disabled). It sets
  CR4.SMEP and CR4.SMAP when CPUID reports them. The boot marker
  `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` reports the
  active state (verified on the KVM test host); CPUs without XSAVE/AVX fall
  back to FXSAVE and report `fpu=fxsave ... avx=off`.
- Each task slot owns a 4096-byte, 64-byte-aligned state area. Spawn resets it
  to a clean image (FCW/MXCSR defaults, zero XMM/YMM, and XSTATE_BV = 0x7 when
  XSAVE is active) so reused slots cannot leak old registers. `switch_to()`
  saves and restores the area with `xsave64`/`xrstor64` (mask 0x7), or
  `fxsave64`/`fxrstor64` on the fallback path. This covers x87, SSE XMM0–15,
  and AVX YMM0–15; AVX-512 and other XCR0 states are not saved.
- `copy_from_user()` and `copy_to_user()` reject null, wrapping, or out-of-region
  ranges with `vmm_user_range_ok()` (read or write) and wrap `memcpy` in
  `stac`/`clac` only when SMAP is active. `sys_write` uses `copy_from_user`;
  `sys_read` uses `copy_to_user`.
- The ring-3 demo holds distinct XMM0/XMM1 values across timer preemption and
  yield and logs `sse=ok`; the same processes also hold distinct 256-bit YMM2
  values and log `avx=ok` (or `avx=skip` if AVX is not active). Its repeated
  `write` calls with SMAP active exercise the `stac`/`clac` path.

**Blocking console input (post-0.2.0 increment)**

- `sys_read` accepts only fd 0, rejects lengths above 64 bytes, and checks that
  the whole destination range is present, user-accessible, and writable before
  it blocks. `copy_to_user` validates the range again before copying and uses
  `stac`/`clac` when SMAP is active. Invalid destinations return `-1` without
  blocking (`badread=rejected` in the demo).
- A user task with no queued keyboard input enters `TASK_BLOCKED_CONSOLE` and
  logs `YEEYEEOS_TASK_BLOCK pid=... wait=console`. Only `sched_console_input()`
  (called from `keyboard_push` in IRQ context) marks such tasks `READY`, and only
  user tasks in that state can be woken this way. Each wake logs
  `YEEYEEOS_TASK_WAKE pid=... wait=console`.
- The keyboard queue is a fixed 128-byte ring; a full queue drops new bytes.
  `keyboard_getchar` disables interrupts around dequeue. `read` returns at most
  the requested count and never writes past the validated user range.
- While only blocked console readers remain among user tasks, the shell task
  idles in `sched_wait_users()` with interrupts enabled (`sti; hlt`), so the
  keyboard IRQ can wake the reader; the pulse is bounded to one task switch.

**User-pointer and argument validation**

- `sys_write` accepts only fd 1 or 2, rejects lengths above 256 bytes, and
  returns `0` for length 0.
- `vmm_user_range_ok()` requires the whole range to lie inside the 2 MiB user
  region, not wrap, and be present, user-accessible, and non-huge at every
  paging level in the current process's PML4. It rejects any page without the
  `USER` bit. With `write = 1` it also requires writable pages.
- `sys_write` copies into a 256-byte kernel buffer through `copy_from_user`,
  which re-validates the range and uses `stac`/`clac` when SMAP is active, before
  sending to COM1. `sys_read` copies keyboard bytes into the validated user
  destination through `copy_to_user`, which re-validates and uses `stac`/`clac`.
- The demo probes this: bad write and read destinations plus syscall 99 return
  `-1` (`badptr=rejected`, `badcall=rejected`, `badread=rejected`), an RX code
  write faults with error `0x7`, and an NX stack jump faults with error `0x15`;
  the healthy PIDs 1, 2, and 5 still exit with status 0 and the shell continues.

**Build and test controls**

- `-Wall -Wextra -Werror` for bootloader, kernel, user demo, and YEF tool.
- Reproducible builds from a fixed `SOURCE_DATE_EPOCH`; two clean builds matched
  byte for byte (see [PROJECT_STATUS.md](../PROJECT_STATUS.md)).
- The automated QEMU test checks 36 behaviours, including CPU-state hardening,
  SSE and AVX YMM preservation, blocking console `read` wake-up and
  `copy_to_user` delivery, fault isolation, hardware inventory markers, and the
  kernel panic path. It is a functional suite, not a fuzzer or a penetration
  test.

## What is not verified

- No fuzzing of syscall arguments, page-table edge cases, or the bootloader's
  ELF/Config parsing.
- No privilege-escalation testing beyond the deliberate RX/NX/bad-pointer/unknown
  syscall probes. Only one console reader, one short typed line, and an empty
  keyboard queue path are tested; multiple readers, a full queue, and a reader
  that never receives input are not tested.
- The FXSAVE/FXRSTOR fallback path is not exercised by the automated test because
  the KVM host supports XSAVE/AVX; fallback is implemented but unverified at
  runtime.
- The double-fault IST1 path is installed but not triggered in the test suite.
- No testing on physical hardware, with untrusted YEF files, or with user
  programs other than the embedded demo.
- No static analysis, code-coverage measurement, or third-party security audit.

## Known gaps and risks

**High-priority gaps for any untrusted user code**

- **SMEP/SMAP depend on CPU features.** Both are enabled when CPUID reports
  them (verified on the KVM test host; the boot marker reports the actual
  state). A CPU without them runs without those protections. SMAP safety now
  depends on future kernel code using `copy_from_user`/`copy_to_user` instead of
  dereferencing user pointers directly; that rule is not mechanically enforced.
- **XSAVE covers x87/SSE/AVX only.** Each task has a 4096-byte XSAVE area reset
  on spawn and saved/restored on switch, and the demo checks XMM0/XMM1 and YMM2.
  AVX-512, XSAVE compaction, and other XCR0 states are not enabled or saved.
  `copy_to_user` is exercised by `read`, and `copy_from_user` by `write`.
- **Console `read` can wait forever and has no reader ownership.** There is no
  timeout, signal interruption, nonblocking mode, or per-task input queue. If no
  key arrives, the reader stays blocked and the shell remains in its idle wait
  loop; multiple readers would compete for the same keyboard queue. Only the
  single-reader, short-line path is tested.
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
- User `write` output goes to COM1 and user `read` takes bytes from the PS/2
  keyboard queue. There is no filesystem, network, or other device path, so the
  six syscalls are the whole kernel/user interface.

## Hardening roadmap

Before running arbitrary user programs or loading YEF images from disk:

1. **Done in the CPU-state hardening increment:** enable SMEP/SMAP when CPUID
   reports them, add checked `copy_from_user`/`copy_to_user` helpers with
   `stac`/`clac`, and report the CR4 state at boot. Still needed: a coding rule
   or static check so new code cannot bypass the helpers.
2. **Done for x87/SSE/AVX; AVX-512 remains:** per-task XSAVE areas with
   FXSAVE fallback and clean initialization are implemented. AVX-512, XSAVE
   compaction, and other XCR0 state components remain.
3. Add guard pages for kernel stacks and the IST stack.
4. Implement a unit-tested ELF64 loader with strict bounds checks, then the YEF
   loader with real signature verification and a trusted-key store.
5. Add kernel stack canaries, KASLR, and a W^X kernel mapping plan.
6. Fuzz syscalls and loaders; add explicit negative tests for every boundary.

`reboot` (keyboard-controller reset) in the shell is a QA convenience and is
available only in kernel mode; there is no unprivileged path to it.
