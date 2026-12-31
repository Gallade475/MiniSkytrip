#!/usr/bin/env bash
# Host-side checks for logic that does not need devkitARM.
# Requirements: g++ (step 3 also needs libpng; set PNG_CFLAGS/PNG_LIBS to
# override pkg-config).

set -euo pipefail

# ROOT is the project folder (tests/..); OUT holds all build products outside
# the project; CXX can be overridden with the CXX environment variable.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${TMPDIR:-/tmp}/miniskytrip-host-tests"
CXX="${CXX:-g++}"

mkdir -p "$OUT"
cd "$ROOT"

echo "[1/3] Menu and flight-control simulation..."
"$CXX" -std=gnu++11 -Wall -Wextra -Werror -Isource -Itests/host \
    -c source/game.cpp -o "$OUT/game.o"
"$CXX" -std=gnu++11 -Wall -Wextra -Werror -Isource -Itests/host \
    -c source/collision.cpp -o "$OUT/collision.o"
"$CXX" -std=gnu++11 -Wall -Wextra -Werror -Isource -Itests/host \
    tests/host/sim.cpp "$OUT/game.o" "$OUT/collision.o" -lm -o "$OUT/sim"
"$OUT/sim"

echo "[2/3] Character animation + skinning math (converted JSON / SKN1 files)..."
if [[ -f source/anim.h && -f source/skin.h && -f skytrip/anim/latios.json && -f models/latios.skin ]]; then
    "$CXX" -std=gnu++11 -Wall -Wextra -Werror -Isource -Itests/host \
        tests/host/char_test.cpp -lm -o "$OUT/char_test"
    "$OUT/char_test"
else
    echo "SKIPPED: converted character assets not present."
fi

echo "[3/3] Asset loaders (BCSTM parser, OBJ loader, PNG textures)..."
# Needs libpng development files and the generated shader header from a real
# build (build/vshader_shbin.h); skipped otherwise.
png_ok=0
if [[ -n "${PNG_CFLAGS:-}" && -n "${PNG_LIBS:-}" ]]; then
    png_ok=1
elif command -v pkg-config >/dev/null 2>&1 && pkg-config --exists libpng; then
    PNG_CFLAGS="$(pkg-config --cflags libpng)"
    PNG_LIBS="$(pkg-config --libs libpng)"
    png_ok=1
fi
if [[ "$png_ok" == 1 && -f build/vshader_shbin.h ]]; then
# shellcheck disable=SC2086
"$CXX" -std=gnu++11 -Wall -Wextra -Werror -Isource -Itests/host -Ibuild \
    $PNG_CFLAGS tests/host/asset_test.cpp tests/host/asset_stubs.cpp \
    source/collision.cpp $PNG_LIBS -lm -o "$OUT/asset_test"
"$OUT/asset_test"
else
    echo "SKIPPED: needs libpng development files and build/vshader_shbin.h (run the devkitARM build first)."
fi

echo "All host tests passed."
