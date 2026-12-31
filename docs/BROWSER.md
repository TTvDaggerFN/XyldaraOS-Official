# Xyldara Browser 0.1

Status: preview, done in QEMU (2026-12-31). Xyldara Browser is a private web
browser for XYLDARA OS built on Qt WebEngine (Chromium). It renders real web
pages in a Qt Quick window, runs page JavaScript, keeps an off-the-record
profile, and blocks requests to tracker domains. No installer is part of this
work.

## Sources

- `linux/browser/` — `xyldara-browser` (Qt 6 Core/Gui/Qml/Quick +
  QtWebEngineCore/QtWebEngineQuick): `src/main.cpp`, `src/pages.h`,
  `CMakeLists.txt`, `qml/main.qml`, `qml/BrowserButton.qml`,
  `qml/XyldaraEmblem.qml`. The ISO installs the binary at
  `/usr/local/bin/xyldara-browser` (with the `yee-browser` alias) and the QML
  at `/usr/share/xyldara/browser/`.
- `linux/archiso/profile/airootfs/etc/xyldara/browser/blocklist.conf` — tracker
  domain blocklist.
- `linux/archiso/profile/airootfs/usr/share/applications/xyldara-browser.desktop`
  — desktop entry. Super+B (`W-b` in `/etc/xdg/labwc/rc.xml`) opens the
  browser. The Start launcher does not list Browser yet.
- `linux/scripts/build-iso.sh` — builds the component, adds the alias, and
  verifies the installed files, including `libQt6WebEngineCore.so.6`,
  `libQt6WebEngineQuick.so.6`, `/usr/lib/qt6/QtWebEngineProcess`, and the
  blocklist. `linux/archiso/profile/packages.x86_64` adds `qt6-webengine`;
  `linux/scripts/setup-arch-env.sh` adds `qt6-webengine` to the build
  environment.

## How it works

- **Engine:** Qt WebEngine 6 (Chromium) through `WebEngineView` in a Qt Quick
  window. `QtWebEngineQuick::initialize()` runs before `QGuiApplication`.
  The browser clears `QT_QUICK_BACKEND=software` for itself (the labwc session
  exports it for the other Qt Quick applications), sets
  `QSG_RHI_BACKEND=opengl` and `LIBGL_ALWAYS_SOFTWARE=1`, and starts Chromium
  with `QTWEBENGINE_CHROMIUM_FLAGS="--disable-gpu --disable-dev-shm-usage"`.
  In the root live session it sets `QTWEBENGINE_DISABLE_SANDBOX=1` because
  Chromium refuses to start its setuid sandbox as root.
- **Private profile:** the window uses a `QQuickWebEngineProfile` with
  `offTheRecord` set: no history, cookies, or HTTP cache are written to disk.
  The **Clear** button deletes all cookies and clears the HTTP cache
  (`clearHttpCache()`), and prints `XYLDARA_BROWSER_CLEAR ok=1`.
- **Built-in pages (`xyldara://` scheme):** the custom scheme is registered as
  secure and local before the application object exists, and a
  `QWebEngineUrlSchemeHandler` serves three pages:
  - `xyldara://start` — the private start page (crimson top bar, green
    "Private session ready" badge, links to the privacy dashboard and about
    page);
  - `xyldara://privacy` — the privacy dashboard (blue top bar, blocked request
    count, blocklist path and domains, privacy facts);
  - `xyldara://about` — version, engine/Chromium version, profile, start page,
    blocklist, and blocked count (amber top bar).
  Unknown `xyldara://` hosts get a "Page not found" page.
- **Tracker blocking:** a `QWebEngineUrlRequestInterceptor` checks every
  `http`, `https`, `ws`, and `wss` request. A request whose host equals a
  blocklist domain or is a subdomain of one is blocked before a connection
  opens (`info.block(true)`), counted in an atomic counter, announced to QML
  (`blockedCount`), and logged as
  `XYLDARA_BROWSER_BLOCKED host=<host> url=<url> count=<n>`. The blocklist is
  one domain per line (`#` comments); the default is
  `/etc/xyldara/browser/blocklist.conf` and the environment variable
  `XYLDARA_BROWSER_BLOCKLIST` points to another file (used by the tests).

## Blocklist

The live image ships 16 tracker domains in
`/etc/xyldara/browser/blocklist.conf`: `doubleclick.net`,
`googletagmanager.com`, `google-analytics.com`, `googlesyndication.com`,
`googleadservices.com`, `adservice.google.com`, `connect.facebook.net`,
`facebook.net`, `scorecardresearch.com`, `criteo.com`, `criteo.net`,
`taboola.com`, `outbrain.com`, `adnxs.com`, `quantserve.com`, and
`hotjar.com`. Subdomains match too.

## Command line

