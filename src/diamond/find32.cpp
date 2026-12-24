// Finds the game's functions and variables in the 32-bit nwmain.exe (see find32.h).
//
// Patterns leave out (??) everything that moves when the exe is built differently: addresses of variables and
// calls, exception handler addresses. The structure offsets the mod relies on are literal: if another build moved
// one, its pattern does not match and the feature that needs it is off (logged), instead of writing elsewhere.
// A function has to match exactly once. Variables are read out of the instructions that use them, from two
// places that must agree where there are two. src/diamond/check.cpp runs this file against an exe on disk.
#include "find32.h"
#include "../log.h"
#include "../scan.h"

namespace D {
uintptr_t Frame, OnInput, LDown, RDown, Control, SoftPointer, HidePointer, ShowPointer;
uintptr_t g_AppManager, g_ExoInput, g_GuiMan, g_Window;
uintptr_t Player, SendFacing, Dialog, TlkFetch, StrCtor, StrDtor, ModeUpdate, g_DistMin, g_DistMax, GobRender, GobHitCheck, GobPartPosition, AttachTables[8];

namespace {
uint32_t U32(uintptr_t p) { return *(const uint32_t*)p; }

bool One(uintptr_t& out, const char* pat, const char* what) {
    int n = Scan::FindAll(pat, &out);
    if (n == 1) return true;
    Log("%s: %d matches (want 1)", what, n);
    out = 0;
    return false;
}

struct Need { const char* pat; const char* what; };
template <int N> bool Has(uintptr_t at, size_t range, const Need (&need)[N]) {
    bool ok = true;
    for (auto& e : need)
        if (!Scan::Find(e.pat, at, at + range, nullptr)) { Log("not where expected: %s", e.what); ok = false; }
    return ok;
}
bool At(uintptr_t at, const char* pat, const char* what) {
    uintptr_t f = 0;
    if (Scan::InText(at) && Scan::Find(pat, at, at + 64, &f) && f == at) return true;
    Log("not what was expected: %s", what);
    return false;
}

// the only call to a function
bool CallTo(uintptr_t fn, uintptr_t& site, const char* what) {
    int n = 0;
    for (uintptr_t p = Scan::TextLo(); p + 5 <= Scan::TextHi(); p++)
        if (*(const uint8_t*)p == 0xE8 && Scan::Rel32(p) == fn) { if (!n) site = p; n++; }
    if (n == 1) return true;
    Log("%s: %d calls (want 1)", what, n);
    return false;
}

bool FindInput() {
    if (!One(Frame, "64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 A1 ?? ?? ?? ?? 64 89 25 00 00 00 00 81 EC 48 01 00 00 55 8B E9 8B 08 E8", "frame input") ||
        !One(OnInput, "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC F0 01 00 00 53 8B 9C 24 04 02 00 00 55 56", "input event") ||
        !One(LDown, "8B 44 24 04 56 8B F1 8B 4E 38 85 C9 57 89 46 78 74 0F 8B 11", "interface left press") ||
        !One(RDown, "56 8B F1 8B 4E 38 85 C9 57 74 0D 8B 01 FF 50 54 5F B8 01 00 00 00", "interface right press") ||
        !One(HidePointer, "56 8B F1 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 3C 01 75 0F 8B 8E 88 00 00 00 8B 01 6A 00", "pointer hide") ||
        !One(ShowPointer, "56 8B F1 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 3C 01 75 24 8B 56 30 8B 8E 88 00 00 00", "pointer show")) return false;
    static const Need pointer[] = {{"8B 96 B0 00 00 00 8B 86 AC 00 00 00", "pointer position"}};
    if (!Has(OnInput, 0x400, pointer)) return false;
    g_AppManager = U32(Frame + 15);

    g_ExoInput = U32(ShowPointer + 5);
    SoftPointer = Scan::Rel32(ShowPointer + 9);
    if (U32(HidePointer + 5) != g_ExoInput || Scan::Rel32(HidePointer + 9) != SoftPointer) { Log("pointer hide and show do not agree"); return false; }
    if (!At(SoftPointer, "8B 41 04 8A 80 20 02 00 00 C3", "pointer kind")) return false;

    // CGuiMan* is loaded right before each of the two calls
    uintptr_t l = 0, r = 0;
    if (!CallTo(LDown, l, "interface left press") || !CallTo(RDown, r, "interface right press")) return false;
    if (!At(l - 7, "8B 0D ?? ?? ?? ?? 50 E8", "interface manager") || !At(r - 6, "8B 0D ?? ?? ?? ?? E8", "interface manager (2)")) return false;
    g_GuiMan = U32(l - 5);
    if (U32(r - 4) != g_GuiMan) { Log("the interface presses do not agree"); return false; }
    static const Need repeat[] = {{"8B 85 B8 00 00 00 57 BF 01 00 00 00 3B C7", "held click repeat"}};
    if (!Has(l - 0x40, 0x40, repeat)) return false;

    // the game's own pointer move: ClientToScreen(window, ..) ; SetCursorPos
    uintptr_t w = 0;
    if (!One(w, "A1 ?? ?? ?? ?? 8B F1 8B 4C 24 14 52 50 89 4C 24 10 FF 15 ?? ?? ?? ?? 8B 4C 24 08 8B 54 24 04 51 52 FF 15", "window")) return false;
    g_Window = U32(w + 1);

    // the options' camera mode: call GetOptions ; cmp byte [eax+0x1d], 2
    uintptr_t o = 0;
    if (!Scan::FindAll("E8 ?? ?? ?? ?? 80 78 1D 02 75", &o)) { Log("not where expected: camera mode option"); return false; }
    return At(Scan::Rel32(o), "8B 41 04 8B 00 C3", "client options");
}

bool FindCamera() {
    if (!One(Control, "83 EC 6C 8B 44 24 70 53 56 57 8B F1 50 C7 44 24 68 00 00 00 00", "camera update")) return false;
    static const Need fields[] = {
        {"8B 7E 14 33 DB 3B FB 75 ?? 8B 4E 10", "camera target / object"},
        {"D8 4E 40 89 5E 40 D8 46 3C D9 5E 3C", "camera yaw"},
        {"D8 46 44 D9 5E 44", "camera pitch"},
        {"D9 46 44 D9 46 60 DE D9", "camera pitch max"},
        {"D9 46 60 D9 46 5C D8 D9", "camera pitch min"},
        {"D8 4E 34 D8 0D", "camera zoom input"},
        {"D8 4E 30 89 5E 34 D9 5E 30", "camera distance"},
        {"D9 46 30 D9 46 6C DE D9", "camera distance max"},
        {"D9 46 6C D9 46 68 D8 D9", "camera distance min"},
        {"FF 50 60 D9 00", "camera GetPosition"},
    };
    return Has(Control, 0x3E0, fields);
}

void FindHero() {
    uintptr_t a = 0, m = 0, p = 0, s = 0;
    // the keyboard walking update: the hero, and whether the keys may move it
    if (!One(a, "8B 08 57 E8 ?? ?? ?? ?? 8B F8 85 FF 0F 84 ?? ?? ?? ?? F6 87 90 02 00 00 02 0F 84 ?? ?? ?? ?? 8B 87 78 03 00 00", "keyboard walking")) return;
    p = Scan::Rel32(a + 3);
    static const Need fields[] = {
        {"8B 86 20 01 00 00", "send now flag"},
        {"8B 86 24 01 00 00 85 C0 ?? ?? 8B 86 28 01 00 00 85 C0 ?? ?? 8B 86 2C 01 00 00 85 C0 ?? ?? 8B 86 30 01 00 00 85 C0 ?? ?? "
         "8B 86 34 01 00 00 85 C0 ?? ?? 8B 86 38 01 00 00 85 C0 ?? ?? 8B 86 3C 01 00 00", "movement keys"},
        {"C7 86 20 01 00 00 00 00 00 00", "send now flag (2)"},
        {"8D 4F 38", "creature orientation"},
        {"8D 6F 2C", "creature position"},
        {"8D 8F CC 01 00 00", "creature wanted facing"},
        {"8D 8F D8 01 00 00", "creature wanted facing (2)"},
        {"FF 92 90 00 00 00", "creature SetOrientation"},
    };
    if (!At(p, "8B 49 04 E9", "player creature") || !Has(a, 0xB80, fields)) return;
    if (!Scan::Find("8B 8E 6C 01 00 00 E8", a, a + 0xB80, &m)) { Log("not where expected: message object"); return; }
    s = Scan::Rel32(m + 6);
    if (!At(s, "83 EC 08 56 57 6A 01 6A FF 8B F1 6A 08", "facing message")) return;
    Player = p; SendFacing = s;
}

void FindDialog() {
    uintptr_t d = 0;
    if (!One(d, "64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 64 89 25 00 00 00 00 83 EC 34 56 8B F1 8B 46 4C 85 C0 0F 84 ?? ?? ?? ?? 8A 86 18 01 00 00", "conversation camera")) return;
    static const Need fields[] = {
        {"8B 86 40 01 00 00", "conversation: player turned"}, {"8B 86 44 01 00 00", "conversation: player zoomed"},
        {"D8 BE 0C 01 00 00", "conversation: saved distance"}, {"80 BE 18 01 00 00 02", "conversation: going back"},
    };
    if (Has(d, 0x680, fields)) Dialog = d;
}

void FindText() {
    uintptr_t t = 0, c = 0, d = 0;
    if (One(t, "6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 50 53 55 56 8B E9 57 8D 4C 24 10 E8 ?? ?? ?? ?? 8D 4C 24 18 C7 44 24 68 00 00 00 00", "menu text") &&
        One(c, "53 56 8B 74 24 0C 85 F6 57 8B D9 74 50 83 C9 FF 33 C0 8B FE F2 AE F7 D1", "string from text") &&
        One(d, "56 8B F1 8B 06 85 C0 74 16 50 C7 46 04 00 00 00 00 E8", "string clean-up")) { TlkFetch = t; StrCtor = c; StrDtor = d; }
}

void FindMode() {
    // void in a scripted camera; else the Driving camera's update or the other modes' one. Both return what is
    // left of the wheel's input: nothing towards the hero at the closest distance, nothing away at the farthest
    uintptr_t m = 0, lo = 0, hi = 0;
    if (!One(m, "56 8B F1 8B 86 98 00 00 00 85 C0 74 08 D9 44 24 0C 5E C2 08 00 A1 ?? ?? ?? ?? 8B 08 E8 ?? ?? ?? ?? 80 78 1D 02 75 ?? 8B 4C 24 0C 8B 54 24 08 51 52 8B CE E8", "camera mode update")) return;
    uintptr_t drive = Scan::Rel32(m + 0x33);
    if (!Scan::InText(drive) || Scan::Find("D8 1D ?? ?? ?? ?? DF E0 F6 C4 41 74 ?? D9 44 24 50", drive, drive + 0xCE0, &lo) != 1 ||
        Scan::Find("D8 1D ?? ?? ?? ?? DF E0 F6 C4 01 75 ?? D9 44 24 50", drive, drive + 0xCE0, &hi) != 1) { Log("not where expected: zoom limits"); return; }
    ModeUpdate = m; g_DistMin = U32(lo + 2); g_DistMax = U32(hi + 2);
}

void FindModel() {
    if (!ModeUpdate) return;
    uintptr_t r = 0, h = 0, p = 0;
    if (!One(r, "83 EC 0C 56 8B F1 8B 46 78 85 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? 8A 86 6A 01 00 00 84 C0", "model drawing") ||
        !One(h, "83 EC 28 53 55 56 57 8B 7C 24 58 85 FF 8B F1 75 05 BF ?? ?? ?? ?? 8B 46 64 85 C0", "model under the pointer")) return;
    GobRender = r; GobHitCheck = h;
    static const Need focus[] = {{"D8 46 2C", "camera focus height"}};
    if (One(p, "8B 54 24 04 8B 01 83 EC 1C 52 FF 90 10 01 00 00 85 C0 75 06 83 C4 1C C2 0C 00", "model part position") && Has(Control, 0x3E0, focus)) GobPartPosition = p;
}

// What a model hangs on: its behaviour object, when that is one of the attachment classes, names the parent.
void FindAttached() {
    uintptr_t b = 0, c = 0, v = 0;
    if (!One(b, "8B 54 24 04 8B C1 8B 88 7C 01 00 00 85 C9 89 90 7C 01 00 00", "model behaviour") ||
        !One(c, "8B 44 24 14 53 55 56 8B F1 33 DB 57 8D 7E 04 89 5F 04 89 5F 08 89 1F 89 74 24 10 89 46 10 8D 6E 14", "model attachment")) return;
    uintptr_t ctor = c - 0x16;
    if (!At(ctor, "6A FF 68 ?? ?? ?? ?? 64 A1", "model attachment start") || !Scan::Find("C7 06", c, c + 0x40, &v)) return;
    int n = 0;
    AttachTables[n++] = U32(v + 2);
    for (uintptr_t p = Scan::TextLo() + 2; p + 0x25 <= Scan::TextHi() && n < 8; p++) {   // the classes built on it
        const uint8_t* s = (const uint8_t*)p;
        if (s[0] == 0xE8 && s[-2] == 0x8B && s[-1] == 0xCE && Scan::Rel32(p) == ctor && Scan::Find("C7 06", p + 5, p + 0x20, &v))
            AttachTables[n++] = U32(v + 2);
    }
}
}  // namespace

bool Find() {
    if (!Scan::Init()) { Log("no code section"); return false; }
    if (!FindInput() || !FindCamera()) return false;
    FindHero(); FindDialog(); FindText(); FindMode(); FindModel(); FindAttached();
    if (!Player) Log("off in this game build: hero turning");
    if (!Dialog) Log("off in this game build: dialogue zoom with the mouse camera");
    if (!TlkFetch) Log("off in this game build: the camera mode's own name (it stays \"Driving Camera Mode\")");
    if (!GobRender) Log("off in this game build: first person");
    else if (!AttachTables[0]) Log("off in this game build: hiding what the hero carries in first person");
    if (GobRender && !GobPartPosition) Log("off in this game build: first person at eye height");
    return true;
}
}  // namespace D
