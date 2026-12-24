// pattern search in the game's code (see patterns.h)
#pragma once
#include <cstdint>
#include <cstddef>

namespace Scan {
void UseModule(void* exe);                     // look in this mapped exe instead of the running one (offline check)
bool Init();                                   // finds nwmain.exe's .text
// all matches of a "48 8B ?? ..." pattern in [lo, hi) (clamped to .text); returns the match count
int Find(const char* pat, uintptr_t lo, uintptr_t hi, uintptr_t* first);
int FindAll(const char* pat, uintptr_t* first);    // whole .text
uintptr_t Rel32(uintptr_t at);                 // target of the E8/E9 at `at`
void* Export(const char* name);                // nwmain.exe export by name
bool InText(uintptr_t p);
uintptr_t TextLo();
uintptr_t TextHi();
}
