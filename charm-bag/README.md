# Charm Bag

A native [D2RLoader](https://d2rloader.net/) plugin for **Diablo II: Resurrected** that adds a dedicated **10×4 charm inventory** styled to match D2R's native Character and Inventory UI — built 100% with pure `PluginSDK v0.6.0` (zero hardcoded `D2R.exe` hooks).

## Features

- **Native-Blended UI**: Uses Blizzard's native `PANEL\Character_Sheet\Character_Background` frame, gothic corners, and header bar paired with a seamless weathered-stone interior, leather charm pouch emblem, matched 10×4 grid, and an Advanced-Stats-style expand arrow embedded in the Player Inventory border.
- **Pure `PluginSDK v0.6.0`**: Zero hardcoded `D2R.exe` memory hooks or RVAs — patch-proof across D2R updates and compatible with TCP/IP multiplayer (`PluginFlags::Shared`).
- **Ctrl+Click Support**: Ctrl+click charms to move them quickly between Player Inventory and Charm Bag while the panel is open.
- **Retail Save Compatible**: Uses D2RLoader's custom player page (`10×4`). *(Note: Retail save mode supports one custom player page across all plugins — remove any other custom-page charm plugin before installing.)*
- **Rebindable Hotkey & Console Command**: Bind a key under **Options → Controls → Charm Bag**, click the left-edge arrow on Player Inventory, or run `charmbag [open|close|toggle]` in the D2RLoader console.
- **Controller Support**: Includes a dedicated controller panel paired with Player Inventory.

## Downloads

- **Latest release:** [Charm Bag v1.1.0](https://github.com/el-jr/d2rloader-plugins/releases/tag/charm-bag-v1.1.0)
- **All releases (new & previous):** [Filter Releases by `charm-bag`](https://github.com/el-jr/d2rloader-plugins/releases?q=charm-bag)

Expand **Assets** on any release and download the `.zip` file.

## Installation

Requires D2RLoader `v1.4.2-beta+` (PluginSDK `v0.6.0+`).

1. Close Diablo II: Resurrected.
2. Open the downloaded `.zip` and copy **both** `d2rl-charm-bag.dll` and `d2rl-charm-bag.mpq` from `d2rloader/plugins/` into `<D2R>/d2rloader/plugins/`.
3. Launch Diablo II: Resurrected through D2RLoader.

## Configuration

On first launch, D2RLoader creates `d2rloader/config/charm-bag.toml`:

```toml
[charm-bag]
allow_inventory_charms = false
inactive_charm_tint = "yellow" # "red", "green", "blue", "yellow", or "pale_red"
inject_inventory_button = true
ctrl_click_move = true
```

## Building from Source

Requires Python 3 with Pillow (`PIL`), the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK), and an `x86_64-w64-mingw32` (UCRT) C++20 toolchain (such as `llvm-mingw`). Set `SDK` (and optionally `MINGW` and `D2R_PLUGINS`) via environment variables or a local `build.local.env` file, then run:

```bash
SDK=/path/to/PluginSDK MINGW=/path/to/llvm-mingw/bin ./build.sh
```

`build.sh` generates all custom HD and `.lowend.sprite` art, packs and verifies `d2rl-charm-bag.mpq`, and compiles `d2rl-charm-bag.dll`.

## License

[MIT](../LICENSE)
