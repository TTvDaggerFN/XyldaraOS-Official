# XYLDARA OS release notes

## 0.7.0 Developer Preview — System Integration (XYLDARA OS rebrand)

Release date: 2026-12-31
Developer: YeeYeeDevelopment
Base: Arch Linux (Linux 7.3, systemd, UEFI systemd-boot)
Tagline: **Beyond the Expected.**

This release renames the YeeYeeOS project to **XYLDARA OS** and keeps all
0.7.0 functionality: labwc window management, the layer-shell QML desktop
shell, Start launcher, Xyldara Control, Xyldara Files, `xyldara-hwd`,
NetworkManager with network controls, PipeWire audio, the login manager with
the multi-user session picker, and per-user settings.

### Brand and visual identity

- New name and identity: **XYLDARA OS**, short name **Xyldara**, developer
  **YeeYeeDevelopment**, tagline **Beyond the Expected.**
- Original SVG logo system in `branding/`: standalone X emblem, monochrome
  emblem, horizontal primary logo (dark and light), monochrome horizontal
  logos, app icon, boot splash, and wallpaper artwork. Installed in the live
  image under `/usr/share/xyldara/branding/` and
  `/usr/share/icons/hicolor/scalable/apps/`.
- New Qt Quick `XyldaraEmblem` component used by the shell, Xyldara Control,
  and Xyldara Files.
- Console boot splash `xyldara-splash` with enabled
  `xyldara-splash.service`; systemd-boot entry and loader title show
  `XYLDARA OS 0.7.0 Developer Preview`.
- Login and lock screen: emblem tile, brand row `XYLDARA OS` /
  `BEYOND THE EXPECTED.`, tagline divider; avatar initial `X` for the
  `xyldara` account.
- Desktop shell: emblem tile in the top bar, watermark emblem and kicker on
  the desktop, tagline row, `X` glyph on the dock Start button, and the
  `Xyldara Launcher` header.
- Xyldara Control and Xyldara Files: emblem tile in the header; Xyldara
  Control shows a `Brand` fact line.
- Desktop entries `xyldara-control.desktop` and `xyldara-files.desktop`;
  window theme `Xyldara`.

### Renamed identifiers

- OS identity: `/etc/os-release` has `NAME="XYLDARA OS"`, `ID=xyldara`,
  `LOGO=xyldara`, `PRETTY_NAME="XYLDARA OS 0.7.0 Developer Preview"`; hostname
  `xyldara-live`; ISO `xyldaraos-0.7.0-dev-x86_64.iso`; install dir
  `xyldara`.
- Live accounts: `root` (password `xyldara`) and `xyldara`
  (`/home/xyldara`, password `xyldarauser`).
- Binaries: `xyldara-shell`, `xyldara-control`, `xyldara-files`,
  `xyldara-hwd`, `xyldara-lockscreen`, `xyldara-login`, `xyldara-session`,
  `xyldara-welcome`, `xyldara-release`, `xyldara-splash`, `xyldara-wifi-sim`,
  `xyldara-hw-report`.
- Paths: `/etc/xyldara`, `/run/xyldara`, `/usr/share/xyldara`,
  `~/.config/xyldara`, `/usr/share/themes/Xyldara`.
- Services: `xyldara-hwd.service`, `xyldara-release.service`,
  `xyldara-splash.service`, PAM service `xyldara-login`.
- QML/C++: `XyldaraButton`, `XyldaraChip`, `Xyldara*` classes; environment
  variables `XYLDARA_*`; `XYR` (Xyldara Runtime), `XYAI` / `xyai`
  (Xyldara AI), package `xyldara_ai`; AI project directory `XyldaraAI/`.
- License identifier: `LicenseRef-XyldaraOS-Proprietary`.
- Documentation screenshots: `docs/screenshots/xyldara-*.png`.

### Compatibility and migration

- Legacy binaries: `/usr/local/bin/yee-shell`, `yee-settings`
  (→ `xyldara-control`), `yee-files`, `yee-hwd`, `yee-lockscreen`,
  `yee-login`, `yee-session`, `yee-welcome`, `yee-release`, `yee-wifi-sim`,
  and `yee-hw-report` are symlinks to the new binaries.
- Legacy PAM service `/etc/pam.d/yee-login` is an alias copy of
  `/etc/pam.d/xyldara-login`; `xyldara-lockscreen` falls back to `yee-login`
  when `xyldara-login` is missing.
- Legacy config paths `~/.config/yeeyee` and `/etc/yeeyee` are read as
  fallbacks by the shell, Xyldara Control, and Xyldara Files.
  `xyldara-session` copies `~/.config/yeeyee` to `~/.config/xyldara` when the
  new directory does not exist and leaves the old directory in place.
- Old environment variables (`YEE_FILES_QML`, `YEE_LOGIN_RESULT`, `YEE_*`)
  are read as fallbacks.
- `XYLDARA_KEEP_WORK` falls back to `YEE_KEEP_WORK`.
- Earlier 0.5.0 and 0.6.0 test evidence and screenshots are kept as
  historical records of the pre-rebrand YeeYeeOS releases; they are not
  rewritten.

### Tests

See [BUILD.md](BUILD.md) for the detailed 0.7.0 test record. The rebrand
build and the QEMU/OVMF test run are recorded in
`docs/test-evidence/linux-iso-boot-0.7.0.json` and
`docs/test-evidence/linux-iso-boot-0.7.0-serial.log`.

### Known issues and not yet done

- Graphical installer, recovery environment, disk installation, persistence:
  not started (no installer in this release).
- Real hardware validation (Lenovo B50): not done; only QEMU/OVMF with KVM
  has run this ISO.
- Xyldara AI: 90/90 unit tests pass after the rename. The AI web UI now uses
  the XYLDARA palette (graphite, titanium, crimson) with the geometric X
  emblem, and the five `XyldaraAI/docs/screenshots/xyai-web-*.png` images were
  recaptured on 2026-12-31 from the live local backend. OS-level AI
  integration is planned for 0.8.0.
- The default image omits `linux-firmware-amd` (non-GPU AMD firmware) to fit
  the build disk.
- Bluetooth (no BlueZ service), a user management UI, password change, and
  persistent accounts are not implemented.
- UEFI only; legacy BIOS boot is not supported.