```
xyldara-browser [URL]              open the private browser window
xyldara-browser --url URL          open the window at URL
xyldara-browser version
xyldara-browser info [--json]
xyldara-browser check <URL>        load a page headlessly and report it
```

- `version` prints `xyldara-browser 0.1.0 (Xyldara Browser, XYLDARA OS)`.
- `info` prints `XYLDARA_BROWSER_INFO` lines (`name`, `engine`, `profile`,
  `home`, `blocklist`) with the Qt WebEngine and Chromium versions; `--json`
  prints one compact JSON object (`name`, `version`, `engine`, `webengine`,
  `chromium`, `profile`, `home`, `blocklist`, `blockedDomains`).
- `check <URL>` runs a headless `QWebEnginePage` with the same private
  profile, blocklist interceptor, and `xyldara://` scheme handler: it loads
  the URL, waits for `loadFinished`, waits 0.6 s for blocked subresources, runs
  JavaScript in the page to read `document.title` and `document.body.innerText`,
  prints one `XYLDARA_BROWSER_CHECK ok=1 url=... title=... blocked=N text=...`
  line (and `XYLDARA_BROWSER_BLOCKED` lines), and exits. Exit codes: 0 ok,
  2 usage or disallowed address, 3 load failed, 4 check timeout/failed.
  `check` sets `QT_QPA_PLATFORM=offscreen` when it is not set.
- Address input (the window address bar and `check`/window URL arguments): a
  value without a scheme gets `https://`; only `http`, `https`, `xyldara`,
  `about`, `data`, and `file` addresses are accepted. Anything else (for
  example `ftp://` or `javascript:`) is refused with
  `Only http, https, and xyldara:// addresses are allowed.` before any load.
  Top-level navigation to other schemes is also ignored by the window
  (`WebEngineView.IgnoreRequest`).

## Browser window

`xyldara-browser` with no arguments opens a 1000×560 Qt Quick window on the
labwc desktop (frame `(139, 82, 1140, 667)`; content origin `(140, 108)` on
the 1280×800 screen):

- **Header (58 px):** emblem, "Xyldara Browser", the `0.1.0 Developer Preview`
  pill, the `Blocked: N` counter, a **Clear** button (content center
  `(824, 29)`, screen `(964, 137)`), and a **Privacy** button (content center
  `(928, 29)`, screen `(1068, 137)`).
- **Toolbar (y 58..106):** **Back**, **Forward**, **Reload**, **Home**,
  the address field, and a crimson **Go** button. Button centers at content
  y=82 (screen y=190): Back `(52, 82)` → `(192, 190)`, Forward `(122, 82)` →
  `(262, 190)`, Reload `(199, 82)` → `(339, 190)`, Home `(269, 82)` →
  `(409, 190)`, address field `(308..900, 66..98)` (click at screen
  `(740, 190)`), Go `(942, 82)` → `(1082, 190)`.
- **Page view (y 106..516):** `WebEngineView` with the private profile and the
  `xyldara://` scheme handler. A click in the address field selects the whole
  address so typing replaces it; Enter or **Go** navigates.
- **Footer (y 516..560):** green/red status line ("Loading …",
  `Loaded "<title>" - private session`, `Could not load …`,
  `Browsing data cleared. The profile stays private.`, or the red address
  error), and `Private · XYLDARA OS 0.7.0`.

The C++ backend exposes `browser.profile`, `browser.blockedCount`,
`browser.resolveUrl(text)`, `browser.clearData()`, `browser.reportReady(url)`,
and `browser.reportLoad(url, title, ok)` to QML as compact JSON strings or
markers. Markers on stderr: `XYLDARA_BROWSER_READY version=0.1.0
engine=QtWebEngine webengine=… chromium=… profile=private url=… blockedDomains=N`,
`XYLDARA_BROWSER_LOAD ok=<0|1> url=… title=… blocked=N`,
`XYLDARA_BROWSER_BLOCKED host=… url=… count=N`, and
`XYLDARA_BROWSER_CLEAR ok=1`.

## Build integration

`linux/scripts/build-iso.sh` compiles `linux/browser` with CMake in the Arch
build environment (`build_component linux/browser xyldara-browser browser`),
installs `/usr/local/bin/xyldara-browser` and the QML files, adds the
`yee-browser` alias, and checks the installed paths and WebEngine files before
packing the ISO. `qt6-webengine` (Qt WebEngine 6.140.1, Chromium 140) is in
`packages.x86_64` and in the build environment from
`linux/scripts/setup-arch-env.sh`.

## Tests

The QEMU/OVMF test `tests/test-iso-boot.py` has two Browser checks; both
passed in the 82/82 run (`1230.15 s`, ISO SHA-256
`bfa82215c4bf8faa820bc179af3754e8cebe4b57ca4c1203dd69ca10ef52b69d`):

