# BetterCamera

A World of Warcraft style mouse camera for **Neverwinter Nights: Enhanced Edition** (Windows / Proton, 64-bit)
and **Neverwinter Nights Diamond Edition** (1.69, 32-bit). Each has its own package; the files are not interchangeable.

| Mouse | What it does |
|---|---|
| Right button held + move | camera follows the mouse, **the hero turns to face where the camera looks** |
| Left button held + move | camera orbits the hero; the hero keeps its facing |
| Both buttons held | run forward (steer with the mouse) |
| Mouse button 4 (back side button) | autorun on / off; the forward or back key stops it (more buttons or keys, e.g. Num Lock: `AutoRun` in the ini) |
| Strafe key alone | run sideways at full speed (the hero turns that way, the camera stays) |
| Click without moving | exactly what the game always did: move / attack / use, radial menu |
| Wheel | smooth zoom (`ZoomSmoothing` in the ini); zoom in all the way for **first person** (the hero is hidden), zoom out to come back |

Clicks on the interface (panels, quickbar, radial menu, spell targeting, dragging items) are never
touched. While the camera turns, the pointer is hidden and comes back where it was. Works on its own
or next to other mods (NWNPad included).

The mouse camera is a camera mode: it replaces the game's **Driving Camera Mode** entry, shown as
**Modern (WoW) Camera** in Options > Camera Mode. Pick it there; the other modes stay as they were.

## Install

1. Copy `winmm.dll` and `BetterCamera.ini` into `Neverwinter Nights - Enhanced Edition\bin\win32`
   (next to `nwmain.exe`).
2. **Linux / Proton / Heroic / Steam Play only:** let Wine load it with the launch option or
   environment variable `WINEDLLOVERRIDES="winmm=n,b"`. With NWNPad too:
   `WINEDLLOVERRIDES="winmm,version=n,b"`.
3. Start the game. `bin\win32\BetterCamera.log` says what was found and hooked.

To uninstall, delete the two files.

### Diamond Edition

Use the Diamond package: copy its `winmm.dll` and `BetterCamera.ini` next to `nwmain.exe` in the game's main folder,
then pick **Modern (WoW) Camera** in the camera mode option. `BetterCamera.log` appears in the same folder.

Not in the Diamond version: `SmoothStrafe`, `FirstPersonBody` and `FogDistance`. `AutoRun` takes mouse buttons, F1-F12,
NumLock and the Insert / Home / End / Page keys, and the game sees those presses too.

## Other mods that also use winmm.dll

Only one file can be called `winmm.dll`, but BetterCamera can load another mod that uses the same
name (chain loading). Rename the other mod's `winmm.dll`, for example to `winmm_othermod.dll`, keep it
in `bin\win32`, and name it in `BetterCamera.ini`:

    [Chain]
    Forward=winmm_othermod.dll

BetterCamera loads it and passes the game's winmm calls through it, so both mods work. `Load=` loads
more mod DLLs (comma-separated) that only need to be loaded. `BetterCamera.log` says what was loaded.
A mod that finds its winmm.dll by name instead of in the Windows system folder would get BetterCamera
back and call it in a circle. BetterCamera checks for that (imports, delay-loaded imports, and exports
that jump back into it): such a mod is still loaded, but the game's winmm calls go straight to Windows.
An unusual mod that only looks up winmm by name later, while the game runs, can't be detected that way.

## Settings (`BetterCamera.ini`)

