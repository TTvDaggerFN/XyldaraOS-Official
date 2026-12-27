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
| `make test` (QEMU + OVMF + KVM, 1280x800) | **PASS — 48/48 boot checks in 15.12 s; 5/5 APIC checks in 5.77 s; 5/5 SMP-groundwork checks in 5.56 s (`-smp 2`); 10/10 hardening checks in 36.43 s** | [boot-test-results.json](documentation/test-evidence/boot-test-results.json), [apic-test-results.json](documentation/test-evidence/apic-test-results.json), [percpu-test-results.json](documentation/test-evidence/percpu-test-results.json), [hardening-test-results.json](documentation/test-evidence/hardening-test-results.json) |
| Serial logs | Confirmed in final run; workspace artifacts ignored by `*.log` | `documentation/test-evidence/serial-0.3.0.log`, `documentation/test-evidence/apic-serial-0.3.0.log`, `documentation/test-evidence/percpu-serial-0.3.0.log`, `documentation/test-evidence/hardening-serial-0.3.0.log` |
| Build reproducibility | **PASS — two clean builds and the tested image have identical SHA-256 hashes** | Clean build 1, clean build 2, and tested ISO compared on 2026-12-27; hashes below |
| Host YEF tool tests | **PASS — 17/17** (from the previous step; YEF tool unchanged) | `tests/yef_test.py` |
| QEMU/OVMF with KVM | Verified | Boot test, shell, scheduler, fork/exec, IPC, faults, panic |
| QEMU TCG (no KVM) | **Not tested for 0.3.0** | 0.3.0 evidence uses KVM |
| Physical UEFI PC | **Not tested** | No physical hardware was available |

The boot test covers: UEFI splash and screendump, BOOT_OK version 0.3.0,
BootInfo/PMM/heap/system-timer/CPU-state checks, ELF64 malformed-header self-test,
scheduler priority-aging self-test, IPC init, stack canary active, spinlock and
per-CPU boot self-tests, hardware inventory, idle/kworker threads,
keyboard/shell commands (`help`, `mem`, `echo`, `status`, `hw`, `sched`), the ring-3 demo (10 steps, 9 PID transitions, SSE/AVX
preservation), pointer/number/descriptor rejection, blocking console read,
fork/exec of a static ELF64 child, pipe and message-queue IPC, waitpid with exit
status 7, `brk` growth and guard rejection, `setprio`, `sleep`, RX/NX fault
isolation, shell resume after the demo, and the UD2 panic path.

The APIC suite (`tests/apic_test.py`) boots one fresh QEMU session and checks five
results: `YEEYEEOS_ACPI` reports MADT `0xfb78000` via XSDT `0xfb7d0e8` with 1
enabled CPU, BSP APIC 0, LAPIC `0xfee00000`, 1 IOAPIC `0xfec00000`, and 5 IRQ
overrides; `YEEYEEOS_INTERRUPTS` reports `mode=apic timer=lapic hz=100
vector=32 keyboard_gsi=1 keyboard_vector=33`; the `apic` shell command reports
3,147,065 LAPIC calibration counts over 5 PIT ticks (629,413 counts/tick at
100 Hz); the `ticks` command advances 121 → 185 (64 ticks, hz=100) between two
reads; and `status` reports `interrupts: mode=apic timer=lapic`. Evidence: 5/5
checks in 5.77 s.

The SMP-groundwork suite (`tests/percpu_test.py`) boots one fresh QEMU q35
session with `-smp 2` and checks five results: the per-CPU and spinlock boot
self-tests pass; `YEEYEEOS_SPINLOCK_CONTENTION` shows real timer-IRQ contention
(`busy=1 acquired=1 checks=2`, meaning trylock failed once while the lock was
held and succeeded once after release); `percpu` reports `present=2 online=1
max=16` with GS base `0x12d2c0`, CPU0 (APIC 0) online, and CPU1 (APIC 1)
offline with zero counters; the BSP IRQ count advances (103 → 190) while CPU1
stays at zero IRQs and switches; and `status` prints `cpu: 1 online of 2 per-CPU
slot(s)`. Evidence: 5/5 checks in 5.56 s, `percpu-test-results.json`, and local
`percpu-serial-0.3.0.log`.

