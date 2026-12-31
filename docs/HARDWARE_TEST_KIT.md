# YeeYeeOS hardware test kit (Lenovo B50 run)

Status date: 2026-12-30. Scope: the YeeYeeOS Linux 0.7.0 development ISO.
The ISO is a live image: it has **no installer**, it does not write to the
machine's disk, and every change stays in RAM until power off.

The kit makes a real-hardware run quick and recordable:

- `yee-hw-report` (installed in the ISO as `/usr/local/bin/yee-hw-report`)
  collects `yee-hwd`, network, audio, and rendering facts and writes one
  report bundle (`report.md`, `hardware.json`, `logs/`).
- A text console on **tty2** (`Ctrl+Alt+F2`, login `root` / `yeeyee`) is the
  data-collection console when no serial cable is attached. tty1 stays the
  desktop. ttyS0 is still a root serial shell.
- This checklist and the evidence template in
  [docs/test-evidence/hardware/README.md](test-evidence/hardware/README.md).

## What you need

- The 0.7.0 ISO on a USB stick or CD/DVD.
- A second USB stick formatted **FAT32 or ext4** for the report.
- A wired network cable and/or a Wi-Fi network name and password.
- Speakers or headphones, and the built-in microphone.
- Optional: a USB-serial adapter for ttyS0 (keeps the kernel log).

## Before boot

- Boot the B50 in **UEFI** mode with **Secure Boot off** (the ISO is unsigned).
  BIOS/legacy boot is not supported; if the firmware offers only legacy
  entries, record that.
- Note the model from the label (for example `B50-70`) and, if visible, the
  CPU, GPU, and Wi-Fi card.

## 1. Desktop checks

