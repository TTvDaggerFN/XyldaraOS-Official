# YeeYeeOS Project Status

**Last verified:** 2026-12-27 (QEMU 8.2.2 + OVMF 2024.02, KVM)
**Current milestone:** 0.2.0 Developer Preview — kernel expansion: ring-3 user mode, syscalls, processes, preemptive scheduler; plus post-0.2.0 increments for hardware discovery, CPU-state hardening, blocking console input (`read`, scheduler wait/wake, `copy_to_user`), and XSAVE/AVX state switching
**Previous milestone:** 0.1.0 Developer Preview — bootable foundation (local commit `5069b76`)

This page reports what was built and observed, not what is planned. For plans, see
[documentation/ROADMAP.md](documentation/ROADMAP.md).

## Related product: YeeYee AI 0.2.0

YeeYee AI is a separate product in [YeeYeeAI/](YeeYeeAI/README.md). Its 0.2.0
increment adds an opt-in OpenAI-compatible cloud provider, `local-only` / `auto`
/ `cloud-preferred` routing, a deterministic capability-limit guard, and a black/
gold/white web UI. On the development host, 90 unit tests pass, 7/7 live local
tests pass against a freshly started managed llama.cpp server with the pinned
Qwen2.5-0.5B-Instruct Q4_K_M model (45.9 s), `yyai doctor` passes 10/10, and the
local web UI was exercised in a real browser at 1024x768. The cloud provider is
verified only against a local stub server; no live external cloud endpoint,
OS keychain storage, consent dialog, complexity/cost routing, or in-UI model or
mode switching exists yet. Persistent memory, voice, file/document intelligence,
image generation, YeeYee AutoPilot/Driver Scout, and OS control are also **not**
built. The exact logo image supplied in the design request was not available as
a workspace file; the UI uses an original gold/white circular Y emblem. YeeYee AI
currently runs as a normal user-space process; it is not yet a YeeYeeOS service.
Evidence: [YeeYeeAI/docs/TEST_EVIDENCE.md](YeeYeeAI/docs/TEST_EVIDENCE.md)
and [YeeYeeAI/docs/IMPLEMENTATION_CHECKLIST.md](YeeYeeAI/docs/IMPLEMENTATION_CHECKLIST.md).

## Verification summary

| Check | Result | Evidence |
| --- | --- | --- |
| Clean build twice, compare hashes | **PASS** — all artifacts identical | Reproducible rebuild on 2026-12-27 |
| `make test` (QEMU + OVMF + KVM, 1280x800) | **PASS — 36/36 checks in 14.72 s** | [boot-test-results.json](documentation/test-evidence/boot-test-results.json) |
| Hardware discovery | **PASS — 5 PCI devices listed at boot and by `hw`** | `YEEYEEOS_HW_*` / `YEEYEEOS_PCI` in [serial-0.2.0.log](documentation/test-evidence/serial-0.2.0.log) |
| CPU-state hardening | **PASS — `fpu=xsave sse=on smep=on smap=on avx=on`; `pid=1,2 sse=ok avx=ok`** | `YEEYEEOS_CPU_STATE` and `YEEYEEOS_USER pid=<1\|2> sse=ok` / `avx=ok` in [serial-0.2.0.log](documentation/test-evidence/serial-0.2.0.log) |
| Blocking console input | **PASS — PID 5 blocked, keyboard IRQ woke it, `read=ok line=hi`** | `YEEYEEOS_TASK_BLOCK`/`WAKE`, `read=ok`, and `PROC_EXIT pid=5 status=0` in [serial-0.2.0.log](documentation/test-evidence/serial-0.2.0.log) |
| `make test-yef` | **PASS — 17/17 checks** | [yef-test-results.json](documentation/test-evidence/yef-test-results.json) |
| Screendump review | **PASS** — 5 real QEMU screendumps reviewed | [documentation/screenshots/](documentation/screenshots) |
| Ring-3 demo serial log | Confirmed in final run | [serial-0.2.0.log](documentation/test-evidence/serial-0.2.0.log) |

