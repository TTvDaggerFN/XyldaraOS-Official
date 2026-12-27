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
| `make test` (QEMU + OVMF + KVM, 1280x800) | **PASS — 48/48 boot checks in 16.4 s; 5/5 APIC checks in 6.49 s; 5/5 per-CPU checks in 7.04 s (`-smp 2`); 5/5 AP startup checks in 8.5 s (`-smp 2`); 5/5 AP interrupt checks in 8.26 s (`-smp 4`); 10/10 hardening checks in 42.83 s** | [boot-test-results.json](documentation/test-evidence/boot-test-results.json), [apic-test-results.json](documentation/test-evidence/apic-test-results.json), [percpu-test-results.json](documentation/test-evidence/percpu-test-results.json), [smp-test-results.json](documentation/test-evidence/smp-test-results.json), [apirq-test-results.json](documentation/test-evidence/apirq-test-results.json), [hardening-test-results.json](documentation/test-evidence/hardening-test-results.json) |
| Serial logs | Confirmed in final run; workspace artifacts ignored by `*.log` | `documentation/test-evidence/serial-0.3.0.log`, `apic-serial-0.3.0.log`, `percpu-serial-0.3.0.log`, `smp-serial-0.3.0.log`, `apirq-serial-0.3.0.log`, `hardening-serial-0.3.0.log` |
| Build reproducibility | **PASS — two clean builds and the tested image have identical SHA-256 hashes** | Clean build 1, clean build 2, and tested ISO compared on 2026-12-27; hashes below |
| Host YEF tool tests | **PASS — 17/17** (from the previous step; YEF tool unchanged) | `tests/yef_test.py` |
| QEMU/OVMF with KVM | Verified | Boot test, shell, scheduler, fork/exec, IPC, faults, panic, AP timers |
| QEMU TCG (no KVM) | **Not tested for 0.3.0** | 0.3.0 evidence uses KVM |
| Physical UEFI PC | **Not tested** | No physical hardware was available |

The boot test covers: UEFI splash and screendump, BOOT_OK version 0.3.0,
BootInfo/PMM/heap/system-timer/CPU-state checks, ELF64 malformed-header self-test,
scheduler priority-aging self-test, IPC init, stack canary active, spinlock and
per-CPU boot self-tests, SMP startup self-test (one CPU, no APs on `-smp 1`),
hardware inventory, idle/kworker threads,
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
3,122,288 LAPIC calibration counts over 5 PIT ticks (624,457 counts/tick at
100 Hz); the `ticks` command advances 126 → 191 (65 ticks, hz=100) between two
reads; and `status` reports `interrupts: mode=apic timer=lapic`. Evidence: 5/5
checks in 6.49 s.

The per-CPU suite (`tests/percpu_test.py`) boots one fresh QEMU q35 session with
`-smp 2` and checks five results: the per-CPU and spinlock boot self-tests pass;
`YEEYEEOS_SPINLOCK_CONTENTION` shows real timer-IRQ contention (`busy=1 acquired=1
checks=2`, meaning trylock failed once while the lock was held and succeeded
once after release); `percpu` reports `present=2 online=2 max=16` with GS base
`0x150340`, CPU0 (APIC 0, stack `0x1a6000`, TSS `0x28`, IST1 `0x140000`) online,
and CPU1 (APIC 1, stack `0xac4000`, TSS `0x28`, IST1 `0x121000`) online with
both IST1 guards unmapped and zero context switches; over 0.3 s the BSP IRQ
count advances (112 → 230), `timer_ticks` advances (98 → 202), switches=37,
while CPU1 services its own timer (IRQs 85 → 188, `timer_ticks` 85 → 188,
switches=0); and `status` prints `cpu: 2 online of 2 per-CPU slot(s)`. Evidence:
5/5 checks in 7.04 s, `percpu-test-results.json`, and local
`percpu-serial-0.3.0.log`.

