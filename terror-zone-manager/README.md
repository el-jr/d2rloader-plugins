# Terror Zone Manager (`terror-zone-manager`)

A native [D2RLoader](https://d2rloader.net) plugin for **Diablo II: Resurrected** Single Player that gives you an independent Terror Zone clock and daily calendar — without ever changing your operating system clock or touching `.d2s` save file timestamps.

## Features

- **Independent Ticking TZ Clock**: Desync your Single Player Terror Zone clock to any time slot and let it tick forward naturally every 30 minutes (or resync back to native system time with one click).
- **Safe & Non-Intrusive**: Wraps Single Player Terror Zone routines (`GameDesecrateZone` and `ConfigGet`) via `MutationService::stageFunctionWrap` with duplicate mid-game re-apply suppression — your OS clock, `.d2s` save timestamps, and Multiplayer / TCP/IP remain completely untouched.
- **Native D2R UI**:
  - **Character Select `TZ` Button**: Left-aligned under **PLAY**, featuring a hammered antique-gold bezel matching Blizzard's native buttons — dark obsidian/gold when **Synced**, glowing Terror Zone amethyst purple when **Desynced**, with a live hover tooltip.
  - **In-Game Top-Right `TZ:` Clock**: Displays `TZ: hh:mm AM/PM` directly above D2R's native top-right clock (matching its exact Exocet font, size, and gold color) whenever your TZ clock is desynced, and automatically hides when synced back to system time.
  - **Daily Calendar View**: Browse any day (`< PREV DAY`, `TODAY`, `NEXT DAY >`, `AM` / `PM` toggle) in 30-minute intervals; click any slot to jump your independent clock to the exact start of that Terror Zone.
  - **Find Zone View**: Jump straight to the next active slot for any of D2R's 34 Terror Zones.
  - **Persistent Config**: Your offset is saved in `d2rloader/config/terror-zone-manager.toml` across restarts until you click **RESYNC TIME**.
  - **Quick New Game Compatible**: Works seamlessly with Quick Rejoin (`F1`).

## Installing

1. Close Diablo II: Resurrected.
2. Copy **both** `d2rl-terror-zone-manager.dll` and `d2rl-terror-zone-manager.mpq` into:

```text
<Diablo II Resurrected>/d2rloader/plugins/
```

3. Launch D2R through D2RLoader.

## Building

Requires `llvm-mingw` (`x86_64-w64-mingw32-clang++` and `x86_64-w64-mingw32-windres`), Python 3 with Pillow (`PIL`), and the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK).

Create `build.local.env`:

```bash
MINGW="/path/to/llvm-mingw/bin"
SDK="/path/to/PluginSDK"
D2R_PLUGINS="/path/to/Diablo II Resurrected/d2rloader/plugins" # optional: auto-deploy
```

Then run:

```bash
./build.sh
```
