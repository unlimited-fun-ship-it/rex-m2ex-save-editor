#!/usr/bin/env bash
# Build the standalone save editor for Linux (CMake) and optionally Windows
# (mingw-w64 cross-compile). No external library is used apart from the system
# ws2_32 socket library for the Windows build.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
root=$(cd -- "$here/.." && pwd -P)

echo "== Linux (CMake Release) =="
cmake -S "$root" -B "$root/build-release" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$root/build-release" --parallel
linux_bin="$root/build-release/save_editor_gui"
[ -x "$linux_bin" ] || { echo "missing $linux_bin" >&2; exit 1; }

echo "== Windows (mingw-w64) =="
if ! command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    echo "x86_64-w64-mingw32-g++ not found; skipping Windows build" >&2
else
    # shellcheck disable=SC2206
    srcs=( "$root"/src/*/*.cpp )
    includes=(
        -I"$root/src/app" -I"$root/src/core" -I"$root/src/campaign"
        -I"$root/src/rex" -I"$root/src/read" -I"$root/src/inspect"
    )
    x86_64-w64-mingw32-g++ -std=c++17 -O2 -DSAVEDIT_HAS_WORLD_REX_EDIT=1 \
        -o "$root/build-release/save_editor_gui.exe" \
        "${includes[@]}" "${srcs[@]}" -lws2_32 -static-libgcc -static-libstdc++
    echo "windows: $root/build-release/save_editor_gui.exe"
fi
