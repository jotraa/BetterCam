// Where things are in the 32-bit nwmain.exe, found by what the code looks like (no fixed addresses).
#pragma once
#include <cstdint>
#include <cstddef>

namespace D {
// needed: without these the mod does nothing
extern uintptr_t Frame, OnInput, LDown, RDown, Control, SoftPointer, HidePointer, ShowPointer;
extern uintptr_t g_AppManager, g_ExoInput, g_GuiMan, g_Window;     // addresses of the game's global variables
// optional: 0 = that feature is off
extern uintptr_t Player, SendFacing;                                // hero turning (both or none)
extern uintptr_t Dialog;                                            // conversation camera
extern uintptr_t TlkFetch, StrCtor, StrDtor;                        // the menu entry's name (all or none)
extern uintptr_t ModeUpdate;                                        // the camera mode's update: it filters the wheel
extern uintptr_t g_DistMin, g_DistMax;                              // the zoom limits it goes by (floats)
extern uintptr_t GobRender, GobHitCheck;                            // first person (these and ModeUpdate, or none)
extern uintptr_t GobPartPosition;                                   // first person at eye height
// models attached to another model (head, hair, weapons): the game draws each by itself. 0 = not found
extern uintptr_t AttachTables[8];                                   // the attachment classes' function tables
constexpr size_t Gob_Behavior = 0x17C, Attach_Parent = 0x14;
bool Find();   // false: this game build is not supported (logged)
}
