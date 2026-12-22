#!/usr/bin/env bash
# pluginval для ThreeBody MIDI — локально, на невидимом дисплее (Xvfb): окна редактора не появляются
# на рабочем экране. Vulkan — программный (lavapipe): Xvfb не умеет показывать кадры GPU-драйверов.
#
#   plugin/tools/pluginval.sh [VST3] [strictness=10] [extra pluginval args...]
#
# VST3 по умолчанию — build-3d. Лицензионная сборка: build-dev-licensed/.../ThreeBody MIDI.vst3;
# без лицензии — с чистым профилем: HOME=$(mktemp -d) plugin/tools/pluginval.sh ...
# pluginval: ~/tools/pluginval/pluginval или переменная PLUGINVAL.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
plugin=${1:-"$root/build-3d/ThreeBodyMidi_artefacts/Release/VST3/ThreeBody MIDI.vst3"}
level=${2:-10}
shift $(( $# > 2 ? 2 : $# ))
pv=${PLUGINVAL:-$HOME/tools/pluginval/pluginval}
[[ -x $pv ]] || pv=$(getent passwd "$(id -un)" | cut -d: -f6)/tools/pluginval/pluginval # HOME подменён
lvp=/usr/share/vulkan/icd.d/lvp_icd.json
[[ -f $lvp ]] && export VK_ICD_FILENAMES=$lvp
unset WAYLAND_DISPLAY
exec xvfb-run -a -s "-screen 0 1920x1080x24" \
    "$pv" --strictness-level "$level" --validate-in-process --timeout-ms 600000 "$@" "$plugin"
