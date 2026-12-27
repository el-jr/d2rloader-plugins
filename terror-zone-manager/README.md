# Terror Zone Manager (`terror-zone-manager`)

A native [D2RLoader](https://d2rloader.net) plugin for **Diablo II: Resurrected** Single Player that provides a read-only daily Terror Zone schedule and multi-zone custom 30-minute rotation — without ever changing your operating system clock or touching `.d2s` save file timestamps.

## Features

- **Read-Only `TODAY'S ZONES` View**: Browse today's native Single Player Terror Zone schedule in 30-minute intervals (`AM` / `PM` toggle) with a `[NOW]` indicator and override notice whenever custom zones are active.
- **Multi-Zone `SELECT ZONES` Rotation**: Pick 1 or more of D2R's 34 Terror Zones in the order you want (`#1`, `#2`, `#3`, ...). Selected zones rotate automatically in-game every 30 minutes on real `:00` / `:30` boundaries (or lock permanently to a single zone when 1 is selected).
- **One-Click `RESYNC TIME`**: Instantly clear your custom zone list and return to D2R's native Single Player schedule.
- **Safe & Non-Intrusive**: Wraps Single Player `GameDesecrateZone` via `MutationService::stageFunctionWrap` — your OS clock, `.d2s` save timestamps, and Multiplayer / TCP/IP remain completely untouched.
- **Native D2R UI**:
  - **Character Select `TZ` Button**: Left-aligned under **PLAY**, featuring a hammered antique-gold bezel matching Blizzard's native buttons — dark obsidian/gold when **Synced**, glowing Terror Zone amethyst purple when **Custom Rotation / Lock** is active, with a live hover tooltip.
  - **In-Game Top-Right TZ HUD**: Displays `TZ Locked: <Zone>` (1 zone selected) or `TZ Next: <NextZone>` (2+ zones selected) directly above D2R's native top-right clock (matching its exact Exocet font, size, and gold color), and automatically hides when synced.
  - **Persistent Config**: Your selected zones and rotation anchor are saved in `d2rloader/config/terror-zone-manager.toml` across restarts until you click **RESYNC TIME** or deselect all zones.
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
