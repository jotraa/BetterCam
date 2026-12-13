// BetterCamera - World of Warcraft style mouse camera for NWN:EE
//
//  RMB held + drag : camera follows the mouse, the hero turns to face where the camera looks
//  LMB held + drag : camera orbits the hero (the hero keeps facing where it was)
//  LMB + RMB       : run forward (the game's own forward key is pressed for you)
//  a click without dragging still does what it always did (move / attack / use, radial menu)
//  clicks on the interface (panels, quickbar, radial menu, spell targeting) are never touched
//
// How:
//  * SDL_PollEvent (the game's event pump) is hooked through SDL2's dynapi slot: mouse buttons,
//    motion and the forward key are watched, and while the camera is being turned the motion is
//    taken away from the game and SDL relative mode hides and frees the pointer.
//  * CGuiMan::HandleL/RMouseDown is the game asking its interface "is this click yours?" right before
//    acting on the world. A world click with the button still held is answered "taken" (so nothing
//    happens yet); when the button comes up without a drag the press is replayed so the game does
//    exactly what it would have done.
//  * CAurBehaviorCameraFollow::Control is the game camera's per-frame update; mouse movement is
//    added to its one-shot yaw / pitch inputs, and the camera's look direction is read back.
//  * The hero is turned the way the game turns it in place (wanted facing + facing message) or,
//    while walking, through the keyboard-drive update (orientation + "send now").
#include "mouselook.h"
#include "cameramode.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "scan.h"
#include "MinHook.h"
#include <windows.h>
#include <cmath>
#include <cstring>

namespace {

double Now() {
    static LARGE_INTEGER f = {}, t0 = {};
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); }
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return double(t.QuadPart - t0.QuadPart) / double(f.QuadPart);
}

enum { BL = 0, BR = 1 };

struct Button {
    bool held = false;      // physically down (as SDL reported it)
    bool pending = false;   // the game wanted to act on the world: held back until we know click vs drag
    bool dragging = false;  // turning the camera
    bool replay = false;    // a held-back press was replayed: let the next world press through
    double replayTime = 0;
    SDL_Event down = {};    // the press, for replaying it
    int x = 0, y = 0;       // where it went down
};

struct State {
    Button b[2];
    bool look = false;          // relative mode on
    int restoreX = 0, restoreY = 0;
    uint32_t window = 0;        // SDL window id from the last mouse event
    uint32_t timestamp = 0;
    float yawAcc = 0, pitchAcc = 0;
    double lastControl = -10;   // last camera update (= we are in the game world)
    float fwdX = 0, fwdY = 1; double fwdTime = -10;
    // forward key
    bool runActive = false, realRunHeld = false;
    // hero turning
    float sentX = 0, sentY = 0; double lastSend = -10, lastDirty = -10; bool unsent = false;
    void* mainCam = nullptr;
    int strafeRun = 0;          // -1 / +1: a lone strafe key runs that way (hero faces it), 0 = off
    double strafeTime = -10;    // last drive update that strafe-ran
} S;

// events we hand to the game before polling SDL again
SDL_Event g_queue[16];
int g_qHead = 0, g_qCount = 0;
void Push(const SDL_Event& e) {
    if (g_qCount == 16) return;
    g_queue[(g_qHead + g_qCount++) & 15] = e;
}
bool Pop(SDL_Event* e) {
    if (!g_qCount) return false;
    *e = g_queue[g_qHead]; g_qHead = (g_qHead + 1) & 15; g_qCount--;
    return true;
}

int (*o_PollEvent)(SDL_Event*) = nullptr;
int (*o_Control)(void*, float) = nullptr;
int (*o_HandleLMouseDown)(void*, int) = nullptr;
int (*o_HandleRMouseDown)(void*) = nullptr;
void* (*o_GetEvents)(void*, int*, int, int) = nullptr;
int g_replayInFlight = 0;   // replayed presses the game has not read from CExoInput yet

