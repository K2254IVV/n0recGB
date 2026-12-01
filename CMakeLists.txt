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

include(CTest)
if(BUILD_TESTING)
  add_executable(n0rec-ir-tests tests/test_ir.c)
  target_link_libraries(n0rec-ir-tests PRIVATE n0rec-ir)
  add_test(NAME n0rec-ir-tests COMMAND n0rec-ir-tests)
endif()
