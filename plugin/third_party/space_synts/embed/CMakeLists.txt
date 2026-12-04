# Вход для встраивания движков Space Synts в чужой JUCE-плагин (3Body Synth).
# Не тянет наш JUCE, не создаёт плагинов и тестов — только библиотеки.
#
#   add_subdirectory(/путь/к/space_synts/embed ${CMAKE_BINARY_DIR}/space_synts)
#   target_link_libraries(MyPlugin PRIVATE SpaceSynts::Noise)
#
# Требования: C++17 или новее, JUCE-модуль juce_audio_processors у цели-потребителя
# (SpaceSynts::Noise его не линкует сам — берётся JUCE потребителя).
# Подробно: docs/EMBEDDING.md.
cmake_minimum_required(VERSION 3.22)

get_filename_component(SPACE_SYNTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# Чистый DSP (без JUCE), header-only: движки, PhysicsFrame, PhysicsAnalyzer.
if(NOT TARGET spacesynts_dsp)
    add_library(spacesynts_dsp INTERFACE)
    target_include_directories(spacesynts_dsp INTERFACE ${SPACE_SYNTS_ROOT}/core/dsp/include)
    target_compile_features(spacesynts_dsp INTERFACE cxx_std_17)
    add_library(SpaceSynts::DSP ALIAS spacesynts_dsp)
endif()

# Space Noise для JUCE-хоста: движок + ручки (APVTS с префиксом) + пресеты.
# INTERFACE с исходниками: они компилируются внутри цели-потребителя, с его JUCE
# и его флагами (так же JUCE советует подключать свои модули).
if(NOT TARGET spacesynts_noise)
    add_library(spacesynts_noise INTERFACE)
    target_include_directories(spacesynts_noise INTERFACE
        ${SPACE_SYNTS_ROOT}/synths/space_noise/dsp/include
        ${SPACE_SYNTS_ROOT}/synths/space_noise/src
        ${SPACE_SYNTS_ROOT}/synths/space_noise/embed
        ${SPACE_SYNTS_ROOT}/core/plugin/include)
    target_sources(spacesynts_noise INTERFACE
        ${SPACE_SYNTS_ROOT}/synths/space_noise/src/Parameters.cpp
        ${SPACE_SYNTS_ROOT}/synths/space_noise/src/Presets.cpp
        ${SPACE_SYNTS_ROOT}/synths/space_noise/embed/SpaceNoiseEmbedded.cpp)
    target_link_libraries(spacesynts_noise INTERFACE spacesynts_dsp)
    add_library(SpaceSynts::Noise ALIAS spacesynts_noise)
endif()

# Space VA для JUCE-хоста: движок + ручки (APVTS с префиксом) + пресеты. Те же правила, что у Noise.
# space_va/src в пути включения не добавляется: там Parameters.h / Presets.h с теми же именами, что у Noise
# (обвязка VA включает их по относительному пути).
if(NOT TARGET spacesynts_va)
    add_library(spacesynts_va INTERFACE)
    target_include_directories(spacesynts_va INTERFACE
        ${SPACE_SYNTS_ROOT}/synths/space_va/dsp/include
        ${SPACE_SYNTS_ROOT}/synths/space_va/embed
        ${SPACE_SYNTS_ROOT}/core/plugin/include)
    target_sources(spacesynts_va INTERFACE
        ${SPACE_SYNTS_ROOT}/synths/space_va/src/Parameters.cpp
        ${SPACE_SYNTS_ROOT}/synths/space_va/src/Presets.cpp
        ${SPACE_SYNTS_ROOT}/synths/space_va/embed/SpaceVAEmbedded.cpp)
    target_link_libraries(spacesynts_va INTERFACE spacesynts_dsp)
    add_library(SpaceSynts::VA ALIAS spacesynts_va)
endif()
