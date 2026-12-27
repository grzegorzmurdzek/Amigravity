<p align="center">
  <img src="docs/assets/icon.png" width="112" height="112" alt="Amigravity icon">
</p>

<h1 align="center">Amigravity</h1>

<p align="center">
  Modern Dock, live window overview (<strong>Ops</strong>), nested SubDocks, folder listing popups,<br>
  native MUI preferences, visual presets, 3D glass skins &amp; plugins for <strong>AmigaOS 3.x</strong>.
</p>

<p align="center">
  <a href="https://amigravity.github.io/"><strong>Website &amp; Live Demo Video (EN / PL)</strong></a> &middot;
  <a href="https://github.com/grzegorzmurdzek/Amigravity/releases/download/v1.4.3/Amigravity-1.4.3.lha"><strong>Download v1.4.3 (.lha)</strong></a> &middot;
  <a href="Amigravity.guide">AmigaGuide Manual</a> &middot;
  <a href="Amigravity.readme">Aminet .readme</a> &middot;
  <a href="LICENSE">MIT License</a>
</p>

<p align="center">
  <img src="docs/screenshots/workbench-dock.jpg" alt="Amigravity running on AmigaOS 3.2 RTG" width="900">
</p>

## Highlights

- **Shows what is really running** — Dots under Dock icons mark running programs, with a separate color for the active one (shape and colors are settable).
- **Manages windows from the Dock** — Click an icon to bring the program to the front, pick a single window from the hover preview, send windows to the back, and group or split the windows of each program.
- **Smooth animated Dock** — Icon Dock or Taskbar style on Bottom, Left or Right edge with RTG animations: launch clock, pulsing frame, auto-hide edge reveal and optional collapse arrow.
- **Drag & drop** — Drop icons where the insertion bar shows, or drop a file on a program in the Dock to open it there (set per item).
- **Ops window overview** (`Left Amiga + Tab`) — Mode 1 live thumbnails with instant search filter, Mode 2 interactive screen map / minimap, and one-key tiling (`F5` Left 1/2, `F6` Right 1/2, `F7` Maximize, `F8` Center).
- **SubDocks & Folder Lists** — Group Workbench icons in frosted nested SubDocks or turn any pinned drawer into a quick popup menu with mini AmigaOS icons (`FOLDERLIST:`).
- **Separators & Extra Docks** — Draggable separators (10 styles incl. grip, AmiDock, ToolManager & custom PNG) and up to 4 additional floating Docks.
- **Native MUI 3.8+ Preferences** — a list of sections (`Dock`, `Style`, `Icons`, `Labels`, `Plugins`, `Windows`, `Ops`, `Top bar`, `System`) with live preview, a **Test** button that tries settings without saving, `ENV:` / `ENVARC:` support and standard Commodity (`Exchange`) integration.
- **Presets & 3D glass skins** — `Default`, `Clear Glass`, `Glass`, `Glass Table`, `Graphite`, `Midnight`, `Silver`, `Slate Blue`, and `Compact Bar`.
- **Extensible C Plugin SDK** — Screenbar plugins (`*.mcbar`: clock, free RAM) and live Dock icon plugins (`*.mcdock`: Ops, analog clock, digital clock, calendar, processor and memory, free disk space, screenshots, timer, trash, clipboard, note, a live magnifier and a restart panel). See `sdk/` and `plugins/`.
- **10 languages (`locale.library`)** — English built-in default + compiled catalogs for `polski` (ISO-8859-2 + AmigaPL), `deutsch`, `italiano`, `español`, `português`, `français`, `svenska`, `nederlands`, and `czech`.

## Changes in 1.4.3 (28 December 2026)

- **Labels**: new option **Hide when overlapping a window** (Preferences -> **Labels**, key `DOCK_LABELS_HIDE_OVERLAP`). While the Dock overlaps another window on Workbench, icon labels are hidden and the Dock shrinks. Backdrop windows and Amigravity's own windows do not trigger it.

## Changes in 1.4.2 (26 December 2026)

