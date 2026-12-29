# D2RLoader Plugins

A collection of Diablo II: Resurrected client plugins written for [D2RLoader](https://d2rloader.net). Each plugin lives in its own folder with full source code, assets, and build script.

Built and verified against **D2RLoader `v1.4.2-beta`** / **PluginSDK `v0.6.0`** (D2R `3.4.95041`, build `95041`).

| Plugin | Latest | Downloads | Folder | Description |
| --- | --- | --- | --- | --- |
| **Charm Bag** (`charm-bag`) | `1.2.14` | [Latest](https://github.com/el-jr/d2rloader-plugins/releases/tag/charm-bag-v1.2.14) · [All Releases](https://github.com/el-jr/d2rloader-plugins/releases?q=charm-bag) | [`charm-bag/`](charm-bag/) | Dedicated 10×4 charm inventory with native Inventory/Hireling stone styling, ornate gold borders, recessed basalt slot with HD leather charm pouch & 3 tucked charms (Desktop + Controller UI), mirrored Advanced Stats expand button, clickable cosmetic Chat Gem, companion `.mpq`, Ctrl+click quick-move, and Controller Hold-X quick-move with centered native button-legend prompt (pure `PluginSDK v0.6.0`). |
| **Map Seed Manager** (`map-seed-manager`) | `3.10.17` | [Latest](https://github.com/el-jr/d2rloader-plugins/releases/tag/map-seed-manager-v3.10.17) · [All Releases](https://github.com/el-jr/d2rloader-plugins/releases?q=map-seed-manager) | [`map-seed-manager/`](map-seed-manager/) | Offline map seed browser, favorites/recent history with timestamps, difficulty sync, full controller support (D-Pad bar nav, native button glyphs, preset name picker), and `always_generate_new_maps` toggle on the Character Select screen with native Blizzard D2R modal UI and click-blocking. Automatically disables itself when `d2rloader.keep_maps_per_difficulty` is enabled. |
| **Show Items HUD Indicator** (`show-items-button`) | `2.2.3` | [Latest](https://github.com/el-jr/d2rloader-plugins/releases/tag/show-items-button-v2.2.3) · [All Releases](https://github.com/el-jr/d2rloader-plugins/releases?q=show-items-button) | [`show-items-button/`](show-items-button/) | Non-clickable native `hud_02` Show Items ON/OFF indicator for Mouse & Keyboard (HUD Party slot) and Controller (center ornate square between `RT` and belt, synced with `LB` toggles). |
| **Stash Dropdown** (`stash-dropdown`) | `1.3.10` | [Latest](https://github.com/el-jr/d2rloader-plugins/releases/tag/stash-dropdown-v1.3.10) · [All Releases](https://github.com/el-jr/d2rloader-plugins/releases?q=stash-dropdown) | [`stash-dropdown/`](stash-dropdown/) | Scrollable gothic dropdown menu on the shared stash `PAGE X / XX` bar with custom tab renaming, editable TOML presets, controller support, separate SC/HC/Classic/Expansion profiles, and native-matched hover tooltips. |
| **Terror Zone Manager** (`terror-zone-manager`) | `2.5.15` | [Latest](https://github.com/el-jr/d2rloader-plugins/releases/tag/terror-zone-manager-v2.5.15) · [All Releases](https://github.com/el-jr/d2rloader-plugins/releases?q=terror-zone-manager) | [`terror-zone-manager/`](terror-zone-manager/) | Single Player multi-zone custom Terror Zone rotation (1-zone lock or ordered multi-zone rotation every 30m on real `:00`/`:30`), read-only Today's Zones native schedule with green/red active-slot highlights, in-game top-right `TZ Locked` / `TZ Next` HUD, full controller navigation & native glyphs, and one-click Resync TZ — without modifying your OS clock or `.d2s` save timestamps. |
| **Walk Only Left Click** (`walk-only-left-click`) | `1.1.2` | [Latest](https://github.com/el-jr/d2rloader-plugins/releases/tag/walk-only-left-click-v1.1.2) · [All Releases](https://github.com/el-jr/d2rloader-plugins/releases?q=walk-only-left-click) | [`walk-only-left-click/`](walk-only-left-click/) | Turns Throw (skill ID `2`) on left click into Walk/Interact Only: ignores monsters, monster corpses, and optionally living players while keeping portals, shrines, doors, chests, waypoints, ground items, NPCs, and player corpses interactable. |

## Downloading New & Previous Releases

### Option 1: D2RLoader Plugin Hub (Recommended)
Install and update directly from the [D2RLoader Plugin Hub](https://d2rloader.net) inside D2RLoader.

### Option 2: Manual Download from GitHub Releases
Because this repository hosts multiple plugins, each plugin's releases (new and previous) are tagged with its folder name (`<plugin>-v<version>`):

1. Open the filtered Releases page for the plugin you want:
   - **Charm Bag:** [All releases (new & previous)](https://github.com/el-jr/d2rloader-plugins/releases?q=charm-bag)
   - **Map Seed Manager:** [All releases (new & previous)](https://github.com/el-jr/d2rloader-plugins/releases?q=map-seed-manager)
   - **Show Items HUD Button:** [All releases (new & previous)](https://github.com/el-jr/d2rloader-plugins/releases?q=show-items-button)
   - **Stash Dropdown:** [All releases (new & previous)](https://github.com/el-jr/d2rloader-plugins/releases?q=stash-dropdown)
   - **Terror Zone Manager:** [All releases (new & previous)](https://github.com/el-jr/d2rloader-plugins/releases?q=terror-zone-manager)
   - **Walk Only Left Click:** [All releases (new & previous)](https://github.com/el-jr/d2rloader-plugins/releases?q=walk-only-left-click)
   - Or browse [all releases across all plugins](https://github.com/el-jr/d2rloader-plugins/releases).
2. Find the version you want (the top entry is the newest; scroll down for previous versions).
3. Expand **Assets** under that release and download the `.zip` file (e.g., `d2rl-map-seed-manager-v3.10.10.zip`).
4. Open the `.zip` and copy `d2rloader/plugins/<plugin>.dll` into your `<Diablo II Resurrected>/d2rloader/plugins/` folder.

## Installing

1. Close Diablo II: Resurrected.
2. Copy the desired `<plugin>.dll` from the downloaded release `.zip` into:

```text
<Diablo II Resurrected>/d2rloader/plugins/
```

3. Launch D2R through D2RLoader. All plugins are marked client-side and generate their own log file in `d2rloader/logs/`.

## Building

Each plugin includes a standalone `build.sh` script for cross-compiling with `llvm-mingw` (`x86_64-w64-mingw32-clang++` and `x86_64-w64-mingw32-windres`) and the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK).

Create a `build.local.env` inside the plugin folder you want to build:

```bash
MINGW="/path/to/llvm-mingw/bin"
SDK="/path/to/PluginSDK"
D2R_PLUGINS="/path/to/Diablo II Resurrected/d2rloader/plugins" # optional: auto-install
```

Then run:

```bash
./<plugin-folder>/build.sh
```

## Releasing to D2RLoader Hub

Publishing a non-prerelease GitHub Release with one of these tag prefixes automatically uploads its attached `.zip` asset and release notes to the D2RLoader Plugin Hub via [`.github/workflows/d2rloader-hub.yml`](.github/workflows/d2rloader-hub.yml):

- `charm-bag-v<version>` *(requires repository variable `CHARM_BAG_PLUGIN_ID`)*
- `map-seed-manager-v<version>`
- `show-items-button-v<version>`
- `stash-dropdown-v<version>` *(requires repository variable `STASH_DROPDOWN_PLUGIN_ID`)*
- `terror-zone-manager-v<version>` *(requires repository variable `TERROR_ZONE_MANAGER_PLUGIN_ID`)*
- `walk-only-left-click-v<version>` *(requires repository variable `WALK_ONLY_LEFT_CLICK_PLUGIN_ID`)*

## License

MIT — see [LICENSE](LICENSE).
