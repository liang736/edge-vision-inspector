#pragma once

#include <cstdio>
#include <cstdlib>

// 始终生效的测试断言（不受 RelWithDebInfo / NDEBUG 影响）。
#define EVI_CHECK(cond)                                                     \
  do {                                                                      \
    if (!(cond)) {                                                          \
      std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                                  \
      std::exit(1);                                                         \
    }                                                                       \
  } while (0)
