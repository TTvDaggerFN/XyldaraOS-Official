# YeeYeeOS visual identity

The visual direction comes from the earlier YeeYeeOS desktop preview. It was
first implemented in the 0.6.0 `yee-shell` QML screen and now covers the
0.7.0 login screen, lock screen, desktop, top bar, dock, Start launcher,
YeeYee Settings (including the Network, Audio, System with the COMPUTER NAME and REGIONAL cards, and Display panes), YeeYee Files, and the labwc
window theme (`/usr/share/themes/YeeYee/openbox-3/`). See
`docs/screenshots/yee-login-0.7.0.png`,
`yee-login-unfocused-0.7.0.png`, `yee-login-focused-0.7.0.png`,
`yee-login-error-0.7.0.png`, `yee-login-yee-0.7.0.png`,
`yee-login-yee-error-0.7.0.png`, `yee-desktop-yee-0.7.0.png`,
`yee-login-returned-0.7.0.png`, `yee-login-yee-second-0.7.0.png`,
`yee-desktop-yee-peruser-0.7.0.png`, `yee-desktop-yee-after-settings-0.7.0.png`,
`yee-lockscreen-0.7.0.png`, `yee-desktop-0.7.0.png`,
`yee-power-panel-0.7.0.png`, `yee-power-panel-restart-0.7.0.png`,
`yee-power-panel-poweroff-0.7.0.png`, `yee-start-panel-0.7.0.png`,
`yee-start-panel-mouse-0.7.0.png`, `yee-settings-0.7.0.png`,
`yee-settings-maximized-0.7.0.png`, `yee-settings-minimized-0.7.0.png`,
`yee-settings-moved-0.7.0.png`, `yee-settings-resized-0.7.0.png`,
`yee-settings-titlebar-close-0.7.0.png`,
`yee-settings-snap-base-0.7.0.png`, `yee-settings-snap-right-0.7.0.png`,
`yee-settings-snap-unsnapped-0.7.0.png`, `yee-settings-snap-left-0.7.0.png`,
`yee-settings-snap-corner-0.7.0.png`, `yee-settings-snap-top-0.7.0.png`,
`yee-settings-snap-restored-0.7.0.png`,
`yee-settings-corner-resized-0.7.0.png`,
`yee-settings-corner-resized-tl-0.7.0.png`, `yee-settings-network-0.7.0.png`,
`yee-settings-wifi-list-0.7.0.png`, `yee-settings-wifi-scan-0.7.0.png`,
`yee-settings-wifi-join-0.7.0.png`,
`yee-settings-wifi-join-failed-0.7.0.png`,
`yee-settings-wifi-joined-0.7.0.png`,
`yee-settings-audio-pane-0.7.0.png`,
`yee-settings-audio-volume-down-0.7.0.png`,
`yee-settings-audio-volume-up-0.7.0.png`,
`yee-settings-audio-muted-0.7.0.png`,
`yee-settings-audio-unmuted-0.7.0.png`,
`yee-settings-audio-outputs-0.7.0.png`,
`yee-settings-audio-output-picked-0.7.0.png`,
`yee-settings-audio-output-back-0.7.0.png`,
`yee-settings-network-disconnected-0.7.0.png`, `yee-files-0.7.0.png`,
`yee-files-lab-0.7.0.png`, `yee-files-rename-dialog-0.7.0.png`,
`yee-files-renamed-0.7.0.png`, `yee-files-copy-dialog-0.7.0.png`,
`yee-files-copied-file-0.7.0.png`, `yee-files-copied-folder-0.7.0.png`,
`yee-files-move-dialog-0.7.0.png`, `yee-files-moved-0.7.0.png`,
`yee-files-delete-dialog-0.7.0.png`, `yee-files-deleted-0.7.0.png`,
`yee-start-panel-search-0.7.0.png`, `yee-files-trash-0.7.0.png`,
`yee-files-replace-dialog-0.7.0.png`, `yee-files-dragged-0.7.0.png`,
`yee-settings-audio-input-0.7.0.png`, `yee-settings-audio-app-0.7.0.png`,
`yee-settings-system-hostname-0.7.0.png`,
`yee-settings-system-timezone-0.7.0.png`,
`yee-settings-system-cst-0.7.0.png`,
`yee-settings-system-locale-0.7.0.png`,
`yee-settings-system-keyboard-0.7.0.png`,
`yee-settings-system-proxy-before-0.7.0.png`,
`yee-settings-system-proxy-0.7.0.png`,
`yee-settings-system-proxy-cleared-0.7.0.png`,
`yee-settings-display-clock-seconds-0.7.0.png`,
`yee-settings-display-clock-12h-0.7.0.png`,
`yee-settings-yee-system-0.7.0.png`,
`yee-settings-yee-keyboard-0.7.0.png`,
`yee-settings-yee-proxy-0.7.0.png`, `yee-settings-yee-clock-0.7.0.png`,
`yee-settings-display-mode-1024-0.7.0.png`,
`yee-settings-display-mode-back-0.7.0.png`,
`yee-settings-display-scale-75-0.7.0.png`,
`yee-settings-display-scale-back-0.7.0.png`,
`yee-files-new-folder-dialog-0.7.0.png`, `yee-files-new-folder-0.7.0.png`,
`yee-files-new-folder-undo-0.7.0.png`, `yee-files-search-0.7.0.png`,
`yee-files-search-preview-0.7.0.png`, and
`yee-files-search-revealed-0.7.0.png`.