Final boot test checks cover: UEFI splash and screendump, BOOT_OK version 0.2.0
and 1280x800, BootInfo handoff, private page tables, CPUID, PMM self-test, heap
self-test, PIT interrupts, config load, TSS/syscall/scheduler initialisation,
CPU-state hardening (`YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on`),
boot hardware inventory markers (CPU, RAM, framebuffer, RSDP, PCI devices),
console screendump, keyboard input and shell `help`, `mem`, `echo`, `status`,
`hw` hardware inventory, shell screendump, ring-3 demo completion, user syscalls,
timer preemption, syscall validation (`badptr`, `badcall`, `badread`), blocking
console `read` (`TASK_BLOCK`/`TASK_WAKE`, keyboard IRQ wake, `read=ok line=hi`,
`copy_to_user`), RX and NX fault isolation, XSAVE/XRSTOR SSE and AVX YMM
preservation (`sse=ok`, `avx=ok`), clean exits for PIDs 1, 2, and 5 after
sibling faults, process
screendump, shell resume, and the #UD panic path with screendump.

## Artifacts (reproducible build)

Two clean builds with `SOURCE_DATE_EPOCH=1767225600` produced the same SHA-256
values for every artifact:

| Artifact | Size | SHA-256 |
| --- | ---: | --- |
| `build/BOOTX64.EFI` | 23,161 | `c22a159316d9ec887ed882d903d4e35b4a5dec3ebf059648154bb8be6d19e77e` |
| `build/kernel.elf` | 87,320 | `dea4db89dc5d5ecc8df0dc10e30565300fdf77fcd7833ac9cfe05938ea49a875` |
| `build/efiboot.img` | 4,194,304 | `7abe683d93f600a3915d8f1fa90d6a901bd4f4b68242d9550bc8845f19a20592` |
| `build/YeeYeeOS-0.2.0-devpreview-x86_64.iso` | 4,571,136 | `ea3fa6cbf04d93c74ef5b59836e6fe5c065cbb0b41b586f05a83d811972af7ab` |
| `build/user/demo.bin` | 2,353 | `d1980f73e1786d1590c5e929a4b351405713c73046e6ce5fd4761e8ec59de0d6` |
| `build/yef` (tool 0.1.0) | 34,112 | `5eaf8fa31851eb5c1653dc5cbfaf60ba0d223021a2f0d28dba8482d237f7d11b` |

The build logs contain no compiler or linker warnings after adding
`-Wl,-z,noexecstack` to the kernel link flags.

## What changed since 0.1.0

- **User mode and address spaces**: `vmm_create_user_address_space`,
  `vmm_destroy_user_address_space`, `vmm_map_page`, and `vmm_user_range_ok`.
  Each user process has a PML4 that shares the supervisor-only 4 GiB kernel
  identity map and adds a private user region at `0x0000008000000000` (512 GiB).
  Code pages are RX, stack pages are RW/NX, and a guard page below the stack is
  left unmapped. The demo image is 2,353 bytes; its code page starts at
  `0x8000000000`, and the stack sits just below `0x8000200000`.
- **GDT, TSS, and CPU features** (`kernel/arch/x86_64/gdt.c`, `cpu.c`): new GDT
  selectors, 64-bit TSS, `ltr`, RSP0 per task, IST1 for vector 8, EFER.NXE, and
  CR0.WP. `cpu_has_nx()` and `cpu_has_syscall()` gate the 0.2.0 features.
- **Syscalls** (`kernel/syscalls/`): `SYSCALL`/`SYSRET` MSR setup, assembly
  entry/exit, dispatcher, the five 0.2.0 calls in `shared/yee_syscall.h`, and
  `read` added by the later console-input increment (six total).
- **Scheduler** (`kernel/scheduler/`): a task table with 8 slots (task 0 is the
  kernel shell, up to 7 user processes), spawn/exit/fault/reap paths, assembly
  context switch, first-entry `iretq` into ring 3, and PIT-driven preemption of
  ring-3 code with a 2-tick (20 ms) round-robin slice.
- **User demo** (`user/demo.c`, `user/linker.ld`): freestanding ring-3 program
  linked at `0x8000000000`, built with `-mcmodel=large -mno-sse -mno-mmx` and
  no writable sections; embedded into the kernel as a flat binary object.
- **Shell and UI**: `user` command, ring-3/syscall readiness log lines, version
  strings and titles updated to 0.2.0, sidebar ring-3 status line.
