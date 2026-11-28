#!/usr/bin/env bash
# Installs 3Body MIDI for the current user:
#   VST3 -> ~/.vst3   (Bitwig, Reaper, Ardour)
#   CLAP -> ~/.clap   (Bitwig, Reaper)
#
# ./install.sh            install
# ./install.sh --remove   uninstall
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
vst3="$HOME/.vst3/3Body MIDI.vst3"
clap="$HOME/.clap/3Body MIDI CLAP.clap"

if [[ ${1:-} == --remove ]]; then
    rm -rf "$vst3" "$clap"
    echo "3Body MIDI removed."
    exit 0
fi

mkdir -p "$HOME/.vst3" "$HOME/.clap"
rm -rf "$vst3" "$clap"
cp -R "$here/3Body MIDI.vst3" "$vst3"
cp "$here/3Body MIDI CLAP.clap" "$clap"

echo "Installed:"
echo "  $vst3"
echo "  $clap"
echo "Restart your DAW and rescan plugins."