bool InWorld() { return Now() - S.lastControl < 0.5; }
bool Active() { return g_cfg.enabled && CameraMode_Active(); }   // the Driving camera mode is selected
int Other(int i) { return i ^ 1; }
int ButtonIndex(uint8_t sdlButton) {
    return sdlButton == SDL_BUTTON_LEFT ? BL : sdlButton == SDL_BUTTON_RIGHT ? BR : -1;
}

// ---------------------------------------------------------------------------------------- hero
bool Driving(void* in) {
    for (size_t o : G::In_DriveKeys) if (F<int>(in, o)) return true;
    return false;
}

void TurnHero(bool force, bool always = false) {
    if ((!g_cfg.rightTurnsHero && !always) || !G::HeroTurnAvailable()) return;
    if (S.strafeRun) return;                      // the drive update faces the hero sideways itself
    double now = Now();
    if (now - S.fwdTime > 0.25) return;            // no fresh camera direction
    void* in = G::Internal();
    void* cre = G::Player();
    if (!in || !cre) return;
    if (!(F<uint8_t>(cre, G::Cre_DriveFlags) & 2) || !F<int>(cre, G::Cre_DriveOk)) return;  // not ours to steer now
    float fx = S.fwdX, fy = S.fwdY;
    Vec3 dir = {fx, fy, 0.0f};
    const float cos1 = 0.99999f;   // ~0.25 degree
    // turn the model right away, every frame: setting only the wanted facing (or doing it a few times a
    // second) lets the model catch up in steps, which shows as a stutter. Only the network side is throttled.
    Vec3 cur = F<Vec3>(cre, G::Cre_Orient);
    float l = sqrtf(cur.x * cur.x + cur.y * cur.y);
    if (force || l < 0.01f || (cur.x * fx + cur.y * fy) / l < cos1) {
        typedef void (*SetOrient)(void*, Vec3*);
        ((SetOrient)((*(void***)cre)[G::vSetOrientation / 8]))(cre, &dir);
    }
    F<Vec3>(cre, G::Cre_WantFacing1) = dir;
    F<Vec3>(cre, G::Cre_WantFacing2) = dir;
    if (!force && S.sentX * fx + S.sentY * fy > cos1) { S.unsent = false; return; }
    if (Driving(in)) {
        // walking with the keys: the drive update sends the creature's orientation; ask it to send soon
        if (!force && now - S.lastDirty < 0.05) { S.unsent = true; return; }
        F<int>(in, G::In_DriveDirty) = 1;
        S.lastDirty = now; S.sentX = fx; S.sentY = fy; S.unsent = false;
        return;
    }
    // standing: the facing message, as the game's turn keys send it (at most 10x a second)
    if (!force && now - S.lastSend < 0.1) { S.unsent = true; return; }
    void* msg = F<void*>(in, G::In_Message);
    if (!msg) return;
    float v[3] = {fx, fy, 0.0f};
    G::SendFacing(msg, v);
    S.lastSend = now; S.sentX = fx; S.sentY = fy; S.unsent = false;
}

// ---------------------------------------------------------------------------------------- look
void StartLook(int i) {
    Button& b = S.b[i];
    b.dragging = true;
    b.pending = false;
    if (S.look) return;
    S.look = true;
    S.restoreX = b.x; S.restoreY = b.y;
    S.sentX = S.sentY = 0;   // first turn always goes out
    G::SDL_SetRelativeMouseMode(1);
}

void EndLook() {
    if (!S.look) return;
    S.look = false;
    G::SDL_SetRelativeMouseMode(0);
    if (SDL_Window* w = G::SDL_GetWindowFromID(S.window)) G::SDL_WarpMouseInWindow(w, S.restoreX, S.restoreY);
}

void KeyEvent(bool down) {
    SDL_Event e = {};
    e.key.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.timestamp = S.timestamp;
    e.key.windowID = S.window;
    e.key.state = down ? 1 : 0;
    e.key.keysym.scancode = g_cfg.runScancode;
    e.key.keysym.sym = g_cfg.runKeycode;
    Push(e);
}

void UpdateRun() {
    bool want = g_cfg.bothRun && S.b[BL].dragging && S.b[BR].dragging;
    if (want == S.runActive) return;
    S.runActive = want;
    if (!S.realRunHeld) KeyEvent(want);    // with the real key held the game already moves
}

