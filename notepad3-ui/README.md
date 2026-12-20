# Notepad3 UI

A [Windhawk](https://windhawk.net/) mod that gives Notepad3 a Windows 11
look: Mica behind the whole window, code area included, thin scrollbars and no
dated border around the code.

![Notepad3 UI](screenshots/main.png)

## Features

| Setting | What it does |
| --- | --- |
| **Window material** | Mica (default), Mica Alt, Acrylic (the most transparent) or none, behind the whole window. |
| **Material theme** | Dark or light, or the same as Notepad3's dark mode (default). |
| **Darker / lighter** | Puts a black or white tint on the material, from -100 to 100. |
| **Keep the material when the window is inactive** | Windows normally switches to a solid color (on by default). |
| **Toolbar, status bar and menu bar** | Transparent (default) or solid. |
| **Border around the code** | None (default) or Notepad3's own frame. |
| **Window border** | Windows default, accent color or none, with an optional custom accent color. |
| **Hide the title bar text / icon** | Off by default. The title keeps its place when only the icon is hidden. |
| **Code background** | Transparent (default), or a tint: the color of the Notepad3 scheme, black, white, blue, purple, green, amber, a custom color, or a gradient of two colors. |
| **Background opacity** | How strong the tint is. |
| **Line number margin** | Same as the code (default), transparent, slightly darker or slightly lighter. |
| **Current line** | A subtle highlight (default), the color of the Notepad3 scheme, or none. |
| **Show the change history bar** | Off by default: hides the bar Notepad3 draws next to the line numbers for changed lines. |
| **Extra line spacing** | Adds up to 30 px to every line. |
| **Font size** | One size in points for all the text in the code. 0 (default) keeps the sizes of the scheme. Zooming still works. |
| **Scrollbars** | Thin scrollbars over the code (default), the standard ones, or hidden. |

Settings apply right away, without restarting Notepad3.

## Notes

- The window material needs Windows 11 22H2 or newer, with "Transparency
  effects" turned on in Windows.
- The colors of the text come from your Notepad3 scheme. Use a dark scheme
  with Notepad3's dark mode, and a light one without it.
- Windows draws the title bar, so "Darker / lighter" starts below it.
- While the mod is on, the code area uses DirectWrite rendering.
- Dialogs (Find, Replace, Customize Schemes and so on) aren't changed.
- Tested to build against Notepad3 7.26 (64-bit, Scintilla 5.6.2) on
  Windows 11.

## How it works

Making a window transparent as a whole would fade the text too. Instead, the
mod gives Scintilla (the code editor component) a Direct2D render target with
an alpha channel, and replaces only the fills that use the background colors of
the scheme while it paints. Text, selections and markers are drawn as usual.
Notepad3 draws the current line over the text, translucent; the mod swaps that
fill for its own highlight.

The border around the code is a list view that Notepad3 places behind the
editor; the mod paints it like the window background. The toolbar, status bar
and menu bar are painted by Notepad3, and the mod then makes the pixels in the
background color transparent and the rest opaque. In dark mode those are the
`DarkModeBkgColor` and `DarkModeBtnFaceColor` colors of `Notepad3.ini`.

## See also

This mod follows [Notepad++ UI](../npp-ui/), which gives the same Windows 11
look to Notepad++, with redesigned tabs and a modern Document List.
