cmake_minimum_required(VERSION 3.22)

project(ThreeBodyPad VERSION 0.2.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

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

# CLAP (3Body MIDI): clap-juce-extensions, путь: -DCLAP_JUCE_DIR=...
if(NOT DEFINED CLAP_JUCE_DIR)
  set(CLAP_JUCE_DIR $ENV{HOME}/clap-juce-extensions)
endif()
if(EXISTS ${CLAP_JUCE_DIR}/CMakeLists.txt)
  add_subdirectory(${CLAP_JUCE_DIR} ${CMAKE_BINARY_DIR}/clap-juce-extensions EXCLUDE_FROM_ALL)
  set(THREEBODY_CLAP ON)
endif()

option(COPY_AFTER_BUILD "Copy plugin to system VST3 folder after build" ON)
option(THREEBODY_DEV_HOOKS "Debug hooks via env vars (snapshot PNG, paint timing)" OFF)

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
endfunction()

threebody_midi_target(ThreeBodyMidi "3Body MIDI" Tb3m com.nexoramusic.threebody.midi VST3 Standalone)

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
