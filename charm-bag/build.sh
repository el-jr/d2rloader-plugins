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

# 1. Generate custom sprites, layouts, strings, and pack companion MPQ v1
python3 "$ROOT/tools/gen_assets.py"

# 2. Compile resource manifest + embedded default TOML
"$WINDRES" \
  -I"$SDK/include" \
  -I"$ROOT" \
  "$ROOT/src/charm_bag.rc" \
  -O coff -o "$ROOT/build/charm_bag.res"

# 3. Compile native C++20 DLL
"$CXX" \
  -std=c++20 -O2 -Wall -Wextra -shared \
  -static-libgcc -static-libstdc++ \
  -Wl,--dynamicbase,--nxcompat,--high-entropy-va \
  -I"$SDK/include" \
  "$ROOT/src/charm_bag.cpp" \
  "$ROOT/build/charm_bag.res" \
  -o "$ROOT/build/d2rl-charm-bag.dll"

echo "Built $ROOT/build/d2rl-charm-bag.dll and $ROOT/build/d2rl-charm-bag.mpq"

if [[ -n "$D2R_PLUGINS" ]]; then
  cp "$ROOT/build/d2rl-charm-bag.dll" "$D2R_PLUGINS/d2rl-charm-bag.dll.new"
  mv -f "$D2R_PLUGINS/d2rl-charm-bag.dll.new" "$D2R_PLUGINS/d2rl-charm-bag.dll"
  cp "$ROOT/build/d2rl-charm-bag.mpq" "$D2R_PLUGINS/d2rl-charm-bag.mpq.new"
  mv -f "$D2R_PLUGINS/d2rl-charm-bag.mpq.new" "$D2R_PLUGINS/d2rl-charm-bag.mpq"
  ls -lh "$D2R_PLUGINS/d2rl-charm-bag.dll" "$D2R_PLUGINS/d2rl-charm-bag.mpq"
  echo "Installed d2rl-charm-bag.{dll,mpq} to $D2R_PLUGINS"
fi
