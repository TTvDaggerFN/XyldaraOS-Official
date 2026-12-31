# XYLDARA OS brand identity

**XYLDARA OS** (short name **Xyldara**) is a Linux-based desktop operating
system developed by **YeeYeeDevelopment**. Tagline: **Beyond the Expected.**
Base: **Arch Linux**.

The brand was renamed from YeeYeeOS on 2026-12-31. The visual direction comes
from the earlier XYLDARA OS desktop preview, first implemented in the 0.6.0
`xyldara-shell` QML screen. It now covers the 0.7.0 boot splash, systemd-boot
entry, login screen, lock screen, desktop wallpaper, top bar, dock, Start
launcher, Xyldara Control (System, Hardware, Network, Audio, Display panes),
Xyldara Files, and the labwc window theme
(`/usr/share/themes/Xyldara/openbox-3/`).

## Brand system

| Element | Rule |
| --- | --- |
| Product name | `XYLDARA OS` (uppercase), short name `Xyldara` |
| Developer | `YeeYeeDevelopment` (unchanged by the rebrand) |
| Tagline | `Beyond the Expected.` (uppercase kicker: `BEYOND THE EXPECTED.`) |
| Emblem | Angular geometric X: two interlocking chevron blades with a crimson core |
| Look | Premium industrial futuristic: graphite black, brushed titanium/silver, subtle crimson, translucent glass panels |
| Avoid | Heavy neon, generic Linux mascots/branding, Windows-like window styling |

## Logo and graphics assets

All assets are original SVG files in [`branding/`](../branding/README.md) and
are installed in the live image under `/usr/share/xyldara/branding/`
(`xyldara-app-icon.svg` also at
`/usr/share/icons/hicolor/scalable/apps/xyldara-app-icon.svg`).

| File | Purpose |
| --- | --- |
| `branding/xyldara-emblem.svg` | Standalone geometric X emblem (dark backdrop, silver blades, crimson core) |
| `branding/xyldara-emblem-mono.svg` | Monochrome emblem (`currentColor`, for single-color use) |
| `branding/xyldara-logo-primary-dark.svg` | Primary horizontal logo with wordmark, for dark backgrounds |
| `branding/xyldara-logo-primary-light.svg` | Primary horizontal logo with wordmark, for light backgrounds |
| `branding/xyldara-logo-mono-light.svg` | Monochrome horizontal logo, light ink |
| `branding/xyldara-logo-mono-dark.svg` | Monochrome horizontal logo, dark ink |
| `branding/xyldara-app-icon.svg` | Application icon (emblem tile on graphite) |
| `branding/xyldara-boot-splash.svg` | Boot splash artwork: emblem, wordmark, tagline |
| `branding/xyldara-wallpaper.svg` | Desktop wallpaper branding artwork (emblem watermark, grid, crimson light) |

In-product emblem component: `XyldaraEmblem.qml` (Qt Quick, scalable canvas
drawing of the geometric X) is shipped in the shell, Xyldara Control, and
Xyldara Files QML directories.

Where the brand appears in the 0.7.0 image:

- **Boot**: systemd-boot entry `XYLDARA OS 0.7.0 Developer Preview` (loader
  title `XYLDARA OS`); console boot splash `xyldara-splash` (enabled
  `xyldara-splash.service`) draws the X emblem, wordmark, tagline, and a
  version line in graphite/silver/crimson ANSI colors, then clears the
  screen; `/etc/issue`, `/etc/motd`, and `xyldara-welcome` show the emblem
  and tagline.
- **Login and lock screen**: dark grid backdrop, top-left emblem tile, brand
  row `XYLDARA OS` / `BEYOND THE EXPECTED.`, large clock and date, crimson
  focus/error ring; the session picker shows the selected account avatar
  initial (`R` for root, `X` for xyldara).
- **Desktop shell**: top-bar graphite emblem tile with `XYLDARA OS` and
  `Developer Preview 0.7.0`; desktop watermark X emblem, kicker
  `XYLDARA OS DESKTOP · 0.7.0 DEVELOPER PREVIEW`, headline, body text, and
  tagline; dock Start glyph `X`; launcher header `Xyldara Launcher`.
- **Applications**: Xyldara Control and Xyldara Files header emblem tile;
  Xyldara Control shows a `Brand` fact line with the tagline; desktop entries
  `/usr/share/applications/xyldara-control.desktop` and
  `xyldara-files.desktop`.
