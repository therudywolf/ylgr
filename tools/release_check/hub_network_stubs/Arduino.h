#pragma once
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
using std::min;

inline unsigned long fakeMillis = 0;
inline unsigned long millis() { return fakeMillis; }
inline void ltoa(long, char*, int) { std::abort(); }
