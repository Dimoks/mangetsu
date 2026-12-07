#pragma once

#include <stdlib.h>
#include <stdio.h>

#define ASSERT(expr)                                                         \
  do {                                                                       \
    if (!(expr)) {                                                           \
      fprintf(stderr, "Assertion failed: %s, file %s, line %d\n",            \
              #expr, __FILE__, __LINE__);                                    \
      std::abort();                                                          \
    }                                                                        \
  } while (false)

#define MG_CHECK(expr)                                                        \
  do {                                                                        \
    if (!(expr)) {                                                            \
      fprintf(stderr, "check failed: %s, file %s, line %d\n", #expr,     \
                   __FILE__, __LINE__);                                       \
      return false;                                                           \
    }                                                                         \
  } while (false)

#define MG_CHECK_INT(expr)                                                    \
  do {                                                                        \
    if (!(expr)) {                                                            \
      fprintf(stderr, "check failed: %s, file %s, line %d\n", #expr,     \
                   __FILE__, __LINE__);                                       \
      return -1;                                                              \
    }                                                                         \
  } while (false)
