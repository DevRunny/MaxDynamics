/* The game still owns the player, his animation, aim and gun. During a
   shoot dodge only, anticipate contact with the level and briefly oppose
   the part of his movement that drives him into the obstacle. */
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/ClosestPoint.h>
#include <Jolt/Math/Mat44.h>
#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include "game.h"
#include "rooms.h"
}
#include "config.h"
#include "active.h"
#include "dive.h"
#include "jump.h"
#include "stats.h"

using namespace JPH;

namespace {

constexpr float kRadius = 0.48f;       // Max's standing capsule, 1.95 m tall
constexpr float kContact = kRadius + 0.02f; // allow for the engine stopping short
constexpr float kAhead = 0.26f;        // seconds of game time
constexpr float kRestitution = 0.34f;
constexpr float kDrag = 4.6f;          // loss of separating velocity per second
constexpr float kDrivenDrag = 3.7f;    // Jolt damping in the controller's moving frame
constexpr float kDrivenRestitution = 0.52f;
constexpr float kDrivenMaxSpeed = 3.6f; // keep the free rebound below one metre
constexpr float kChestLimit = 28.0f;
constexpr float kFollow = 6.0f;        // rate at which the camera target catches up
constexpr float kSkin = 0.025f;        // allowance for cloth and one frame of animation
constexpr int kTriangles = 8192;

struct Probe {
    Vec3 offset;
    Vec3 origin;              // adjacent joint, never an arbitrary line to the root
    float radius;
    int part;
    int slot;
};

// Stable identifiers even when a helper bone is missing in a particular pose.
constexpr int kSlots = 5 * RAGDOLL_PARTS;
struct Sample {
    Vec3 at = Vec3::sZero();
    bool valid = false;
};

struct Dive {
    void* player = nullptr;
    void* top = nullptr;
    bool useRig = false;
    bool sampled = false, scanned = false, slow = false, struck = false, ending = false;
    float time = 0, unseen = 0, scanAge = 0, brace = 0;
    float sinceHit = 0, incoming = 0, speed = 0, releaseTime = 0;
    float launchSpeed = 0, drag = kDrag;
    Quat chest = Quat::sIdentity();
    Vec3 shoulderShift = Vec3::sZero();
    Vec3 last = Vec3::sZero(), velocity = Vec3::sZero(), scanAt = Vec3::sZero();
    Vec3 takeoff = Vec3::sZero();
    Vec3 normal = Vec3::sZero();
    Vec3 angle = Vec3::sZero(), spin = Vec3::sZero();
    Vec3 recoil = Vec3::sZero(), gunShift = Vec3::sZero(), leftShift = Vec3::sZero();
    int walls = 0, probes = 0;
    Probe body[3 + 4 * RAGDOLL_PARTS + 5]; // capsule, joints/segments, crown, fingers and toes
    Sample previous[kSlots];
    Vec3 lo = Vec3::sZero(), hi = Vec3::sZero();
    float reportAt = 0;
    float worstDepth = 0;
    float folded = 0;
    int deepest = -1;
    int draws = 0, poses = 0, moves = 0;
    bool checkedPose = false, checkedKick = false;
    bool poseReady = false, blocked = false, loggedRig = false;
    Vec3 poseOrigin = Vec3::sZero();
} d;
active::Pose animation;

// Separate from the corpse meshes. A dive must work on an empty level too.
float triangles[kTriangles * 9];
struct Wall {
    Vec3 a, b, c, normal, lo, hi;
    bool atTakeoff;
} walls[kTriangles];

Vec3 point(const float* p) {
    return Vec3(p[0], p[1], p[2]);
}

Vec3 flat(Vec3Arg v) {
    return Vec3(v.GetX(), 0, v.GetZ());
}

void scan(const GameSkeleton& skel, Vec3Arg at) {
    float body[15], center[] = { at.GetX(), at.GetY(), at.GetZ() };
    int points = 0;
    for (int part : { kPelvis, kTorso, kHead, kHandR, kHandL }) {
        float m[12];
        if (skel.part[part] >= 0 && game_engine_world(skel.node[skel.part[part]], m)) {
            // This scan runs before the pose overlay, but the game has
            // already placed the separate weapon at its shifted mount.
            // Test worn equipment against the rendered hand, or the gun
            // can become an obstacle to its own holder during recoil.
            Vec3 atBone = point(m + 9);
            if (part == kHandR || part == kHandL)
                atBone += d.recoil + d.shoulderShift;
            body[3 * points] = atBone.GetX();
            body[3 * points + 1] = atBone.GetY();
            body[3 * points + 2] = atBone.GetZ();
            ++points;
        }
    }
    stats_enter(STAT_LEVEL);
    int count = game_level_triangles(d.player, body, points, center, 4.0f, triangles, kTriangles);
    d.scanned = true;
    d.walls = 0;
    d.scanAt = at;
    d.scanAge = 0;
    // Keep both windings. Never rebound from the floor, ramps or ceiling.
    for (int i = 0; i < count; ++i) {
        float* t = triangles + i * 9;
        Vec3 n = (point(t + 3) - point(t)).Cross(point(t + 6) - point(t));
        if (n.LengthSq() < 1.0e-9f || std::abs(n.GetY()) > 0.55f * n.Length()
            || std::max({ t[1], t[4], t[7] }) < at.GetY() - 2.0f)
            continue;
        Vec3 a = point(t), b = point(t + 3), c = point(t + 6);
        Vec3 hi = Vec3::sMax(a, Vec3::sMax(b, c));
        // The slow-motion flag often arrives a quarter second after
        // launch, with the feet already below the top step. Retain the
        // original support height across rescans and both mesh windings.
        bool atTakeoff = false;
        if (hi.GetY() <= d.takeoff.GetY() + 0.065f) {
            uint32 feature;
            Vec3 edge = ClosestPoint::GetClosestPointOnTriangle(a - d.takeoff, b - d.takeoff, c - d.takeoff, feature);
            atTakeoff = edge.LengthSq() <= 2.0f * 2.0f;
        }
        walls[d.walls++] = { a, b, c, n.Normalized(), Vec3::sMin(a, Vec3::sMin(b, c)), hi, atTakeoff };
    }
    stats_leave();
    game_log("dive scan t %.3f triangles %d walls %d body points %d at %.2f %.2f %.2f",
        d.time, count, d.walls, points, center[0], center[1], center[2]);
}

// Record the actual bent pose, including any turn from the impact. Offsets
// follow the body, not the camera target. The original controller capsule
// is still a lower bound when the game stops Max short of a wall.
void sample_body(const GameSkeleton& s) {
    d.probes = 0;
    d.lo = d.hi = Vec3::sZero();
    auto add = [](Vec3Arg offset, Vec3Arg origin, float radius, int part, int sub = 0) {
        d.body[d.probes++] = { offset, origin, radius, part, 5 * part + sub };
        d.lo = Vec3::sMin(d.lo, offset - Vec3::sReplicate(radius));
        d.hi = Vec3::sMax(d.hi, offset + Vec3::sReplicate(radius));
    };
    for (float height : { 0.0f, -0.49f, 0.49f })
        add(Vec3(0, height, 0), Vec3::sZero(), kContact, -1);
    constexpr float radius[] = { 0.17f, 0.17f, 0.13f,
        0.09f, 0.065f, 0.085f, 0.09f, 0.065f, 0.085f,
        0.105f, 0.085f, 0.08f, 0.105f, 0.085f, 0.08f };
    Vec3 joint[RAGDOLL_PARTS];
    bool valid[RAGDOLL_PARTS]{};
    Vec3 center = d.last + d.recoil;
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        float m[12];
        if (s.part[i] < 0 || !game_engine_world(s.node[s.part[i]], m))
            continue;
        joint[i] = point(m + 9) - center;
        if (!(joint[i].LengthSq() < 4.0f))
            continue;
        valid[i] = true;
        int parent = kBoneParent[i];
        add(joint[i], parent >= 0 && valid[parent] ? joint[parent] : joint[i], radius[i] + kSkin, i);
        if (parent < 0 || !valid[parent])
            continue;
        Vec3 axis = joint[i] - joint[parent];
        // Overlapping samples along the limb also catch thin door frames.
        float r = std::min(radius[parent], radius[i]) + kSkin;
        int steps = std::clamp(int(std::ceil(axis.Length() / (1.5f * r))), 1, 4);
        for (int j = 1; j < steps; ++j)
            add(joint[parent] + axis * (float(j) / steps), joint[parent], r, i, j);
        if (i == kHead || i == kHandR || i == kHandL)
            add(joint[i] + axis.NormalizedOr(Vec3::sZero()) * (i == kHead ? 0.105f : 0.08f),
                joint[i], radius[i] + kSkin, i, 4);
        if (i == kFootR || i == kFootL) {
            int toe = s.toe[i == kFootR ? 0 : 1];
            if (toe >= 0 && game_engine_world(s.node[toe], m) && (point(m + 9) - center).LengthSq() < 4.0f)
                add(point(m + 9) - center, joint[i], 0.08f + kSkin, i, 4);
        }
    }
}

