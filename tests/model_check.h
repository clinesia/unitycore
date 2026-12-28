#pragma once
#include <cstdio>
inline int failures;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++failures; } } while (0)
inline int finish(const char* name) { std::printf("%s %s\n", name, failures ? "FAILED" : "passed"); return failures != 0; }