The hardening suite (`tests/hardening_test.py`) boots one status session and
seven fault-injection sessions. It checks the boot hardening self-test, the
`hardening` status output, and panics for: writes to the shell stack guard
(CR2 `0x172000`), IST1 guard (`0x11b000`), and allocated user kernel-stack
guard (`0xa9c000`) (#PF error `0x2`); writes to RX text (`0x100000`) and R/NX
rodata (`0x114000`) (error `0x3`); execution of RW/NX kernel data (`0x12d5d0`,
error `0x11`); and a real local-buffer overflow caught by `__stack_chk_fail`
(`kernel stack canary corrupted`). Evidence: 10/10 checks in 36.43 s.

## Build artifacts and hashes (tested release)

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `build/kernel.elf` | 128,976 | `74f7c3d32f587aa4af09c9f6c908e57657c765bb77f6d8bac392dfb84d0f1042` |
| `build/efiboot.img` | 4,194,304 | `16b17b47da603afe82fb8d483128087ac97dcd91a31d5eb3a708d8d8c5849424` |
| `build/YeeYeeOS-0.3.0-devpreview-x86_64.iso` | 4,571,136 | `52c0da5523ac60b84c44ef716513dc2bf66c11e7e5379045258a1644e8ea3928` |
| `build/user/demo.bin` | 3,864 | `cf621e9fcb8537f9759c63e4da6a546bfd07ed1abbe73efe3f83a2ffcb265b66` |
| `build/user/child.elf` | 5,104 | `4d5c87ae926bb2872d3892fe18159312bdb0ef6a3c9003f7df72e232e3fa471e` |
| `build/BOOTX64.EFI` | 23,161 | `8c887489d077667a64896c6b16d5a0dd2a07e4f7f35937d464f48bb85e0ac80f` |
| `build/yef` | 34,112 | `5eaf8fa31851eb5c1653dc5cbfaf60ba0d223021a2f0d28dba8482d237f7d11b` |

## What is implemented and verified in 0.3.0

- **Boot and kernel foundation (from 0.1.0/0.2.0):** UEFI loader, versioned
  BootInfo, private 4 GiB identity page tables (now split into 4 KiB pages with
  W^X), PMM, 128 KiB kernel heap, GDT/TSS with guarded IST1, IDT, ACPI MADT
  parser, 100 Hz LAPIC timer, IOAPIC keyboard route, 8259 PIC/PIT fallback,
  PS/2 keyboard, COM1 serial, framebuffer, panic screen, read-only PCI
  inventory and `hw`.
- **Platform interrupts (`kernel/drivers/acpi.c`, `apic.c`):** the parser checks
  RSDP/RSDT/XSDT/MADT signatures and checksums, validates table lengths against
  the 4 GiB identity map, and records enabled CPUs, BSP APIC ID, LAPIC base
  (including the type-5 override), IOAPICs, and IRQ source overrides. The LAPIC
  timer is calibrated against five PIT ticks while the legacy PIC is still
  active and LINT0 remains ExtINT. After calibration the kernel routes IOAPIC
  GSI1 to vector 33 for the PS/2 keyboard, masks the 8259 PIC, and runs the
  periodic LAPIC timer at 100 Hz on vector 32; the `apic` shell command reports
  the state. Startup, calibration, or a three-tick post-switch check failure
  falls back to PIC/PIT. Observed: MADT `0xfb78000` via XSDT `0xfb7d0e8`, 1
  enabled CPU, 1 IOAPIC at `0xfec00000` (GSI base 0), 5 IRQ overrides, LAPIC
  `0xfee00000`; 3,147,065 counts over 5 PIT ticks → 629,413 counts/tick; system
  ticks 121 → 185 between two `ticks` reads at 100 Hz. Single bootstrap CPU
  only; SMP is not started (MADT CPU slots are prepared offline; see below).
- **SMP groundwork (`kernel/core/spinlock.c`, `percpu.c`):** test-and-set
  spinlocks use `xchgl` with pause backoff, `spin_trylock`, owner CPU ID
  diagnostics, and `spin_lock_irqsave`/`spin_unlock_irqrestore`; the 100 Hz tick
  counter is protected by `g_tick_lock` (`timer_tick` spin_lock, `pit_ticks`
  irqsave). On the bootstrap CPU, a timer-IRQ probe observes real contention
  (trylock fails while held, succeeds after release), verified at boot. Per-CPU
  state (`CpuState`, 48 bytes, 16 slots, 64-byte aligned) is reached through
  `IA32_GS_BASE`; offset 0 is a self pointer and `percpu_current()` reads
  `%gs:0`. Fields record kernel stack top, IRQ count (incremented on every
  vector < 48 in `isr_dispatch`), context switches and stack top (updated in
  `switch_to`), CPU/APIC IDs, and present/online flags.
  `percpu_register_madt_cpus()` registers stored MADT APIC IDs as slots with
  only CPU0 online. Boot self-tests check the GS self-pointer, BSP fields,
  duplicate prepare, a synthetic offline slot lifecycle, trylock failure, IF
  save/restore, and timer-IRQ contention; they emit
  `YEEYEEOS_PERCPU_SELFTEST`, `YEEYEEOS_SPINLOCK_SELFTEST`, and
  `YEEYEEOS_SPINLOCK_CONTENTION`. Shell `percpu` prints slots (with markers
  `YEEYEEOS_PERCPU`/`YEEYEEOS_PERCPU_CPU`), and `status` adds the online/slot
  count. **Limits:** only the bootstrap CPU runs; application processors are not
  started, kernel structures other than the tick counter are not yet SMP-safe,
  and the kernel reserves GS base in ring 0 and ring 3 (no `swapgs`; user GS/TLS
  is unsupported).
- **CPU state and isolation:** CPUID-gated FXSR/SSE, XSAVE/AVX, SMEP and SMAP.
  The tested host reports `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on
  avx=on`. CR4.OSXSAVE and XCR0 = x87|SSE|AVX are enabled (AVX-512 stays off).
  Each task has a 64-byte-aligned 4096-byte XSAVE area, initialized clean and
  switched with XSAVE64/XRSTOR64 (FXSAVE/FXRSTOR fallback). XMM0/XMM1 and YMM2
  survive preemption and yield (`sse=ok`, `avx=ok`).
- **Stack protection:** the kernel is built with `-fstack-protector-strong` and
  `-mstack-protector-guard=global`. `arch.S` seeds `__stack_chk_guard` from
  RDTSC before the first C frame; `__stack_chk_fail` panics with
  `kernel stack canary corrupted`. A fault-injection probe overflows a real
  16-byte local buffer; `YEEYEEOS_STACK_GUARD_FAIL` and the canary panic are
  verified in a fresh QEMU boot.
- **Kernel memory hardening:** the shared identity map is split into 4 KiB
  pages for the whole 4 GiB (2,048 page-table pages, 8 MiB). `.text` is RX,
  `.rodata` is read-only NX, and `.data`/`.bss` plus all other supervisor RAM is
  RW/NX; CR0.WP is always set and EFER.NXE is active on the tested host.
  Unmapped 4 KiB guard pages sit below the shell stack (64 KiB), idle and
  kworker stacks (16 KiB each), IST1 stack (4 KiB), and each dynamically
  allocated 16 KiB user kernel stack (one extra page; guard PTE restored before
  PMM free). Boot logs `YEEYEEOS_HARDENING_SELFTEST result=PASS`. Shell commands
  `hardening` (status) and `fault <stack|ist|kstack|text|rodata|nx|canary>`
  (QA) are present. Fault cases in the final run: shell guard CR2 `0x172000`,
  IST1 guard `0x11b000`, allocated kstack guard `0xa9c000` (error `0x2`);
  text `0x100000` and rodata `0x114000` (error `0x3`); NX data `0x12d5d0`
  (error `0x11`); canary overflow → `YEEYEEOS_STACK_GUARD_FAIL` + software
  panic. The allocated kstack guard address is dynamic and varies by boot.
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
  states; the 100 Hz system tick wakes sleepers (`sleep(ticks)`) via the LAPIC
  timer (or PIT fallback); a dedicated idle task runs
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
- **Observed final-run values:** PMM tracked 63,944 pages (249 MiB); 63,653
  pages free at PMM report (291 used, including 8 more kernel-image pages).
  The W^X split allocates 2,048 page-table pages and the 128 KiB heap uses 32
  pages; after demo and shell reap 61,573 pages are free (2,371 used). 10 step
  reports, 9 PID transitions, step ticks 608–835. 7 spawned, 5 exited, 2
  faults, kworker loops=11. APIC suite: 5/5 checks. SMP-groundwork suite: 5/5
  checks (`-smp 2`: present=2, online=1, GS base `0x12d2c0`, CPU0 irqs 103 →
  190, switches=35, CPU1 offline; spinlock contention busy=1, acquired=1,
  checks=2). Hardening suite: 10/10 checks; `hardening` reports text=RX,
  rodata=R-NX, data=RW-NX, nx=active, and all guards unmapped.
- **Documentation and evidence:** this file, README, ARCHITECTURE, BUILD,
  SYSCALLS, SECURITY, HARDWARE_COMPATIBILITY, ROADMAP, fresh
  `documentation/test-evidence/boot-test-results.json`,
  `apic-test-results.json`, `percpu-test-results.json`,
  `hardening-test-results.json`, local serial logs, and five fresh screendumps.

## Not built or not verified in 0.3.0 (honest gaps)

The 0.3.0 roadmap also listed platform and other advanced items. Kernel stack
and IST guard pages, kernel W^X, the guard/W^X/canary fault-injection tests,
ACPI MADT parsing, the LAPIC timer, IOAPIC keyboard routing, and SMP groundwork
(spinlocks, GS-based per-CPU state, offline MADT CPU slots) are now implemented
and verified. The items below are **not** implemented or not verified, so 0.3.0
is not a complete closure of every roadmap bullet:

- **KASLR / ASLR, huge-page identity mappings, demand paging, swap:** not
  implemented. The kernel is linked at fixed `0x100000`; the 4 GiB identity map
  uses 4 KiB pages after hardening (2,048 page-table pages, 8 MiB).
- **W^X without CPU NX:** CR0.WP always blocks writes to RX text and read-only
  rodata, but on a CPU without NX support the NX bit cannot make data pages
  non-executable. The tested KVM host has NX active.
- **SMP application-processor startup, x2APIC, MSI, multi-IOAPIC routing, ACPI
  AML/MCFG:** not implemented. The kernel runs on the single bootstrap CPU.
  Spinlocks and GS-based per-CPU state exist as tested groundwork: MADT parsing
  records enabled CPU APIC IDs (up to 16; 1 in the boot/APIC tests, 2 with
  `-smp 2` in the SMP-groundwork test) and reserves offline slots, and the tick
  counter is spinlock-protected. There is no INIT/SIPI AP startup, AP boot
  trampoline, AP scheduler, per-AP TSS/GDT/IDT/stack, or `swapgs`; user-mode
  GS/TLS is unsupported. Most kernel subsystems still use single-CPU
  interrupt-disable critical sections and are not SMP-safe. Only one IOAPIC
  and the GSI1 keyboard route are used. The LAPIC runs in xAPIC MMIO mode with
  x2APIC disabled. ACPI AML (DSDT/SSDT), MCFG/PCIe ECAM, and power management
  are not parsed.
- **AVX-512 / XSAVE compaction / other XCR0 states:** not enabled or saved.
- **FXSAVE fallback runtime path:** implemented but not exercised because the
  KVM host supports XSAVE/AVX.
- **General kernel-thread API:** only the built-in idle and kworker tasks exist;
  no API to create arbitrary kernel threads.
- **Locking model for SMP:** real test-and-set spinlocks exist and protect the
  100 Hz tick counter, with IRQ-safe variants and a boot-verified contention
  probe. Most kernel data structures (scheduler, heap, VMM, IPC, keyboard queue)
  still rely on single-CPU interrupt-disable critical sections and are not yet
  SMP-safe. No AP is started, so true cross-CPU lock and memory-ordering
  behavior is unverified; the IRQ contention check exercises one CPU only.
- **Shared memory IPC:** not implemented (pipes and message queues are built).
- **Signals, timeouts, nonblocking/line-edited console input, fd duplication,
  `open`/file backing:** not implemented. `close` only closes pipe descriptors.
- **`exec` breadth:** only embedded program id 1 is supported; no path-based
  filesystem, arguments/environment, dynamic linking, or YEF loader in OS.
- **Fork copy semantics:** full eager copy of user pages, no copy-on-write.
- **Fuzzing / fault-injection breadth:** deterministic malformed-ELF header
  checks, negative syscall tests, and the hardening guard/W^X/canary fault
  tests exist; there is no continuous fuzzer, and allocation rollback paths are
  not fault-injected.
- **Framebuffer cache attributes:** framebuffer remains in the supervisor RW/NX
  4 KiB identity mapping without special PAT/cache setup.
- **Hardware:** QEMU + OVMF with KVM only. TCG, AMD CPUs, other firmware, and
  physical PCs are unverified. Secure Boot/signing is not implemented.
- **Product layers:** YeeYee Desktop, YeeYeeFS, in-OS YEF loader, Defender,
  Bridge, Store, installer, recovery environment, networking, USB/storage
  drivers are not started.

## Reproducible build

`make clean && make image yef` was run twice on 2026-12-27 with
`SOURCE_DATE_EPOCH=1767225600` after the SMP-groundwork changes. Both clean
builds and the tested ISO produced identical hashes for `kernel.elf`,
`efiboot.img`, the ISO, `demo.bin`, `child.elf`, `BOOTX64.EFI`, and `yef`
(work hashes are in the table above).

## Version and publishing status

- YeeYeeOS version is **0.3.0** in `Makefile`, `kernel.h`, bootloader, boot
  configuration, UI header/footer, shell `about`, and docs.
- YeeYee AI remains **0.2.0** in `YeeYeeAI/`.
- The 0.3.0 release is commit `584540d` on branch
  `freebuff/8207515a5ea64b463d6ad46a`; the kernel-hardening update is published
  on `main` (`4625390`) of the public repository
  [TTvDaggerFN/YeeYeeOS](https://github.com/TTvDaggerFN/YeeYeeOS). The ACPI
  MADT/LAPIC/IOAPIC increment (`95d3de5`) follows it, and the SMP-groundwork
  increment is published on `main` on the same branch.
- Prior local commits: `c794a26` (XSAVE/AVX), `c9ee068` (CPU-state hardening +
  blocking read), `c3cb8e2` (YeeYee AI 0.2.0), `04dae96` (hardware discovery),
  `5638370` (OS 0.2.0), `5069b76` (OS 0.1.0).
