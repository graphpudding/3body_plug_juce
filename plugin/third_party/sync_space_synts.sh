#!/usr/bin/env bash
# Копия синтов Space Synts для встроенного звука 3Body MIDI 3D (временные синты: CI их иначе не видит —
# у space_synts нет своего репозитория на GitHub). Обновить копию после правок в space_synts:
#
#   plugin/third_party/sync_space_synts.sh [путь/к/space_synts]   (по умолчанию — папка рядом с 3Body)
#
# Берутся только файлы, отслеживаемые git (без сборок), и только то, что нужно embed/CMakeLists.txt.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
src="${1:-$here/../../../space_synts}"
src="$(cd "$src" && pwd)"
dst="$here/space_synts"

dirs=(embed core/dsp/include core/plugin/include
      synths/space_noise/dsp/include synths/space_noise/src synths/space_noise/embed
      synths/space_va/dsp/include synths/space_va/src synths/space_va/embed)

rm -rf "$dst"
mkdir -p "$dst"
cd "$src"
git ls-files "${dirs[@]}" docs/EMBEDDING.md \
  | grep -v '/PluginProcessor\.\(h\|cpp\)$' \
  | while read -r f; do mkdir -p "$dst/$(dirname "$f")"; cp "$f" "$dst/$f"; done
echo "space_synts $(git rev-parse --short HEAD)$(git diff --quiet || echo ' + local changes')" > "$dst/VERSION"
echo "copied from $src: $(cat "$dst/VERSION")"
