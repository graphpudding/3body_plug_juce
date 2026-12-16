#!/usr/bin/env bash
# A DEVELOPMENT build of ThreeBody MIDI with activation, for the local No-Mirage Music site and
# API (`pnpm dev` in the site's repository): locked until activated there, licenses checked with
# that computer's kdev key. Never ship it: it trusts the local key.
#
#   installer/linux/dev-licensed.sh <no-mirage-music-website dir> [output dir]
#
# Builds into plugin/build-dev-licensed/ (build-3d/ and ~/.vst3 are left alone) and packs
# 3BodyMIDI-<version>-dev-Linux.tar.gz like package.sh does.
set -euo pipefail

site=$(cd "$1" && pwd)
out_dir=${2:-"$site/apps/api/.dev-builds"}
root=$(cd "$(dirname "$0")/../.." && pwd)
build="$root/plugin/build-dev-licensed"
key="$site/apps/api/keys/kdev.pub.hex"

if [[ ! -f $key ]]; then
    echo "No $key: start the API once (pnpm dev in $site) so it makes its key." >&2
    exit 1
fi

# Filament is built with clang + libc++, so is the plugin (see build-plugin.sh).
export CC="${CC:-clang}" CXX="${CXX:-clang++}"

cmake -S "$root/plugin" -B "$build" -Wno-dev \
    -DJUCE_DIR="${JUCE_DIR:-$HOME/JUCE}" \
    -DFILAMENT_DIR="${FILAMENT_DIR:-$HOME/filament-dl/filament}" \
    -DTHREEBODY_REQUIRE_SOUND=ON \
    -DCMAKE_BUILD_TYPE=Release \
    -DCOPY_AFTER_BUILD=OFF \
    -DTHREEBODY_LICENSING=ON \
    -DNEXORA_LICENSING_DIR="$site/packages/licensing/cpp" \
    -DNEXORA_DEV_BUILD=ON \
    -DNEXORA_EXTRA_KID=kdev \
    -DNEXORA_EXTRA_PUBKEY_FILE="$key" \
    -DNEXORA_API_BASE="${NEXORA_API_BASE:-http://localhost:3038/api/v1}" \
    -DNEXORA_SITE_URL="${NEXORA_SITE_URL:-http://localhost:5180}"
cmake --build "$build" --config Release -j"$(nproc)" --target ThreeBodyMidi_VST3 ThreeBodyMidi_Standalone

version=$(sed -n 's/^project(ThreeBodyPad VERSION \([0-9.]*\)).*/\1/p' "$root/plugin/CMakeLists.txt")
bash "$root/installer/linux/package.sh" "$build/ThreeBodyMidi_artefacts/Release/VST3/ThreeBody MIDI.vst3" "$version-dev" "$out_dir"
echo "Packed: $out_dir/3BodyMIDI-$version-dev-Linux.tar.gz"
