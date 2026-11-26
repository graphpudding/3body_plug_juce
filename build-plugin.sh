#!/usr/bin/env bash
# Сборка 3Body Pad и 3Body MIDI (VST3 + Standalone) и тестов ядра.
#   ./build-plugin.sh [Release|Debug]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
JUCE_DIR="${JUCE_DIR:-$HOME/JUCE}"
BUILD_TYPE="${1:-Release}"
BUILD_DIR="$SCRIPT_DIR/plugin/build"

echo "=== Building 3Body Pad + 3Body MIDI ==="
echo "JUCE_DIR: $JUCE_DIR"
echo "Build type: $BUILD_TYPE"

CMAKE_EXTRA=()
if [[ "$(uname -s)" == "Darwin" ]]; then
  CMAKE_EXTRA+=(-DCMAKE_OSX_ARCHITECTURES=arm64)
fi

cmake -S "$SCRIPT_DIR/plugin" -B "$BUILD_DIR" \
  -DJUCE_DIR="$JUCE_DIR" \
  -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
  "${CMAKE_EXTRA[@]}"

# JUCE копирует .vst3 в ~/.vst3 сам (COPY_PLUGIN_AFTER_BUILD).
cmake --build "$BUILD_DIR" --config "$BUILD_TYPE" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)"

echo ""
echo "--- Core tests ---"
"$BUILD_DIR/core_tests"
"$BUILD_DIR/midi_tests"

if [[ "$(uname -s)" == "Linux" ]]; then
  while IFS= read -r SO; do
    MAX_GLIBC=$(objdump -T "$SO" | grep -o 'GLIBC_2\.[0-9]*' | sort -uV | tail -1)
    echo "$(basename "$SO"): max glibc $MAX_GLIBC (Bitwig Flatpak needs <= GLIBC_2.42)"
  done < <(find "$BUILD_DIR" \( -path "*VST3*" -name "*.so" \) -o -name "*.clap" -type f)
fi

echo ""
echo "=== Done ==="
