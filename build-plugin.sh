#!/usr/bin/env bash
# Сборка ThreeBody MIDI (3D-сцена на Filament) и 3Body Pad: VST3 + Standalone, затем тесты.
#   ./build-plugin.sh [Release|Debug]
# Filament — в ~/filament-dl/filament (или FILAMENT_DIR=...), JUCE — в ~/JUCE (или JUCE_DIR=...); см. README.md.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
JUCE_DIR="${JUCE_DIR:-$HOME/JUCE}"
FILAMENT_DIR="${FILAMENT_DIR:-$HOME/filament-dl/filament}"
BUILD_TYPE="${1:-Release}"
BUILD_DIR="$SCRIPT_DIR/plugin/build-3d"

# Готовый Filament собран clang + libc++ — и плагин тоже.
export CC="${CC:-clang}" CXX="${CXX:-clang++}"

echo "=== Building ThreeBody MIDI + 3Body Pad ==="
echo "JUCE_DIR: $JUCE_DIR"
echo "FILAMENT_DIR: $FILAMENT_DIR"
echo "Build type: $BUILD_TYPE"

CMAKE_EXTRA=()
if [[ "$(uname -s)" == "Darwin" ]]; then
  CMAKE_EXTRA+=(-DCMAKE_OSX_ARCHITECTURES=arm64)
fi

cmake -S "$SCRIPT_DIR/plugin" -B "$BUILD_DIR" \
  -DJUCE_DIR="$JUCE_DIR" \
  -DFILAMENT_DIR="$FILAMENT_DIR" \
  -DTHREEBODY_REQUIRE_SOUND=ON \
  -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
  ${CMAKE_EXTRA[@]+"${CMAKE_EXTRA[@]}"}

# JUCE копирует .vst3 в ~/.vst3 сам (COPY_PLUGIN_AFTER_BUILD).
cmake --build "$BUILD_DIR" --config "$BUILD_TYPE" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)"

echo ""
echo "--- Tests ---"
for t in core_tests midi_tests processor_tests midi_processor_tests; do
  echo "== $t"
  "$BUILD_DIR/$t"
done

if [[ "$(uname -s)" == "Linux" ]]; then
  while IFS= read -r SO; do
    MAX_GLIBC=$(objdump -T "$SO" | grep -o 'GLIBC_2\.[0-9]*' | sort -uV | tail -1)
    echo "$(basename "$SO"): max glibc $MAX_GLIBC (Bitwig Flatpak needs <= GLIBC_2.42)"
  done < <(find "$BUILD_DIR" -path "*_artefacts/$BUILD_TYPE/VST3/*" -name "*.so")
fi

echo ""
echo "=== Done ==="
