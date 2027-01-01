# Xyldara Performance 0.1

Xyldara Performance is the **Performance testing** roadmap item of 0.9.0. It
is a local, read-only performance report for XYLDARA OS: it measures the boot
breakdown, a system snapshot, and eight local micro-benchmarks, and it checks
them against low sanity thresholds.

The tool changes no system setting and uploads nothing. The only file writes
are short-lived temporary files under `/tmp` for the tmpfs benchmark; the tool
removes them before it exits. It is not a general benchmark suite and it does
not compare results with other systems.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/perf/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-perf` |
| `linux/perf/src/main.cpp` | boot/system readers, benchmarks, CLI, QML backend, markers |
| `linux/perf/qml/main.qml` | Xyldara Performance window (boot, system, benchmarks, Run) |
| `linux/perf/qml/PerfButton.qml` | Window button component |
| `linux/perf/qml/XyldaraEmblem.qml` | XYLDARA OS emblem |
| `linux/archiso/profile/airootfs/usr/share/applications/xyldara-perf.desktop` | Desktop entry |

## How it works

### Boot breakdown

`systemd-analyze time` is parsed for the components it reports (`firmware`,
`loader`, `kernel`, `initrd`, `userspace`), the total, and the time when
`graphical.target` was reached. `systemd-analyze blame` supplies up to five
slowest services. Missing components stay `-1` and `analyze_ok` is `false` if
`systemd-analyze` gives no result. In the live ISO the output is typically
`Startup finished in <kernel>s (kernel) + <userspace>s (userspace) = <total>s`
(no separate firmware, loader, or initrd line).

### System snapshot

Read-only facts from `/proc/meminfo` (total, available, used, swap),
`/proc/loadavg`, `/proc/uptime`, `/proc/cpuinfo` (model, logical count),
`/proc/sys/kernel/osrelease`, `/proc/sys/kernel/hostname`, `/etc/os-release`
(or `/usr/lib/os-release`), and `statvfs("/")` for root disk total and free
GiB. The window shows CPU, cores and load, memory, and uptime.

### Benchmarks and thresholds

Each benchmark reports `name`, `label`, `value`, `unit`, `threshold`,
`direction` (`min` or `max`), `ok`, `ms`, and `detail`. The thresholds are
**low sanity limits** for QEMU with `-m 1536 -smp 2`; they detect gross
regressions, not hardware quality. Real hardware will give different numbers.

| Name | Label | Unit | Threshold | What it measures |
| --- | --- | --- | --- | --- |
| `cpu_int` | CPU integer | Mops/s | ≥ 20 | 20,000,000 xorshift64* steps |
| `cpu_float` | CPU float | Mflop/s | ≥ 10 | 10,000,000 double multiply-add steps (4 flops each) |
| `memory_copy` | Memory copy | MiB/s | ≥ 200 | 16 MiB × 8 `memcpy` passes |
| `tmpfs_write` | tmpfs write | MiB/s | ≥ 20 | 32 MiB file + `fsync` under `/tmp` |
| `tmpfs_read` | tmpfs read | MiB/s | ≥ 100 | the same 32 MiB file read back |
| `iso_read` | ISO image read | MiB/s | ≥ 5 | the first 32 MiB of a library on the live squashfs (default `libQt6WebEngineCore.so.6`) |
| `process_spawn` | Process spawn | ms | ≤ 500 | `fork` + `exec` `/bin/true`, average of 5 |
| `app_start` | App start | ms | ≤ 2000 | `xyldara-perf version`, average of 3 |

`report` and `bench` exit 0 when all eight benchmarks are `ok`, and 4 when a
threshold fails. `info` and `report` exit 0 when the system snapshot works,
even if `systemd-analyze` is unavailable outside the live ISO.

Environment variables: `XYLDARA_PERF_QML` (QML directory, default
`/usr/share/xyldara/perf`), `XYLDARA_PERF_TMP_DIR` (default `/tmp`),
`XYLDARA_PERF_FILE` (file for `iso_read`; holds only the first 32 MiB).

## Command line

```
xyldara-perf                                 open the Xyldara Performance window
xyldara-perf version
xyldara-perf info [--json]                   boot breakdown and system snapshot
xyldara-perf bench [--json]                  system snapshot and 8 benchmarks
xyldara-perf report [--json]                 info, benchmarks, and thresholds
```

Exit codes: 0 ok, 2 usage error, 3 operation failed, 4 threshold failure.
With `--json` the tool prints one JSON object:

- `info`: `{ok, tool, system, boot}`
- `bench`: `{ok, tool, system, benchmarks, passed, failed, duration_ms}`
- `report`: `{ok, tool, system, boot, benchmarks, passed, failed, duration_ms}`

`tool` is `{name: "Xyldara Performance", version: "0.1.0", preview: true,
read_only: true, local_only: true}`. `system` has `os`, `hostname`, `kernel`,
`architecture`, `cpu_model`, `cpu_count`, `memory_total_mib`,
`memory_available_mib`, `memory_used_mib`, `swap_total_mib`,
`uptime_seconds`, `load1`, `load5`, `load15`, `root_total_gib`, and
`root_free_gib`. `boot` has `analyze_ok`, `firmware_s`, `loader_s`,
`kernel_s`, `initrd_s`, `userspace_s`, `total_s`, `graphical_target_s`, and
`services` (up to five `{name, seconds}` entries).

`xyldara-perf report` prints text lines:

```
XYLDARA_PERF_INFO name="Xyldara Performance" version=0.1.0
XYLDARA_PERF_SYSTEM hostname=xyldara-live kernel=<kernel> arch=x86_64 cpu="<CPU>" cpu_count=2 memory_total_mib=<N> memory_available_mib=<N> memory_used_mib=<N> swap_total_mib=0 uptime_seconds=<N> load1=<L> root_total_gib=<N> root_free_gib=<N>
XYLDARA_PERF_BOOT analyze=1 kernel_s=<K> userspace_s=<U> initrd_s=-1.0 firmware_s=-1.0 loader_s=-1.0 total_s=<T> graphical_target_s=<G> services=<N>
XYLDARA_PERF_BENCH name=cpu_int value=<V> unit=Mops/s threshold=20.0 ok=1 ms=<M>
... (8 XYLDARA_PERF_BENCH lines)
XYLDARA_PERF_REPORT ok=1 passed=8 failed=0 duration_ms=<D>
```

`info` prints the INFO and SYSTEM lines (and the BOOT line); `bench` prints
INFO, SYSTEM, and the benchmark lines.

## Xyldara Performance window

`xyldara-perf` with no arguments opens a Qt Quick window (1000×560) on labwc:

- Header: emblem, "Xyldara Performance", pill `0.1.0 Preview`, and
  "Local only · read-only".
- **Boot** panel (left): KERNEL, USERSPACE, INITRD, FIRMWARE, LOADER, TOTAL,
  GRAPHICAL TARGET, SLOWEST SERVICE, then SYSTEM: CPU, CORES (with load),
  MEMORY, UPTIME.
- **Benchmarks** panel (right): eight rows (label, hint, value, OK/FAIL
  badge) and the **Run benchmarks** button. Rows show `—` until the button is
  clicked.
- Footer: green status text, or red on errors; right side shows
  `Read-only · local only`.

At startup the window runs `info` only (fast) and shows the boot and system
facts. **Run benchmarks** runs `report` (all eight benchmarks plus a fresh
boot and system read) and fills the rows with values and green OK badges.

Window-local coordinates (content origin on the 1280×800 desktop is screen
(140, 108)):

| Element | Window position | Screen |
| --- | --- | --- |
| **Run benchmarks** button | 372..552, 406..440 | center (602, 531) |
| Footer status text | 24..744, 516..560 | 164..884, 624..668 |

Markers on standard output: `XYLDARA_PERF_READY version=0.1.0
boot_total_s=<T> cpu_count=2 memory_total_mib=<N> benchmarks=8` once at
startup, `XYLDARA_PERF_RUN ok=1 passed=8 failed=0 duration_ms=<D>` for each
benchmark run, and `XYLDARA_PERF_ERROR <message>` on a backend or QML failure.

The backend call is synchronous: the window waits for the run (a few seconds)
and shows `Running benchmarks...` in the footer. Results stay in memory only.

## Build integration

- `linux/scripts/build-iso.sh` builds `linux/perf` with `build_component`,
  installs the binary in `/usr/local/bin`, the QML files in
  `/usr/share/xyldara/perf/`, and the desktop entry
  `xyldara-perf.desktop`; it adds the `yee-perf` compatibility alias and
  verifies the binary, desktop entry, and QML files.
- `linux/scripts/build-defender-db.sh` adds `xyldara-perf` and
  `/usr/share/xyldara/perf/main.qml` to the signed Defender integrity
  baseline; the baseline also includes the security binary and QML
  (`xyldara-security`, `/usr/share/xyldara/security/main.qml`) and now
  covers 29 files.

## Tests

The QEMU/OVMF test `tests/test-iso-boot.py` has two Xyldara Performance
checks; both passed in the 93/93 run (`1406.31 s`, ISO SHA-256
`ce31c12f7063f60734929709118eefa0427fb8b474509d82e1f76ad8d212aa6b`):

1. **Performance CLI check** (run from the serial root shell):
   Xyldara Performance CLI: boot kernel 2.2 s + userspace 9.3 s = 11.5 s
   (graphical target 9.3 s, slowest dev-sr0.device 4.068 s); 2 CPUs, 1447 MiB
   RAM, load1 0.2; 8 benchmarks within thresholds in 244.6 ms: CPU integer
   408.6 Mops/s, CPU float 2780.5 Mflop/s, memory copy 12659.1 MiB/s, tmpfs
   write 2945.3 MiB/s, tmpfs read 9434.3 MiB/s, ISO image read 329.2 MiB/s,
   process spawn 2.0 ms, app start 14.7 ms; non-root xyldara report ok; /tmp
   clean; usage errors exit 2

2. **Performance window check** (root labwc desktop, Qt Quick):
   Xyldara Performance window (frame (139, 82, 1140, 667), Qt Quick): ready
   (boot total and system facts, 8 benchmark rows pending, green status 971,
   diff 25.5% vs desktop); Run benchmarks (screen 602,531) filled all 8 rows
   with OK badges (badge pixels changed 6710, value pixels changed 3003, green
   status 1345, diff 2.1% vs initial); Alt+F4 closed the window and returned
   to the desktop (diff 0.0%)

The CLI check also saves the parsed report as
`docs/test-evidence/perf-0.7.0.json` (the QEMU artifact
`xyldara-perf-report.json`).

Screenshots from that run:

- `docs/screenshots/xyldara-perf-0.7.0.png`: initial window (BOOT and
  SYSTEM facts, eight benchmark rows with `—` placeholder and grey badges,
  green `Ready. Boot total 11.5 s. Press Run benchmarks.`).
- `docs/screenshots/xyldara-perf-run-0.7.0.png`: after **Run benchmarks**
  (values and green OK badges in all eight rows, green `All 8 benchmarks are within the test thresholds. Boot total 11.5 s.`).
- `docs/screenshots/xyldara-perf-desktop-back-0.7.0.png`: desktop after
  Alt+F4 closed the window.

## Limits (0.1)

- The thresholds are low QEMU sanity limits, not performance targets. The
  benchmark values are not comparable with dedicated benchmark tools and no
  result history is stored.
- The boot breakdown relies on `systemd-analyze`; outside a systemd boot
  (for example a container) `analyze_ok` is `false` and the boot fields are
  `-1`. In the live ISO only kernel and userspace times are reported.
- The `iso_read` benchmark reads at most 32 MiB of one file; it is a quick
  read check of the live image, not a disk benchmark. The `tmpfs_write` and
  `tmpfs_read` benchmarks use `/tmp` in RAM only, not real storage.
- CPU, memory, and spawn numbers depend on the host CPU and on system load;
  the QEMU run uses KVM on the host CPU, `-m 1536`, and `-smp 2`.
- The window has one action (**Run benchmarks**), no Refresh button, no
  history, and no export button; it is not in the Start launcher. A non-root
  window session and real hardware are not tested.