`Sensitivity`, `PitchSensitivity`, `InvertX` / `InvertY`, `DragThreshold` (how far the mouse moves
before a click becomes a camera drag), `RightButtonTurnsHero`, `LeftButtonOrbits` (0 = the left
button works exactly as before), `BothButtonsRun`, `AutoRun` (buttons / keys that toggle autorun, e.g. `Mouse4, NumLock`; empty = off), `SmoothStrafe` (a lone strafe key runs sideways
instead of the slow side step), `ForwardKey` (the key bound to "move forward" in the game, default W).
`[Camera]`: `FollowBehind` (0, the default = the camera never swings behind the hero by itself, like
WoW's "Never" following style; the turn keys still turn it with the hero. 1 = the game's own Driving
swing). `FirstPerson=0` stops zooming in from going to first person. `MaxPitch` (default 170) lets the camera go below the hero's head and look up, as in WoW; it comes in closer so it stays above the ground (89 = the game's own limit). It can also change the zoom limits; the log shows the game's own values when you
enter an area: `MaxZoom` (50 in the ini that comes with the mod, the game's own is 25) and `MinZoom`. `FirstPersonEyeHeight` puts first
person at the eyes of the model you play (race, size, sitting, shapeshifted), `FirstPersonEyeOffset` adjusts it in centimetres (e.g. `5` or `-5`). `FirstPersonBody=1` shows your own
body (without the head) when you look down. `FogDistance`
(100 in the ini) moves nearer fog out to that many metres, in every camera mode; empty = each area's own. Creatures still appear at about
45 m, which is up to the server. For the other limits, empty = the game's own. `[CameraMode]`: `ReplaceDrivingMode=0` makes the mouse camera work in every camera
mode; `Name` is what the Driving entry is called.

`[Debug]`: `LogFrames=1` writes the frame times and the graphics card to the log, once a second in every camera mode (to find out
what stutters).

## Game updates

BetterCamera has no hard-coded addresses. It finds what it needs when the game starts:

* by **name** from `nwmain.exe`'s export table: SDL2 (input), the Aurora camera
  (`CAurBehaviorCameraFollow::Control`), the interface's mouse handlers (`CGuiMan::HandleL/RMouseDown`)
  and `g_pAppManager`;
* by **byte pattern** (`src/patterns.h`) for the few client internals that are not exported
  (the player creature, the facing message, the hero's orientation, the dialogue camera). The patterns wildcard what
  moves between builds and keep the structure offsets literal, so a build that changes an offset
  makes the pattern miss and switches that feature off (logged) instead of writing to the wrong
  place.

If an update breaks the hero turning, the camera keeps working. If it breaks the camera, the mod does
nothing at all. To check a new game build without starting it:

    make check GAMEEXE="/path/to/bin/win32/nwmain.exe"

Diamond's exe exports nothing, so there everything is found by pattern (`src/diamond/find32.cpp`), with the same rules:

    make check-diamond GAMEEXE="/path/to/nwmain.exe"

## Build

Needs `mingw-w64-gcc` (`x86_64-w64-mingw32-g++`) and Python 3.

    make            # build/winmm.dll
    make diamond    # build-diamond/winmm.dll; needs a 32-bit MinGW, MINGW32=/path/to/bin/
    make release    # dist/: one zip per edition, from the two DLLs above

## How it works

* `SDL_PollEvent` (the game's event pump) is hooked through SDL2's dynapi table: mouse buttons,
  motion and the forward key are watched. While the camera turns, motion is kept from the game and
  SDL relative mouse mode hides and frees the pointer.
* `CGuiMan::HandleL/RMouseDown` is the game asking its interface "is this click yours?" before it acts
  on the world. A world click is held back while the button is down. If the button comes up without
  a drag, the press is replayed, so the game does exactly what it would have done.
* `CAurBehaviorCameraFollow::Control` (the camera's per-frame update) gets the mouse movement in its
  one-shot yaw / pitch inputs (`+0x88` / `+0x8c`). The camera's look direction is read back from it.
* The hero turns the way the game's turn keys turn it: the wanted facing plus the facing message
  (6 / 0x1c) while standing. While walking, the keyboard-drive update sends the new orientation
  ("send now" flag).

* First person: the camera's one-shot zoom input (`+0x4c`) shows a zoom in at the closest distance;
  the distance then drops to almost 0, so the camera sits at the point it looks at above the hero.
  `Gob::Render` skips the hero's model while it is there.
  The camera's focus height is then the model's head node (`Gob::GetPartPosition`), as animated.
* Fog: `Camera::RenderScene` and `Camera::HitCheck` run with the camera's far clip and the scene's fog range moved out,
  and get the area's own values back right after. Zoomed out past 25 m, the fog moves along.
* Dialogue zoom ("Enable Dialog Zoom"): the game skips it in the Driving camera mode, so its update runs as if another
  mode was selected. Turning or zooming by hand during a conversation takes over from it.
* A lone strafe key: the keyboard-drive update (hooked at its one call site) sees "forward" with the
  hero facing sideways from the camera, so it runs instead of side-stepping.
* The camera mode: `camera.mode` is read from the game's config (2 = Driving), and the Driving
  entry's name in the talk table is overridden.

No game files are included; you need your own copy of the game.

## License

BetterCamera: MIT, see `LICENSE`.

MinHook (https://github.com/TsudaKageyu/minhook): see `third_party/minhook/LICENSE.txt`.