- **Timer** speaks the countdown: at 10 minutes, 2:30, 2, 1, 30 seconds, from 10 to 1 and at the end. Voices: Erinome (Polish, English), Charon (Polish), or just the bell. The voices are synthetic, made with Google Gemini.
- Times in seconds too: "Another time..." has 15 s, 30 s and two sliders. The menu offers 1, 2, 3, 5, 10 and 15 minutes.
- The end of a countdown is no longer lost when a window of the plugin is open.
- Each voice is one file, `Plugins/Timer_<name>.voice`, so an update made from the program brings the voices too.

## Changes in 1.4.1 (25 December 2026)

- The Dock, the top bar and Ops keep to the Workbench screen and public screens. Over a game or another private screen they stay away. To have them there too: Preferences, **Dock**, "Screens: All screens" (tooltype `SCREENS=ALL`).
- The top bar is shown on public screens as well.
- Ops in the main Dock has one switch: Preferences, **Ops**, or the Dock's menu. An Ops plugin already there becomes that icon, in the same place.
- Preferences: fields for your own pictures and the colour buttons are now labelled.

## Changes in 1.4 (24 December 2026)

- Seven new Dock plugins: **Monitor** (processor and memory), **Disks** (free space), **Screenshot** (IFF or PNG), **Timer** (also a stopwatch), **Trash**, **Clipboard** and **Note**.
- Trash uses the Trashcan of Workbench. An icon of the Dock dragged to it leaves the Dock, the file itself stays.
- Preferences have a section **Plugins**: tick what is to be in the Dock. Plugins that are in no Dock are not kept in memory.
- The digital clock can show just the time and date, without a background, in any font of the system (Font... in its menu).
- Three new separators: grip, faint line, and a grip followed by lines.
- Each icon can have its own setting for the label under it.
- Dock plugins and the Ops icon now show their pictures on AGA screens too.
- The calendar speaks English unless the system is Polish.
- A Dock started before the wallpaper is loaded refreshes its background by itself.
- The item settings of a plugin show only what works for it.
- Help bubbles and clearer names in the item settings.
- Plugin API 3 (`sdk/mcdock.h`): dropped icons, opening files and drawers. Older plugins work as before.

## Changes in 1.3.6

- The program can look for a newer version: a button in "About" and in the Preferences, section "System". On request it also looks by itself, 15 seconds after the start (off by default).
- A new version is fetched from Aminet and installed at the press of a button. Only archives signed by the author are accepted. Settings, icons and presets stay, the previous program is kept as `Amigravity.old`.
- Quitting while the "About" window is open is safer with MUI 5.

## Changes in 1.3.5

- MUI 3.8: a plain click anywhere on a cycle button in the Preferences opens a list that stays open, another click chooses. MUI 4 and 5 work as before.
- Graphics cards with slow reading: the pictures of windows are made by the card itself where that is clearly faster; the program finds out on its own. With slow reading simulated on an emulated 68060 a picture takes 20 ms instead of 610 ms.

## Changes in 1.3.4

- Only the icons that changed are drawn again: 13-14 times faster on the 68040 and 68060 with a graphics card, about 6 times on the 68030 with AGA (Dock at the bottom, 15 icons, emulated Amigas).
- Transparent icons are blended about 40% faster.
- While nobody uses the Amiga the program wakes up 3-4 times a second instead of 25-29, and takes no pictures of windows.

## Changes in 1.3.3

- New section **System** in Preferences: processor, memory, versions of the system and of the libraries, and the drawing times measured. **Copy** puts it on the clipboard, for a report about a problem.
- Without labels in the Dock the SubDocks show none either.
- "No animation" now also stops the steps when the Dock grows or shrinks.

## Changes in 1.3.2

- Much faster on the 68060: earlier versions used multiplications that this processor lacks and has to emulate. Menus open about three times faster there (measured on an emulated 68060). The 68040 gains a little too.
- Window pictures in Ops are drawn several times faster on AGA.
- On a slow Amiga the Dock leaves out the steps of its animations by itself. **Fast drawing** in Preferences does it always.
- New: **About Amigravity...** in the menus, with version, author and page.

## Changes in 1.3.1

