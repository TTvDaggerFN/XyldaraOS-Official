# Hardware test evidence

Reports from physical machines live here. One folder per run:

```
docs/test-evidence/hardware/<YYYY-MM-DD>-<machine>/
  report.md        xyldara-hw-report bundle: tester notes and all facts
  hardware.json    xyldara-hwd --json output from the same run
  logs/            raw command output and dmesg.txt
  serial.log       optional: ttyS0 capture from a USB-serial adapter
  *.jpg            optional: photos of the screen, labels, ports
```

The kit that produces the bundle is in
[docs/HARDWARE_TEST_KIT.md](../../HARDWARE_TEST_KIT.md). Copy the
`xyldara-hw-report-*` folder from the USB stick unchanged. Review `report.md` and
`hardware.json` before you commit: remove Wi-Fi passwords, MAC addresses, DMI
identifiers, and network names you do not want to publish.

No physical-machine report exists yet. The current target is the Lenovo B50
run listed in [docs/HARDWARE_COMPATIBILITY.md](../../HARDWARE_COMPATIBILITY.md).
A QEMU sample bundle report from the boot test is saved as
`qemu-0.7.0-sample-report.md`; it shows the report format and is not a
physical-machine report.

## Record template

Copy this list into the run folder as `README.md` (or keep it in the commit
message) and fill in what you observed.

- Date, tester:
- Machine: model, CPU, GPU, Wi-Fi card, RAM:
- Boot media and firmware: USB stick / CD-ROM; UEFI version; Secure Boot off:
- ISO: file name and SHA-256:
- Result: one short paragraph of what happened:
- Verified on this machine (only what you saw):
  - boot to login screen:
  - sign-in and desktop:
  - lock screen:
  - Settings panes (Hardware, Network, Audio, Display):
  - Files:
  - wired network:
  - Wi-Fi scan and join:
  - audio output (test tone audible on speakers / headphones):
  - audio input (level moves, microphone):
  - text console on tty2 (`Ctrl+Alt+F2`, login):
- Failed or missing (keep failures visible):
- Not checked:
- Evidence files in this folder: `report.md`, `hardware.json`, `logs/`, `serial.log`, photos
- Private data removed before commit:
