/* Enemy knockdowns from movement and direct grenade hits. Controller
   coordinates, render coordinates and time use the same level frame. */
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/ClosestPoint.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include "config.h"
#include "dive.h"
#include "jump.h"
#include "knockdown.h"
#include "ragdoll.h"
extern "C" {
#include "game.h"
}

using namespace JPH;

namespace {
enum Move { None, Roll, Dive, Jump };
const char* const names[] = { "-", "roll", "dive", "jump" };

struct Candidate {
    void* actor;
    Vec3 at;
    float radius;
};

struct Contact {
    void* actor = nullptr;
    void* top = nullptr;
    Vec3 from = Vec3::sZero(), to = Vec3::sZero(), dir = Vec3::sZero();
    float speed = 0, distance = 0;
};

struct GrenadeHit {
    void* actor;
    void* top;
    Vec3 at, vector; // impact direction or explosion centre
    int part;
    float strength, remaining;
    bool blast, player, hasCenter, weaponBlast, boss;
    const void* waitFor;
};

constexpr int kCandidates = 64;

struct Tracker {
    void* player = nullptr;
    Move move = None;
    bool sampled = false;
    float elapsed = 0, remaining = 0, nearest = 100;
    Vec3 last = Vec3::sZero(), velocity = Vec3::sZero();
    int count = 0, seen = 0;
    void* handled[kCandidates]{}; // already knocked down or shielded by a wall this move
    int handledCount = 0, hits = 0;
    Candidate enemies[kCandidates];
    void* thrownTargets[kCandidates];
    int thrownCount = 0;
    Contact contacts[kCandidates];
    int contactsCount = 0;
    GrenadeHit grenades[kCandidates];
    int grenadeCount = 0;
} t;

Vec3 point(const float* p) {
    return Vec3(p[0], p[1], p[2]);
}

Move action(int id) {
    JumpKind kind = jump_kind(id);
    if (kind == JumpShootDodge) return Dive;
    if (kind == JumpNormal) return Jump;
    if (id >= 0 && id < 280 && id % 70 >= 18 && id % 70 <= 25) return Roll;
    return None;
}

void finish() {
    if (t.move != None)
        game_log("knock end %s t %.3f candidates %d closest %.3f hits %d",
            names[t.move], t.elapsed, t.seen, t.nearest, t.hits);
    t.move = None;
    t.handledCount = t.hits = 0;
    t.count = 0;
    t.contactsCount = 0;
    t.thrownCount = 0;
}

// Run with the renderer's current room transform. A nearby opponent may
// be around a door jamb or on the other side of a thin partition.
bool blocked(const Contact& c, bool low) {
    static float triangles[4096 * 9];
    Vec3 from = c.from, to = c.to;
    to.SetY(to.GetY() + (low ? -0.48f : 0.10f));
    from.SetY(from.GetY() + (low ? -0.46f : 0.08f));
    float center[] = { from.GetX(), from.GetY(), from.GetZ() };
    float hands[12];
    int points = 0;
    for (void* man : { t.player, c.actor })
        for (int hand : { kHandR, kHandL })
            if (game_bone_point(man, kBoneName[hand], hands + 3 * points))
                ++points;
    int count = game_level_triangles(t.player, hands, points, center, 2.0f, triangles, 4096);
    for (int i = 0; i < count; ++i) {
        const float* p = triangles + i * 9;
        Vec3 a = point(p), b = point(p + 3), e = point(p + 6);
        Vec3 n = (b - a).Cross(e - a);
        float s = (from - a).Dot(n), r = (to - a).Dot(n);
        if (s * r >= 0)
            continue;
        Vec3 q = from + (to - from) * (s / (s - r));
        uint32 feature;
        if (ClosestPoint::GetClosestPointOnTriangle(a - q, b - q, e - q, feature).LengthSq() < 1.0e-8f)
            return true;
    }
    return false;
}
} // namespace

extern "C" void knock_reset(void) {
    finish();
    t = {};
}

extern "C" void knock_apply_settings(void) {
    if (!config_knockdown())
        finish();
    // Pending contacts have no physical body yet. Keep unrelated blasts.
    for (int i = t.grenadeCount - 1; i >= 0; --i) {
        const auto& hit = t.grenades[i];
        bool enabled = !hit.blast ? config_grenade_impact() :
            hit.weaponBlast ? config_grenade_blast(hit.player) : config_object_blast(hit.player);
        if (!enabled || (hit.boss && !config_boss_blast()))
            t.grenades[i] = t.grenades[--t.grenadeCount];
    }
}

