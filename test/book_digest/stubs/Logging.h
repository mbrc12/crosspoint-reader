#pragma once
#include <cstdio>
#define LOG_ERR(tag, ...)                  \
  do {                                     \
    fprintf(stderr, "[err] " __VA_ARGS__); \
    fprintf(stderr, "\n");                 \
  } while (0)
#define LOG_INF(tag, ...) ((void)0)
#define LOG_DBG(tag, ...)                  \
  do {                                     \
    fprintf(stderr, "[dbg] " __VA_ARGS__); \
    fprintf(stderr, "\n");                 \
  } while (0)
