// BetterCamera for Neverwinter Nights Diamond Edition (1.69, 32-bit nwmain.exe).
//
// The same mouse camera as src/mouselook.cpp, for the old engine build. That exe exports nothing: find32.cpp
// finds the functions by what their code looks like and checks the structure offsets used here.
//
// How:
//  * OnInput(event, value, moved) gets every button, mouse movement and bound key. While the camera turns,
//    movement is kept from the game. With the hardware pointer (the default) movement comes as positions, so
//    the pointer is held in the middle of the window and read here; with the software one it comes as steps.
//  * CGuiMan::HandleL/RMouseDown is the game asking its interface "is this click yours?". A world click is
//    held back while the button is down and replayed when it comes up without a drag.
//  * CAurBehaviorCameraFollow::Control is the camera's per-frame update: yaw and pitch are added before it.
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "../clock.h"
#include "../config.h"
#include "../frametimes.h"
#include "../log.h"
#include "../cameramode.h"
#include "../hero.h"
#include "../hook.h"
#include "../mouselook.h"
#include "find32.h"
#include "MinHook.h"

namespace {
using namespace G;

enum { EV_LEFT = 0, EV_RIGHT = 1, EV_X = 2, EV_Y = 3, EV_FORWARD_WALK = 0x59, EV_FORWARD = 0x5A, EV_BACK = 0x5B };
constexpr uint32_t kDrivingLabel = 7969, kDrivingActivated = 100928;   // dialog.tlk

// ---------------------------------------------------------------------------------------- state
enum { BL = 0, BR = 1 };
struct Button { bool held = false, pending = false, dragging = false, replay = false; int value = 0, x = 0, y = 0; };
struct State : HeroState {
    Button b[2];
    bool look = false, soft = false; int restoreX = 0, restoreY = 0; POINT mid = {0, 0};
    float yawAcc = 0, pitchAcc = 0;
    double lastControl = -10;
    float zoomPending = 0, zoomStep = 0; double zoomTime = 0;
    void* dialogCam = nullptr; double dialogTime = -10; bool dialogLogged = false;
    void* mainCam = nullptr;
    bool runActive = false, realRun = false, autoRun = false;
    int modeSeen = -1;
    // the distance the player chose, and what the last frame wrote and measured (looking up brings the camera closer)
    float wantDist = 0, wroteDist = 0;
    float camDzPerDist = 0, camTargetZ = 0, groundZ = 0; bool camValid = false;
    bool wheelIn = false;                             // zoomed in at the closest distance: the game drops that input
    // first person: the camera at the hero's eyes, the hero's model (the camera target) not drawn
    bool firstPerson = false;
    void* hideGob = nullptr;                          // only compared, never used
    int hideHits = 0, hideAttached = 0; double fpSince = 0; bool fpReported = false;
    float eyeZ = NAN; double eyeTime = 0;             // eye height above the camera target (smoothed)
    float yawToHeading = 0; bool yawKnown = false;    // the camera yaw -> the heading it looks along
} S;

void(__thiscall* o_Frame)(void*) = nullptr;
int(__thiscall* o_OnInput)(void*, int, int, int) = nullptr;
int(__thiscall* o_LDown)(void*, int) = nullptr;
int(__thiscall* o_RDown)(void*) = nullptr;
int(__thiscall* o_Control)(void*, float) = nullptr;
int(__thiscall* o_Dialog)(void*, float) = nullptr;
float(__thiscall* o_ModeUpdate)(void*, float, float) = nullptr;
void(__thiscall* o_GobRender)(void*, int) = nullptr;
int(__thiscall* o_GobHitCheck)(void*, int, int, int, int, int, int, int, int) = nullptr;
int(__thiscall* o_TlkFetch)(void*, uint32_t, void*, int) = nullptr;

bool InWorld() { return Now() - S.lastControl < 0.5; }
bool Active() { return CameraMode_Active(); }
bool Focused() { return GetForegroundWindow() == Window(); }

// ---------------------------------------------------------------------------------------- look
void StartLook(int i) {
    Button& b = S.b[i];
    b.dragging = true; b.pending = false;
    if (S.look) return;
    S.look = true; S.soft = SoftPointer();
    S.restoreX = b.x; S.restoreY = b.y;
    S.sentX = S.sentY = 0;
    if (S.soft) { if (void* g = *(void**)D::g_GuiMan) ((void(__thiscall*)(void*))D::HidePointer)(g); return; }
    RECT r; GetClientRect(Window(), &r);
    POINT p = {(r.right - r.left) / 2, (r.bottom - r.top) / 2};
    ClientToScreen(Window(), &p);
    ShowCursor(FALSE);
    SetCursorPos(p.x, p.y);
    GetCursorPos(&S.mid);   // where it really ended up
}

void EndLook(bool warp) {
    if (!S.look) return;
    S.look = false;
    if (S.soft) { if (void* g = *(void**)D::g_GuiMan) ((void(__thiscall*)(void*))D::ShowPointer)(g); return; }
    if (warp) { POINT p = {S.restoreX, S.restoreY}; ClientToScreen(Window(), &p); SetCursorPos(p.x, p.y); }
    ShowCursor(TRUE);
}

void AddLook(float dx, float dy) {
    float s = g_cfg.sensitivity, ps = g_cfg.pitchSensitivity > 0 ? g_cfg.pitchSensitivity : s;
    S.yawAcc += (g_cfg.invertX ? 1.0f : -1.0f) * dx * s;
    S.pitchAcc += (g_cfg.invertY ? 1.0f : -1.0f) * dy * ps;
}

void UpdateRun(void* in) {
    bool want = (g_cfg.bothRun && S.b[BL].dragging && S.b[BR].dragging) || S.autoRun;
    if (want == S.runActive) return;
    S.runActive = want;
    if (!S.realRun) o_OnInput(in, EV_FORWARD, want ? 1 : 0, 0);
}
void SetAutoRun(bool on, const char* why) {
    if (S.autoRun == on) return;
    S.autoRun = on;
    Log("autorun %s (%s)", on ? "on" : "off", why);
}

int BindVk(const Bind& b) {
    if (b.mouse) return b.code == 2 ? VK_MBUTTON : b.code == 4 ? VK_XBUTTON1 : VK_XBUTTON2;
    if (b.text) return 0;   // no way yet to tell typing in chat from a key press
    if (b.code >= 58 && b.code <= 69) return VK_F1 + b.code - 58;
    switch (b.code) {
        case 83: return VK_NUMLOCK; case 57: return VK_CAPITAL; case 73: return VK_INSERT; case 74: return VK_HOME;
        case 75: return VK_PRIOR; case 76: return VK_DELETE; case 77: return VK_END; case 78: return VK_NEXT;
    }
    return 0;
}

void LetGo(void* in, const char* why) {   // left the window, the world or the mode with something held
    for (auto& b : S.b) b = Button();
    SetAutoRun(false, why);
    EndLook(false);
    UpdateRun(in);
}

// ---------------------------------------------------------------------------------------- hooks
void FrameStart(void* in) {
    Log_Tick();
    bool ok = Active() && InWorld() && Focused();
    if (!Focused()) S.realRun = false;   // the key's release may never arrive while the window is away
    if (!ok) {
        if (S.look || S.autoRun || S.runActive || S.b[BL].pending || S.b[BR].pending) LetGo(in, "left the game world, the window or the camera mode");
    } else if (S.look && !S.soft) {
        POINT p;
        if (GetCursorPos(&p) && (p.x != S.mid.x || p.y != S.mid.y)) {
            AddLook((float)(p.x - S.mid.x), (float)(p.y - S.mid.y));
            SetCursorPos(S.mid.x, S.mid.y);
        }
    }
    for (int k = 0; k < g_cfg.autoRunCount; k++) {
        Bind& b = g_cfg.autoRun[k];
        int vk = BindVk(b);
        bool down = vk && Focused() && (GetAsyncKeyState(vk) & 0x8000);
        if (down && !b.held && ok) SetAutoRun(!S.autoRun, "button");
        b.held = down;
    }
    UpdateRun(in);
    if (S.b[BR].dragging || S.unsent) TurnHero(S, false);
}
void __fastcall hk_Frame(void* in, void*) {
    Frames::Tick(InWorld(), Active(), S.look, S.firstPerson);
    { Frames::ModTime t; FrameStart(in); }
    o_Frame(in);
}

int __fastcall hk_OnInput(void* in, void*, int ev, int value, int moved) {
    if (ev == EV_FORWARD) {
        S.realRun = value != 0;
        if (value) SetAutoRun(false, "forward key");
        if (S.runActive) return moved;       // the mod holds it; UpdateRun lets go of it when the key is up too
        return o_OnInput(in, ev, value, moved);
    }
    if (ev == EV_BACK && value) SetAutoRun(false, "back key");
    if (ev == EV_LEFT || ev == EV_RIGHT) {
        int i = ev == EV_LEFT ? BL : BR;
        Button& b = S.b[i]; Button& o = S.b[i ^ 1];
        if (value && i == BL && F<int>(in, In_WalkRepeat) == 1) return o_OnInput(in, ev, value, moved);   // the game repeating a held click
        if (value) {
            b = Button();
            b.held = true; b.value = value; b.x = F<int>(in, In_PtrX); b.y = F<int>(in, In_PtrY);
            if (Active() && InWorld() && (o.dragging || o.pending) && (i == BR || g_cfg.leftOrbit)) {
                if (o.pending) StartLook(i ^ 1);
                StartLook(i);
                return moved;
            }
            return o_OnInput(in, ev, value, moved);   // the game decides through HandleL/RMouseDown
        }
        b.held = false;
        if (b.dragging) {
            b.dragging = false;
            if (i == BR) TurnHero(S, true);
            if (!o.dragging) EndLook(true);
        } else if (b.pending) {                       // a click after all: the press, then this release
            b.pending = false; b.replay = true;
            o_OnInput(in, ev, b.value, 0);
            b.replay = false;
        }
        return o_OnInput(in, ev, value, moved);
    }
    if (ev == EV_X || ev == EV_Y) {
        if (S.look) {
            if (S.soft) AddLook(ev == EV_X ? (float)value : 0, ev == EV_Y ? (float)value : 0);
            return moved;
        }
        int r = o_OnInput(in, ev, value, moved);
        for (int i = 0; i < 2; i++) {
            Button& b = S.b[i];
            if (!b.pending) continue;
            int dx = F<int>(in, In_PtrX) - b.x, dy = F<int>(in, In_PtrY) - b.y;
            if (dx * dx + dy * dy >= g_cfg.dragThreshold * g_cfg.dragThreshold) StartLook(i);
        }
        return r;
    }
    return o_OnInput(in, ev, value, moved);
}

// the interface did not want the press: hold it back while the button is down
int WorldPress(int i, int gui) {
    Button& b = S.b[i];
    if (b.replay || gui || !b.held || !Active() || !InWorld() || (i == BL && !g_cfg.leftOrbit)) return gui;
    if (!b.dragging) b.pending = true;
    return 1;
}
int __fastcall hk_LDown(void* g, void*, int dbl) { return WorldPress(BL, o_LDown(g, dbl)); }
int __fastcall hk_RDown(void* g, void*) { return WorldPress(BR, o_RDown(g)); }

// "Enable Dialog Zoom" does nothing in the Driving camera mode: run it as if another mode was selected
int __fastcall hk_Dialog(void* cc, void*, float dt) {
    S.dialogCam = nullptr;
    void* opt = Options();
    if (!opt || !F<uint8_t>(cc, Dlg_State) || !Active()) return o_Dialog(cc, dt);
    uint8_t& mode = F<uint8_t>(opt, Opt_CameraMode);
    uint8_t was = mode;
    if (was == 2) mode = 0;
    int r = o_Dialog(cc, dt);
    mode = was;
    S.dialogCam = cc; S.dialogTime = Now();
    if (!S.dialogLogged) { S.dialogLogged = true; Log("conversation camera: running (state %d)", F<uint8_t>(cc, Dlg_State)); }
    return r;
}

// ---------------------------------------------------------------------------------------- first person
constexpr float kFirstPersonDist = 0.05f;   // the camera's distance (0 would have no "behind")

void SetFirstPerson(bool on, const char* why) {
    if (S.firstPerson == on) return;
    S.firstPerson = on;
    S.hideGob = nullptr; S.hideHits = S.hideAttached = 0; S.fpSince = Now(); S.fpReported = false;
    S.zoomPending = 0;   // the rest of the zoom that got here is used up
    S.eyeZ = NAN;
    Log("first person %s (%s)", on ? "on" : "off", why);
}

// the hero's model or something attached to it, directly or through another one (hair on the head on the body)
bool Hidden(void* gob) {
    if (!S.hideGob || !gob) return false;
    for (int depth = 0; gob && depth < 6; depth++) {
        if (gob == S.hideGob) {
            if (!InWorld()) return false;
            if (depth) S.hideAttached++;
            return true;
        }
        void* b = F<void*>(gob, D::Gob_Behavior);
        if (!b || !D::AttachTables[0]) return false;
        bool attached = false;
        for (uintptr_t t : D::AttachTables) if (t && *(uintptr_t*)b == t) attached = true;
        if (!attached) return false;
        gob = F<void*>(b, D::Attach_Parent);
    }
    return false;
}
void __fastcall hk_GobRender(void* gob, void*, int b) {
    if (Hidden(gob)) { S.hideHits++; return; }
    Frames::ModelDrawn();
    o_GobRender(gob, b);
}
// the camera is inside the hidden hero: clicks go through
int __fastcall hk_GobHitCheck(void* gob, void*, int a, int b, int c, int d, int e, int f, int g, int h) {
    return Hidden(gob) ? 0 : o_GobHitCheck(gob, a, b, c, d, e, f, g, h);
}

// how high the model's eyes are above its own position; NAN when it has no head to go by (see src/mouselook.cpp)
float ModelEyeHeight(void* gob, float gobZ) {
    typedef int(__thiscall* PartPos)(void*, const char*, Vec3*, void*);
    PartPos fn = (PartPos)(*(void***)gob)[vAur_GetPartPosition / 4];
    if (!D::GobPartPosition || (uintptr_t)fn != D::GobPartPosition) return NAN;   // not a model
    Vec3 p;
    if (fn(gob, "head_g", &p, nullptr)) return p.z - gobZ + 0.10f;
    if (fn(gob, "head", &p, nullptr)) return (p.z - gobZ) * 0.85f;
    if (fn(gob, "headconjure", &p, nullptr)) return (p.z - gobZ) * 0.8f;
    return NAN;
}

void UpdateEyes(void* target, float targetZ) {
    float e = g_cfg.fpEyeHeight ? ModelEyeHeight(target, targetZ) : NAN;
    double now = Now();
    if (!(e > 0.05f && e < 30.0f)) { S.eyeZ = NAN; return; }
    if (std::isnan(S.eyeZ)) { S.eyeZ = e; Log("first person: eyes at %.2f m", e); }
    else S.eyeZ += (e - S.eyeZ) * (1.0f - expf(-(float)(now - S.eyeTime) / 0.15f));   // softly: breathing and steps would shake the view
    S.eyeTime = now;
}

// the closest distance in third person: the camera's own limit or the camera mode's, whichever stops the wheel first
float MinDist(void* cam) {
    if (!std::isnan(g_cfg.minZoom)) return g_cfg.minZoom;
    float a = F<float>(cam, Cam_DistMin), b = D::g_DistMin ? *(float*)D::g_DistMin : a;
    return a > b ? a : b;
}

// The camera mode's update gets the wheel's input and returns what is left of it for the camera. It also keeps
// the camera out of walls, and moves one that is closer than the limit back out: not in first person.
float __fastcall hk_ModeUpdate(void* cc, void*, float dt, float zoom) {   // zoom > 0 = in
    if (!Active() || !InWorld() || !S.mainCam) return o_ModeUpdate(cc, dt, zoom);
    if (S.firstPerson) return zoom;
    float& lo = *(float*)D::g_DistMin; float& hi = *(float*)D::g_DistMax;
    float lo0 = lo, hi0 = hi;
    if (!std::isnan(g_cfg.minZoom)) lo = g_cfg.minZoom;
    if (!std::isnan(g_cfg.maxZoom)) hi = g_cfg.maxZoom;
    float limit = lo;
    bool held = S.wroteDist > 0 && S.wroteDist < S.wantDist - 0.01f;   // brought closer to stay above the ground
    if (held && lo > S.wroteDist * 0.99f) lo = S.wroteDist * 0.99f;
    float r = o_ModeUpdate(cc, dt, zoom);
    lo = lo0; hi = hi0;
    if (held) return zoom;
    if (zoom > 0 && !(r > 0) && S.wantDist <= limit * 1.01f) S.wheelIn = true;
    return r;
}

void LogCamera(const char* what, void* cam) {
    Log("camera %p (%s): yaw %.1f pitch %.1f distance %.2f | pitch %.1f-%.1f distance %.2f-%.2f", cam, what, F<float>(cam, Cam_Yaw),
        F<float>(cam, Cam_Pitch), F<float>(cam, Cam_Distance), F<float>(cam, Cam_PitchMin), F<float>(cam, Cam_PitchMax),
        F<float>(cam, Cam_DistMin), F<float>(cam, Cam_DistMax));
}

int GameControl(void* cam, float dt) { Frames::GameTime t; return o_Control(cam, dt); }
int CameraUpdate(void* cam, float dt) {
    void* dlg = S.dialogCam;
    S.dialogCam = nullptr;
    void* target = F<void*>(cam, Cam_Target); void* obj = F<void*>(cam, Cam_Object);
    if (!target || !obj) return GameControl(cam, dt);
    S.lastControl = Now();
    if (cam != S.mainCam) {
        S.mainCam = cam; S.zoomPending = 0; dlg = nullptr; S.wroteDist = 0; S.camValid = false; S.wheelIn = false;
        SetFirstPerson(false, "new camera");
        if (g_cfg.logCamera) LogCamera("new", cam);
    }
    if (Now() - S.dialogTime > 0.25) dlg = nullptr;
    float& dist = F<float>(cam, Cam_Distance);
    if (!Active()) {
        S.yawAcc = S.pitchAcc = S.zoomPending = 0; S.heroYaw = NAN;
        if (S.firstPerson) { SetFirstPerson(false, "camera mode changed"); dist = MinDist(cam); }
        S.wroteDist = 0; S.camValid = false; S.wheelIn = false;
        return GameControl(cam, dt);
    }
    if (!std::isnan(g_cfg.minPitch)) F<float>(cam, Cam_PitchMin) = g_cfg.minPitch;
    if (!std::isnan(g_cfg.maxPitch)) F<float>(cam, Cam_PitchMax) = g_cfg.maxPitch;
    if (!std::isnan(g_cfg.minZoom)) F<float>(cam, Cam_DistMin) = g_cfg.minZoom;
    if (!std::isnan(g_cfg.maxZoom)) F<float>(cam, Cam_DistMax) = g_cfg.maxZoom;
    void* in = Internal();
    if (dlg && (S.yawAcc != 0 || (in && D::Player && (F<int>(in, In_TurnL) || F<int>(in, In_TurnR))))) F<int>(dlg, Dlg_UserTurned) = 1;
    bool dlgTurn = dlg && !F<int>(dlg, Dlg_UserTurned);
    // in first person the view turns with the turn keys and never swings by itself (hk_ModeUpdate skips that part)
    bool follow = g_cfg.followBehind && !S.firstPerson;
    if (S.look || (!follow && !dlgTurn)) F<float>(cam, Cam_YawVel) = 0;
    if (!follow) FollowTurnKeys(S, cam, S.look);
    TurnCamera(cam, S.yawAcc, S.pitchAcc);
    S.yawAcc = S.pitchAcc = 0;
    // First person: a fresh notch of the wheel at the closest distance goes in, any notch out leaves it. The
    // conversation zoom only goes there when that is where the conversation started.
    if (S.wroteDist == 0 || fabsf(dist - S.wroteDist) > 1e-4f) {   // the game changed it
        S.wantDist = dist;
        SetFirstPerson(false, "the game moved the camera");
    }
    float minD = MinDist(cam), gameMin = F<float>(cam, Cam_DistMin);
    {
        float& raw = F<float>(cam, Cam_Zoom);   // > 0 = zoom in
        bool dlgZoom = dlg && !F<int>(dlg, Dlg_UserZoomed);
        bool enter = !dlgZoom || (F<uint8_t>(dlg, Dlg_State) == 2 && F<float>(dlg, Dlg_SavedDist) < minD);
        if (S.firstPerson && raw < 0) { SetFirstPerson(false, "zoomed out"); S.wantDist = minD; raw = 0; }
        else if (S.firstPerson) raw = 0;
        else if ((raw > 0 || S.wheelIn) && enter && g_cfg.firstPerson && o_GobRender && S.wantDist <= minD * 1.01f) { SetFirstPerson(true, "zoomed in"); raw = 0; }
        S.wheelIn = false;
    }
    // smooth zoom: the wheel's input is handed over in parts and ends at the same distance
    double now = Now();
    float fdt = (float)(now - S.zoomTime);
    S.zoomTime = now;
    if (g_cfg.zoomSmoothing > 0 && !(dlg && !F<int>(dlg, Dlg_UserZoomed))) {
        float raw = F<float>(cam, Cam_Zoom);
        if (raw != 0) S.zoomStep = fabsf(raw);
        S.zoomPending += raw;
        float d = S.wantDist;
        if ((S.zoomPending > 0 && d <= minD * 1.001f) || (S.zoomPending < 0 && d >= F<float>(cam, Cam_DistMax) * 0.999f)) S.zoomPending = 0;
        if (fdt <= 0 || fdt > 0.25f) fdt = 0.016f;
        float feed = S.zoomPending * (1.0f - expf(-fdt / g_cfg.zoomSmoothing));
        if (fabsf(S.zoomPending - feed) < 0.02f * S.zoomStep) feed = S.zoomPending;
        S.zoomPending -= feed;
        F<float>(cam, Cam_Zoom) = feed;
    } else S.zoomPending = 0;
    typedef Vec3*(__thiscall* GetPos)(void*, Vec3*);
    Vec3 cp, tp;
    // Looking up past level the camera would go under the ground: bring it closer, using how high it sat per
    // metre of distance in the last frame (as in src/mouselook.cpp)
    float use = S.firstPerson ? kFirstPersonDist : S.wantDist;
    if (!S.firstPerson && S.camValid && F<float>(cam, Cam_Pitch) > 90.0f && S.camDzPerDist < -0.01f) {
        float room = S.camTargetZ - (S.groundZ + 0.3f), floor = minD < 1.0f ? minD : 1.0f;
        float most = room > 0 ? room / -S.camDzPerDist : floor;
        if (most < floor) most = floor;
        if (most < use) { use = most; if (dlg) F<int>(dlg, Dlg_UserZoomed) = 1; }
    }
    dist = use;
    if (use < gameMin) F<float>(cam, Cam_DistMin) = use;
    // the closest distance and the height looked at are the game's own again right after
    float focusZ = F<float>(cam, Cam_FocusZ);
    if (S.firstPerson) {
        UpdateEyes(target, ((GetPos)(*(void***)target)[vAur_GetPosition / 4])(target, &tp)->z);
        if (!std::isnan(S.eyeZ)) F<float>(cam, Cam_FocusZ) = S.eyeZ + g_cfg.fpEyeOffset;
    }
    int r = GameControl(cam, dt);
    F<float>(cam, Cam_DistMin) = gameMin;
    F<float>(cam, Cam_FocusZ) = focusZ;
    if (!S.firstPerson && fabsf(dist - use) > 1e-4f) {   // the wheel zoomed: scale what the player wants
        S.wantDist *= dist / use;
        if (S.wantDist > F<float>(cam, Cam_DistMax)) S.wantDist = F<float>(cam, Cam_DistMax);
        if (S.wantDist < minD) S.wantDist = minD;
    }
    S.wroteDist = dist;
    S.hideGob = S.firstPerson ? target : nullptr;
    if (S.firstPerson && !S.fpReported && Now() - S.fpSince > 1.0) {
        S.fpReported = true;
        Log(S.hideHits ? "first person: the hero's model is hidden" : "first person: the hero's model was not seen being drawn (target %p)", target);
        Log("first person: attached models hidden: %s", S.hideAttached ? "yes" : "none seen");
    }
    // where the camera looks, on the ground plane
    Vec3* c = ((GetPos)(*(void***)obj)[vAur_GetPosition / 4])(obj, &cp);
    Vec3* t = ((GetPos)(*(void***)target)[vAur_GetPosition / 4])(target, &tp);
    float dx = t->x - c->x, dy = t->y - c->y, l = sqrtf(dx * dx + dy * dy);
    float cd = sqrtf(dx * dx + dy * dy + (c->z - t->z) * (c->z - t->z));
    S.camValid = cd > 0.3f;
    if (S.camValid) {
        void* hero = Player();
        S.camDzPerDist = (c->z - t->z) / cd; S.camTargetZ = t->z;
        S.groundZ = hero ? F<Vec3>(hero, Cre_Pos).z : t->z - 1.5f;
    }
    float yaw = F<float>(cam, Cam_Yaw);
    if (S.firstPerson && S.yawKnown) {   // the camera is (almost) on top of what it follows: go by its yaw
        float a = (yaw + S.yawToHeading) * 0.017453293f;
        S.fwdX = -sinf(a); S.fwdY = cosf(a); S.fwdTime = S.lastControl;
    } else if (!S.firstPerson && l > 0.01f) {
        if (l > 0.3f) { S.yawToHeading = atan2f(-dx, dy) * 57.29578f - yaw; S.yawKnown = true; }
        S.fwdX = dx / l; S.fwdY = dy / l; S.fwdTime = S.lastControl; }
    static int logged = 0;
    if (g_cfg.logCamera && logged < 3 && S.look) { logged++; LogCamera("turning", cam); }
    return r;
}

int __fastcall hk_Control(void* cam, void*, float dt) {
    Frames::ModTime t;
    int r = CameraUpdate(cam, dt);
    Frames::CameraUpdated(F<float>(cam, Cam_Pitch), F<float>(cam, Cam_Distance));
    return r;
}

// menu text: "Driving Camera Mode" gets the mod's name. The result starts with a CExoString.
int __fastcall hk_TlkFetch(void* tlk, void*, uint32_t ref, void* res, int gender) {
    int r = o_TlkFetch(tlk, ref, res, gender);
    if ((ref == kDrivingLabel || ref == kDrivingActivated) && res && g_cfg.modeName[0]) {
        char text[96];
        snprintf(text, sizeof text, ref == kDrivingLabel ? "%s" : "%s Activated", g_cfg.modeName);
        ((void(__thiscall*)(void*))D::StrDtor)(res);
        ((void*(__thiscall*)(void*, const char*))D::StrCtor)(res, text);
        static bool logged = false;
        if (!logged) { logged = true; Log("menu: \"Driving Camera Mode\" is shown as \"%s\"", g_cfg.modeName); }
    }
    return r;
}

}  // namespace

