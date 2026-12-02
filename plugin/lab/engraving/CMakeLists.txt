# Engraving Lab — песочница стиля «старинная гравюра» на Filament.
# Отдельный проект: плагин и его CMake не трогает. Сборка (Linux, clang + libc++, как test_3d):
#   CC=clang CXX=clang++ cmake -S plugin/lab/engraving -B plugin/lab/engraving/build -DCMAKE_BUILD_TYPE=Release
#   cmake --build plugin/lab/engraving/build -j
# Материалы (.mat) приложение пересобирает само (matc) при сохранении файла или по F5.
cmake_minimum_required(VERSION 3.22)
project(EngravingLab VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED FILAMENT_DIR)
  set(FILAMENT_DIR $ENV{HOME}/filament-dl/filament)
endif()
if(NOT DEFINED JUCE_DIR)
  set(JUCE_DIR $ENV{HOME}/JUCE)
endif()
if(UNIX AND NOT APPLE)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "Filament (Linux) собран clang + libc++: CC=clang CXX=clang++ cmake ...")
  endif()
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++>)
  add_link_options(-stdlib=libc++)
endif()

add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)

juce_add_gui_app(EngravingLab
    PRODUCT_NAME "Engraving Lab"
    COMPANY_NAME "Nexora Music"
    BUNDLE_ID com.nexoramusic.lab.engraving)

target_sources(EngravingLab PRIVATE src/Main.cpp src/LabRenderer.cpp)

if(APPLE)
  set(LAB_MAT_API "-a;metal")
  set(_flib ${FILAMENT_DIR}/lib/arm64)
else()
  set(LAB_MAT_API "-a;vulkan;-a;opengl")
  set(_flib ${FILAMENT_DIR}/lib/x86_64)
endif()

set(LAB_MAT_OUT ${CMAKE_BINARY_DIR}/materials)
set(LAB_MATS)
foreach(m engrave ink paper)
  add_custom_command(OUTPUT ${LAB_MAT_OUT}/${m}.filamat
      COMMAND ${CMAKE_COMMAND} -E make_directory ${LAB_MAT_OUT}
      COMMAND ${FILAMENT_DIR}/bin/matc -p desktop ${LAB_MAT_API}
              -o ${LAB_MAT_OUT}/${m}.filamat ${CMAKE_CURRENT_SOURCE_DIR}/materials/${m}.mat
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/materials/${m}.mat ${CMAKE_CURRENT_SOURCE_DIR}/materials/common.glsl
      VERBATIM)
  list(APPEND LAB_MATS ${LAB_MAT_OUT}/${m}.filamat)
endforeach()
add_custom_target(EngravingLabMaterials DEPENDS ${LAB_MATS})
add_dependencies(EngravingLab EngravingLabMaterials)

string(REPLACE ";" " " LAB_MAT_API_STR "${LAB_MAT_API}")
target_compile_definitions(EngravingLab PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    LAB_MATC="${FILAMENT_DIR}/bin/matc"
    LAB_MAT_API="${LAB_MAT_API_STR}"
    LAB_MAT_SRC="${CMAKE_CURRENT_SOURCE_DIR}/materials"
    LAB_MAT_OUT="${LAB_MAT_OUT}"
    LAB_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/../../assets3d")

target_include_directories(EngravingLab PRIVATE ${FILAMENT_DIR}/include)
target_link_libraries(EngravingLab
    PRIVATE
        juce::juce_gui_extra
        ${_flib}/libfilament.a ${_flib}/libbackend.a ${_flib}/libbluegl.a ${_flib}/libbluevk.a
        ${_flib}/libfilabridge.a ${_flib}/libfilaflat.a ${_flib}/libutils.a ${_flib}/libgeometry.a
        ${_flib}/libsmol-v.a ${_flib}/libibl.a ${_flib}/libabseil.a ${_flib}/libzstd.a
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
if(APPLE)
  target_link_libraries(EngravingLab PRIVATE "-framework Metal" "-framework CoreVideo" "-framework QuartzCore"
                                             "-framework IOSurface" "-framework Cocoa")
else()
  target_link_libraries(EngravingLab PRIVATE ${_flib}/libwebgpu_dawn.a X11 dl pthread)
endif()
