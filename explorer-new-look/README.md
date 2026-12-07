# Explorer New Look

A [Windhawk](https://windhawk.net/) mod that gives the Windows 11 File
Explorer a modern two-part layout: a **Mica sidebar** and a **rounded content
panel**.

Target: `explorer.exe`, Windows 11 24H2 / 25H2 / 26H2 (WinAppSDK File
Explorer).

## Features

- **Mica sidebar** replacing the navigation pane, collapsible to an icon rail
  with the button left of the tabs or **Ctrl+B**:
  - **Home**: the mod's own Home page in the panel. Add folders, files,
    apps, commands and websites with **Add**, the page's right-click menu or
    by dropping them on the page; they're grouped by type (or shown all
    together, from the dropdown next to **Add**) and kept across restarts.
    The Home button in the sidebar takes dropped files and folders too.
    A new install starts with a few examples (C:\Program Files, Notepad, a Command Prompt
    in C:\ and two websites). Double-click to open; select with click, Ctrl+click or a drag rectangle;
    drag items to reorder them. Each item has *Properties*: arguments, start
    folder, name, icon (image, app or icon file, any website's favicon, or a
    glyph), *Run as administrator* and window style.
  - **Favorites**: your Quick access pins as a grid of tiles. Click to open,
    middle-click for a new window, right-click for the shell context menu.
    Drop folders on them to pin them to Quick access, and drag them to reorder them (the order is kept by the mod; Quick access has no API to reorder its pins).
  - **This PC**: your drives (collapsible), and optionally your user name
    above them, which opens your profile folder.
  - **Shelf**: drop files on it, drag them out to another folder later.
    Shared by all File Explorer windows until File Explorer restarts.
  - **Settings**: opens the mod's WinUI 3 settings window, laid out like the
    one of Explorer Command Bar: pages (Layout, Appearance, Sidebar, File
    list, Custom Context Menu) in a navigation pane with Import / Export (YAML or
    JSON), Donate and the credit line, a card per setting, and Save /
    Discard changes. It writes the same settings as Windhawk, after a UAC
    prompt.
  - The current folder is highlighted; the mouse wheel scrolls the sidebar.
- **Rounded content panel** with the address bar, the command bar and the file
  list. The backdrop shows through it a bit darker (panel opacity), and around
  it, tinted (backdrop darkness).
- **Item count bar** at the bottom of the panel (`14 items   5 selected · 5.6 KB`),
  replacing the status bar, with Details and Large icons view buttons on the
  right.
- **Roomier rows** in the Details, List and Content views.
- **Split view (beta, off by default)**: with *Show the split view button*
  on, a button in the bottom right corner of the panel shows the current
  folder in two panes side by side (the right pane is a new tab in the same
  folder, with an address row of its own). Drag the gap to resize, double-click
  it to even the panes; click the button again to close the right pane.
- **Rounded selections** with a 1 px margin for hover, selection and the
  drag-selection rectangle, in the Windows accent color.
- **Double-click empty space** in the file list to go to the parent folder
  (on by default).
- **Custom context menu** on **Alt+right-click** or **middle-click** in the
  file list (Alt+right-click on by default; the middle-click is off by default): your own menu instead of File Explorer's, working on the selected
  items or the current folder. Each item runs a program (optionally as
  administrator), opens a folder, file or URL, or does one of the built-in
  actions: copy path, copy name, new folder, new text document, show hidden
  items, show file name extensions, refresh, properties. Items can be shown
  only for a selection, no selection, only files or only folders, and grouped
  into submenus. Programs and arguments take placeholders: `%folder%`,
  `%selected%`, `%first%`, `%name%`, `%path%`, `%count%`, and environment
  variables. Edit the items on the **Custom Context Menu** page of the
  settings window: a list with add, separator, move, duplicate, delete and
  restore defaults, and the selected item's properties below it.

## Settings

