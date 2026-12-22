# Фикстуры состояния

`v031_*.bin` — состояния (`getStateInformation`), записанные релизной сборкой **0.3.1** (ветка `main`,
c9262ac, Filament + встроенный звук, как в CI). `midi_processor_tests` (`testOldProjects`) открывает их
текущей версией и сравнивает MIDI с той же сценой, собранной заново.

Как записать заново (или добавить фикстуры следующей версии):

```bash
git worktree add /tmp/v031 main
cp plugin/tests/fixtures/make_fixtures.cpp /tmp/v031/plugin/tests/
# в /tmp/v031/plugin/CMakeLists.txt — цель make_fixtures, как midi_processor_tests (линкуется с ThreeBodyMidi)
CC=clang CXX=clang++ cmake -S /tmp/v031/plugin -B /tmp/v031/plugin/build -DCMAKE_BUILD_TYPE=Release \
    -DCOPY_AFTER_BUILD=OFF -DTHREEBODY_FILAMENT=ON -DTHREEBODY_REQUIRE_SOUND=ON
cmake --build /tmp/v031/plugin/build -j --target make_fixtures
/tmp/v031/plugin/build/make_fixtures plugin/tests/fixtures
```

`make_fixtures.cpp` здесь не компилируется — это исходник генератора для старой версии.