- **Reboot**: the panel is now an ordinary MUI window, as the preferences are, and no longer flickers under the mouse. Without MUI the system's own requester appears.
- The Dock no longer adds an icon for a window of its own plugin. Plugin authors: see `MCDOCK_PROCESS_NAME` in `sdk/mcdock.h`.

## Changes in 1.3

- New Dock plugin **Loupe**: a live magnifier in the icon. A click slides a cover over it; right-click for 2x, 4x or 8x.
- New Dock plugin **Reboot**: a panel to restart the Dock or the Amiga, with or without `RAD:`, or to quit UAE. Nothing happens at once: a countdown lets you cancel.
- Plugin API 2 (`sdk/mcdock.h`): moving pictures and own entries in the icon's menu. Older plugins work as before.

## Changes in 1.2.4

- Fixed: under Directory Opus or AmigaOS 3.0/3.1 the Dock itself could crash (error `80000008`) after you quit a program started from it, for example PrinterGfx. 1.2.1, 1.2.2 and 1.2.3 have this bug, so please update.

## Changes in 1.2.3

- Fixed: under Directory Opus or AmigaOS 3.0/3.1 some programs started from a project icon crashed when they quit (error `8700000E`). This bug came with 1.2.1, so please update from 1.2.1 and 1.2.2.
- Programs get the tool types, stack size and `TOOLPRI` of their icon there too, also when files are dropped on them.

## Changes in 1.2.2

- New icons, drawn for Amigravity, for the drawers, presets and example screenshots. The program itself works as in 1.2.1.

## Changes in 1.2.1

- WHDLoad games and other project icons start from the Dock with their tool types also when Directory Opus replaces Workbench.
- With Directory Opus 5 Magellan in place of Workbench, drawers and disks in the Dock open in a lister.

## Changes in 1.2

- Programs with a space in their path (e.g. `AmigaOS 3.2:Tools/...`), `SYS:System/Shell` and other project icons now start from the Dock under Directory Opus too.
- **Add program...** opens the item settings right after the file is picked.
- An insertion bar shows where a dropped icon will land, and a message appears when icons do not fit.
- The Dock closes and reopens by itself when Workbench is reset after a display preferences change.
- Long menus use several columns on small screens.
- The top bar has separate checkmarks for Ops, thumbnails, map, clock and free memory.
- Preferences have a list of sections on the left instead of tabs, with related settings together.
- New top bar icons suit any palette and the system gadgets; each can be replaced with your own picture (PNG with transparency, `.info`).
- Installer in ten languages, chosen by the system.
- SubDocks have one settings window for the name, icon, contents and background, and a menu for each icon inside.
- Preferences open also with four extra Docks on screen.
- New **Test** button in Preferences: tries the settings, hotkey included, without saving them.
- Menus and the top bar open reliably while Preferences are open.
- Programs whose process has another name than their file (e.g. HippoPlayer) get their dot at the pinned icon too.
- New preset: `Clear Glass`, a light see-through Dock without a frame.

## Requirements

- AmigaOS 3.x (tested on AmigaOS 3.2), Motorola 68020+
- MUI 3.8+ (`muimaster.library` v11+) for Preferences
- RTG screen (>8-bit truecolor) recommended for transparency, animations and 3D skins (works cleanly on AGA in gray mode, plugins included)

## Installation

1. Download **`Amigravity-1.4.3.lha`** from [Releases](https://github.com/grzegorzmurdzek/Amigravity/releases).
2. Unpack on your Amiga (`lha x Amigravity-1.4.3.lha`) and double-click **`Install-Amigravity`**.
3. Choose your target drawer, catalogs, presets, clean system defaults, and **select which plugins** to install right away.
4. Optionally let the Installer add a `SYS:WBStartup` project launcher (with `DONOTWAIT`).

## Building from Source

Override the toolchain and NDK paths to match your setup:

```sh
make CC=m68k-elf-gcc ELF2HUNK=elf2hunk GCC_INC=/path/to/gcc_include NDK_INC=/path/to/ndk/Include_H
```

## License

Released under the [MIT License](LICENSE). Copyright &copy; 2026 Grzegorz Murdzek.
