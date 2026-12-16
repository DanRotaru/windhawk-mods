# Taskbar Tray Icons Monitor

A [Windhawk](https://windhawk.net/) mod that shows the tray icons of the apps
you select in a separate area of the taskbar, on the monitors you choose. It's
meant for keeping an eye on a few status icons (a build, sync, a VPN) from any
monitor.

**This isn't a second system tray.** The mod only shows live copies of the
selected apps' icons. The real tray stays as it is, on the main taskbar. Other
icons, the hidden icons menu and the quick settings aren't copied.

![Taskbar Tray Icons Monitor](screenshots/main.webp)

Target: `explorer.exe`, Windows 11.

## Features

- **Your apps**: add apps by the full path of their exe
  (`C:\Program Files\App\app.exe`) or just its file name (`app.exe`).
  Environment variables such as `%LOCALAPPDATA%` are allowed.
- **Monitors**: show the icons on all monitors, or only on the ones you list
  (`2`, `2, 3`), counted from left to right. By default the main taskbar gets
  a copy too (handy for the text); list only your other monitors to leave it
  out.
- **Position**: at the left edge of the taskbar, before or after the tray icons,
  or before or after the clock. **Position offset** moves the icons further to
  the right or the left. The icons are part of the taskbar, which makes room for
  them if needed.
- **Tooltip as text**: shows the first line of each icon's tooltip next to it
  (e.g. "1 working · 2 idle"), with the text left or right of the icon, or text
  only (**Layout**). Cut parts you don't need with **Remove text**; the hover
  tooltip keeps the full text.
- **Text style**: color (automatic for a light or dark taskbar, or your own),
  opacity, font size and maximum width.
- **Icon size**: each icon's own size, pixel for pixel like the main tray
  (sharpest), or a custom size scaled with the monitor's DPI.
- **Works like the real icon**: left, right, middle and double clicks and the
  context menu are passed to the app.

## Settings

| Setting | Default | Description |
| --- | --- | --- |
| Apps | (empty) | Full exe path (`C:\Program Files\App\app.exe`) or file name (`app.exe`) of each app. Add as many as you like. |
| Monitors | (empty) | Monitor numbers to show the icons on, counted from left to right (the leftmost monitor is 1): `2`, `2, 3`, `2 3` or `2;3`. Empty means all monitors, the main one included. Windows' own `\\.\DISPLAYn` numbers often differ from the numbers in Settings > Display, so they aren't used. |
| Position | Left | Left (at the edge of the taskbar), right before the tray icons, right after the tray icons, right before the clock, or right after the clock. On a vertical taskbar, left is the top and right is the bottom. |
| Position offset | 0 px | Moves the icons from their position: positive numbers to the right, negative to the left (e.g. `-20`). On the right, the icons next to them don't make room for this. |
| Icon size | 0 | 0 draws each icon at its own size, pixel for pixel, like the main tray (sharpest). Other values are scaled with the monitor's DPI. |
| Space around each icon | 8 px | Padding on each side of an item. |
| Layout | Icon with text on the right | Icon only, icon with text on the right, icon with text on the left, or text only. The text is the first line of each icon's tooltip. A vertical taskbar shows only the icons. |
| Remove text | (empty) | Parts to cut from the text on the taskbar, separated by `;` (e.g. `MyApp - ;Status: `). The hover tooltip keeps the full text. |
| Text color | `auto` | Hex color (`#RRGGBB` or `#RGB`), or `auto`: follows the light or dark taskbar. |
| Text opacity | 75 % | |
| Font size | 10 px | Scaled with the monitor's DPI. |
| Maximum text width | 500 px | Longer text is cut with an ellipsis. |

## Styling

The icons are native XAML elements, so they can be styled with the
[Windows 11 Taskbar Styler](https://windhawk.net/mods/windows-11-taskbar-styler)
mod. The targets are:

- `StackPanel#TrayIconsMonitor`: the area with all the icons
- `Button#TrayIconsMonitorButton`: the button of an icon
- `Image#TrayIconsMonitorIcon`: the icon
- `TextBlock#TrayIconsMonitorText`: the text

## Similar mods

- [Split Tray](https://windhawk.net/mods/split-tray) splits the tray between
  displays, with rules for which tray each icon goes to. This mod leaves the
  tray alone and shows copies of the icons.
- [Taskbar multi-tray](https://windhawk.net/mods/taskbar-multi-tray) shows the
  whole system tray on other monitors. This mod shows only the apps you select,
  and can show their tooltips as text.

## Notes

Windows 11 only.

Icons of apps that were already running when the mod started appear once the
app updates its icon. The mod asks the listed apps to add their icons again
when it starts, which works for most apps; otherwise restart the app.

## How it works

- The taskbar windows are found once when the mod loads, and caught as they
  are created afterwards (hooks on `CreateWindowExW` and
  `CreateWindowInBand`). There is no polling.
- Apps send their tray icons to the main taskbar (`Shell_TrayWnd`) with
  `WM_COPYDATA`. The mod subclasses that window and keeps each icon's
  tooltip and callback message, and a copy of the icon itself for the listed
  apps only.
- The icons are native XAML elements in each taskbar's own tree. On the right,
  they're added to the notification area (`SystemTrayFrameGrid`), next to the
  tray icons or the clock. On the left, they're added to the taskbar's
  `RootGrid`.
- On the left, the task buttons are moved only if the icons would overlap them:
  the first button gets a margin. The row of buttons itself gets none, because
  newer versions of Windows 11 have the tray in that row and draw it in the
  wrong place then.
- The XAML root of a taskbar is found as in "Multirow taskbar for Windows 11" by
  m417z. If Explorer creates a taskbar's XAML again, the icons are added again.
- Mouse input on an icon is passed to the app as the icon's callback message.
- When the mod is enabled in a running Explorer, the listed apps get a
  `TaskbarCreated` message so they add their icons again; icons that existed
  before the mod loaded are picked up that way. When the app list changes,
  only the newly added apps get it. If an app ignores it, restart the app.
  When the mod loads with Explorer, the taskbar is subclassed before any app
  adds its icons, so nothing needs to be asked.

---

Created with ❤️ by [DanRotaru](https://dan13.me/?utm_source=taskbar-tray-icons-monitor)
