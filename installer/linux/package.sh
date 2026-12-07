#!/usr/bin/env bash
# Packs the Linux plugin of 3Body MIDI into a tarball with an install script.
#
#   installer/linux/package.sh <ThreeBody MIDI.vst3> <version> <output dir>
set -euo pipefail

vst3=$1
version=$2
out_dir=$3

name=3BodyMIDI-$version-Linux
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

stage="$work/$name"
mkdir -p "$stage" "$out_dir"

cp -R "$vst3" "$stage/"
cp "$(dirname "$0")/install.sh" "$stage/"
chmod +x "$stage/install.sh"

tar -C "$work" -czf "$out_dir/$name.tar.gz" "$name"