- **Theme**: labwc/openbox-3 window theme `Xyldara` (red active border,
  silver title text, minimize/maximize/close icons on the right).

Screenshots of the current user interface are in `docs/screenshots/` with the
`xyldara-*-0.7.0.png` names.

## Palette tokens

| Token | Value | Use |
| --- | --- | --- |
| `xyldara-black` | `#0B0C0E` | backdrop, deepest layer |
| `xyldara-graphite` | `#171A1F` | window bodies, panels |
| `xyldara-graphite-raised` | `#232830` | title bars, dock, raised surfaces |
| `xyldara-metal` | `#AEB6C2` | silver text, borders, metallic edges |
| `xyldara-metal-dim` | `#6E7783` | secondary text, inactive items |
| `xyldara-red` | `#D62B2B` | focus ring, active state, restrained accent |
| `xyldara-red-dim` | `#7A1B1B` | pressed/hover accent |
| `xyldara-glass` | `rgba(23, 26, 31, 0.72)` | translucent panels with blur where cheap |
| `xyldara-white` | `#F2F4F7` | primary text on dark surfaces |

## Typography and spacing

- System sans (DejaVu Sans) for interface text; uppercase, letter-spaced
  kickers for brand lines (`XYLDARA OS DESKTOP`, `BEYOND THE EXPECTED.`).
- Window titles 14 px semibold; brand wordmark 15-16 px semibold with wide
  tracking; secondary text in `xyldara-metal-dim`.
- 8 px spacing base; window padding 16-20 px; 1 px metallic borders.

## Shape and motion

- Corner radii: 6 px for controls, 10 px for windows, 14 px for floating
  panels (Start Menu, Control Center).
- Thin 1 px metallic borders; red accent appears only on focus/active states.
- Animations: 120-180 ms ease-out for open/close and focus changes; disabled
  when the system is under load or animations are turned off.

## Naming

- Product: **XYLDARA OS**; short name: **Xyldara**
- Developer: **YeeYeeDevelopment**
- Tagline: **Beyond the Expected.**
- Linux edition codenames: 0.5.0 **Linux Foundation**, 0.6.0 **Desktop
  Foundation**, 0.7.0 **System Integration**
- Live image hostname: `xyldara-live`
- OS identity (`/etc/os-release`): `NAME="XYLDARA OS"`, `ID=xyldara`,
  `LOGO=xyldara`, `PRETTY_NAME="XYLDARA OS 0.7.0 Developer Preview"`
- Window theme: `Xyldara` (labwc/openbox-3)
- Login and lock screen: `xyldara-login` (login manager script),
  `xyldara-lockscreen` (login greeter and session lock screen), PAM service
  `xyldara-login`. The login screen's session picker uses pill chips below
  the avatar: the selected account is red with white text, the others raised
  graphite with silver text; the avatar shows the selected account's initial.
- Ecosystem names: Xyldara Desktop, Xyldara Launcher, Xyldara Control,
  Xyldara Files, Xyldara Browser, Xyldara AI, Xyldara Runtime (XYR), Xyldara
  Store, Xyldara Setup, Xyldara Defender

### Renamed from YeeYeeOS

| Previous name | Current name |
| --- | --- |
| YeeYeeOS | XYLDARA OS |
| YeeYee Launcher | Xyldara Launcher |
| YeeYee Control (YeeYee Settings) | Xyldara Control |
| YeeYee Files | Xyldara Files |
| YeeYee Browser | Xyldara Browser |
| YeeYee AI | Xyldara AI |
| YeeYee Runtime (YYR) | Xyldara Runtime (XYR) |
| YeeYee Store | Xyldara Store |
| YeeYeeDevelopment | YeeYeeDevelopment (unchanged) |

### Compatibility aliases

- `/usr/local/bin/yee-*` symlinks point to the current `xyldara-*` binaries
  (`yee-settings` → `xyldara-control`).
- `/etc/pam.d/yee-login` is an alias copy of `/etc/pam.d/xyldara-login`.
- Old user and system config paths (`~/.config/yeeyee`, `/etc/yeeyee`) are
  read as fallbacks; `~/.config/yeeyee` is copied once to
  `~/.config/xyldara` by `xyldara-session` and the old directory is kept.
- Old environment variables (`YEE_*`, `YEE_LOGIN_RESULT`) are read as
  fallbacks.

See [MIGRATION.md](MIGRATION.md) for the migration details.
