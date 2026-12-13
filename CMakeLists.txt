cmake_minimum_required(VERSION 3.10)
project(edge_vision_inspector LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_compile_definitions(_GNU_SOURCE _FILE_OFFSET_BITS=64)

find_package(Threads REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
find_path(EVI_SQLITE3_INCLUDE_DIR sqlite3.h)
find_library(EVI_SQLITE3_LIBRARY sqlite3)
if(NOT EVI_SQLITE3_INCLUDE_DIR OR NOT EVI_SQLITE3_LIBRARY)
  message(FATAL_ERROR "sqlite3 not found; please install libsqlite3-dev")
endif()

# 1. Common 基础库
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
target_compile_options(inspector_common PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_common PUBLIC Threads::Threads)

# 2. Core 视觉引擎与规则库
add_library(inspector_core STATIC
  src/core/recipe.cpp
  src/core/rule_registry.cpp
  src/core/rules.cpp
  src/core/inspection_engine.cpp
)
target_include_directories(inspector_core PUBLIC ${OpenCV_INCLUDE_DIRS})
target_compile_options(inspector_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_core PUBLIC inspector_common ${OpenCV_LIBS})

# 3. Store 持久化与异步单写库
add_library(inspector_store STATIC
  src/store/record_store.cpp
  src/store/image_store.cpp
  src/store/csv_exporter.cpp
  src/store/persist_worker.cpp
)
target_include_directories(inspector_store PUBLIC ${EVI_SQLITE3_INCLUDE_DIR})
target_compile_options(inspector_store PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_store PUBLIC inspector_core ${EVI_SQLITE3_LIBRARY})

# 4. HAL 采集、外设、看门狗与原子 OTA
add_library(inspector_hal STATIC
  src/hal/camera_v4l2.cpp
  src/hal/camera_folder.cpp
  src/hal/sysfs_io.cpp
  src/hal/health_watchdog.cpp
  src/hal/ota_manager.cpp
)
target_compile_options(inspector_hal PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_hal PUBLIC inspector_core)

# 5. Net 轻量 HTTP 运维服务
add_library(inspector_net STATIC
  src/net/http_ops_server.cpp
)
target_compile_options(inspector_net PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_net PUBLIC inspector_common)

# 6. 内嵌精简 LVGL v8.3 核心（纯 C99）
file(GLOB_RECURSE LVGL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lvgl/src/*.c")
add_library(lvgl_core STATIC ${LVGL_SOURCES})
target_include_directories(lvgl_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lvgl
  ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
)
target_compile_definitions(lvgl_core PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_compile_options(lvgl_core PRIVATE -Wno-unused-parameter -Wno-sign-compare)

# 7. UI 显示/触控驱动与 1024x600 四页签应用层
add_library(inspector_ui_lib STATIC
  src/hal/fbdev_display.cpp
  src/hal/evdev_input.cpp
  src/ui/lvgl_app.cpp
  src/ui/font_zh_14.c
  src/ui/font_zh_16.c
  src/ui/font_zh_22.c
)
target_compile_options(inspector_ui_lib PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_ui_lib PUBLIC inspector_store inspector_hal lvgl_core)

# 8. 可执行程序
add_executable(gen_demo_samples tools/gen_demo_samples.cpp)
target_link_libraries(gen_demo_samples PRIVATE inspector_core)

add_executable(inspector_cli src/apps/cli_main.cpp)
target_compile_options(inspector_cli PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_cli PRIVATE inspector_store)

add_executable(inspector_ui src/apps/ui_main.cpp)
target_compile_options(inspector_ui PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(inspector_ui PRIVATE inspector_ui_lib inspector_net)

# 9. CTest 单元与集成测试（7 组全覆盖）
enable_testing()

macro(evi_add_test name src lib)
  add_executable(${name} ${src})
  target_compile_options(${name} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  target_link_libraries(${name} PRIVATE ${lib})
  add_test(NAME ${name} COMMAND ${name})
endmacro()

evi_add_test(test_common tests/test_common.cpp inspector_common)
evi_add_test(test_rules tests/test_rules.cpp inspector_core)
evi_add_test(test_store tests/test_store.cpp inspector_store)
evi_add_test(test_capture tests/test_capture.cpp inspector_hal)
evi_add_test(test_hal_ops tests/test_hal_ops.cpp inspector_hal)
evi_add_test(test_http_ops tests/test_http_ops.cpp inspector_net)
evi_add_test(test_ui_headless tests/test_ui_headless.cpp inspector_ui_lib)