// once per frame, after the game emptied SDL's queue
void FrameTick() {
    Log_Tick();
    double now = Now();
    bool active = Active();
    if (S.look && (!InWorld() || !active)) { for (auto& b : S.b) b = Button(); EndLook(); }
    else if (!InWorld() || !active) for (auto& b : S.b) b.pending = false;   // left the world (or the mode) with a press held back: drop it
    for (auto& b : S.b) if (b.replay && now - b.replayTime > 1.0) b.replay = false;
    UpdateRun();
    if (S.b[BR].dragging || S.unsent) TurnHero(false);   // unsent: the last turn still has to reach the server
}

// true: give the event to the game
bool Filter(SDL_Event* e) {
    switch (e->type) {
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: {
        if (e->button.which == SDL_TOUCH_MOUSEID) return true;
        int i = ButtonIndex(e->button.button);
        if (i < 0) return true;
        S.window = e->button.windowID; S.timestamp = e->button.timestamp;
        Button& b = S.b[i];
        Button& o = S.b[Other(i)];
        if (e->type == SDL_MOUSEBUTTONDOWN) {
            b.held = true; b.pending = false; b.dragging = false;
            b.down = *e; b.x = e->button.x; b.y = e->button.y;
            // second button while the first one is turning (or about to): both turn the camera (and run)
            if (Active() && InWorld() && (o.dragging || o.pending) && (i == BR || g_cfg.leftOrbit)) {
                if (o.pending) StartLook(Other(i));
                StartLook(i);
                return false;
            }
            return true;                     // the game decides through HandleL/RMouseDown
        }
        b.held = false;
        if (b.dragging) {
            b.dragging = false;
            if (i == BR) TurnHero(true);
            if (!o.dragging) EndLook();
            UpdateRun();
            return true;                     // the release itself is harmless: nothing was pressed in the world
        }
        if (b.pending) {
            // a click after all: replay the press, then this release
            b.pending = false;
            b.replay = true; b.replayTime = Now();
            if (i == BL) g_replayInFlight++;   // the game only makes double-clicks of the left button
            SDL_Event d = b.down;
            d.button.timestamp = e->button.timestamp;
            Push(d);
            Push(*e);
            return false;
        }
        return true;
    }
    case SDL_MOUSEMOTION: {
        if (e->motion.which == SDL_TOUCH_MOUSEID) return true;
        S.window = e->motion.windowID; S.timestamp = e->motion.timestamp;
        if (S.look) {
            float s = g_cfg.sensitivity;
            float ps = g_cfg.pitchSensitivity > 0 ? g_cfg.pitchSensitivity : s;
            S.yawAcc += (g_cfg.invertX ? 1.0f : -1.0f) * e->motion.xrel * s;
            S.pitchAcc += (g_cfg.invertY ? 1.0f : -1.0f) * e->motion.yrel * ps;
            return false;
        }
        for (int i = 0; i < 2; i++) {
            Button& b = S.b[i];
            if (!b.pending) continue;
            int dx = e->motion.x - b.x, dy = e->motion.y - b.y;
            if (dx * dx + dy * dy >= g_cfg.dragThreshold * g_cfg.dragThreshold) {
                StartLook(i);
                return false;
            }
        }
        return true;
    }
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        if (e->key.keysym.scancode != g_cfg.runScancode) return true;
        S.realRunHeld = e->type == SDL_KEYDOWN;
        return !S.runActive;                 // while both buttons run, the real key changes nothing
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            bool wasRunning = S.runActive;
            for (auto& b : S.b) b = Button();
            EndLook();
            if (wasRunning) { S.runActive = false; if (!S.realRunHeld) KeyEvent(false); }
        }
        return true;
    }
    return true;
}

// ---------------------------------------------------------------------------------------- strafing
// The game's own sideways step is a slow walk; forward + sideways is a smooth run. With SmoothStrafe a
// lone strafe key (whatever it is bound to) runs the hero sideways relative to the camera: the hero
// faces that way and the drive update sees "forward" for that frame, while the camera holds still.
void (*o_UpdateDriveMode)(void*) = nullptr;

