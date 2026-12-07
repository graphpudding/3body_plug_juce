#!/usr/bin/env bash
# Installs ThreeBody MIDI for the current user:
#   VST3 -> ~/.vst3   (Bitwig, Reaper, Ardour)
# What older versions installed under the name "3Body MIDI" (VST3 and CLAP) is removed.
#
# ./install.sh            install
# ./install.sh --remove   uninstall
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
vst3="$HOME/.vst3/ThreeBody MIDI.vst3"
old_vst3="$HOME/.vst3/3Body MIDI.vst3"
clap="$HOME/.clap/3Body MIDI CLAP.clap"

if [[ ${1:-} == --remove ]]; then
    rm -rf "$vst3" "$old_vst3" "$clap"
    echo "ThreeBody MIDI removed."
    exit 0
fi

mkdir -p "$HOME/.vst3"
rm -rf "$vst3" "$old_vst3" "$clap"
cp -R "$here/ThreeBody MIDI.vst3" "$vst3"

echo "Installed:"
echo "  $vst3"
echo "Restart your DAW and rescan plugins."
