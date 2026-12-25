#pragma once
// a mouse button or keyboard key the player chose for an action
struct Bind {
    bool mouse = false;
    int code = 0;          // SDL mouse button (2 = middle, 4 / 5 = side buttons) or SDL scancode
    bool text = false;     // a key that types text: ignored while a text box (chat) has the keyboard
    bool held = false;     // runtime: its press was taken from the game, so its release is too
};
struct Config {
    bool enabled = true;
    // [Mouse]
    float sensitivity = 0.25f;     // degrees of camera turn per mouse count
    float pitchSensitivity = 0.0f; // 0 = same as sensitivity
    bool invertX = false, invertY = false;
    int dragThreshold = 4;         // pixels the mouse must move with a button held before it turns the camera
    bool rightTurnsHero = true;    // RMB drag: the hero faces where the camera looks (WoW mouselook)
    bool leftOrbit = true;         // LMB drag: orbit the camera around the hero
    bool bothRun = true;           // LMB + RMB: run forward
    bool smoothStrafe = true;      // a lone strafe key runs sideways (hero faces that way) instead of the slow side step
    int runScancode = 26;          // SDL scancode of the game's "move forward" key (26 = W)
    int runKeycode = 'w';
    Bind autoRun[4];               // [Mouse] AutoRun: buttons / keys that toggle autorun (default Mouse4)
    int autoRunCount = 0;
    // [Camera] limits (NAN = keep the game's own)
    float minPitch, maxPitch, minZoom, maxZoom;
    float zoomSmoothing = 0.12f;   // seconds the wheel zoom takes to glide (time constant), 0 = the game's own steps
    bool firstPerson = true;       // zooming in past the closest distance goes to first person (WoW)
    bool fpEyeHeight = true;       // first person at the height of the model's own eyes (race, size, phenotype)
    float fpEyeOffset = 0.0f;      // metres added to that (centimetres in the ini)
    bool fpBody = false;           // first person shows the body (without its head)
    float fogDistance = 0.0f;      // metres the area's fog ends at, at least (0 = the area's own)
    bool followBehind = false;     // the game's Driving swing: the camera turns to behind the hero (WoW "Always")
    bool logCamera = true;
    bool logDrive = false;         // [Debug] LogDrive: log the movement keys and the strafe decision         // log the camera's own limits once (for tuning the values above)
    bool logFrames = false;        // [Debug] LogFrames: frame times once a second
    // [CameraMode]
    bool onlyInDrivingMode = true; // the mouse camera is the game's Driving camera mode (renamed below)
    char modeName[64] = "Modern (WoW) Camera";
};
extern Config g_cfg;
void Config_Load(const char* ini);