void hk_UpdateDriveMode(void* in) {
    int l = F<int>(in, G::In_StrafeL), r = F<int>(in, G::In_StrafeR);
    bool lone = (l != 0) != (r != 0) && !F<int>(in, G::In_DriveFwd) && !F<int>(in, G::In_DriveFwdRun) &&
                !F<int>(in, G::In_DriveBack);
    void* cre = nullptr;
    if (g_cfg.smoothStrafe && lone && Active() && InWorld() && Now() - S.fwdTime < 0.5 && G::HeroTurnAvailable())
        cre = G::Player();
    if (!cre || !(F<uint8_t>(cre, G::Cre_DriveFlags) & 2) || !F<int>(cre, G::Cre_DriveOk)) {
        if (S.strafeRun) {
            // strafe over: face where the camera looks again, or Driving mode swings the camera round
            S.strafeRun = 0;
            F<int>(in, G::In_DriveDirty) = 1;
            S.sentX = S.sentY = 0;
            TurnHero(true, true);
        }
        o_UpdateDriveMode(in);
        return;
    }
    int side = r ? 1 : -1;
    // camera right on the ground plane = (fy, -fx)
    Vec3 dir = {side * S.fwdY, -side * S.fwdX, 0.0f};
    Vec3 cur = F<Vec3>(cre, G::Cre_Orient);
    float cl = sqrtf(cur.x * cur.x + cur.y * cur.y);
    bool turn = cl < 0.01f || (cur.x * dir.x + cur.y * dir.y) / cl < 0.9985f;   // ~3 degrees
    if (turn || side != S.strafeRun) {
        typedef void (*SetOrient)(void*, Vec3*);
        ((SetOrient)((*(void***)cre)[G::vSetOrientation / 8]))(cre, &dir);
        F<Vec3>(cre, G::Cre_WantFacing1) = dir;
        F<Vec3>(cre, G::Cre_WantFacing2) = dir;
        if (side != S.strafeRun || Now() - S.lastDirty > 0.05) { F<int>(in, G::In_DriveDirty) = 1; S.lastDirty = Now(); }
    }
    S.strafeRun = side;
    S.strafeTime = Now();
    // this update sees "forward" instead of the strafe key; the keys' own state is put back after
    F<int>(in, G::In_StrafeL) = 0; F<int>(in, G::In_StrafeR) = 0;
    // 0x1b8 is the game's own forward key (run speed, or walk when the hero is set to walk);
    // 0x1b4 would move at walking speed like the backward key
    F<int>(in, G::In_DriveFwdRun) = 1;
    o_UpdateDriveMode(in);
    F<int>(in, G::In_DriveFwdRun) = 0;
    F<int>(in, G::In_StrafeL) = l; F<int>(in, G::In_StrafeR) = r;
}

// ---------------------------------------------------------------------------------------- hooks
int hk_PollEvent(SDL_Event* e) {
    if (!e) return g_qCount ? 1 : o_PollEvent(nullptr);
    if (Pop(e)) return 1;
    if (!g_cfg.enabled) return o_PollEvent(e);
    for (;;) {
        if (!o_PollEvent(e)) {
            FrameTick();
            return Pop(e) ? 1 : 0;
        }
        if (Filter(e)) return 1;
        if (Pop(e)) return 1;
    }
}

// the interface did not want the press: hold it back while the button is down
int WorldPress(int i, int guiResult) {
    Button& b = S.b[i];
    if (b.replay) { b.replay = false; return guiResult; }   // consumed even when the interface takes it
    if (guiResult) return guiResult;
    if (!Active() || !InWorld()) return guiResult;
    if (i == BL && !g_cfg.leftOrbit) return guiResult;
    if (!b.held) return guiResult;           // already released in the same frame: a plain click
    if (b.dragging) return 1;
    b.pending = true;
    return 1;
}
int hk_HandleLMouseDown(void* gm, int dbl) { return WorldPress(BL, o_HandleLMouseDown(gm, dbl)); }
int hk_HandleRMouseDown(void* gm) { return WorldPress(BR, o_HandleRMouseDown(gm)); }

