#!/usr/bin/env bash
# Build MiniSkytrip with the devkitPro toolchain.
# Usage: DEVKITPRO=/opt/devkitpro ./build3dsx.sh

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
export PATH="$DEVKITPRO/devkitARM/bin:$DEVKITPRO/tools/bin:$PATH"

if [[ ! -x "$DEVKITPRO/devkitARM/bin/arm-none-eabi-g++" ]]; then
    echo "error: devkitARM not found under $DEVKITPRO" >&2
    echo "Install devkitARM, libctru, citro3d and libpng, or set DEVKITPRO." >&2
    exit 1
fi

if ! command -v make >/dev/null 2>&1; then
    echo "error: 'make' is required to build this project" >&2
    exit 1
fi

echo "Building MiniSkytrip with make..."
make -B

if [[ ! -s MiniSkytrip.3dsx ]]; then
    echo "error: build finished without producing MiniSkytrip.3dsx" >&2
    exit 1
fi

echo
echo "Build complete: $SCRIPT_DIR/MiniSkytrip.3dsx"
