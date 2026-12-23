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
  echo "Error: Set SDK in build.local.env" >&2
  exit 1
fi

WINDRES="${MINGW:+$MINGW/}x86_64-w64-mingw32-windres"
CXX="${MINGW:+$MINGW/}x86_64-w64-mingw32-clang++"

mkdir -p "$ROOT/build"

"$WINDRES" \
  -I"$SDK/include" \
  "$ROOT/src/walk_only_left_click.rc" \
  -O coff -o "$ROOT/build/walk_only_left_click.res"

"$CXX" \
  -std=c++20 -O2 -Wall -Wextra -shared \
  -static-libgcc -static-libstdc++ \
  -I"$SDK/include" \
  "$ROOT/src/walk_only_left_click.cpp" \
  "$ROOT/build/walk_only_left_click.res" \
  -o "$ROOT/build/d2rl-walk-only-left-click.dll"

echo "Built $ROOT/build/d2rl-walk-only-left-click.dll"

if [[ -n "$D2R_PLUGINS" ]]; then
  # Remove temporary probe if still installed
  rm -f "$D2R_PLUGINS/d2rl-walk-probe.dll"

  # Atomic replace (new inode) so Proton never crashes on exit
  cp "$ROOT/build/d2rl-walk-only-left-click.dll" "$D2R_PLUGINS/d2rl-walk-only-left-click.dll.new"
  mv -f "$D2R_PLUGINS/d2rl-walk-only-left-click.dll.new" "$D2R_PLUGINS/d2rl-walk-only-left-click.dll"
  ls -lh "$D2R_PLUGINS/d2rl-walk-only-left-click.dll"
  echo "Installed to $D2R_PLUGINS/d2rl-walk-only-left-click.dll"
fi
