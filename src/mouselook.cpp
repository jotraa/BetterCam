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
//  * Zooming in past the closest distance goes to first person: the distance drops to almost 0 (the camera
//    sits at the point it looks at, above the hero's head) and Gob::Render skips the hero's model.
//  * The game's dialogue zoom does nothing in the Driving camera mode: its per-frame update is run as if
//    another mode was selected, and what it asks of the camera (yaw velocity, zoom) is let through.
//    The camera then looks from the height of the model's eyes: its head node, wherever the animation has it.
//    With FirstPersonBody the model is drawn, but its head node (and all that hangs on it) is switched off
//    while the frame is drawn, and the camera sits where the head is.
//  * Fog: the area's fog range and the camera's far clip are moved out only while a frame is drawn (and while
//    the game looks for what is under the pointer), so the game never sees or adds to the changed values.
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
#include <cstdio>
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
    float heroYaw = NAN;
    // looking up (pitch past 90): the zoom the player chose, and what the last frame measured
    float wantDist = 0, wroteDist = 0, gameDistMin = NAN;
    float camDzPerDist = 0, camTargetZ = 0, groundZ = 0; bool camValid = false;        // the hero's yaw at the last camera update (FollowBehind=0)
    double lastControl = -10;   // last camera update (= we are in the game world)
    // first person: the camera at the hero's head, the hero's model (the camera target) not drawn
    bool firstPerson = false;
    // smooth zoom (WoW): wheel input waiting to be handed to the camera, a bit every frame
    float zoomPending = 0, zoomStep = 0; double zoomTime = 0;
    double dialogTime = -10;
    void* dialogCam = nullptr;          // the client camera, when the dialogue zoom ran since the last camera update
    void* volatile hideGob = nullptr;   // the model Gob::Render skips (only compared, never used)
    volatile int hideHits = 0;          // how often it was skipped (logged once, to see that it works)
    double fpSince = 0; bool fpReported = false;
    float eyeZ = NAN; double eyeTime = 0;   // first person: eye height above the camera target (smoothed)
    void* bodyGob = nullptr;                // first person with the body shown: the model whose head is not drawn
    float eyeX = 0, eyeY = 0;               // where its head is, from the camera target (smoothed)
    float viewDist = 0;                     // the camera distance in any camera mode (for the fog)
    void* camObj = nullptr;                 // the game camera (its CAurObject)
    float yawToHeading = 0; bool yawKnown = false;   // the camera yaw -> the heading it looks along
    float fwdX = 0, fwdY = 1; double fwdTime = -10;
    // forward key
    bool runActive = false, realRunHeld = false;
    bool autoRun = false, backWasHeld = false;       // autorun toggled on (AutoRunButton): runs until toggled off, forward / back or leaving the world
    // hero turning
    float sentX = 0, sentY = 0; double lastSend = -10, lastDirty = -10; bool unsent = false;
    void* mainCam = nullptr;
    int strafeRun = 0;          // -1 / +1: a lone strafe key runs that way (hero faces it), 0 = off
    double strafeTime = -10;    // last drive update that strafe-ran
    // the hero's heading: what "forward" means for the keys. Only the right button (camera) and the keyboard
    // turn keys change it (and moving by clicking), never the sideways turns of a strafe
    float baseX = 0, baseY = 0;
    double strafeEnd = -10;     // when the last strafe (and its turn back) finished
    float hpX = 0, hpY = 0;     // hero position at the last update (to see click-to-move)
    bool restore = false;       // a strafe ended: face the base again once the hero has stopped
    double restoreSince = 0; float lastPX = 0, lastPY = 0; int still = 0;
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
void (*o_GobRender)(void*, bool) = nullptr;
int (*o_Control)(void*, float) = nullptr;
void (*o_RenderScene)(void*) = nullptr;
int (*o_HitCheck)(void*, int, int, void*, void*) = nullptr;
int (*o_UpdateDialogCamera)(void*, float) = nullptr;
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
    if (g_cfg.logDrive) Log("mod: %s the forward key (autorun / both buttons run)", down ? "presses" : "releases");
    SDL_Event e = {};
    e.key.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.timestamp = S.timestamp;
    e.key.windowID = S.window;
    e.key.state = down ? 1 : 0;
    e.key.keysym.scancode = g_cfg.runScancode;
    e.key.keysym.sym = g_cfg.runKeycode;
    Push(e);
}

void SetAutoRun(bool on, const char* why) {
    if (S.autoRun == on) return;
    S.autoRun = on;
    Log("autorun %s (%s)", on ? "on" : "off", why);
}

// an AutoRun button / key: toggles on press (in the game world, Driving mode); the game sees neither the press
// nor its release. Returns true when the event was used.
bool AutoRunBind(bool mouse, int code, bool down, bool repeat) {
    for (int k = 0; k < g_cfg.autoRunCount; k++) {
        Bind& b = g_cfg.autoRun[k];
        if (b.mouse != mouse || b.code != code) continue;
        if (!down) { bool used = b.held; b.held = false; return used; }
        if (repeat) return b.held;
        bool typing = b.text && G::SDL_IsTextInputActive && G::SDL_IsTextInputActive();
        if (!Active() || !InWorld() || typing) { b.held = false; return false; }
        b.held = true;
        SetAutoRun(!S.autoRun, mouse ? "button" : "key");
        return true;
    }
    return false;
}

