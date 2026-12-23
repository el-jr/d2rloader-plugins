# Show Items HUD Button

A native [D2RLoader](https://d2rloader.net/) plugin for **Diablo II: Resurrected** that replaces the bottom HUD Party button with an interactive **Show Items** indicator and toggle button.

## Features

- **At-a-Glance Indicator**: A bright gold **Open Eye** shows that ground item labels are ON; a dimmed **Closed Eye** shows that they are OFF.
- **Click or Hotkey Sync**: Click the HUD button at any time—or press your normal Show Items hotkey—to toggle ground item labels while keeping the indicator in sync.
- **HUD-Aware & Resilient**: Automatically hides when the HUD is hidden and stays intact across quick game recreations.
- **Client-Side Only**: Marked `D2RL::PluginFlags::Client` (untested on multiplayer).

## Downloads

- **Latest release:** [Show Items HUD Button v2.0.3](https://github.com/el-jr/d2rloader-plugins/releases/tag/show-items-button-v2.0.3)
- **All releases (new & previous):** [Filter Releases by `show-items-button`](https://github.com/el-jr/d2rloader-plugins/releases?q=show-items-button)
- **Older archive (`v2.0.2` and earlier):** [Legacy `d2rl-show-items-button` Releases](https://github.com/el-jr/d2rl-show-items-button/releases)

Expand **Assets** on any release and download the `.zip` file.

## Installation

Requires D2RLoader 1.4.0+.

1. Close Diablo II: Resurrected.
2. Open the downloaded `.zip` and copy `d2rloader/plugins/d2rl-show-items-button.dll` into `<D2R>/d2rloader/plugins/`.
3. Launch Diablo II: Resurrected through D2RLoader.

## Configuration

On first launch, D2RLoader creates `d2rloader/config/show-items-button.toml`:

```toml
[show-items-button]
# Set false to disable the HUD button without removing the plugin.
enabled = true

# Button offset relative to bottom-center of the screen (default replaces HUD Party slot).
x = -384
y = -87

# Key tapped when clicking the button to toggle D2R's Show Items.
# Examples: "LAlt", "RAlt", "Space", "Tab", "Z", "F5", or a hex VK code like "0xA4".
toggle_key = "LAlt"
```

## Building from Source

Requires the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK) and an `x86_64-w64-mingw32` (UCRT) C++20 toolchain (such as `llvm-mingw`). Set `SDK` (and optionally `MINGW` and `D2R_PLUGINS`) via environment variables or a local `build.local.env` file, then run:

```bash
SDK=/path/to/PluginSDK MINGW=/path/to/llvm-mingw/bin ./build.sh
```

## License

[MIT](LICENSE)
