# Linaro GCC 7.5 + Poky 4.1.15 sysroot 交叉编译工具链（适配正点原子 ATK-IMX6U ALPHA）
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(DEFINED ENV{EVI_ARM_CXX})
  set(CMAKE_CXX_COMPILER "$ENV{EVI_ARM_CXX}")
  string(REPLACE "g++" "gcc" _evi_c_compiler "$ENV{EVI_ARM_CXX}")
  set(CMAKE_C_COMPILER "${_evi_c_compiler}")
else()
  set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
  set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)
endif()

set(CMAKE_CXX_FLAGS_INIT "-Wno-psabi -march=armv7-a -mfpu=neon -mfloat-abi=hard")
set(CMAKE_C_FLAGS_INIT "-march=armv7-a -mfpu=neon -mfloat-abi=hard")

if(DEFINED ENV{IMX6ULL_SYSROOT})
  set(CMAKE_SYSROOT "$ENV{IMX6ULL_SYSROOT}")
elseif(EXISTS "/opt/fsl-imx-x11/4.1.15-2.1.0/sysroots/cortexa7hf-neon-poky-linux-gnueabi")
  set(CMAKE_SYSROOT "/opt/fsl-imx-x11/4.1.15-2.1.0/sysroots/cortexa7hf-neon-poky-linux-gnueabi")
else()
  message(FATAL_ERROR "未找到 IMX6ULL_SYSROOT，请先运行 scripts/setup_cross_env.sh 安装 Poky 4.1.15 SDK")
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# 强制走自定义 FindOpenCV.cmake 从 Poky sysroot 查找 ARM 版 OpenCV 3.1.0
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}")
set(OpenCV_DIR "OpenCV_DIR-NOTFOUND" CACHE PATH "Force Module mode for Poky sysroot" FORCE)

# 静态链接 libgcc/libstdc++，确保 C++17 标准库在板载 glibc 2.23 上零额外依赖运行
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libgcc -static-libstdc++ -Wl,--allow-shlib-undefined -Wl,--unresolved-symbols=ignore-in-shared-libs")