- **Post-0.2.0 hardware discovery increment (committed in `04dae96`):** `kernel/drivers/pci.c`
  scans legacy PCI configuration space through ports `0xCF8`/`0xCFC` at boot and
  stores up to 64 functions (bus, slot, function, vendor/device ID, class).
  `kernel/core/hw.c` emits `YEEYEEOS_HW_*` / `YEEYEEOS_PCI` serial markers and
  drives the new `hw` shell command, which prints CPU, RAM, framebuffer, RSDP,
  and PCI inventory. In QEMU q35 the scan found 5 devices: host bridge, stdvga,
  ISA bridge, SATA controller, and SMBus controller. This is read-only inventory
  only: no BAR assignment, MMIO mapping, bus mastering, interrupts, or drivers.
- **Post-0.2.0 CPU-state hardening increment (committed in `c9ee068`):** `kernel/arch/x86_64/cpu.c`
  reads CPUID leaf 1/7, clears CR0.EM/TS and sets MP, enables CR4.OSFXSR and
  OSXMMEXCPT (FXSAVE/SSE), and sets CR4.SMEP and CR4.SMAP when CPUID reports
  them. `kernel/scheduler/sched.c` keeps one 16-byte-aligned 512-byte FXSAVE
  area per task, resets a clean image on spawn, and saves/restores x87/SSE
  state on every task switch. `kernel/arch/x86_64/uaccess.c` adds checked
  `copy_from_user`/`copy_to_user` helpers that validate the user range and open
  a `stac`/`clac` window when SMAP is active; `sys_write` now uses
  `copy_from_user`. The ring-3 demo holds distinct XMM0/XMM1 values across
  timer preemption and yield and logs `sse=ok`, and the boot log reports
  `YEEYEEOS_CPU_STATE fpu=fxsave sse=on smep=on smap=on`. This partially
  completes roadmap 0.3.0 item 4; XSAVE/AVX state, kernel-stack guard pages,
  canaries, and KASLR remain undone.
- **Post-0.2.0 XSAVE/AVX increment (uncommitted):** `cpu.c` detects CPUID leaf 1
  XSAVE/AVX and checks leaf 0xD for XCR0 support of x87, SSE, and AVX. On the
  tested host it sets CR4.OSXSAVE and XCR0 = 0x7 (AVX-512 left disabled).
  `sched.c` uses 4096-byte, 64-byte-aligned XSAVE areas with
  `xsave64`/`xrstor64` mask 0x7, initializes XSTATE_BV = 0x7 on spawn, and
  falls back to `fxsave64`/`fxrstor64` when XSAVE/AVX is unavailable. Boot log:
  `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on` and
  `[KERNEL] CPU isolation: XSAVE=on FXSAVE=on AVX=on SMEP=on SMAP=on`;
  the `cpu` command reports XSAVE+AVX. The demo uses YMM2 for distinct 256-bit
  values in PIDs 1 and 2 (`avx=ok`; `avx=skip` if AVX is not active) and keeps
  SSE on XMM0/XMM1. The boot test adds an AVX preservation check (36/36).
  AVX-512, XSAVEC/XSAVEOPT compaction, and the FXSAVE fallback runtime path are
  not exercised on this KVM host.
- **Post-0.2.0 blocking console-input increment (committed in `c9ee068`):** `shared/yee_syscall.h`
  adds `YEE_SYS_READ` (5). `sys_read` accepts fd 0 and at most 64 bytes, checks
  the user destination as writable before blocking, and copies the result with
  `copy_to_user` (so both checked copy helpers are now exercised). When the
  keyboard queue is empty, `sched_block_on_console()` puts the task in
  `TASK_BLOCKED_CONSOLE` and switches away; the shell task resumes as an idle
  waiter (`sti; hlt`) when only blocked readers remain. `keyboard_push()` calls
  `sched_console_input()` from the keyboard IRQ to mark blocked readers ready;
  `keyboard_getchar` now disables interrupts around dequeue. The demo gains PID
  5 (`user-read`), which logs `read-wait`, blocks in one-byte reads, echoes the
  typed line as `read=ok line=hi`, and exits 0; the test types through QEMU
  `sendkey`. Markers: `YEEYEEOS_TASK_BLOCK`, `YEEYEEOS_TASK_WAKE`, `read-wait`,
  `read=ok`. This starts roadmap 0.3.0 scheduler/process work; read timeouts,
  nonblocking I/O, line editing, and general wait channels remain undone.
