cmake_minimum_required(VERSION 3.22)

project(ThreeBodyPad VERSION 0.3.1)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── 3D-сцена 3Body MIDI на Filament (основная сборка, CI — на всех трёх платформах) ──────────
# Готовый Filament: Linux — clang + libc++ (C++20), поэтому и весь плагин на Linux — clang + libc++
# (libc++ — статически, наружу не торчит: у пользователя его нет, у DAW может быть свой); macOS —
# Apple Clang; Windows — MSVC со статическим рантаймом (lib/x86_64/mt). Без THREEBODY_FILAMENT —
# прежняя 2D-сборка (GCC можно), только для локальной отладки.
#   CC=clang CXX=clang++ cmake -B build-3d -DTHREEBODY_FILAMENT=ON
#   cmake --build build-3d --target ThreeBodyMidi_VST3 ThreeBodyMidi_Standalone
option(THREEBODY_FILAMENT "3Body MIDI 3D: scene on Filament (clang + libc++ / MSVC)" OFF)
if(THREEBODY_FILAMENT)
  if(NOT DEFINED FILAMENT_DIR)
    set(FILAMENT_DIR $ENV{HOME}/filament-dl/filament)
  endif()
  if(NOT MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "THREEBODY_FILAMENT needs clang: CC=clang CXX=clang++ cmake ...")
  endif()
  set(CMAKE_CXX_STANDARD 20)
  if(UNIX AND NOT APPLE)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++>)
    add_link_options(-stdlib=libc++ -static-libstdc++ -Wl,--exclude-libs,ALL)
  endif()
endif()

# В исходниках русский текст: MSVC без /utf-8 читает их в локальной кодировке.
if(MSVC)
  add_compile_options(/utf-8)
else()
  # Без слитного умножения-сложения (FMA): Apple Clang на arm64 сливает по умолчанию,
  # и хаотичные системы / точные фигуры трёх тел за минуты расходятся с другими
  # платформами. Без него одна и та же система летит одинаково везде.
  add_compile_options(-ffp-contract=off)
endif()

# Рантайм MSVC — внутри плагина: Visual C++ Redistributable пользователю не нужен.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# On Linux, pin glibc-2.43 math symbols back to older versions so the plugin
# loads on hosts with older glibc (e.g. Bitwig's Flatpak runtime).
# Must be set before add_subdirectory(JUCE) so it also applies to JUCE's code.
if(UNIX AND NOT APPLE)
  add_compile_options(-include ${CMAKE_CURRENT_SOURCE_DIR}/src/glibc_compat.h)
endif()

# JUCE path: override with -DJUCE_DIR=...
if(NOT DEFINED JUCE_DIR)
  set(JUCE_DIR $ENV{HOME}/JUCE)
endif()
add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)

# 3Body MIDI 3D, встроенный звук: свои синты Space VA / Space Noise у пар «извлекатель + поле».
# Синты — копия из space_synts в third_party/space_synts (обновить: third_party/sync_space_synts.sh;
# docs/EMBEDDING.md там). Собрать с живой папкой space_synts: -DSPACE_SYNTS_DIR=...
# THREEBODY_REQUIRE_SOUND (CI) — без синтов не собирать молча, а падать.
option(THREEBODY_REQUIRE_SOUND "3D: fail if the built-in synths (space_synts) are missing" OFF)
if(NOT DEFINED SPACE_SYNTS_DIR)
  set(SPACE_SYNTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/space_synts)
endif()
if(THREEBODY_FILAMENT AND EXISTS ${SPACE_SYNTS_DIR}/embed/CMakeLists.txt)
  add_subdirectory(${SPACE_SYNTS_DIR}/embed ${CMAKE_BINARY_DIR}/space_synts)
  set(THREEBODY_SOUND ON)
  message(STATUS "3Body MIDI 3D: built-in sound (Space VA, Space Noise) from ${SPACE_SYNTS_DIR}")
