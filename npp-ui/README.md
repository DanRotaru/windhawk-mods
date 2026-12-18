# Notepad++ UI

A [Windhawk](https://windhawk.net/) mod that gives Notepad++ a Windows 11
look: Mica behind the whole window, code area included, and redesigned tabs.

![Notepad++ UI](screenshots/main.png)

## Features

| Setting | What it does |
| --- | --- |
| **Window material** | Mica (default), Mica Alt, Acrylic (the most transparent) or none, behind the whole window. |
| **Material theme** | Dark or light, or the same as Notepad++ (default). |
| **Darker / lighter** | Puts a black or white tint on the material, from -100 to 100. |
| **Keep the material when the window is inactive** | Windows normally switches to a solid color (on by default). |
| **Docked panels** | Transparent (default) or solid Folder as Workspace, Document List, Function List and so on. |
| **Window border** | Windows default, accent color or none. |
| **Hide the title bar text / icon** | Off by default. The title keeps its place when only the icon is hidden. |
| **Document List panel** | Modern (default): taller rows without the header, a dot on unsaved files, an accent line on the current one and a line on the side of the editor. Or Notepad++'s own. |
| **Code background** | Transparent (default), or a tint: the color of the Notepad++ theme, black, white, blue, purple, green, amber, a custom color, or a gradient of two colors. |
| **Background opacity** | How strong the tint is. |
| **Line number margin** | Same as the code (default), transparent, slightly darker or slightly lighter. |
| **Current line** | A subtle highlight (default), the color of the Notepad++ theme, or none. |
| **Extra line spacing** | Adds up to 30 px to every line. |
| **Font size** | One size in points for all the text in the code. 0 (default) keeps the sizes of the Notepad++ theme. Zooming still works. |
| **Scrollbars** | Thin scrollbars over the code (default), the standard ones, or hidden. |
| **Tab style** | Pills (default), pills with an accent line, browser tabs, underline, plain text, or Notepad++'s own. |
| **Tab height, corner radius, accent color** | The height is 32 px by default. The accent color is the one of Windows unless you set one. |
| **Tab font size** | In points. 0 (default) keeps the font size of Notepad++. |
| **Scroll buttons** | The buttons that scroll the tabs when they don't fit: grouped in one rounded box (default), two rounded buttons, two round buttons, only the arrows, or Notepad++'s own. They line up with the tabs. |
| **Space above the tabs** | Smaller (default): the tabs start just below the window buttons. Or Windows default. Only when the tabs are at the top, without the menu bar and the toolbar. |
| **File state icon** | A dot on files with unsaved changes (default), Notepad++'s icons, or none. |
| **Dot color** | The unsaved-file dot in the tabs and the Document List: white or gray like the tab text (default), blue (the accent color), or a custom hex color. |
| **Close button** | On the active tab and the tab under the pointer (default), or on every tab. |
| **Lines between inactive tabs** | On by default. |

Settings apply right away, without restarting Notepad++. Closing, pinning,
dragging and coloring tabs work as before.

## Notes

- The window material needs Windows 11 22H2 or newer, with "Transparency
  effects" turned on in Windows.
- The colors of the text come from your Notepad++ theme. Use a dark theme with
  Notepad++'s dark mode, and a light one without it.
- Windows draws the title bar, so "Darker / lighter" starts below it.
- While the mod is on, the code area uses "DirectWrite (default)", whatever is
  selected in Preferences > MISC.
- Vertical tabs keep Notepad++'s design. Dialogs and floating panels aren't
  changed.
- Tested with Notepad++ 8.9.9 (64-bit) on Windows 11.

## How it works

Making a window transparent as a whole would fade the text too. Instead, the
mod gives Scintilla (the code editor component) a Direct2D render target with
an alpha channel, and replaces only the fills that use the background colors of
the theme while it paints. Text, selections and markers are drawn as usual.

The tabs are drawn by the mod. To know where the buttons are and what state
they're in, it first lets Notepad++ draw the tabs to a bitmap that is never
shown, and looks at which images it draws where.

The toolbar, status bar, menu bar and panels are painted by Notepad++. The mod
then makes the pixels in the background color transparent, and the rest opaque.
