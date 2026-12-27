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
| `make test` (QEMU + OVMF + KVM, 1280x800) | **PASS — 48/48 boot checks in 17.94 s; 5/5 APIC checks in 7.13 s; 5/5 per-CPU checks in 7.66 s (`-smp 2`); 6/6 AP startup checks in 9.82 s (`-smp 2`); 6/6 AP interrupt checks in 10.4 s (`-smp 4`); 5/5 IPI checks in 13.12 s (`-smp 4`); 6/6 SMP scheduler checks in 17.62 s (`-smp 4`); 5/5 stress checks in 14.06 s (`-smp 4`); 5/5 kernel-task AP checks in 21.0 s (`-smp 4`); 10/10 hardening checks in 59.76 s (101 QEMU checks total)** | [boot-test-results.json](documentation/test-evidence/boot-test-results.json), [apic-test-results.json](documentation/test-evidence/apic-test-results.json), [percpu-test-results.json](documentation/test-evidence/percpu-test-results.json), [smp-test-results.json](documentation/test-evidence/smp-test-results.json), [apirq-test-results.json](documentation/test-evidence/apirq-test-results.json), [ipi-test-results.json](documentation/test-evidence/ipi-test-results.json), [smp-sched-test-results.json](documentation/test-evidence/smp-sched-test-results.json), [stress-test-results.json](documentation/test-evidence/stress-test-results.json), [ktask-test-results.json](documentation/test-evidence/ktask-test-results.json), [hardening-test-results.json](documentation/test-evidence/hardening-test-results.json) |
| Serial logs | Confirmed in final run; workspace artifacts ignored by `*.log` | `documentation/test-evidence/serial-0.3.0.log`, `apic-serial-0.3.0.log`, `percpu-serial-0.3.0.log`, `smp-serial-0.3.0.log`, `apirq-serial-0.3.0.log`, `ipi-serial-0.3.0.log`, `smp-sched-serial-0.3.0.log`, `stress-serial-0.3.0.log`, `ktask-serial-0.3.0.log`, `hardening-serial-0.3.0.log` |
| Build reproducibility | **PASS — two clean builds and the tested image have identical SHA-256 hashes** | Clean build 1, clean build 2, and tested ISO compared on 2026-12-27; hashes below |
| Host YEF tool tests | **PASS — 17/17** | `tests/yef_test.py` |
| QEMU/OVMF with KVM | Verified | Boot test, shell, scheduler, fork/exec, IPC, faults, panic, AP timers, IPI/TLB shootdown |
| QEMU TCG (no KVM) | **Not tested for 0.3.0** | 0.3.0 evidence uses KVM |
| Physical UEFI PC | **Not tested** | No physical hardware was available |

The boot test covers: UEFI splash and screendump, BOOT_OK version 0.3.0,
BootInfo/PMM/heap/system-timer/CPU-state checks, ELF64 malformed-header self-test,
scheduler priority-aging self-test, IPC init, stack canary active, spinlock and
per-CPU boot self-tests, SMP startup self-test (one CPU, no APs on `-smp 1`),
hardware inventory, idle/kworker threads,
keyboard/shell commands (`help`, `mem`, `echo`, `status`, `hw`, `sched`), the ring-3 demo (10 steps, 9 PID transitions, step ticks
641–936, kworker loops=11, SSE/AVX preservation), pointer/number/descriptor rejection, blocking console read,
fork/exec of a static ELF64 child, pipe and message-queue IPC, waitpid with exit
status 7, `brk` growth and guard rejection, `setprio`, `sleep`, RX/NX fault
isolation, shell resume after the demo, and the UD2 panic path.

The APIC suite (`tests/apic_test.py`) boots one fresh QEMU session and checks five
results: `YEEYEEOS_ACPI` reports MADT `0xfb78000` via XSDT `0xfb7d0e8` with 1
enabled CPU, BSP APIC 0, LAPIC `0xfee00000`, 1 IOAPIC `0xfec00000`, and 5 IRQ
overrides; `YEEYEEOS_INTERRUPTS` reports `mode=apic timer=lapic hz=100
vector=32 keyboard_gsi=1 keyboard_vector=33`; the `apic` shell command reports
3,126,855 LAPIC calibration counts over 5 PIT ticks (625,371 counts/tick at
100 Hz); the `ticks` command advances 130 → 195 (65 ticks, hz=100) between two
reads; and `status` reports `interrupts: mode=apic timer=lapic`. Evidence: 5/5
checks in 7.13 s.

The per-CPU suite (`tests/percpu_test.py`) boots one fresh QEMU q35 session with
`-smp 2` and checks five results: the per-CPU and spinlock boot self-tests pass;
`YEEYEEOS_SPINLOCK_CONTENTION` shows real timer-IRQ contention (`busy=1 acquired=1
checks=2`, meaning trylock failed once while the lock was held and succeeded
once after release); `percpu` reports `present=2 online=2 max=16` with GS base
`0x153400`, CPU0 (APIC 0, stack `0x1ba000`, TSS `0x28`, IST1 `0x143000`, its
5-tick calibration `timer_per_tick=624719 timer_calib_counts=3123595 timer_calib_ticks=5 timer_calib_ok=1`) online,
and CPU1 (APIC 1, stack `0xad8000`, TSS `0x28`, IST1 `0x124000`, its 10-tick
calibration `timer_per_tick=635181 timer_calib_counts=6351819 timer_calib_ticks=10 timer_calib_ok=1`) online with
both IST1 guards unmapped, three acknowledged IPIs (`ipis=3 tlb_seq=3`), zero
reschedule counters (`resched_ipis=0 resched_wakes=0`), zero kernel-dispatch
counters (`kernel_dispatches=0 last_kernel_slot=...`), and zero context
switches because this suite runs no user tasks; over 0.3 s the BSP IRQ count
advances (132 → 251), `timer_ticks` advances (118 → 223), switches=37, while CPU1
services its own timer (IRQs 95 → 203, `timer_ticks` 95 → 203, switches=0); and
`status` prints
`cpu: 2 online of 2 per-CPU slot(s)`. Boot also logs
`YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=2 acked=1 ipis=1 seq=1` and
`YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=1 acquired=1 checks=2 cpus=2`. Evidence:
5/5 checks in 7.66 s, `percpu-test-results.json`, and local
`percpu-serial-0.3.0.log`.

