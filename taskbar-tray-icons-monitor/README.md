# Taskbar Tray Icons Monitor

A [Windhawk](https://windhawk.net/) mod that shows the tray (notification area)
icons of the apps you choose on the taskbar of your other monitors. Windows
only shows tray icons on the main taskbar.

![Taskbar Tray Icons Monitor](screenshots/main.webp)

Target: `explorer.exe`, Windows 11.

## Features

- **Your apps**: add apps by the full path of their exe
  (`C:\Program Files\App\app.exe`) or just its file name (`app.exe`).
  Environment variables such as `%LOCALAPPDATA%` are allowed.
- **Monitors**: show the icons on all secondary monitors, or only on the ones
  you list (`2`, `2, 3`), numbered as in Settings > Display.
- **Position**: a row at the left or the right end of the taskbar, in the order
  of the list, with an adjustable offset and spacing.
- **Tooltip as text**: shows the first line of each icon's tooltip next to it
  (e.g. "1 working · 2 idle"), with the text left or right of the icon, or text
  only. Cut parts you don't need with **Remove text**; the hover tooltip keeps
  the full text.
- **Text style**: color, opacity, font size and maximum width.
- **Icon size**: each icon's own size, pixel for pixel like the main tray
  (sharpest), or a custom size scaled with the monitor's DPI.
- **Works like the real icon**: left, right, middle and double clicks and the
  context menu are passed to the app. The hover tooltip has the Windows 11 look
  and follows the taskbar's light or dark mode.

## Settings

| Setting | Default | Description |
| --- | --- | --- |
| Apps | (empty) | Full exe path (`C:\Program Files\App\app.exe`) or file name (`app.exe`) of each app. Add as many as you like. |
| Monitors | (empty) | Monitor numbers to show the icons on, as in Settings > Display: `2`, `2, 3`, `2 3` or `2;3`. Empty means all secondary monitors. |
| Position | Left | Left or right end of the secondary taskbars. |
| Offset from the edge | 8 px | Distance from the chosen end. |
| Icon size | 0 | 0 draws each icon at its own size, pixel for pixel, like the main tray (sharpest). Other values are scaled with the monitor's DPI. |
| Space around each icon | 8 px | Padding on each side of an item. |
| Show the tooltip as text | on | Shows the first line of each icon's tooltip as text next to it. |
| Layout | Icon with text on the right | Icon only, icon with text on the right, icon with text on the left, or text only. Used when the text is on. |
| Remove text | `EiHAI -` | Parts to cut from the text on the taskbar, separated by `;` (e.g. `EiHAI - ;Status: `). The hover tooltip keeps the full text. |
| Text color | `#FFFFFF` | Hex color (`#RRGGBB` or `#RGB`). |
| Text opacity | 75 % | |
| Font size | 10 px | Segoe UI Variable, scaled with the monitor's DPI. |
| Maximum text width | 500 px | Longer text is cut with an ellipsis. |

## Notes

Icons of apps that were already running when the mod started appear once the
app updates its icon. The mod asks the listed apps to add their icons again
when it starts, which works for most apps; otherwise restart the app.

## How it works

- Apps send their tray icons to the main taskbar (`Shell_TrayWnd`) with
  `WM_COPYDATA`. The mod subclasses that window and keeps a copy of every
  icon, its tooltip and its callback message.
- Each secondary taskbar (`Shell_SecondaryTrayWnd`) gets a layered child window
  that draws the icons of the listed apps and forwards mouse input to the app.
- When the mod starts (or the app list changes), the listed apps get a
  `TaskbarCreated` message so they add their icons again; icons that existed
  before the mod loaded are picked up that way. If an app ignores it, restart
  the app.
- The hover tooltip is a XAML `ToolTip`, the same control as the main
  taskbar's tooltips. Each secondary taskbar gets a small XAML island
  (behind the taskbar's own content, never seen) that is moved over the
  hovered icon to open the tooltip above it, in the taskbar's light or dark
  theme.

---

Created with ❤️ by [DanRotaru](https://dan13.me/?utm_source=taskbar-tray-icons-monitor)
