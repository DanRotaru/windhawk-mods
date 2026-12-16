# Explorer New Look

Give the **Windows 11 File Explorer** a modern two-part layout: a **Mica sidebar** with your Home page, favorites, drives and a shelf, and a **rounded content panel** with the address bar, the command bar and a roomier file list.

![Explorer New Look](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/main.webp)

Designed for Windows 11 24H2 / 25H2 / 26H2 with the WinAppSDK (WinUI 3) File Explorer.

---

## Features

- **Mica sidebar** - replaces the navigation pane with Home, your Quick access **favorites** as a grid of tiles, your **drives**, a **shelf** and a Settings button. Collapse it to an icon rail with the button left of the tabs or **Ctrl+B**, or hide every section to keep only the panel.
- **Your own Home page** - pin folders, files, apps, commands and websites, grouped by type, with custom names, icons, arguments and *Run as administrator*.
- **Rounded content panel** - holds the address bar, the command bar and the file list, with the backdrop showing through it and around it. The address bar, the search box and the command bar can each be hidden, and the address bar can show the full path as text instead of the breadcrumb.
- **Themes** - 20 accent and tint themes (Windows, Arke orange, Blue, Ocean, Midnight, Mocha, AMOLED, Onyx, Slate, …) on top of Mica, Mica Alt or Acrylic.
- **Dark or light mode** - File Explorer in dark mode (the default), light mode, or following Windows, whatever the Windows app mode is.
- **Shelf** - drop files on it from any window and drag them out again into another folder later.
- **Custom context menu** - **Alt+right-click** in the file list for your own menu of programs, folders, URLs and built-in actions, with placeholders for the selection and the current folder.
- **Git branch** - the branch of the current folder at the bottom left of the panel. Click it to search, switch, create or fetch branches.
- **Item count bar** - `14 items   5 selected · 5.6 KB` at the bottom of the panel, with Details and Large icons view buttons. The size includes the selected folders (counted in the background).
- **Roomier rows & rounded selections** - extra row padding in the Details, List and Content views, and rounded hover, selection and drag-selection rectangles in the accent color.
- **Home-style drag image** - dragged files follow the pointer as a rounded tile with their icon and name instead of File Explorer's white box.
- **Modern drive usage bars** - thin rounded bars in This PC, in the accent color or a color of your choice, red when a drive is nearly full.
- **Double-click empty space to go up** - opens the parent folder (on the Home page: back to the folder Home was opened from).
- **Touchpad swipe navigation** - swipe sideways with two fingers on a precision touchpad: fingers moving right go back, moving left go forward.
- **Folder sizes in the file list** - optionally, the Size column shows the size of folders too, counted in the background (local drives only, off by default).
- **Tabs alignment** - the tabs start at the left of the window or line up with the content panel.
- **Default folder & single window** - open new windows on Home, This PC or a folder of your choice, and optionally open folders as tabs of the existing window.
- **Split view (beta)** - two panes side by side in one window.
- **Settings window** - a Windows 11 (WinUI 3) style settings window, opened from the sidebar, with import / export of your settings.

---

## Home page

**Home** in the sidebar opens the mod's own Home page in the panel. Use **Add** or right-click empty space to add folders, files, apps, commands or websites, or drop folders and files on the page or on the Home button in the sidebar. A new install starts with a few examples (C:\\Program Files, Notepad, a Command Prompt in C:\\ and two websites), which can be removed.

![Home page](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/home.gif)

- Items are grouped into Folders, Apps, Files, Commands and Websites, or shown all together (choose with the dropdown next to **Add**).
- Double-click an item to open or start it. Select items with a click, Ctrl+click or by dragging a rectangle over them, and drag items to reorder them.
- Right-click an item for *Run as administrator*, *Remove* and *Properties*: target, arguments, start folder, a custom label, a custom icon, *Run as administrator* and how the window starts (normal, minimized, maximized or hidden).
- A custom icon can be an image, app or `.ico` file, `favicon:https://example.com` for a website's icon (on any item), or `glyph:E734` from Segoe Fluent Icons. Favicons are downloaded from the website itself and cached in `%LOCALAPPDATA%\ExplorerNewLook\Favicons`.

---

## Sidebar

