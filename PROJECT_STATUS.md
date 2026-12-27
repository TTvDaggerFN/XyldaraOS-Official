# YeeYeeOS Project Status

**Last verified:** 2026-12-27 (QEMU 8.2.2 + OVMF 2024.02, KVM)
**Current milestone:** 0.2.0 Developer Preview — kernel expansion: ring-3 user mode, syscalls, processes, preemptive scheduler
**Previous milestone:** 0.1.0 Developer Preview — bootable foundation (local commit `5069b76`)

This page reports what was built and observed, not what is planned. For plans, see
[documentation/ROADMAP.md](documentation/ROADMAP.md).

## Verification summary

| Check | Result | Evidence |
| --- | --- | --- |
| Clean build twice, compare hashes | **PASS** — all artifacts identical | Reproducible rebuild on 2026-12-27 |
| `make test` (QEMU + OVMF + KVM, 1280x800) | **PASS — 29/29 checks in 14.38 s** | [boot-test-results.json](documentation/test-evidence/boot-test-results.json) |
| `make test-yef` | **PASS — 17/17 checks** | [yef-test-results.json](documentation/test-evidence/yef-test-results.json) |
| Screendump review | **PASS** — 5 real QEMU screendumps reviewed | [documentation/screenshots/](documentation/screenshots) |
| Ring-3 demo serial log | Confirmed in final run | [serial-0.2.0.log](documentation/test-evidence/serial-0.2.0.log) |

Final boot test checks cover: UEFI splash and screendump, BOOT_OK version 0.2.0
and 1280x800, BootInfo handoff, private page tables, CPUID, PMM self-test, heap
self-test, PIT interrupts, config load, TSS/syscall/scheduler initialisation,
console screendump, keyboard input and shell `help`, `mem`, `echo`, `status`, shell
screendump, ring-3 demo completion, user syscalls, timer preemption, syscall
validation, RX and NX fault isolation, clean exits after sibling faults, process
screendump, shell resume, and the #UD panic path with screendump.

## Artifacts (reproducible build)

Two clean builds with `SOURCE_DATE_EPOCH=1767225600` produced the same SHA-256
values for every artifact:

| Artifact | Size | SHA-256 |
| --- | ---: | --- |
| `build/BOOTX64.EFI` | 23,161 | `c22a159316d9ec887ed882d903d4e35b4a5dec3ebf059648154bb8be6d19e77e` |
| `build/kernel.elf` | 76,656 | `25e6c9f0c4a2549ba004651a64dce632ac4b47857515527d835273cf1b20f440` |
| `build/efiboot.img` | 4,194,304 | `e33489fb32e1b4c40f2c8554b6303b4b97a35928094fe9689187ceec68b7c651` |
| `build/YeeYeeOS-0.2.0-devpreview-x86_64.iso` | 4,571,136 | `aa6dc2336c8dcae6b219af77caa6122be3af059bf1f76c39a977825f47e0a800` |
| `build/user/demo.bin` | 1,341 | `782df4295c2f0059044d596365aecf1563bdd0f52b1bb2c9c202ac988df82cee` |
| `build/yef` (tool 0.1.0) | 34,112 | `5eaf8fa31851eb5c1653dc5cbfaf60ba0d223021a2f0d28dba8482d237f7d11b` |

The build logs contain no compiler or linker warnings after adding
`-Wl,-z,noexecstack` to the kernel link flags.

## What changed since 0.1.0

- **User mode and address spaces**: `vmm_create_user_address_space`,
  `vmm_destroy_user_address_space`, `vmm_map_page`, and `vmm_user_range_ok`.
  Each user process has a PML4 that shares the supervisor-only 4 GiB kernel
  identity map and adds a private user region at `0x0000008000000000` (512 GiB).
  Code pages are RX, stack pages are RW/NX, and a guard page below the stack is
  left unmapped. The demo image is 1,341 bytes; its code page starts at
  `0x8000000000`, and the stack sits just below `0x8000200000`.
- **GDT, TSS, and CPU features** (`kernel/arch/x86_64/gdt.c`, `cpu.c`): new GDT
  selectors, 64-bit TSS, `ltr`, RSP0 per task, IST1 for vector 8, EFER.NXE, and
  CR0.WP. `cpu_has_nx()` and `cpu_has_syscall()` gate the 0.2.0 features.
