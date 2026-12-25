// BetterCamera - access to the game, resolved at start-up from exports and patterns (no fixed addresses)
#pragma once
#include <cstdint>
#include <cstddef>
#include "memory.h"
#include "sdl2.h"

namespace G {
constexpr const char* kEdition = "Enhanced Edition";
// SDL2 (exported dynapi stubs; callable directly)
extern int (*SDL_SetRelativeMouseMode)(int);
extern void (*SDL_WarpMouseInWindow)(SDL_Window*, int, int);
extern SDL_Window* (*SDL_GetWindowFromID)(uint32_t);
extern int (*SDL_IsTextInputActive)();   // a text box (chat) has the keyboard; may be null

// exported game symbols
extern void** g_pAppManager;          // CAppManager*; [0] = CClientExoApp*
extern void* p_SDL_PollEvent_slot;    // dynapi table slot of SDL_PollEvent
extern void* p_CameraFollowControl;   // CAurBehaviorCameraFollow::Control
extern void* p_HandleLMouseDown;      // CGuiMan::HandleLMouseDown
extern void* p_HandleRMouseDown;      // CGuiMan::HandleRMouseDown
extern float (*VectorYaw)(const Vec3*);    // Yaw(Vector): degrees, same convention as the camera yaw
extern void* p_GobRender;             // Gob::Render (draws a model; the hero's is skipped in first person)
extern bool ZoomKnown;                // the camera's zoom input is where the mod expects it (first person)
extern void* p_RenderScene;           // Camera::RenderScene; null when the view distance cannot be changed
extern void* p_HitCheck;              // Camera::HitCheck: what is under the pointer
extern void* p_GobPartPosition;       // Gob::GetPartPosition: where a node of a model is (world)
extern bool FocusKnown;               // the camera's focus offset is where the mod expects it (eye height)
extern void* p_GobGetPart;            // Gob::GetPart; null when a body without head cannot be shown
extern void* (*CameraBehavior)(void* cam, int);   // Camera::GetBehavior(-1): what moves the camera now
extern bool EventSizeKnown;           // the events GetEvents returns are as big as the mod expects
extern void* p_GetEvents;             // CExoInput::GetEvents: this frame's input events (0x28 each, [0] = value)
constexpr size_t InputEvent_Size = 0x28;

// hero turning (from the UpdateDriveMode pattern); null when it did not match
extern void* (*GetPlayerCreature)(void* app);        // CClientExoApp::GetPlayerCreature
extern void (*SendFacing)(void* msg, const float* dir); // CNWCMessage::SendPlayerToServerInput facing (x, y)
extern size_t vSetOrientation;                        // CNWCCreature vtable offset
extern void* p_UpdateDriveMode;                       // CClientExoAppInternal::UpdateDriveMode (start)
bool HeroTurnAvailable();

// the game's dialogue zoom: moves the camera during a conversation and back after it; null when not found
extern void* p_UpdateDialogCamera;                    // int (client camera, float dt)
constexpr size_t Dlg_State = 0x258;                   // byte: 0 none, 1 talking, 2 going back
constexpr size_t Dlg_SavedDist = 0x24c;               // the distance it goes back to
constexpr size_t Dlg_UserTurned = 0x280, Dlg_UserZoomed = 0x284;   // set: the game leaves that to the player
constexpr size_t Opt_CameraMode = 0x1d;               // byte in the client options ([internal + 0])

constexpr size_t App_Internal = 0x8;
constexpr size_t In_DriveDirty = 0x1b0, In_Message = 0x208;
constexpr size_t In_DriveFwd = 0x1b4, In_DriveFwdRun = 0x1b8, In_DriveBack = 0x1bc, In_StrafeL = 0x1c8, In_StrafeR = 0x1cc;
constexpr size_t Cre_Pos = 0x38;   // position (x, y, z), just before the orientation (0x44)
constexpr size_t In_TurnL = 0x1c0, In_TurnR = 0x1c4;   // drive mode turn keys
constexpr size_t In_DriveKeys[] = {0x1b4, 0x1b8, 0x1bc, 0x1c8, 0x1cc};   // fwd, run, back, strafe L/R
constexpr size_t Cre_Orient = 0x44, Cre_DriveFlags = 0x37c, Cre_DriveOk = 0x41c;
constexpr size_t Cre_WantFacing1 = 0x2a8, Cre_WantFacing2 = 0x2b4;

// CAurBehaviorCameraFollow (Aurora engine, exported class)
constexpr size_t Cam_Object = 0x18, Cam_Target = 0x20;
constexpr size_t Cam_Distance = 0x48, Cam_Yaw = 0x54, Cam_Pitch = 0x5c;
constexpr size_t Cam_YawLimited = 0x64, Cam_YawMin = 0x68, Cam_YawMax = 0x6c;
constexpr size_t Cam_PitchLimited = 0x70, Cam_PitchMin = 0x74, Cam_PitchMax = 0x78;
constexpr size_t Cam_DistLimited = 0x7c, Cam_DistMin = 0x80, Cam_DistMax = 0x84;
constexpr size_t Cam_FocusZ = 0x44;                            // height above the target the camera looks at
constexpr size_t Cam_Zoom = 0x4c;                              // wheel zoom, used once: distance *= f(zoom)
constexpr size_t Cam_YawVel = 0x58;                            // per second; Driving mode uses it to swing behind the hero
constexpr size_t Cam_YawAdd = 0x88, Cam_PitchAdd = 0x8c;     // added once on the next Control()
constexpr size_t vAur_GetPartPosition = 0x138;                 // int (this, const char* node, Vector* pos, Quaternion* or null)
constexpr size_t vAur_GetPart = 0x230;                         // Part* (this, const char* node)
constexpr size_t Part_Enabled = 0x34;                          // byte: draw this part and what hangs on it
constexpr size_t Cam_FocusX = 0x3c, Cam_FocusY = 0x40, Cam_FollowRate = 0x50;
constexpr size_t RCam_Object = 8;                              // Camera: its CAurObject part (what Cam_Object points to)
constexpr size_t RCam_Scene = 0x90, RCam_Far = 0x4d4;          // Camera
constexpr size_t Scene_FogStart = 0x144, Scene_FogEnd = 0x148;
constexpr size_t vAur_GetPosition = 0xc0;                      // Vector* (this, Vector* out)

bool Init();   // false: the camera part cannot work (logged)

void* App();
void* Internal();
void* Player();
void SetOrientation(void* creature, Vec3 dir);
void TurnCamera(void* camera, float yaw, float pitch);   // degrees, added at the camera's next update
}
