// winmm.dll proxy: fills the jump table of src/winmm_proxy.S from the system winmm.dll
#include <windows.h>

extern "C" void* g_winmm[];
extern "C" const char* const g_winmm_names[];

void Proxy_Load() {
    static HMODULE real = nullptr;
    if (real) return;
    char path[MAX_PATH];
    GetSystemDirectoryA(path, MAX_PATH);
    lstrcatA(path, "\\winmm.dll");
    real = LoadLibraryA(path);
    for (int i = 0; g_winmm_names[i]; i++) g_winmm[i] = real ? (void*)GetProcAddress(real, g_winmm_names[i]) : nullptr;
}
