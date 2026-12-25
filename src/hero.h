// Turning the hero with the camera, and the camera with the hero. Shared by both editions.
#pragma once
#include <cmath>
#include "edition.h"

struct HeroState {
    float fwdX = 0, fwdY = 1; double fwdTime = -10;   // where the camera looks on the ground plane, and when that was measured
    float sentX = 0, sentY = 0; double lastSend = -10, lastDirty = -10;
    bool unsent = false;        // the last turn still has to reach the server
    float heroYaw = NAN;        // the hero's yaw at the last camera update (FollowBehind=0)
    int strafeRun = 0;          // -1 / +1: a lone strafe key runs that way (hero faces it), 0 = off
};

bool Driving(void* in);                      // a movement key is held
bool TurnKeys(void* in);                     // a keyboard turn key is held
bool CanSteer(void* creature);               // the hero is ours to turn now
void WantFacing(void* creature, Vec3 dir);   // the facing the game turns the creature to
void* Hero();                                // the player's creature, null when this build cannot turn it

void TurnHero(HeroState& s, bool force, bool always = false);      // to where the camera looks
void FollowTurnKeys(HeroState& s, void* camera, bool looking);     // the turn keys turn the camera along (as in WoW)