struct Hit {
    float time;
    Vec3 normal = Vec3::sZero();
    float depth = 0;
    int part = -1;
    Vec3 arm = Vec3::sZero();
    int probe = -1;
    int wall = -1;
    bool crossed = false;
};

// The two sides of a door frame can have limbs on opposite sides without
// touching anything. A crossing needs a real intersection of the finite
// triangle with the path of a probe or with a segment of the skeleton.
bool crossed_face(const Wall& wall, Vec3Arg start, Vec3Arg end, float a, float b) {
    if (a * b >= 0.0f)
        return false;
    Vec3 at = start + (end - start) * (a / (a - b));
    uint32 feature;
    Vec3 edge = ClosestPoint::GetClosestPointOnTriangle(wall.a - at, wall.b - at, wall.c - at, feature);
    return edge.LengthSq() < 1.0e-8f;
}

enum class Query { Motion, Pose, Clearance };

// A zero-length query resolves existing overlaps. Otherwise seek the first
// face or edge reached by any of the moving spheres.
Hit sweep(Vec3Arg at, Vec3Arg velocity, float limit, Query query = Query::Motion, bool* crossing = nullptr) {
    Hit hit{ limit };
    if (crossing)
        std::fill_n(crossing, kSlots, false);
    Vec3 end = at + velocity * limit;
    // A firing animation can extend the hands between the controller
    // step and the draw. Keep the actual pose measurement unchanged.
    float reserve = query == Query::Motion && d.struck && active::running() ? 0.009f : 0.0f;
    Vec3 lo = Vec3::sMin(at, end) + d.lo - Vec3::sReplicate(reserve);
    Vec3 hi = Vec3::sMax(at, end) + d.hi + Vec3::sReplicate(reserve);
    for (int i = 0; i < d.walls; ++i) {
        const Wall& wall = walls[i];
        if (Vec3::sLess(wall.hi, lo).TestAnyTrue() || Vec3::sGreater(wall.lo, hi).TestAnyTrue())
            continue;
        float side = (at - wall.a).Dot(wall.normal);
        float speedIn = -wall.normal.Dot(velocity);
        // A trailing boot can cross the vertical face of the launch
        // support. It must not reverse the whole dive. A lower obstacle
        // ahead still counts once the body has descended to its height.
        if (wall.atTakeoff && (at.GetY() >= wall.hi.GetY() + 0.58f ||
            side * flat(wall.normal).Dot(flat(at - d.takeoff)) > 0.0f))
            continue;
        // A forearm can straddle the edge of a prop. When checking space
        // to retract it, the far hand must not treat that very face as a
        // wall behind Max and block the entire correction.
        if (query == Query::Clearance && speedIn * side <= 0.00001f)
            continue;
        float scale = flat(wall.normal).Length();
        // Pose corrections use a stationary sweep, even during a dive.
        float motionIn = limit > 0 ? speedIn : -wall.normal.Dot(d.velocity);
        for (int j = 0; j < d.probes; ++j) {
            const Probe& p = d.body[j];
            float radius = p.radius + (p.part == kHandR || p.part == kHandL ? reserve : 0.0f);
            // The standing controller can stop before the diving body
            // reaches a wall. It limits space behind a rebound, but only
            // the animated skeleton can initiate one or push Max clear.
            if (p.part < 0 && query != Query::Clearance)
                continue;
            Vec3 start = at + p.offset;
            float signedDistance = side + p.offset.Dot(wall.normal);
            float sign = signedDistance < 0 || (signedDistance == 0 && side < 0) ? -1.0f : 1.0f;
            bool crossed = false;
            if (p.part >= 0 && d.previous[p.slot].valid) {
                Vec3 from = d.previous[p.slot].at;
                float earlier = (from - wall.a).Dot(wall.normal);
                crossed = crossed_face(wall, from, start, earlier, signedDistance);
            }
            // On the first draw, or when new geometry comes into range,
            // an ankle may already be through the wall. Test the actual
            // shin, not the segment from the centre of the character.
            if (!crossed && p.part >= 0 && side * signedDistance < 0)
                crossed = crossed_face(wall, at + p.origin, start, side + p.origin.Dot(wall.normal), signedDistance);
            if (crossed)
                sign = -sign;
            // A trailing hand can leave a crate through its side after
            // Max has passed the corner. The back of that face must not
            // pull him back, even when predicting a hit later in the step.
            auto farSide = [&](float time) { return (side - speedIn * time) * sign < 0; };
            auto leavingFace = [&](float time) {
                return p.part >= 0 && query != Query::Clearance && motionIn * sign > 0 && farSide(time);
            };
            if (crossed && leavingFace(0))
                continue;
            if (crossed && crossing)
                crossing[p.slot] = true;
            float rate = speedIn * sign;
            float separation = signedDistance * sign;
            float gap = separation - radius;
            bool edgeOnly = limit > 0 && rate < 0.0001f;
            if (edgeOnly && (p.part < 0 || crossed || gap > 0.0001f))
                continue;
            if (gap > std::max(0.0f, rate * hit.time) + 0.0001f)
                continue;
            Vec3 n = wall.normal * sign;
            Vec3 outward = flat(n) / scale;
            // A hand reaching around a corner must retreat from the edge
            // along the face. Pushing it along the far-side face normal
            // drives the elbow deeper into the same obstruction.
            auto away = [&](Vec3Arg near, float time) {
                Vec3 direction = -flat(near);
                if (farSide(time))
                    direction -= outward * direction.Dot(outward);
                return direction.LengthSq() < 1.0e-8f ? Vec3::sZero() : direction.Normalized();
            };
            uint32 feature;
            if (gap <= 0.0001f) {
                Vec3 near = ClosestPoint::GetClosestPointOnTriangle(wall.a - start,
                    wall.b - start, wall.c - start, feature);
                float length = near.Length();
                if (crossed || length <= radius + 0.0001f) {
                    float depth = -gap / scale;
                    // At the edge of a prop, separate along the closest
                    // feature rather than the infinite plane of the face.
                    if (!crossed && length > separation + 0.0001f) {
                        outward = away(near, 0);
                        float align = -outward.Dot(near);
                        if (align < 0.0001f)
                            continue;
                        // Solve |near - outward * depth| = radius. A linear
                        // projection blows up for almost tangential edges.
                        float remaining = std::max(0.0f, radius * radius - length * length);
                        depth = std::sqrt(align * align + remaining) - align;
                    } else if (leavingFace(0))
                        continue;
                    if (limit > 0 && outward.Dot(velocity) >= -0.0001f)
                        continue;
                    if (depth >= -0.0001f && (hit.time > 0 || depth > hit.depth))
                        hit = { 0, outward, std::max(depth, 0.0f), p.part, p.offset, j, i, crossed };
                }
            }
            if (hit.time <= 0)
                continue;
            float time = edgeOnly ? 0 : std::max(0.0f, gap / rate);
            for (int step = 0; step < 5 && time < hit.time; ++step) {
                Vec3 probe = start + velocity * time;
                Vec3 near = ClosestPoint::GetClosestPointOnTriangle(wall.a - probe,
                    wall.b - probe, wall.c - probe, feature);
                float length = near.Length();
                if (length <= radius + 0.0001f) {
                    bool edge = length > std::abs(n.Dot(near)) + 0.0001f;
                    if (!edge && leavingFace(time))
                        break;
                    Vec3 normal = edge ? away(near, time) : outward;
                    if (normal.Dot(velocity) < -0.0001f)
                        hit = { time, normal, 0, p.part, p.offset, j, i };
                    break;
                }
                float speed = near.Dot(velocity) / length;
                if (speed < 0.0001f)
                    break;
                time += (length - radius) / speed;
            }
        }
    }
    return hit;
}

