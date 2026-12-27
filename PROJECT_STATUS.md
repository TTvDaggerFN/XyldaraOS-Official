# YeeYeeOS Project Status

Status date: 2026-12-27. This file records what was built, what was tested, and
what remains. It does not claim behavior that was not observed.

**Current release:** YeeYeeOS **0.3.0 Developer Preview** (codename Down South).
YeeYeeOS is the original x86-64 UEFI operating system in this repository.
YeeYee AI is a separate product in [YeeYeeAI/](YeeYeeAI/README.md); its current
release is 0.2.0 and is not changed by this OS milestone.

## Verification summary

| Area | Result | Evidence |
| --- | --- | --- |
| `make test` (QEMU + OVMF + KVM, 1280x800) | **PASS — 48/48 checks in 15.13 s** | [boot-test-results.json](documentation/test-evidence/boot-test-results.json) |
| Ring-3 demo serial log | Confirmed in final run | [serial-0.3.0.log](documentation/test-evidence/serial-0.3.0.log) |
| Build reproducibility | **PASS — two clean builds and the tested image have identical SHA-256 hashes** | `/tmp/yyos-030-hashes1.txt`, `/tmp/yyos-030-hashes2.txt`, `/tmp/yyos-030-hashes-final.txt` during the run; hashes below |
| Host YEF tool tests | **PASS — 17/17** (from the previous step; YEF tool unchanged) | `tests/yef_test.py` |
| QEMU/OVMF with KVM | Verified | Boot test, shell, scheduler, fork/exec, IPC, faults, panic |
| QEMU TCG (no KVM) | **Not tested for 0.3.0** | 0.3.0 evidence uses KVM |
| Physical UEFI PC | **Not tested** | No physical hardware was available |

The boot test covers: UEFI splash and screendump, BOOT_OK version 0.3.0,
BootInfo/PMM/heap/PIT/CPU-state checks, ELF64 malformed-header self-test,
scheduler priority-aging self-test, IPC init, stack canary active, hardware
inventory, idle/kworker threads, keyboard/shell commands (`help`, `mem`, `echo`,
`status`, `hw`, `sched`), the ring-3 demo (10 steps, 9 PID transitions, SSE/AVX
preservation), pointer/number/descriptor rejection, blocking console read,
fork/exec of a static ELF64 child, pipe and message-queue IPC, waitpid with exit
status 7, `brk` growth and guard rejection, `setprio`, `sleep`, RX/NX fault
isolation, shell resume after the demo, and the UD2 panic path.

## Build artifacts and hashes (tested release)

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `build/kernel.elf` | 104,352 | `06cf17017c16ed07777e6a33a2c549fa657b04b36502a4ae20a90a734d44fd80` |
| `build/efiboot.img` | 4,194,304 | `33a12c7c2b1b168829ad03826d3303d8da9cc6fccafd7f8658e540670b47843f` |
| `build/YeeYeeOS-0.3.0-devpreview-x86_64.iso` | 4,571,136 | `5f604a8412cd1b3a258302a772e00dc2cf4e66c2bf43b3b34f83f8883c286dbf` |
| `build/user/demo.bin` | 3,864 | `cf621e9fcb8537f9759c63e4da6a546bfd07ed1abbe73efe3f83a2ffcb265b66` |
| `build/user/child.elf` | 5,104 | `4d5c87ae926bb2872d3892fe18159312bdb0ef6a3c9003f7df72e232e3fa471e` |
| `build/BOOTX64.EFI` | 23,161 | `8c887489d077667a64896c6b16d5a0dd2a07e4f7f35937d464f48bb85e0ac80f` |
| `build/yef` | 34,112 | `5eaf8fa31851eb5c1653dc5cbfaf60ba0d223021a2f0d28dba8482d237f7d11b` |

## What is implemented and verified in 0.3.0

- **Boot and kernel foundation (from 0.1.0/0.2.0):** UEFI loader, versioned
  BootInfo, private 4 GiB identity page tables, PMM, 128 KiB kernel heap, GDT/TSS
  with IST1, IDT, 8259 PIC, 100 Hz PIT, PS/2 keyboard, COM1 serial, framebuffer,
  panic screen, read-only PCI inventory and `hw`.
