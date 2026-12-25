// BetterCamera - WoW style mouse camera for Neverwinter Nights: Enhanced Edition and Diamond Edition.
// Start-up of both; what differs is behind G::Init, MouseLook_Install and CameraMode_Init.
// Loaded as winmm.dll next to nwmain.exe (forwards everything to the system winmm.dll, or through
// another mod's winmm.dll with [Chain] in BetterCamera.ini - see src/proxy.cpp).
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "config.h"
#include "edition.h"
#include "log.h"
#include "mouselook.h"
#include "cameramode.h"
#include "version.h"

void Proxy_Load();
void Proxy_LogChain();

static void Init() {
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    const char* base = strrchr(exe, '\\');
    base = base ? base + 1 : exe;
    if (_stricmp(base, "nwmain.exe") != 0) return;     // only inside the game client
    char dir[MAX_PATH];
    strcpy(dir, exe);
    *strrchr(dir, '\\') = 0;
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\BetterCamera.log", dir);
    Log_Init(path);
    Log("BetterCamera " BC_VERSION_STR " for %s (built " __DATE__ " " __TIME__ ") in %s", G::kEdition, exe);
    snprintf(path, sizeof path, "%s\\BetterCamera.ini", dir);
    Config_Load(path);
    Proxy_LogChain();
    if (!g_cfg.enabled) { Log("disabled in BetterCamera.ini"); return; }
    if (!G::Init()) { Log("this game build is not supported - BetterCamera does nothing"); return; }
    if (!MouseLook_Install()) { Log("hooks failed - BetterCamera does nothing"); return; }
    CameraMode_Init();
    Log("ready");
}

// Only the first BetterCamera in a process (the game folder's winmm.dll) is the active one. A second copy,
// e.g. a renamed one named in [Chain], loads while the first is still in Proxy_Load, so the claim has to be
// made before that: the copy that claims first is the outer one.
static bool ClaimOnce() {
    char name[64];
    snprintf(name, sizeof name, "Local\\BetterCamera-%lu", GetCurrentProcessId());
    CreateMutexA(nullptr, FALSE, name);   // kept for the life of the process
    return GetLastError() != ERROR_ALREADY_EXISTS;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        bool active = ClaimOnce();
        Proxy_Load();                     // every copy forwards winmm calls
        if (active) Init();
    }
    return TRUE;
}