float smooth(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

// Only the velocity into the contact is reversed. The original controller
// keeps its vertical and sliding motion. A hit away from the centre also
// turns the hips; their damped return is integrated in game time.
void strike(const Hit& hit, float speed) {
    d.struck = true;
    d.normal = hit.normal;
    d.incoming = std::min(speed, 12.0f);
    d.speed = kRestitution * d.incoming;
    // The impact lever and the rig must refer to the same (last drawn)
    // pose, even when the controller has advanced by a full frame.
    if (d.useRig) {
        Vec3 contact = d.poseOrigin + hit.arm - hit.normal * d.body[hit.probe].radius;
        float launch = std::min(kDrivenRestitution * d.incoming, kDrivenMaxSpeed);
        if (d.poseReady && active::start(animation, hit.part, contact, d.normal, launch, kDrivenDrag)) {
            d.speed = launch;
            d.drag = kDrivenDrag;
        } else
            game_log("active ragdoll unavailable, using standard rebound (pose %d)", d.poseReady);
    }
    if (!active::running()) {
        d.spin = hit.arm.Cross(d.normal) * (0.6f * (d.incoming + d.speed));
        d.spin = d.spin.NormalizedOr(Vec3::sZero()) * std::min(d.spin.Length(), 4.0f);
    }
    d.launchSpeed = d.speed;
    game_log("shoot dodge hit %s speed %.3f m/s outgoing %.3f m/s normal %.3f %.3f depth %.4f",
        hit.part < 0 ? "capsule" : kBoneName[hit.part], speed, d.speed,
        d.normal.GetX(), d.normal.GetZ(), hit.depth);
}

void settle_hips(float dt) {
    // Exact critically damped angular spring, stable even on long frames.
    constexpr float w = 10.0f;
    Vec3 rate = d.spin + w * d.angle;
    float decay = std::exp(-w * dt);
    d.angle = (d.angle + rate * dt) * decay;
    d.spin = (d.spin - rate * (w * dt)) * decay;
}

// Limbs can extend even during a parallel slide or after an impact.
// Correct penetration without injecting another impulse. Check clearance
// behind the entire body before pushing, including in corners.
Vec3 clear_body(Vec3 body) {
    Vec3 correction = Vec3::sZero();
    for (int i = 0; i < 3; ++i) {
        Hit overlap = sweep(body, Vec3::sZero(), 0, d.struck ? Query::Motion : Query::Pose);
        if (overlap.depth < 0.0001f)
            break;
        float requested = std::min(overlap.depth, 0.12f);
        float space = sweep(body, overlap.normal, requested, Query::Clearance).time;
        if (space <= 0.0001f)
            break;
        Vec3 push = overlap.normal * space;
        correction += push;
        body += push;
        if (space < requested || requested < overlap.depth)
            break;
    }
    return correction;
}

float reaction_weight() {
    return (1 - smooth((d.sinceHit - 0.24f) / 0.36f)) * (1 - smooth(d.releaseTime / 0.08f));
}

// Before the weapon's mount is queried, rotate the line from waist to
// shoulders using Jolt's absolute torso rotation. The arms keep their aim
// while the whole shoulder girdle now moves with the impact.
void follow_chest(QuatArg turn) {
    d.chest = turn;
    Vec3 axis;
    float angle;
    turn.GetAxisAngle(axis, angle);
    d.shoulderShift = Vec3::sZero();
    if (!(angle > 0.00001f))
        return;
    Vec3 arm = (animation.world[kUpArmR].GetTranslation() + animation.world[kUpArmL].GetTranslation()) * 0.5f
        - animation.world[kTorso].GetTranslation();
    Quat swing = Quat::sRotation(axis, std::min(angle, DegreesToRadians(kChestLimit)) * reaction_weight());
    Vec3 shift = swing * arm - arm;
    // Let the wall support a shoulder. Keep an extended grip on this side
    // of the contact and limit the vertical offset while aiming.
    shift -= d.normal * std::min(0.0f, shift.Dot(d.normal));
    shift.SetY(std::clamp(shift.GetY(), -0.10f, 0.16f));
    d.shoulderShift = shift;
}

// The animated controller continues to drive into the wall after impact.
// Integrate the separating velocity instead of accepting that component.
// The visible body follows the impulse immediately; its camera target
// follows with a short lag. Together they travel exactly the solved distance.
Vec3 rebound(Vec3Arg at, Vec3Arg delta, float dt) {
    d.sinceHit += dt;
    active::Motion motion = active::step(dt);
    bool driven = active::running();
    if (driven)
        follow_chest(motion.chest);
    else {
        d.shoulderShift = Vec3::sZero();
        settle_hips(dt);
    }
    Vec3 correction = d.normal * std::max(-delta.Dot(d.normal), 0.0f);
    correction += clear_body(at + correction + d.recoil);
    Vec3 body = at + correction + d.recoil;
    float decay = std::exp(-d.drag * dt);
    float travel = driven ? motion.travel : d.speed * (1 - decay) / d.drag;
    if (d.blocked)
        travel = 0;
    float room = travel > 0 ? sweep(body, d.normal, travel, Query::Clearance).time : 0;
    float lag = d.recoil.Dot(d.normal) * std::exp(-kFollow * dt);
    if (room < travel || d.blocked) {
        d.blocked = true;
        d.speed = 0; // the impulse was absorbed by another surface
        lag += room;
    } else if (driven) {
        // Jolt has already damped the momentum. Only smooth the camera.
        lag += travel * std::exp(-0.5f * kFollow * dt);
        d.speed = motion.speed;
    } else {
        lag += d.speed * (decay - std::exp(-kFollow * dt)) / (kFollow - d.drag);
        d.speed *= decay;
    }
    Vec3 next = d.normal * std::max(0.0f, lag);
    correction += d.normal * room + d.recoil - next;
    d.recoil = next;
    return correction;
}

// Only the bones touched by the overlay are saved. Restore them immediately
// when the renderer takes the model out of the scene.
struct Overlay {
    void* top = nullptr;
    int count = 0;
    struct Bone {
        void* node;
        float original[12], posed[12];
    } bones[RAGDOLL_PARTS + 1]; // physical joints and optional neck
    struct Probe {
        int part;
        void* node;
        float animated[3], wanted[3];
    } probes[5];
    int probesUsed = 0;
} overlay;

Mat44 matrix(const float m[12]) {
    return Mat44(Vec4(point(m), 0), Vec4(point(m + 3), 0), Vec4(point(m + 6), 0), Vec4(point(m + 9), 1));
}

Mat44 local_matrix(void* node) {
    float m[12];
    game_read_local(node, m);
    return matrix(m);
}

void apply(void* node, Mat44Arg posed) {
    // A contact can refine an already tucked thigh. Keep just one copy
    // of the game's original transform for removal.
    int i = 0;
    while (i < overlay.count && overlay.bones[i].node != node)
        ++i;
    if (i >= RAGDOLL_PARTS + 1)
        return;
    Overlay::Bone& bone = overlay.bones[i];
    if (i == overlay.count) {
        ++overlay.count;
        bone.node = node;
        game_read_local(node, bone.original);
    }
    for (i = 0; i < 4; ++i)
        for (int j = 0; j < 3; ++j)
            bone.posed[3 * i + j] = posed(j, i);
    game_write_local(node, bone.posed);
}

void bend(void* node, float degrees) {
    Mat44 local = local_matrix(node);
    Mat44 turn = Mat44::sRotationX(DegreesToRadians(degrees * d.brace));
    apply(node, local * turn);
}

// Pivot the chest on the line through the shoulders. Counter-rotate both
// arms about the same line, leaving the complete grip transforms intact.
void tuck_chest(const GameSkeleton& s, Mat44Arg counter) {
    int torso = s.part[kTorso], r = s.part[kUpArmR], l = s.part[kUpArmL];
    if (s.parent[r] != torso || s.parent[l] != torso)
        return;
    Mat44 right = local_matrix(s.node[r]), left = local_matrix(s.node[l]);
    Vec3 pivot = left.GetTranslation();
    Vec3 axis = right.GetTranslation() - pivot;
    if (axis.LengthSq() < 0.01f)
        return;
    if (axis.GetX() < 0)
        axis = -axis;
    Mat44 turn = Mat44::sRotation(axis.Normalized(), DegreesToRadians(-13.0f * d.brace));
    turn.SetTranslation(pivot - turn.Multiply3x3(pivot));
    apply(s.node[torso], counter * local_matrix(s.node[torso]) * turn);
    Mat44 undo = turn.InversedRotationTranslation();
    apply(s.node[r], undo * right);
    apply(s.node[l], undo * left);
}

// The animation itself can bring a foot across the other leg. Open the
// hip just enough to keep the knee, ankle and toe on their own side.
// Swing the whole chain so the knee angle and bone lengths are unchanged.
void open_hip(const GameSkeleton& s, int thigh, Vec3Arg outward, Mat44& raised, Mat44Arg shin) {
    Vec3 hip = raised.GetTranslation();
    Mat44 leg = raised * shin;
    Mat44 swing = Mat44::sIdentity();
    float remaining = DegreesToRadians(24.0f) * d.brace;
    auto clear = [&](float inset) {
        Vec3 joint = swing.Multiply3x3(leg.GetTranslation() - hip);
        float side = joint.Dot(outward);
        Vec3 axis = joint.Cross(outward);
        if (side >= -inset || axis.LengthSq() < 1.0e-6f || remaining <= 0)
            return;
        float length = joint.Length();
        float angle = std::asin(std::min(-side / length, 1.0f)) - std::asin(std::min(inset / length, 1.0f));
        angle = std::min(angle * d.brace, remaining);
        swing = Mat44::sRotation(axis.Normalized(), angle) * swing;
        remaining -= angle;
    };
    clear(0.01f);
    int foot = s.part[thigh + 2], toe = s.toe[thigh == kUpLegR ? 0 : 1];
    if (foot >= 0 && s.parent[foot] == s.part[thigh + 1]) {
        leg = leg * local_matrix(s.node[foot]);
        clear(0.025f);
        if (toe >= 0 && s.parent[toe] == foot) {
            leg = leg * local_matrix(s.node[toe]);
            clear(0.04f);
        }
    }
    raised = swing * raised;
    raised.SetTranslation(hip);
}

// The thighs twist in opposite directions during a forward dive. Hinge
// both legs about the line through the hips instead of their local X axes.
void tuck_legs(const GameSkeleton& s) {
    auto part = [&](int i) { return s.node[s.part[i]]; };
    Vec3 hips = local_matrix(part(kUpLegR)).GetTranslation() - local_matrix(part(kUpLegL)).GetTranslation();
    if (hips.LengthSq() < 0.01f)
        return;
    Vec3 right = hips.Normalized();
    Mat44 lift = Mat44::sRotation(right, DegreesToRadians(-36.0f * d.brace));
    for (int thigh : { kUpLegR, kUpLegL }) {
        if (s.parent[s.part[thigh]] != s.part[kPelvis] || s.parent[s.part[thigh + 1]] != s.part[thigh])
            continue;
        Mat44 upper = local_matrix(part(thigh)), lower = local_matrix(part(thigh + 1));
        Mat44 raised = lift * upper;
        raised.SetTranslation(upper.GetTranslation());

        float cosine = lower.GetAxisZ().NormalizedOr(Vec3::sAxisZ()).GetZ();
        float flex = RadiansToDegrees(std::acos(std::clamp(cosine, -1.0f, 1.0f)));
        float angle = DegreesToRadians(std::clamp(130.0f - flex, 0.0f, 54.0f) * d.brace);
        // Express the same axis in the thigh's frame, including its scale.
        Mat44 back;
        if (!back.SetInversed3x3(raised))
            continue;
        Mat44 shin = back * Mat44::sRotation(right, angle) * raised * lower;
        shin.SetTranslation(lower.GetTranslation());
        open_hip(s, thigh, thigh == kUpLegR ? right : -right, raised, shin);
        apply(part(thigh), raised);
        apply(part(thigh + 1), shin);
    }
}

// The game can swing a foot through a thin wall between two stationary
// controller samples. Fold the leg on this draw, before it is rendered.
// Resolve the contact about the hip line to keep the feet on their own
// sides. A side-on obstruction is left to the whole-body solver.
bool fold_leg(const GameSkeleton& s, const Hit& hit, float& budget) {
    int thigh = hit.part >= kUpLegL ? kUpLegL : kUpLegR;
    int pelvis = s.part[kPelvis];
    float parent[12], back[12];
    if (budget <= 0 || s.parent[s.part[thigh]] != pelvis ||
        !game_engine_world(s.node[pelvis], parent) || !rooms_invert(parent, back))
        return false;
    Vec3 hips = local_matrix(s.node[s.part[kUpLegR]]).GetTranslation()
        - local_matrix(s.node[s.part[kUpLegL]]).GetTranslation();
    if (hips.LengthSq() < 0.01f)
        return false;
    Vec3 axis = hips.Normalized();
    Mat44 upper = local_matrix(s.node[s.part[thigh]]);
    Vec3 contact = d.last + d.recoil + hit.arm;
    float world[] = { contact.GetX(), contact.GetY(), contact.GetZ() }, local[3];
    rooms_point(back, world, local);
    Vec3 arm = point(local) - upper.GetTranslation();
    Vec3 n(hit.normal.Dot(point(parent)), hit.normal.Dot(point(parent + 3)), hit.normal.Dot(point(parent + 6)));
    arm -= axis * axis.Dot(arm);
    n -= axis * axis.Dot(n);
    float reach = arm.Length() * n.Length();
    if (reach < 0.08f || n.LengthSq() < 0.16f)
        return false;
    float start = std::clamp(arm.Dot(n) / reach, -1.0f, 1.0f);
    float target = std::min(1.0f, start + (hit.depth + 0.001f) / reach);
    float turn = std::min(budget, std::acos(start) - std::acos(target));
    if (turn < 0.0001f)
        return false;
    if (arm.Cross(n).Dot(axis) < 0)
        axis = -axis;
    Mat44 pose = Mat44::sRotation(axis, turn) * upper;
    pose.SetTranslation(upper.GetTranslation());
    overlay.top = s.top;
    apply(s.node[s.part[thigh]], pose);
    game_invalidate(s.top);
    budget -= turn;
    return true;
}

void check_pose(const GameSkeleton& s) {
    Vec3 center = d.last + d.recoil;
    sample_body(s);
    bool crossing[kSlots];
    Hit hit = sweep(center, Vec3::sZero(), 0, Query::Pose, crossing);
    Hit before = hit;
    // At full extension a 32 degree turn only retracts an 86 cm leg by
    // 13 cm. Allow more flex for an actual crossing, e.g. a fast kick.
    float budget[2] = { DegreesToRadians(48.0f), DegreesToRadians(48.0f) };
    for (int pass = 0; pass < 4 && hit.part >= kUpLegR && hit.depth > 0.001f; ++pass) {
        float& remaining = budget[hit.part >= kUpLegL];
        if (!hit.crossed)
            remaining = std::min(remaining, DegreesToRadians(32.0f));
        if (!fold_leg(s, hit, remaining))
            break;
        sample_body(s);
        hit = sweep(center, Vec3::sZero(), 0, Query::Pose, crossing);
    }
    if (config_log() && before.part >= kUpLegR && before.depth > d.folded + 0.005f && hit.depth < before.depth) {
        d.folded = before.depth;
        game_log("dive leg t %.4f %s sample %d crossed %d padded depth %.4f remaining %.4f",
            d.time, kBoneName[before.part], d.body[before.probe].slot, before.crossed, before.depth, hit.depth);
    }

    if (config_log() && hit.depth - kSkin > d.worstDepth) {
        d.worstDepth = hit.depth - kSkin;
        d.deepest = hit.part;
        const Wall& wall = walls[hit.wall];
        Vec3 p = center + hit.arm;
        game_log("dive overlap t %.4f %s depth %.4f crossed %d at %.3f %.3f %.3f"
            " triangle %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f",
            d.time, kBoneName[hit.part], d.worstDepth, hit.crossed, p.GetX(), p.GetY(), p.GetZ(),
            wall.a.GetX(), wall.a.GetY(), wall.a.GetZ(), wall.b.GetX(), wall.b.GetY(), wall.b.GetZ(),
            wall.c.GetX(), wall.c.GetY(), wall.c.GetZ());
    }
    // Keep the last safe side only for samples that have actually crossed.
    // One blocked wrist must not freeze the history of the entire pose.
    for (int i = 0; i < kSlots; ++i)
        if (!crossing[i])
            d.previous[i].valid = false;
    for (int i = 0; i < d.probes; ++i) {
        const Probe& p = d.body[i];
        if (p.part >= 0 && !crossing[p.slot])
            d.previous[p.slot] = { center + p.offset, true };
    }
}

bool shift_in(Vec3Arg offset, const float frame[12], float local[3]) {
    float back[12];
    if (offset.LengthSq() <= 1.0e-8f || !rooms_invert(frame, back))
        return false;
    float shift[] = { offset.GetX(), offset.GetY(), offset.GetZ() };
    rooms_direction(back, shift, local);
    return true;
}

// Rotate around the waist and unwind at the torso so a shoulder hit can
// swing the legs without levering the gun away from the hands.
Mat44 kick(const GameSkeleton& s) {
    int pelvis = s.part[kPelvis], parent = s.parent[pelvis];
    Mat44 turn = Mat44::sIdentity();
    float world[12], local[3]{};
    if (!d.struck || parent < 0 || !game_engine_world(s.node[parent], world))
        return turn;
    shift_in(d.recoil, world, local);
    Mat44 pose = local_matrix(s.node[pelvis]);
    pose.SetTranslation(pose.GetTranslation() + point(local));
    int torso = s.part[kTorso];
    float back[12];
    if (d.angle.LengthSq() > 1.0e-8f && s.parent[torso] == pelvis &&
        s.parent[s.part[kUpArmR]] == torso && s.parent[s.part[kUpArmL]] == torso &&
        game_engine_world(s.node[pelvis], world) && rooms_invert(world, back)) {
        float axis[] = { d.angle.GetX(), d.angle.GetY(), d.angle.GetZ() };
        rooms_direction(back, axis, local);
        Vec3 pivot = local_matrix(s.node[torso]).GetTranslation();
        turn = Mat44::sRotation(point(local).NormalizedOr(Vec3::sAxisX()), d.angle.Length());
        turn.SetTranslation(pivot - turn.Multiply3x3(pivot));
    }
    apply(s.node[pelvis], pose * turn);
    return turn.InversedRotationTranslation();
}

// Read the game animation (including the pre-impact tuck) before imposing
// the simulated pose. Feeding the overlay back into the motors causes drift.
bool capture_pose(const GameSkeleton& s) {
    d.poseOrigin = d.last + d.recoil;
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        int node = s.part[i], parent = kBoneParent[i];
        if (node < 0 || s.parent[node] < 0)
            return false;
        if (parent >= 0 && s.parent[node] != s.part[parent] &&
            !(i == kHead && s.parent[node] == s.neck && s.parent[s.neck] == s.part[kTorso]))
            return false;
        float m[12];
        if (!game_engine_world(s.node[node], m))
            return false;
        Mat44 body = matrix(m);
        if (!((body.GetTranslation() - d.poseOrigin).LengthSq() < 4.0f) ||
            !(std::abs(body.GetDeterminant3x3()) > 1.0e-6f))
            return false;
        animation.world[i] = body;
    }
    return true;
}

