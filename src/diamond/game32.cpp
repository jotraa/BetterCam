#include "game32.h"
#include "find32.h"

namespace G {
bool Init() { return D::Find(); }
void* App() { void* m = *(void**)D::g_AppManager; return m ? *(void**)m : nullptr; }
void* Internal() { void* a = App(); return a ? F<void*>(a, App_Internal) : nullptr; }
void* Player() { void* a = App(); return a && D::Player && Internal() ? ((void*(__thiscall*)(void*))D::Player)(a) : nullptr; }
void* Options() { void* i = Internal(); return i ? *(void**)i : nullptr; }
HWND Window() { return *(HWND*)D::g_Window; }
bool SoftPointer() { void* e = *(void**)D::g_ExoInput; return e && F<void*>(e, 4) && ((char(__thiscall*)(void*))D::SoftPointer)(e) == 1; }
bool HeroTurnAvailable() { return D::Player && D::SendFacing; }
void SetOrientation(void* cre, Vec3 d) {   // the Vector goes by value: three floats
    ((void(__thiscall*)(void*, float, float, float))(*(void***)cre)[vSetOrientation / 4])(cre, d.x, d.y, d.z);
}
void SendFacing(void* msg, const float* dir) { ((int(__thiscall*)(void*, const float*))D::SendFacing)(msg, dir); }
void TurnCamera(void* cam, float yaw, float pitch) { F<float>(cam, Cam_Yaw) += yaw; F<float>(cam, Cam_Pitch) += pitch; }
}
