#!/bin/bash
# Dev-цикл (macOS): собрать 3D-плагин в живом режиме, запустить Standalone и дальше следить за исходниками —
# при правке кода пересобрать изменённое и перезапустить приложение. Настройки вида — в <репозиторий>/live/live.json:
# плагин перечитывает файл на ходу, пересборка для них не нужна (см. ui3d/Celestial.h, «живой режим»).
#
#   bash plugin/tools/dev-loop.sh          — Standalone
#   bash plugin/tools/dev-loop.sh --vst3   — ещё и VST3 (копируется в ~/Library/Audio/Plug-Ins/VST3)
#
# Результат каждой сборки — в live/build.json и live/build.log. Остановить: Ctrl+C.

set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="$ROOT/plugin/build-3d"
LIVE="$ROOT/live"
APP="$BUILD/ThreeBodyMidi_artefacts/Release/Standalone/ThreeBody MIDI.app"
ASSETS="${THREEBODY_ASSETS:-$ROOT/../materials/celestial_asset_library}"
TARGETS="ThreeBodyMidi_Standalone"
[ "${1:-}" = "--vst3" ] && TARGETS="$TARGETS ThreeBodyMidi_VST3"
STAMP="$LIVE/.build-stamp"

mkdir -p "$LIVE"
cd "$ROOT" || exit 1

build() {
    local t0=$SECONDS
    touch "$STAMP"
    # shellcheck disable=SC2086
    cmake --build "$BUILD" --target $TARGETS -j 2>&1 | tee "$LIVE/build.log"
    local rc=${PIPESTATUS[0]}
    printf '{"ok": %s, "seconds": %d, "at": "%s"}\n' "$([ "$rc" = 0 ] && echo true || echo false)" \
        "$((SECONDS - t0))" "$(date '+%Y-%m-%d %H:%M:%S')" > "$LIVE/build.json"
    return "$rc"
}

quit_app() {
    pgrep -x "ThreeBody MIDI" > /dev/null || return 0
    osascript -e 'quit app "ThreeBody MIDI"' > /dev/null 2>&1
    for _ in $(seq 1 25); do
        pgrep -x "ThreeBody MIDI" > /dev/null || return 0
        sleep 0.2
    done
    pkill -x "ThreeBody MIDI"
    sleep 0.5
}

launch() {
    if [ -f "$ASSETS/documentation/asset_manifest.json" ]; then
        THREEBODY_ASSETS="$ASSETS" open "$APP"
    else
        open "$APP"
    fi
}

echo "== configure (live folder: $LIVE)"
CC=clang CXX=clang++ cmake -S plugin -B "$BUILD" -DTHREEBODY_FILAMENT=ON -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DTHREEBODY_LIVE_DIR="$LIVE" > "$LIVE/configure.log" 2>&1 \
    || { echo "configure failed, see $LIVE/configure.log"; tail -20 "$LIVE/configure.log"; exit 1; }

echo "== build"
if build; then
    quit_app
    launch
else
    echo "== BUILD FAILED (see live/build.log) — fix the code, the loop keeps watching"
fi

echo "== watching plugin/src (Ctrl+C to stop)"
while true; do
    sleep 1
    changed="$(find plugin/src plugin/CMakeLists.txt -type f -newer "$STAMP" 2> /dev/null | head -5)"
    [ -z "$changed" ] && continue
    sleep 1 # дать дописать остальные файлы правки
    echo "== changed: $(echo "$changed" | tr '\n' ' ')"
    if build; then
        quit_app
        launch
        echo "== restarted ($(date '+%H:%M:%S'))"
    else
        echo "== BUILD FAILED (see live/build.log) — the running app is left as is"
    fi
done
