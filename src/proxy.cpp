// winmm.dll proxy: fills the jump table of src/winmm_proxy.S.
//
// Normally every export goes to the system winmm.dll. With chain loading ([Chain] in BetterCamera.ini)
// another mod that also ships as winmm.dll can run too: the user renames its file and names it in
// Forward=, and its exports are used instead (it forwards to the system winmm.dll itself). An export it
// doesn't have, or one that points back into BetterCamera, still goes to the system winmm.dll.
// Load= names more DLLs to load (mods that use winmm.dll only as a way into the game).
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "log.h"

extern "C" void* g_winmm[];
extern "C" const char* const g_winmm_names[];

// Proxy_Load runs before the log is open: what happened is kept here and written by Proxy_LogChain.
static const int kMaxNotes = 16;
static char g_notes[kMaxNotes][300];
static int g_noteCount, g_notesDropped;
static void Note(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void Note(const char* fmt, ...) {
    if (g_noteCount >= kMaxNotes) { g_notesDropped++; return; }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_notes[g_noteCount++], sizeof g_notes[0], fmt, ap);
    va_end(ap);
}

static HMODULE SelfModule() {
    HMODULE h = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&SelfModule, &h);
    return h;
}

static bool InModule(HMODULE m, const void* p) {
    auto base = (const BYTE*)m;
    auto nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    return (const BYTE*)p >= base && (const BYTE*)p < base + nt->OptionalHeader.SizeOfImage;
}

// A DLL that imports "winmm.dll" by name (normally or delay-loaded) gets BetterCamera itself: the game
// folder's winmm.dll is the one already loaded. Forwarding to it would loop forever.
static bool ImportsWinmm(HMODULE m) {
    auto base = (const BYTE*)m;
    auto nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& imp = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imp.VirtualAddress)
        for (auto d = (const IMAGE_IMPORT_DESCRIPTOR*)(base + imp.VirtualAddress); d->Name; d++)
            if (!_stricmp((const char*)(base + d->Name), "winmm.dll")) return true;
    // delay-load descriptors: { Attributes, DllNameRVA, ... 8 DWORDs }; bit 0 of Attributes clear = old
    // style, where the name is a virtual address instead of an RVA
    auto& dly = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
    if (dly.VirtualAddress)
        for (auto d = (const DWORD*)(base + dly.VirtualAddress); d[1]; d += 8) {
            ULONGLONG name = d[1];
            if (!(d[0] & 1)) name -= nt->OptionalHeader.ImageBase;
            if (name < nt->OptionalHeader.SizeOfImage && !_stricmp((const char*)(base + name), "winmm.dll")) return true;
        }
    return false;
}

static bool Readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!p || !VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return (const BYTE*)p + n <= (const BYTE*)mbi.BaseAddress + mbi.RegionSize;
}

// Follows the plain jumps a proxy export is usually made of (jmp [rip+x], jmp rel, mov rax,[rip+x] / imm64 +
// jmp rax). True if they lead back into BetterCamera: the DLL found winmm.dll by name at run time and got
// BetterCamera, so forwarding to it would loop forever. Exports that do more than jump are not followed.
static bool JumpsInto(HMODULE self, const void* p) {
    for (int hop = 0; hop < 8 && p; hop++) {
        if (InModule(self, p)) return true;
        auto b = (const BYTE*)p;
        if (!Readable(b, 12)) return false;
        const void* const* slot = nullptr;
#ifdef _WIN64
        if (b[0] == 0xFF && b[1] == 0x25) slot = (const void* const*)(b + 6 + *(const int32_t*)(b + 2));
        else if (b[0] == 0x48 && b[1] == 0xFF && b[2] == 0x25) slot = (const void* const*)(b + 7 + *(const int32_t*)(b + 3));
        else if (b[0] == 0x48 && b[1] == 0xB8 && b[10] == 0xFF && b[11] == 0xE0) { p = *(const void* const*)(b + 2); continue; }
        else if (b[0] == 0x48 && b[1] == 0x8B && b[2] == 0x05 && b[7] == 0xFF && b[8] == 0xE0)
            slot = (const void* const*)(b + 7 + *(const int32_t*)(b + 3));
#else   // 32-bit: jmp [address] ; mov eax,[address] / mov eax,imm32 / push imm32, then jmp eax / ret
        if (b[0] == 0xFF && b[1] == 0x25) slot = *(const void* const* const*)(b + 2);
        else if (b[0] == 0xA1 && b[5] == 0xFF && b[6] == 0xE0) slot = *(const void* const* const*)(b + 1);
        else if (b[0] == 0xB8 && b[5] == 0xFF && b[6] == 0xE0) { p = *(const void* const*)(b + 1); continue; }
        else if (b[0] == 0x68 && b[5] == 0xC3) { p = *(const void* const*)(b + 1); continue; }
#endif
        else if (b[0] == 0xE9) { p = b + 5 + *(const int32_t*)(b + 1); continue; }
        else if (b[0] == 0xEB) { p = b + 2 + (int8_t)b[1]; continue; }
        else return false;
        if (!Readable(slot, sizeof *slot)) return false;
        p = *slot;
    }
    return false;
}

