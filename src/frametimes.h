// [Debug] LogFrames=1: frame times in BetterCamera.log, one line a second, in every camera mode so that the modes
// can be compared. Shared by both editions; each only calls these from its own hooks. All do nothing when it is off.
#pragma once
#include "clock.h"
#include "config.h"

namespace Frames {
extern double g_modTime;                    // seconds spent in the mod since the last line
extern int g_models;                        // models drawn since the last line

void Tick(bool inWorld, bool modCamera, bool turning, bool firstPerson);   // once at the start of every frame
void CameraUpdated(float pitch, float distance);                           // after every camera update
inline void ModelDrawn() { g_models++; }

// time the mod takes, for as long as this object lives, without the game's own code called inside it (GameTime)
struct ModTime {
    double t;
    ModTime() : t(g_cfg.logFrames ? Now() : 0) {}
    ~ModTime() { if (g_cfg.logFrames) g_modTime += Now() - t; }
};
struct GameTime {
    double t;
    GameTime() : t(g_cfg.logFrames ? Now() : 0) {}
    ~GameTime() { if (g_cfg.logFrames) g_modTime -= Now() - t; }
};
}
