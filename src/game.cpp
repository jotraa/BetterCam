#include "game.h"
#include "patterns.h"
#include "scan.h"
#include "log.h"
#include <windows.h>
#include <cmath>
#include <cstring>

namespace G {
int (*SDL_SetRelativeMouseMode)(int) = nullptr;
void (*SDL_WarpMouseInWindow)(SDL_Window*, int, int) = nullptr;
SDL_Window* (*SDL_GetWindowFromID)(uint32_t) = nullptr;
int (*SDL_IsTextInputActive)() = nullptr;
void** g_pAppManager = nullptr;
void* p_SDL_PollEvent_slot = nullptr;
void* p_CameraFollowControl = nullptr;
void* p_HandleLMouseDown = nullptr;
void* p_HandleRMouseDown = nullptr;
void* p_GetEvents = nullptr;
void* p_GobRender = nullptr;
bool ZoomKnown = false;
bool EventSizeKnown = false;
bool FocusKnown = false;
void* p_RenderScene = nullptr;
void* p_HitCheck = nullptr;
void* p_GobPartPosition = nullptr;
void* p_GobGetPart = nullptr;
float (*VectorYaw)(const Vec3*) = nullptr;
void* (*CameraBehavior)(void*, int) = nullptr;
void* (*GetPlayerCreature)(void*) = nullptr;
void (*SendFacing)(void*, const float*) = nullptr;
size_t vSetOrientation = 0;
void* p_UpdateDriveMode = nullptr;
void* p_UpdateDialogCamera = nullptr;

static bool Has(const char* pat, uintptr_t lo, uintptr_t hi, const char* what) {
    if (Scan::Find(pat, lo, hi, nullptr)) return true;
    Log("pattern not found: %s", what);
    return false;
}

// SDL2's exported functions are "dynapi" stubs: rex.W jmp [rip+rel32]. The slot is the pointer the
// game's own calls go through, so swapping it catches every call without patching code.
static void* DynapiSlot(void* stub) {
    const uint8_t* p = (const uint8_t*)stub;
    if (!p || p[0] != 0x48 || p[1] != 0xFF || p[2] != 0x25) return nullptr;
    return (void*)(p + 7 + *(const int32_t*)(p + 3));
}

static bool InitHeroTurn() {
    uintptr_t a = 0;
    int n = Scan::FindAll(PAT_DRIVE_ANCHOR, &a);
    if (n != 1) { Log("UpdateDriveMode pattern: %d matches (want 1) - hero turning off", n); return false; }
    uintptr_t hi = a + DRIVE_SEARCH_RANGE;
    uintptr_t gp = Scan::Rel32(a + PAT_DRIVE_ANCHOR_CALL);
    if (!Scan::InText(gp) || !Has(PAT_APP_GETPLAYER, gp, gp + 5, "GetPlayerCreature")) return false;
    if (!Has(PAT_DRIVE_DIRTY, a, hi, "drive dirty flag") || !Has(PAT_DRIVE_KEYS, a, hi, "drive keys") ||
        !Has(PAT_DRIVE_STRAFE, a, hi, "drive strafe keys") || !Has(PAT_DRIVE_ORIENT, a, hi, "creature orientation") ||
        !Has(PAT_DRIVE_TURN, a, hi, "drive turn keys") || !Has(PAT_DRIVE_POS, a, hi, "creature position")) return false;
    uintptr_t f = 0, s = 0;
    if (!Scan::Find(PAT_DRIVE_FACING, a, hi, &f)) { Log("pattern not found: facing call"); return false; }
    uintptr_t sf = Scan::Rel32(f + PAT_DRIVE_FACING_CALL);
    if (!Scan::InText(sf) || !Has(PAT_FACING_BODY, sf, sf + 0x40, "facing message") ||
        !Has(PAT_FACING_SEND, sf, sf + 0xc0, "facing message id")) return false;
    if (!Scan::Find(PAT_DRIVE_SETORIENT, a, hi, &s)) { Log("pattern not found: SetOrientation"); return false; }
    size_t slot = *(const uint32_t*)(s + PAT_DRIVE_SETORIENT_SLOT);
    if (slot == 0 || slot > 0x1000 || (slot & 7)) { Log("SetOrientation slot %llx looks wrong", (unsigned long long)slot); return false; }
    // function start: the 16-aligned address after the int3 padding, whose code loads g_pAppManager
    // (mov rax,[rip+g_pAppManager]) before the anchor
    for (uintptr_t p = a & ~(uintptr_t)15; p + 0x80 > a && p > 16; p -= 16) {
        if (*(const uint8_t*)(p - 1) != 0xCC) continue;
        for (uintptr_t q = p; q + 7 <= a; q++) {
            const uint8_t* b = (const uint8_t*)q;
            if (b[0] == 0x48 && b[1] == 0x8B && b[2] == 0x05 && q + 7 + *(const int32_t*)(q + 3) == (uintptr_t)g_pAppManager) {
                p_UpdateDriveMode = (void*)p;
                break;
            }
        }
        break;
    }
    if (!p_UpdateDriveMode) Log("UpdateDriveMode start not found - smooth strafing off");
    GetPlayerCreature = (void* (*)(void*))gp;
    SendFacing = (void (*)(void*, const float*))sf;
    vSetOrientation = slot;
    Log("hero turning: UpdateDriveMode body %p, GetPlayerCreature %p, SendFacing %p, SetOrientation slot 0x%llx",
        (void*)a, (void*)gp, (void*)sf, (unsigned long long)slot);
    return true;
}

static void InitView() {
    uintptr_t r = (uintptr_t)Scan::Export("?RenderScene@Camera@@UEAAXXZ");
    uintptr_t h = (uintptr_t)Scan::Export("?HitCheck@Camera@@UEAAHHHPEAVVector@@PEAVCHitInfo@@@Z");
    uintptr_t f = (uintptr_t)Scan::Export("?DoFog@Scene@@UEAAXXZ");
    if (!r || !h || !f ||
        !Has(PAT_RS_SCENE, r, r + RS_SEARCH_RANGE, "render scene") || !Has(PAT_RS_NEAR, r, r + RS_SEARCH_RANGE, "render near clip") ||
        !Has(PAT_RS_FAR, r, r + RS_SEARCH_RANGE, "render far clip") || !Has(PAT_HC_SCENE, h, h + HC_SEARCH_RANGE, "hit check scene") ||
        !Has(PAT_RS_FAR, h, h + HC_SEARCH_RANGE, "hit check far clip") ||
        !Has(PAT_FOG_START, f, f + FOG_SEARCH_RANGE, "fog start") || !Has(PAT_FOG_END, f, f + FOG_SEARCH_RANGE, "fog end")) {
        Log("FogDistance is not available in this build");
        return;
    }
    p_RenderScene = (void*)r; p_HitCheck = (void*)h;
}

static bool InitDialogZoom() {
    uintptr_t c = 0, z = 0, m = 0;
    int n = Scan::FindAll(PAT_DLG_CALL, &c);
    if (n != 1) { Log("dialogue camera pattern: %d matches (want 1)", n); return false; }
    uintptr_t f = Scan::Rel32(c);
    if (!Scan::InText(f) || !Has(PAT_DLG_BODY, f, f + 0x80, "dialogue camera state") ||
        !Has(PAT_DLG_SAVED, f, f + DLG_SEARCH_RANGE, "dialogue camera saved distance")) return false;
    if (!Scan::Find(PAT_DLG_ZOOM, f, f + DLG_SEARCH_RANGE, &z)) { Log("pattern not found: dialogue zoom step"); return false; }
    uintptr_t zt = Scan::Rel32(z + PAT_DLG_ZOOM_CALL);
    if (!Scan::InText(zt) || !Scan::Find(PAT_DLG_MODE, zt, zt + 0xC0, &m)) { Log("pattern not found: dialogue zoom camera mode"); return false; }
    uintptr_t go = Scan::Rel32(m);
    if (!Scan::InText(go) || !Has(PAT_APP_OPTIONS, go, go + 8, "client options")) return false;
    p_UpdateDialogCamera = (void*)f;
    return true;
}

bool HeroTurnAvailable() { return GetPlayerCreature && SendFacing && vSetOrientation; }

bool Init() {
    if (!Scan::Init()) { Log("no .text section"); return false; }
    SDL_SetRelativeMouseMode = (int (*)(int))Scan::Export("SDL_SetRelativeMouseMode");
    SDL_WarpMouseInWindow = (void (*)(SDL_Window*, int, int))Scan::Export("SDL_WarpMouseInWindow");
    SDL_GetWindowFromID = (SDL_Window * (*)(uint32_t)) Scan::Export("SDL_GetWindowFromID");
    SDL_IsTextInputActive = (int (*)())Scan::Export("SDL_IsTextInputActive");
    p_SDL_PollEvent_slot = DynapiSlot(Scan::Export("SDL_PollEvent"));
    g_pAppManager = (void**)Scan::Export("?g_pAppManager@@3PEAVCAppManager@@EA");
    p_CameraFollowControl = Scan::Export("?Control@CAurBehaviorCameraFollow@@UEAAHM@Z");
    p_HandleLMouseDown = Scan::Export("?HandleLMouseDown@CGuiMan@@QEAAHH@Z");
    p_HandleRMouseDown = Scan::Export("?HandleRMouseDown@CGuiMan@@QEAAHXZ");
    p_GetEvents = Scan::Export("?GetEvents@CExoInput@@QEAAPEAUCExoInputEvent@@AEAHHH@Z");
    VectorYaw = (float (*)(const Vec3*))Scan::Export("?Yaw@@YAMAEBVVector@@@Z");
    if (!VectorYaw) VectorYaw = [](const Vec3* v) { return atan2f(-v->x, v->y) * 57.29578f; };   // the same thing
    p_GobRender = Scan::Export("?Render@Gob@@UEAAX_N@Z");                        // optional (first person)
    struct { const void* p; const char* n; } need[] = {
        {(void*)SDL_SetRelativeMouseMode, "SDL_SetRelativeMouseMode"}, {(void*)SDL_WarpMouseInWindow, "SDL_WarpMouseInWindow"},
        {(void*)SDL_GetWindowFromID, "SDL_GetWindowFromID"}, {p_SDL_PollEvent_slot, "SDL_PollEvent (dynapi slot)"},
        {g_pAppManager, "g_pAppManager"}, {p_CameraFollowControl, "CAurBehaviorCameraFollow::Control"},
        {p_HandleLMouseDown, "CGuiMan::HandleLMouseDown"}, {p_HandleRMouseDown, "CGuiMan::HandleRMouseDown"},
        {p_GetEvents, "CExoInput::GetEvents"},
    };
    bool ok = true;
    for (auto& e : need) if (!e.p) { Log("missing: %s", e.n); ok = false; }
    if (!ok) return false;

    EventSizeKnown = Has(PAT_EVENT_LOOP, Scan::TextLo(), Scan::TextHi(), "input event size");
    if (!EventSizeKnown) Log("a click right after another one may count as a double-click in this build");
    // the camera fields the mod writes must still be where this build keeps them
    uintptr_t c = (uintptr_t)p_CameraFollowControl, ch = c + CAM_SEARCH_RANGE;
    if (!Has(PAT_CAM_YAW_ADD, c, ch, "camera yaw") || !Has(PAT_CAM_PITCH_ADD, c, ch, "camera pitch") ||
        !Has(PAT_CAM_YAW_ST, c, ch, "camera yaw store") || !Has(PAT_CAM_PITCH_ST, c, ch, "camera pitch store") ||
        !Has(PAT_CAM_GETPOS, c, ch, "camera GetPosition") || !Has(PAT_CAM_YAWVEL, c, ch, "camera yaw velocity") || !Has(PAT_CAM_TARGET, c, ch, "camera target / object") ||
        !Has(PAT_CAM_PITCH_LIM, c, ch, "camera pitch limits") || !Has(PAT_CAM_DIST_LIM, c, ch, "camera distance max") ||
        !Has(PAT_CAM_DIST_MIN, c, ch, "camera distance min")) {
        Log("camera layout changed in this game build - BetterCamera disabled");
        return false;
    }
    ZoomKnown = Has(PAT_CAM_ZOOM, c, ch, "camera zoom input") && Has(PAT_CAM_DIST_ZOOM, c, ch, "camera zoom distance");
    p_GobPartPosition = Scan::Export("?GetPartPosition@Gob@@UEAAHPEBDPEAVVector@@PEAVQuaternion@@@Z");   // optional
    FocusKnown = p_GobPartPosition && Has(PAT_CAM_FOCUS_Z, c, ch, "camera focus height");
    if (!FocusKnown) Log("first person eye height is not available in this build");
    InitView();
    uintptr_t se = (uintptr_t)Scan::Export("?SetSubtreeEnabled@Gob@@UEAA_NPEBDH@Z");
    if (FocusKnown && p_RenderScene && se && Has(PAT_PART_ENABLED, se, se + PART_SEARCH_RANGE, "model part switch") &&
        Has(PAT_CAM_FOCUS_X, c, ch, "camera focus x") && Has(PAT_CAM_FOCUS_Y, c, ch, "camera focus y") &&
        Has(PAT_CAM_FOLLOW, c, ch, "camera follow rate"))
        p_GobGetPart = Scan::Export("?GetPart@Gob@@UEAAPEAVCAurPart@@PEBD@Z");
    CameraBehavior = (void* (*)(void*, int))Scan::Export("?GetBehavior@Camera@@UEAAPEAVCAurBehavior@@H@Z");
    if (!CameraBehavior) p_GobGetPart = nullptr;
    if (!p_GobGetPart) Log("FirstPersonBody is not available in this build");
    if (!ZoomKnown) Log("first person is not available in this build");
    if (!InitHeroTurn()) Log("hero turning with the right button is not available in this build (camera still works)");
    if (!InitDialogZoom()) Log("the game's dialogue zoom does not work with the mouse camera in this build");
    return true;
}

void* App() {
    if (!g_pAppManager || !*g_pAppManager) return nullptr;
    return *(void**)*g_pAppManager;
}
void* Internal() {
    void* a = App();
    return a ? F<void*>(a, App_Internal) : nullptr;
}
void* Player() {
    void* a = App();
    if (!a || !GetPlayerCreature) return nullptr;
    return GetPlayerCreature(a);
}
void SetOrientation(void* cre, Vec3 dir) {
    ((void (*)(void*, Vec3*))(*(void***)cre)[vSetOrientation / 8])(cre, &dir);
}
void TurnCamera(void* cam, float yaw, float pitch) { F<float>(cam, Cam_YawAdd) += yaw; F<float>(cam, Cam_PitchAdd) += pitch; }
}