// The game turns a second press of the same button within 350 ms and 2 px into a double-click
// (event value -1, CExoInput's own GetTickCount timing). The original press already reached it,
// so the replayed one would always count as a double-click: read it as a single press again.
void* hk_GetEvents(void* input, int* count, int a, int b) {
    void* ev = o_GetEvents(input, count, a, b);
    if (g_replayInFlight > 0 && ev && count && *count > 0) {
        for (int i = 0; i < *count && g_replayInFlight > 0; i++) {
            int& value = F<int>(ev, i * G::InputEvent_Size);
            if (value == -1) { value = 1; g_replayInFlight--; }
        }
        if (Now() - S.b[BL].replayTime > 1.0) g_replayInFlight = 0;
    }
    return ev;
}

void LogCamera(void* cam) {
    Log("camera %p: yaw %.1f pitch %.1f distance %.2f | yaw limit %g [%.1f %.1f] pitch limit %g [%.1f %.1f] distance limit %g [%.2f %.2f]",
        cam, F<float>(cam, G::Cam_Yaw), F<float>(cam, G::Cam_Pitch), F<float>(cam, G::Cam_Distance),
        F<float>(cam, G::Cam_YawLimited), F<float>(cam, G::Cam_YawMin), F<float>(cam, G::Cam_YawMax),
        F<float>(cam, G::Cam_PitchLimited), F<float>(cam, G::Cam_PitchMin), F<float>(cam, G::Cam_PitchMax),
        F<float>(cam, G::Cam_DistLimited), F<float>(cam, G::Cam_DistMin), F<float>(cam, G::Cam_DistMax));
}

// SDL_PollEvent: swap the dynapi slot every call of the game goes through. SDL fills its dynapi
// table on its first call (overwriting every slot), so this runs once the game is up: on the first
// camera update, from the same thread that pumps the events.
bool g_pollHooked = false;
void InstallPollHook() {
    g_pollHooked = true;
    void** slot = (void**)G::p_SDL_PollEvent_slot;
    void* cur = *slot;
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) { Log("SDL_PollEvent slot not writable"); return; }
    o_PollEvent = (int (*)(SDL_Event*))cur;
    *slot = (void*)hk_PollEvent;
    VirtualProtect(slot, sizeof(void*), old, &old);
    Log("hooked SDL_PollEvent (slot %p, was %p), thread %lu", (void*)slot, cur, GetCurrentThreadId());
}

int hk_Control(void* cam, float dt) {
    void* target = F<void*>(cam, G::Cam_Target);
    void* obj = F<void*>(cam, G::Cam_Object);
    if (!g_cfg.enabled || !target || !obj) return o_Control(cam, dt);
    if (!g_pollHooked) InstallPollHook();
    S.lastControl = Now();
    if (cam != S.mainCam) {
        S.mainCam = cam;
        if (g_cfg.logCamera) LogCamera(cam);
    }
    if (!Active()) { S.yawAcc = S.pitchAcc = 0; return o_Control(cam, dt); }   // another camera mode: the game's own
    if (!std::isnan(g_cfg.minPitch)) F<float>(cam, G::Cam_PitchMin) = g_cfg.minPitch;
    if (!std::isnan(g_cfg.maxPitch)) F<float>(cam, G::Cam_PitchMax) = g_cfg.maxPitch;
    if (!std::isnan(g_cfg.minZoom)) F<float>(cam, G::Cam_DistMin) = g_cfg.minZoom;
    if (!std::isnan(g_cfg.maxZoom)) F<float>(cam, G::Cam_DistMax) = g_cfg.maxZoom;
    // Driving mode swings the camera behind the hero through the yaw velocity: not while the hero runs
    // sideways (it would follow the hero round) or while the mouse turns the camera
    if (S.strafeRun || S.look) F<float>(cam, G::Cam_YawVel) = 0;
    if (S.yawAcc != 0 || S.pitchAcc != 0) {
        F<float>(cam, G::Cam_YawAdd) += S.yawAcc;
        F<float>(cam, G::Cam_PitchAdd) += S.pitchAcc;
        S.yawAcc = S.pitchAcc = 0;
    }
    int r = o_Control(cam, dt);
    // where the camera looks, on the ground plane: from the camera towards what it follows
    typedef Vec3* (*GetPos)(void*, Vec3*);
    Vec3 cp, tp;
    Vec3* c = ((GetPos)((*(void***)obj)[G::vAur_GetPosition / 8]))(obj, &cp);
    Vec3* t = ((GetPos)((*(void***)target)[G::vAur_GetPosition / 8]))(target, &tp);
    float dx = t->x - c->x, dy = t->y - c->y, l = sqrtf(dx * dx + dy * dy);
    if (l > 0.01f) { S.fwdX = dx / l; S.fwdY = dy / l; S.fwdTime = S.lastControl; }
    return r;
}