bool CameraMode_Active() {
    void* o = Options();
    if (!o) return false;
    int mode = F<uint8_t>(o, Opt_CameraMode);
    if (mode != S.modeSeen) { S.modeSeen = mode; Log("the game's camera mode is %d (2 = Driving)", mode); }
    return !g_cfg.onlyInDrivingMode || mode == 2;
}

// ---------------------------------------------------------------------------------------- start (from src/main.cpp)
bool MouseLook_Install() {
    for (int k = 0; k < g_cfg.autoRunCount; k++)
        if (!BindVk(g_cfg.autoRun[k])) Log("AutoRun: entry %d is a key this version cannot use (see BetterCamera.ini)", k + 1);
    if (MH_Initialize() != MH_OK ||
        !Hook(D::Control, (void*)hk_Control, &o_Control, "camera update") ||
        !Hook(D::OnInput, (void*)hk_OnInput, &o_OnInput, "input events") ||
        !Hook(D::LDown, (void*)hk_LDown, &o_LDown, "interface left press") ||
        !Hook(D::RDown, (void*)hk_RDown, &o_RDown, "interface right press") ||
        !Hook(D::Frame, (void*)hk_Frame, &o_Frame, "frame")) {
        MH_DisableHook(MH_ALL_HOOKS);
        return false;
    }
    if (D::Dialog) Hook(D::Dialog, (void*)hk_Dialog, &o_Dialog, "conversation camera");
    if (D::ModeUpdate && !Hook(D::ModeUpdate, (void*)hk_ModeUpdate, &o_ModeUpdate, "camera mode update")) o_ModeUpdate = nullptr;
    if (D::GobRender && o_ModeUpdate && g_cfg.firstPerson && Hook(D::GobHitCheck, (void*)hk_GobHitCheck, &o_GobHitCheck, "model under the pointer"))
        if (!Hook(D::GobRender, (void*)hk_GobRender, &o_GobRender, "model drawing")) o_GobRender = nullptr;
    return true;
}

bool CameraMode_Init() {
    if (D::TlkFetch && g_cfg.onlyInDrivingMode) return Hook(D::TlkFetch, (void*)hk_TlkFetch, &o_TlkFetch, "menu text");
    return true;
}
