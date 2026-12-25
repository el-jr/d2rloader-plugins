#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if [[ -f "$ROOT/build.local.env" ]]; then
  # shellcheck disable=SC1091
  source "$ROOT/build.local.env"
fi

MINGW="${MINGW:-}"
SDK="${SDK:-}"
D2R_PLUGINS="${D2R_PLUGINS:-}"

if [[ -z "$SDK" ]]; then
  echo "Error: Set SDK to the path of D2RLoader PluginSDK (or define it in build.local.env)." >&2
  exit 1
fi

WINDRES="${MINGW:+$MINGW/}x86_64-w64-mingw32-windres"
CXX="${MINGW:+$MINGW/}x86_64-w64-mingw32-clang++"

mkdir -p "$ROOT/build"

# 1. Generate native D2R sprites and companion MPQ
python3 "$ROOT/tools/gen_assets.py"

# 2. Compile manifest + embedded default TOML
"$WINDRES" \
  -I"$SDK/include" \
  -I"$ROOT" \
  "$ROOT/src/terror_zone_manager.rc" \
  -O coff -o "$ROOT/build/terror_zone_manager.res"

# 3. Compile native C++20 DLL
"$CXX" \
  -std=c++20 -O2 -Wall -Wextra -shared \
  -static-libgcc -static-libstdc++ \
  -Wl,--dynamicbase,--nxcompat,--high-entropy-va \
  -I"$SDK/include" \
  -I"$ROOT/src" \
  "$ROOT/src/terror_zone_manager.cpp" \
  "$ROOT/build/terror_zone_manager.res" \
  -o "$ROOT/build/d2rl-terror-zone-manager.dll"

echo "Built: $ROOT/build/d2rl-terror-zone-manager.dll"

# 4. Atomic deploy (new inode to prevent Proton/Wine exit crashes)
if [[ -n "$D2R_PLUGINS" && -d "$D2R_PLUGINS" ]]; then
  cp "$ROOT/build/d2rl-terror-zone-manager.dll" "$D2R_PLUGINS/d2rl-terror-zone-manager.dll.new"
  mv -f "$D2R_PLUGINS/d2rl-terror-zone-manager.dll.new" "$D2R_PLUGINS/d2rl-terror-zone-manager.dll"

  cp "$ROOT/build/d2rl-terror-zone-manager.mpq" "$D2R_PLUGINS/d2rl-terror-zone-manager.mpq.new"
  mv -f "$D2R_PLUGINS/d2rl-terror-zone-manager.mpq.new" "$D2R_PLUGINS/d2rl-terror-zone-manager.mpq"
  echo "Deployed atomically to: $D2R_PLUGINS"
fi