- **Tests**: `tests/boot_test.py` now has 36 checks and exercises the hardware
  inventory, CPU-state hardening, XSAVE/AVX preservation, blocking console
  `read`, and the five-process demo.
- **Version bump** from 0.1.0 to 0.2.0 in kernel, bootloader, config, script,
  Makefile, and UI text. The YEF host tool and YEF spec version remain 0.1.0.

## Feature status

| Area | Status | Notes / limits |
| --- | --- | --- |
| UEFI bootloader + handoff | **Works** | Custom PE32+ loader, FAT12 El Torito ISO, GOP splash, BootInfo v1. Verified only under QEMU/OVMF. Unsigned; no Secure Boot. |
| Kernel core and console UI | **Works** | Kernel log, panic report, 1280x800 console, PS/2 keyboard, shell. |
| Physical memory + kernel heap | **Works** | 249 MiB low-4 GiB RAM tracked (63,944 pages; boot free 63,681). 128 KiB heap; self-tests pass. After the demo and reap, 63,649 pages are free, matching the post-heap baseline. |
| Ring-3 user mode + VMM | **Works (demo scope)** | Five processes in the demo; valid syscalls, bad pointers, unknown syscall, blocking console read, RX write, NX execution, SSE and AVX preservation (`sse=ok` and `avx=ok` for PIDs 1 and 2), and three clean exits observed. User programs come only from the single embedded image; no ELF/YEF loader. |
| System calls | **Works (6 calls)** | `exit`, `write`, `read`, `yield`, `getpid`, `ticks`. `write` is limited to 256 bytes and copies through checked `copy_from_user`; `read(0, ...)` is limited to 64 bytes, blocks for keyboard input, and copies through checked `copy_to_user` (`stac`/`clac` when SMAP is active). No file descriptor table, `mmap`, `open`, or `fork`. |
| CPU state and isolation | **Works (tested KVM host)** | Per-task 4096-byte, 64-byte-aligned areas use XSAVE/XRSTOR (mask 0x7) for x87, SSE, and AVX YMM0-15 when active, with FXSAVE/FXRSTOR fallback; clean state on spawn; CR0.EM/TS cleared, CR0.MP set; CR4.OSFXSR/OSXMMEXCPT, OSXSAVE, SMEP, and SMAP enabled when supported; XCR0 = x87|SSE|AVX. Boot marker: `fpu=xsave sse=on smep=on smap=on avx=on`. No AVX-512, XSAVE compaction, guard pages, canaries, or KASLR. |
| TSS / IST | **Installed** | RSP0 updated on every user entry; IST1 stack prepared for double fault (vector 8); I/O bitmap base set past the TSS so ring-3 port I/O is denied. The double-fault path was not triggered in QA. |
| Preemptive scheduler | **Works (single CPU)** | Round-robin, 2-tick slice, 8 slots, PIT preempts ring-3 only. In the final run: 9 PID transitions across 10 step reports. Console readers block as `TASK_BLOCKED_CONSOLE` and wake on keyboard IRQ; the shell idles with interrupts enabled when only blocked readers remain. No priorities, general wait queues or timeouts, kernel preemption, kernel threads, or IPC. |
| User fault isolation | **Works** | RX write: `vector=14 ... error=0x7`; NX stack: `vector=14 ... error=0x15`; each kills only the faulting PID. Other exceptions from ring 3 also kill the current process. |
| Kernel fault handling | **Works** | UD2 in the shell triggers vector 6 panic and halts. IST1 double-fault delivery is untested. |
| Shell | **Works** | `user`, `help`, `echo`, `status`, `mem`, `hw` are in the automated test. `about`, `heap`, `cpu`, `fb`, `ticks`, `clear`, `reboot`, `halt`, `panic` exist but are not all automated. |
| Hardware discovery | **Works (inventory only)** | CPUID, RAM, framebuffer, ACPI RSDP pointer, and legacy PCI configuration mechanism #1 inventory (max 64 functions, QEMU q35: 5 found). No PCIe ECAM, BAR/MMIO assignment, MSI/MSI-X, ACPI AML, or device drivers. Only QEMU q35 has been tested. |
| YEF tool (0.1.0) | **Works** | 17/17 host tests. Create/inspect/verify/extract. No signature verification; signed images are refused. No in-OS loader. |
| Reproducible builds | **Works** | Two clean rebuilds matched. |
| Desktop, YeeYeeFS, YEF loader, Defender, Bridge, Store, installer, recovery, networking | **Not started** | Do not expect these in 0.2.0. |

