#include "scan.h"
#include <windows.h>
#include <cstring>

namespace Scan {
static uintptr_t g_lo = 0, g_hi = 0;
static HMODULE g_exe = nullptr;

void UseModule(void* exe) { g_exe = (HMODULE)exe; }

bool Init() {
    if (!g_exe) g_exe = GetModuleHandleA(nullptr);
    if (!g_exe) return false;
    auto* dos = (IMAGE_DOS_HEADER*)g_exe;
    auto* nt = (IMAGE_NT_HEADERS*)((char*)g_exe + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!memcmp(sec->Name, ".text", 6)) {
            g_lo = (uintptr_t)g_exe + sec->VirtualAddress;
            g_hi = g_lo + sec->Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

bool InText(uintptr_t p) { return p >= g_lo && p < g_hi; }
uintptr_t TextLo() { return g_lo; }
uintptr_t TextHi() { return g_hi; }

// "48 8B ?? 08" -> bytes + mask
static int Parse(const char* pat, uint8_t* b, bool* m, int max) {
    int n = 0;
    for (const char* p = pat; *p && n < max;) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (p[0] == '?') { m[n] = false; b[n++] = 0; p += (p[1] == '?') ? 2 : 1; continue; }
        auto hex = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
        b[n] = (uint8_t)(hex(p[0]) << 4 | hex(p[1]));
        m[n++] = true;
        p += 2;
    }
    return n;
}

int Find(const char* pat, uintptr_t lo, uintptr_t hi, uintptr_t* first) {
    uint8_t b[128]; bool m[128];
    int n = Parse(pat, b, m, 128);
    if (lo < g_lo) lo = g_lo;
    if (hi > g_hi) hi = g_hi;
    int count = 0;
    if (n == 0 || hi < lo + n) return 0;
    for (uintptr_t p = lo; p + n <= hi; p++) {
        const uint8_t* s = (const uint8_t*)p;
        if (s[0] != b[0]) continue;             // every pattern starts with a literal byte
        int i = 1;
        while (i < n && (!m[i] || s[i] == b[i])) i++;
        if (i == n) { if (!count && first) *first = p; count++; }
    }
    return count;
}

int FindAll(const char* pat, uintptr_t* first) { return Find(pat, g_lo, g_hi, first); }

uintptr_t Rel32(uintptr_t at) { return at + 5 + *(const int32_t*)(at + 1); }

void* Export(const char* name) { return g_exe ? (void*)GetProcAddress(g_exe, name) : nullptr; }
}