The AP startup suite (`tests/smp_test.py`) boots one fresh QEMU q35 session with
`-smp 2` and checks five results: `YEEYEEOS_AP_TRAMPOLINE` reports the 139-byte
trampoline at `0x8000`, params at `0x9000`, vector `0x08`; `YEEYEEOS_AP_ONLINE
cpu=1 apic=1 stack_top=0xac4000 guard=unmapped online_by=ap tss=0x28
ist1=0x121000 ist1_guard=unmapped timer=32 hz=100`,
`YEEYEEOS_AP_TIMER cpu=1 vector=32 hz=100 irqs=2 timer_ticks=2 switches=0`, and
`YEEYEEOS_SMP_SELFTEST result=PASS present=2 online=2 aps_started=1 ap_timers=1`
record the AP coming online with its own TSS, guarded IST1, and LAPIC timer;
`percpu` reports both CPUs online in separate slots, stacks, and IST1 stacks
(`0x1a6000`/`0x140000` and `0xac4000`/`0x121000`); CPU1 keeps its stack and
stays online with zero switches while servicing timer IRQs (87 → 194,
`timer_ticks` 87 → 194) and the BSP IRQ count advances (116 → 235) with
switches=37; the `ticks` command advances 271 → 362 (delta=91) in APIC mode; and
`status` reports `cpu: 2 online of 2 per-CPU slot(s)`. Evidence: 5/5 checks in
8.5 s, `smp-test-results.json`, and local `smp-serial-0.3.0.log`.

The AP interrupt suite (`tests/apirq_test.py`) boots one fresh QEMU q35 session
with `-smp 4` and checks five results: boot logs `YEEYEEOS_AP_ONLINE` for CPU1
(APIC 1, stack `0xac4000`, TSS `0x28`, IST1 `0x121000`), CPU2 (APIC 2, stack
`0xac9000`, IST1 `0x123000`), and CPU3 (APIC 3, stack `0xace000`, IST1
`0x125000`), all with unmapped guards; `YEEYEEOS_AP_TIMER` for each AP
(`vector=32 hz=100 irqs=2 timer_ticks=2 switches=0`); and
`YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 aps_started=3 ap_timers=3`;
`percpu` reports 4 online of 4 slots with distinct stacks
(`0x1a6000`, `0xac4000`, `0xac9000`, `0xace000`), distinct IST1 stacks
(`0x140000`, `0x121000`, `0x123000`, `0x125000`), TSS `0x28` on every CPU, and
all IST1 guards unmapped; over ~0.6 s the BSP timer advances (+135 ticks,
+149 IRQs), CPU1 +135/+135, CPU2 +135/+135, and CPU3 +134/+134; APs keep their
stacks and never context-switch (switches=0) while the BSP scheduler switches
(17 → 39); `hardening` reports `YEEYEEOS_HARDENING stack_guards shell=unmapped
ist=unmapped idle_kworker_user=unmapped ap_ist1=unmapped` and
`YEEYEEOS_HARDENING_DONE result=PASS`; and `status` reports `cpu: 4 online of 4
per-CPU slot(s)`. Evidence: 5/5 checks in 8.26 s, `apirq-test-results.json`,
and local `apirq-serial-0.3.0.log`.