Mat44 swing_about(QuatArg delta, float limit, float weight, Mat44Arg frame, Vec3Arg pivot) {
    Vec3 axis;
    float angle;
    delta.GetAxisAngle(axis, angle);
    if (!(angle > 0.00001f))
        return Mat44::sIdentity();
    axis = frame.Multiply3x3Transposed(axis).NormalizedOr(Vec3::sAxisX());
    Mat44 turn = Mat44::sRotation(axis, std::min(angle, DegreesToRadians(limit)) * weight);
    turn.SetTranslation(pivot - turn.Multiply3x3(pivot));
    return turn;
}

void drive_pose(const GameSkeleton& s) {
    if (!d.useRig || (d.struck && !active::running()))
        return;
    d.poseReady = capture_pose(s);
    if (!active::running())
        return;
    if (!d.poseReady) {
        game_log("active ragdoll lost animation, releasing motors");
        active::stop();
        return;
    }
    Quat delta[RAGDOLL_PARTS];
    Vec3 center = active::drive(animation, delta);
    float weight = reaction_weight();
    auto part = [&](int i) { return s.node[s.part[i]]; };
    auto local = [&](int i) { return local_matrix(part(i)); };
    Mat44 torso = local(kTorso);
    // Pivot around the physical pelvis. Using the animated waist joint
    // as a fulcrum adds a second sideways kick at large angles.
    Mat44 hipTurn = swing_about(delta[kPelvis], 34, weight, animation.world[kPelvis], center);
    apply(part(kPelvis), local(kPelvis) * hipTurn);
    Vec3 shoulders = (local(kUpArmR).GetTranslation() + local(kUpArmL).GetTranslation()) * 0.5f;
    Mat44 chest = swing_about(d.chest, kChestLimit, weight, animation.world[kTorso], shoulders);
    Vec3 reach = animation.world[kTorso].Inversed().Multiply3x3(d.shoulderShift);
    apply(part(kTorso), hipTurn.InversedRotationTranslation() * torso * Mat44::sTranslation(reach) * chest);

    // Let each elbow swivel around its shoulder-to-grip line. Cancel the
    // swivel at the wrist so both the position and aim of the weapon match
    // the game's animation, including dual wielding and firing recoil.
    for (int arm : { kUpArmR, kUpArmL }) {
        Mat44 upper = local(arm), lower = local(arm + 1), hand = local(arm + 2);
        Mat44 forearm = upper * lower;
        Vec3 pivot = upper.GetTranslation();
        Vec3 axis = ((forearm * hand).GetTranslation() - pivot).NormalizedOr(Vec3::sAxisX());
        float limit = DegreesToRadians(20.0f);
        float angle = std::clamp(delta[arm].GetRotationAngle(axis), -limit, limit) * weight;
        Mat44 swivel = Mat44::sRotation(axis, angle);
        swivel.SetTranslation(pivot - swivel.Multiply3x3(pivot));
        apply(part(arm), chest.InversedRotationTranslation() * swivel * upper);
        apply(part(arm + 2), (swivel * forearm).Inversed() * (forearm * hand));
    }
    auto joint = [&](int i, float limit) {
        Mat44 pose = local(i);
        return swing_about(delta[i], limit, weight, Mat44::sIdentity(), pose.GetTranslation()) * pose;
    };
    if (s.parent[s.part[kHead]] == s.neck) {
        Mat44 neck = local_matrix(s.node[s.neck]);
        Mat44 head = local(kHead);
        apply(part(kHead), swing_about(delta[kHead], 12, weight, neck, head.GetTranslation()) * head);
    } else
        apply(part(kHead), joint(kHead, 12));
    Vec3 right = (local(kUpLegR).GetTranslation() - local(kUpLegL).GetTranslation()).NormalizedOr(Vec3::sAxisX());
    for (int thigh : { kUpLegR, kUpLegL }) {
        Mat44 upper = joint(thigh, 20), lower = joint(thigh + 1, 18);
        apply(part(thigh + 2), joint(thigh + 2, 10));
        open_hip(s, thigh, thigh == kUpLegR ? right : -right, upper, lower);
        apply(part(thigh), upper);
        apply(part(thigh + 1), lower);
    }
    game_invalidate(s.top);
    if (config_log() && !d.loggedRig && d.sinceHit >= 0.08f) {
        d.loggedRig = true;
        game_log("active ragdoll pose t %.3f pelvis %.2f torso %.2f deg shoulder shift %.4f m",
            d.sinceHit, RadiansToDegrees(2 * ACos(hipTurn.GetQuaternion().GetW())),
            RadiansToDegrees(2 * ACos(chest.GetQuaternion().GetW())), d.shoulderShift.Length());
    }
}

