#pragma once
#include <cstddef>
#include <cstdint>
struct Vec3 { float x, y, z; };
template <class T> inline T& F(const void* p, size_t off) { return *(T*)((const char*)p + off); }   // a field of a game object
