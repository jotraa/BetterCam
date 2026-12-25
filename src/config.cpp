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

// "Mouse5", "NumLock", "F1", "KP0", "R" ... -> Bind
static bool BindByName(const char* n, Bind& b) {
    b = Bind();
    if (!_strnicmp(n, "Mouse", 5)) {
        int m = atoi(n + 5);
        if (m != 2 && m != 4 && m != 5) return false;   // 1 / 3 are the camera buttons
        b.mouse = true; b.code = m;
        return true;
    }
    int sc, kc;
    if (KeyByName(n, sc, kc)) {                       // letters, digits, Space, arrows, KP8
        b.code = sc;
        b.text = (sc >= 4 && sc <= 39) || sc == 44 || sc == 96;   // the arrows don't type
        return true;
    }
    if ((n[0] == 'F' || n[0] == 'f') && n[1] >= '1' && n[1] <= '9') {
        int f = atoi(n + 1);
        if (f >= 1 && f <= 12) { b.code = 57 + f; return true; }             // F1 = 58
    }
    if (!_strnicmp(n, "KP", 2) && n[2] >= '0' && n[2] <= '9' && !n[3]) {
        b.code = n[2] == '0' ? 98 : 88 + (n[2] - '0'); b.text = true;       // KP1 = 89 ... KP9 = 97, KP0 = 98
        return true;
    }
    struct K { const char* n; int sc; bool text; };
    static const K keys[] = {
        {"NumLock", 83, false}, {"CapsLock", 57, false}, {"Tab", 43, false}, {"Grave", 53, true},
        {"Insert", 73, false}, {"Home", 74, false}, {"PageUp", 75, false}, {"Delete", 76, false},
        {"End", 77, false}, {"PageDown", 78, false}, {"KPDivide", 84, true}, {"KPMultiply", 85, true},
        {"KPMinus", 86, true}, {"KPPlus", 87, true}, {"KPEnter", 88, false}, {"KPPeriod", 99, true},
    };
    for (auto& k : keys) if (!_stricmp(k.n, n)) { b.code = k.sc; b.text = k.text; return true; }
    return false;
}

static void Trim(char* s) {
    char* a = s;
    while (*a == ' ' || *a == '\t') a++;
    memmove(s, a, strlen(a) + 1);
    for (size_t n = strlen(s); n && (s[n - 1] == ' ' || s[n - 1] == '\t'); ) s[--n] = 0;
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
    char ar[128] = {};
    GetPrivateProfileStringA("Mouse", "AutoRun", "Mouse4", ar, sizeof ar, ini);
    c.autoRunCount = 0;
    char key[32] = {};
    GetPrivateProfileStringA("Mouse", "ForwardKey", "W", key, sizeof key, ini);
    if (!KeyByName(key, c.runScancode, c.runKeycode)) Log("ForwardKey=%s not understood, using W", key);
    {
        char list[128];
        strcpy(list, ar);
        for (char* t = strtok(list, ","); t; t = strtok(nullptr, ",")) {
            Trim(t);
            if (!t[0]) continue;
            Bind b;
            if (!BindByName(t, b)) { Log("AutoRun: %s not understood (e.g. Mouse4, Mouse5, Mouse2, NumLock, F5, KP0, R)", t); continue; }
            if (!b.mouse && b.code == c.runScancode) { Log("AutoRun: %s is the forward key, skipped", t); continue; }
            if (c.autoRunCount < 4) c.autoRun[c.autoRunCount++] = b;
            else Log("AutoRun: only 4 buttons / keys, %s skipped", t);
        }
    }
    c.minPitch = getf("Camera", "MinPitch", NAN, ini);
    c.maxPitch = getf("Camera", "MaxPitch", 170.0f, ini);   // past 90 = below the hero's head, looking up (WoW)
    c.minZoom = getf("Camera", "MinZoom", NAN, ini);
    c.maxZoom = getf("Camera", "MaxZoom", NAN, ini);
    c.zoomSmoothing = getf("Camera", "ZoomSmoothing", 0.12f, ini);
    if (c.zoomSmoothing < 0) c.zoomSmoothing = 0;
    c.firstPerson = geti("Camera", "FirstPerson", 1, ini) != 0;
    c.fpEyeHeight = geti("Camera", "FirstPersonEyeHeight", 1, ini) != 0;
    c.fpEyeOffset = getf("Camera", "FirstPersonEyeOffset", 0.0f, ini) / 100.0f;   // cm
    c.fpBody = geti("Camera", "FirstPersonBody", 0, ini) != 0;
    c.fogDistance = getf("Camera", "FogDistance", 0.0f, ini);
    if (!(c.fogDistance > 0)) c.fogDistance = 0;
    if (c.fogDistance > 1000) c.fogDistance = 1000;
    c.followBehind = geti("Camera", "FollowBehind", 0, ini) != 0;
    c.logCamera = geti("Camera", "LogLimits", 1, ini) != 0;
    c.logDrive = geti("Debug", "LogDrive", 0, ini) != 0;
    c.logFrames = geti("Debug", "LogFrames", 0, ini) != 0;
    c.onlyInDrivingMode = geti("CameraMode", "ReplaceDrivingMode", 1, ini) != 0;
    GetPrivateProfileStringA("CameraMode", "Name", "Modern (WoW) Camera", c.modeName, sizeof c.modeName, ini);
    Log("config: enabled=%d sens=%.3f pitchSens=%.3f invert=%d/%d drag=%d turnHero=%d leftOrbit=%d bothRun=%d forward=%s autoRun=%s",
        c.enabled, c.sensitivity, c.pitchSensitivity, c.invertX, c.invertY, c.dragThreshold, c.rightTurnsHero,
        c.leftOrbit, c.bothRun, key, ar);
}
