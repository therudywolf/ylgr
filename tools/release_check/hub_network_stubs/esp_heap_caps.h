#pragma once
#include <cstdlib>
enum { MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_8BIT = 2 };
inline void* heap_caps_malloc(size_t, int) { std::abort(); }
inline void heap_caps_free(void* ptr) { if (ptr) std::abort(); }
