# Xyldara Performance 0.2

Xyldara Performance is the **Performance testing** roadmap item of 0.9.0. It
is a local, read-only performance report for XYLDARA OS: it measures the boot
breakdown, a system snapshot, and eight local micro-benchmarks, and it checks
them against low sanity thresholds. Version 0.2 adds **benchmark history**:
one JSON line per benchmark run, listed by a new `history` command and shown
in the window.

The tool changes no system setting and uploads nothing. The only temporary
file writes are under `/tmp` for the tmpfs benchmark; the tool removes them
before it exits. Every benchmark run (`bench` or the window **Run
benchmarks** button) appends one line to
`/var/lib/xyldara/performance/history.jsonl` (the last 200 runs are kept).
It is not a general benchmark suite and it does not compare results with
other systems.

## Sources

| Path | Purpose |
| --- | --- |
| `linux/perf/CMakeLists.txt` | Qt 6 Gui/Qml/Quick build, binary `xyldara-perf` |
| `linux/perf/src/main.cpp` | boot/system readers, benchmarks, history, CLI, QML backend, markers |
| `linux/perf/qml/main.qml` | Xyldara Performance window (boot, system, history, benchmarks, Run) |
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

`bench` and `report` exit 0 when all eight benchmarks are `ok`, and 4 when a
threshold fails. `info` and `report` exit 0 when the system snapshot works,
even if `systemd-analyze` is unavailable outside the live ISO.

Environment variables: `XYLDARA_PERF_QML` (QML directory, default
`/usr/share/xyldara/perf`), `XYLDARA_PERF_TMP_DIR` (default `/tmp`),
`XYLDARA_PERF_FILE` (file for `iso_read`; holds only the first 32 MiB),
`XYLDARA_PERF_HISTORY` (history file path, default
`/var/lib/xyldara/performance/history.jsonl`).

### Benchmark history

Every benchmark run (CLI `bench` and the window **Run benchmarks** button)
appends one JSON line to `/var/lib/xyldara/performance/history.jsonl`:

```json
{"time":"2027-01-01T06:00:00Z","source":"window","passed":8,"failed":0,"ok":true,"duration_ms":246.2,"boot_total_s":11.5,"benchmarks":{"cpu_int":408.6,"cpu_float":2780.5,"memory_copy":12659.1,"tmpfs_write":2945.3,"tmpfs_read":9434.3,"iso_read":329.2,"process_spawn":2.0,"app_start":14.7}}
```

- `source` is `cli` (the `bench` command) or `window` (the window button).
- `boot_total_s` is the boot total from `systemd-analyze`, or `-1` when it
  is unavailable. `benchmarks` holds the rounded `value` of the eight
  benchmarks by name.
- The file keeps the last 200 runs (oldest entries are dropped).
- `xyldara-perf history` lists entries newest first (default limit 10):
  `--json` prints `{ok, tool, path, total, count, entries}`; `--limit N`
  sets the count (1..200); `--clear` removes the file.
- `xyldara-perf bench --no-save` runs the benchmarks without adding an
  entry. `report` and `info` never add an entry.
- A non-root run cannot write `/var/lib/xyldara/performance/`: the
  benchmarks still run, the entry is not saved (`saved: false`), and the
  exit code is unchanged.

## Command line

```
xyldara-perf                                 open the Xyldara Performance window
xyldara-perf version
xyldara-perf info [--json]                   boot breakdown, system snapshot, history summary
xyldara-perf bench [--json] [--no-save]      system snapshot, 8 benchmarks; saves one history line
xyldara-perf report [--json]                 info, benchmarks, and thresholds (no history line)
xyldara-perf history [--json] [--limit N] [--clear]
                                             benchmark history, newest first (default limit 10)
```

Exit codes: 0 ok, 2 usage error, 3 operation failed (history clear could
not remove the file), 4 threshold failure.

With `--json` the tool prints one JSON object:

- `info`: `{ok, tool, system, boot, history}` where `history` is
  `{path, total, last}` (`last` is the newest entry or `null`)
- `bench`: `{ok, tool, system, boot, benchmarks, passed, failed,
  duration_ms, history}` where `history` is
  `{saved, no_save, entries, source}`
- `report`: `{ok, tool, system, boot, benchmarks, passed, failed,
  duration_ms}`
- `history`: `{ok, tool, path, total, count, entries}` (`--clear` prints
  `{ok, tool, cleared, path, total: 0, count: 0, entries: []}`)