- **CPU state and isolation:** CPUID-gated FXSR/SSE, XSAVE/AVX, SMEP and SMAP.
  The tested host reports `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on
  avx=on`. CR4.OSXSAVE and XCR0 = x87|SSE|AVX are enabled (AVX-512 stays off).
  Each task has a 64-byte-aligned 4096-byte XSAVE area, initialized clean and
  switched with XSAVE64/XRSTOR64 (FXSAVE/FXRSTOR fallback). XMM0/XMM1 and YMM2
  survive preemption and yield (`sse=ok`, `avx=ok`).
- **Stack protection:** the kernel is built with `-fstack-protector-strong` and
  `-mstack-protector-guard=global`. `arch.S` seeds `__stack_chk_guard` from
  RDTSC before the first C frame; `__stack_chk_fail` panics with
  `kernel stack canary corrupted`. Boot logs the active marker. Runtime
  corruption detection was not fault-injected in the test suite.
- **Scheduler:** single-CPU preemptive priority scheduler with aging (2-tick
  slice, max 12 task slots: shell, idle, kworker, and 9 user slots). Ready user
  tasks age up to +5 priority after 20 ticks; idle is priority 0.
  `YEEYEEOS_KTHREAD name=kworker ready` proves the kernel thread runs. The shell
  has a `sched` command that lists tasks and kworker loop count.
- **Process lifecycle:** `fork()` clones the user address space (including heap
  pages), file descriptors, priorities, heap bounds, and live FPU/SSE/AVX state;
  the child resumes the syscall return path with RAX = 0. `exec(program_id)` with
  id 1 loads the embedded static ELF64 child through a strict loader (validates
  ELF64 little-endian x86-64 ET_EXEC, PT_LOAD bounds, page congruence, overlap,
  entry inside an executable segment), replaces CR3 and the address space, and
  keeps file descriptors. `waitpid()` blocks until a child zombie exists, copies
  the 32-bit exit status, and reaps the child. `exit` closes descriptors and
  leaves a zombie for the parent or shell. Fault exits also close descriptors.
- **User address space:** RX image window (64 KiB max), RW/NX 16 KiB stack with
  an unmapped guard page below it, per-process `brk` heap growing from
  `YEE_USER_BASE + 64 KiB` up to the stack guard page, page-granular growth and
  shrink, with zeroed RW/NX pages. Out-of-range `brk` is rejected.
- **ELF64 loader:** `kernel/memory/elf.c`; at most 8 program headers, 16 loaded
  pages, 64-byte ELF header and 56-byte phdr checks, segment `p_filesz <=
  p_memsz`, file/virtual offset congruence, no page overlap, max 64 KiB image.
  Malformed-header self-test runs at boot.
- **IPC and descriptors:** per-task 16-slot descriptor table (console in/out
  preinstalled on 0, 1, 2). Pipes: 8 pipes, 256-byte buffers, reader/writer
  reference counts inherited by `fork`, blocking read on empty pipe, blocking
  write on full pipe, EOF when writers close, `close(fd)` for pipe descriptors.
  Message queues: 8 keyed queues (keys 1..8), 4 messages of up to 64 bytes each,
  blocking send/receive. `TASK_BLOCKED_IPC` waiters wake when data, space, EOF,
  or message state changes.
- **Wait states and timers:** separate console, IPC, child-wait, and sleep wait
  states; PIT tick wakes sleepers (`sleep(ticks)`); a dedicated idle task runs
  `sti; hlt` when no other task is runnable. General priority aging wakes waiting
  user tasks. No kernel preemption; kernel tasks reschedule at explicit waits.
- **16 system calls (0..15):** `exit`, `write`, `read`, `yield`, `getpid`,
  `ticks`, `setprio`, `sleep`, `fork`, `exec`, `waitpid`, `brk`, `pipe`,
  `close`, `msg_send`, `msg_recv`. See [documentation/SYSCALLS.md](documentation/SYSCALLS.md).
- **Ring-3 demo (6 initial processes, 7 with fork child):**
  - PID 1: bad-pointer/number/fd rejection, pipe + fork + exec child PID 7,
    pipe and message-queue receive, waitpid status 7, then SSE/AVX steps.
  - PID 2: SSE/AVX steps and yield.
  - PID 3: writes to RX code page, faults with vector 14 error 0x7.
  - PID 4: executes NX stack, faults with vector 14 error 0x15.
  - PID 5: blocks in console `read`, echoes typed `hi` (`read=ok line=hi`).
  - PID 6: `brk` growth + guard rejection, `setprio` 8/0, 5-tick sleep.
  - Child PID 7: static ELF64 program; logs `exec=ok`, writes `hello-pipe` to
    fd 4, sends `hello-msg` on key 1, exits status 7.
