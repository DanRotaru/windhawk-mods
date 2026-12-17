# Storage Explorer

A storage analyzer and a file search for **File Explorer**, in one Windows 11
(WinUI 3) style window:

1. **Storage** (**Ctrl+Shift+P**) - see what takes up the space on your
   drives, and delete what you don't need.
2. **Search** (**Ctrl+Shift+F**) - find files and folders in a folder,
   on a drive or on the whole PC, with results while you type.

Press a shortcut in File Explorer to open the window. Both tabs share a folder
tree with the size of each folder.

Designed for Windows 11 24H2 / 25H2 / 26H2 with the WinAppSDK (WinUI 3) File
Explorer.

## Storage

See which folders and files are the largest, go into them, and free up space. Open
it with **Ctrl+Shift+P**, or with the **Storage** tab.

![Storage](screenshots/storage.gif)

- **Drives open right away** - click a drive to see what's on it, without waiting
  for a scan, and open its folders in the same way. Click **Analyze sizes** to
  count the sizes of the folders in the one you're in.
- **Folders are analyzed first** when you open them from the sidebar or the Home
  page: the folder open in File Explorer, your user folder, Downloads, or any
  other folder. **All drives** analyzes the whole PC.
- **Details table** - name, share of the folder, size on disk, size, number of
  items, type and modified date.
- **Browse the results** - double-click a folder to open it, and use the Back,
  Forward and Up buttons or the address bar to move around, like in File
  Explorer. Click the empty part of the address bar to type or paste a path.
- **Largest files** - the 1,000 largest files in the current folder and all of
  its subfolders, in one list.
- **Filter** by name or extension.
- **Selection rectangle** - drag over the list to select items. Hold Ctrl to
  toggle them, or Shift to add them to the selection.
- **Delete** files and folders, to the Recycle Bin or permanently. The sizes are
  updated without a new scan.

## Search

Find any file or folder by its name, type or extension. Open it with
**Ctrl+Shift+F**, or with the **Search** tab.

![Search](screenshots/search.gif)

- **Location** - type or paste a path, like `C:\Users` or `%TEMP%`, or choose
  from the list: the folder open in File Explorer, a drive, all drives (This PC),
  your user folder, Downloads, the last folders, or any other folder.
- **Navigation** - Home shows the drives and folders to choose from. Back,
  Forward and Up open other locations, and Refresh reads the location again.
- **Without a search** - you see what's in the folder. Double-click a subfolder to
  open it in the list.
- **Name** - all of the words must be in the name, in any order. `*` and `?` are
  wildcards for the whole name, like `*.pdf` or `report*`.
- **Type** - files, folders, documents, pictures, audio, video, archives, code
  or applications. Fills in the extensions of the type, which you can change.
- **Extensions** - one or more, like `pdf, docx`.
- **Regex** - off by default. Searches the name with a regular
  expression, ignoring case, like `^IMG_\d+\.jpe?g$`.
- **Results** - name, folder, size, type and modified date. Click a column header
  to sort by it. Right-click to open, show in File Explorer, copy the path,
  analyze the storage of a folder, or see the properties.
- **Selection rectangle** - drag over the list to select items, like in Storage.

The location is read once when you choose it, without an index which has to be
kept up to date. You see the progress meanwhile, and can cancel it. After that,
searches in it and in its subfolders only take a moment. Press F5 to see files
which were added or changed since.

## Sidebar

- **Folder tree** - your drives and their folders, with the space they use. Click
  the arrow to expand a folder without opening it.
- **Click a folder** to open it in the tab that's shown: to see what's in it in
  Storage, or to search in it in Search.
- **Right-click a folder** to analyze its storage, search in it, open it in File
  Explorer, copy its path, see its properties or delete it.
- The sizes of folders show up once you analyze them. To count them in the
  background whenever you expand a folder, turn on **Calculate sizes in the
  sidebar** in the settings.
- The drive stays at the top while you scroll through its folders.
- Both tabs share the tree: it stays as it is when you switch to a tab without an
  open folder.

## Table and grid

The lists of both tabs are shown as a table with details, or as a grid with large
icons. Switch with the two buttons above the list; the choice is remembered.

## App settings

The **Settings** button at the bottom of the sidebar opens them, and the back
button next to the title closes them:

- **App theme** - Auto (like Windows), Light or Dark.
- **Density** - Normal, or Compact with smaller rows, like the compact view of
  File Explorer.
- **Open with** - the tab of the shortcut you pressed, or the last used tab.
- **Hidden files and folders** - show or hide them in the lists and in the tree.
- **Maximum search results** - 20,000 by default, up to 200,000.
- **Folders to skip** - the contents of folders with these names aren't searched,
  like `node_modules, .git`.
- **Analyze drives when they open** - off by default.
- **Calculate sizes in the sidebar** - count the sizes of folders when you expand
  a drive or a folder in the sidebar. Off by default.
- **Confirm before deleting** - on by default. Deleting permanently, or in the
  Windows folder, always asks.

## Keys

| Key | Search | Storage |
| --- | --- | --- |
| Ctrl+Shift+F, Ctrl+Shift+P | Open it from File Explorer | Open it from File Explorer |
| Enter, double-click | Open the file or folder. Without a search, open the folder in the list | Open the folder, or show the file in File Explorer |
| Ctrl+Enter | Show in File Explorer | |
| Ctrl+C | Copy the paths | |
| Ctrl+F | Go to the search box | Filter |
| Ctrl+L, Alt+D | Go to the location box | Enter a path in the address bar |
| Enter, Alt+Down in the location box | Open the path, show the list | |
| F5 | Read the location again | Read or scan the current folder again |
| Alt+Left, mouse back button | Go back | Go back |
| Alt+Right, mouse forward button | Go forward | Go forward |
| Backspace, Alt+Up in the list | Search in the parent folder | Go to the parent folder |
| Delete, Shift+Delete | | Delete, delete permanently |

In the folder tree, the Right and Left arrow keys expand and collapse folders,
Enter opens the folder and Delete deletes it.

The shortcuts which open the window can be changed in the mod's settings in
Windhawk.

## Settings

| Setting | Default | Description |
| --- | --- | --- |
| **Search shortcut** | `Ctrl+Shift+F` | Opens the Search tab while a File Explorer window is active. Ctrl, Alt, Shift or Win with a letter, a digit or F1-F24. |
| **Storage shortcut** | `Ctrl+Shift+P` | Opens the Storage tab, in the same way. |

## Notes

- At most 20,000 results are shown, unless you change that in the settings. All
  of them are counted.
- **Size on disk** is the space a file really uses, so online-only OneDrive
  files count as 0.
- Files moved to the Recycle Bin use space until the Recycle Bin is emptied.
- File Explorer doesn't run as administrator, so some system folders can't be
  read. The status bar shows how many.
- Files with several hard links (mostly in `C:\Windows\WinSxS`) are counted once
  for each link, like in File Explorer's Properties window.
- Links to other folders (junctions and symbolic links) aren't followed, and
  aren't in the folder tree.
- On network drives, the folder tree only shows the sizes of folders which you
  analyzed, as counting them can take very long.
- Folders which were scanned before open with the sizes from then. Press F5 to
  scan them again.
- The list of files is kept in memory while the window is open (about 150 MB for
  1 million files and folders).
- The window runs in the File Explorer window it was opened from, and closes
  together with it.
- Drives, the Windows folder, Program Files and your user folder itself can't be
  deleted from the window.

---

### Author

* **Created and maintained by DanRotaru ([GitHub](https://github.com/DanRotaru)).**
