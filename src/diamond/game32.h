// Access to the Diamond game: the same names as src/game.h has for the Enhanced Edition (see src/edition.h).
// find32.cpp finds the functions and checks the offsets used here.
#pragma once
#include <windows.h>
#include "../memory.h"

namespace G {
constexpr const char* kEdition = "Diamond Edition";

// internal (CClientExoAppInternal)
constexpr size_t App_Internal = 0x4;
constexpr size_t In_PtrX = 0xAC, In_PtrY = 0xB0, In_WalkRepeat = 0xB8, In_DriveDirty = 0x120, In_Message = 0x16C;
constexpr size_t In_TurnL = 0x130, In_TurnR = 0x134;
constexpr size_t In_DriveKeys[] = {0x124, 0x128, 0x12C, 0x138, 0x13C};   // fwd, run, back, strafe L/R
// creature
constexpr size_t Cre_Pos = 0x2C, Cre_Orient = 0x38, Cre_WantFacing1 = 0x1CC, Cre_WantFacing2 = 0x1D8;
constexpr size_t Cre_DriveFlags = 0x290, Cre_DriveOk = 0x378;
constexpr size_t vSetOrientation = 0x90, vAur_GetPosition = 0x60, vAur_GetPartPosition = 0x90;
// camera
constexpr size_t Cam_Object = 0x10, Cam_Target = 0x14, Cam_FocusZ = 0x2C, Cam_Distance = 0x30, Cam_Zoom = 0x34, Cam_Yaw = 0x3C, Cam_YawVel = 0x40;
constexpr size_t Cam_Pitch = 0x44, Cam_PitchMin = 0x5C, Cam_PitchMax = 0x60, Cam_DistMin = 0x68, Cam_DistMax = 0x6C;
// conversation camera (client camera object)
constexpr size_t Dlg_State = 0x118, Dlg_SavedDist = 0x10C, Dlg_UserTurned = 0x140, Dlg_UserZoomed = 0x144;
constexpr size_t Opt_CameraMode = 0x1D;

bool Init();   // false: this game build is not supported (logged)
void* App();
void* Internal();
void* Player();
void* Options();
HWND Window();
bool SoftPointer();                                    // the game draws the pointer itself
bool HeroTurnAvailable();
void SetOrientation(void* creature, Vec3 dir);
void SendFacing(void* msg, const float* dir);
void TurnCamera(void* camera, float yaw, float pitch);   // degrees, added at the camera's next update
}