extern "C" void knock_animation(void* player, int lower) {
    if (!config_knockdown() || !player || lower < 0)
        return;
    if (t.player != player) {
        knock_reset();
        t.player = player;
    }
    if (t.move == Jump && lower < 280 && (lower % 70 == 42 || lower % 70 == 43)) {
        if (lower % 70 == 43)
            t.remaining = std::min(t.remaining, 0.10f);
        return;
    }
    Move next = action(lower);
    if (next == t.move)
        return;
    finish();
    if (next == None)
        return;
    t.move = next;
    t.elapsed = 0;
    t.remaining = next == Roll ? 0.83f : next == Dive ? 1.15f : 1.25f;
    t.velocity = Vec3::sZero();
    t.nearest = 100;
    t.seen = 0;
    game_log("knock start %s anim %d", names[next], lower);
}

extern "C" int knock_tracking(void) {
    return config_knockdown() && ((t.move != None && t.handledCount < kCandidates) || ragdoll_player_thrown());
}

extern "C" void knock_candidate(void* character, const float at[3], float radius) {
    if (!knock_tracking() || !character || character == t.player || !at || t.count >= kCandidates ||
        !(radius > 0.1f && radius < 0.8f) || game_is_dead(character) || ragdoll_downed(character))
        return;
    for (int i = 0; i < t.handledCount; ++i)
        if (t.handled[i] == character)
            return;
    for (int i = 0; i < t.count; ++i)
        if (t.enemies[i].actor == character)
            return;
    t.enemies[t.count++] = { character, point(at), radius };
}

// Damage is reported before the game subtracts health. Wait for this
// model's next draw so a lethal hit goes straight to the death rig and
// a survivor starts on the correct floor with current room geometry.
static void queue_grenade(void* actor, int part, Vec3Arg vector, float strength, bool blast, const void* waitFor,
    bool hasCenter = true, bool weaponBlast = false) {
    float at[3], radius;
    GameSkeleton skel;
    bool player = actor == game_player();
    if (!actor || !(strength > 0) || !game_knock_target(actor, at, &radius) ||
        (!blast && ragdoll_downed(actor)) || !game_skeleton(actor, &skel))
        return;
    // A disabled blast must not replace a pending direct grenade hit.
    // Cache this classification so menu changes never touch a stale actor.
    bool boss = blast && !player && game_boss(actor);
    if (boss && !config_boss_blast())
        return;
    int i = 0;
    while (i < t.grenadeCount && t.grenades[i].actor != actor)
        ++i;
    if (i == (int)std::size(t.grenades))
        return;
    // Both radii share one fall. A detonation supersedes a pending
    // direct hit on this same character.
    if (i < t.grenadeCount && (!blast || t.grenades[i].blast))
        return;
    if (i == t.grenadeCount)
        ++t.grenadeCount;
    t.grenades[i] = { actor, skel.top, point(at), vector, part, strength, waitFor ? 0.30f : 0.15f,
        blast, player, hasCenter, weaponBlast, boss, waitFor };
    game_log("knock grenade %s %p%s part %d scale %.2f", blast ? "blast" : "contact",
        actor, player ? " (player)" : "", part, strength);
}

extern "C" void knock_blast(void* actor, const float center[3], float strength, const void* waitFor, int weaponBlast) {
    bool player = actor == game_player();
    if (weaponBlast ? config_grenade_blast(player) : config_object_blast(player))
        queue_grenade(actor, -1, center ? point(center) : Vec3::sZero(), strength, true, waitFor,
                      center != nullptr, weaponBlast != 0);
}

// The outer wave can be several rendered frames after the inner one.
// Only release contacts belonging to this projectile. The pointer is
// an identity token and is never dereferenced.
extern "C" void knock_blast_finish(const void* grenade) {
    for (int i = 0; i < t.grenadeCount; ++i) {
        if (t.grenades[i].waitFor == grenade) {
            t.grenades[i].waitFor = nullptr;
            t.grenades[i].remaining = 0.15f;
        }
    }
}

