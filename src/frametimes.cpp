#include "frametimes.h"
#include "log.h"

namespace Frames {
double g_modTime = 0;
int g_models = 0;

namespace {
double g_last = -1, g_start = 0, g_sum = 0, g_worst = 0;
int g_frames = 0, g_over33 = 0, g_over50 = 0, g_cameras = 0;
bool g_wasIn = false, g_gpuLogged = false;
float g_pitch = 0, g_distance = 0;

void Clear(double now) {
    g_start = now; g_sum = g_worst = g_modTime = 0;
    g_frames = g_over33 = g_over50 = g_cameras = g_models = 0;
}

bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// which graphics card / driver draws the game ("GDI Generic" = no driver, everything on the CPU)
void LogGpu() {
    typedef const char*(WINAPI * GetStr)(unsigned);
    typedef void*(WINAPI * GetCtx)();
    HMODULE gl = GetModuleHandleA("opengl32.dll");
    if (!gl) return;
    GetStr str = (GetStr)(void*)GetProcAddress(gl, "glGetString");
    GetCtx ctx = (GetCtx)(void*)GetProcAddress(gl, "wglGetCurrentContext");
    if (!str || !ctx || !ctx()) return;
    const char *vendor = str(0x1F00), *card = str(0x1F01), *version = str(0x1F02);
    if (!card) return;
    g_gpuLogged = true;
    Log("graphics: %s | %s | OpenGL %s", vendor ? vendor : "?", card, version ? version : "?");
}
}  // namespace

void CameraUpdated(float pitch, float distance) { g_cameras++; g_pitch = pitch; g_distance = distance; }

void Tick(bool inWorld, bool modCamera, bool turning, bool firstPerson) {
    if (!g_cfg.logFrames) return;
    double now = Now(), ms = (now - g_last) * 1000;
    bool first = g_last < 0;
    if (!first && ms < 0.2) return;   // the game emptied its event queue twice in one frame
    g_last = now;
    bool focused = Focused(), in = inWorld && focused;
    if (!g_gpuLogged && in) LogGpu();
    if (g_wasIn && focused && !first && ms >= 500) Log("frames: nothing for %.0f ms (loading, or a freeze)", ms);
    if (!in || !g_wasIn || first) { g_wasIn = in; Clear(now); return; }
    g_frames++; g_sum += ms;
    if (ms > g_worst) g_worst = ms;
    if (ms > 33.4) g_over33++;
    if (ms > 50) g_over50++;
    if (now - g_start < 1.0) return;
    Log("frames: %.0f fps, average %.1f ms, worst %.1f, over 33 ms: %d, over 50 ms: %d | mod %.3f ms, camera updates %.1f, models drawn %.0f a frame | "
        "%s%s%s, pitch %.0f, distance %.1f",
        g_frames * 1000.0 / g_sum, g_sum / g_frames, g_worst, g_over33, g_over50, g_modTime * 1000 / g_frames,
        (double)g_cameras / g_frames, (double)g_models / g_frames, modCamera ? "mod camera" : "the game's camera",
        turning ? ", turning" : "", firstPerson ? ", first person" : "", g_pitch, g_distance);
    Clear(now);
}
}  // namespace Frames