- **Observed final-run values:** PMM tracked 63,944 pages (249 MiB); boot free
  63,663 pages; 281 pages used at PMM report, 313 including the 128 KiB heap;
  after demo and shell reap 63,631 pages free (313 used). 10 step reports, 9 PID
  transitions, step ticks 593–820. 7 spawned, 5 exited, 2 faults.
- **Documentation and evidence:** this file, README, ARCHITECTURE, BUILD,
  SYSCALLS, SECURITY, HARDWARE_COMPATIBILITY, ROADMAP, fresh
  `documentation/test-evidence/boot-test-results.json` and
  `serial-0.3.0.log`, and five fresh screendumps.

## Not built or not verified in 0.3.0 (honest gaps)

The 0.3.0 roadmap also listed platform and advanced hardening items. These are
**not** implemented or not verified, so 0.3.0 is not a complete closure of every
roadmap bullet:

- **Kernel stack and IST guard pages:** not implemented. User stacks have a
  guard page, and `brk` stops before the stack guard, but kernel stacks and the
  IST stack are still contiguous mapped memory.
- **KASLR / ASLR / kernel W^X:** not implemented. The kernel is linked at
  `0x100000` and identity-mapped with 2 MiB pages; no kernel text/rodata/data
  permission split or randomization.
- **APIC / IOAPIC / LAPIC timer / ACPI MADT / SMP:** not implemented. The kernel
  still uses the 8259 PIC and PIT on the single bootstrap CPU. Only the ACPI RSDP
  pointer is saved; no MADT/MCFG/AML parsing.
- **AVX-512 / XSAVE compaction / other XCR0 states:** not enabled or saved.
- **FXSAVE fallback runtime path:** implemented but not exercised because the
  KVM host supports XSAVE/AVX.
- **General kernel-thread API:** only the built-in idle and kworker tasks exist;
  no API to create arbitrary kernel threads.
- **Locking model for SMP:** single-CPU interrupt-disable critical sections are
  used; there are no spinlocks or SMP-safe structures.
- **Shared memory IPC:** not implemented (pipes and message queues are built).
- **Signals, timeouts, nonblocking/line-edited console input, fd duplication,
  `open`/file backing:** not implemented. `close` only closes pipe descriptors.
- **`exec` breadth:** only embedded program id 1 is supported; no path-based
  filesystem, arguments/environment, dynamic linking, or YEF loader in OS.
- **Fork copy semantics:** full eager copy of user pages, no copy-on-write.
- **Fuzzing:** only deterministic malformed-ELF header checks and negative
  syscall tests; no continuous fuzzer.
- **Framebuffer cache attributes:** framebuffer remains in the 2 MiB identity
  mapping without special PAT/cache setup.
- **Hardware:** QEMU + OVMF with KVM only. TCG, AMD CPUs, other firmware, and
  physical PCs are unverified. Secure Boot/signing is not implemented.
- **Product layers:** YeeYee Desktop, YeeYeeFS, in-OS YEF loader, Defender,
  Bridge, Store, installer, recovery environment, networking, USB/storage
  drivers are not started.

## Reproducible build

`make clean && make image yef` was run twice on 2026-12-27 with
`SOURCE_DATE_EPOCH=1767225600`; both builds produced identical hashes for
`kernel.elf`, `efiboot.img`, the ISO, `demo.bin`, `child.elf`, `BOOTX64.EFI`,
and `yef`. The tested ISO was built by a clean build and matches those hashes.

## Version and publishing status

- YeeYeeOS version is **0.3.0** in `Makefile`, `kernel.h`, bootloader, boot
  configuration, UI header/footer, shell `about`, and docs.
- YeeYee AI remains **0.2.0** in `YeeYeeAI/`.
- This 0.3.0 work is committed locally on branch
  `freebuff/8207515a5ea64b463d6ad46a`; nothing is pushed by this step.
- Prior local commits: `c794a26` (XSAVE/AVX), `c9ee068` (CPU-state hardening +
  blocking read), `c3cb8e2` (YeeYee AI 0.2.0), `04dae96` (hardware discovery),
  `5638370` (OS 0.2.0), `5069b76` (OS 0.1.0).