| Setting | Default | |
| --- | --- | --- |
| Sidebar width | 200 | Pixels at 100% scaling (collapsed: 52) |
| Theme | Windows | Accent color (selection, highlights) and the tint of the sidebar, the top bar and the file list: Windows (system accent, neutral backdrop), Arke orange, Blue, Indigo, Purple, Pink, Red, Amber, Green, Teal, Graphite, Ocean, Forest, Sunset, Midnight, Mocha, Darken, and the solid File Explorer (its own colors), Onyx and Slate, which cover the backdrop instead of tinting it. Picked from a gallery of tiles at the top of Appearance, with a reset button next to the Themes header |
| Window backdrop | Mica | Mica, Mica Alt, Acrylic or File Explorer's own |
| Backdrop darkness | 15% | Tint over the backdrop behind the sidebar and tabs |
| Panel style | Dark | The backdrop shows through the panel and the file list (dark mode). Dark: darker than the backdrop (*Panel darkness*, 65%). Light: a bit lighter |
| Panel spacing | 4 | Space right of and below the panel |
| Panel corner radius | 8 | |
| Panel color | auto | `191919` dark / `FFFFFF` light, to match the file list |
| Move the address bar and command bar into the panel | on | Also draws the tabs as rounded pills. When off, the command bar gets the address bar's background |
| Show the item count | on | |
| Show the git branch | on | The Git icon and the branch of the current folder in the bottom left corner of the panel, when Git is installed and the folder is in a Git repository (local drives only). Click it to search, switch, create or fetch branches |
| Show the split view button (beta) | off | A button in the bottom right corner of the panel which shows two panes side by side |
| Navigation buttons in the sidebar | off | Back, forward, up and refresh next to Home; the address bar gets their space |
| Gap between navigation buttons | -10 | In the address bar row; negative brings them closer |
| Sidebar sections | all on | Home, favorites (grid or list, 3 columns, names on/off, label off), drives, shelf, Settings. Also from the sidebar's right-click menu (on empty space or on Home). Hiding Home hides the separator after it too |
| Show the user item in This PC | off | On the Sidebar page: your user name above the drives in This PC; click it to open your profile folder |
| Separators | after Home, below the command bar | Each separator can be turned on or off, also one after the favorites |
| Item font | File Explorer's font, size 0 | Font family (picked from the installed fonts) and size in points of the file list |
| Extra row height | 8 | 0 keeps File Explorer's spacing |
| Selection | rounded, radius 6, accent color | Also the drag-selection rectangle |
| Open the custom context menu with a middle-click | off | Replaces File Explorer's middle-click (open a folder in a new tab) |
| Custom context menu (Alt+right-click) | on | Items: Open in Terminal, shells, Notepad, copy path/name, new folder/text document, view toggles, refresh, properties |
| Default folder | File Explorer's setting | What new windows and tabs open to: Home (the mod's Home page), This PC or a specific folder (path with Browse; environment variables allowed) |
| Use a single File Explorer window | off | When on, a folder opened from outside File Explorer (desktop, taskbar, Win+E, other apps) opens as a new tab of the open window instead of another window |
| Double-click empty space to go up | on | A double-click on an empty part of the file list opens the parent folder |
| Modern drive usage bars | on | On the Appearance page. Thin rounded bars in the accent color in This PC (red when a drive is nearly full) |
| Home-style drag image | on | On the Appearance page. Files and folders dragged from the file list follow the pointer as a rounded tile with their icon and name, like on the Home page, instead of File Explorer's white box |

## How it works

- The File Explorer window's frame is extended into the client area
  (`DwmExtendFrameIntoClientArea`) and the system backdrop is set to Mica.
  With a translucent panel (dark mode), the whole window is glass. The file
  list stays a normal window: its GDI-drawn background has no alpha, which DWM
  adds to the backdrop, so it shows as a slightly lighter Mica. The sidebar
  window adds the same (sampled) color under the header and the item count, so
  the panel is one shape.
  At 100% opacity only the area around the panel is glass.
- A child window drawn with Direct2D covers the sidebar and the panel's
  bottom edge. The tab windows (`ShellTabWindowClass`) are shifted so that the
  native navigation pane and status bar end up under it.
- The address bar (`NavigationBarControl`) and the command bar get a left and
  right margin and the panel's background in File Explorer's XAML; the tab
  list is moved right to make room for the sidebar button, and the island's
  root gets the backdrop tint. The XAML
  root is found through the same `FileExplorerExtensions.dll` symbols as
  [Explorer Command Bar](../explorer-command-bar/), not XAML Diagnostics, so it
  coexists with Windows 11 File Explorer Styler.
- Rounded selections replace the `ListView` list-item theme parts drawn by
  DirectUI, and the drag-selection rectangle is drawn instead of DirectUI's
  `UIMarqueeSelector`.
- Rows get extra padding just before `ItemRowLayout` measures them
  (`ExplorerFrame.dll` symbols).

## Compatibility

- **Windows 11 File Explorer Styler**: a translucent background effect on the
  *entire window* (its default region) or themes that restyle the address bar
  conflict with this mod. Turn the effect off, or limit it to the File
  Explorer frame.
- If the XAML header can't be found, the sidebar starts below the command bar
  and the rest keeps working.
