// winmm.dll proxy: fills the jump table of src/winmm_proxy.S.
//
// Normally every export goes to the system winmm.dll. With chain loading ([Chain] in BetterCamera.ini)
// another mod that also ships as winmm.dll can run too: the user renames its file and names it in
// Forward=, and its exports are used instead (it forwards to the system winmm.dll itself). An export it
// doesn't have, or one that points back into BetterCamera, still goes to the system winmm.dll.
// Load= names more DLLs to load (mods that use winmm.dll only as a way into the game).
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "log.h"

extern "C" void* g_winmm[];
extern "C" const char* const g_winmm_names[];

// Proxy_Load runs before the log is open: what happened is kept here and written by Proxy_LogChain.
static char g_notes[8][300];
static int g_noteCount;
static void Note(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void Note(const char* fmt, ...) {
    if (g_noteCount >= 8) return;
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

// A DLL that imports "winmm.dll" by name gets BetterCamera itself (the game folder's winmm.dll is the one
// already loaded), so forwarding to it would loop forever.
static bool ImportsWinmm(HMODULE m) {
    auto base = (const BYTE*)m;
    auto nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto d = (const IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++)
        if (!_stricmp((const char*)(base + d->Name), "winmm.dll")) return true;
    return false;
}

// "name.dll" = next to BetterCamera; "C:\..." or "\\..." = as written
static void Resolve(const char* dir, const char* name, char* out, size_t n) {
    if (strchr(name, ':') || (name[0] == '\\' && name[1] == '\\')) snprintf(out, n, "%s", name);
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
            int used = 0, total = 0;
            for (int i = 0; g_winmm_names[i]; i++, total++) {
                void* p = (void*)GetProcAddress(m, g_winmm_names[i]);
                if (p && !InModule(self, p)) { g_winmm[i] = p; used++; }
            }
            Note("chain: Forward=%s loaded, %d of %d winmm exports go through it (the rest to Windows)", fwd, used, total);
        }
    }

    char list[1024] = {};
    GetPrivateProfileStringA("Chain", "Load", "", list, sizeof list, ini);
    for (char* tok = strtok(list, ",;"); tok; tok = strtok(nullptr, ",;")) {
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
}
