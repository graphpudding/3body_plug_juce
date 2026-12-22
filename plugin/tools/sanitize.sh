#!/usr/bin/env bash
# Тесты ThreeBody MIDI под санитайзером — локально (docs/TEST_FINDINGS.md). Без окон.
#
#   plugin/tools/sanitize.sh address|thread|realtime [test...]
#
# Сборка — plugin/build-san-<вид>/ (Debug-информация, Release-оптимизация). Отчёты — build-san-<вид>/reports/.
# Ошибки не останавливают прогон: собирается всё, что найдено.
set -euo pipefail
kind=${1:?address, thread or realtime}; shift || true
root=$(cd "$(dirname "$0")/.." && pwd)
build="$root/build-san-$kind"
tests=("$@"); [[ ${#tests[@]} -gt 0 ]] || tests=(core_tests midi_tests midi_processor_tests)
export CC="${CC:-clang}" CXX="${CXX:-clang++}"
cmake -S "$root" -B "$build" -Wno-dev -DCMAKE_BUILD_TYPE=RelWithDebInfo -DTHREEBODY_SANITIZE="$kind" -DTHREEBODY_REQUIRE_SOUND=ON >/dev/null
cmake --build "$build" -j"$(nproc)" --target "${tests[@]}"
mkdir -p "$build/reports"
export ASAN_OPTIONS="halt_on_error=0:detect_leaks=1:log_path=$build/reports/asan"
export UBSAN_OPTIONS="halt_on_error=0:print_stacktrace=1:log_path=$build/reports/ubsan"
export TSAN_OPTIONS="halt_on_error=0:second_deadlock_stack=1:log_path=$build/reports/tsan"
export RTSAN_OPTIONS="halt_on_error=0:suppress_equal_stacks=1:log_path=$build/reports/rtsan"
status=0
for t in "${tests[@]}"; do
    echo "== $t ($kind)"
    rc=0; "$build/$t" > "$build/reports/$t.out" 2>&1 || rc=$?
    [[ $rc -eq 0 ]] || { status=1; echo "   exit $rc (see reports/$t.out)"; }
    tail -1 "$build/reports/$t.out"
done
echo "reports: $build/reports"
ls "$build/reports"
exit $status