void tuck(const GameSkeleton& s) {
    overlay.top = s.top;
    auto part = [&](int i) { return s.node[s.part[i]]; };
    bool peak = d.struck && d.sinceHit >= 0.08f;
    if (config_log() && ((!d.checkedPose && d.brace > 0.9f) || (!d.checkedKick && peak))) {
        game_log("dive grip: recoil %.4f gun %.4f hand-l %.4f target %.4f", d.recoil.Length(),
            d.gunShift.Length(), d.leftShift.Length(), (d.recoil + d.shoulderShift).Length());
        for (int i : { kLoLegR, kHead, kPelvis, kHandR, kHandL }) {
            auto& probe = overlay.probes[overlay.probesUsed];
            if (s.part[i] >= 0 && game_bone_point(d.player, kBoneName[i], probe.animated)) {
                probe.part = i;
                probe.node = part(i);
                ++overlay.probesUsed;
            }
        }
        d.checkedPose = true;
        d.checkedKick = peak;
    }
    Mat44 counter = kick(s);
    tuck_chest(s, counter);
    if (s.neck >= 0)
        bend(s.node[s.neck], -10);
    bend(part(kHead), -14);
    tuck_legs(s);
    game_invalidate(s.top);
    drive_pose(s);
    for (int i = 0; i < overlay.probesUsed; ++i) {
        auto& probe = overlay.probes[i];
        if (!game_bone_point(d.player, kBoneName[probe.part], probe.wanted))
            probe.node = nullptr;
    }
}