- **Favorites** are the folders pinned to Quick access. Click one to open it in the current tab, middle-click to open it in a new window, and right-click for its shell context menu (including *Unpin from Quick access*). Drop files and folders on a favorite to move them into it (like in File Explorer's navigation pane: moved on the same drive and copied to another one, Shift or Ctrl to choose, right drag for a menu). Drop folders between the favorites (or on the edge of a tile) to pin them, and drag a favorite to move it; the order is kept by the mod (newly pinned folders go last). Show them as a grid or a list, with or without names.
- **This PC** lists your drives (collapsible), and optionally your user name above them, which opens your profile folder.
- **Shelf** - see below.
- **Settings** opens the mod's settings window.
- Separators can be shown after Home, the favorites, This PC and the shelf (Sidebar page of the settings).
- Right-click empty space in the sidebar, or Home, to show or hide Home, the favorites, This PC, the shelf and the Settings button. With all sections turned off, the sidebar is only as wide as the rail, and collapsing it hides it completely.
- The current folder is highlighted, and the mouse wheel scrolls the sidebar when it doesn't fit.

![Sidebar customization](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/sidebar-customization.gif)

---

## Themes

Pick a theme from the gallery of tiles at the top of the **Appearance** page. A theme sets the accent color (selection, highlights) and the tint of the sidebar, the top bar and the file list: Windows (system accent, neutral backdrop), Arke orange, Blue, Indigo, Purple, Pink, Red, Amber, Green, Teal, Graphite, Ocean, Sunset, Midnight, Mocha and Darken. The solid AMOLED (pure black in dark mode), File Explorer, Onyx and Slate themes cover the backdrop instead of tinting it.

**Color mode** sets File Explorer (and the mod) to dark mode (the default) or light mode whatever the Windows *app mode* is, or makes it follow Windows. It applies to the whole explorer.exe process, so the desktop's menus follow it too. Windows already open may need to be reopened to fully switch.

The window backdrop can be Mica, Mica Alt, Acrylic or File Explorer's own, and the backdrop darkness, panel style (dark or light), panel darkness, spacing, corner radius and color are all adjustable.

![Themes](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/themes.gif)

---

## Shelf

The shelf is a temporary holding area: drop files on it from any window, then drag them out again into another folder. Select several items with Ctrl+click or Shift+click to drag them out together. Dragging files out moves them by default, or copies them (Sidebar settings, Shelf: "Dragging files out of the shelf"). Files dragged out are removed from the shelf ("Clear moved files from the shelf", on by default); the others stay. Double-click a shelf item to open it, right-click for more options. The shelf is shared by all File Explorer windows and is cleared when File Explorer restarts.

![Shelf](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/shelf.gif)

---

## Custom context menu

Hold **Alt** and right-click (or middle-click, when turned on) in the file list to show your own menu instead of File Explorer's. The click selects items the same way a normal right-click does, and the menu works on the selection (or on the current folder when nothing is selected).

Hold **Ctrl+Alt** and right-click to show File Explorer's own context menu, even when a menu-replacing extension such as Nilesoft Shell is installed (can be turned off at the end of the **Custom Context Menu** page).

![Custom context menu](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/custom-context-menu.gif)

Edit the items on the **Custom Context Menu** page of the settings window: select an item in the list to edit it below, drag items to reorder them, use the buttons above the list to add, move, duplicate or delete items, or restore the defaults, and **Save**. The same list is also in Windhawk's settings for the mod (**Custom context menu items**). Each item has an action:

* **Run a program** with arguments, started in the current folder, optionally as administrator.
* **Open** a folder (in the current tab), a file or a URL.
* **Copy path**, **Copy name**, **New folder**, **New text document**, **Show hidden items**, **Show file name extensions**, **Refresh**, **Properties**, and **Separator**.

Items can be shown always or only for a selection, no selection, only files or
only folders, and grouped into submenus by giving them the same submenu name.

### Placeholders

The program, path and arguments can use:

* `%folder%` - the current folder.
* `%selected%` - all selected items, each in quotes.
* `%first%` - the first selected item.
* `%name%` - its name.
* `%path%` - the first selected item, or the current folder when nothing is selected.
* `%count%` - the number of selected items.
* Environment variables such as `%USERPROFILE%`.

---

## Git branch

When Git is installed and the current folder is in a Git repository (local drives only), the Git icon and the branch are shown at the bottom left of the panel. Click it for a popover listing the local and remote branches: search, switch to a branch, create a new one or fetch.

![Git branches](https://raw.githubusercontent.com/DanRotaru/windhawk-mods/master/explorer-new-look/screenshots/git-branches.gif)

---

## Split view (beta)

Off by default: turn on **Show the split view button (beta)**. The button in the bottom right corner of the panel, after the view buttons, shows the current folder in two panes side by side. The right pane is a new tab opened to the same folder (both tabs show in the tab row), with an address row of its own (back, forward, up, refresh and the path); the left pane keeps File Explorer's address bar and command bar. Keyboard shortcuts and the mouse's back and forward buttons work in either pane. Drag the gap between the panes to resize them, or double-click it to make them the same width again. Click the button again to close the right pane. This feature is still being tested and may not work well in every case.

---

## Settings window

**Settings** in the sidebar opens a Windows 11 (WinUI 3) style settings window with the settings grouped into pages: **General**, **Appearance**, **Sidebar**, **File list** and **Custom Context Menu**. Its left pane also has **Import** and **Export** (YAML or JSON files) and **Donate**.

The window edits the same settings as Windhawk, so both always show the same configuration. Windhawk stores mod settings in a protected registry key, so **Save** shows an administrator (UAC) prompt, and File Explorer applies the new settings right after. The portable version of Windhawk isn't supported by the window.

---

## How it works

- The File Explorer window's frame is extended into the client area (`DwmExtendFrameIntoClientArea`) and the system backdrop is set to Mica. With a translucent panel, the file list is drawn as a translucent layer over the backdrop; at 100% opacity only the area around the panel is glass.
- A child window drawn with Direct2D covers the sidebar and the panel's bottom edge. The tab windows (`ShellTabWindowClass`) are shifted so that the native navigation pane and status bar end up under it.
- The address bar and the command bar get a margin and the panel's background in File Explorer's XAML. The XAML root is found through the same `FileExplorerExtensions.dll` symbols as [Explorer Command Bar](https://windhawk.net/mods/explorer-command-bar), not XAML Diagnostics, so it coexists with Windows 11 File Explorer Styler.
- Rounded selections replace the `ListView` list-item theme parts drawn by DirectUI, and the drag-selection rectangle is drawn instead of DirectUI's `UIMarqueeSelector`.
- Rows get extra padding just before `ItemRowLayout` measures them (`ExplorerFrame.dll` symbols).

---

## Notes

- If the address bar and command bar can't be found (for example on a different File Explorer version), the sidebar starts below them instead and the rest of the mod keeps working.
- Extra row padding applies to rows laid out after the mod is enabled. Rows that were already shown return to their normal height when you navigate away after disabling the mod.
- **Windows 11 File Explorer Styler**: themes or a translucent background effect on the *entire window* change the same parts of the window. Turn the Styler's translucent background effect off (or limit it to the File Explorer frame) while using this mod.

---

### Author

* **Created and maintained by DanRotaru ([GitHub](https://github.com/DanRotaru)).**
