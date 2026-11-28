#!/usr/bin/env bash
# Packs the Linux plugins of 3Body MIDI into a tarball with an install script.
#
#   installer/linux/package.sh <3Body MIDI.vst3> <3Body MIDI CLAP.clap> <version> <output dir>
set -euo pipefail

vst3=$1
clap=$2
version=$3
out_dir=$4

name=3BodyMIDI-$version-Linux
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

stage="$work/$name"
mkdir -p "$stage" "$out_dir"

cp -R "$vst3" "$stage/"
cp "$clap" "$stage/"
cp "$(dirname "$0")/install.sh" "$stage/"
chmod +x "$stage/install.sh"

tar -C "$work" -czf "$out_dir/$name.tar.gz" "$name"
