# Show Items HUD Indicator

A native [D2RLoader](https://d2rloader.net/) plugin for **Diablo II: Resurrected** that displays a non-clickable **Show Items** ON/OFF indicator on the HUD in both Mouse & Keyboard and Controller modes.

## Features

- **At-a-Glance Indicator**: A bright gold **Open Eye** shows that ground item labels are ON; a dimmed **Closed Eye** shows that they are OFF.
- **Non-Clickable**: Purely visual `ImageWidget` indicator—never intercepts clicks or shows hover highlights.
- **M&K & Controller Support**:
  - **Mouse & Keyboard**: Auto-docks onto the native HUD Party button slot (`(-386, -88)`) and syncs directly with `ShowItemsPanel`.
  - **Controller**: Auto-docks centered inside the ornate dark square between the `RT` skill slot and the first belt slot (`(-36, -127)`), tracks `LB` (`L1`) toggle presses during gameplay, and hides cleanly when full-screen controller menus or dialogs are open.
- **HUD-Aware & Resilient**: Automatically hides when the HUD is hidden and stays intact across quick game recreations and live M&K ↔ Controller switching.
- **Client-Side Only**: Marked `D2RL::PluginFlags::Client`.

## Installation

Requires D2RLoader 1.4.2+ (PluginSDK 0.6.0+).

1. Close Diablo II: Resurrected.
2. Copy `d2rl-show-items-button.dll` into `<D2R>/d2rloader/plugins/`.
3. Launch Diablo II: Resurrected through D2RLoader.

## Configuration

On first launch, D2RLoader creates `d2rloader/config/show-items-button.toml`:

```toml
[show-items-button]
# Set false to disable the HUD indicator without removing the plugin.
enabled = true

# Optional fine-tuning offset (in HD UI pixels) on top of automatic docking
# onto the native HUD Party button slot in Mouse & Keyboard mode.
offset_x = 0
offset_y = 0

# Optional fine-tuning offset (in HD UI pixels) on top of automatic docking
# onto the center ornate square (between RT and belt) in Controller mode.
controller_offset_x = 0
controller_offset_y = 0
```

## Building from Source

Requires the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK) and an `x86_64-w64-mingw32` (UCRT) C++20 toolchain (such as `llvm-mingw`). Set `SDK` (and optionally `MINGW` and `D2R_PLUGINS`) via environment variables or a local `build.local.env` file, then run:

```bash
SDK=/path/to/PluginSDK MINGW=/path/to/llvm-mingw/bin ./build.sh
```

## License

[MIT](LICENSE)