extern "C" void knock_grenade(void* actor, int part, const float direction[3], float strength) {
    if (!config_grenade_impact() || actor == game_player())
        return;
    Vec3 dir(direction[0], 0, direction[2]);
    float pelvis[3];
    if (dir.LengthSq() < 0.01f && t.sampled && game_bone_point(actor, "Pelvis", pelvis)) {
        dir = point(pelvis) - t.last;
        dir.SetY(0);
    }
    // At the usual All=2.5 a shin hit should feel like a roll. The
    // shoulder has more leverage, so use a smaller equivalent speed.
    float speed = part >= kUpLegR ? 5.0f : 3.2f;
    queue_grenade(actor, part, dir.NormalizedOr(Vec3::sAxisZ()), speed * strength / 2.5f, false, nullptr);
}

extern "C" void knock_frame(void* player, const float at[3], float seconds) {
    t.contactsCount = 0; // never keep a candidate past the next simulation frame
    t.thrownCount = 0;
    int count = t.count;
    t.count = 0;
    bool thrown = ragdoll_player_thrown();
    if (!player || !at || (!thrown && game_is_dead(player)) ||
        !(seconds >= 0 && seconds <= 0.1f) || (t.player && t.player != player)) {
        knock_reset();
        return;
    }
    t.player = player;
    if (seconds == 0)
        return;
    Vec3 now = point(at), prev = t.sampled ? t.last : now;
    t.sampled = true;
    t.last = now;
    for (int i = t.grenadeCount - 1; i >= 0; --i) {
        if ((t.grenades[i].remaining -= seconds) <= 0) {
            game_log("knock grenade expired %p", t.grenades[i].actor);
            t.grenades[i] = t.grenades[--t.grenadeCount];
        }
    }
    if (thrown) {
        // The controller can stay on the launch platform while the body
        // flies. Jolt supplies the contacts in the following physics pass.
        for (int i = 0; i < count; ++i)
            t.thrownTargets[t.thrownCount++] = t.enemies[i].actor;
        return;
    }
    if (t.move == None || ragdoll_downed(player))
        return;
    t.elapsed += seconds;
    t.remaining -= seconds;
    Vec3 way = now - prev;
    if (t.remaining <= 0 || way.Length() > 0.25f + 15.0f * seconds) {
        finish();
        return;
    }
    // Keep a short history of the incoming speed. The engine can stop
    // both capsules just short of touching on the contact frame.
    // Normalise the filter over the samples we actually have. Starting
    // with an imaginary stationary frame delays oblique hits at high FPS.
    float weight = std::expm1(-seconds / 0.03f) / std::expm1(-t.elapsed / 0.03f);
    t.velocity += (way / seconds - t.velocity) * weight;
    Vec3 flat(t.velocity.GetX(), 0, t.velocity.GetZ());
    float speed = flat.Length();
    way.SetY(0);
    for (int i = 0; i < count; ++i) {
        const Candidate& enemy = t.enemies[i];
        Vec3 gap = enemy.at - prev;
        gap.SetY(0);
        float f = std::clamp(gap.Dot(way) / std::max(way.LengthSq(), 1.0e-8f), 0.0f, 1.0f);
        float distance = (gap - way * f).Length();
        ++t.seen;
        t.nearest = std::min(t.nearest, distance);
        float height = now.GetY() - enemy.at.GetY();
        bool landing = t.move == Jump && t.velocity.GetY() < -1.0f && height > 0.28f;
        if (height < -0.70f || height > (t.move == Jump ? 1.86f : t.move == Dive ? 1.12f : 0.60f) ||
            distance > enemy.radius + (t.move == Dive ? 0.67f : 0.56f))
            continue;
        Vec3 dir = gap.NormalizedOr(flat.NormalizedOr(Vec3::sAxisZ()));
        float approach = flat.Dot(dir);
        if (!landing && (approach < 1.15f || approach < 0.42f * speed))
            continue;
        GameSkeleton skel;
        if (!game_skeleton(enemy.actor, &skel))
            continue;
        t.contacts[t.contactsCount++] = { enemy.actor, skel.top, prev, enemy.at, dir,
            landing ? std::max(approach, -t.velocity.GetY()) : approach, distance };
    }
}

