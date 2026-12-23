# Walk Only Left Click

A native [D2RLoader](https://d2rloader.net/) plugin for **Diablo II: Resurrected** that turns **Throw** (skill ID `2`) on left click into a **Walk/Interact Only** action.

## Features

- Ignores hostile monsters, monster corpses, and (optionally) other living players so left-clicking directly on them smoothly walks right through.
- Keeps normal interaction with portals, shrines, doors, chests, waypoints, warps/stairs, ground items, town NPCs, and player corpses.
- **Client-Side Only**: Marked `D2RL::PluginFlags::Client` (no game files or data tables modified, safe in multiplayer with no desync).
- **Safe Pattern Guard**: Verifies expected bytes before hooking so it fails safely if D2R updates.

## Downloads

- **Latest release:** [Walk Only Left Click v1.1.1](https://github.com/el-jr/d2rloader-plugins/releases/tag/walk-only-left-click-v1.1.1)
- **All releases (new & previous):** [Filter Releases by `walk-only-left-click`](https://github.com/el-jr/d2rloader-plugins/releases?q=walk-only-left-click)

Expand **Assets** on any release and download the `.zip` file.

## Installation

Requires D2RLoader with PluginSDK `v0.5.0+` and D2R `3.4.95041` (build `95041`).

1. Close Diablo II: Resurrected.
2. Open the downloaded `.zip` and copy `d2rloader/plugins/d2rl-walk-only-left-click.dll` into `<D2R>/d2rloader/plugins/`.
3. Launch Diablo II: Resurrected through D2RLoader.

## Configuration

On first launch, D2RLoader creates `d2rloader/config/walk-only-left-click.toml`:

```toml
[walk-only-left-click]
enabled = true
trigger_skill_id = 2 # 2 = Throw
ignore_players = true
debug_log = false
```

## Building from Source

Requires the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK) and an `x86_64-w64-mingw32` (UCRT) C++20 toolchain (such as `llvm-mingw`). Set `SDK` (and optionally `MINGW` and `D2R_PLUGINS`) via environment variables or a local `build.local.env` file, then run:

```bash
SDK=/path/to/PluginSDK MINGW=/path/to/llvm-mingw/bin ./build.sh
```

## License

[MIT](../LICENSE)
