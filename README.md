# Windhawk Mods by DanRotaru

A collection of my [Windhawk](https://windhawk.net/) mods for Windows.

Windhawk is a customization marketplace for Windows that lets small native
mods hook into running programs. Each folder in this repository contains one
mod: a single `*.wh.cpp` source file plus its own README.

## Mods

| Mod | Description | &nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;Preview&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp; |
| --- | --- | --- |
| [Explorer Command Bar](explorer-command-bar/)&nbsp;[🡵](https://windhawk.net/mods/explorer-command-bar "View on Windhawk") | Adds custom action buttons and dropdown menus to the Windows 11 File Explorer command bar, and lets you hide the built-in buttons, separators and spacing. | <img src="explorer-command-bar/screenshots/main.gif" alt="Explorer Command Bar" width="300"> |
| [Explorer New Look](explorer-new-look/)&nbsp;[🡵](https://windhawk.net/mods/explorer-new-look "View on Windhawk") | Gives File Explorer a Mica sidebar with favorites, drives and a shelf, and a rounded content panel with roomier rows and rounded selections. Also available [without Windhawk](#explorer-new-look-without-windhawk). | <img src="explorer-new-look/screenshots/main.webp" alt="Explorer New Look" width="300"> |
| [Chrome Context Menu Items](chrome-context-menu-items/)&nbsp;[🡵](https://windhawk.net/mods/chrome-context-menu-items "View on Windhawk") | Hides, adds, groups and reorders Google Chrome's context menu items, restyles Chrome's menus, and tweaks tabs and extension buttons. | <img src="chrome-context-menu-items/screenshots/main.gif" alt="Chrome Context Menu Items" width="300"> |
| [Chrome PiP Customizer](chrome-pip-customizer/)&nbsp;[🡵](https://windhawk.net/mods/chrome-pip-customizer "View on Windhawk") | Customizes Chrome's video picture-in-picture window: removes the hover dimming, moves the playback controls to the bottom, hides the site name, and hides any button. | <img src="chrome-pip-customizer/screenshots/main.webp" alt="Chrome PiP Customizer" width="300"> |
| [Start Menu Groups](start-menu-groups/)&nbsp;[🡵](https://windhawk.net/mods/start-menu-groups "View on Windhawk") | Adds your own app groups to the Windows 11 Start menu in the style of Start's category view, with resizable tiles, programs, websites, custom icons and a drag & drop settings window. | <img src="start-menu-groups/screenshots/start-menu.gif" alt="Start Menu Groups" width="300"> |
| [Storage Explorer](storage-explorer/)&nbsp;[🡵](https://windhawk.net/mods/storage-explorer "View on Windhawk") | Shows what takes up space on your drives and searches files and folders as you type, in a window opened from File Explorer with a shortcut, with a folder tree that shows sizes. | <img src="storage-explorer/screenshots/storage.gif" alt="Storage Explorer" width="300"> |
| [Taskbar Tray Icons Monitor](taskbar-tray-icons-monitor/)&nbsp;[🡵](https://windhawk.net/mods/taskbar-tray-icons-monitor "View on Windhawk") | Shows the tray icons of the apps you choose on the taskbars of all your monitors, optionally with their tooltip as text next to them. Clicks, the context menu and the tooltip work like on the main taskbar. | <img src="taskbar-tray-icons-monitor/screenshots/main.webp" alt="Taskbar Tray Icons Monitor" width="300"> |
| [Notepad++ UI](npp-ui/) | Gives Notepad++ a Windows 11 look: Mica or Acrylic behind the whole window, code included, redesigned tabs and scroll buttons, a modern Document List, and less space above the tabs. | <img src="npp-ui/screenshots/main.png" alt="Notepad++ UI" width="300"> |
| [Notepad3 UI](notepad3-ui/) | Gives Notepad3 a Windows 11 look: Mica or Acrylic behind the whole window, code included, thin scrollbars, no border around the code, and transparent toolbar and status bar. | <img src="notepad3-ui/screenshots/main.png" alt="Notepad3 UI" width="300"> |
| [Explorer Default Folder](explorer-default-folder/)&nbsp;[🡵](https://windhawk.net/mods/explorer-default-folder "View on Windhawk") | Opens new File Explorer windows and tabs in a folder of your choice instead of This PC or Home, or reopens the last closed folder. | |

### Explorer New Look without Windhawk

If you want Explorer New Look without Windhawk, there's a standalone version: a single `ExplorerNewLook.exe` tray app that turns the new look on and off. Download it from [DanRotaru/explorer-new-look](https://github.com/DanRotaru/explorer-new-look) ([Releases](https://github.com/DanRotaru/explorer-new-look/releases)). Use one or the other, not both at once.

## Tools

| Tool | Description |
| --- | --- |
| [Windhawk Mod Manager](windhawk-mod-manager/) | A small, fast, native Win32 app for managing your Windhawk mods: enable, disable, update, install and remove them without opening the full Windhawk UI. Grid or table view, search with regex, filters, live refresh, light and dark theme. Download `WindhawkModManager.exe` from the [Releases page](https://github.com/DanRotaru/windhawk-mods/releases). |

## Installing a mod

1. Install [Windhawk](https://windhawk.net/).
2. Open Windhawk and click **Create a new mod**.
3. Replace the template contents with the mod's `*.wh.cpp` file from this
   repository.
4. Click **Compile mod**, then adjust the options under **Settings**.

Mods published to the official Windhawk marketplace can instead be installed
directly from the Windhawk **Explore** tab.

## Development

Mods are single C++ files with a Windhawk metadata header (`==WindhawkMod==`)
that declares the target process, architecture, compiler options and settings
schema. They can be edited and compiled inside the Windhawk mod editor, or
built from this repository with the build scripts below.

## Building

[`build.bat`](build.bat) in the repository root compiles a mod with
Windhawk's own bundled compiler and deploys it to the installed Windhawk, the
same way **Compile Mod** in the editor does. Compiler errors are printed in
the terminal, and the running mod is reloaded right away. No toolchain other
than Windhawk is needed.

1. Set the Windhawk install folder in build.ini:

   ```
   [Windhawk]
   WindhawkPath=C:\Software\Windhawk
   ```

   This can be skipped if Windhawk is installed in `%ProgramFiles%\Windhawk`.
2. Build a mod:

   ```
   build.bat                          :: pick a mod from a menu
   build.bat explorer-command-bar     :: build that mod directly
   build.bat explorer-command-bar -CompileOnly
   build.bat explorer-command-bar -Release
   ```

   Started without a mod name (for example by double-clicking it),
   `build.bat` lists the mods in the repository; choose one with the arrow
   keys and press Enter. Any `-Options` are passed on to the build.

Deploying needs admin rights, so each build shows a UAC prompt. To deploy
without prompts, run `build\build.ps1 -InstallDeployTask` once; it installs
an elevated scheduled task that does the deploy step.

See [`build/README.md`](build/README.md) for all options and a description
of how compiling and deploying works.

## Contributing

Bug reports and feature requests are welcome — please open an issue describing
your Windows version (e.g. 11 25H2) and the mod's settings you are using.

## License

[MIT](LICENSE) © Dan Rotaru <[dan13.me](https://dan13.me/)>
