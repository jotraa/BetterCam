// Runs the mod's own search (find32.cpp) against a 32-bit nwmain.exe on disk, without starting the game:
//   check.exe path\to\nwmain.exe      exit code 0 = every feature would work
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include "find32.h"
#include "../scan.h"

void Log(const char* f, ...) { va_list a; va_start(a, f); printf("  "); vprintf(f, a); printf("\n"); va_end(a); }

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: check nwmain.exe\n"); return 2; }
    // mapped like a program but not run
    HMODULE m = LoadLibraryExA(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) { printf("cannot load %s (error %lu)\n", argv[1], GetLastError()); return 2; }
    Scan::UseModule(m);
    bool ok = D::Find();
    struct { const char* n; uintptr_t v; } all[] = {
        {"frame input", D::Frame}, {"input event", D::OnInput}, {"left press", D::LDown}, {"right press", D::RDown},
        {"camera update", D::Control}, {"pointer kind", D::SoftPointer}, {"pointer hide", D::HidePointer}, {"pointer show", D::ShowPointer},
        {"var app manager", D::g_AppManager}, {"var input", D::g_ExoInput}, {"var interface", D::g_GuiMan}, {"var window", D::g_Window},
        {"player creature", D::Player}, {"facing message", D::SendFacing}, {"conversation camera", D::Dialog}, {"menu text", D::TlkFetch},
        {"string from text", D::StrCtor}, {"string clean-up", D::StrDtor}, {"camera mode update", D::ModeUpdate}, {"var zoom limit near", D::g_DistMin}, {"var zoom limit far", D::g_DistMax}, {"model drawing", D::GobRender},
        {"model under pointer", D::GobHitCheck}, {"model part position", D::GobPartPosition}, {"attachment class 1", D::AttachTables[0]}, {"attachment class 4", D::AttachTables[3]}};
    for (auto& e : all) { printf("%s %-20s %08x\n", e.v ? "ok  " : "FAIL", e.n, (unsigned)e.v); if (!e.v) ok = false; }
    printf(ok ? "ALL OK\n" : "SOME CHECKS FAILED\n");
    return ok ? 0 : 1;
}
