# Stash Dropdown (`d2rl-stash-dropdown`)

Navigate and organize your **Diablo II: Resurrected** shared stash pages effortlessly with a native-styled scrollable gothic dropdown menu, custom tab naming, and hover tooltips — built as a standalone client-side [D2RLoader](https://d2rloader.net) plugin.

## Features

- **Scrollable Stash Page Dropdown**: Click the `PAGE X / XX` bar on any shared stash tab to open a gothic dropdown listing all of your shared stash pages (supports D2RLoader's extra shared stash tabs) and jump straight to any page in one click.
- **Mouse Wheel & Drag Scrollbar**: Smoothly scroll through large shared stashes with your mouse wheel or by dragging the scrollbar thumb.
- **Custom Tab Renaming**: Right-click any page row in the dropdown to open the native-styled rename dialog, assign a custom label (up to 32 characters), or reset it back to default.
- **Native Hover Tooltips**: Hover over the `PAGE X / XX` bar while on a named shared stash page to see its custom name in a tooltip styled 1:1 with D2R's native UI tooltips.
- **Separate Mode Profiles**: Automatically keeps separate tab names for Softcore Expansion, Hardcore Expansion, Softcore Classic, and Hardcore Classic in `d2rloader/config/d2rl-stash-dropdown.json`.
- **Self-Contained & Multiplayer Safe**: Single `.dll` with embedded gothic UI assets — no external `.mpq` required, and marked `Client`-only so it never breaks multiplayer or TCP/IP compatibility.

## Installation

1. Close Diablo II: Resurrected.
2. Copy `d2rl-stash-dropdown.dll` into `<Diablo II Resurrected>/d2rloader/plugins/`.
3. Launch Diablo II: Resurrected through D2RLoader.

## Usage

- Open your Stash and switch to a **Shared** tab.
- **Left-click** the `PAGE X / XX` bar to open or close the stash page dropdown, then click any row to jump directly to that page.
- **Right-click** any row in the dropdown to rename that page (`Enter` or **Save** to apply, **Reset** to clear, `ESC` or **Cancel** to dismiss).
- **Hover** over `PAGE X / XX` on a named page to preview its custom name.

## Building

Requires `llvm-mingw` (`x86_64-w64-mingw32-clang++` and `x86_64-w64-mingw32-windres`), Python 3 + Pillow (to generate `src/embedded_sprites.h`), and the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK).

Create `build.local.env`:

```bash
MINGW="/path/to/llvm-mingw/bin"
SDK="/path/to/PluginSDK"
D2R_PLUGINS="/path/to/Diablo II Resurrected/d2rloader/plugins" # optional: auto-install
```

Then run:

```bash
./build.sh
```
