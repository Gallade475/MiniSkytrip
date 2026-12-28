#!/bin/bash
# Pokemon Soaring 3DS Demo - Build Script
# This script compiles the project and packages it into a .3dsx file

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

echo "=========================================="
echo "Pokemon Soaring 3DS Demo - Build Script"
echo "=========================================="

# Clean previous build artifacts
echo "[1/5] Cleaning previous build artifacts..."
rm -rf build/
rm -f PokemonSoaring.3dsx PokemonSoaring.elf PokemonSoaring.smdh

# Create build directory
mkdir -p build

# Compile PICA200 Vertex Shader
echo "[2/5] Compiling PICA200 Vertex Shader..."
picasso -o build/vshader.shbin gfx/vshader.pica

# Generate shader binary object
echo "[3/5] Generating shader binary object..."
bin2o build/vshader.shbin build/vshader.shbin.o

# Compile C++ source
echo "[4/5] Compiling C++ source..."
g++ -g -Wall -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp \
    -Iinclude -I/opt/devkitpro/libctru/include \
    -c source/main.cpp -o build/main.o

# Link ELF
echo "[5/5] Linking ELF and packaging 3DSX..."
arm-none-eabi-g++ -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp \
    -specs=3dsx.specs \
    -L/opt/devkitpro/libctru/lib \
    -lcitro3d -lctru -lm \
    build/main.o build/vshader.shbin.o \
    -o build/PokemonSoaring.elf

# Package into 3DSX
3dsxtool build/PokemonSoaring.elf PokemonSoaring.3dsx

echo ""
echo "=========================================="
echo "Build Complete!"
echo "=========================================="
echo "Output files:"
echo "  - build/PokemonSoaring.elf"
echo "  - PokemonSoaring.3dsx"
echo ""
echo "To run on Citra emulator:"
echo "  citra-qt.AppImage PokemonSoaring.3dsx"
echo "=========================================="
