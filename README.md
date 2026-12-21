<p align="center">
  <img src="docs/assets/icon.png" width="112" height="112" alt="Amigravity icon">
</p>

<h1 align="center">Amigravity</h1>

<p align="center">
  Modern Dock, live window overview (<strong>Ops</strong>), nested SubDocks, folder listing popups,<br>
  native MUI preferences, visual presets, 3D glass skins &amp; plugins for <strong>AmigaOS 3.x</strong>.
</p>

<p align="center">
  <a href="https://grzegorzmurdzek.github.io/Amigravity/"><strong>Website &amp; Live Demo Video (EN / PL)</strong></a> &middot;
  <a href="https://github.com/grzegorzmurdzek/Amigravity/releases/download/v1.2/Amigravity-1.2.lha"><strong>Download v1.2 (.lha)</strong></a> &middot;
  <a href="Amigravity.guide">AmigaGuide Manual</a> &middot;
  <a href="Amigravity.readme">Aminet .readme</a> &middot;
  <a href="LICENSE">MIT License</a>
</p>

<p align="center">
  <img src="docs/screenshots/workbench-dock.jpg" alt="Amigravity running on AmigaOS 3.2 RTG" width="900">
</p>

## Highlights

- **Smooth animated Dock** — Icon Dock or Taskbar style on Bottom, Left or Right edge with RTG animations: launch clock, pulsing frame, auto-hide edge reveal and optional collapse arrow.
- **Ops window overview** (`Left Amiga + Tab`) — Mode 1 live thumbnails with instant search filter, Mode 2 interactive screen map / minimap, and one-key tiling (`F5` Left 1/2, `F6` Right 1/2, `F7` Maximize, `F8` Center).
- **SubDocks & Folder Lists** — Group Workbench icons in frosted nested SubDocks or turn any pinned drawer into a quick popup menu with mini AmigaOS icons (`FOLDERLIST:`).
- **Separators & Extra Docks** — Draggable separators (7 styles incl. AmiDock, ToolManager & custom PNG) and up to 4 additional floating Docks.
- **Native MUI 3.8+ Preferences** — 4 tabs (`Dock`, `Look`, `Extras`, `Ops & Bar`) with live preview, `ENV:` / `ENVARC:` support and standard Commodity (`Exchange`) integration.
- **Presets & 3D glass skins** — `Default`, `Glass`, `Glass Table`, `Graphite`, `Midnight`, `Silver`, `Slate Blue`, and `Compact Bar`.
- **Extensible C Plugin SDK** — Screenbar plugins (`*.mcbar`: clock, free RAM) and live Dock icon plugins (`*.mcdock`: Ops, analog clock, digital clock, calendar). See `sdk/` and `plugins/`.
- **10 languages (`locale.library`)** — English built-in default + compiled catalogs for `polski` (ISO-8859-2 + AmigaPL), `deutsch`, `italiano`, `español`, `português`, `français`, `svenska`, `nederlands`, and `czech`.

## Requirements

- AmigaOS 3.x (tested on AmigaOS 3.2), Motorola 68020+
- MUI 3.8+ (`muimaster.library` v11+) for Preferences
- RTG screen (>8-bit truecolor) recommended for transparency, animations, 3D skins and `*.mcdock` plugins (works cleanly on AGA/ECS in gray mode)

## Installation

1. Download **`Amigravity-1.2.lha`** from [Releases](https://github.com/grzegorzmurdzek/Amigravity/releases).
2. Unpack on your Amiga (`lha x Amigravity-1.2.lha`) and double-click **`Install-Amigravity`**.
3. Choose your target drawer, catalogs, presets, clean system defaults, and **select which plugins** to install right away.
4. Optionally let the Installer add a `SYS:WBStartup` project launcher (with `DONOTWAIT`).

## Building from Source

Override the toolchain and NDK paths to match your setup:

```sh
make CC=m68k-elf-gcc ELF2HUNK=elf2hunk GCC_INC=/path/to/gcc_include NDK_INC=/path/to/ndk/Include_H
```

## License

Released under the [MIT License](LICENSE). Copyright &copy; 2026 Grzegorz Murdzek.