Boot from the USB stick or CD/DVD. Sign in with `root` / `yeeyee` (the
login screen's session picker also lists `yee` / `yeeuser`). Tick one box per
row; write details in the notes.

| # | Check | Pass | Fail | N/A | Notes |
| --- | --- | --- | --- | --- | --- |
| 1 | UEFI boot from the medium reaches the login screen on tty1 (no black screen, no garbled text) | | | | |
| 2 | Wrong password is rejected; `root` / `yeeyee` opens the desktop. Click the `yee` chip in the session picker: `root`'s password is rejected and `yeeuser` opens the desktop as `yee` | | | | |
| 3 | Desktop draws the background, top bar clock, and dock; text is readable (software rendering; note if slow) | | | | |
| 4 | Super+L locks the session; the password unlocks it | | | | |
| 5 | Start (F10 or dock button) opens; typing filters the rows; Enter opens YeeYee Settings | | | | |
| 6 | Settings panes open: System (computer name, time zone, and language controls), Hardware (shows this machine), Network (lists the devices), Audio (lists output and input), Display (top-bar clock buttons). In a `yee` session, the clock format, keyboard layout, and proxy are saved for `yee` only and system-wide changes ask for the root account | | | | |
| 7 | YeeYee Files opens from the dock and lists folders | | | | |
| 8 | Wired network: `nmcli device status` shows the device connected with an IPv4 address; the report probe reaches the internet | | | | |
| 9 | Wi-Fi: Scan lists access points; the join form connects with the password | | | | |
| 10 | Audio: the 2 s test tone (step 2, `--tone`) is audible on the speakers and on headphones; the input level in the Audio pane moves when you speak | | | | |

Do not install anything: 0.7.0 has no installer. Suspend/resume and
Bluetooth are not part of this run.

## 2. Collect the facts on the machine

1. Plug the report USB stick into the B50 and wait 2 seconds.
2. Press `Ctrl+Alt+F2`. This opens the text console on tty2. Sign in as
   `root` with password `yeeyee`. (`Ctrl+Alt+F1` returns to the desktop.)
3. Find the stick:

   ```sh
   lsblk -o NAME,SIZE,TYPE,LABEL,FSTYPE,MOUNTPOINTS
   ```

   The report stick is usually `/dev/sdb1` (the live medium is `sr0` or
   `sda`).
4. Mount it (replace `sdX1` with the stick's partition):

   ```sh
   mkdir -p /mnt/usb
   mount /dev/sdX1 /mnt/usb
   ```
5. Run the collector. `--tone` plays the 2 s 440 Hz test tone through the
   default output; listen for it and write the answer in the notes:

   ```sh
   yee-hw-report --tone /mnt/usb
   ```

   The bundle is written to `/mnt/usb/yee-hw-report-<YYYYMMDD-HHMMSS>/`:
   - `report.md`: tester notes and every fact below, self-contained;
   - `hardware.json`: the full `yee-hwd --json` report;
   - `logs/`: raw output of every command, plus the full kernel log
     `logs/dmesg.txt`.
   Without a path, `yee-hw-report` picks the first writable mount under
   `/run/media`, `/media`, or `/mnt`; if there is none, it writes to `/root`
   in RAM, which is lost at power off.
6. Fill in the **Tester notes** at the top of `report.md`:

   ```sh
   nano /mnt/usb/yee-hw-report-*/report.md
   ```

   Or write the same answers in the evidence record (see step 3).
7. Flush and unmount the stick, then return to the desktop:

   ```sh
   sync
   umount /mnt/usb
   ```

   Press `Ctrl+Alt+F1`.
8. Optional serial console: with a USB-serial adapter on ttyS0, run the same
   `yee-hw-report --tone /mnt/usb` there and keep the serial capture as
   `serial.log`. The serial console prints the kernel boot log, which is
   useful when the desktop fails to start.

## 3. Save it for the docs

1. Copy the whole bundle folder into the repository as
   `docs/test-evidence/hardware/<YYYY-MM-DD>-lenovo-b50/`
   (`report.md`, `hardware.json`, `logs/`). Add `serial.log` and photos
   (`*.jpg`) if you have them. The folder layout and a record template are
   in [docs/test-evidence/hardware/README.md](test-evidence/hardware/README.md).
2. Update the **Lenovo B50 notebook** section in
   [docs/HARDWARE_COMPATIBILITY.md](HARDWARE_COMPATIBILITY.md) with the
   observed model and the facts you saw. Mark an item verified **only** when
   you observed it; keep failures and gaps in plain words.
3. Review `report.md` and `hardware.json` before you commit them. Remove
   anything private: Wi-Fi passwords, MAC addresses, DMI identifiers, and
   network names you do not want to publish.

## What `yee-hw-report` collects

| Area | Facts | Files |
| --- | --- | --- |
| Hardware (`yee-hwd`) | `yee-hwd --summary` text; full `yee-hwd --json` (system, CPU, memory, GPUs, storage, network, audio, firmware) | `report.md`, `hardware.json` |
| System and firmware | `uname -a`, `/etc/os-release`, DMI vendor/product/BIOS/board, firmware and microcode kernel messages, `lspci -nnk`, `lsusb`, kernel warnings and errors, full `dmesg` | `report.md`, `logs/` |
| Network | `nmcli device status`, NetworkManager device details (state, connection, addresses, gateway, DNS), `ip -br addr`, `ip route`, Wi-Fi radio state, Wi-Fi scan (`nmcli device wifi list --rescan yes`), `resolv.conf`, `resolvectl dns`, DNS lookup of `example.com`, `ping` to `1.1.1.1`, driver firmware messages | `report.md`, `logs/network-*.txt` |
| Audio | `/proc/asound/cards`, `/dev/snd`, `/proc/asound/modules`, audio kernel messages, `wpctl status`, default sink and source volume, default sink properties, optional 2 s test tone (`--tone`) | `report.md`, `logs/audio-*.txt` |
| Rendering | GPU PCI devices with kernel drivers, `/dev/dri`, DRM connectors with status and modes, backlights, compositor and session processes, `yee-shell` environment (`WLR_RENDERER`, `QT_QUICK_BACKEND`, `LIBGL_ALWAYS_SOFTWARE`), `yee-session` and `yee-login` journal lines, DRM kernel messages | `report.md`, `logs/render-*.txt` |

The script runs from tty2 or ttyS0 without a desktop environment: it finds
the PipeWire socket of the running session so `wpctl` and `pw-play` talk to
the same daemons as YeeYee Settings. It changes no system setting.

## Quick troubleshooting (on tty2)

| Problem | Check |
| --- | --- |
| No desktop or login loop | `systemctl status yee-login`; `journalctl -b -t yee-login -t yee-session -n 50` |
| No sound | Sign in on the desktop first, then `wpctl status`; see `Audio: test tone` in `report.md` |
| No Wi-Fi | `nmcli device status`; `dmesg | grep -i firmware`; check the firmware messages in `report.md` |
| Stick does not mount | `lsblk -f`; use FAT32 or ext4 (NTFS is not supported by default) |
| Script options | `yee-hw-report --help` |

## Limits of this kit

- The QEMU boot test checks that `yee-hw-report` writes a correct bundle and
  that `getty@tty2.service` is active. It does not press `Ctrl+Alt+F2` with a
  keyboard; the B50 run is the first real check of that console.
- Desktop rendering is software only (wlroots pixman + Qt Quick software
  backend); GPU acceleration is not used or tested.
- Serial-over-USB capture needs an adapter; without one, use tty2 and the
  report bundle.
- The report shows an error inside a section when a tool is missing; record
  that as a gap, not as a pass.