elseif(THREEBODY_FILAMENT AND THREEBODY_REQUIRE_SOUND)
  message(FATAL_ERROR "3Body MIDI 3D: no built-in synths at ${SPACE_SYNTS_DIR} (THREEBODY_REQUIRE_SOUND)")
endif()

# CLAP (3Body MIDI): clap-juce-extensions, путь: -DCLAP_JUCE_DIR=...
if(NOT DEFINED CLAP_JUCE_DIR)
  set(CLAP_JUCE_DIR $ENV{HOME}/clap-juce-extensions)
endif()
if(EXISTS ${CLAP_JUCE_DIR}/CMakeLists.txt AND NOT THREEBODY_FILAMENT)
  add_subdirectory(${CLAP_JUCE_DIR} ${CMAKE_BINARY_DIR}/clap-juce-extensions EXCLUDE_FROM_ALL)
  set(THREEBODY_CLAP ON)
endif()

option(COPY_AFTER_BUILD "Copy plugin to system VST3 folder after build" ON)
option(THREEBODY_DEV_HOOKS "Debug hooks via env vars (snapshot PNG, paint timing)" OFF)
# Живой режим (dev): плагин держит настройки вида в <папка>/live.json и перечитывает файл на ходу —
# правка в файле сразу видна на сцене (и в DAW). Пусто — как обычно (visuals.json этого компьютера).
set(THREEBODY_LIVE_DIR "" CACHE PATH "Dev: folder with live.json that the plugin re-reads on the fly")

# ── ядро без JUCE: физика, сценарии, музыка, DSP ─────────────────────────────
add_library(threebody_core STATIC
    src/core/Simulation.cpp
    src/core/Scenarios.cpp
    src/core/Music.cpp
    src/core/PadEngine.cpp
    src/core/ModuleChain.cpp
    src/core/ShiftModule.cpp
    src/core/BendModule.cpp
    src/core/MidiVoices.cpp
    src/core/OrbitControl.cpp)
target_include_directories(threebody_core PUBLIC src/core)
set_target_properties(threebody_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE threebody_core)

add_executable(midi_tests tests/midi_tests.cpp)
target_link_libraries(midi_tests PRIVATE threebody_core)

# ── плагин ───────────────────────────────────────────────────────────────────
# Производитель — Nexora Music: имя в DAW, bundle ID com.nexoramusic.*, код Nxmu.
# Bundle ID / CLAP ID / коды — это то, по чему DAW узнаёт плагин: не менять после релиза.
juce_add_plugin(ThreeBodyPad
    COMPANY_NAME "Nexora Music"
    BUNDLE_ID com.nexoramusic.threebody.pad
    PLUGIN_MANUFACTURER_CODE Nxmu
    PLUGIN_CODE Tb3p
    FORMATS VST3 Standalone
    PRODUCT_NAME "3Body Pad"

    IS_SYNTH FALSE
    IS_MIDI_EFFECT FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx

    COPY_PLUGIN_AFTER_BUILD ${COPY_AFTER_BUILD})

juce_generate_juce_header(ThreeBodyPad)

target_sources(ThreeBodyPad
    PRIVATE
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/SceneView.cpp
        src/ui/ControlPanel.cpp
        src/ui/ModuleSettingsPanel.cpp)

target_include_directories(ThreeBodyPad PRIVATE src)

# хуки — только в двух файлах, чтобы переключение не пересобирало JUCE
if(THREEBODY_DEV_HOOKS)
  set_source_files_properties(src/PluginEditor.cpp src/ui/SceneView.cpp
      PROPERTIES COMPILE_DEFINITIONS THREEBODY_DEV_HOOKS=1)
endif()

