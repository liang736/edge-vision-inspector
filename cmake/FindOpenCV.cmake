# 交叉编译模式下的 OpenCV 查找模块（指向 Poky 4.1.15 sysroot 中的 ARM OpenCV 3.1.0）
find_path(OpenCV_INCLUDE_DIRS
  NAMES opencv2/core.hpp
  PATHS ${CMAKE_SYSROOT}/usr/include
  NO_DEFAULT_PATH
)

set(_evi_cv_components core imgproc imgcodecs)
set(OpenCV_LIBS "")
set(OpenCV_FOUND TRUE)

foreach(_comp ${_evi_cv_components})
  find_library(OpenCV_${_comp}_LIBRARY
    NAMES opencv_${_comp}
    PATHS ${CMAKE_SYSROOT}/usr/lib
    NO_DEFAULT_PATH
  )
  if(OpenCV_${_comp}_LIBRARY)
    list(APPEND OpenCV_LIBS "${OpenCV_${_comp}_LIBRARY}")
  else()
    set(OpenCV_FOUND FALSE)
    message(WARNING "Poky sysroot 缺少 OpenCV 组件: opencv_${_comp}")
  endif()
endforeach()

if(OpenCV_FOUND AND OpenCV_INCLUDE_DIRS)
  set(OpenCV_VERSION "3.1.0")
  message(STATUS "Found ARM OpenCV 3.1.0 in sysroot: ${OpenCV_INCLUDE_DIRS}")
else()
  message(FATAL_ERROR "在 ${CMAKE_SYSROOT} 中未找到 ARM 版 OpenCV 库")
endif()
