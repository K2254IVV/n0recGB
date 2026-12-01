cmake_minimum_required(VERSION 3.16)
project(n0rec CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(n0rec-gb tools/n0rec_gb.cpp)
target_compile_definitions(n0rec-gb PRIVATE N0REC_RUNTIME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/runtime/gb")

# Unified public build command; the current static C backend is GB/GBC.
add_executable(n0rec-build tools/n0rec_gb.cpp)
target_compile_definitions(n0rec-build PRIVATE N0REC_RUNTIME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/runtime/gb")

add_executable(n0rec-romtool tools/n0rec_romtool.cpp)
target_compile_features(n0rec-romtool PRIVATE cxx_std_17)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
add_executable(n0rec-romtool-gui tools/n0rec_romtool_gui.cpp)
target_link_libraries(n0rec-romtool-gui PRIVATE Qt6::Widgets)
target_compile_features(n0rec-romtool-gui PRIVATE cxx_std_17)

add_executable(n0rec-test-fixtures tests/make_fixtures.c)

# NESRuntime is part of the project runtime. n0rec-nes is the ROM analysis/compiler tool.
add_executable(n0rec-nes-runtime runtime/nes/main.c runtime/nes/nes.c)
target_include_directories(n0rec-nes-runtime PRIVATE runtime/nes)

add_executable(n0rec-nes tools/n0rec_nes.cpp runtime/nes/nes.c)
target_include_directories(n0rec-nes PRIVATE runtime/nes)
target_compile_features(n0rec-nes PRIVATE cxx_std_17)

option(N0REC_BUILD_NES_SDL "Build the SDL3 NES runtime frontend" OFF)
if(N0REC_BUILD_NES_SDL)
  find_package(SDL3 REQUIRED CONFIG)
  add_executable(n0rec-nes-sdl runtime/nes/sdl_main.c runtime/nes/nes.c)
  target_include_directories(n0rec-nes-sdl PRIVATE runtime/nes)
  target_link_libraries(n0rec-nes-sdl PRIVATE SDL3::SDL3)
endif()
