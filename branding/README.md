# XYLDARA OS brand assets

Product: **XYLDARA OS** · Short name: **Xyldara** · Developer: **YeeYeeDevelopment**
Tagline: **Beyond the Expected.** · Base: Arch Linux

| File | Use |
| --- | --- |
| `xyldara-emblem.svg` | Standalone angular geometric X emblem (brushed titanium X, crimson core); 64x64 viewBox |
| `xyldara-emblem-mono.svg` | Single-colour emblem for one-colour printing |
| `xyldara-logo-primary-dark.svg` | Primary horizontal logo with wordmark and tagline, for dark backgrounds |
| `xyldara-logo-primary-light.svg` | Primary horizontal logo for light backgrounds |
| `xyldara-logo-mono-light.svg` | Monochrome logo, light ink (dark backgrounds) |
| `xyldara-logo-mono-dark.svg` | Monochrome logo, dark ink (light backgrounds) |
| `xyldara-app-icon.svg` | Application icon (graphite tile with the emblem) |
| `xyldara-boot-splash.svg` | Boot splash artwork and boot logo |
| `xyldara-wallpaper.svg` | Desktop wallpaper with the emblem and tagline |

The same emblem geometry is drawn natively by the shell QML
(`XyldaraEmblem.qml`), the lock/login screen (`QPainter`), and the console
splash (`xyldara-splash`), so the brand does not depend on an SVG renderer
at runtime. The build copies these files to `/usr/share/xyldara/branding/`
in the live image and installs `xyldara-app-icon.svg` as the application icon.
