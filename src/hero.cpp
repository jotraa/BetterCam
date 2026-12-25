#include "hero.h"
#include "clock.h"
#include "config.h"

bool Driving(void* in) {
    for (size_t o : G::In_DriveKeys) if (F<int>(in, o)) return true;
    return false;
}
bool TurnKeys(void* in) { return F<int>(in, G::In_TurnL) || F<int>(in, G::In_TurnR); }
bool CanSteer(void* cre) { return (F<uint8_t>(cre, G::Cre_DriveFlags) & 2) && F<int>(cre, G::Cre_DriveOk); }
void WantFacing(void* cre, Vec3 dir) {
    F<Vec3>(cre, G::Cre_WantFacing1) = dir;
    F<Vec3>(cre, G::Cre_WantFacing2) = dir;
}
void* Hero() { return G::HeroTurnAvailable() ? G::Player() : nullptr; }

void TurnHero(HeroState& s, bool force, bool always) {
    if (!g_cfg.rightTurnsHero && !always) return;
    if (s.strafeRun) return;                       // the drive update faces the hero sideways itself
    double now = Now();
    if (now - s.fwdTime > 0.25) return;            // no fresh camera direction
    void* in = G::Internal();
    void* cre = Hero();
    if (!in || !cre || !CanSteer(cre)) return;
    Vec3 dir = {s.fwdX, s.fwdY, 0.0f};
    const float cos1 = 0.99999f;   // ~0.25 degree
    // turn the model right away, every frame: setting only the wanted facing (or doing it a few times a
    // second) lets the model catch up in steps, which shows as a stutter. Only the network side is throttled.
    Vec3 cur = F<Vec3>(cre, G::Cre_Orient);
    float l = sqrtf(cur.x * cur.x + cur.y * cur.y);
    if (force || l < 0.01f || (cur.x * dir.x + cur.y * dir.y) / l < cos1) G::SetOrientation(cre, dir);
    WantFacing(cre, dir);
    if (!force && s.sentX * dir.x + s.sentY * dir.y > cos1) { s.unsent = false; return; }
    if (Driving(in)) {
        // walking with the keys: the drive update sends the creature's orientation; ask it to send soon
        if (!force && now - s.lastDirty < 0.05) { s.unsent = true; return; }
        F<int>(in, G::In_DriveDirty) = 1;
        s.lastDirty = now;
    } else {
        // standing: the facing message, as the game's turn keys send it (at most 10x a second)
        if (!force && now - s.lastSend < 0.1) { s.unsent = true; return; }
        void* msg = F<void*>(in, G::In_Message);
        if (!msg) return;
        G::SendFacing(msg, &dir.x);
        s.lastSend = now;
    }
    s.sentX = dir.x; s.sentY = dir.y; s.unsent = false;
}

// FollowBehind=0: the camera stays where it was put, but the keyboard turn keys turn it together with the
// hero (as in WoW), by the hero's own turn since the last update
void FollowTurnKeys(HeroState& s, void* cam, bool looking) {
    void* in = G::Internal();
    void* cre = Hero();
    if (!in || !cre) { s.heroYaw = NAN; return; }
    Vec3 o = F<Vec3>(cre, G::Cre_Orient);
    if (o.x * o.x + o.y * o.y < 1e-4f) { s.heroYaw = NAN; return; }
    float yaw = atan2f(-o.x, o.y) * 57.29578f;   // as the game's own Yaw(Vector)
    if (TurnKeys(in) && !looking && !s.strafeRun && !std::isnan(s.heroYaw)) {
        float d = yaw - s.heroYaw;
        while (d > 180) d -= 360;
        while (d < -180) d += 360;
        if (fabsf(d) < 45) G::TurnCamera(cam, d, 0);   // a big jump is a teleport or a script, not a key turn
    }
    s.heroYaw = yaw;
}
