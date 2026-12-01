cmake_minimum_required(VERSION 3.16)
project(n0rec C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(n0rec-ir STATIC src/ir.c src/analysis.c)
target_include_directories(n0rec-ir PUBLIC include)
if(MSVC)
  target_compile_options(n0rec-ir PRIVATE /W4)
else()
  target_compile_options(n0rec-ir PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(n0rec-gb tools/n0rec_gb.cpp)
target_link_libraries(n0rec-gb PRIVATE n0rec-ir)
target_compile_definitions(n0rec-gb PRIVATE
  N0REC_RUNTIME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/runtime/gb"
)


add_executable(n0rec-build tools/n0rec_gb.cpp)
target_link_libraries(n0rec-build PRIVATE n0rec-ir)
target_compile_definitions(n0rec-build PRIVATE
  N0REC_RUNTIME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/runtime/gb"
)

add_executable(n0rec-romtool tools/n0rec_romtool.cpp)
target_compile_features(n0rec-romtool PRIVATE cxx_std_17)

option(N0REC_BUILD_ROMTOOL_GUI "Build the Qt6 ROMTool GUI when Qt6 is available" ON)
if(N0REC_BUILD_ROMTOOL_GUI)
  find_package(Qt6 COMPONENTS Widgets QUIET)
  if(Qt6_FOUND)
    find_package(ZLIB REQUIRED)
    add_executable(n0rec-romtool-gui tools/n0rec_romtool_gui.cpp)
    target_link_libraries(n0rec-romtool-gui PRIVATE Qt6::Widgets)
    target_compile_features(n0rec-romtool-gui PRIVATE cxx_std_17)
    add_executable(n0rec-launcher runtime/gb/main_launcher.cpp)
    target_link_libraries(n0rec-launcher PRIVATE Qt6::Widgets ZLIB::ZLIB)
    target_compile_features(n0rec-launcher PRIVATE cxx_std_17)
  else()
    message(STATUS "Qt6 Widgets not found; skipping n0rec-romtool-gui")
  endif()
endif()

add_library(n0rec-nes-runtime STATIC runtime/nes/nes.c)
target_include_directories(n0rec-nes-runtime PUBLIC runtime/nes)
if(MSVC)
  target_compile_options(n0rec-nes-runtime PRIVATE /W4)
else()
  target_compile_options(n0rec-nes-runtime PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(n0rec-test-fixtures tests/make_fixtures.c)
  add_executable(n0rec-nes-runtime-tests tests/test_nes_runtime.c)
  target_link_libraries(n0rec-nes-runtime-tests PRIVATE n0rec-nes-runtime)
  set(N0REC_TEST_GB_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/n0rec-smoke.gb")
  set(N0REC_TEST_NES_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/n0rec-smoke.nes")
  add_test(NAME n0rec-create-fixtures
    COMMAND n0rec-test-fixtures "${N0REC_TEST_GB_FIXTURE}" "${N0REC_TEST_NES_FIXTURE}")
  add_test(NAME n0rec-nes-runtime
    COMMAND n0rec-nes-runtime-tests "${N0REC_TEST_NES_FIXTURE}")
  set_tests_properties(n0rec-nes-runtime PROPERTIES DEPENDS n0rec-create-fixtures)
  add_executable(n0rec-ir-tests tests/test_ir.c)
  target_link_libraries(n0rec-ir-tests PRIVATE n0rec-ir)
  add_test(NAME n0rec-ir-tests COMMAND n0rec-ir-tests)
  add_test(NAME n0rec-romtool-selftest COMMAND n0rec-romtool selftest)
endif()
