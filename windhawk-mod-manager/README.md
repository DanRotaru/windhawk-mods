# Windhawk Mod Manager

A small, fast, native Windows app for managing your [Windhawk](https://windhawk.net) mods: enable, disable, update, install and remove them without opening the full Windhawk UI.

<img width="1236" height="785" alt="image" src="https://github.com/user-attachments/assets/e68fc388-bc55-4c6e-890c-b6e0e9d12137" />

## Why?

Windhawk is great, but its UI is a full code editor (it's built on VSCodium). That makes sense for writing mods. It's a lot when all you want is to quickly switch a mod off, see what has updates, or find that one mod you installed months ago.

Windhawk Mod Manager does those everyday jobs in a single small window:

- **Starts instantly.** One ~530 KB `.exe`, plain Win32. No runtime, no installer, nothing running in the background.
- **Shows everything at once.** All your mods with their version, the latest version, status, user count and author, filtered and searchable.
- **Leaves Windhawk alone.** It reads and writes the same data the Windhawk UI uses, and the Windhawk engine picks up every change on its own. Windhawk itself is not modified.

## Features

- **Grid or table view.** Cards with a checkbox to enable or disable each mod, or a sortable table with every detail in columns (drag the headers to reorder them).
- **Enable / disable** with the checkbox, a double-click, Space, the Toggle button, or the right-click menu. Works on several mods at once.
- **Updates.** Mods with a newer version are highlighted. Update the selected ones or use **Update all**.
- **Install** any mod from the online catalog and **uninstall** mods (settings included).
- **Export, import and reset settings.** Right-click a mod to save its settings to a `.json` file, load them back (on this or another PC), or go back to the defaults. The file is the same JSON Windhawk shows in a mod's Advanced tab.
- **Search** by name, id, description or author, with plain words or a **regex**.
- **Filters.** Installed / enabled / disabled / updates available / the whole online catalog. Author (type to filter the list). Local or online mods.
- **Sort by** name, last update or user count, in either direction.
- **Live refresh.** Changes made elsewhere (the Windhawk UI, your own build scripts) show up on their own.
- **Light and dark theme**, or follow Windows.
- **Remembers everything.** Window size and position, search, filters, sort order, column order and widths, layout and theme come back as you left them.
- **Shortcuts.** Ctrl+F search, F5 refresh, Space toggle, Delete uninstall, Ctrl+A select all, right-click for all actions.
- **Mod page** opens the mod on windhawk.net, and the Windhawk button opens the Windhawk app.

<img width="1937" height="841" alt="image" src="https://github.com/user-attachments/assets/680945cc-7630-4b8b-b80e-02f05bd9e82e" />

## Download and run

1. Download `WindhawkModManager.exe` from the [Releases page](https://github.com/DanRotaru/windhawk-mods/releases).
2. Run it. There's nothing to install.

Windhawk has to be installed. The app finds it on its own: from the running Windhawk, `Program Files`, or the uninstall entry.

The app asks for **administrator rights** when it starts. Windhawk keeps its mod configuration in `HKLM` and its mod files in `ProgramData`, and both need admin rights to change, just as they do for Windhawk itself.

Windows may show a SmartScreen warning because the file isn't signed. Choose **More info → Run anyway**.

## How it works

It performs the same steps as the Windhawk UI, on the same data:

| Action | What it does |
| --- | --- |
| List mods | Reads `HKLM\SOFTWARE\Windhawk\Engine\Mods` and the saved mod sources |
| Enable / disable | Sets the mod's `Disabled` value; the engine loads or unloads the mod by itself |
| Updates / catalog | `https://mods.windhawk.net/catalog.json` |
| Install / update | Downloads the mod's source and the precompiled DLLs that Windhawk itself uses, checks the minimum Windhawk version, adds default values for new settings, then registers the new version |
| Import / reset settings | Replaces the mod's `Settings` values and updates `SettingsChangeTime`, so the engine applies them right away |
| Uninstall | Removes the mod's registry key, DLLs and saved source |

The app only connects to `mods.windhawk.net`. The only thing it stores is its own preferences, in `HKCU\Software\WindhawkModManager`.

## Limitations

- **Portable Windhawk isn't supported.** Only the installed version is.
- **Local mods** (`local@...`, the ones you compile yourself) can be enabled, disabled and removed. They have no online updates or windhawk.net page.
- **Editing individual settings and writing mods** still happen in the Windhawk UI. This app is meant to sit next to it, not replace it.

## Build

```
build-mod-manager.bat
```

- Needs Visual Studio with the C++ tools (found with `vswhere`).
- The source is a single file, `windhawk-mod-manager.cpp`, with no dependencies beyond the Windows SDK.
- Output: `bin\WindhawkModManager.exe` (static CRT, single file, asks for administrator rights through its manifest).
- The exe icon is Windhawk's own with the hawk recolored, stored in `app.ico` and embedded via `app.rc`.

## Building mods from the app

For working on the mods in this repo. When the exe is inside a folder that has `build\build.ps1` (like `windhawk-mod-manager\bin` in this repo), a **Build...** button appears after Uninstall, and in the right-click menu under it. How the app is started (shortcut, arguments, current folder) doesn't matter. It opens a window that does what the repo's `build.bat` does, with the same [`build.ps1`](../build/README.md):

- **Suggests what to build.** The repo folder is watched, and mods whose source differs from the installed copy are marked *Changed* and checked by themselves.
- **Click** mods to check them and press **Build**, or **double-click** one to build only that mod. Several are built one after another, with the compiler output below. **Stop** ends the build.
- **Options:** *Release (-O2)*, *Compile only* and *No PCH* are `build.ps1`'s `-Release`, `-CompileOnly` and `-NoPch`.
- **Update installed copy** (on by default) deploys over the mod you have installed, also a published one. Turned off, it always deploys as `local@<id>` like `build.bat`, which adds a second copy next to a published one.

The build script runs as administrator, like the app itself, so there's no extra UAC prompt.

## Disclaimer

This is an unofficial tool and isn't affiliated with Windhawk or its author. Mods run code inside other programs, so only install mods you trust.
