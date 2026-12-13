#include "cameramode.h"
#include "config.h"
#include "log.h"
#include "scan.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {
constexpr int64_t kDrivingMode = 2;        // camera.mode value of the game's "Driving Camera Mode"
constexpr uint32_t kDrivingLabel = 0x1f21; // dialog.tlk: "Driving Camera Mode" (TLK ids do not change between builds)

// MSVC std::string (x64): 16-byte small buffer / pointer, size, capacity
struct MsvcString {
    union { char buf[16]; char* ptr; };
    size_t size, cap;
};
struct ExoString { char* str; uint32_t len; };  // CExoString

void** g_pExoBase = nullptr;    // CExoBase*; [0] = CExoConfig*
void** g_pTlkTable = nullptr;   // CTlkTable*
int64_t (*Config_GetInt)(void* cfg, const MsvcString& key, bool) = nullptr;
void (*ExoString_Ctor)(ExoString*, const char*) = nullptr;
void (*Tlk_SetOverride)(void* tlk, uint32_t strref, const ExoString& text) = nullptr;
int (*o_TlkOpenFile)(void*, void*) = nullptr;
int (*o_TlkReload)(void*) = nullptr;
void (*o_TlkClearOverrides)(void*) = nullptr;

bool g_active = false;
double g_nextPoll = 0;
LARGE_INTEGER g_freq = {};

double Now() {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return double(t.QuadPart) / double(g_freq.QuadPart);
}

void ApplyLabel(void* tlk) {
    if (!tlk || !Tlk_SetOverride || !g_cfg.modeName[0]) return;
    ExoString s = {};
    ExoString_Ctor(&s, g_cfg.modeName);    // the TLK keeps its own copy; this small one is left alone
    Tlk_SetOverride(tlk, kDrivingLabel, s);
}

// the TLK is (re)loaded at start-up, on language change and for modules with their own TLK: rename after each
int hk_TlkOpenFile(void* tlk, void* name) { int r = o_TlkOpenFile(tlk, name); ApplyLabel(tlk); return r; }
int hk_TlkReload(void* tlk) { int r = o_TlkReload(tlk); ApplyLabel(tlk); return r; }
void hk_TlkClearOverrides(void* tlk) { o_TlkClearOverrides(tlk); ApplyLabel(tlk); }

bool Hook(const char* exportName, void* detour, void** orig) {
    void* p = Scan::Export(exportName);
    if (!p) { Log("missing export %s", exportName); return false; }
    if (MH_CreateHook(p, detour, orig) != MH_OK || MH_EnableHook(p) != MH_OK) { Log("hook %s failed", exportName); return false; }
    return true;
}
}  // namespace

bool CameraMode_Init() {
    QueryPerformanceFrequency(&g_freq);
    if (!g_cfg.onlyInDrivingMode) { Log("camera mode: the mouse camera works in every camera mode"); g_active = true; return true; }
    g_pExoBase = (void**)Scan::Export("?g_pExoBase@@3PEAVCExoBase@@EA");
    g_pTlkTable = (void**)Scan::Export("?g_pTlkTable@@3PEAVCTlkTable@@EA");
    Config_GetInt = (int64_t (*)(void*, const MsvcString&, bool))Scan::Export(
        "??$Get@_J@CExoConfig@@QEAA_JAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@_N@Z");
    ExoString_Ctor = (void (*)(ExoString*, const char*))Scan::Export("??0CExoString@@QEAA@PEBD@Z");
    Tlk_SetOverride = (void (*)(void*, uint32_t, const ExoString&))Scan::Export("?SetOverride@CTlkTable@@QEAAXIAEBVCExoString@@@Z");
    if (!g_pExoBase || !Config_GetInt) {
        Log("camera mode: CExoConfig not found - the mouse camera works in every camera mode");
        g_cfg.onlyInDrivingMode = false; g_active = true;
        return true;
    }
    if (ExoString_Ctor && Tlk_SetOverride && g_pTlkTable) {
        bool ok = Hook("?OpenFile@CTlkTable@@QEAAHVCExoString@@@Z", (void*)hk_TlkOpenFile, (void**)&o_TlkOpenFile) &&
                  Hook("?Reload@CTlkTable@@QEAAHXZ", (void*)hk_TlkReload, (void**)&o_TlkReload) &&
                  Hook("?ClearOverrides@CTlkTable@@QEAAXXZ", (void*)hk_TlkClearOverrides, (void**)&o_TlkClearOverrides);
        if (*g_pTlkTable) ApplyLabel(*g_pTlkTable);   // already loaded (normally not yet: we start before the game)
        Log(ok ? "camera mode: \"Driving Camera Mode\" is shown as \"%s\"" : "camera mode: could not rename the Driving entry (%s)", g_cfg.modeName);
    } else Log("camera mode: TLK exports missing, the Driving entry keeps its name");
    Log("camera mode: the mouse camera works while the game's camera mode is Driving (camera.mode = 2)");
    return true;
}

bool CameraMode_Active() {
    if (!g_cfg.onlyInDrivingMode) return true;
    double now = Now();
    if (now < g_nextPoll) return g_active;
    g_nextPoll = now + 0.25;
    void* base = *g_pExoBase;
    void* cfg = base ? *(void**)base : nullptr;
    if (!cfg) return g_active = false;
    MsvcString key = {};
    static const char kKey[] = "camera.mode";
    memcpy(key.buf, kKey, sizeof kKey);
    key.size = sizeof kKey - 1; key.cap = 15;
    bool active = Config_GetInt(cfg, key, false) == kDrivingMode;
    if (active != g_active) Log("camera mode %s", active ? "Driving: mouse camera on" : "changed: mouse camera off");
    return g_active = active;
}
