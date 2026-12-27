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

if [[ ! -f "$ROOT/src/embedded_sprites.h" ]]; then
  echo "Generating src/embedded_sprites.h..."
  python3 "$ROOT/tools/gen_assets.py"
fi

"$WINDRES" \
  -I"$SDK/include" \
  "$ROOT/src/stash_dropdown.rc" \
  -O coff -o "$ROOT/build/stash_dropdown.res"

"$CXX" \
  -std=c++20 -O2 -Wall -Wextra -shared \
  -static-libgcc -static-libstdc++ \
  -I"$SDK/include" \
  "$ROOT/src/stash_dropdown.cpp" \
  "$ROOT/build/stash_dropdown.res" \
  -luser32 \
  -o "$ROOT/build/d2rl-stash-dropdown.dll"

echo "Built $ROOT/build/d2rl-stash-dropdown.dll"

if [[ -n "$D2R_PLUGINS" ]]; then
  # Atomic replace (new inode) so rebuilding while D2R/Proton is running never corrupts its mmap'd DLL
  cp "$ROOT/build/d2rl-stash-dropdown.dll" "$D2R_PLUGINS/d2rl-stash-dropdown.dll.new"
  mv -f "$D2R_PLUGINS/d2rl-stash-dropdown.dll.new" "$D2R_PLUGINS/d2rl-stash-dropdown.dll"
  ls -lh "$D2R_PLUGINS/d2rl-stash-dropdown.dll"
  echo "Installed to $D2R_PLUGINS/d2rl-stash-dropdown.dll"
fi