The hardening suite (`tests/hardening_test.py`) boots one status session and
seven fault-injection sessions. It checks the boot hardening self-test, the
`hardening` status output (including `ap_ist1=unmapped`), and panics for: writes
to the shell stack guard (CR2 `0x195000`), IST1 guard (`0x13e000`), and allocated
user kernel-stack guard (`0xabf000`) (#PF error `0x2`); writes to RX text
(`0x100000`) and R/NX rodata (`0x115000`) (error `0x3`); execution of RW/NX
kernel data (`0x150750`, error `0x11`); and a real local-buffer overflow caught
by `__stack_chk_fail` (`kernel stack canary corrupted`). Evidence: 10/10 checks
in 42.83 s.

## Build artifacts and hashes (tested release)

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `build/kernel.elf` | 134,416 | `1d2f9e0c8f8c35ce81057a0b48a9a1b2ef8d990147692df8263603c444a5043c` |
| `build/efiboot.img` | 4,194,304 | `a75f3230f7719518f7a1a3928e173fbd7a69dd1f047ec6f58634a61d8e09c4c4` |
| `build/YeeYeeOS-0.3.0-devpreview-x86_64.iso` | 4,571,136 | `994539471c2449842fcb52029719cba958918396638c2992292c1960449377c3` |
| `build/ap_trampoline.bin` | 139 | `8d788b0b81037ecc4f68704d94ad82f94c479bd0906631268b654bfbbd88f787` |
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
  `0xfee00000`; 3,122,288 counts over 5 PIT ticks → 624,457 counts/tick; system
  ticks 126 → 191 between two `ticks` reads at 100 Hz. The bootstrap CPU runs
  the system timer, scheduler, and keyboard; extra MADT CPUs are started, run
  their own LAPIC timers, and idle (see below).
- **SMP groundwork (`kernel/core/spinlock.c`, `percpu.c`):** test-and-set
  spinlocks use `xchgl` with pause backoff, `spin_trylock`, owner CPU ID
  diagnostics, and `spin_lock_irqsave`/`spin_unlock_irqrestore`; the 100 Hz tick
  counter is protected by `g_tick_lock` (`timer_tick` spin_lock, `pit_ticks`
  irqsave). On the bootstrap CPU, a timer-IRQ probe observes real contention
  (trylock fails while held, succeeds after release), verified at boot. Per-CPU
  state (`CpuState`, 64 bytes, 16 slots, 64-byte aligned) is reached through
  `IA32_GS_BASE`; offset 0 is a self pointer and `percpu_current()` reads
  `%gs:0`. Fields record kernel stack top, IRQ count (incremented on every
  vector < 48 in `isr_dispatch` via atomic add), context switches, per-CPU
  `timer_ticks` (vector 32), stack top (updated in `switch_to`), CPU/APIC IDs,
  present/online flags, and the loaded TSS selector (`0x28`).
  `percpu_register_madt_cpus()` registers stored MADT APIC IDs as slots (CPU0
  starts online; MADT APs start offline and are brought online by AP startup).
  Boot self-tests check the GS self-pointer, BSP fields (including TR `0x28`),
  duplicate prepare, a synthetic offline slot lifecycle, trylock failure, IF
  save/restore, and timer-IRQ contention; they emit `YEEYEEOS_PERCPU_SELFTEST`,
  `YEEYEEOS_SPINLOCK_SELFTEST`, and `YEEYEEOS_SPINLOCK_CONTENTION`. Shell
  `percpu` prints slots (with markers `YEEYEEOS_PERCPU`/`YEEYEEOS_PERCPU_CPU`
  including `timer_ticks`, `tss`, `ist1`, and `ist1_guard`), and `status` adds
  the online/slot count. **Limits:** APs run their own LAPIC timer and idle
  loop but not scheduler tasks; kernel structures other than the tick counter,
  runqueue-adjacent per-CPU counters, and AP startup are not SMP-safe; the
  kernel reserves GS base in ring 0 and ring 3 (no `swapgs`; user GS/TLS is
  unsupported).
- **AP startup (`kernel/arch/x86_64/smp.c`, `ap_trampoline.S`):** the bootstrap
  CPU copies the 139-byte standalone-linked trampoline blob to reserved low page
  `0x8000`, maps it RX (read-only executable, no W+X), and writes the kernel
  PML4, AP stack top, CPU slot, EFER bits, GDTR, and `ap_entry64` address into
  reserved RW/NX page `0x9000` (temporary GDT at `0x9100`). Each offline MADT AP
  gets 4 PMM stack pages plus a 5th page made an unmapped guard, then LAPIC INIT
  (`0x4500`, wait 2 ticks) and SIPI vector `0x08` (`0x608`), with a second SIPI
  retry after 20 ticks and up to 100 ticks to observe the slot online. The
  trampoline runs in real mode at `0x8000:0`, loads the temp GDT, enters 32-bit
  protected mode, sets CR4.PAE, CR3, EFER.LME (+NXE when supported), and
  CR0.PG|WP, then enters 64-bit mode and jumps to `ap_entry64` with the AP stack.
  `ap_entry_c` loads the shared IDT, installs the AP's own GDT/TSS (TR `0x28`)
  with its IST1 stack, enables its own LAPIC periodic timer, then
  `percpu_init_ap` verifies the CPUID APIC ID and `%gs:0` self pointer, stores
  the stack top and TSS selector, and release-stores its own slot online;
  the AP then idles in `sti; hlt`. The BSP verifies the TSS selector, guarded
  IST1 stack, and at least two timer IRQs with zero context switches, then logs
  `YEEYEEOS_AP_ONLINE ... tss=0x28 ist1=... ist1_guard=unmapped timer=32
  hz=100` and `YEEYEEOS_AP_TIMER ...`, and `YEEYEEOS_SMP_SELFTEST` passes only
  when online equals present and every AP has timer ticks. Observed on QEMU
  `-smp 2`: trampoline 139 bytes, `present=2 online=2 aps_started=1 ap_timers=1`,
  CPU1 APIC 1 at stack `0xac4000`, IST1 `0x121000`, zero context switches, BSP
  ticks 271 → 362. **Limits:** AP startup needs APIC mode (PIC/PIT fallback
  cannot send IPIs); APs do not run scheduler tasks; the scheduler remains
  single-CPU; no per-AP ring-3 or save/restore of user state.
- **AP interrupts and per-AP TSS/IST1 (`gdt.c`, `apic.c`, `smp.c`, `isr.S`):**
  the BSP prepares a per-AP GDT copy (same code/data selectors as the BSP
  table), a per-AP 64-bit TSS (RSP0 = AP stack top, IST1 = top of its own 4 KiB
  stack with an unmapped 4 KiB guard page below it), and unmaps that guard
  before SIPI (`gdt_prepare_ap()`); tables live in static per-CPU arrays for up
  to 16 slots. Each AP loads its own GDT and runs `ltr 0x28` (`gdt_ap_install()`),
  reports the loaded TR through `percpu_init_ap()`, and enables its LAPIC
  (`apic_ap_start()`: APIC_BASE global enable, xAPIC mode, TPR 0, SVR vector 47,
  LINT0/LINT1/error masked, timer divide-by-16, periodic vector 32 at the
  calibrated per-tick count) after confirming LAPIC ID equals CPUID APIC ID.
  With interrupts disabled during setup, the AP marks its slot online and then
  loops `sti; hlt`. Vector 32 on an AP increments that CPU's `irq_count` and
  `timer_ticks` and writes its own LAPIC EOI; it never calls `timer_tick()` or
  `sched_timer_irq()`. The BSP treats keyboard IRQ1 specially (keyboard queue
  and scheduler stay on CPU0). The `percpu` shell command prints `tss`, `ist1`,
  and `ist1_guard` per slot; `hardening` reports `ap_ist1=unmapped`. Verified
  on QEMU `-smp 4`: `YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4
  aps_started=3 ap_timers=3`; CPU1–3 (APIC 1–3) use stacks `0xac4000`,
  `0xac9000`, `0xace000` and IST1 stacks `0x121000`, `0x123000`, `0x125000`,
  CPU0 uses IST1 `0x140000`; all four TSS selectors are `0x28`; all IST1 guards
  are unmapped; over ~0.6 s every AP's `timer_ticks` and IRQs advance by 134–135
  while AP `switches=0` and BSP switches 17 → 39. **Limits:** APs do not run
  scheduler tasks or ring-3 code; only xAPIC mode and QEMU `-smp 2`/`-smp 4` are
  verified; there are no AP timer calibration, cross-CPU IPIs beyond INIT/SIPI,
  or TLB shootdowns; only one IOAPIC keyboard route exists (to the BSP).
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
  kworker stacks (16 KiB each), BSP IST1 stack (4 KiB), each dynamically
  allocated 16 KiB user kernel stack (one extra page; guard PTE restored before
  PMM free), each AP's 4-page stack, and each AP's static 4 KiB IST1 stack.
  Boot logs `YEEYEEOS_HARDENING_SELFTEST result=PASS`. Shell commands
  `hardening` (status, including `ap_ist1=unmapped`) and
  `fault <stack|ist|kstack|text|rodata|nx|canary>` (QA) are present. Fault cases
  in the final run: shell guard CR2 `0x195000`, IST1 guard `0x13e000`, allocated
  kstack guard `0xabf000` (error `0x2`); text `0x100000` and rodata `0x115000`
  (error `0x3`); NX data `0x150750` (error `0x11`); canary overflow →
  `YEEYEEOS_STACK_GUARD_FAIL` + software panic. The allocated kstack guard
  address is dynamic and varies by boot.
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
- **Observed final-run values:** PMM tracked 63,944 pages (249 MiB); 63,618
  pages free at PMM report (326 used, including 8 more kernel-image pages).
  The W^X split allocates 2,048 page-table pages and the 128 KiB heap uses 32
  pages; after demo and shell reap 61,538 pages are free (2,406 used). 10 step
  reports, 9 PID transitions, step ticks 615–873. 7 spawned, 5 exited, 2
  faults, kworker loops=11. APIC suite: 5/5 checks (624,457 counts/tick,
  ticks 126 → 191). Per-CPU suite: 5/5 checks (`-smp 2`: present=2, online=2,
  GS base `0x150340`, CPU0 stack `0x1a6000`, IST1 `0x140000`, irqs 112 → 230,
  timer_ticks 98 → 202, switches=37; CPU1 stack `0xac4000`, IST1 `0x121000`,
  irqs 85 → 188, timer_ticks 85 → 188, switches=0; spinlock contention busy=1,
  acquired=1, checks=2). AP startup suite: 5/5 checks (139-byte trampoline,
  CPU1 APIC 1 stack `0xac4000`, IST1 `0x121000`, TSS `0x28`, irqs 87 → 194,
  CPU0 irqs 116 → 235, ticks 271 → 362). AP interrupt suite: 5/5 checks
  (`-smp 4`: 4 online of 4, CPUs 1–3 online and timed, AP stacks `0xac4000`,
  `0xac9000`, `0xace000`, AP IST1s `0x121000`, `0x123000`, `0x125000`, CPU0
  IST1 `0x140000`; over ~0.6 s AP ticks +135/+135/+134 and AP IRQs
  +135/+135/+134, BSP +135/+149; BSP switches 17 → 39, AP switches 0;
  `hardening` reports `ap_ist1=unmapped`). Hardening suite: 10/10 checks;
  `hardening` reports text=RX, rodata=R-NX, data=RW-NX, nx=active, and all
  guards unmapped (shell, IST, idle/kworker/user kstacks, AP IST1).
- **Documentation and evidence:** this file, README, ARCHITECTURE, BUILD,
  SYSCALLS, SECURITY, HARDWARE_COMPATIBILITY, ROADMAP, fresh
  `documentation/test-evidence/boot-test-results.json`,
  `apic-test-results.json`, `percpu-test-results.json`,
  `smp-test-results.json`, `apirq-test-results.json`,
  `hardening-test-results.json`, local serial logs, and five fresh screendumps.
  The regenerated screenshots were not visually inspected in this increment.

## Not built or not verified in 0.3.0 (honest gaps)

The 0.3.0 roadmap also listed platform and other advanced items. Kernel stack
and IST guard pages, kernel W^X, the guard/W^X/canary fault-injection tests,
ACPI MADT parsing, the LAPIC timer, IOAPIC keyboard routing, SMP groundwork
(spinlocks, GS-based per-CPU state, MADT CPU slots), INIT/SIPI AP startup with a
low-memory trampoline, per-AP GDT/TSS/IST1 tables, and per-AP LAPIC timer idle
loops are now implemented and verified. The items below are **not** implemented
or not verified, so 0.3.0 is not a complete closure of every roadmap bullet:

- **KASLR / ASLR, huge-page identity mappings, demand paging, swap:** not
  implemented. The kernel is linked at fixed `0x100000`; the 4 GiB identity map
  uses 4 KiB pages after hardening (2,048 page-table pages, 8 MiB).
- **W^X without CPU NX:** CR0.WP always blocks writes to RX text and read-only
  rodata, but on a CPU without NX support the NX bit cannot make data pages
  non-executable. The tested KVM host has NX active.
- **Multi-CPU scheduling, AP task execution, x2APIC, MSI, multi-IOAPIC routing,
  ACPI AML/MCFG:** not implemented. INIT/SIPI AP startup, per-AP GDT/TSS/IST1
  tables, a per-AP LAPIC periodic timer (vector 32), and an interrupt-enabled
  AP idle loop (`sti; hlt`) exist and are tested on QEMU `-smp 2` and `-smp 4`:
  each AP enters long mode, loads its own GDT/TSS (`ltr 0x28`) with its own
  guarded IST1 stack, installs its own GS slot, starts its own LAPIC timer at
  the calibrated rate, and handles timer IRQs by updating its per-CPU counters
  and sending EOI. There is no AP scheduling or user-mode execution, no
  per-AP TSS RSP0 use, no cross-CPU IPIs beyond INIT/SIPI, no TLB shootdowns,
  and no `swapgs`; user-mode GS/TLS is unsupported. Only the bootstrap CPU runs
  the scheduler, system tick, and keyboard. Most kernel subsystems still use
  single-CPU interrupt-disable critical sections and are not SMP-safe. AP
  startup requires APIC mode; only 4-CPU QEMU `-smp 4` and 2-CPU `-smp 2` are
  verified (up to 16 slots are modeled). Only one IOAPIC and the GSI1 keyboard
  route are used. The LAPIC runs in xAPIC MMIO mode with x2APIC disabled. ACPI
  AML (DSDT/SSDT), MCFG/PCIe ECAM, and power management are not parsed.
- **AVX-512 / XSAVE compaction / other XCR0 states:** not enabled or saved.
- **FXSAVE fallback runtime path:** implemented but not exercised because the
  KVM host supports XSAVE/AVX.
- **General kernel-thread API:** only the built-in idle and kworker tasks exist;
  no API to create arbitrary kernel threads.
- **Locking model for SMP:** real test-and-set spinlocks exist and protect the
  100 Hz tick counter, with IRQ-safe variants and a boot-verified contention
  probe. AP startup uses IPIs and an atomic online flag; started APs service
  only their own LAPIC timer and update their own per-CPU counters atomically,
  without touching shared kernel data. Most kernel data structures (scheduler,
  heap, VMM, IPC, keyboard queue) still rely on single-CPU interrupt-disable
  critical sections and are not yet SMP-safe. True cross-CPU lock contention and
  memory-ordering stress are unverified; the contention probe exercises one CPU
  only.
- **Shared memory IPC:** not implemented (pipes and message queues are built).
- **Signals, timeouts, nonblocking/line-edited console input, fd duplication,
  `open`/file backing:** not implemented. `close` only closes pipe descriptors.
- **`exec` breadth:** only embedded program id 1 is supported; no path-based
  filesystem, arguments/environment, dynamic linking, or YEF loader in OS.
- **Fork copy semantics:** full eager copy of user pages, no copy-on-write.
- **Fuzzing / fault-injection breadth:** deterministic malformed-ELF header
  checks, negative syscall tests, and the hardening guard/W^X/canary fault
  tests exist; there is no continuous fuzzer, no AP exception/double-fault fault
  injection, and allocation rollback paths are not fault-injected.
- **Framebuffer cache attributes:** framebuffer remains in the supervisor RW/NX
  4 KiB identity mapping without special PAT/cache setup.
- **Hardware:** QEMU + OVMF with KVM only. TCG, AMD CPUs, other firmware, and
  physical PCs are unverified. Secure Boot/signing is not implemented.
- **Product layers:** YeeYee Desktop, YeeYeeFS, in-OS YEF loader, Defender,
  Bridge, Store, installer, recovery environment, networking, USB/storage
  drivers are not started.

## Reproducible build

`make clean && make image yef` was run twice on 2026-12-27 with
`SOURCE_DATE_EPOCH=1767225600` after the AP interrupt changes. Both clean builds
and the tested ISO produced identical hashes for `kernel.elf`, `efiboot.img`,
the ISO, `ap_trampoline.bin`, `demo.bin`, `child.elf`, `BOOTX64.EFI`, and `yef`
(hashes are in the table above).

## Version and publishing status

- YeeYeeOS version is **0.3.0** in `Makefile`, `kernel.h`, bootloader, boot
  configuration, UI header/footer, shell `about`, and docs.
- YeeYee AI remains **0.2.0** in `YeeYeeAI/`.
- The 0.3.0 release is commit `584540d` on branch
  `freebuff/8207515a5ea64b463d6ad46a`; the kernel-hardening update is published
  on `main` (`4625390`) of the public repository
  [TTvDaggerFN/YeeYeeOS](https://github.com/TTvDaggerFN/YeeYeeOS). The ACPI
  MADT/LAPIC/IOAPIC increment (`95d3de5`) follows it, the SMP-groundwork
  increment is `463fcbb`, the AP startup increment is `4e22da2`, and the AP
  interrupt (per-AP TSS/IST1 and LAPIC timer) increment is published on `main`
  on the same branch.
- Prior local commits: `4e22da2` (AP startup), `463fcbb` (spinlocks + per-CPU
  state), `c794a26`
  (XSAVE/AVX), `c9ee068` (CPU-state hardening + blocking read), `c3cb8e2`
  (YeeYee AI 0.2.0), `04dae96` (hardware discovery), `5638370` (OS 0.2.0),
  `5069b76` (OS 0.1.0).
