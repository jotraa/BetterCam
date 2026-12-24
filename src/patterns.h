// BetterCamera - byte patterns for the few game internals that are not exported by name.
//
// Everything else (SDL2, the Aurora camera, the GUI mouse handlers, CNWMessage) is found through
// nwmain.exe's export table, which survives game updates. These patterns are written so that the
// parts that move between builds (call targets, jump distances, stack slots) are wildcards (??),
// while the structure offsets the mod relies on are literal bytes: when an update changes one of
// those offsets the pattern stops matching and the feature that needs it switches itself off
// (logged) instead of writing to the wrong place.
//
// tools/check_patterns.py runs the same patterns against an nwmain.exe offline.
#pragma once

// CClientExoAppInternal::UpdateDriveMode, start of the body:
//   mov rcx,[rax] ; call CClientExoApp::GetPlayerCreature ; mov rdi,rax ; test rax,rax ; je ...
//   test byte [rax+0x37c],2 ; je ... ; cmp dword [rax+0x41c],0
// The call target (rel32 at +4) is CClientExoApp::GetPlayerCreature; 0x37c / 0x41c are the
// creature's "may be driven by the keyboard" checks the mod repeats before turning the hero.
#define PAT_DRIVE_ANCHOR "48 8B 08 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 0F 84 ?? ?? ?? ?? F6 80 7C 03 00 00 02 0F 84 ?? ?? ?? ?? 83 B8 1C 04 00 00 00"
#define PAT_DRIVE_ANCHOR_CALL 3          // offset of the E8 in the pattern
#define DRIVE_SEARCH_RANGE 0xC00         // the rest is looked for this far after the anchor

// in UpdateDriveMode: cmp [rbx+0x1b0],esi (drive "send now" flag) and the movement key states
#define PAT_DRIVE_DIRTY  "39 ?? B0 01 00 00"
#define PAT_DRIVE_KEYS   "39 ?? B4 01 00 00 ?? ?? 39 ?? B8 01 00 00 ?? ?? 39 ?? BC 01 00 00"
// in UpdateDriveMode, turning in place: the creature's two "wanted facing" copies (+0x2a8, +0x2b4)
// get the new direction, then mov rcx,[rbx+0x208] (CNWCMessage*) ; call SendPlayerToServerInput_Facing
#define PAT_DRIVE_FACING "F2 0F 11 ?? A8 02 00 00 8B 40 08 89 ?? B0 02 00 00 E8 ?? ?? ?? ?? 48 8D 55 ?? F2 0F 10 00 F2 0F 11 ?? B4 02 00 00 8B 40 08 89 ?? BC 02 00 00 48 8B ?? 08 02 00 00 E8 ?? ?? ?? ??"
#define PAT_DRIVE_FACING_CALL 54
// in UpdateDriveMode: mov rax,[rdi] ; movsd [rbp+..],xmm0 ; call [rax+SetOrientation]
#define PAT_DRIVE_SETORIENT "48 8B 07 F2 0F 11 45 ?? FF 90 ?? ?? 00 00"
#define PAT_DRIVE_SETORIENT_SLOT 10

// the facing message itself: CreateWriteMessage(msg, 8, -1, 1), two WriteFLOATs, send as 6/0x1c
#define PAT_FACING_BODY  "BA 08 00 00 00 41 B8 FF FF FF FF"
#define PAT_FACING_SEND  "41 B0 1C"

// CClientExoApp::GetPlayerCreature: mov rcx,[rcx+8] (the CClientExoAppInternal) ; jmp ...
#define PAT_APP_GETPLAYER "48 8B 49 08 E9"

// CAurBehaviorCameraFollow::Control (exported): the fields the mod writes
//   addss xmm1,[rsi+0x88] (yaw added once) ; movss [rsi+0x54] (yaw)
//   addss xmm1,[rsi+0x8c] (pitch added once) ; movss [rsi+0x5c] (pitch)
#define PAT_CAM_YAW_ADD   "F3 0F 58 ?? 88 00 00 00"
#define PAT_CAM_PITCH_ADD "F3 0F 58 ?? 8C 00 00 00"
#define PAT_CAM_YAW_ST    "F3 0F 11 ?? 54"
#define PAT_CAM_PITCH_ST  "F3 0F 11 ?? 5C"
//   yaw velocity: mulss xmm1,[rsi+0x58] (per second, zeroed after use)
#define PAT_CAM_YAWVEL    "F3 0F 59 ?? 58"
#define PAT_CAM_GETPOS    "FF 90 C0 00 00 00"       // CAurObject::GetPosition vtable slot
//   mov rbx,[rsi+0x20] (target) ; mov rcx,[rsi+0x18] (camera object), both used through their vtables
#define PAT_CAM_TARGET    "48 8B ?? 20 48 85 ?? 75 ?? 48 8B ?? 18"
//   pitch clamp: movss xmm0,[rsi+0x78] (max) ... movss xmm1,[rsi+0x74] (min)
#define PAT_CAM_PITCH_LIM "F3 0F 10 ?? 78 0F 2F ?? 77 ?? 0F 28 ?? F3 0F 10 ?? 74"
//   distance clamp: movss xmm0,[rsi+0x84] (max) ... movss xmm1,[rsi+0x80] (min)
#define PAT_CAM_DIST_LIM  "F3 0F 10 ?? 84 00 00 00"
#define PAT_CAM_DIST_MIN  "F3 0F 10 ?? 80 00 00 00"
//   zoom (wheel): mulss xmm0,[rsi+0x4c] (one-shot zoom input, zeroed after use) ; mulss xmm0,[rip+..]
//   ... the distance is multiplied by the result: mulss xmm1,[rsi+0x48] ; movss [rsi+0x48],xmm1
#define PAT_CAM_ZOOM      "F3 0F 59 ?? 4C F3 0F 59 05"
#define PAT_CAM_DIST_ZOOM "F3 0F 59 ?? 48 F3 0F 11 ?? 48"
//   what it looks at: target position + offset (z: addss xmm8,[rsi+0x44])
#define PAT_CAM_FOCUS_Z   "F3 44 0F 58 ?? 44"
#define PAT_CAM_FOCUS_X   "F3 44 0F 58 ?? 3C"
#define PAT_CAM_FOCUS_Y   "F3 44 0F 58 ?? 40"
//   how fast it follows: mulss xmm6,[rsi+0x50] ; movss xmm0,[0.5]  (what is left of the lag = 0.5 ^ (dt * rate))
#define PAT_CAM_FOLLOW    "F3 0F 59 ?? 50 F3 0F 10 05"
#define CAM_SEARCH_RANGE  0x400
// Gob::SetSubtreeEnabled (exported): setne cl ; mov [part+0x34],cl (0 = the part and all below it are not drawn)
#define PAT_PART_ENABLED  "0F 95 C1 88 48 34"
#define PART_SEARCH_RANGE 0x30