- **Syscalls** (`kernel/syscalls/`): `SYSCALL`/`SYSRET` MSR setup, assembly
  entry/exit, dispatcher, and the five calls in `shared/yee_syscall.h`.
- **Scheduler** (`kernel/scheduler/`): a task table with 8 slots (task 0 is the
  kernel shell, up to 7 user processes), spawn/exit/fault/reap paths, assembly
  context switch, first-entry `iretq` into ring 3, and PIT-driven preemption of
  ring-3 code with a 2-tick (20 ms) round-robin slice.
- **User demo** (`user/demo.c`, `user/linker.ld`): freestanding ring-3 program
  linked at `0x8000000000`, built with `-mcmodel=large -mno-sse -mno-mmx` and
  no writable sections; embedded into the kernel as a flat binary object.
- **Shell and UI**: `user` command, ring-3/syscall readiness log lines, version
  strings and titles updated to 0.2.0, sidebar ring-3 status line.
- **Tests**: `tests/boot_test.py` now has 29 checks and exercises the demo.
- **Version bump** from 0.1.0 to 0.2.0 in kernel, bootloader, config, script,
  Makefile, and UI text. The YEF host tool and YEF spec version remain 0.1.0.

## Feature status

| Area | Status | Notes / limits |
| --- | --- | --- |
| UEFI bootloader + handoff | **Works** | Custom PE32+ loader, FAT12 El Torito ISO, GOP splash, BootInfo v1. Verified only under QEMU/OVMF. Unsigned; no Secure Boot. |
| Kernel core and console UI | **Works** | Kernel log, panic report, 1280x800 console, PS/2 keyboard, shell. |
| Physical memory + kernel heap | **Works** | 249 MiB low-4 GiB RAM tracked (63,944 pages; boot free 63,691). 128 KiB heap; self-tests pass. After the demo and reap, 63,659 pages are free, matching the post-heap baseline. |
| Ring-3 user mode + VMM | **Works (demo scope)** | Four processes in the demo; valid syscalls, bad pointer, unknown syscall, RX write, NX execution, and clean exit observed. User programs come only from the single embedded image; no ELF/YEF loader. |
| System calls | **Works (5 calls)** | `exit`, `write`, `yield`, `getpid`, `ticks`. `write` limited to 256 bytes with page-table validation. No file descriptors, `read`, `mmap`, or `fork`. |
| TSS / IST | **Installed** | RSP0 updated on every user entry; IST1 stack prepared for double fault (vector 8); I/O bitmap base set past the TSS so ring-3 port I/O is denied. The double-fault path was not triggered in QA. |
| Preemptive scheduler | **Works (single CPU)** | Round-robin, 2-tick slice, 8 slots, PIT preempts ring-3 only. In the final run: 9 PID transitions across 10 step reports. No priorities, blocking queues, kernel preemption, kernel threads, or IPC. |
| User fault isolation | **Works** | RX write: `vector=14 ... error=0x7`; NX stack: `vector=14 ... error=0x15`; each kills only the faulting PID. Other exceptions from ring 3 also kill the current process. |
| Kernel fault handling | **Works** | UD2 in the shell triggers vector 6 panic and halts. IST1 double-fault delivery is untested. |
| Shell | **Works** | `user`, `help`, `echo`, `status`, `mem` are in the automated test. `about`, `heap`, `cpu`, `fb`, `ticks`, `clear`, `reboot`, `halt`, `panic` exist but are not all automated. |
| YEF tool (0.1.0) | **Works** | 17/17 host tests. Create/inspect/verify/extract. No signature verification; signed images are refused. No in-OS loader. |
| Reproducible builds | **Works** | Two clean rebuilds matched. |
| Desktop, YeeYeeFS, YEF loader, Defender, Bridge, Store, installer, recovery, networking | **Not started** | Do not expect these in 0.2.0. |

### Observed demo evidence (final automated run)

