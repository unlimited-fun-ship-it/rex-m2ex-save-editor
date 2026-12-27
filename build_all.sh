#!/usr/bin/env bash
# Build the standalone save editor for Linux (CMake) and optionally Windows
# (mingw-w64 cross-compile). No external library is used apart from the system
# ws2_32 socket library for the Windows build.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)

echo "== Linux (CMake Release) =="
cmake -S "$here" -B "$here/build-release" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$here/build-release" --parallel
linux_bin="$here/build-release/save_editor_gui"
[ -x "$linux_bin" ] || { echo "missing $linux_bin" >&2; exit 1; }

echo "== Windows (mingw-w64) =="
if ! command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    echo "x86_64-w64-mingw32-g++ not found; skipping Windows build" >&2
else
    # shellcheck disable=SC2206
    srcs=( "$here"/*.cpp )
    x86_64-w64-mingw32-g++ -std=c++17 -O2 -DSAVEDIT_HAS_WORLD_REX_EDIT=1 \
        -o "$here/build-release/save_editor_gui.exe" \
        "${srcs[@]}" -lws2_32 -static-libgcc -static-libstdc++
    echo "windows: $here/build-release/save_editor_gui.exe"
fi