void UpdateRun() {
    bool want = (g_cfg.bothRun && S.b[BL].dragging && S.b[BR].dragging) || S.autoRun;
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
    void* in = G::Internal();
    bool back = in && F<int>(in, G::In_DriveKeys[2]);
    if (S.autoRun) {
        if (!active || !InWorld()) SetAutoRun(false, "left the game world or the camera mode");
        else if (back && !S.backWasHeld) SetAutoRun(false, "back key");   // a new press: back held from before doesn't count
    }
    S.backWasHeld = back;
    UpdateRun();
    if (S.b[BR].dragging || S.unsent) TurnHero(false);   // unsent: the last turn still has to reach the server
}

// true: give the event to the game
bool Filter(SDL_Event* e) {
    switch (e->type) {
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: {
        if (e->button.which == SDL_TOUCH_MOUSEID) return true;
        if (AutoRunBind(true, e->button.button, e->type == SDL_MOUSEBUTTONDOWN, false)) {
            S.window = e->button.windowID; S.timestamp = e->button.timestamp;
            return false;
        }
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
        if (g_cfg.logDrive && !e->key.repeat) {
            int sc = e->key.keysym.scancode;
            char name[8];
            if (sc >= 4 && sc <= 29) snprintf(name, sizeof name, "%c", 'A' + sc - 4);
            else if (sc >= 30 && sc <= 39) snprintf(name, sizeof name, "%c", sc == 39 ? '0' : '1' + sc - 30);
            else snprintf(name, sizeof name, "#%d", sc);
            Log("key %s %s (scancode %d)", e->type == SDL_KEYDOWN ? "down" : "up  ", name, sc);
        }
        if (AutoRunBind(false, e->key.keysym.scancode, e->type == SDL_KEYDOWN, e->key.repeat)) {
            S.window = e->key.windowID; S.timestamp = e->key.timestamp;
            return false;
        }
        if (e->key.keysym.scancode != g_cfg.runScancode) return true;
        S.realRunHeld = e->type == SDL_KEYDOWN;
        // the forward key ends autorun (WoW); holding it on keeps walking, since the game's key stays down
        if (e->type == SDL_KEYDOWN && !e->key.repeat && S.autoRun) SetAutoRun(false, "forward key");
        return !S.runActive;                 // while both buttons run, the real key changes nothing
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            bool wasRunning = S.runActive;
            for (auto& b : S.b) b = Button();
            SetAutoRun(false, "window lost focus");
            for (int k = 0; k < g_cfg.autoRunCount; k++) g_cfg.autoRun[k].held = false;
            EndLook();
            if (wasRunning) { S.runActive = false; if (!S.realRunHeld) KeyEvent(false); }
            S.realRunHeld = false;           // its release may never arrive while the window is away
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

void FaceBase(void* in, void* cre, bool snap);

// keep the heading up to date (see S.baseX); runs on every drive update
void UpdateHeading(void* in, void* cre) {
    Vec3 o = F<Vec3>(cre, G::Cre_Orient);
    float ol = sqrtf(o.x * o.x + o.y * o.y);
    float x = F<float>(cre, G::Cre_Pos), y = F<float>(cre, G::Cre_Pos + 4);
    bool moved = fabsf(x - S.hpX) > 0.001f || fabsf(y - S.hpY) > 0.001f;
    S.hpX = x; S.hpY = y;
    if (ol < 0.01f) return;
    o.x /= ol; o.y /= ol;
    bool strafing = S.strafeRun || S.restore || F<int>(in, G::In_StrafeL) || F<int>(in, G::In_StrafeR);
    bool turnKeys = F<int>(in, G::In_TurnL) || F<int>(in, G::In_TurnR);
    const char* why = nullptr;
    float nx = S.baseX, ny = S.baseY;
    if (S.b[BR].dragging) { nx = S.fwdX; ny = S.fwdY; why = "right button"; }
    else if (turnKeys && !S.strafeRun) { nx = o.x; ny = o.y; why = "turn keys"; }
    else if (S.baseX == 0 && S.baseY == 0) { nx = o.x; ny = o.y; why = "start"; }
    else if (!strafing && !Driving(in) && moved && Now() - S.strafeEnd > 2.0) { nx = o.x; ny = o.y; why = "moved by clicking"; }
    if (!why) return;
    if (g_cfg.logDrive && (nx * S.baseX + ny * S.baseY) < 0.9998f)
        Log("mod: heading %.2f %.2f -> %.2f %.2f (%s)", S.baseX, S.baseY, nx, ny, why);
    S.baseX = nx; S.baseY = ny;
}

// W / S without a strafe: the game moves the way the hero faces; keep that the heading (a late facing
// update from the server can leave the hero sideways after a strafe)
void KeepHeading(void* in, void* cre) {
    if (S.strafeRun || S.restore || S.b[BR].dragging || (S.baseX == 0 && S.baseY == 0)) return;
    if (!Driving(in) || F<int>(in, G::In_StrafeL) || F<int>(in, G::In_StrafeR)) return;
    if (F<int>(in, G::In_TurnL) || F<int>(in, G::In_TurnR)) return;
    Vec3 o = F<Vec3>(cre, G::Cre_Orient);
    float ol = sqrtf(o.x * o.x + o.y * o.y);
    if (ol > 0.01f && (o.x * S.baseX + o.y * S.baseY) / ol > 0.9985f) return;
    if (g_cfg.logDrive) Log("mod: hero faced %.2f %.2f while moving, back to the heading %.2f %.2f", o.x, o.y, S.baseX, S.baseY);
    FaceBase(in, cre, true);
}

void FaceBase(void* in, void* cre, bool snap) {
    Vec3 b = {S.baseX, S.baseY, 0.0f};
    if (snap) {
        typedef void (*SetOrient)(void*, Vec3*);
        ((SetOrient)((*(void***)cre)[G::vSetOrientation / 8]))(cre, &b);
    }
    F<Vec3>(cre, G::Cre_WantFacing1) = b;
    F<Vec3>(cre, G::Cre_WantFacing2) = b;
    if (Driving(in)) { F<int>(in, G::In_DriveDirty) = 1; return; }   // the drive update sends it
    if (void* msg = F<void*>(in, G::In_Message)) {                     // standing: the facing message
        float v[3] = {b.x, b.y, 0.0f};
        G::SendFacing(msg, v);
        S.lastSend = Now(); S.sentX = b.x; S.sentY = b.y;
    }
}

// after a strafe: turn back once the hero stands still (or at once if another move key is pressed)
void RestoreFacing(void* in, void* cre) {
    if (!cre) { S.restore = false; return; }
    if (S.b[BR].dragging) {
        if (g_cfg.logDrive) Log("mod: turn back -> camera (right button)");
        S.restore = false; S.sentX = S.sentY = 0; TurnHero(true, true); return;
    }
    if (S.baseX == 0 && S.baseY == 0) { S.restore = false; return; }
    if (Driving(in)) {                                                      // W / S: go the way the hero faced
        if (g_cfg.logDrive) Log("mod: turn back now (another move key) -> %.2f %.2f", S.baseX, S.baseY);
        S.restore = false; S.strafeEnd = Now(); FaceBase(in, cre, true); return;
    }
    float px = F<float>(cre, G::Cre_Pos), py = F<float>(cre, G::Cre_Pos + 4);
    bool moved = fabsf(px - S.lastPX) > 0.001f || fabsf(py - S.lastPY) > 0.001f;
    S.lastPX = px; S.lastPY = py;
    S.still = moved ? 0 : S.still + 1;
    if (S.still >= 3 || Now() - S.restoreSince > 1.0) {
        if (g_cfg.logDrive) Log("mod: turn back (%s) -> %.2f %.2f", S.still >= 3 ? "hero stopped" : "timeout", S.baseX, S.baseY);
        S.restore = false; S.strafeEnd = Now(); FaceBase(in, cre, false);
    }
}

void hk_UpdateDriveMode(void* in) {
    int l = F<int>(in, G::In_StrafeL), r = F<int>(in, G::In_StrafeR);
    bool lone = (l != 0) != (r != 0) && !F<int>(in, G::In_DriveFwd) && !F<int>(in, G::In_DriveFwdRun) &&
                !F<int>(in, G::In_DriveBack);
    void* cre = nullptr;
    if (g_cfg.smoothStrafe && lone && Active() && InWorld() && Now() - S.fwdTime < 0.5 && G::HeroTurnAvailable())
        cre = G::Player();
    void* cre0 = G::HeroTurnAvailable() ? G::Player() : nullptr;   // for putting the facing back
    if (cre0 && (!(F<uint8_t>(cre0, G::Cre_DriveFlags) & 2) || !F<int>(cre0, G::Cre_DriveOk))) cre0 = nullptr;
    if (cre0 && g_cfg.smoothStrafe && Active()) { UpdateHeading(in, cre0); KeepHeading(in, cre0); }
    if (g_cfg.logDrive && cre0) {
        // after a strafe: where the hero is and faces, every 50 ms for 1.5 s (a step = it moves, a turn = it turns)
        // while any move / turn key is down (or the mod strafes, or turns back), and 1.5 s after: every 50 ms
        static double tEnd = -10, tNext = 0;
        static float px = 0, py = 0;
        bool busy = l || r || Driving(in) || F<int>(in, G::In_TurnL) || F<int>(in, G::In_TurnR) || S.strafeRun || S.restore;
        if (busy) tEnd = Now() + 1.5;
        if (Now() < tEnd && Now() >= tNext) {
            tNext = Now() + 0.05;
            Vec3 o = F<Vec3>(cre0, G::Cre_Orient);
            float x = F<float>(cre0, G::Cre_Pos), y = F<float>(cre0, G::Cre_Pos + 4);
            Log("  hero pos %.2f %.2f (moved %.2f) facing %.2f %.2f (yaw %.0f) | keys fwd%d run%d back%d L%d R%d turnL%d turnR%d | moving %d | rmb %d strafeRun %d restore %d base %.2f %.2f",
                x, y, sqrtf((x - px) * (x - px) + (y - py) * (y - py)), o.x, o.y, atan2f(o.y, o.x) * 57.29578f,
                F<int>(in, G::In_DriveFwd) != 0, F<int>(in, G::In_DriveFwdRun) != 0, F<int>(in, G::In_DriveBack) != 0, l != 0, r != 0,
                F<int>(in, G::In_TurnL) != 0, F<int>(in, G::In_TurnR) != 0, F<uint8_t>(cre0, 0x37e), S.b[BR].dragging, S.strafeRun,
                S.restore, S.baseX, S.baseY);
            px = x; py = y;
        }
    }
    if (g_cfg.logDrive) {
        // one line per change of the drive keys or of what the mod did with them
        static int last = -1;
        int flags = cre ? F<uint8_t>(cre, G::Cre_DriveFlags) : 0, ok = cre ? F<int>(cre, G::Cre_DriveOk) : 0;
        int st = (l != 0) | (r != 0) << 1 | (F<int>(in, G::In_DriveFwd) != 0) << 2 | (F<int>(in, G::In_DriveFwdRun) != 0) << 3 |
                 (F<int>(in, G::In_DriveBack) != 0) << 4 | (cre != nullptr) << 5 | ((flags & 2) != 0) << 6 | (ok != 0) << 7 |
                 (S.strafeRun != 0) << 8;
        if (st != last) {
            Log("drive: L%d R%d fwd%d run%d back%d | lone %d active %d world %d camAge %.2f | hero %d driveFlag %d driveOk %d | strafeRun %d dirty %d",
                l != 0, r != 0, F<int>(in, G::In_DriveFwd) != 0, F<int>(in, G::In_DriveFwdRun) != 0, F<int>(in, G::In_DriveBack) != 0,
                lone, Active(), InWorld(), Now() - S.fwdTime, cre != nullptr, (flags & 2) != 0, ok != 0, S.strafeRun,
                F<int>(in, G::In_DriveDirty));
            last = st;
        }
    }
    if (!cre || !(F<uint8_t>(cre, G::Cre_DriveFlags) & 2) || !F<int>(cre, G::Cre_DriveOk)) {
        if (S.strafeRun) {
            // strafe over: face where the camera looks again, or Driving mode swings the camera round
            S.strafeRun = 0;
            F<int>(in, G::In_DriveDirty) = 1;
            // the hero still slides on for a moment after the key comes up (the server stops it): turning it
            // back now makes that slide a sideways shuffle, so the turn waits until it stands still
            S.restore = true; S.restoreSince = Now(); S.still = 0;
            if (g_cfg.logDrive) Log("mod: strafe %s ended, turning back when the hero stops", S.strafeRun > 0 ? "right" : "left");
            if (cre0) { S.lastPX = F<float>(cre0, G::Cre_Pos); S.lastPY = F<float>(cre0, G::Cre_Pos + 4); }
        }
        if (S.restore) RestoreFacing(in, cre0);
        o_UpdateDriveMode(in);
        return;
    }
    int side = r ? 1 : -1;
    bool pending = S.restore;   // strafing again before the turn back: the base stays what it was
    S.restore = false;
    Vec3 cur = F<Vec3>(cre, G::Cre_Orient);
    float cl = sqrtf(cur.x * cur.x + cur.y * cur.y);
    if (S.baseX == 0 && S.baseY == 0) {   // no heading yet
        if (cl > 0.01f) { S.baseX = cur.x / cl; S.baseY = cur.y / cl; } else { S.baseX = S.fwdX; S.baseY = S.fwdY; }
    }
    // right of the base on the ground plane = (by, -bx)
    Vec3 dir = {side * S.baseY, -side * S.baseX, 0.0f};
    if (g_cfg.logDrive && side != S.strafeRun)
        Log("mod: strafe %s starts: base %.2f %.2f (%s), hero turns to %.2f %.2f", side > 0 ? "right" : "left", S.baseX, S.baseY,
            S.b[BR].dragging ? "camera" : pending ? "turn back pending" : "heading", dir.x, dir.y);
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
    if (G::EventSizeKnown && g_replayInFlight > 0 && ev && count && *count > 0) {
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

// FollowBehind=0: the camera stays where it was put, but the keyboard turn keys turn it together with the
// hero (as in WoW), by the hero's own turn since the last update
void FollowTurnKeys(void* cam) {
    void* in = G::Internal();
    void* cre = G::HeroTurnAvailable() ? G::Player() : nullptr;
    if (!G::VectorYaw || !in || !cre) { S.heroYaw = NAN; return; }
    Vec3 o = F<Vec3>(cre, G::Cre_Orient);
    if (o.x * o.x + o.y * o.y < 1e-4f) { S.heroYaw = NAN; return; }
    float yaw = G::VectorYaw(&o);
    bool turning = (F<int>(in, G::In_TurnL) || F<int>(in, G::In_TurnR)) && !S.look && !S.strafeRun;
    if (turning && !std::isnan(S.heroYaw)) {
        float d = yaw - S.heroYaw;
        while (d > 180) d -= 360;
        while (d < -180) d += 360;
        if (fabsf(d) < 45) F<float>(cam, G::Cam_YawAdd) += d;   // a big jump is a teleport or a script, not a key turn
    }
    S.heroYaw = yaw;
}

// the hero's model is not drawn in first person (nor what Gob::Render draws for it: attached items)
void hk_GobRender(void* gob, bool b) {
    if (gob && gob == S.hideGob) { S.hideHits = S.hideHits + 1; return; }
    o_GobRender(gob, b);
}

constexpr float kFirstPersonDist = 0.05f;   // the camera's distance in first person (0 would have no "behind")

void SetFirstPerson(bool on, const char* why) {
    if (S.firstPerson == on) return;
    S.firstPerson = on;
    S.hideGob = nullptr;
    S.fpSince = Now(); S.fpReported = false; S.hideHits = 0;
    S.zoomPending = 0;   // the rest of the zoom that got here is used up
    S.eyeZ = NAN; S.bodyGob = nullptr;
    Log("first person %s (%s)", on ? "on" : "off", why);
}

// The height of the model's eyes above its own position; NAN when the model has no head to go by.
float ModelEyeHeight(void* gob, float gobZ) {
    typedef int (*PartPos)(void*, const char*, Vec3*, void*);
    void* fn = (*(void***)gob)[G::vAur_GetPartPosition / 8];
    if (fn != G::p_GobPartPosition) return NAN;   // not a model, or another layout
    Vec3 p;
    // player races: the head's joint is at the base of the skull, the eyes about 10 cm up (all races' heads)
    if (((PartPos)fn)(gob, "head_g", &p, nullptr)) return p.z - gobZ + 0.10f;
    // creatures: markers for effects, above the skull
    if (((PartPos)fn)(gob, "head", &p, nullptr)) return (p.z - gobZ) * 0.85f;
    if (((PartPos)fn)(gob, "headconjure", &p, nullptr)) return (p.z - gobZ) * 0.8f;
    return NAN;
}

// a node of a model ("root" = all of it); only player races have a "head_g"
void* ModelPart(void* gob, const char* node) {
    if (!G::p_GobGetPart) return nullptr;
    void* fn = (*(void***)gob)[G::vAur_GetPart / 8];
    return fn == G::p_GobGetPart ? ((void* (*)(void*, const char*))fn)(gob, node) : nullptr;
}

// first person: follow the eyes, softly (idle breathing and footsteps would shake the view)
void UpdateEyes(void* target, const Vec3& at) {
    S.bodyGob = g_cfg.fpBody && o_RenderScene && ModelPart(target, "head_g") ? target : nullptr;
    if ((!g_cfg.fpEyeHeight && !S.bodyGob) || !G::FocusKnown) { S.eyeZ = NAN; return; }
    float e = ModelEyeHeight(target, at.z);
    float hx = 0, hy = 0;
    if (S.bodyGob) {   // running leans the head forward: stay with it, or the view is inside the chest
        typedef int (*PartPos)(void*, const char*, Vec3*, void*);
        Vec3 h;
        if (((PartPos)G::p_GobPartPosition)(target, "head_g", &h, nullptr)) { hx = h.x - at.x; hy = h.y - at.y; }
    }
    bool ok = e > 0.05f && e < 30.0f;             // false for NAN too
    double now = Now();
    if (!ok) { S.eyeZ = NAN; S.bodyGob = nullptr; return; }
    if (std::isnan(S.eyeZ)) {
        S.eyeZ = e; S.eyeX = hx; S.eyeY = hy;
        Log("first person: eyes at %.2f m%s", e, S.bodyGob ? ", body shown without its head" : "");
    } else {
        float k = 1.0f - expf(-(float)(now - S.eyeTime) / 0.15f);
        S.eyeZ += (e - S.eyeZ) * k; S.eyeX += (hx - S.eyeX) * k; S.eyeY += (hy - S.eyeY) * k;
    }
    S.eyeTime = now;
}

// The farther view, for as long as this object lives. Only for the game camera: portraits and other
// interface scenes have cameras of their own.
struct FarView {
    void* cam = nullptr; void* scene = nullptr;
    float farClip = 0, start = 0, end = 0;
    static int depth;
    explicit FarView(void* c) {
        if (depth++ || !g_cfg.enabled || !S.camObj || (char*)c + G::RCam_Object != (char*)S.camObj || !InWorld()) return;
        scene = F<void*>(c, G::RCam_Scene);
        if (!scene) return;
        farClip = F<float>(c, G::RCam_Far);
        start = F<float>(scene, G::Scene_FogStart); end = F<float>(scene, G::Scene_FogEnd);
        if (!(end > 1.0f)) return;
        float s = start, e = end;
        if (g_cfg.fogDistance > e) { s *= g_cfg.fogDistance / e; e = g_cfg.fogDistance; }
        // zoomed out past the game's own farthest distance: the fog must not swallow the hero
        float extra = S.viewDist - 25.0f;
        if (extra > 0) { s += extra; e += extra; }
        if (e <= end) return;
        cam = c;
        F<float>(c, G::RCam_Far) = farClip + (e - end);
        F<float>(scene, G::Scene_FogStart) = s; F<float>(scene, G::Scene_FogEnd) = e;
        static float logged = 0;
        if (g_cfg.logCamera && fabsf(logged - end) > 0.5f) { logged = end; Log("fog: the area's %.0f-%.0f m drawn as %.0f-%.0f m", start, end, s, e); }
    }
    ~FarView() {
        depth--;
        if (!cam) return;
        F<float>(cam, G::RCam_Far) = farClip;
        F<float>(scene, G::Scene_FogStart) = start; F<float>(scene, G::Scene_FogEnd) = end;
    }
};
int FarView::depth = 0;

// First person: a part of the hero's model switched off for as long as this object lives. Drawing: the head, when
// the body is shown (else Gob::Render skips the model). Picking: the camera is inside the head, so clicks must go
// through it, or through the whole model when that is hidden. The camera behaviour drops its target when the
// model goes away, so a model that is still the target is still there.
struct PartOff {
    void* part = nullptr; uint8_t was = 0;
    PartOff(void* c, bool picking) {
        if (!S.firstPerson || !G::p_GobGetPart || (!S.bodyGob && !picking) || !S.camObj || (char*)c + G::RCam_Object != (char*)S.camObj || !InWorld()) return;
        // an area change or a scripted camera may have replaced (freed) the behaviour the last Control() ran on
        if (G::CameraBehavior(c, -1) != S.mainCam) return;
        void* gob = F<void*>(S.mainCam, G::Cam_Target);
        if (!gob || (S.bodyGob && gob != S.bodyGob)) return;
        part = ModelPart(gob, S.bodyGob ? "head_g" : "root");
        if (!part) return;
        was = F<uint8_t>(part, G::Part_Enabled);
        F<uint8_t>(part, G::Part_Enabled) = 0;
    }
    ~PartOff() { if (part) F<uint8_t>(part, G::Part_Enabled) = was; }
};

void hk_RenderScene(void* cam) { FarView v(cam); PartOff p(cam, false); o_RenderScene(cam); }
int hk_HitCheck(void* cam, int x, int y, void* pos, void* info) { FarView v(cam); PartOff p(cam, true); return o_HitCheck(cam, x, y, pos, info); }

// "Enable Dialog Zoom": the game skips the zoom in the Driving camera mode, which is the one the mouse camera
// replaces. Nothing but that check reads the mode during this call.
int hk_UpdateDialogCamera(void* cc, float dt) {
    S.dialogCam = nullptr;
    void* in = G::Internal();
    void* opt = in ? F<void*>(in, 0) : nullptr;
    if (!opt || !F<uint8_t>(cc, G::Dlg_State) || !Active()) return o_UpdateDialogCamera(cc, dt);
    uint8_t& mode = F<uint8_t>(opt, G::Opt_CameraMode);
    uint8_t was = mode;
    if (was == 2) mode = 0;
    int r = o_UpdateDialogCamera(cc, dt);
    mode = was;
    S.dialogCam = cc; S.dialogTime = Now();
    return r;
}

int hk_Control(void* cam, float dt) {
    void* dlg = S.dialogCam;   // set again before the next camera update while a conversation moves the camera
    S.dialogCam = nullptr;
    if (cam != S.mainCam || Now() - S.dialogTime > 0.25) dlg = nullptr;   // from before an area change: may be gone
    void* target = F<void*>(cam, G::Cam_Target);
    void* obj = F<void*>(cam, G::Cam_Object);
    if (!g_cfg.enabled || !target || !obj) { S.hideGob = nullptr; return o_Control(cam, dt); }
    if (!g_pollHooked) InstallPollHook();
    S.lastControl = Now();
    S.camObj = obj;
    if (cam != S.mainCam) {
        S.mainCam = cam;
        SetFirstPerson(false, "new camera");
        S.zoomPending = 0; S.gameDistMin = NAN;   // the new camera's own closest distance
        if (g_cfg.logCamera) LogCamera(cam);
    }
    if (!Active()) {   // another camera mode: the game's own
        S.yawAcc = S.pitchAcc = 0;
        S.zoomPending = 0;
        if (S.firstPerson) {   // leave first person at the closest distance the game allows
            SetFirstPerson(false, "camera mode changed");
            F<float>(cam, G::Cam_Distance) = std::isnan(S.gameDistMin) ? 1.0f : S.gameDistMin;
            if (!std::isnan(S.gameDistMin)) F<float>(cam, G::Cam_DistMin) = S.gameDistMin;
        }
        S.viewDist = F<float>(cam, G::Cam_Distance);
        return o_Control(cam, dt);
    }
    if (!std::isnan(g_cfg.minPitch)) F<float>(cam, G::Cam_PitchMin) = g_cfg.minPitch;
    if (!std::isnan(g_cfg.maxPitch)) F<float>(cam, G::Cam_PitchMax) = g_cfg.maxPitch;
    if (!std::isnan(g_cfg.minZoom)) F<float>(cam, G::Cam_DistMin) = g_cfg.minZoom;
    if (!std::isnan(g_cfg.maxZoom)) F<float>(cam, G::Cam_DistMax) = g_cfg.maxZoom;
    // Driving mode swings the camera behind the hero through the yaw velocity: not while the hero runs
    // sideways (it would follow the hero round) or while the mouse turns the camera
    // (in a conversation it is the dialogue zoom turning the camera, until the player turns it)
    if (dlg) {
        void* in = G::Internal();
        bool keys = in && (F<int>(in, G::In_TurnL) || F<int>(in, G::In_TurnR));
        if (S.yawAcc != 0 || S.strafeRun || keys) F<int>(dlg, G::Dlg_UserTurned) = 1;
    }
    bool dlgTurn = dlg && !F<int>(dlg, G::Dlg_UserTurned);
    if (S.strafeRun || S.look || (!g_cfg.followBehind && !dlgTurn)) F<float>(cam, G::Cam_YawVel) = 0;
    if (!g_cfg.followBehind) FollowTurnKeys(cam);
    if (S.yawAcc != 0 || S.pitchAcc != 0) {
        F<float>(cam, G::Cam_YawAdd) += S.yawAcc;
        F<float>(cam, G::Cam_PitchAdd) += S.pitchAcc;
        S.yawAcc = S.pitchAcc = 0;
    }
    // Below the hero's head the camera would go under the ground: bring it in so it stays above the
    // ground under the hero, using how high the camera sat per unit of distance in the last frame.
    float d = F<float>(cam, G::Cam_Distance);
    if (S.wroteDist == 0 || fabsf(d - S.wroteDist) > 1e-4f) {   // the game or the player changed it
        S.wantDist = d;
        SetFirstPerson(false, "the game moved the camera");
    }
    if (std::isnan(S.gameDistMin)) S.gameDistMin = F<float>(cam, G::Cam_DistMin);
    float minD = std::isnan(g_cfg.minZoom) ? S.gameDistMin : g_cfg.minZoom;
    bool fpAllowed = g_cfg.firstPerson && G::ZoomKnown;
    if (S.firstPerson && !fpAllowed) SetFirstPerson(false, "off");
    // smooth zoom: the game multiplies the distance by f(zoom input), so handing the wheel's input over in
    // parts across frames ends at the same distance, only gliding there instead of jumping
    {
        double now = Now();
        float fdt = (float)(now - S.zoomTime);
        S.zoomTime = now;
        float raw = F<float>(cam, G::Cam_Zoom);   // > 0 = zoom in
        // the dialogue zoom's own input: it aims for an exact distance, so it is not smoothed, and it only
        // goes to first person when that is where the conversation started
        bool dlgZoom = dlg && !F<int>(dlg, G::Dlg_UserZoomed);
        bool fpEnter = !dlgZoom || (F<uint8_t>(dlg, G::Dlg_State) == 2 && F<float>(dlg, G::Dlg_SavedDist) < minD);
        // first person is decided from the wheel's direction, not from how far one frame moved the camera
        // (a smoothed notch can move it very little in its first frame)
        if (S.firstPerson && raw < 0) {
            SetFirstPerson(false, "zoomed out");               // back to the closest third-person distance
            S.wantDist = minD; raw = 0;
        } else if (S.firstPerson) raw = 0;                      // nothing closer than first person
        else if (fpAllowed && fpEnter && raw > 0 && S.wantDist <= minD * 1.001f) {
            SetFirstPerson(true, "zoomed in");
            S.wantDist = kFirstPersonDist; raw = 0;
        }
        if (g_cfg.zoomSmoothing > 0 && G::ZoomKnown && !dlgZoom) {
            if (raw != 0) S.zoomStep = fabsf(raw);
            // at the closest distance (third person) only fresh wheel input counts: the rest of a zoom that
            // got here is used up, so it never carries on into first person by itself
            if (!S.firstPerson && S.wantDist <= minD * 1.001f && S.zoomPending > 0) S.zoomPending = 0;
            S.zoomPending += raw;
            if (fdt <= 0 || fdt > 0.25f) fdt = 0.016f;
            float feed = S.zoomPending * (1.0f - expf(-fdt / g_cfg.zoomSmoothing));
            if (fabsf(S.zoomPending - feed) < 0.02f * S.zoomStep) feed = S.zoomPending;
            S.zoomPending -= feed;
            F<float>(cam, G::Cam_Zoom) = feed;
        } else { S.zoomPending = 0; F<float>(cam, G::Cam_Zoom) = raw; }
    }
    if (S.firstPerson) S.wantDist = kFirstPersonDist;
    float dist = S.wantDist;
    // only once the player has turned the camera past level (the game's own range is left alone)
    float pitchNow = F<float>(cam, G::Cam_Pitch) + S.pitchAcc;
    if (S.camValid && pitchNow > 90.0f && S.camDzPerDist < -0.01f) {
        float room = S.camTargetZ - (S.groundZ + 0.3f);                       // how far below the target it may go
        float floor = minD < 1.0f ? minD : 1.0f;                              // never into the hero
        float dmax = room > 0 ? room / -S.camDzPerDist : floor;
        if (dmax < floor) dmax = floor;
        if (dmax < dist) {
            dist = dmax;
            // held in close by the ground: the dialogue zoom could never get where it wants
            if (dlg) F<int>(dlg, G::Dlg_UserZoomed) = 1;
        }
    }
    F<float>(cam, G::Cam_DistMin) = dist < minD ? dist : minD;              // let the clamp go below the zoom limit
    F<float>(cam, G::Cam_Distance) = dist;
    typedef Vec3* (*GetPos)(void*, Vec3*);
    if (S.firstPerson) {
        Vec3 fp;
        UpdateEyes(target, *((GetPos)((*(void***)target)[G::vAur_GetPosition / 8]))(target, &fp));
    }
    bool eyes = S.firstPerson && !std::isnan(S.eyeZ);
    float focusZ = F<float>(cam, G::Cam_FocusZ);   // the game's own, put back right after
    if (eyes) F<float>(cam, G::Cam_FocusZ) = S.eyeZ + g_cfg.fpEyeOffset;
    bool body = eyes && S.bodyGob;
    float focusX = F<float>(cam, G::Cam_FocusX), focusY = F<float>(cam, G::Cam_FocusY), follow = F<float>(cam, G::Cam_FollowRate);
    if (body) {
        // in front of the neck, on the side the player looks to, and without the camera's lag: the body would run ahead
        bool dir = Now() - S.fwdTime < 0.25;
        F<float>(cam, G::Cam_FocusX) = S.eyeX + (dir ? S.fwdX * 0.15f : 0);
        F<float>(cam, G::Cam_FocusY) = S.eyeY + (dir ? S.fwdY * 0.15f : 0);
        F<float>(cam, G::Cam_FollowRate) = 1e6f;
    }
    int r = o_Control(cam, dt);
    if (eyes) F<float>(cam, G::Cam_FocusZ) = focusZ;
    if (body) {
        F<float>(cam, G::Cam_FocusX) = focusX; F<float>(cam, G::Cam_FocusY) = focusY;
        F<float>(cam, G::Cam_FollowRate) = follow;
    }
    float after = F<float>(cam, G::Cam_Distance);
    if (!S.firstPerson && fabsf(after - dist) > 1e-4f && dist > 0) {                    // the wheel zoomed: scale what the player wants
        S.wantDist *= after / dist;
        float mx = F<float>(cam, G::Cam_DistMax);
        if (S.wantDist > mx) S.wantDist = mx;
        if (S.wantDist < minD) S.wantDist = minD;
    }
    S.wroteDist = S.viewDist = after;
    // where the camera looks, on the ground plane: from the camera towards what it follows
    Vec3 cp, tp;
    Vec3* c = ((GetPos)((*(void***)obj)[G::vAur_GetPosition / 8]))(obj, &cp);
    Vec3* t = ((GetPos)((*(void***)target)[G::vAur_GetPosition / 8]))(target, &tp);
    float dx = t->x - c->x, dy = t->y - c->y, l = sqrtf(dx * dx + dy * dy);
    float camYaw = F<float>(cam, G::Cam_Yaw);
    if (!S.firstPerson && l > 0.3f && G::VectorYaw) {   // (in first person the camera can be in front of the hero)
        // remember how the camera yaw maps to the heading it looks along: in first person the camera sits
        // (almost) on top of what it follows, so that heading has to come from the yaw
        Vec3 f = {dx / l, dy / l, 0.0f};
        S.yawToHeading = G::VectorYaw(&f) - camYaw;
        S.yawKnown = true;
    }
    if (S.firstPerson && S.yawKnown) {
        // Yaw(Vector) is atan2(-x, y) in degrees: back to a direction
        float a = (camYaw + S.yawToHeading) * 0.017453293f;
        S.fwdX = -sinf(a); S.fwdY = cosf(a); S.fwdTime = S.lastControl;
    } else if (!S.firstPerson && l > 0.01f) { S.fwdX = dx / l; S.fwdY = dy / l; S.fwdTime = S.lastControl; }
    // first person: hide the model of what the camera follows (the hero)
    S.hideGob = S.firstPerson && o_GobRender && !S.bodyGob ? target : nullptr;
    if (S.firstPerson && !S.bodyGob && !S.fpReported && Now() - S.fpSince > 1.0) {
        S.fpReported = true;
        if (!o_GobRender) Log("first person: Gob::Render not hooked, the hero stays visible");
        else Log(S.hideHits ? "first person: the hero's model is hidden" : "first person: the hero's model was not seen being drawn (target %p)", target);
    }
    float cd = sqrtf(dx * dx + dy * dy + (c->z - t->z) * (c->z - t->z));
    S.camValid = false;
    if (cd > 0.05f) {
        S.camDzPerDist = (c->z - t->z) / cd;
        S.camTargetZ = t->z;
        void* hero = G::HeroTurnAvailable() ? G::Player() : nullptr;
        S.groundZ = hero ? F<float>(hero, G::Cre_Pos + 8) : t->z - 1.5f;
        S.camValid = true;
        static int logged = 0;
        if (g_cfg.logCamera && logged < 6) {
            // what the camera looks at, and how high it sits, at a few pitches (to check the looking-up clamp)
            static float lastP = -1000;
            float p = F<float>(cam, G::Cam_Pitch);
            if (fabsf(p - lastP) > 20) {
                Log("camera geometry: pitch %.1f distance %.2f | camera z %.2f target z %.2f hero z %.2f | rise per distance %.2f",
                    p, F<float>(cam, G::Cam_Distance), c->z, t->z, S.groundZ, S.camDzPerDist);
                lastP = p; logged++;
            }
        }
    }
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
    if (G::p_GobRender && G::ZoomKnown && g_cfg.firstPerson &&
        !Hook(G::p_GobRender, (void*)hk_GobRender, (void**)&o_GobRender, "Gob::Render"))
        o_GobRender = nullptr;   // first person still works, with the hero drawn
    // hooked even without FogDistance: zooming out past the game's own limit needs it too
    if (G::p_RenderScene && Hook(G::p_RenderScene, (void*)hk_RenderScene, (void**)&o_RenderScene, "Camera::RenderScene"))
        Hook(G::p_HitCheck, (void*)hk_HitCheck, (void**)&o_HitCheck, "Camera::HitCheck");
    if (G::p_UpdateDialogCamera &&
        !Hook(G::p_UpdateDialogCamera, (void*)hk_UpdateDialogCamera, (void**)&o_UpdateDialogCamera, "UpdateDialogCamera"))
        Log("the game's dialogue zoom will not work with the mouse camera");
    // SDL_PollEvent is hooked on the first camera update (see InstallPollHook)
    return true;
}