The AP startup suite (`tests/smp_test.py`) boots one fresh QEMU q35 session with
`-smp 2` and checks six results: `YEEYEEOS_AP_TRAMPOLINE` reports the 139-byte
trampoline at `0x8000`, params at `0x9000`, vector `0x08`; `YEEYEEOS_AP_ONLINE
cpu=1 apic=1 stack_top=0xad8000 guard=unmapped online_by=ap tss=0x28
ist1=0x124000 ist1_guard=unmapped timer=32 hz=100 per_tick=622517`,
`YEEYEEOS_AP_CALIBRATION cpu=1 per_tick=622517 counts=6225172 ticks=10
bsp_per_tick=624466`, `YEEYEEOS_AP_TIMER cpu=1 vector=32 hz=100 irqs=2
timer_ticks=2 switches=0 per_tick=622517`, and
`YEEYEEOS_SMP_SELFTEST result=PASS present=2 online=2 aps_started=1 ap_timers=1`
record the AP coming online with its own TSS, guarded IST1, and calibrated LAPIC
timer; `YEEYEEOS_SMP_IPI_SELFTEST result=PASS cpus=2 acked=1 ipis=1 seq=1` and
`YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=1 acquired=1 checks=2 cpus=2` record
the IPI barrier and cross-CPU lock probe; `percpu` reports both CPUs online in
separate slots, stacks, and IST1 stacks (`0x1ba000`/`0x143000` and
`0xad8000`/`0x124000`) with shared `tlb_seq=3` and CPU1's calibration fields
(`timer_per_tick=622517 timer_calib_counts=6225172 timer_calib_ticks=10
timer_calib_ok=1`); CPU1 keeps its stack and stays
online with zero switches while servicing timer IRQs (114 → 245, `timer_ticks`
294 → 386) and the BSP IRQ count advances (143 → 264) with switches=36; and
`status` reports
`cpu: 2 online of 2 per-CPU slot(s)`. Evidence: 6/6 checks in 9.82 s,
`smp-test-results.json`, and local `smp-serial-0.3.0.log`.

The AP interrupt suite (`tests/apirq_test.py`) boots one fresh QEMU q35 session
with `-smp 4` and checks six results: boot logs `YEEYEEOS_AP_ONLINE` for CPU1
(APIC 1, stack `0xad8000`, TSS `0x28`, IST1 `0x124000`, `per_tick=631633`), CPU2
(APIC 2, stack `0xadd000`, IST1 `0x126000`, `per_tick=631568`), and CPU3
(APIC 3, stack `0xae2000`, IST1 `0x128000`, `per_tick=639939`), all with
unmapped guards; `YEEYEEOS_AP_CALIBRATION` matches each AP's `per_tick`,
`counts`, and `ticks=10` in `percpu` (CPU1 631633/6316330, CPU2
631568/6315680, CPU3 639939/6399390 vs BSP 5-tick `per_tick=631877`,
counts=3159385); `YEEYEEOS_AP_TIMER` for each AP (`vector=32 hz=100 irqs=2
timer_ticks=2 switches=0 per_tick=...`); and
`YEEYEEOS_SMP_SELFTEST result=PASS present=4 online=4 aps_started=3 ap_timers=3`;
`percpu` reports 4 online of 4 slots with distinct stacks
(`0x1ba000`, `0xad8000`, `0xadd000`, `0xae2000`), distinct IST1 stacks
(`0x143000`, `0x124000`, `0x126000`, `0x128000`), TSS `0x28` on every CPU, all
IST1 guards unmapped, and per-CPU calibration fields; boot also logs
`YEEYEEOS_SMP_IPI_SELFTEST result=PASS
cpus=4 acked=3 ipis=3 seq=5` and `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3
acquired=3 checks=6 cpus=4`; over ~0.6 s the BSP timer advances (+139 ticks,
+153 IRQs) and AP timer ticks/IRQs advance by +151/150/146; APs keep their
stacks and never context-switch in this pre-demo suite (switches=0) while the
BSP scheduler switches (17 → 38); `hardening` reports `YEEYEEOS_HARDENING
stack_guards shell=unmapped
ist=unmapped idle_kworker_user=unmapped ap_ist1=unmapped` and
`YEEYEEOS_HARDENING_DONE result=PASS`; and `status` reports `cpu: 4 online of 4
per-CPU slot(s)`. Evidence: 6/6 checks in 10.4 s, `apirq-test-results.json`,
and local `apirq-serial-0.3.0.log`.

The IPI suite (`tests/ipi_test.py`) boots one fresh QEMU q35 session with
`-smp 4` and checks five results: boot logs the IPI barrier (`result=PASS
cpus=4 acked=3 ipis=3 seq=5`), the cross-CPU spinlock contention marker
(`busy=3 acquired=3 checks=6 cpus=4`), and the 4-CPU AP timer self-test;
`percpu` reports 4 CPUs online with distinct stacks and IST1 stacks, TSS `0x28`,
all IST1 guards unmapped, `ipis=0` on the BSP, `ipis=7/5/3` on APs 1–3, and one
shared `tlb_seq=7`; the `user` shell demo completes with all APs online
(`spawned=7 exited=5 faults=2`) while 14 guard/unmap TLB shootdowns advance
`tlb_seq` from 7 to 21 and deliver 42 IPIs in total (AP deltas +13/+13/+14,
BSP +2; AP totals 20/18/17); after a 0.5 s idle interval each AP's timer
ticks/IRQs advance by 138/135/133, AP context switches stay frozen at 4/8/11, AP
IPI counts stay frozen at 20/18/17, AP reschedule counters stay frozen at 7/1/7,
and the BSP switches 55 → 75; and `hardening` reports `ap_ist1=unmapped` with
`status` showing `cpu: 4 online of 4 per-CPU slot(s)`. Evidence: 5/5 checks in
13.12 s, `ipi-test-results.json`, and local `ipi-serial-0.3.0.log`.

The SMP scheduler suite (`tests/smp_sched_test.py`) boots one fresh QEMU q35
session with `-smp 4` and checks six results: all 4 CPUs are online with
`present=4 online=4`, distinct stacks, and zero AP context switches/dispatches
and reschedule counters before any user task exists; the `user` demo completes
with child PID 7, blocking `pipe-read`, message queue, `waitpid` status 7,
`brk`/guard, `prio`/`sleep`, both isolated faults, and SSE/AVX preserved; after
the demo AP user dispatches are 3/5/4 (total 12), AP switches 5/6/7, AP last
PIDs 1/2/5, and BSP dispatches 3; idle APs receive vector 49 reschedule IPIs
that wake them from idle wait (`resched_ipis=2/1/5`, matching
`resched_wakes=2/1/5`, BSP 0); APs are back on their idle stacks (`0xad8000`,
`0xadd000`, `0xae2000`) with TSS `0x28`, unmapped IST1 guards, and shared
`tlb_seq=21`; over a 0.5 s idle interval AP timer ticks advance by 136/133/133,
AP switches/dispatches, IPIs, and reschedule counters stay frozen at 5/6/7,
19/19/17, and 2/1/5, the BSP keeps switching (73 → 127), and the shell answers
`echo sched alive`. Evidence: 6/6 checks in 17.62 s, `smp-sched-test-results.json`,
and local `smp-sched-serial-0.3.0.log`.

The stress suite (`tests/stress_test.py`) boots one fresh QEMU q35 session with
`-smp 4` and checks five results: boot brings four CPUs online (`tlb_seq=7`,
AP IPIs 7/5/3, AP switches=0); the `stress` shell command reports
`YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32 lock_ops=3072 pmm_ops=3072
heap_ops=3072 guard_ops=128 fail=0`; the shared `tlb_seq` advances 7 → 167
(+160 = 32 stress barriers + 128 guard shootdowns), every AP receives 160 more
IPIs, the BSP receives none, AP switches stay 0, and stacks/TSS/IST1 guards stay
stable; PMM free pages return to 61,479 and the heap returns to 0 KB in 0 blocks;
and `hardening` reports `ap_ist1=unmapped`, `status` shows 4 online of 4, and
`echo stress alive` answers. Evidence: 5/5 checks in 14.06 s,
`stress-test-results.json`, and local `stress-serial-0.3.0.log`.