extern "C" int knock_door_velocity(void* player, void* opener, float velocity[3]) {
    if (t.player != player || (t.move != Dive && t.move != Roll))
        return 0;
    for (int i = 0; i < t.contactsCount; ++i) {
        if (t.contacts[i].actor == opener) {
            velocity[0] = t.velocity.GetX();
            velocity[1] = 0;
            velocity[2] = t.velocity.GetZ();
            return 1;
        }
    }
    return 0;
}

// Once the panel has transferred the impulse, the draw hook must not
// also score a direct hit on the same actor during this dive.
extern "C" void knock_door_hit(void* opener) {
    for (int i = 0; i < t.contactsCount; ++i) {
        if (t.contacts[i].actor == opener) {
            t.contacts[i] = t.contacts[--t.contactsCount];
            if (t.handledCount < kCandidates)
                t.handled[t.handledCount++] = opener;
            return;
        }
    }
}

extern "C" void knock_draw(void* top, const float placement[12]) {
    for (int i = 0; i < t.grenadeCount; ++i) {
        if (t.grenades[i].top != top)
            continue;
        if (t.grenades[i].waitFor && t.grenades[i].remaining > 0.15f) {
            if (t.thrownCount)
                return; // the pending blast already owns this fall
            continue;
        }
        GrenadeHit hit = t.grenades[i];
        t.grenades[i] = t.grenades[--t.grenadeCount];
        GameSkeleton skel;
        if (hit.player != (hit.actor == game_player()) || game_is_dead(hit.actor) ||
            !game_skeleton(hit.actor, &skel) || skel.top != top ||
            (point(placement + 9) + Vec3(0, 0.975f, 0) - hit.at).LengthSq() > 0.8f * 0.8f)
            return;
        float dir[] = { hit.vector.GetX(), hit.vector.GetY(), hit.vector.GetZ() };
        if (hit.blast) {
            if (ragdoll_blast_knock(hit.actor, hit.hasCenter ? dir : nullptr, hit.strength) && hit.player) {
                dive_reset();
                finish();
            }
        } else if (ragdoll_knock(hit.actor, dir, hit.strength, hit.part >= kUpLegR))
            game_log("knock hit grenade actor %p part %d way %.2f %.2f", hit.actor, hit.part, dir[0], dir[2]);
        return;
    }
    if (t.thrownCount) {
        float dir[3], speed;
        int low;
        if (!ragdoll_player_contact(top, dir, &speed, &low))
            return;
        Vec3 at = point(placement + 9) + Vec3(0, 0.975f, 0);
        for (int i = 0; i < t.thrownCount; ++i) {
            void* actor = t.thrownTargets[i];
            GameSkeleton skel;
            float current[3], radius;
            if (!game_knock_target(actor, current, &radius) || (point(current) - at).LengthSq() > 0.55f * 0.55f ||
                !game_skeleton(actor, &skel) || skel.top != top)
                continue;
            if (ragdoll_knock(actor, dir, speed, low))
                game_log("knock hit thrown player -> %p closing %.2f m/s low %d", actor, speed, low);
            return;
        }
        return;
    }
    int index = 0;
    while (index < t.contactsCount && t.contacts[index].top != top)
        ++index;
    if (index == t.contactsCount || t.handledCount >= kCandidates)
        return;
    Contact c = t.contacts[index];
    t.contacts[index] = t.contacts[--t.contactsCount];
    if (game_is_dead(c.actor) || game_is_dead(t.player) ||
        (point(placement + 9) + Vec3(0, 0.975f, 0) - c.to).LengthSq() > 0.55f * 0.55f)
        return;
    if (blocked(c, t.move == Roll)) {
        // A later frame can put the controller past a thin partition.
        // The same swing must not hit through it on the next sample.
        t.handled[t.handledCount++] = c.actor;
        game_log("knock blocked %s actor %p by level geometry", names[t.move], c.actor);
        return;
    }
    float dir[] = { c.dir.GetX(), 0, c.dir.GetZ() };
    if (ragdoll_knock(c.actor, dir, c.speed, t.move == Roll)) {
        t.handled[t.handledCount++] = c.actor;
        ++t.hits;
        game_log("knock hit %s actor %p closing %.2f m/s gap %.3f hit %d", names[t.move], c.actor, c.speed,
            c.distance, t.hits);
    }
}
