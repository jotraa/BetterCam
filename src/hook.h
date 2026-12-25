#pragma once
#include <cstdint>
bool Hook(void* target, void* detour, void* orig, const char* name);   // orig: where the pointer to the original goes; logged
inline bool Hook(uintptr_t target, void* detour, void* orig, const char* name) { return Hook((void*)target, detour, orig, name); }