// Camera::RenderScene / HitCheck (exported): scene +0x90, near / far clip distance +0x4d0 / +0x4d4
#define PAT_RS_SCENE      "48 83 BB 90 00 00 00 00"
#define PAT_RS_NEAR       "F3 0F 10 ?? D0 04 00 00"
#define PAT_RS_FAR        "F3 0F 10 ?? D4 04 00 00"
#define RS_SEARCH_RANGE   0x480
#define PAT_HC_SCENE      "48 83 B9 90 00 00 00 00"
#define HC_SEARCH_RANGE   0xC0
// Scene::DoFog (exported): fog start / end +0x144 / +0x148
#define PAT_FOG_START     "F3 0F 10 ?? 44 01 00 00"
#define PAT_FOG_END       "F3 0F 10 ?? 48 01 00 00"
#define FOG_SEARCH_RANGE  0x80

// the game's dialogue zoom ("Enable Dialog Zoom"), in the client camera's per-frame update:
//   call UpdateDialogCamera ; xor edi,edi ; test eax,eax ; je ; cmp byte [rbx+0x258],2 (state: 1 talking,
//   2 going back) ; mov dword [rbx+0x288],1
#define PAT_DLG_CALL      "E8 ?? ?? ?? ?? 33 FF 85 C0 74 ?? 80 BB 58 02 00 00 02 C7 83 88 02 00 00 01 00 00 00"
// UpdateDialogCamera, near its start: state 0x258, "the player turned" 0x280, "the player zoomed" 0x284
#define PAT_DLG_BODY      "80 B9 58 02 00 00 00 0F 84 ?? ?? ?? ?? 83 B9 80 02 00 00 00 74 ?? 83 B9 84 02 00 00 00"
#define DLG_SEARCH_RANGE  0x600
//   its zoom step: movaps xmm3,xmm9 ; mov rcx,rdi ; call ZoomTowards ; test eax,eax ; je ; test ebx,ebx
#define PAT_DLG_ZOOM      "41 0F 28 D9 48 8B CF E8 ?? ?? ?? ?? 85 C0 74 ?? 85 DB"
#define PAT_DLG_ZOOM_CALL 7
// ZoomTowards: call GetOptions ; cmp byte [rax+0x1d],2 ; je (does nothing in the Driving camera mode)
#define PAT_DLG_MODE      "E8 ?? ?? ?? ?? 80 78 1D 02 0F 84"
// GetOptions(CClientExoApp*): mov rax,[rcx+8] (the internal) ; mov rax,[rax] ; ret
#define PAT_APP_OPTIONS   "48 8B 41 08 48 8B 00 C3"

// in UpdateDriveMode: movsd xmm0,[rdi+0x44] (creature orientation), strafe keys 0x1c8 / 0x1cc
#define PAT_DRIVE_ORIENT  "F2 0F 10 ?? 44"
#define PAT_DRIVE_STRAFE  "39 ?? C8 01 00 00 ?? ?? 39 ?? CC 01 00 00"
//   turn keys 0x1c0 / 0x1c4 ; movsd xmm2,[rdi+0x38] ... mov eax,[rdi+0x40] (creature position)
#define PAT_DRIVE_TURN    "39 ?? C0 01 00 00 ?? ?? 39 ?? C4 01 00 00"
#define PAT_DRIVE_POS     "F2 0F 10 ?? 38"
// UpdateDialogCamera: movss xmm,[rdi+0x24c] (the distance it goes back to)
#define PAT_DLG_SAVED     "F3 0F 10 ?? 4C 02 00 00"
// the loop over CExoInput::GetEvents' result: r8d = [rdi] (value) ; call OnInput ; inc esi ; lea rdi,[rdi+0x28] (event size)
#define PAT_EVENT_LOOP    "44 8B 07 8B 50 10 48 8B CB E8 ?? ?? ?? ?? 44 8B F0 FF C6 48 8D 7F 28"