target_compile_definitions(ThreeBodyPad
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(ThreeBodyPad
    PRIVATE
        threebody_core
        juce::juce_audio_utils
        juce::juce_opengl
    PUBLIC
        juce::juce_recommended_config_flags
        # juce::juce_recommended_lto_flags  # LTO disabled: link-time codegen
        # regenerates fresh libm calls that bypass the per-TU .symver
        # redirect in glibc_compat.h, re-introducing a GLIBC_2.43 requirement.
        juce::juce_recommended_warning_flags)

# headless-тесты процессора (звуковой путь, state) — линкуются с shared code плагина
add_executable(processor_tests tests/processor_tests.cpp)
target_include_directories(processor_tests PRIVATE src
    $<TARGET_PROPERTY:ThreeBodyPad,INCLUDE_DIRECTORIES>)
target_compile_definitions(processor_tests PRIVATE
    $<TARGET_PROPERTY:ThreeBodyPad,COMPILE_DEFINITIONS>)
target_link_libraries(processor_tests PRIVATE ThreeBodyPad)

# ── 3Body MIDI: кольца полей = ноты, подтяжка бендом ±1; аудио не выдаёт ──────
# Две сборки с разными именами, чтобы в Bitwig были видны обе (одинаковое имя
# Bitwig схлопывает и показывает только CLAP):
#   ThreeBodyMidi     — «3Body MIDI», VST3: обычный MIDI (ноты + pitch bend)
#   ThreeBodyMidiClap — «3Body MIDI CLAP», CLAP: подтяжка — note expression Tuning
function(threebody_midi_target TARGET NAME CODE BUNDLE)
  juce_add_plugin(${TARGET}
      COMPANY_NAME "Nexora Music"
      BUNDLE_ID ${BUNDLE}
      PLUGIN_MANUFACTURER_CODE Nxmu
      PLUGIN_CODE ${CODE}
      FORMATS ${ARGN}
      PRODUCT_NAME "${NAME}"

      IS_SYNTH TRUE
      IS_MIDI_EFFECT FALSE
      NEEDS_MIDI_INPUT TRUE
      NEEDS_MIDI_OUTPUT TRUE
      EDITOR_WANTS_KEYBOARD_FOCUS FALSE
      VST3_CATEGORIES Instrument Generator

      COPY_PLUGIN_AFTER_BUILD ${COPY_AFTER_BUILD})

  juce_generate_juce_header(${TARGET})

  target_sources(${TARGET}
      PRIVATE
          src/midi/MidiProcessor.cpp
          src/midi/MidiEditor.cpp
          src/midi/MidiPanel.cpp
          src/ui/SceneView.cpp)

  target_include_directories(${TARGET} PRIVATE src)

  if(THREEBODY_DEV_HOOKS)
    set_source_files_properties(src/midi/MidiEditor.cpp
        PROPERTIES COMPILE_DEFINITIONS THREEBODY_DEV_HOOKS=1)
  endif()

  target_compile_definitions(${TARGET}
      PUBLIC
          JUCE_WEB_BROWSER=0
          JUCE_USE_CURL=0
          JUCE_VST3_CAN_REPLACE_VST2=0
          JUCE_DISPLAY_SPLASH_SCREEN=0)

  target_link_libraries(${TARGET}
      PRIVATE
          threebody_core
          juce::juce_audio_utils
          juce::juce_opengl
      PUBLIC
          juce::juce_recommended_config_flags
          juce::juce_recommended_warning_flags)

  if(THREEBODY_SOUND)
    target_sources(${TARGET} PRIVATE src/midi/SoundBank.cpp)
    target_compile_definitions(${TARGET} PUBLIC THREEBODY_SOUND=1)
    target_link_libraries(${TARGET} PRIVATE SpaceSynts::Noise SpaceSynts::VA)
  endif()

  if(THREEBODY_FILAMENT)
    target_sources(${TARGET} PRIVATE src/ui3d/Scene3D.cpp src/ui3d/Celestial.cpp)
    if(THREEBODY_LIVE_DIR)
      set_source_files_properties(src/ui3d/Celestial.cpp
          PROPERTIES COMPILE_DEFINITIONS "THREEBODY_LIVE_DIR=\"${THREEBODY_LIVE_DIR}\"")
    endif()
    target_compile_definitions(${TARGET} PUBLIC THREEBODY_FILAMENT=1)
    target_include_directories(${TARGET} PRIVATE ${FILAMENT_DIR}/include)
    # готовые библиотеки Filament: macOS — только arm64 (Intel-сборок в релизе нет), Linux — x86_64,
    # Windows — x86_64, статический рантайм MSVC (mt / mtd), как у плагина
    if(APPLE)
      set(_flib ${FILAMENT_DIR}/lib/arm64)
    elseif(WIN32)
      set(_flib ${FILAMENT_DIR}/lib/x86_64/$<IF:$<CONFIG:Debug>,mtd,mt>)
    else()
      set(_flib ${FILAMENT_DIR}/lib/x86_64)
    endif()
    # gltfio — корабли библиотеки Celestial (GLB); до filament и utils: статическая линковка по порядку
    set(_fnames gltfio_core uberarchive ktxreader basis_transcoder image stb dracodec meshoptimizer uberzlib
        filament-iblprefilter filament backend bluegl bluevk filabridge filaflat utils geometry smol-v ibl abseil zstd)
    set(_flibs)
    foreach(n ${_fnames})
      if(WIN32)
        list(APPEND _flibs ${_flib}/${n}.lib)
      else()
        list(APPEND _flibs ${_flib}/lib${n}.a)
      endif()
    endforeach()
    target_link_libraries(${TARGET} PRIVATE Scene3DData ${_flibs})
    if(APPLE)
      target_link_libraries(${TARGET} PRIVATE "-framework Metal" "-framework CoreVideo" "-framework QuartzCore"
                                              "-framework IOSurface" "-framework Cocoa")
    elseif(WIN32)
      target_link_libraries(${TARGET} PRIVATE gdi32 user32 opengl32 shlwapi)
    else()
      target_link_libraries(${TARGET} PRIVATE ${_flib}/libwebgpu_dawn.a X11 dl pthread)
    endif()
  endif()
endfunction()

# Материалы 3D-сцены: matc из того же релиза Filament → вшиты в плагин.
if(THREEBODY_FILAMENT)
  set(S3D_MAT_OUT ${CMAKE_BINARY_DIR}/s3d)
  # бэкенд Filament: macOS — Metal, Linux и Windows — Vulkan (без X и Wayland, безопасно в DAW)
  if(APPLE)
    set(S3D_MAT_API -a metal)
  else()
    set(S3D_MAT_API -a vulkan -a opengl) # OpenGL — только для отладки (THREEBODY_GL=1, Standalone)
  endif()
  set(S3D_MATS)
  foreach(m planet star ring saturnring corona atmo libstar libship glow sky shell notering trail flame softglow sunglow blackhole)
    add_custom_command(OUTPUT ${S3D_MAT_OUT}/${m}.filamat
        COMMAND ${CMAKE_COMMAND} -E make_directory ${S3D_MAT_OUT}
        COMMAND ${FILAMENT_DIR}/bin/matc${CMAKE_EXECUTABLE_SUFFIX} -p desktop ${S3D_MAT_API}
                -o ${S3D_MAT_OUT}/${m}.filamat ${CMAKE_CURRENT_SOURCE_DIR}/src/ui3d/materials/${m}.mat
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui3d/materials/${m}.mat
        VERBATIM)
    list(APPEND S3D_MATS ${S3D_MAT_OUT}/${m}.filamat)
  endforeach()
  # текстуры: Solar System Scope, CC BY 4.0 (assets3d/LICENSE.md)
  file(GLOB S3D_TEXTURES ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/*.jpg ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/*.png)
  # пакет библиотеки Celestial для текущего облика (tools/make_celestial_pack.py; раскладывается в
  # <app data>/3BodyMIDI3D/celestial-<версия> при первом открытии — см. Celestial.cpp)
  file(GLOB S3D_CELESTIAL ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/celestial/*)
  list(APPEND S3D_TEXTURES ${S3D_CELESTIAL})
  # шрифт интерфейса (Quicksand, OFL) — src/ui/Fonts.h
  file(GLOB S3D_FONTS ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/fonts/*.ttf)
  list(APPEND S3D_TEXTURES ${S3D_FONTS})
  # значки барабана тел (камень-астероид — снят с модели библиотеки) — src/midi/BodyDrum.h
  file(GLOB S3D_ICONS ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/icons/*.png)
  list(APPEND S3D_TEXTURES ${S3D_ICONS})
  # заставки инструментов в выборе синта (сгенерированы, 648x276) — src/midi/SynthCorner.h
  file(GLOB S3D_COVERS ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/covers/*.jpg)
  list(APPEND S3D_TEXTURES ${S3D_COVERS})
  # наборы синтов систем, настроенные вручную (Gravity swarm, Butterfly II) — src/midi/MidiProcessor.cpp
  file(GLOB S3D_SOUNDS ${CMAKE_CURRENT_SOURCE_DIR}/assets3d/sounds/*.xml)
  list(APPEND S3D_TEXTURES ${S3D_SOUNDS})
  juce_add_binary_data(Scene3DData HEADER_NAME Scene3DData.h NAMESPACE S3DData SOURCES ${S3D_MATS} ${S3D_TEXTURES})
  set_target_properties(Scene3DData PROPERTIES POSITION_INDEPENDENT_CODE ON)
  # 3D — теперь основной плагин, в DAW — «ThreeBody MIDI» (до 0.3.1 — «3Body MIDI»): код и bundle ID те же,
  # что у прежнего (2D), — старые проекты в DAW открываются с ним. (Тестовая сборка «3Body MIDI 3D», Tb3D / …midi3d, больше не собирается.)
  threebody_midi_target(ThreeBodyMidi "ThreeBody MIDI" Tb3m com.nexoramusic.threebody.midi VST3 Standalone)
else()
  threebody_midi_target(ThreeBodyMidi "ThreeBody MIDI" Tb3m com.nexoramusic.threebody.midi VST3 Standalone)
endif()

if(THREEBODY_CLAP)
  # Standalone — только как носитель общего кода для CLAP; ставится один .clap
  threebody_midi_target(ThreeBodyMidiClap "3Body MIDI CLAP" Tb3c com.nexoramusic.threebody.midi-clap Standalone)
  clap_juce_extensions_plugin(TARGET ThreeBodyMidiClap
      CLAP_ID "com.nexoramusic.threebody.midi-clap"
      CLAP_FEATURES instrument note-effect)
  target_link_libraries(ThreeBodyMidiClap PRIVATE clap_juce_extensions)
  target_compile_definitions(ThreeBodyMidiClap PUBLIC THREEBODY_CLAP=1)
endif()

add_executable(midi_processor_tests tests/midi_processor_tests.cpp)
target_include_directories(midi_processor_tests PRIVATE src
    $<TARGET_PROPERTY:ThreeBodyMidi,INCLUDE_DIRECTORIES>)
target_compile_definitions(midi_processor_tests PRIVATE
    $<TARGET_PROPERTY:ThreeBodyMidi,COMPILE_DEFINITIONS>)
target_link_libraries(midi_processor_tests PRIVATE ThreeBodyMidi)
if(THREEBODY_SOUND)
  target_include_directories(midi_processor_tests PRIVATE
      $<TARGET_PROPERTY:spacesynts_noise,INTERFACE_INCLUDE_DIRECTORIES>
      $<TARGET_PROPERTY:spacesynts_va,INTERFACE_INCLUDE_DIRECTORIES>
      $<TARGET_PROPERTY:spacesynts_dsp,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