## Direction

- Graphite and black interface base.
- Silver and metallic surfaces.
- Restrained red accent lighting.
- Translucent glass panels.
- Rounded and angular industrial styling.
- Smooth, lightweight animations; no effect may reduce stability.
- Minimal clutter; content comes before decoration.

## Palette tokens

| Token | Value | Use |
| --- | --- | --- |
| `yee-black` | `#0B0C0E` | backdrop, deepest layer |
| `yee-graphite` | `#171A1F` | window bodies, panels |
| `yee-graphite-raised` | `#232830` | title bars, dock, raised surfaces |
| `yee-metal` | `#AEB6C2` | silver text, borders, metallic edges |
| `yee-metal-dim` | `#6E7783` | secondary text, inactive items |
| `yee-red` | `#D62B2B` | focus ring, active state, restrained accent |
| `yee-red-dim` | `#7A1B1B` | pressed/hover accent |
| `yee-glass` | `rgba(23, 26, 31, 0.72)` | translucent panels with blur where cheap |
| `yee-white` | `#F2F4F7` | primary text on dark surfaces |

## Shape and motion

- Corner radii: 6 px for controls, 10 px for windows, 14 px for floating
  panels (Start Menu, Control Center).
- Thin 1 px metallic borders; red accent appears only on focus/active states.
- Animations: 120-180 ms ease-out for open/close and focus changes; disabled
  when the system is under load or animations are turned off.

## Naming

- Product: **YeeYeeOS**
- Developer: **YeeYeeDevelopment**
- Linux edition codename for 0.5.0: **Linux Foundation**
- Linux edition codename for 0.6.0: **Desktop Foundation**
- Linux edition codename for 0.7.0: **System Integration**
- Live image hostname: `yee-live`
- Window theme: `YeeYee` (labwc/openbox-3), red active border, silver title
  text, minimize/maximize/close icons on the right
- Login and lock screen: `yee-login` (login manager script),
  `yee-lockscreen` (login greeter and session lock screen), PAM service
  `yee-login`; the same dark grid backdrop, red YeeYee logo tile, large clock
  and date, and red focus/error ring are shared by both modes. The login
  screen's session picker uses pill chips below the avatar: the selected
  account is red with white text, the others raised graphite with silver
  text; the avatar shows the selected account's initial
- Components: YeeYee Desktop, YeeYee Setup, YeeYee Runtime (YYR), YeeYee
  Browser, YeeYee Defender, YeeYee Store, YeeYee AI
