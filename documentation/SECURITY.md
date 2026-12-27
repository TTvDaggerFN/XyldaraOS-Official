# YeeYeeOS 0.3.0 Security Model and Verification Limits

Status date: 2026-12-27. This file states what the kernel enforces, what the
tests actually exercise, and what remains unverified. It is not a claim that
YeeYeeOS is secure against a determined attacker.

## Trust model

- Ring-3 user processes are untrusted. Syscall arguments, user pointers, lengths,
  file descriptors, ELF images passed to `exec`, and `waitpid` status pointers are
  validated by the kernel.
- Kernel code, the bootloader, and the embedded user demo/child images are
  trusted. The bootloader is unsigned; Secure Boot is not supported.
- Single-user, single-CPU preview. There is no login, user account, permission
  system, MAC, or sandbox beyond ring-3 page protections and syscall checks.

## Controls implemented

- **Address-space isolation:** each user task has private PML4 at 512 GiB, with
  user RX image/heap mappings and RW/NX stack. Low 4 GiB kernel identity entries
  are supervisor-only. EFER.NXE and CR0.WP are enabled when CPUID allows.
- **Checked user copies:** `vmm_user_range_ok` walks every touched page and
  requires present+user leaf entries (plus writable for write checks), rejects
  wrapping/out-of-region ranges and huge pages. `copy_from_user`/`copy_to_user`
  use `stac`/`clac` windows when SMAP is active. `write`, console/pipe `read`,
  `pipe`, `waitpid` status, and message calls use these checks before/after
  blocking.
- **CPU state:** CPUID leaf 1/7/0xD checks; CR0.EM/TS cleared, CR0.MP set;
  CR4.OSFXSR/OSXMMEXCPT, OSXSAVE, SMEP, SMAP enabled when reported. XCR0 is
  x87|SSE|AVX (AVX-512 disabled). Per-task 4096-byte, 64-byte-aligned XSAVE areas
  are reset on spawn (`XSTATE_BV=0x7`, zero registers) and saved/restored with
  XSAVE64/XRSTOR64 (FXSAVE/FXRSTOR fallback). `fork` copies the live FPU image to
  the child; `exec` resets it. Kernel C code is compiled `-mno-sse -mno-mmx`.
- **Stack canary:** kernel compiled with `-fstack-protector-strong` and
  `-mstack-protector-guard=global`. `arch.S` seeds `__stack_chk_guard` with RDTSC
  mixed with a constant before the first C frame. `__stack_chk_fail` logs
  `YEEYEEOS_STACK_GUARD_FAIL` and panics. The canary runtime file is compiled
  without stack-protector instrumentation.
- **Process lifecycle:** `fork` clones pages, fds (with pipe refcounts),
  priority, heap bounds, and FPU state; failure paths free allocations. `exec`
  validates ELF64 strictly before switching CR3 and frees the old address space
  only after the new one is active. `waitpid` validates the status range before
  blocking, reaps zombies, and returns status only after copy succeeds. `exit` and
  faults close descriptors and wake waiters. Zombie address spaces and kernel
  stacks are reclaimed by parent `waitpid` or shell reaping.
- **ELF64 loader:** little-endian x86-64 `ET_EXEC` only; exact header/phdr sizes;
  1..8 program headers; file range and table range overflow checks; `p_filesz <=
  p_memsz`; `vaddr` inside the 64 KiB image window; file/virtual offset page
  congruence; no overlapping segment pages; <=16 loaded page segments; entry
  inside an executable PT_LOAD; unmapped page flags rejected; RW/RX mapping by
  PF_W/PF_X; zero-filled tail/BSS; fresh RW/NX stack. Malformed-header self-test
  runs at boot.
- **User heap:** `brk` validates the address against heap bounds
  (`YEE_USER_BASE+64 KiB` .. stack guard page), rounds to pages, maps zeroed
  RW/NX pages, rolls back on failure, and unmaps/frees on shrink. Heap cannot
  reach the unmapped stack guard page.
