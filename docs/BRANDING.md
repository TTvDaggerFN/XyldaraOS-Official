# YeeYeeOS visual identity

The visual direction comes from the earlier YeeYeeOS desktop preview. It is
implemented for the first time in the 0.6.0 `yee-shell` QML screen
(`linux/shell/qml/main.qml`); see `docs/screenshots/yee-desktop-0.6.0.png`.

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
- Live image hostname: `yee-live`
- Components: YeeYee Desktop, YeeYee Setup, YeeYee Runtime (YYR), YeeYee
  Browser, YeeYee Defender, YeeYee Store, YeeYee AI