The kernel-task AP suite (`tests/ktask_test.py`) boots one fresh QEMU q35
session with `-smp 4` and checks five results: before any kernel-task AP
dispatch is enabled, AP kernel dispatch and user dispatch counters are zero;
the `ktasks` shell command passes and reports
`YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1
loops_before=6 loops_after=9`; per-AP lines show CPU1 delta 3 kernel dispatches,
CPU2/3 delta 0, and all user dispatch deltas 0, with AP1 at
`kernel_dispatches=3 switches=6 last_kernel_slot=2` and kworker `owner_cpu=1`;
after disable, AP kernel dispatch counters stay frozen [3,0,0], AP switches
[6,0,0], AP user dispatches [0,0,0], and kworker returns to CPU0 as loops
advance 13 → 19 while AP timer ticks advance +263/265/270; the later `user`
demo still runs on APs with user dispatches [5,3,6] and AP kernel dispatch
counters frozen at [3,0,0]. Evidence: 5/5 checks in 21.0 s,
`ktask-test-results.json`, and local `ktask-serial-0.3.0.log`.

The hardening suite (`tests/hardening_test.py`) boots one status session and
seven fault-injection sessions. It checks the boot hardening self-test, the
`hardening` status output (including `ap_ist1=unmapped`), and panics for: writes
to the shell stack guard (CR2 `0x1a9000`), IST1 guard (`0x141000`), and allocated
user kernel-stack guard (`0xad3000`) (#PF error `0x2`); writes to RX text
(`0x100000`) and R/NX rodata (`0x117000`) (error `0x3`); execution of RW/NX
kernel data (`0x154010`, error `0x11`); and a real local-buffer overflow caught
by `__stack_chk_fail` (`kernel stack canary corrupted`). Evidence: 10/10 checks
in 59.76 s.

## Build artifacts and hashes (tested release)

| Artifact | Bytes | SHA-256 |
| --- | ---: | --- |
| `build/kernel.elf` | 149,256 | `918d226a457b20ea3ee417b9d6d6c716fafa50560bb69e270b393c326b3a6d48` |
| `build/efiboot.img` | 4,194,304 | `2e2aa8997e0cd7e63b1c6f54c053226fa3e9156593c9a14f047f0b7a57b34264` |
| `build/YeeYeeOS-0.3.0-devpreview-x86_64.iso` | 4,571,136 | `0dec22a632083fb5f5494b3e51ed73b12658b3b9d791e7b66314cb37b6ea1dce` |
| `build/ap_trampoline.bin` | 139 | `8d788b0b81037ecc4f68704d94ad82f94c479bd0906631268b654bfbbd88f787` |
| `build/user/demo.bin` | 3,880 | `f1b0f50109436f9a9fee778d163ca714b40a9f0e1c61749218ef845317ed182d` |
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
  `0xfee00000`; 3,126,855 counts over 5 PIT ticks → 625,371 counts/tick; system
  ticks 130 → 195 between two `ticks` reads at 100 Hz. The bootstrap CPU owns
  the system tick and keyboard; every online CPU runs its own LAPIC timer and
  can schedule READY ring-3 tasks from the shared run queue (see below).
- **SMP groundwork (`kernel/core/spinlock.c`, `percpu.c`):** test-and-set
  spinlocks use `xchgl` with pause backoff, `spin_trylock`, owner CPU ID
  diagnostics, and `spin_lock_irqsave`/`spin_unlock_irqrestore`; the 100 Hz tick
  counter is protected by `g_tick_lock` (`timer_tick` spin_lock, `pit_ticks`
  irqsave). On the bootstrap CPU, a timer-IRQ probe observes real contention
  (trylock fails while held, succeeds after release), verified at boot. Per-CPU
  state (`CpuState`, 192 bytes of fields in 16 slots with a 192-byte stride,
  64-byte aligned) is reached through `IA32_GS_BASE`; offset 0 is a self pointer
  and `percpu_current()` reads `%gs:0`. Offsets 16/24 hold the per-CPU syscall
  kernel-stack top and temporary user RSP (`syscall_entry.S` reads them through
  `%gs`), and offset 32 holds the current task slot (`None` when idle). Other
  fields record kernel stack top, IRQ count (incremented on every vector < 48
  in `isr_dispatch` via atomic add), context switches, per-CPU `timer_ticks`
  (vector 32), per-CPU `ipi_count` and `tlb_seq` (vector 48), vector 49
  `resched_ipis`/`resched_wakes` and the AP `idle_waiting` flag, per-CPU LAPIC
  calibration (`timer_per_tick`, `timer_calib_counts`, `timer_calib_ticks`,
  `timer_calib_ok`), user dispatch
  count, last dispatched PID, kernel dispatch count, last kernel-task slot,
  CPU/APIC IDs, present/online flags, and the loaded TSS selector (`0x28`). New leaf spinlocks protect serial/log output
  (`g_serial_lock`, `g_log_lock`), the PMM bitmap and quotes (`g_pmm_lock`), the
  kernel heap (`g_kheap_lock`), the shared identity-map mutators (`g_vmm_lock`,
  which nests over `g_ipi_lock` and `g_pmm_lock`), the stress worker counter
  (`g_stress_lock`, taken under `g_ipi_lock` during stress), and the shared
  scheduler state (`g_sched_lock`).
  `percpu_register_madt_cpus()` registers stored MADT APIC IDs as slots (CPU0
  starts online; MADT APs start offline and are brought online by AP startup).
  Boot self-tests check the GS self-pointer, BSP fields (including TR `0x28`),
  duplicate prepare, a synthetic offline slot lifecycle, trylock failure, IF
  save/restore, and timer-IRQ contention; they emit `YEEYEEOS_PERCPU_SELFTEST`,
  `YEEYEEOS_SPINLOCK_SELFTEST`, and `YEEYEEOS_SPINLOCK_CONTENTION`. Shell
  `percpu` prints slots (with markers `YEEYEEOS_PERCPU`/`YEEYEEOS_PERCPU_CPU`
  including `timer_ticks`, `tss`, `ist1`, `ist1_guard`, `ipis`, `tlb_seq`,
  `resched_ipis`, `resched_wakes`, `timer_per_tick`, `timer_calib_ticks`,
  `timer_calib_counts`, `timer_calib_ok`, `kernel_dispatches`, and
  `last_kernel_slot`),
  and `status` adds the online/slot count. **Limits:** one global scheduler lock
  serializes task-table access, descriptor/IPC blocking coordination, keyboard
  queue access, console wait coordination, and context switches; it is held
  across a switch and released by the task that runs next. Shell and the
  global idle task stay on CPU0; opt-in `sched_set_ap_kernel_dispatch()`
  (`ktasks`, see the kernel-task AP bullet) lets APs run kworker while enabled.
  READY user work (and kworker when that opt-in is enabled) sends vector 49
  reschedule IPIs to idle APs, which pull the new tasks at once; there is no
  call IPI or cross-CPU kernel preemption. Each AP calibrates its own LAPIC
  timer against the 100 Hz system tick. A bounded `stress` shell command/suite
  exercises cross-CPU lock, PMM, heap, and TLB-guard paths (5/5 checks on
  `-smp 4`); it is not a continuous fuzzer, and per-process page-table mutations
  are not covered by `g_vmm_lock`. The kernel reserves GS base in ring 0 and ring 3 (no `swapgs`;
  user GS/TLS is unsupported).
- **AP startup (`kernel/arch/x86_64/smp.c`, `ap_trampoline.S`):** the bootstrap
  CPU copies the 139-byte standalone-linked trampoline blob to reserved low page
  `0x8000`, maps it RX (read-only executable, no W+X), and writes the kernel
  PML4, AP stack top, CPU slot, EFER bits, GDTR, and `ap_entry64` address into
  reserved RW/NX page `0x9000` (temporary GDT at `0x9100`). Each offline MADT AP
  gets 4 PMM stack pages plus a 5th page made an unmapped guard, then LAPIC INIT
  (`0x4500`, wait 2 ticks) and SIPI vector `0x08` (`0x608`), with a second SIPI
  retry after 40 ticks (to cover the 10-tick AP calibration) and up to 100
  ticks to observe the slot online. The
  trampoline runs in real mode at `0x8000:0`, loads the temp GDT, enters 32-bit
  protected mode, sets CR4.PAE, CR3, EFER.LME (+NXE when supported), and
  CR0.PG|WP, then enters 64-bit mode and jumps to `ap_entry64` with the AP stack.
  `ap_entry_c` loads the shared IDT, installs the AP's own GDT/TSS (TR `0x28`)
  with its IST1 stack, then runs `apic_ap_start(&per_tick, &counts, &ticks)`: it
  enables the AP's LAPIC, confirms its ID, waits for a 100 Hz system-tick edge
  with `pit_ticks_peek()`, measures a one-shot maximum LAPIC count over 10
  system ticks, computes `per_tick = counts / ticks`, and starts its periodic
  vector 32 timer at that rate. `percpu_init_ap` verifies the CPUID APIC ID and
  `%gs:0` self pointer, stores the stack top and TSS selector, and release-stores
  its own slot online; `percpu_record_timer_calibration()` then records the
  measured rate/counts/ticks/success flag. AP then calls
  `cpu_enable_ap_features()`, `syscall_init()`, and
  `sched_ap_start()`, entering the scheduler idle loop that pulls READY user
  tasks (and AP-eligible kernel tasks when opt-in AP kernel dispatch is
  enabled) (`sti; hlt` when none is ready; woken by a vector 49 reschedule IPI
  or its own timer tick). The BSP verifies the TSS selector,
  guarded IST1 stack, calibration fields (`timer_calib_ok=1`, non-zero values),
  and at least two timer IRQs with zero context switches,
  then logs `YEEYEEOS_AP_ONLINE ... tss=0x28 ist1=... ist1_guard=unmapped
  timer=32 hz=100 per_tick=...`, `YEEYEEOS_AP_CALIBRATION cpu=...
  per_tick=... counts=... ticks=... bsp_per_tick=...`, and
  `YEEYEEOS_AP_TIMER ... per_tick=...`, and `YEEYEEOS_SMP_SELFTEST`
  passes only when online equals present and every AP has timer ticks. Observed
  on QEMU `-smp 2`: trampoline 139 bytes, `present=2 online=2 aps_started=1
  ap_timers=1`, CPU1 APIC 1 at stack `0xad8000`, IST1 `0x124000`, zero context
  switches before the demo, `AP_CALIBRATION cpu=1 per_tick=622517
  counts=6225172 ticks=10 bsp_per_tick=624466`, CPU1 timer ticks 294 → 386. **Limits:** AP startup needs
  APIC mode (PIC/PIT fallback cannot send IPIs); each AP calibrates its LAPIC
  timer against the shared 100 Hz system tick, not a per-AP PIT;
  idle APs are woken by a vector 49 reschedule IPI or their own timer tick.
- **AP interrupts and per-AP TSS/IST1 (`gdt.c`, `apic.c`, `smp.c`, `isr.S`):**
  the BSP prepares a per-AP GDT copy (same code/data selectors as the BSP
  table), a per-AP 64-bit TSS (RSP0 = AP stack top, IST1 = top of its own 4 KiB
  stack with an unmapped 4 KiB guard page below it), and unmaps that guard
  before SIPI (`gdt_prepare_ap()`); tables live in static per-CPU arrays for up
  to 16 slots. Each AP loads its own GDT and runs `ltr 0x28` (`gdt_ap_install()`),
  reports the loaded TR through `percpu_init_ap()`, and enables its LAPIC
  (`apic_ap_start()`: APIC_BASE global enable, xAPIC mode, TPR 0, SVR vector 47,
  LINT0/LINT1/error masked, timer divide-by-16, 10-tick one-shot calibration
  against the 100 Hz system tick, periodic vector 32 at its own measured
  rate) after confirming LAPIC ID equals CPUID APIC ID.
  With interrupts disabled during setup, the AP marks its slot online and then
  loops `sti; hlt`. Vector 32 on every CPU calls `sched_timer_irq(regs)` after
  incrementing that CPU's `irq_count`/`timer_ticks` and sending its LAPIC EOI;
  only CPU0 calls `timer_tick()`, wakes sleepers, and ages waiters, while an AP
  timer IRQ can preempt its current ring-3 task at slice end or pick a READY
  user task (or AP-eligible kernel task when opt-in dispatch is enabled) when
  its pull loop wakes. The BSP treats keyboard IRQ1 specially
  (keyboard queue shared under the scheduler lock). The `percpu` shell command
  prints `tss`, `ist1`, and `ist1_guard` per slot; `hardening` reports
  `ap_ist1=unmapped`. Verified on QEMU `-smp 4`: `YEEYEEOS_SMP_SELFTEST
  result=PASS present=4 online=4 aps_started=3 ap_timers=3`; CPU1–3 (APIC 1–3)
  use stacks `0xad8000`, `0xadd000`, `0xae2000` and IST1 stacks `0x124000`,
  `0x126000`, `0x128000`, CPU0 uses stack `0x1ba000` and IST1 `0x143000`; all
  four TSS selectors are `0x28`; all IST1 guards are unmapped; each AP measured
  its own rate with 10-tick calibration (CPU1 631633/6316330, CPU2
  631568/6315680, CPU3 639939/6399390 vs BSP 5-tick 631877/3159385, stored as
  `timer_per_tick`/`timer_calib_counts`/`timer_calib_ticks`/`timer_calib_ok=1`);
  over ~0.6 s in
  the pre-demo AP interrupt suite every AP's `timer_ticks` and IRQs advance by
  151/150/146 while AP `switches=0` and BSP switches 17 → 38 (APs do switch once user
  tasks exist; see the scheduler and scheduler-suite bullets). **Limits:** only
  xAPIC mode and QEMU `-smp 2`/`-smp 4` are verified; each AP calibrates against
  the shared 100 Hz tick, not a per-AP PIT; vector 48 IPIs handle TLB shootdown and lock probing and vector
  49 reschedule IPIs wake idle APs, but there is no call IPI; only one IOAPIC
  keyboard route exists (to the BSP).
- **Cross-CPU IPIs, TLB shootdown, reschedule IPI, lock coverage, and stress
  (`apic.c`, `isr.S`, `idt.c`, `smp.c`, `vmm.c`, `spinlock.c`, `stress.c`,
  `percpu.c`, `sched.c`, `shell.c`):** vectors 48 and 49 are installed in the
  IDT; vector 48 is delivered as a fixed-delivery physical LAPIC IPI
  (`apic_send_ipi()`, vectors below 48 rejected). `smp_tlb_shootdown(va)`
  serializes one request under an IRQ-safe spinlock, publishes a sequence number
  and the target virtual address, sends vector 48 to every other online CPU, and
  waits until each CPU's per-CPU `tlb_seq` acknowledges it; a timeout panics
  with `TLB shootdown timeout`. On an AP, `smp_ipi_irq()` executes `invlpg`,
  runs the spinlock probe when armed, runs the stress worker when the request
  carries stress iterations, atomically increments `ipi_count`, release-stores
  the sequence, and sends EOI. Vector 49 is the reschedule IPI:
  `smp_resched_ipi_idle_aps()` sends it under `g_sched_lock` to idle APs, and
  `smp_resched_irq()` (no locks) increments `resched_ipis` and, when
  `idle_waiting` is set, `resched_wakes`, then sends EOI. `vmm_guard_page()` and
  `vmm_unguard_page()` take the IRQ-safe `g_vmm_lock`, change the PTE, and call
  `smp_tlb_shootdown()` after their local `invlpg` while still holding it, so
  dynamic kernel-stack guard changes are serialized and flushed on every online
  CPU (no-op before APIC mode or before any AP is online);
  `vmm_make_identity_rx()` and `vmm_harden_kernel_image()` also take
  `g_vmm_lock`. Lock order is `g_vmm_lock` → `g_ipi_lock` →
  `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock` (the VMM 2 MiB split also takes
  `g_pmm_lock` under `g_vmm_lock` before any shootdown). `CpuState` gains
  `ipi_count` and `tlb_seq`; `percpu` prints `ipis` and `tlb_seq`. Boot runs a
  one-IPI barrier self-test (`YEEYEEOS_SMP_IPI_SELFTEST`: on `-smp 4`,
  `result=PASS cpus=4 acked=3 ipis=3 seq=5`; on `-smp 2`, `cpus=2 acked=1
  ipis=1 seq=1`; on `-smp 1`, `cpus=1 acked=0 ipis=0`) and a real cross-CPU
  spinlock contention test (`spinlock_xcpu_self_test()`): with BSP interrupts
  disabled it holds a probe lock while an IPI barrier makes every AP's handler
  try the lock (all fail), releases it and sends a second barrier (all acquire),
  emitting `YEEYEEOS_SPINLOCK_XCPU_CONTENTION busy=3 acquired=3 checks=6 cpus=4`
  on `-smp 4` (`busy=1 acquired=1 checks=2 cpus=2` on `-smp 2`; `cpus=1
  skipped=1` on `-smp 1`). Boot-time AP guard unmaps trigger four shootdowns on
  `-smp 4` (AP1 7 IPIs, AP2 5, AP3 3; shared `tlb_seq=7`). Any CPU can initiate
  a shootdown; CPUs waiting for `g_ipi_lock` keep interrupts enabled with a
  `spin_trylock`/`sti`/`pause`/`cli` loop so they can still answer IPIs, and
  APs initiated one shootdown during the demo in the final IPI run (BSP
  `ipis=1`). `smp_ipi_wait_all_work(va, stress_iters)` holds `g_ipi_lock` across
  the wait and never runs under the scheduler lock; when `stress_iters != 0`,
  the issuing CPU runs `smp_stress_worker()` after sending the IPIs and every AP
  handler runs it before acknowledging. `smp_stress_ipi_all(iters)` uses address
  `&g_ipi_seq`; with no APs online it runs the worker directly. In the `-smp 4`
  IPI suite, the ring-3 user demo runs with all APs online: 14 more shootdowns
  advance `tlb_seq` from 7 to 21 and deliver 42 IPIs in total (expected 14 × 3):
    AP deltas +13/+13/+14 (totals 20/18/17) and BSP +2. AP context switches are
  no longer zero after user tasks run (frozen at 4/8/11 in the idle check), while AP
  IPI counts and switches stay frozen during idle; AP `resched_ipis`/
  `resched_wakes` are 7/1/7 and also stay frozen during idle. The `stress` shell
  command runs 32 rounds; each round broadcasts a vector 48 IPI that runs 24
  worker iterations per online CPU (`g_stress_lock` increment, PMM page
  allocate/write/verify/free, 64-byte heap allocate/write/verify/free) before
  acknowledgement, then guards and unguards a scratch page twice. On `-smp 4` it
  reports `YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32 lock_ops=3072
  pmm_ops=3072 heap_ops=3072 guard_ops=128 fail=0`, `tlb_seq` 7 → 167 (32
  barriers + 128 guard shootdowns), AP IPI deltas +160 each, BSP delta 0, AP
  switches 0, and PMM/heap back at baseline. **Limits:** `vmm_guard_page()`'s
  rare 2 MiB split path flushes only the local CR3 and is not used after AP
  startup; only one address per request is invalidated; no cross-CPU call IPI
  or shootdown range yet; vector 49 reschedule IPIs only wake idle APs; the
  stress command is a bounded shell-triggered QA workload, not a continuous
  fuzzer, and per-process page-table mutations are not covered by `g_vmm_lock`.
- **Kernel tasks on APs (`kernel/scheduler/sched.c`, `kernel/core/percpu.c`,
  `kernel/core/shell.c`, `kernel/include/kernel.h`):**
  `sched_set_ap_kernel_dispatch()` enables an off-by-default AP path for READY
  kernel tasks other than the CPU0 shell and global idle task; the built-in
  kworker is the first user. `CpuState` records `kernel_dispatches` and
  `last_kernel_slot`; `percpu_note_kernel_dispatch()` updates them for non-user
  dispatches, and `wake_sleepers_locked()` kicks idle APs for kworker while
  enabled. The `ktasks` QA command enables the path while the shell keeps CPU0
  busy, waits for three kworker dispatches on APs, disables it, and prints
  `YEEYEEOS_AP_KTASK_CPU` lines plus
  `YEEYEEOS_AP_KTASK result=PASS cpus=4 ap_dispatches=3 ap_cpus=1 owner_cpu=1
  loops_before=6 loops_after=9`. AP1 reports `kernel_dispatches=3`,
  `switches=6`, `last_kernel_slot=2`, and zero user dispatches; idle stacks/TSS
  restore, kworker returns to CPU0 after disable, and a later user demo runs
  on all APs with AP kernel dispatches frozen. `tests/ktask_test.py` covers
  these checks on `-smp 4` (5/5). **Limits:** opt-in path only, kworker is the
  only non-user task it dispatches, shell/global idle stay CPU0, kernel tasks
  are not preempted, no call IPI.
- **CPU state and isolation:** CPUID-gated FXSR/SSE, XSAVE/AVX, SMEP and SMAP.
  The tested host reports `YEEYEEOS_CPU_STATE fpu=xsave sse=on smep=on smap=on
  avx=on`. CR4.OSXSAVE and XCR0 = x87|SSE|AVX are enabled (AVX-512 stays off).
  Each task has a 64-byte-aligned 4096-byte XSAVE area, initialized clean and
  switched with XSAVE64/XRSTOR64 (FXSAVE/FXRSTOR fallback). XMM0/XMM1 and YMM2
  survive preemption and yield (`sse=ok`, `avx=ok`), including when user tasks
  run on application processors: `cpu_enable_ap_features()` applies the same
  CR0/CR4/XCR0/EFER settings on every AP and `syscall_init()` loads SYSCALL
  MSRs there, while `syscall_entry.S` reads the per-CPU syscall stack through
  `%gs`.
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
  Boot logs `YEEYEEOS_HARDENING_SELFTEST result=PASS`. Shared identity-map
  guard/unguard, trampoline RX, and image permission changes are serialized by
  the IRQ-safe `g_vmm_lock`; guard/unguard hold it across the vector 48 TLB
  shootdown. Shell commands
  `hardening` (status, including `ap_ist1=unmapped`) and
  `fault <stack|ist|kstack|text|rodata|nx|canary>` (QA) are present. Fault cases
  in the final run: shell guard CR2 `0x1a9000`, IST1 guard `0x141000`, allocated
  kstack guard `0xad3000` (error `0x2`); text `0x100000` and rodata `0x117000`
  (error `0x3`); NX data `0x154010` (error `0x11`); canary overflow →
  `YEEYEEOS_STACK_GUARD_FAIL` + software panic. The allocated kstack guard
  address is dynamic and varies by boot.
- **Scheduler (multi-CPU):** preemptive priority scheduler with aging (2-tick
  slice, max 12 task slots: shell, idle, kworker, and 9 user slots). Ready user
  tasks age up to +5 priority after 20 ticks; idle is priority 0. Shell and
  global idle stay on CPU0; the opt-in `sched_set_ap_kernel_dispatch()` path
  (`ktasks`) lets APs also pick READY non-shell kernel tasks such as kworker
  while enabled (off by default). Every AP runs the scheduler idle loop
  (`sched_ap_start()`), waits in `sti; hlt` when no READY eligible task exists
  (with `idle_waiting` set under the lock), and pulls the next READY eligible
  task round-robin from the shared run queue when woken by a vector 49
  reschedule IPI, its own calibrated timer tick, or after a switch. One global `g_sched_lock` (IRQ-safe)
  covers the task table, descriptor tables, IPC state, keyboard queue, and
  console/blocking wait coordination; it is held across context switches and
  released by the task that runs next (`task_start_asm`, `syscall_ret_first`,
  and the idle/kworker entry paths call `sched_release_sched_lock()`).
  Migration happens at scheduling points; idle APs use a per-CPU idle context
  (`g_ap_idle_rsp`/`g_ap_idle_fpu`). `sched_begin_user_batch()`/
  `sched_end_user_batch()` keep APs from pulling user tasks until all six demo
  PIDs exist, preserving the PID-based demo roles, then release kicks idle APs.
  When a user task becomes READY (spawn, fork, batch release, CPU0 sleeper wake,
  IPC/console wake, parent wake on exit/fault), plus the kworker sleeper wake
  while AP kernel dispatch is enabled, wake paths send vector 49 reschedule
  IPIs to idle APs; the handler takes no locks and does not preempt a running
  task. A user task on an AP is preempted by that AP's timer when its slice
  expires; kernel tasks are not preempted. The `sched` command prints
  `SCHEDULER (multi-CPU, priority + aging)`, per-CPU `cpuN: switches=...
  user_dispatches=... last_pid=... resched_ipis=... resched_wakes=...
  kernel_dispatches=... last_kernel_slot=...` lines, and `YEEYEEOS_SCHED`
  markers, plus the task list with `cpu=` and kworker loop count.
  `YEEYEEOS_KTHREAD name=kworker ready` proves the kernel thread runs.
  **Limits:** one global lock serializes scheduling and system calls across
  CPUs; AP kernel dispatch is opt-in and kworker-only (shell/global idle stay
  CPU0); there is no call IPI or cross-CPU kernel preemption; idle APs are
  woken by vector 49 reschedule IPIs (or their calibrated timer tick).
- **Process lifecycle:** `fork()` clones the user address space (including heap
  pages), file descriptors, priorities, heap bounds, and live FPU/SSE/AVX state;
  the child resumes through `syscall_ret_first` (which releases the scheduler
  lock) with RAX = 0 and may run on any CPU. `exec(program_id)` with id 1 loads
  the embedded static ELF64 child through a strict loader (validates ELF64
  little-endian x86-64 ET_EXEC, PT_LOAD bounds, page congruence, overlap, entry
  inside an executable segment), replaces CR3 and the address space, and keeps
  file descriptors. `waitpid()` blocks until a child zombie exists, copies the
  32-bit exit status, and reaps the child. `exit` closes descriptors and leaves
  a zombie for the parent or shell. Fault exits also close descriptors. Spawn
  and fork reserve a task slot and PID under `g_sched_lock`, then do PMM/VMM/
  guard work outside the lock; reaping detaches the zombie under the lock and
  tears down address space and stack outside it.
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
  or message state changes. IPC state, pipe reference helpers, console wait
  coordination (`sched_block_console_locked`, `sched_console_input_locked`) and
  keyboard queue access share `g_sched_lock`; pipe/message data operations take
  the IPC spinlock inside that lock.
- **Wait states and timers:** separate console, IPC, child-wait, and sleep wait
  states; the 100 Hz system tick on CPU0 wakes sleepers (`sleep(ticks)`) via the
  LAPIC timer (or PIT fallback); a dedicated idle task runs `sti; hlt` when no
  other kernel task is runnable, and every AP has its own idle context in the
  scheduler pull loop. General priority aging wakes waiting user tasks. Timer
  IRQ vector 32 calls `sched_timer_irq(regs)` on every CPU: CPU0 advances the
  system tick and wakes sleepers, and any CPU preempts its current ring-3 task
  when the 2-tick slice expires or picks READY user work (or kworker when
  opt-in AP kernel dispatch is enabled) when its AP idle loop wakes on a vector
  49 reschedule IPI or timer tick. Kernel tasks still reschedule only at
  explicit waits; there is no cross-CPU kernel preemption and no call IPI.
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
  - Child PID 7: after `fork` it sleeps 2 ticks so the parent deterministically
    reaches its empty-pipe read and blocks; it then execs the static ELF64
    program, logs `exec=ok`, writes `hello-pipe` to fd 4, sends `hello-msg` on
    key 1, exits status 7.
- **Observed final-run values:** PMM tracked 63,944 pages (249 MiB); 63,598
  pages free at PMM report (346 used, including the larger kernel image and
  static BSS). The W^X split allocates 2,048 page-table pages and the 128 KiB
  heap uses 32 pages; after demo and shell reap 61,518 pages are free (2,426
  used) on `-smp 1`. 10 step reports, 9 PID transitions, step ticks 641–936. 7
  spawned, 5 exited, 2 faults, kworker loops=11. APIC suite: 5/5 checks in
  7.13 s (3,126,855 counts over 5 PIT ticks → 625,371 counts/tick, ticks
  130 → 195). Per-CPU suite: 5/5 checks in 7.66 s (`-smp 2`: present=2,
  online=2, GS base `0x153400`, CPU0 stack `0x1ba000`, IST1 `0x143000`,
  irqs 132 → 251, timer_ticks 118 → 223, switches=37, ipis=0, tlb_seq=3,
  `per_tick=624719 counts=3123595 ticks=5`; CPU1 stack `0xad8000`, IST1
  `0x124000`, irqs 95 → 203, timer_ticks 95 → 203, switches=0 (no user tasks
  in this suite), ipis=3 tlb_seq=3, resched_ipis=0, resched_wakes=0,
  `per_tick=635181 counts=6351819 ticks=10`; spinlock contention busy=1,
  acquired=1, checks=2; IPI selftest cpus=2 acked=1 ipis=1 seq=1; xcpu
  contention busy=1 acquired=1 checks=2). AP startup suite: 6/6 checks in
  9.82 s (139-byte trampoline, CPU1 APIC 1 stack `0xad8000`, IST1 `0x124000`,
  TSS `0x28`, irqs 114 → 245, timer_ticks 294 → 386, `AP_CALIBRATION cpu=1
  per_tick=622517 counts=6225172 ticks=10 bsp_per_tick=624466`, CPU0 irqs
  143 → 264, switches=36; same IPI/xcpu markers). AP
  interrupt suite: 6/6 checks in 10.4 s (`-smp 4`: 4 online of 4, CPUs 1–3
  online and timed, AP stacks `0xad8000`, `0xadd000`, `0xae2000`, AP IST1s
  `0x124000`, `0x126000`, `0x128000`, CPU0 stack `0x1ba000` and IST1
  `0x143000`; each AP's 10-tick calibration matches `percpu`
  (631633/6316330, 631568/6315680, 639939/6399390 vs BSP 631877/3159385);
  over ~0.6 s AP ticks and AP IRQs advance by +151/150/146, BSP
  +139 ticks/+153 IRQs; BSP switches 17 → 38, AP switches 0 in this pre-demo
  suite; IPI selftest seq=5, xcpu busy=3 acquired=3 checks=6; `hardening`
  reports `ap_ist1=unmapped`). IPI suite: 5/5 checks in 13.12 s (`-smp 4`: IPI
  selftest cpus=4 acked=3 ipis=3 seq=5, xcpu busy=3 acquired=3 checks=6 cpus=4;
  AP ipis 7/5/3, BSP ipis=0, tlb_seq=7 after boot; user demo completes with
  seq +14, total IPI delivery +42 (AP deltas +13/+13/+14, BSP +2), tlb_seq=21
  and AP ipis 20/18/17; AP switches frozen at 4/8/11, AP reschedule counters
  frozen at 7/1/7, BSP switches 55 → 75, AP timer ticks +138/135/133 over
  0.5 s). SMP scheduler suite: 6/6 checks in 17.62 s (`-smp 4`: AP
  switches/dispatches and reschedule counters 0 at baseline; demo done
  `spawned=7 exited=5 faults=2 free_pages=61479`; post-demo AP user dispatches
  3/5/4 (total 12), AP switches 5/6/7, AP last PIDs 1/2/5, BSP dispatches 3;
  idle APs woken by vector 49 reschedule IPIs with
  `resched_ipis`/`resched_wakes` 2/1/5 and 2/1/5 (BSP 0); APs back on idle
  stacks with shared `tlb_seq=21`; over 0.5 s AP switches/dispatches frozen at
  5/6/7, IPIs at 19/19/17, reschedule counters at 2/1/5, AP timer ticks
  +136/133/133, BSP switches 73 → 127, shell responsive). Stress suite: 5/5
  checks in 14.06 s (`-smp 4`: baseline `tlb_seq=7`, AP IPIs 7/5/3, AP
  switches=0; `YEEYEEOS_SMP_STRESS result=PASS cpus=4 rounds=32
  lock_ops=3072 pmm_ops=3072 heap_ops=3072 guard_ops=128 fail=0`; `tlb_seq`
  7 → 167 (+160 = 32 barriers + 128 guard shootdowns), AP IPI deltas +160
  each, BSP delta 0, AP switches 0, stacks/TSS/IST1 guards stable; PMM free
  pages 61,479 → 61,479 and heap 0 KB/0 blocks → 0 KB/0 blocks; hardening PASS
  with `ap_ist1=unmapped`, status 4 online of 4, shell answers `echo stress
  alive`). Kernel-task AP suite: 5/5 checks in 21.0 s (`-smp 4`: baseline AP
  kernel dispatches 0; `ktasks` PASS with `ap_dispatches=3 ap_cpus=1
  owner_cpu=1 loops_before=6 loops_after=9`; AP1 `kernel_dispatches=3
  switches=6 last_kernel_slot=2`, CPU2/3 delta 0, all user dispatch deltas 0;
  after disable AP kernel dispatches frozen [3,0,0], AP switches [6,0,0], AP
  user dispatches [0,0,0], kworker back on CPU0 loops 13 → 19, AP timer ticks
  +263/265/270; later `user` demo AP user dispatches [5,3,6] with AP kernel
  dispatches frozen [3,0,0]). Hardening suite: 10/10 checks in 59.76 s;
  `hardening` reports text=RX, rodata=R-NX, data=RW-NX, nx=active, and all
  guards unmapped (shell, IST, idle/kworker/user kstacks, AP IST1).
- **Documentation and evidence:** this file, README, ARCHITECTURE, BUILD,
  SYSCALLS, SECURITY, HARDWARE_COMPATIBILITY, ROADMAP, fresh
  `documentation/test-evidence/boot-test-results.json`,
  `apic-test-results.json`, `percpu-test-results.json`,
  `smp-test-results.json`, `apirq-test-results.json`, `ipi-test-results.json`,
  `smp-sched-test-results.json`, `stress-test-results.json`,
  `ktask-test-results.json`, `hardening-test-results.json`, local serial
  logs, and five fresh screendumps. The regenerated screenshots were not
  visually inspected in this increment.

## Not built or not verified in 0.3.0 (honest gaps)

The 0.3.0 roadmap also listed platform and other advanced items. Kernel stack
and IST guard pages, kernel W^X, the guard/W^X/canary fault-injection tests,
ACPI MADT parsing, the LAPIC timer, IOAPIC keyboard routing, SMP groundwork
(spinlocks, GS-based per-CPU state, MADT CPU slots), INIT/SIPI AP startup with a
low-memory trampoline, per-AP GDT/TSS/IST1 tables, per-AP timer calibration
and LAPIC timer idle loops, vector 48 IPIs with TLB shootdown, a cross-CPU spinlock contention
probe, multi-CPU scheduling of ring-3 user tasks, per-CPU syscall/TSS state,
vector 49 reschedule IPIs that wake idle APs, shared identity-map lock coverage
(`g_vmm_lock`), the bounded cross-CPU `stress` command/suite, and an opt-in
kernel-task AP dispatch path (`sched_set_ap_kernel_dispatch()`, `ktasks` suite)
that runs kworker on APs are now implemented and verified. The items below are
**not** implemented
or not verified, so 0.3.0 is not a complete closure of every roadmap bullet:

- **KASLR / ASLR, huge-page identity mappings, demand paging, swap:** not
  implemented. The kernel is linked at fixed `0x100000`; the 4 GiB identity map
  uses 4 KiB pages after hardening (2,048 page-table pages, 8 MiB).
- **W^X without CPU NX:** CR0.WP always blocks writes to RX text and read-only
  rodata, but on a CPU without NX support the NX bit cannot make data pages
  non-executable. The tested KVM host has NX active.
- **Remaining multi-CPU limits, x2APIC, MSI, multi-IOAPIC routing, ACPI
  AML/MCFG:** ring-3 user tasks now run on application processors: APs pull
  READY user tasks round-robin from the shared run queue, use per-AP TSS RSP0,
  per-CPU syscall stacks, and per-AP XSAVE/FXS state switching, and can be
  preempted by their own LAPIC timer at slice end. Wake paths also send vector
  49 reschedule IPIs to idle APs so new user work is picked up at once. Shared
  identity-map mutators (`vmm_guard_page`, `vmm_unguard_page`,
  `vmm_make_identity_rx`, `vmm_harden_kernel_image`) are serialized by the
  IRQ-safe `g_vmm_lock` (lock order `g_vmm_lock` → `g_ipi_lock` →
  `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`). Still
  not implemented or not verified: AP kernel dispatch is opt-in and currently
  dispatches only kworker (shell/global idle stay CPU0); default-on kernel-task
  AP dispatch beyond that QA path, a call IPI, and cross-CPU kernel preemption
  are absent (vector 49 only wakes idle APs); there is no load balancer beyond
  round-robin pulling; one global scheduler spinlock (`g_sched_lock`) is held
  across context switches, so scheduling and blocking syscalls from different
  CPUs serialize; the bounded `stress` command covers shared identity-map
  lock/unguard, PMM, heap, and IPI paths, but there is no continuous cross-CPU
  stress or memory-ordering fuzzer and no cross-CPU stress of per-process
  page-table mutations; no AP exception/double-fault fault injection; no shootdown range;
  no `swapgs` (user-mode GS/TLS is unsupported). Each AP calibrates its LAPIC
  timer against the shared 100 Hz system tick, not a per-AP PIT. AP startup
  requires APIC mode; only 4-CPU QEMU `-smp 4` and
  2-CPU `-smp 2` are verified (up to 16 slots are modeled). Only one IOAPIC
  and the GSI1 keyboard route are used. The LAPIC runs in xAPIC MMIO mode with
  x2APIC/MSI disabled. ACPI AML (DSDT/SSDT), MCFG/PCIe ECAM, and power
  management are not parsed.
- **AVX-512 / XSAVE compaction / other XCR0 states:** not enabled or saved.
- **FXSAVE fallback runtime path:** implemented but not exercised because the
  KVM host supports XSAVE/AVX.
- **General kernel-thread API:** only the built-in idle and kworker tasks exist;
  no API to create arbitrary kernel threads. AP kernel dispatch is opt-in
  (`sched_set_ap_kernel_dispatch()`) and currently limited to kworker.
- **Locking model for SMP:** real test-and-set spinlocks with IRQ-safe variants
  protect the 100 Hz tick counter (`g_tick_lock`), the shared scheduler/task/
  fd/IPC-state/keyboard/console coordination (`g_sched_lock`), serial and log
  output (`g_serial_lock`, `g_log_lock`), the PMM bitmap/quotes (`g_pmm_lock`),
  the kernel heap (`g_kheap_lock`), the pipe/message pools, the IPI/TLB
  request path (`g_ipi_lock`), the shared identity-map mutators (`g_vmm_lock`),
  and the stress worker counter (`g_stress_lock`). Lock order is `g_vmm_lock`
  → `g_ipi_lock` → `g_stress_lock`/`g_pmm_lock`/`g_kheap_lock`. The single
  global scheduler lock is held across context switches and released by the
  task that runs next; spawn/fork/reap reserve or detach task slots under the
  lock and do PMM/VMM/guard work outside it. Timer-IRQ contention, the
  boot-time cross-CPU contention probe, IPI/TLB shootdown, the multi-CPU user
  demo, and the `stress` suite (32 rounds × 24 iterations × 4 CPUs = 3,072
  lock/PMM/heap operations plus 128 guard/unguard shootdowns, with PMM and heap
  returning to baseline) are tested. Remaining limits: the scheduler lock
  serializes scheduling and blocking syscalls; AP kernel dispatch is opt-in
  and kworker-only (shell/global idle stay CPU0); there is no call IPI or
  cross-CPU kernel preemption (vector 49 reschedule IPIs only wake idle APs);
  the stress command is bounded and
  shell-triggered, not continuous; `g_vmm_lock` covers only shared identity-map
  mutators, not per-process page-table mutations; calibration under sustained
  host load and long-duration memory-ordering stress are unverified.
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
`SOURCE_DATE_EPOCH=1767225600` after the kernel-task AP dispatch changes. Both clean builds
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
  increment is `463fcbb`, the AP startup increment is `4e22da2`, the AP
  interrupt (per-AP TSS/IST1 and LAPIC timer) increment is `9d48c43`, the
  IPI/TLB shootdown and cross-CPU contention increment is `3d65e00`, the
  multi-CPU scheduling increment is `7a93974`, the reschedule-IPI increment is
  `056aab1`, the per-AP timer calibration increment is `dc91437`, the
  VMM-lock and cross-CPU stress increment is `5ef3a2d`, and the kernel-task AP
  dispatch increment is `e376d11` (published on `main` on the same branch).
- Prior local commits: `5ef3a2d` (VMM lock + cross-CPU stress), `dc91437`
  (per-AP timer calibration), `056aab1`
  (reschedule IPI), `7a93974` (multi-CPU scheduling), `9d48c43` (per-AP
  TSS/IST1, LAPIC timer, AP idle loops),
  `4e22da2` (AP startup), `463fcbb` (spinlocks + per-CPU
  state), `c794a26`
  (XSAVE/AVX), `c9ee068` (CPU-state hardening + blocking read), `c3cb8e2`
  (YeeYee AI 0.2.0), `04dae96` (hardware discovery), `5638370` (OS 0.2.0),
  `5069b76` (OS 0.1.0).
