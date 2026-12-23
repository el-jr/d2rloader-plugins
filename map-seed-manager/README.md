# Map Seed Manager

A native [D2RLoader](https://d2rloader.net/) plugin for **Diablo II: Resurrected** that adds a global offline **Map Seed Manager** directly to the Character Select screen.

Bookmark great Lower Kurast, Mephisto, or Andariel map layouts with custom titles and switch between them on any offline character—without hex-editing save files.

## Features

- **Native Character Select UI**: Adds two compact D2R-native icon buttons right-aligned under **Play** (beside D2RLoader's centered Game Settings button):
  - **Generate New Map Layouts toggle**: Linked directly to D2RLoader's *Gameplay → Vanilla → Generate new map layouts* (`always_generate_new_maps`) setting—emerald green when ON, weathered stone grey when OFF.
  - **Map Seeds Manager**: Torn antique parchment map icon—rich royal sapphire when a saved seed is applied, washed-out slate grey when unsaved or generating new layouts. Hovering shows the applied seed name & difficulty (or unsaved seed hex).
- **Bookmarks & Recent History**: Save named favorite seeds and automatically track your most recent seeds in `d2rloader/data/map-seeds.json`.
- **Smart Seed Binding**: Enabling **Generate New Map Layouts** unbinds the active saved seed visually and flips D2RLoader's live `-resetofflinemaps` flag immediately; clicking **USE** on a saved seed automatically turns **Generate New Map Layouts** back OFF so D2R keeps your chosen seed.
- **Safe Save Patching**: Creates a one-time `.seedbak` backup of each character's `.d2s` save file before patching, updates the checksum, and clears stale `.map`/`.ma0`–`.ma3` automap files when switching seeds.
- **Difficulty Sync**: Optionally syncs the character save's active difficulty when applying a seed saved from another difficulty.
- **Client-Side Only**: Marked `D2RL::PluginFlags::Client` and operates on offline single-player characters (untested on multiplayer).

## Downloads

- **Latest release:** [Map Seed Manager v3.5.1](https://github.com/el-jr/d2rloader-plugins/releases/tag/map-seed-manager-v3.5.1)
- **All releases (new & previous):** [Filter Releases by `map-seed-manager`](https://github.com/el-jr/d2rloader-plugins/releases?q=map-seed-manager)
- **Older archive (`v3.5.0-beta.1` and earlier):** [Legacy `d2rl-map-seed-manager` Releases](https://github.com/el-jr/d2rl-map-seed-manager/releases)

Expand **Assets** on any release and download the `.zip` file.

## Installation

Requires D2RLoader 1.4.0+.

1. Close Diablo II: Resurrected.
2. Open the downloaded `.zip` and copy `d2rloader/plugins/d2rl-map-seed-manager.dll` into `<D2R>/d2rloader/plugins/`.
3. Launch Diablo II: Resurrected through D2RLoader.

## Configuration

On first launch, D2RLoader creates `d2rloader/config/map-seed-manager.toml`:

```toml
[map-seed-manager]
# Automatically close the Map Seed Manager modal after clicking USE.
auto_close_on_use = false

# When clicking USE on a seed from a different difficulty (e.g. Hell -> NM),
# also switch the character save's active difficulty so D2R keeps the seed.
sync_difficulty = true

# Number of recent seeds to keep in history (1 to 50).
max_recent = 10
```

## Building from Source

Requires the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK) and an `x86_64-w64-mingw32` (UCRT) C++20 toolchain (such as `llvm-mingw`). Set `SDK` (and optionally `MINGW` and `D2R_PLUGINS`) via environment variables or a local `build.local.env` file, then run:

```bash
SDK=/path/to/PluginSDK MINGW=/path/to/llvm-mingw/bin ./build.sh
```

## License

[MIT](LICENSE)
