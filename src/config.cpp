#include "config.h"
#include "log.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

Config g_cfg;

static int geti(const char* s, const char* k, int def, const char* ini) {
    return GetPrivateProfileIntA(s, k, def, ini);
}
// empty or missing = def
static float getf(const char* s, const char* k, float def, const char* ini) {
    char v[64] = {};
    GetPrivateProfileStringA(s, k, "", v, sizeof v, ini);
    if (!v[0]) return def;
    char* end = nullptr;
    float f = strtof(v, &end);
    return end != v ? f : def;
}

// "W", "Up", "Space" ... -> SDL2 scancode and keycode
static bool KeyByName(const char* n, int& sc, int& kc) {
    if (n[0] && !n[1]) {
        char c = n[0];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c >= 'A' && c <= 'Z') { sc = 4 + (c - 'A'); kc = 'a' + (c - 'A'); return true; }
        if (c >= '1' && c <= '9') { sc = 30 + (c - '1'); kc = c; return true; }
        if (c == '0') { sc = 39; kc = '0'; return true; }
    }
    struct K { const char* n; int sc, kc; };
    static const K keys[] = {
        {"Up", 82, 0x40000052}, {"Down", 81, 0x40000051}, {"Left", 80, 0x40000050}, {"Right", 79, 0x4000004F},
        {"Space", 44, ' '}, {"KP8", 96, 0x40000060},
    };
    for (auto& k : keys) if (!_stricmp(k.n, n)) { sc = k.sc; kc = k.kc; return true; }
    return false;
}

void Config_Load(const char* ini) {
    Config& c = g_cfg;
    c.enabled = geti("General", "Enabled", 1, ini) != 0;
    c.sensitivity = getf("Mouse", "Sensitivity", 0.25f, ini);
    c.pitchSensitivity = getf("Mouse", "PitchSensitivity", 0.0f, ini);
    c.invertX = geti("Mouse", "InvertX", 0, ini) != 0;
    c.invertY = geti("Mouse", "InvertY", 0, ini) != 0;
    c.dragThreshold = geti("Mouse", "DragThreshold", 4, ini);
    c.rightTurnsHero = geti("Mouse", "RightButtonTurnsHero", 1, ini) != 0;
    c.leftOrbit = geti("Mouse", "LeftButtonOrbits", 1, ini) != 0;
    c.bothRun = geti("Mouse", "BothButtonsRun", 1, ini) != 0;
    c.smoothStrafe = geti("Mouse", "SmoothStrafe", 1, ini) != 0;
    char key[32] = {};
    GetPrivateProfileStringA("Mouse", "ForwardKey", "W", key, sizeof key, ini);
    if (!KeyByName(key, c.runScancode, c.runKeycode)) Log("ForwardKey=%s not understood, using W", key);
    c.minPitch = getf("Camera", "MinPitch", NAN, ini);
    c.maxPitch = getf("Camera", "MaxPitch", 170.0f, ini);   // past 90 = below the hero's head, looking up (WoW)
    c.minZoom = getf("Camera", "MinZoom", NAN, ini);
    c.maxZoom = getf("Camera", "MaxZoom", NAN, ini);
    c.followBehind = geti("Camera", "FollowBehind", 0, ini) != 0;
    c.logCamera = geti("Camera", "LogLimits", 1, ini) != 0;
    c.logDrive = geti("Debug", "LogDrive", 0, ini) != 0;
    c.onlyInDrivingMode = geti("CameraMode", "ReplaceDrivingMode", 1, ini) != 0;
    GetPrivateProfileStringA("CameraMode", "Name", "Modern (WoW) Camera", c.modeName, sizeof c.modeName, ini);
    Log("config: enabled=%d sens=%.3f pitchSens=%.3f invert=%d/%d drag=%d turnHero=%d leftOrbit=%d bothRun=%d forward=%s",
        c.enabled, c.sensitivity, c.pitchSensitivity, c.invertX, c.invertY, c.dragThreshold, c.rightTurnsHero,
        c.leftOrbit, c.bothRun, key);
}