```text
YEEYEEOS_PROC_DEMO_START image=1341 bytes pids=1,2,3,4
[SYSCALL] pid=1 unknown syscall 99
YEEYEEOS_USER pid=1 badptr=rejected
YEEYEEOS_USER pid=1 badcall=rejected
YEEYEEOS_USER pid=3 fault-test
YEEYEEOS_PROC_FAULT pid=3 vector=14 rip=0x8000000296 cr2=0x8000000000 error=0x7
YEEYEEOS_USER pid=4 nx-test
YEEYEEOS_PROC_FAULT pid=4 vector=14 rip=0x80001fff60 cr2=0x80001fff60 error=0x15
YEEYEEOS_USER pid=2 step=0 tick=532
YEEYEEOS_USER pid=1 step=0 tick=541
YEEYEEOS_USER pid=2 step=1 tick=592
YEEYEEOS_USER pid=1 step=1 tick=601
...
YEEYEEOS_PROC_EXIT pid=2 status=0 ticks=759
YEEYEEOS_PROC_EXIT pid=1 status=0 ticks=762
YEEYEEOS_PROC_DONE spawned=4 exited=2 faults=2 free_pages=63659
```

The boot log also confirms
`[KERNEL] TSS/IST, syscall MSRs and scheduler ready (syscall=yes nx=yes)`;
the prior PMM report showed 63,691 free pages before the heap and user demo.
After the shell reaps the four processes, the serial log shows the shell prompt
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
  no sleeping/blocking wait queues, and no general kernel threads. Task 0 is the
  shell; user processes are run only by the `user` command, which blocks the
  shell until all four finish.
- At most 7 user processes (8 task slots). `sched_spawn_user` rejects further
  spawns. Address space and stacks are fixed at 2 MiB of user virtual space per
  process.
- No `fork`, `exec`, `waitpid`, signals, IPC, shared memory, or per-process file
  descriptors. Exit status is recorded and logged but not returned to a parent.
- `YEEYEEOS_PROC_DONE` counters (`spawned`, `exited`, `faults`) and PIDs are
  cumulative since boot. Running `user` a second time prints `spawned=8 ...` and
  uses PIDs 5–8; the automated test runs `user` once per boot.
- No x87/SSE/AVX state is saved across a context switch. The demo is compiled
  with `-mno-sse -mno-mmx` and uses only integer registers. Any future user
  program using SSE would corrupt state at preemption until FXSAVE/XSAVE is
  implemented. Kernel code also uses no FPU/SIMD.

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
- SMEP/SMAP are not enabled. The syscall dispatcher validates user buffers by
  walking page tables before touching them in supervisor mode.
- No KASLR, stack canary, or CFI. PMM tracks only the low 4 GiB; RAM above
  4 GiB is unused. The heap is a fixed 128 KiB region.
- No FPU/SSE initialization or save area for user tasks (see above).

**Platform and security limits**

- QEMU/OVMF with 256 MiB RAM and a single CPU is the only tested platform.
  Physical PCs, other firmware, 4K/5K displays, HiDPI, and non-Intel CPUs are
  untested. ACPI is used only to locate the RSDP; no AML interpreter.
- No storage drivers, filesystem, network stack, USB, PCI enumeration, APIC,
  or power management. `reboot` requests a platform reset through the
  keyboard controller; shutdown is a CPU halt.
- Boot chain is unsigned; no Secure Boot, TPM, measured boot, or update system.
- YEF signatures remain unimplemented; the in-OS loader does not exist.

**Interface limits**

- The shell is a kernel-mode diagnostic console, not a desktop.
- `write` outputs to COM1 serial only and caps each call at 256 bytes.
- `user` output goes to COM1; the framebuffer console shows only the shell's
  start/done summary lines.
- The automated test runs under KVM. QEMU's software emulation (TCG) was not
  timed, and reproducible builds verify bytes, not timing behaviour.

## Next milestone (0.3.0 proposal)

The next sensible step is an **application platform**: a real ELF64 user program
loader plus `fork`/`exec`/`waitpid`, blocking wait queues, FXSAVE/XSAVE context
switching, kernel threads with priority scheduling, and IPC (pipes or message
queues). SMEP/SMAP and a user-copy helper belong in the same milestone. A later
milestone can add storage, YeeYeeFS, and an in-OS YEF loader. See
[documentation/ROADMAP.md](documentation/ROADMAP.md).

## Publishing status

Local git history has 0.1.0 in commit `5069b76`; 0.2.0 is committed on the
working branch after the verification above. The public repository
`TTvDaggerFN/YeeYeeOS` still has only a placeholder `README.md` on `main`.
Publishing needs a GitHub token with **Contents: Read and write** saved as the
project secret `GITHUB_TOKEN`; none is available in this workspace yet, so no
push, tag, or release was made.