// "name.dll" or "sub\name.dll" = next to BetterCamera; "C:\...", "\..." or "\\server\..." = as written
static void Resolve(const char* dir, const char* name, char* out, size_t n) {
    bool absolute = (name[0] && name[1] == ':') || name[0] == '\\' || name[0] == '/';
    if (absolute) snprintf(out, n, "%s", name);
    else snprintf(out, n, "%s\\%s", dir, name);
}

static void Trim(char* s) {
    char* a = s;
    while (*a == ' ' || *a == '\t') a++;
    memmove(s, a, strlen(a) + 1);
    for (size_t n = strlen(s); n && (s[n - 1] == ' ' || s[n - 1] == '\t'); ) s[--n] = 0;
}

void Proxy_Load() {
    static bool done = false;
    if (done) return;
    done = true;
    HMODULE self = SelfModule();
    char dir[MAX_PATH], ini[MAX_PATH], path[MAX_PATH];
    GetModuleFileNameA(self, dir, MAX_PATH);
    if (char* s = strrchr(dir, '\\')) *s = 0;
    snprintf(ini, sizeof ini, "%s\\BetterCamera.ini", dir);

    GetSystemDirectoryA(path, MAX_PATH);
    lstrcatA(path, "\\winmm.dll");
    HMODULE sys = LoadLibraryA(path);
    if (!sys) Note("chain: the system winmm.dll did not load (error %lu)", GetLastError());
    for (int i = 0; g_winmm_names[i]; i++) g_winmm[i] = sys ? (void*)GetProcAddress(sys, g_winmm_names[i]) : nullptr;

    char fwd[MAX_PATH] = {};
    GetPrivateProfileStringA("Chain", "Forward", "", fwd, sizeof fwd, ini);
    Trim(fwd);
    if (fwd[0]) {
        Resolve(dir, fwd, path, sizeof path);
        HMODULE m = LoadLibraryA(path);
        if (!m) Note("chain: Forward=%s did not load (error %lu) - winmm calls go to Windows", fwd, GetLastError());
        else if (m == self || m == sys) Note("chain: Forward=%s is BetterCamera or the system winmm.dll - ignored", fwd);
        else if (ImportsWinmm(m)) Note("chain: Forward=%s imports winmm.dll by name and would call back into BetterCamera - loaded, but winmm calls go to Windows", fwd);
        else {
            // all or nothing: one export that leads back here means the DLL got BetterCamera as its winmm.dll
            static void* found[1024];
            int used = 0, total = 0, loops = 0;
            for (int i = 0; g_winmm_names[i] && i < 1024; i++, total++) {
                found[i] = (void*)GetProcAddress(m, g_winmm_names[i]);
                if (found[i] && JumpsInto(self, found[i])) { found[i] = nullptr; loops++; }
            }
            if (loops)
                Note("chain: Forward=%s found winmm.dll by name and would call back into BetterCamera (%d exports) - loaded, but winmm calls go to Windows", fwd, loops);
            else {
                for (int i = 0; i < total; i++) if (found[i]) { g_winmm[i] = found[i]; used++; }
                Note("chain: Forward=%s loaded, %d of %d winmm exports go through it (the rest to Windows)", fwd, used, total);
            }
        }
    }

    char list[1024] = {};
    GetPrivateProfileStringA("Chain", "Load", "", list, sizeof list, ini);
    for (char* tok = strtok(list, ","); tok; tok = strtok(nullptr, ",")) {
        Trim(tok);
        if (!tok[0]) continue;
        Resolve(dir, tok, path, sizeof path);
        HMODULE m = LoadLibraryA(path);
        if (!m) Note("chain: Load=%s did not load (error %lu)", tok, GetLastError());
        else if (m == self) Note("chain: Load=%s is BetterCamera itself - ignored", tok);
        else Note("chain: Load=%s loaded", tok);
    }
}

void Proxy_LogChain() {
    for (int i = 0; i < g_noteCount; i++) Log("%s", g_notes[i]);
    if (g_notesDropped) Log("chain: %d more notes not shown", g_notesDropped);
}