`tool` is `{name: "Xyldara Performance", version: "0.2.0", preview: true,
read_only: true, local_only: true, history: true}`. `system` has `os`,
`hostname`, `kernel`, `architecture`, `cpu_model`, `cpu_count`,
`memory_total_mib`, `memory_available_mib`, `memory_used_mib`,
`swap_total_mib`, `uptime_seconds`, `load1`, `load5`, `load15`,
`root_total_gib`, and `root_free_gib`. `boot` has `analyze_ok`, `firmware_s`,
`loader_s`, `kernel_s`, `initrd_s`, `userspace_s`, `total_s`,
`graphical_target_s`, and `services` (up to five `{name, seconds}` entries).

`xyldara-perf report` prints text lines:

```
XYLDARA_PERF_INFO name="Xyldara Performance" version=0.2.0
XYLDARA_PERF_SYSTEM hostname=xyldara-live kernel=<kernel> arch=x86_64 cpu="<CPU>" cpu_count=2 memory_total_mib=<N> memory_available_mib=<N> memory_used_mib=<N> swap_total_mib=0 uptime_seconds=<N> load1=<L> root_total_gib=<N> root_free_gib=<N>
XYLDARA_PERF_BOOT analyze=1 kernel_s=<K> userspace_s=<U> initrd_s=-1.0 firmware_s=-1.0 loader_s=-1.0 total_s=<T> graphical_target_s=<G> services=<N>
XYLDARA_PERF_BENCH name=cpu_int value=<V> unit=Mops/s threshold=20.0 ok=1 ms=<M>
... (8 XYLDARA_PERF_BENCH lines)
XYLDARA_PERF_REPORT ok=1 passed=8 failed=0 duration_ms=<D>
```

`info` prints the INFO, SYSTEM, and BOOT lines. `bench` prints the same lines
plus the benchmark lines and the REPORT line, and then
`XYLDARA_PERF_HISTORY_SAVED saved=<1|0> entries=<N> source=cli`. `history`
prints:

```
XYLDARA_PERF_HISTORY entries=2 shown=2
XYLDARA_PERF_HISTORY_ENTRY index=1 time=<ISO-8601 UTC> source=cli passed=8 failed=0 ok=1 duration_ms=<D> boot_total_s=<T>
... (one line per shown entry, newest first)
XYLDARA_PERF_HISTORY_END entries=2
```

`history --clear` prints `XYLDARA_PERF_HISTORY_CLEARED ok=1 path="<path>"`.

## Xyldara Performance window

`xyldara-perf` with no arguments opens a Qt Quick window (1000×560) on labwc:

- Header: emblem, "Xyldara Performance", pill `0.2.0 Preview`, and
  "Local only · read-only".
- **Boot / System / History** panel (left): KERNEL, USERSPACE, INITRD,
  FIRMWARE, LOADER, TOTAL, GRAPHICAL TARGET, SLOWEST SERVICE; CPU, CORES
  (with load), MEMORY, UPTIME; and HISTORY (`N recorded`), LAST RUN
  (`All passed · 8/8` or `—`).
- **Benchmarks** panel (right): eight rows (label, hint, value, OK/FAIL
  badge) and the **Run benchmarks** button. Rows show `—` until the button is
  clicked.
- Footer: green status text, or red on errors; right side shows
  `Read-only · local only`.

At startup the window runs `info` only (fast) and shows the boot, system,
and history facts. **Run benchmarks** runs `report` (all eight benchmarks
plus a fresh boot and system read), fills the rows with values and green OK
badges, and appends one history entry (`source: "window"`); the HISTORY and
LAST RUN values update.

Window-local coordinates (content origin on the 1280×800 desktop is screen
(140, 108)):

| Element | Window position | Screen |
| --- | --- | --- |
| **Run benchmarks** button | 372..552, 406..440 | center (602, 531) |
| History rows | 32..328, 448..492 | 172..468, 556..600 |
| Footer status text | 24..744, 516..560 | 164..884, 624..668 |

Markers on standard output: `XYLDARA_PERF_READY version=0.2.0
boot_total_s=<T> cpu_count=2 memory_total_mib=<N> benchmarks=8 history=<N>`
once at startup, `XYLDARA_PERF_RUN ok=1 passed=8 failed=0 duration_ms=<D>
history=<N>` for each benchmark run, and `XYLDARA_PERF_ERROR <message>` on a
backend or QML failure.

The backend call is synchronous: the window waits for the run (a few seconds)
and shows `Running benchmarks...` in the footer. Benchmark results stay in
memory; the history summary comes from the history file.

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

The 0.7.0 QEMU/OVMF test `tests/test-iso-boot.py` has three Xyldara
Performance checks (`names[86]`, `names[87]`, and `names[93]`); all three
passed in the 97/97 run (`1640.0 s`, ISO SHA-256 `f818a6b8a60f6b1606a052f89505b239deacfb5d983eb65e931ebfd7d7dd9c80`):