// If the draw list was discarded without a matching remove, only restore
// nodes that still belong to this player. A level load can free the model.
void finish_draw(void* player) {
    if (!overlay.top)
        return;
    GameSkeleton skel;
    if (player == d.player && player && game_skeleton(player, &skel) && skel.top == overlay.top) {
        for (int i = 0; i < overlay.count; ++i) {
            void* node = overlay.bones[i].node;
            if (std::find(skel.node, skel.node + skel.count, node) == skel.node + skel.count) {
                overlay = {};
                return;
            }
        }
        dive_remove(skel.top);
    } else {
        overlay = {};
    }
}

} // namespace

extern "C" int dive_attachment(void* player, const char* name, const float place[12], float bone[12]) {
    // Inside a posed draw the engine can already see the displaced hands.
    // Only correct separate attachment queries against the stock animation.
    if (!d.player || player != d.player || overlay.top || !d.struck)
        return 0;
    bool left = !_stricmp(name, "Hand-L");
    if (!left && _stricmp(name, "Gun") && _stricmp(name, "Hand-R"))
        return 0;
    float local[3];
    Vec3 offset = d.recoil + d.shoulderShift;
    if (!shift_in(offset, place, local))
        return 0;
    for (int i = 0; i < 3; ++i)
        bone[9 + i] += local[i];
    (left ? d.leftShift : d.gunShift) = offset;
    return 1;
}