bool Hook(void* target, void* detour, void** orig, const char* name) {
    if (MH_CreateHook(target, detour, orig) != MH_OK || MH_EnableHook(target) != MH_OK) {
        Log("hook %s at %p failed", name, target);
        return false;
    }
    Log("hooked %s at %p", name, target);
    return true;
}
}  // namespace

// UpdateDriveMode is hooked at its one call site, not at its start: NWNPad hooks (and checks the
// first bytes of) the function itself, so both mods chain this way in either load order.
bool HookDriveCallSite() {
    if (!G::p_UpdateDriveMode || !g_cfg.smoothStrafe) return false;
    uintptr_t target = (uintptr_t)G::p_UpdateDriveMode, site = 0;
    int n = 0;
    for (uintptr_t p = Scan::TextLo(); p + 5 <= Scan::TextHi(); p++) {
        if (*(const uint8_t*)p == 0xE8 && Scan::Rel32(p) == target) { if (!n) site = p; n++; }
    }
    if (n != 1) { Log("UpdateDriveMode: %d call sites (want 1) - smooth strafing off", n); return false; }
    // a jump stub within +-2 GB of the call (rel32 reach): jmp [rip+0] ; dq hk_UpdateDriveMode
    uint8_t* stub = nullptr;
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity;
    for (uintptr_t a = (site & ~(gran - 1)) - gran; a > site - 0x7ff00000ULL && !stub; a -= gran)
        stub = (uint8_t*)VirtualAlloc((void*)a, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!stub) { Log("UpdateDriveMode: no memory near the game - smooth strafing off"); return false; }
    stub[0] = 0xFF; stub[1] = 0x25; *(uint32_t*)(stub + 2) = 0;
    *(void**)(stub + 6) = (void*)hk_UpdateDriveMode;
    o_UpdateDriveMode = (void (*)(void*))target;
    DWORD old;
    if (!VirtualProtect((void*)(site + 1), 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(int32_t*)(site + 1) = (int32_t)((intptr_t)stub - (intptr_t)(site + 5));
    VirtualProtect((void*)(site + 1), 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)site, 5);
    Log("hooked UpdateDriveMode call at %p (stub %p)", (void*)site, (void*)stub);
    return true;
}

bool MouseLook_Install() {
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) { Log("MinHook init failed (%d)", s); return false; }
    if (!Hook(G::p_CameraFollowControl, (void*)hk_Control, (void**)&o_Control, "CAurBehaviorCameraFollow::Control") ||
        !Hook(G::p_HandleLMouseDown, (void*)hk_HandleLMouseDown, (void**)&o_HandleLMouseDown, "CGuiMan::HandleLMouseDown") ||
        !Hook(G::p_HandleRMouseDown, (void*)hk_HandleRMouseDown, (void**)&o_HandleRMouseDown, "CGuiMan::HandleRMouseDown") ||
        !Hook(G::p_GetEvents, (void*)hk_GetEvents, (void**)&o_GetEvents, "CExoInput::GetEvents")) {
        MH_DisableHook(MH_ALL_HOOKS);
        return false;
    }
    HookDriveCallSite();
    // SDL_PollEvent is hooked on the first camera update (see InstallPollHook)
    return true;
}