1. **Browser check (headless engine)** — `xyldara-browser version` and
   `info`/`info --json` report Qt WebEngine 6.140.1 and Chromium
   140.0.7339.264, the private profile, `xyldara://start`, and the shipped
   blocklist (`/etc/xyldara/browser/blocklist.conf`, 16 domains); the image
   check finds `xyldara-browser`, the `yee-browser` alias, the desktop entry,
   the QML, the blocklist, `/usr/lib/qt6/QtWebEngineProcess`, and
   `libQt6WebEngineCore`. `check xyldara://start` and `check xyldara://privacy`
   loaded the built-in pages (`title=Xyldara Start` and
   `title=Privacy Dashboard`). A `data:` page with JavaScript and requests to
   `tracker.xyldara.test` and `sub.tracker.xyldara.test` (temporary blocklist
   `/tmp/xyldara-browser-test.conf` with `tracker.xyldara.test`) printed
   `XYLDARA_BROWSER_CHECK ok=1 ... title=Tracker Test blocked=2 text=JS_OK`
   and two `XYLDARA_BROWSER_BLOCKED` markers (`count=1`, `count=2`); a
   `data:` page with an unlisted host printed `blocked=0` and no blocked
   marker. `ftp://`, `javascript:`, `check` without a URL, and an unknown
   option exited 2.
2. **Browser window** — opened on the root labwc desktop (frame
   `(139, 82, 1140, 667)`) with a `data:` page that has a green background
   and one blocked tracker request: the log showed
   `XYLDARA_BROWSER_READY ... profile=private ... blockedDomains=1`,
   `XYLDARA_BROWSER_BLOCKED host=tracker.xyldara.test ... count=1`, and
   `XYLDARA_BROWSER_LOAD ok=1 ... title=Tracker Test blocked=1`; the page
   view rendered the green page (381387 green pixels, diff 47.5% vs the
   desktop, saved as `xyldara-browser-tracker.png`). A click on **Home**
   (screen 409,190) opened `xyldara://start` (crimson page bar 4907 red
   pixels, green badge 6664, address text 261 bright pixels, diff 20.2% vs
   the desktop, saved as `xyldara-browser.png`); **Privacy** (screen
   1068,137) opened `xyldara://privacy` (blue bar 4907 pixels, diff 4.5% vs
   the start page, saved as `xyldara-browser-privacy.png`); **Back**
   (192,190) and **Forward** (262,190) loaded start and privacy again (saved
   as `xyldara-browser-back.png` and `xyldara-browser-forward.png`); a click
   in the address field (740,190) selected the address so the typed
   `xyldara://about` plus Enter opened the about page (`title=About Xyldara
   Browser`, amber bar brightness 4907, diff 4.1% vs privacy, saved as
   `xyldara-browser-about.png`); **Clear** (964,137) printed
   `XYLDARA_BROWSER_CLEAR ok=1` and the status line stayed green (693
   pixels, saved as `xyldara-browser-cleared.png`); **Home** loaded the
   start page again and Alt+F4 closed the window and returned to the
   desktop (diff 0.0%, saved as `xyldara-browser-desktop-back.png`).

The window and privacy/about checks use the temporary blocklist
`/tmp/xyldara-browser-test.conf` (one domain), so the privacy and about
screenshots show that path and `(1 domains)`; the CLI `info` check confirms
the shipped `/etc/xyldara/browser/blocklist.conf` has 16 domains. Evidence:
`docs/test-evidence/linux-iso-boot-0.7.0.json` and
`docs/test-evidence/linux-iso-boot-0.7.0-serial.log`. A separate local
headless smoke test of `check` ran in a proot sandbox before the QEMU run.

## Limits (0.1)

- One window, one page at a time: no tabs, no bookmarks, no history, no
  downloads manager, no find-in-page, and no password manager.
- The profile is always off-the-record; there is no persistent profile,
  saved cookies, or session restore option. **Clear** removes cookies and the
  HTTP cache only.
- The blocklist is a static domain list in one file: no filter lists
  (EasyList and similar), no URL path rules, no element hiding, no
  per-site exceptions, and no fingerprinting protection beyond the tracker
  domain block. Blocked requests are a subset of the configured domains.
- No custom user agent, no proxy settings UI (the session proxy environment
  still applies to Chromium), no extensions, no media codecs beyond what
  `qt6-webengine` with `ffmpeg` includes, and no DRM.
- The Chromium sandbox is disabled in the root session
  (`QTWEBENGINE_DISABLE_SANDBOX=1`); normal accounts keep the default
  sandbox setting, which is not tested.
- No Start launcher row or dock button yet: start `xyldara-browser` from a
  shell, the desktop entry, or Super+B.
- Not tested: real network browsing on physical hardware, HTTPS certificate
  errors, live video/audio playback, downloads, and non-root browser sessions.