extern "C" void dive_remove(void* top) {
    if (!overlay.top || overlay.top != top)
        return;
    // Sample before restoring any locals. Asking the engine to compute
    // matrices here would mask a missed or overwritten render update.
    for (int i = 0; i < overlay.probesUsed; ++i) {
        const auto& probe = overlay.probes[i];
        float cached[12];
        if (probe.node && game_cached_world(probe.node, cached)) {
            Vec3 drawn = point(cached + 9), wanted = point(probe.wanted), original = point(probe.animated);
            game_log("dive pose %s: requested %.3f m cached shift %.3f m error %.3f m", kBoneName[probe.part],
                (wanted - original).Length(), (drawn - original).Length(), (drawn - wanted).Length());
        } else
            game_log("dive pose %s: no cached matrix", kBoneName[probe.part]);
    }
    for (int i = 0; i < overlay.count; ++i) {
        Overlay::Bone& bone = overlay.bones[i];
        float current[12];
        game_read_local(bone.node, current);
        if (!memcmp(current, bone.posed, 48))
            game_write_local(bone.node, bone.original);
    }
    game_invalidate(top);
    overlay = {};
}

extern "C" void dive_reset(void) {
    if (d.player)
        game_log("dive end t %.3f draws %d poses %d hit %d moves %d max bone overlap %.4f m %s",
            d.time, d.draws, d.poses, d.struck, d.moves, d.worstDepth,
            d.deepest < 0 ? "-" : kBoneName[d.deepest]);
    finish_draw(game_player());
    active::stop();
    d = {};
}

