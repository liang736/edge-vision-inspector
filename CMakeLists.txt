cmake_minimum_required(VERSION 3.10)
project(edge_vision_inspector LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-parameter)
add_compile_definitions(_GNU_SOURCE)

find_package(Threads REQUIRED)

add_library(inspector_common STATIC
  src/common/clock.cpp
  src/common/posix_fs.cpp
  src/common/sha256.cpp
  src/common/logger.cpp
  src/common/latency_stats.cpp
)
target_include_directories(inspector_common PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)
target_link_libraries(inspector_common PUBLIC Threads::Threads)

enable_testing()

add_executable(test_common tests/test_common.cpp)
target_link_libraries(test_common PRIVATE inspector_common)
add_test(NAME test_common COMMAND test_common)