- **Pipes/messages:** fixed pools (8 pipes, 8 queues) with bounds checks, ring
  indexes modulo capacity, reference counts, and `close`/exit cleanup. Blocking
  loops re-check EOF/closed state after wake.
- **Scheduler/resources:** fixed 12 slots (3 kernel + 9 user); spawn checks image
  size and caps; idle/kworker use static stacks. Interrupts are disabled during
  scheduler and syscall critical sections (single CPU). User faults kill only the
  faulting task; RX write and NX execution are tested.
- **QA coverage:** 48 QEMU checks, including malformed ELF header self-test,
  priority-aging self-test, negative pointer/call/fd checks, out-of-range `brk`
  rejection, fault isolation, and panic path. See
  [test-evidence/boot-test-results.json](test-evidence/boot-test-results.json).

## What is not verified or not implemented

- **Not a security certification or audit.** No independent review, no
  continuous fuzzing, no coverage-guided fuzzing, no formal verification.
- **Malformed ELF coverage is limited:** only header-level malformed cases run in
  the boot self-test; full PT_LOAD corruption, overlap, and mapping-failure paths
  are exercised only by code review and one valid child image. No adversarial
  ELF corpus was fuzzed.
- **Stack canary runtime corruption was not fault-injected.** The marker proves
  instrumentation/guard setup; no test deliberately overflows a kernel stack.
- **FXSAVE fallback was not exercised** because the KVM host supports XSAVE/AVX.
- **Kernel stack and IST guard pages are not implemented.** Kernel stacks are
  4 contiguous pages; IST1 is a static 4 KiB BSS stack. A kernel stack overflow
  is not caught by an unmapped guard page (the stack canary may catch some).
- **KASLR/ASLR, kernel W^X, and AVX-512 state are not implemented.** Kernel text
  and data share the 2 MiB RWX identity mapping.
- **APIC/IOAPIC/SMP are not implemented.** Single CPU, legacy PIC/PIT, no
  spinlocks; not safe for multiple CPUs.
- **IPC and lifecycle limits:** no shared memory, no signals, no timeouts, no
  nonblocking console input, no `open`, no fd duplication, no copy-on-write
  fork, `exec` only for embedded program id 1. Message queues persist without
  permission checks (any user can use keys 1..8). Pipes/message waits wake all
  IPC waiters (thundering-herd retry).
- **User-facing limits:** any user process can read the shared keyboard queue and
  use any pipe/message key if it guesses/opens fds; there is no per-user
  isolation beyond the process. `fork` eagerly copies pages (memory pressure can
  fail `fork`).
- **Running out of resources:** spawn/fork/pipe/brk failures return `-1`/old
  break; no OOM killer or swap. No test exhausts all slots, pipes, queues, or
  memory; rollback paths are not fault-injected.
- **Physical hardware, TCG, other CPUs/firmware, Secure Boot** are untested or
  unimplemented. Framebuffer cache attributes are not set.
- **Read/write caps:** 256 bytes per call; console input returns queued bytes with
  no line editing, echo, or newline translation beyond delivery.

## Hardening roadmap

1. **Done on tested KVM host:** SMEP, SMAP, NX/W^X user mappings, checked copies,
   XSAVE/AVX state switching, disabled AVX-512, compiler stack canary, strict
   ELF64 header checks, negative syscall tests, fault isolation, reaping.
2. **Next:** fault-injection tests for canary and rollback paths; malformed ELF
   corpus/fuzzer; kernel stack/IST guard pages by splitting identity mappings;
   kernel text/rodata/data permission split (W^X); KASLR study/PIC work.
3. **Platform:** ACPI MADT, LAPIC timer/IOAPIC, spinlocks, per-CPU state, SMP
   bring-up; then evaluate kernel preemption.
4. **IPC/lifecycle:** COW fork, signals, timeouts, shared memory with explicit
   ownership, fd duplication, path-based `exec` with validated filesystem.
5. **0.5.0 product security:** YeeYee Defender, updates/signing, permissions as
   listed in [ROADMAP.md](ROADMAP.md).