### Observed demo evidence (final automated run)

```text
YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on avx=on
[KERNEL] CPU isolation: XSAVE=on FXSAVE=on AVX=on SMEP=on SMAP=on
...
YEEYEEOS_PROC_DEMO_START image=2353 bytes pids=1,2,3,4,5
[SYSCALL] pid=1 unknown syscall 99
YEEYEEOS_USER pid=1 badptr=rejected
YEEYEEOS_USER pid=1 badcall=rejected
YEEYEEOS_USER pid=1 badread=rejected
YEEYEEOS_USER pid=3 fault-test
YEEYEEOS_PROC_FAULT pid=3 vector=14 rip=0x8000000413 cr2=0x8000000000 error=0x7
YEEYEEOS_USER pid=4 nx-test
YEEYEEOS_PROC_FAULT pid=4 vector=14 rip=0x80001fff40 cr2=0x80001fff40 error=0x15
YEEYEEOS_USER pid=5 read-wait
YEEYEEOS_TASK_BLOCK pid=5 wait=console
YEEYEEOS_TASK_WAKE pid=5 wait=console
...
YEEYEEOS_USER pid=5 read=ok line=hi
YEEYEEOS_PROC_EXIT pid=5 status=0 ticks=510
YEEYEEOS_USER pid=1 step=0 tick=543
YEEYEEOS_USER pid=2 step=0 tick=544
...
YEEYEEOS_USER pid=1 sse=ok
YEEYEEOS_USER pid=1 avx=ok
YEEYEEOS_PROC_EXIT pid=1 status=0 ticks=769
YEEYEEOS_USER pid=2 sse=ok
YEEYEEOS_USER pid=2 avx=ok
YEEYEEOS_PROC_EXIT pid=2 status=0 ticks=770
YEEYEEOS_PROC_DONE spawned=5 exited=3 faults=2 free_pages=63649
```

The full log has three block/wake pairs, one per typed byte (`h`, `i`, Enter).
The boot log also confirms
`[KERNEL] TSS/IST, syscall MSRs and scheduler ready (syscall=yes nx=yes)`;
the prior PMM report showed 63,681 free pages before the heap and user demo.
After the shell reaps the five processes, the serial log shows the shell prompt
accepting `echo scheduler alive`, and the later `panic` test still panics with
vector 6.

## Known limitations in 0.2.0

**Process and scheduler limits**

- Single CPU only. There is no SMP, APIC, or per-CPU state; only the PIT (IRQ0)
  drives preemption.
- The timer preempts **only ring-3 code**. Kernel code (including the shell task
  and the syscall handler) runs to completion between explicit scheduling
  points. There is no kernel preemption and no locking beyond short
  interrupt-disable sections.
- Fixed round-robin with a 2-tick slice, no priorities, no fairness accounting,
  and no general kernel threads. The only blocking wait is console `read`:
  `TASK_BLOCKED_CONSOLE` tasks wake on keyboard IRQ; there are no timeouts,
  nonblocking reads, or general wait channels. Task 0 is the shell; user
  processes are run only by the `user` command, which blocks the shell until all
  five finish.
- At most 7 user processes (8 task slots). `sched_spawn_user` rejects further
  spawns. Address space and stacks are fixed at 2 MiB of user virtual space per
  process.
- No `fork`, `exec`, `waitpid`, signals, IPC, shared memory, or per-process file
  descriptors. Exit status is recorded and logged but not returned to a parent.
- `YEEYEEOS_PROC_DONE` counters (`spawned`, `exited`, `faults`) and PIDs are
  cumulative since boot. Running `user` a second time prints
  `spawned=10 exited=6 faults=4` and uses PIDs 6–10; the automated test runs
  `user` once per boot.
- Per-task state areas use XSAVE/XRSTOR when XSAVE+AVX are active (x87, SSE,
  and YMM0-15) and fall back to FXSAVE/FXRSTOR otherwise. The demo verifies XMM
  and YMM preservation across preemption and yield. AVX-512, XSAVE compaction,
  and other XCR0 state components are not enabled or saved. Kernel C code is
  still compiled with `-mno-sse -mno-mmx` and uses no FPU/SIMD.

