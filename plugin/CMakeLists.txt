cmake_minimum_required(VERSION 3.22)

project(ThreeBodySynth VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# On Linux, pin glibc-2.43 float symbols (atan2f/sqrtf) back to @GLIBC_2.2.5 so
# the plugin loads on hosts with older glibc (e.g. Bitwig's Flatpak runtime).
# Must be set before add_subdirectory(JUCE) so it also applies to JUCE's code.
if(UNIX AND NOT APPLE)
  add_compile_options(-include ${CMAKE_CURRENT_SOURCE_DIR}/src/glibc_compat.h)
endif()

# JUCE path: override with -DJUCE_DIR=...
if(NOT DEFINED JUCE_DIR)
  set(JUCE_DIR $ENV{HOME}/JUCE)
endif()
add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)

option(COPY_AFTER_BUILD "Copy plugin to system VST3 folder after build" ON)

juce_add_plugin(ThreeBodySynth
    COMPANY_NAME "ThreeBody"
    PLUGIN_MANUFACTURER_CODE Tbdy
    PLUGIN_CODE Tb3s
    FORMATS VST3 Standalone
    PRODUCT_NAME "3Body Synth"

    IS_SYNTH FALSE
    IS_MIDI_EFFECT FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEB_BROWSER TRUE
    NEEDS_CURL FALSE

    COPY_PLUGIN_AFTER_BUILD ${COPY_AFTER_BUILD})

juce_generate_juce_header(ThreeBodySynth)

target_sources(ThreeBodySynth
    PRIVATE
        src/PluginProcessor.cpp
        src/PluginEditor.cpp)

if(WIN32)
  include(FetchContent)
  FetchContent_Declare(webview2
      URL "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.2903.40"
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(webview2)
  set(WEBVIEW2_PACKAGE_DIR "${webview2_SOURCE_DIR}")
endif()

target_compile_definitions(ThreeBodySynth
    PUBLIC
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        $<$<PLATFORM_ID:Windows>:JUCE_USE_WIN_WEBVIEW2=1>)

if(WIN32 AND WEBVIEW2_PACKAGE_DIR)
  target_include_directories(ThreeBodySynth
      PUBLIC "${WEBVIEW2_PACKAGE_DIR}/build/native/include")
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    target_link_directories(ThreeBodySynth
        PUBLIC "${WEBVIEW2_PACKAGE_DIR}/build/native/x64")
  else()
    target_link_directories(ThreeBodySynth
        PUBLIC "${WEBVIEW2_PACKAGE_DIR}/build/native/x86")
  endif()
  target_link_libraries(ThreeBodySynth PUBLIC WebView2LoaderStatic.lib)
endif()

target_link_libraries(ThreeBodySynth
    PRIVATE
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        # juce::juce_recommended_lto_flags  # LTO disabled: link-time codegen
        # regenerates fresh sqrtf/atan2f calls that bypass the per-TU .symver
        # redirect in glibc_compat.h, re-introducing a GLIBC_2.43 requirement.
        juce::juce_recommended_warning_flags)
