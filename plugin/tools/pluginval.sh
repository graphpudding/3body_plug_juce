#!/usr/bin/env bash
# pluginval для ThreeBody MIDI — локально, на невидимом дисплее (Xvfb): окна редактора не появляются
# на рабочем экране. Vulkan — программный (lavapipe): Xvfb не умеет показывать кадры GPU-драйверов.
#
#   plugin/tools/pluginval.sh [VST3] [strictness=10] [extra pluginval args...]
#
# VST3 по умолчанию — build-3d. Лицензионная сборка: build-dev-licensed/.../ThreeBody MIDI.vst3;
# без лицензии — с чистым профилем: HOME=$(mktemp -d) plugin/tools/pluginval.sh ...
# pluginval: ~/tools/pluginval/pluginval или переменная PLUGINVAL. Валидатор VST3 SDK (Steinberg) — если собран:
# ~/tools/vst3sdk/build/bin/Release/validator или переменная VST3_VALIDATOR (docs/TEST_FINDINGS.md).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
plugin=${1:-"$root/build-3d/ThreeBodyMidi_artefacts/Release/VST3/ThreeBody MIDI.vst3"}
level=${2:-10}
shift $(( $# > 2 ? 2 : $# ))
home=$(getent passwd "$(id -un)" | cut -d: -f6)
val=${VST3_VALIDATOR:-$home/tools/vst3sdk/build/bin/Release/validator}
pv=${PLUGINVAL:-$home/tools/pluginval/pluginval}
lvp=/usr/share/vulkan/icd.d/lvp_icd.json
[[ -f $lvp ]] && export VK_ICD_FILENAMES=$lvp
unset WAYLAND_DISPLAY
status=0
xvfb-run -a -s "-screen 0 1920x1080x24" \
    "$pv" --strictness-level "$level" --validate-in-process --timeout-ms 600000 "$@" "$plugin" || status=$?
# Валидатор отдельно: pluginval (--vst3validator) передаёт ему .so внутри бандла, а новый SDK ждёт сам бандл.
if [[ -x $val ]]; then
    echo "== VST3 SDK validator"
    xvfb-run -a -s "-screen 0 1920x1080x24" "$val" "$plugin" || status=$?
else
    echo "(VST3 SDK validator not found: $val)"
fi
exit $status
