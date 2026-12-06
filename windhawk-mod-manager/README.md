# Windhawk Mod Manager

A small native Win32 app (single `main.cpp`, no dependencies) for managing
installed Windhawk mods without opening the Windhawk UI.

## Features

- **List** of installed mods (name, id, version, latest version, status,
  users, author, description). Colour: blue = update available, grey = disabled.
- **Auto refresh**: the engine's registry key is watched, so mods enabled,
  disabled, installed, updated or removed elsewhere (Windhawk UI,
  `build\build.ps1`, ...) update in the list on their own.
- **Toggle** enable/disable: button, double-click, or Space (works on a
  multi-selection).
- **Update** the selected mods, or **Update all**.
- **Search** by plain text (every word must match name, id, description or
  author) or by **regex** (case-insensitive, ECMAScript syntax).
- **Filters**: view (installed / updates available / whole online catalog),
  **author**, and **source** (local `local@...` mods / online mods).
- **Install** mods from the online catalog, **Uninstall** (also Delete key),
  open the mod's page on windhawk.net.
- **Light / dark theme**: Theme = System (follows Windows' app mode, live),
  Light or Dark; remembered in `HKCU\Software\WindhawkModManager`. Dark mode
  covers the title bar, list, header, scrollbars, buttons, combo boxes,
  search box and tooltips (message boxes stay light).
- Ctrl+F focuses search, F5 refreshes, column headers sort.

## How it works

It uses the same data and the same steps as the Windhawk UI:

| Action | What it does |
| --- | --- |
| list | `HKLM\SOFTWARE\Windhawk\Engine\Mods\<id>` + `<AppData>\ModsSource\<id>.wh.cpp` |
| enable / disable | writes the mod's `Disabled` value; the engine reacts by itself |
| check updates / search | `https://mods.windhawk.net/catalog.json` |
| install / update | downloads the source and the precompiled DLLs (`mods.windhawk.net/mods/<id>/<ver>_<32\|64\|arm64>.dll`), checks `minWindhawkVersion`, writes `Version/Include/Exclude/Architecture`, adds defaults for new settings, then writes `LibraryFileName` (the engine reloads the mod), saves the source and removes old DLLs |
| uninstall | deletes the registry key, DLLs and saved source |

Storage paths and the registry key come from `windhawk.ini` (found via a
running `windhawk.exe`, `%ProgramFiles%\Windhawk` or the uninstall entry);
the defaults are used otherwise. Portable Windhawk isn't supported.

`local@...` mods (built locally) can be toggled and removed, but they have no
online updates.

The app needs administrator rights (HKLM + ProgramData) and asks for them
through its manifest.

## Build

```
build-mod-manager.bat
```

Needs Visual Studio with the C++ tools (found with `vswhere`). Output:
`bin\WindhawkModManager.exe` (static CRT, single file).