1. **CLI check** (run from the serial root shell):

   Xyldara Performance CLI: boot kernel 2.9 s + userspace 11.7 s = 14.6 s
   (graphical target 11.7 s, slowest dev-sr0.device 5.122 s); 2 CPUs, 1447
   MiB RAM, load1 0.2; 8 benchmarks within thresholds in 202.7 ms: CPU integer
   351.8 Mops/s, CPU float 2150.0 Mflop/s, memory copy 10630.3 MiB/s, tmpfs
   write 1966.1 MiB/s, tmpfs read 3278.9 MiB/s, ISO image read 9245.2 MiB/s,
   process spawn 3.1 ms, app start 20.9 ms; non-root xyldara report ok; /tmp
   clean; usage errors exit 2

2. **Window check** (root desktop session, QMP mouse click and Alt+F4):

   Xyldara Performance window (frame (139, 82, 1140, 667), Qt Quick): ready
   (boot total and system facts, 8 benchmark rows pending, green status 982,
   diff 25.6% vs desktop); Run benchmarks (screen 602,531) filled all 8 rows
   with OK badges (badge pixels changed 6710, value pixels changed 2955,
   history rows pixels changed 365, green status 1356, diff 2.1% vs initial);
   Alt+F4 closed the window and returned to the desktop (diff 0.0%)

3. **Benchmark history check** (serial root shell and `xyldara` user):

   Xyldara Performance 0.2 benchmark history: the window run saved entry 1
   (source window, 8/8 passed); bench --json saved entry 2 (source cli, 8/8
   passed, rc 0); history --json returned total 2 newest first (cli, window)
   with 8 benchmark values per entry; --limit 1 returned the newest entry;
   text history listed 2 entries; bench --no-save did not save (total stayed
   2); non-root bench passed 8/8 and did not save (saved=false, total 2); info
   --json reports history total 2, last source cli, tool history=true; history
   --clear removed the file (total 0); usage errors exit 2

The CLI check saves the parsed report as
[test-evidence/perf-0.7.0.json](test-evidence/perf-0.7.0.json). The
benchmark history check saves the parsed history state as
[test-evidence/perf-history-0.7.0.json](test-evidence/perf-history-0.7.0.json).
The full run record is
[test-evidence/linux-iso-boot-0.7.0.json](test-evidence/linux-iso-boot-0.7.0.json)
and the serial log is
[test-evidence/linux-iso-boot-0.7.0-serial.log](test-evidence/linux-iso-boot-0.7.0-serial.log).

Screenshots:
[screenshots/xyldara-perf-0.7.0.png](screenshots/xyldara-perf-0.7.0.png)
(initial window: BOOT, SYSTEM, and HISTORY rows with `0 recorded` and
LAST RUN `—`, eight pending benchmark rows),
[screenshots/xyldara-perf-run-0.7.0.png](screenshots/xyldara-perf-run-0.7.0.png)
(after **Run benchmarks**: values and green OK badges in all eight rows,
HISTORY `1 recorded`, LAST RUN `All passed · 8/8`), and
[screenshots/xyldara-perf-desktop-back-0.7.0.png](screenshots/xyldara-perf-desktop-back-0.7.0.png)
(desktop after Alt+F4).

## Limits (0.2)

- The thresholds are low QEMU sanity limits, not performance targets. The
  benchmark values are not comparable with dedicated benchmark tools.
- The boot breakdown relies on `systemd-analyze`; outside a systemd boot
  (for example a container) `analyze_ok` is `false` and the boot fields are
  `-1`. In the live ISO only kernel and userspace times are reported.
- The `iso_read` benchmark reads at most 32 MiB of one file; it is a quick
  read check of the live image, not a disk benchmark. The `tmpfs_write` and
  `tmpfs_read` benchmarks use `/tmp` in RAM only, not real storage.
- CPU, memory, and spawn numbers depend on the host CPU and on system load;
  the QEMU run uses KVM on the host CPU, `-m 1536`, and `-smp 2`.
- **History:** the file is in RAM on the live image (overlay file system)
  and is lost at power off. It keeps the last 200 runs, has no signature or
  tamper protection, no trend or comparison output, no export, and no
  rotation beyond the 200-entry cap. The window shows only the total and
  the last result (no history list, no Clear button). A non-root run cannot
  save history.
- The window has one action (**Run benchmarks**), no Refresh button, no
  history list, and no export button; it is not in the Start launcher. A
  non-root window session and real hardware are not tested.
