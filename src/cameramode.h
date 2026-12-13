// The game's "Camera Mode" option: BetterCamera takes over its Driving entry (value 2,
// NWScript CAMERA_MODE_STIFF_CHASE_CAMERA) and renames it, so the mouse camera is a camera mode
// picked in the game's own options. The other modes stay the game's own.
#pragma once
bool CameraMode_Init();     // resolves exports, hooks the TLK so the label is renamed
bool CameraMode_Active();   // the mouse camera should work now (cheap, call often)
