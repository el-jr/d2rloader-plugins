Walk Only Left Click (D2RLoader Plugin v1.1.1)
================================================

Turns Throw (skill ID 2) on left click into a Walk/Interact Only action:
- Ignores hostile monsters, monster corpses, and (optionally) other living
  players so left-clicking directly on them smoothly walks right through.
- Keeps normal interaction with portals, shrines, doors, chests, waypoints,
  warps/stairs, ground items, town NPCs, and player corpses.

Compatibility
-------------
- Requires D2RLoader with PluginSDK v0.5.0+ and D2R 3.4.95041 (build 95041).
- Client-side only (no game files or data tables modified, safe in multiplayer
  with no desync).
- Fails safely if D2R is updated (checks expected bytes before hooking).

Install
-------
Copy `d2rl-walk-only-left-click.dll` into `<D2R>/d2rloader/plugins/`.

Configuration
-------------
Created automatically on first launch at:
  `<D2R>/d2rloader/config/walk-only-left-click.toml`

Options:
- `enabled = true`
- `trigger_skill_id = 2` (2 = Throw)
- `ignore_players = true`
- `debug_log = false`
