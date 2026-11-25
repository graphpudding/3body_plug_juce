#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
JUCE_DIR="${JUCE_DIR:-$HOME/JUCE}"
BUILD_TYPE="${1:-Release}"
WEB_DIR="$SCRIPT_DIR/plugin/web"

echo "=== Building 3Body Synth Plugin ==="
echo "JUCE_DIR: $JUCE_DIR"
echo "Build type: $BUILD_TYPE"
echo ""

# 1. Build web UI into plugin/web
echo "--- Building web UI ---"
cd "$SCRIPT_DIR"
pnpm install --frozen-lockfile --silent 2>/dev/null || pnpm install --silent
BUILD_TARGET=plugin pnpm exec vite build

# 2. Configure & build C++ plugin
echo ""
echo "--- Configuring CMake ---"
CMAKE_EXTRA=""
if [[ "$(uname -s)" == "Darwin" ]]; then
  CMAKE_EXTRA="-DCMAKE_OSX_ARCHITECTURES=arm64"
fi

cmake -S plugin -B plugin/build \
  -DJUCE_DIR="$JUCE_DIR" \
  -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
  $CMAKE_EXTRA

echo ""
echo "--- Building plugin ---"
cmake --build plugin/build --config "$BUILD_TYPE" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)"

# 3. Bundle web assets into every copy of the plugin (loose files served by the
#    resource provider). JUCE auto-installs the .vst3 to ~/.vst3 DURING the build,
#    before this step, so we must copy the web assets into that copy too — and
#    next to the Standalone binary.
echo ""
echo "--- Bundling web assets ---"

bundle_web_into_vst3() {
  local vst3="$1"
  [[ -z "$vst3" || ! -d "$vst3" ]] && return 0
  rm -rf "$vst3/Contents/web"
  cp -R "$WEB_DIR" "$vst3/Contents/web"
  if [[ "$(uname -s)" == "Darwin" ]]; then
    codesign --force --deep --sign - "$vst3"
  fi
  echo "  web → $vst3"
}

# build-dir bundle
BUILD_VST3=$(find "$SCRIPT_DIR/plugin/build" -type d -name "*.vst3" | head -1)
if [[ -z "$BUILD_VST3" ]]; then
  echo "ERROR: Could not find .vst3 bundle"
  exit 1
fi
bundle_web_into_vst3 "$BUILD_VST3"

# system-installed copy (JUCE COPY_PLUGIN_AFTER_BUILD → ~/.vst3 on Linux)
bundle_web_into_vst3 "$HOME/.vst3/$(basename "$BUILD_VST3")"

# Standalone: web next to the executable (getWebRootDirectory checks sibling)
STANDALONE=$(find "$SCRIPT_DIR/plugin/build" -type f -name "3Body Synth" -path "*Standalone*" | head -1)
if [[ -n "$STANDALONE" ]]; then
  STANDALONE_DIR="$(dirname "$STANDALONE")"
  rm -rf "$STANDALONE_DIR/web"
  cp -R "$WEB_DIR" "$STANDALONE_DIR/web"
  echo "  web → $STANDALONE_DIR/web"
fi

echo ""
echo "=== Done ==="