**Memory and user-mode limits**

- User code is a single embedded flat binary (max 64 KiB enforced by the
  kernel). There is no ELF loader, YEF loader, relocations, shared libraries,
  or demand paging. The entire image must fit in its fixed user code region.
- No user heap, `brk`, `mmap`, stack growth, ASLR, COW, swap, or guard for
  arbitrary user pointers beyond page-table validation. User page fault handling
  never repairs a mapping; faults in ring 3 always terminate the process.
- The kernel identity map (low 4 GiB) is supervisor-only in user page tables
  but remains RWX in the kernel page tables. CR0.WP and EFER.NXE are enabled, so
  kernel writes to read-only pages fault and NX is enforced where supported.
- SMEP and SMAP are enabled when CPUID reports them (verified on the KVM test
  host; the boot marker reports the actual state). `copy_from_user` validates
  the range and wraps the copy in `stac`/`clac`; `sys_write` and `sys_read` use
  `copy_from_user`/`copy_to_user`. On a CPU without SMAP/SMEP those protections
  are absent. AVX-512 state is not saved, and the FXSAVE fallback path was not
  exercised in the final KVM run (the host supports XSAVE/AVX).
- No KASLR, stack canary, kernel-stack guard page, or CFI. PMM tracks only the
  low 4 GiB; RAM above 4 GiB is unused. The heap is a fixed 128 KiB region.

**Platform and security limits**

- QEMU/OVMF with 256 MiB RAM and a single CPU is the only tested platform.
  Physical PCs, other firmware, 4K/5K displays, HiDPI, and non-Intel CPUs are
  untested. ACPI is used only to locate the RSDP; no AML interpreter.
- No storage drivers, filesystem, network stack, USB, APIC, or power
  management. PCI support is a read-only legacy configuration-space inventory
  (mechanism #1, up to 64 functions); there is no PCIe ECAM, BAR/MMIO mapping,
  MSI/MSI-X, bus mastering, or device driver. `reboot` requests a platform reset
  through port `0xCF9` on QEMU q35; shutdown is a CPU halt.
- Boot chain is unsigned; no Secure Boot, TPM, measured boot, or update system.
- YEF signatures remain unimplemented; the in-OS loader does not exist.

**Interface limits**

- The shell is a kernel-mode diagnostic console, not a desktop.
- `write` outputs to COM1 serial only and caps each call at 256 bytes.
- `read(0, ...)` reads the PS/2 keyboard queue into user memory, caps each call
  at 64 bytes, and has no echo, line editing, timeout, or nonblocking mode.
  Multiple readers would share one queue.
- `user` output goes to COM1; the framebuffer console shows only the shell's
  start/done summary lines.
- The automated test runs under KVM. QEMU's software emulation (TCG) was not
  timed, and reproducible builds verify bytes, not timing behaviour.

## Next milestone (0.3.0 proposal)

The next sensible step is an **application platform**: a real ELF64 user program
loader plus `fork`/`exec`/`waitpid`, general blocking wait queues and timeouts,
kernel threads with priority scheduling, and IPC (pipes or message queues). The
CPU-state hardening increment has added per-task x87/SSE/AVX state switching
(XSAVE with FXSAVE fallback), SMEP/SMAP when supported, and checked user-copy
helpers; the blocking console-input increment has added the first wait/wake path
and user `read`/`copy_to_user`. Kernel-stack guard pages, canaries, KASLR, and
AVX-512 state remain. A later milestone can add storage, YeeYeeFS, and an in-OS
YEF loader. See
[documentation/ROADMAP.md](documentation/ROADMAP.md).

## Publishing status

The public repository [TTvDaggerFN/YeeYeeOS](https://github.com/TTvDaggerFN/YeeYeeOS)
on `main` is the published home of YeeYeeOS and YeeYee AI. Local git history
has YeeYeeOS 0.1.0 in commit `5069b76` and 0.2.0 in commit `5638370`. The
post-0.2.0 hardware-discovery increment, YeeYee AI 0.1.0, and earlier
documentation are published on `main`. YeeYee AI 0.2.0 (`c3cb8e2`) and the
CPU-state hardening and blocking console-input increments (`c9ee068`) are
committed locally but not pushed. The XSAVE/AVX increment is uncommitted. No
GitHub release or version tag was created.