extern "C" int dive_active(void) {
    return d.player != nullptr;
}

extern "C" void dive_animation(void* player, int lower, int upper) {
    if (!player)
        return;
    if (jump_kind(lower) != JumpShootDodge && jump_kind(upper) != JumpShootDodge) {
        if (lower >= 0 && player == d.player && !d.ending) {
            game_log("dive stop: lower animation changed to %d at %.3f", lower, d.time);
            d.ending = true;
        }
        return;
    }
    if (!config_shoot_dodge() || (player == d.player && !d.ending))
        return; // the other track or a change of direction, still one dive
    GameSkeleton skel;
    if (game_is_dead(player) || !game_skeleton(player, &skel)) {
        game_log("dive rejected %d/%d dead %d or missing skeleton", lower, upper, game_is_dead(player));
        return;
    }
    dive_reset();
    d.player = player;
    d.useRig = config_active_ragdoll();
    d.top = skel.top;
    game_log("dive start %d/%d player %p top %p", lower, upper, player, skel.top);
}

extern "C" int dive_frame(void* player, const float at[3], float dt, int slow, float shift[3]) {
    finish_draw(player);
    if (!d.player || player != d.player || !at || game_is_dead(player) || !(dt >= 0 && dt <= 0.1f)) {
        if (d.player)
            game_log("dive stop: player %p expected %p dt %.4f", player, d.player, dt);
        dive_reset();
        return 0;
    }
    if (dt == 0)
        return 0;
    Vec3 now = point(at);
    Vec3 delta = now - d.last;
    d.time += dt;
    d.unseen += dt;
    d.scanAge += dt;
    if (d.time > 2.5f || d.unseen > 0.15f || (d.sampled && delta.Length() > 0.25f + dt * 15.0f)) {
        game_log("dive stop: %s t %.4f unseen %.4f delta %.3f dt %.5f",
            d.time > 2.5f ? "timeout" : d.unseen > 0.15f ? "not drawn" : "position jump",
            d.time, d.unseen, delta.Length(), dt);
        dive_reset();
        return 0;
    }
    if (!d.sampled)
        d.takeoff = now - Vec3(0, 0.975f, 0);
    if (d.sampled) {
        Vec3 speed = flat(delta) / dt;
        d.velocity += (speed - d.velocity) * (1 - std::exp(-dt / 0.025f));
    }
    d.sampled = true;
    d.last = now;
    if (d.slow && !slow && !d.struck) {
        game_log("dive stop: slow motion ended at %.3f", d.time);
        d.ending = true;
    }
    d.slow = slow && !d.ending;
    float want = 0, until = -1, approach = 0;
    float step = dt;
    if (d.slow && !d.struck && d.velocity.LengthSq() > 1.0f) {
        // The game has already advanced the controller. Find when it hit
        // within this step, even if it moved right through a thin object.
        Hit crossed = sweep(now - delta, flat(delta) / dt, dt);
        bool contact = crossed.time < dt && -crossed.normal.Dot(d.velocity) > 0.85f;
        Hit hit = contact ? crossed : sweep(now, d.velocity, kAhead);
        approach = -hit.normal.Dot(d.velocity);
        if (hit.time < kAhead)
            until = hit.time;
        if (approach > 0.85f) {
            want = smooth(1 - hit.time / kAhead);
            if (contact || hit.time <= 0.0001f) {
                step = contact ? dt - crossed.time : 0;
                strike(hit, approach);
            }
        }
    }
    Vec3 move = Vec3::sZero();
    if (d.ending) {
        // Release control immediately on get-up. Only the residual pose
        // blends out, without continuing to move the player's controller.
        d.speed = 0;
        d.releaseTime += dt;
        if (active::running())
            follow_chest(d.chest);
        if (d.releaseTime >= 0.08f)
            active::stop();
        d.recoil *= std::exp(-34.0f * dt);
        settle_hips(dt);
    } else if (d.struck) {
        move = rebound(now, delta * (step / dt), step);
        if (d.sinceHit >= 0.60f)
            active::stop();
        want = std::min(1.0f, 1.35f * d.speed / d.launchSpeed);
    } else if (d.slow) {
        move = clear_body(now);
    }
    d.brace += std::clamp(want - d.brace, -dt * 8, dt * 16);
    if (config_log() && d.time >= d.reportAt) {
        game_log("dive frame t %.3f slow %d pos %.3f %.3f %.3f v %.2f %.2f walls %d"
            " probes %d contact_in %.3f approach %.2f brace %.2f outgoing %.3f lag %.3f turn %.2f move %.4f",
            d.time, d.slow, now.GetX(), now.GetY(), now.GetZ(), d.velocity.GetX(), d.velocity.GetZ(),
            d.walls, d.probes, until, approach, d.brace, d.speed, d.recoil.Length(),
            RadiansToDegrees(d.angle.Length()), move.Length());
        d.reportAt = d.time + 0.04f;
    }
    if (d.ending && d.brace <= 0 && d.recoil.LengthSq() < 0.000009f) {
        dive_reset();
        return 0;
    }
    if (move.LengthSq() < 1.0e-12f)
        return 0;
    shift[0] = move.GetX();
    shift[1] = 0;
    shift[2] = move.GetZ();
    ++d.moves;
    d.last += move;
    return 1;
}

extern "C" void dive_draw(void* top, const float placement[12]) {
    if (top != d.top || !d.player || overlay.top)
        return;
    ++d.draws;
    d.unseen = 0;
    bool track = d.slow || (d.struck && !d.ending);
    bool gather = track && (!d.scanned || d.scanAge >= 0.25f || (d.scanAt - d.last).LengthSq() > 2.25f);
    if (!track && !d.struck && d.brace <= 0)
        return;
    GameSkeleton skel;
    if ((point(placement + 9) - d.last).LengthSq() > 4.0f || game_is_dead(d.player)
        || !game_skeleton(d.player, &skel) || skel.top != top) {
        game_log("dive stop: invalid model, distance %.3f dead %d",
            (point(placement + 9) - d.last).Length(), game_is_dead(d.player));
        dive_reset();
        return;
    }
    if (gather)
        scan(skel, d.last);
    if (d.brace > 0 || d.struck) {
        tuck(skel);
        if (++d.poses == 1)
            game_log("dive brace: t %.3f bones %d", d.time, overlay.count);
    } else if (track && d.useRig)
        d.poseReady = capture_pose(skel);
    if (track)
        check_pose(skel);
}
