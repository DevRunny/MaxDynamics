/* Corpse physics on Jolt.

   Each of the fifteen parts is a body whose frame is the bone's own frame at
   the moment of death. The pose goes back to the game as local bone matrices:
   the pelvis gets position and rotation, every other simulated bone rotation
   only, and all remaining bones stay as they were. Bone lengths therefore
   never change and the mesh cannot stretch. */

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Geometry/RayCapsule.h>
#include <Jolt/Geometry/RayAABox.h>
#include <Jolt/Geometry/RayTriangle.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Skeleton/Skeleton.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" {
#include "bones.h"
#include "door.h"
#include "game.h"
#include "knockdown.h"
#include "ragdoll.h"
}
#include "config.h"
#include "active.h"
#include "jump.h"
#include "level_index.h"
#include "stats.h"
#include "rise_file.h"
#include "weapon.h"

using namespace JPH;

namespace {

constexpr ObjectLayer kStill = 0;
constexpr ObjectLayer kMove = 1;
constexpr ObjectLayer kMan = 2;              /* the living, as flying bodies feel them */
constexpr ObjectLayer kDoor = 3;
constexpr uint64 kWeaponTag = uint64(1) << 48;
constexpr int kMaxMen = 32;
constexpr float kManRadius = 0.22f;
/* A man's capsule stands this far clear of the floor, so that walking over a
   lying body does not touch it. */
constexpr float kManClear = 0.5f;
constexpr float kManUpright = 0.9f;          /* a head lower above the feet: he is not on them */
constexpr float kManDeep = 0.15f;            /* a corpse this far inside him was there before him */
constexpr float kManGone = 0.25f;            /* seconds without being drawn */
constexpr float kManJump = 1.0f;             /* further from one draw to the next is not a step */
constexpr float kManBounce = 0.3f;
/* His legs do not collide: they brush the lying aside, with little force. */
constexpr float kLegRadius = 0.22f;
constexpr float kWalkFrom = 0.5f;            /* m/s; slower is standing */
constexpr float kWalkMost = 10.0f;           /* faster than any run: he was moved */
constexpr float kBrush = 0.5f;               /* share of his speed a body takes on */
constexpr float kBrushMost = 1.7f;           /* m/s */
constexpr float kBrushForce = 16.0f;         /* m/s2 for each m/s of his: a short touch does as much */
constexpr float kWalkSample = 0.05f;         /* seconds between looks at where he is */
/* Every physics step is this long, whatever the frame rate: the joints and
   the contacts behave differently with another one. */
constexpr float kStep = 1.0f / 60.0f;
constexpr float kStepTolerance = 0.0001f;
constexpr float kTopSpeed = 22.5f;          /* Max Payne 2's clamp */
constexpr float kTipSpeed = 14.0f;          /* light ends of limbs, to keep joints shut */
constexpr float kLying = 0.55f;             /* a pelvis this near the ground lies on it */
constexpr float kTossAway = 0.2f;           /* sideways share of a lying body's toss */
constexpr float kTossTumble = 0.35f;        /* a tossed body hardly turns over */
/* Limbs of a tossed body swing from the first upward speed, m/s, and in full
   from the second. */
constexpr float kFlailFrom = 2.0f;
constexpr float kFlailFull = 6.0f;
constexpr float kArmSwing = 9.0f;           /* rad/s */
constexpr float kLegSwing = 4.5f;
constexpr float kShoulderFriction = 6.0f;   /* N m */
constexpr float kTossShoulderFriction = 1.5f;
constexpr float kArmsFree = 0.35f;          /* seconds tossed arms pass through the rest */
constexpr float kArmReach = 1.3f;           /* radians from the middle of the shoulder's reach */
constexpr float kArmFarEnough = 1.9f;       /* radians of swing that need not be bettered */
/* The longer the game's animation has run since an explosion, the more of its
   throw the animation has already done: the bodies get all of it up to the
   first of these times, none from the second on. */
constexpr float kBlowFresh = 0.2f;
constexpr float kBlowSpent = 0.5f;
constexpr int kMaxPushes = 16;              /* hits held until the bodies exist */
constexpr int kMaxDolls = 24;
// Each slot pairs its own static floor/mesh (even) with its moving
// parts (odd). All pairs still share the same two broad-phase trees.
constexpr ObjectLayer kDollLayers = 4;
constexpr ObjectLayer kGunLayers = kDollLayers + 2 * kMaxDolls;
constexpr int kMaxTriangles = 20000;
constexpr int kMaxSteps = 8;                 /* a frame longer than that slows the bodies down */
constexpr float kLevelReach = 9.0f;          /* thrown corpses travel metres */
constexpr float kRescan = 4.0f;              /* a corpse thrown further gets new level geometry */
constexpr float kDrop = 13.0f;               /* a floor this far below still counts as one */
constexpr float kEdgeReturn = 0.5f;         /* m/s back towards supported ground */
constexpr float kUnderside = 1.1f;           /* and this far under the underside of a thing; a storey is higher */
constexpr float kSameFloor = 0.3f;           /* a height this near the last floor's is that floor going on */
constexpr float kLevelWith = 0.02f;
constexpr float kGravity = 9.81f;
constexpr float kFlySpeed = 10.0f;           /* most that is taken over from an animation */

const float kRadius[RAGDOLL_PARTS] = {
    0.11f, 0.13f, 0.10f,
    0.05f, 0.042f, 0.035f,
    0.05f, 0.042f, 0.035f,
    0.08f, 0.06f, 0.045f,
    0.08f, 0.06f, 0.045f
};

const float kMass[RAGDOLL_PARTS] = {
    12.0f, 22.0f, 5.0f,
    2.5f, 1.8f, 0.6f,
    2.5f, 1.8f, 0.6f,
    8.0f, 4.5f, 1.2f,
    8.0f, 4.5f, 1.2f
};

/* A bullet drives one point of the body, not the whole part: the speed it gives
   belongs to this much mass, kg, and the joints drag the rest along. After Max
   Payne 2's ragdoll: ten units of 131 in a 90 kg man at the trunk, head and
   thighs, five on the arms and shins. */
const float kPointKg[RAGDOLL_PARTS] = {
    6.87f, 6.87f, 6.87f,    /* pelvis, torso, head */
    3.44f, 3.44f, 3.44f,    /* right arm */
    3.44f, 3.44f, 3.44f,    /* left arm */
    6.87f, 3.44f, 3.44f,    /* right leg */
    6.87f, 3.44f, 3.44f     /* left leg */
};
/* Turn about the vertical from a hit off the middle, rad/s per m/s of the
   bullet: 7.2 deg/s for each point of damage, and damage is twice the speed. */
const float kSpin = 0.2513f;
const float kOffCentre = 0.06f;     /* m from the pelvis, sideways */
const float kSpinLimit = 6.0f;      /* rad/s, for a whole volley */
const float kLocalImpulse = 14.0f;  /* N s, a follow-up hit on a grounded limb */

/* How much faster than the body the struck part may fly, m/s. The heavy
   middle turns the body over, so it gets little; the ends of it may jerk. */
const float kSnap[RAGDOLL_PARTS] = {
    3.0f, 3.0f, 6.0f,
    7.0f, 8.0f, 8.0f,
    7.0f, 8.0f, 8.0f,
    5.0f, 7.0f, 8.0f,
    5.0f, 7.0f, 8.0f
};

/* How far the joints of a human body go. Directions are in the frame of the part
   above as right, up, forward: the hips' for the trunk and thighs, the chest's
   for the head and upper arms, the forearm's and shin's own bone for hands and
   feet. `along` and `roll` are in the part's own bone frame, as the game's
   skeleton has them. */
struct Anatomy {
    float middle[3];    /* the middle of the reach */
    float toward[3];    /* across it: the way `swing` limits */
    float along[3];     /* the limb, where no joint further down tells */
    float roll[3];      /* the bone's side that faces `toward` when not twisted */
    float swing, side, twist;   /* degrees either way */
};
const Anatomy kAnatomy[RAGDOLL_PARTS] = {
    {},
    /* torso */ { { 0, 0.978f, 0.208f }, { 0, -0.208f, 0.978f }, {}, { 0, -1, 0.09f }, 45, 30, 30 },
    /* head */  { { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, 58, 42, 60 },
    /* right arm */
    { { 0.6f, 0, 0.8f }, { 0, 1, 0 }, {}, { -0.635f, -0.76f, -0.136f }, 125, 115, 90 },
    {},
    { { 0, 0, 1 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 60, 60, 110 },
    /* left arm */
    { { -0.6f, 0, 0.8f }, { 0, 1, 0 }, {}, { 0.594f, -0.795f, -0.12f }, 125, 115, 90 },
    {},
    { { 0, 0, 1 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, -1, 0 }, 60, 60, 110 },
    /* right leg: 110 forward, 20 back, 45 out, 20 in */
    { { 0.216f, -0.69f, 0.69f }, { 0, 0.707f, 0.707f }, {}, { 0.054f, -0.997f, -0.055f }, 68, 35, 45 },
    {},
    { { 0, -0.874f, 0.486f }, { 1, 0, 0 }, { 0, -0.857f, 0.515f }, { 1, 0, 0 }, 45, 45, 35 },
    /* left leg */
    { { -0.216f, -0.69f, 0.69f }, { 0, 0.707f, 0.707f }, {}, { -0.122f, -0.991f, -0.053f }, 68, 35, 45 },
    {},
    { { 0, -0.874f, 0.486f }, { 1, 0, 0 }, { 0, -0.857f, 0.515f }, { 1, 0, 0 }, 45, 45, 35 }
};

/* Elbows and knees bend one way only, from straight to `most` degrees. `axis` is
   the one they bend about, in the bone above. A limb that is visibly bent shows
   its own, which is taken when it is within `agrees` (a cosine) of that. */
struct Bend {
    float axis[3];
    float agrees, most;
};
const Bend kElbowR = { { 0.91f, 0.392f, 0.135f }, -0.5f, 145.0f };
const Bend kElbowL = { { 0.919f, -0.379f, -0.11f }, -0.5f, 145.0f };
const Bend kKnee = { { -1.0f, 0.0f, 0.0f }, 0.5f, 135.0f };

/* The shoulders, so that hands and legs do not pass through their corners: a
   capsule across them, thinner than the chest. */
constexpr float kShoulderRadius = 0.07f;
constexpr float kShoulderInset = 0.06f;
/* A man who died past a limit starts with the limit that far beyond him,
   radians; no cone is wider than the second. */
constexpr float kPast = 0.052f;
constexpr float kWidest = 3.107f;
constexpr float kEase = 0.5f;     /* seconds in which such a limit closes to normal */
/* Parts which are inside each other, as a man may die, do not collide until
   they are apart. They are pushed there, no faster than the first, m/s. After
   the second, seconds, they collide again wherever they are. */
constexpr float kPartSpeed = 0.6f;
constexpr float kPartTime = 3.0f;
constexpr float kTouching = 0.02f;   /* this deep, m, they can collide again */

class BroadMap final : public BroadPhaseLayerInterface {
public:
    uint GetNumBroadPhaseLayers() const override { return 2; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer layer) const override {
        return BroadPhaseLayer(static_cast<BroadPhaseLayer::Type>(layer == kMan ? kMove : layer & 1));
    }
};

/* The living are felt by moving bodies only. */
class Pairs final : public ObjectLayerPairFilter {
public:
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
        if (a == kDoor || b == kDoor) {
            ObjectLayer other = a == kDoor ? b : a;
            return other >= kDollLayers && other < kGunLayers && (other & 1);
        }
        // Discard other slots' private level copies before testing their
        // triangles. OwnGround still checks the full owner id on contact.
        if (a == kMan || b == kMan) {
            ObjectLayer other = a == kMan ? b : a;
            return other < kGunLayers && (other & 1);
        }
        if (a >= kGunLayers || b >= kGunLayers || !(a & b & 1))
            return (a >> 1) == (b >> 1);
        return true; // moving characters can still collide with each other
    }
};

/* Where somebody's feet are and how fast they go, m/s. */
struct Walk {
    Vec3 feet = Vec3::sZero();
    Vec3 seen = Vec3::sZero();      /* at the last look */
    Vec3 velocity = Vec3::sZero();
    float time = 0.0f;              /* seconds since that look */
    bool known = false;
};

struct Impact {
    Vec3 from, to, direction;
    float speed = 0;
    bool low = false;
};

/* A living man: a capsule from above his knees to his head, which pushes bodies
   and never gives way. */
struct Man {
    void* top = nullptr;            /* his model; a free slot when NULL */
    BodyID body;
    Vec3 a = Vec3::sZero();         /* ends of the axis, from his last draw */
    Vec3 b = Vec3::sZero();
    float half = 0.0f;              /* of the shape as it is now */
    float unseen = 0.0f;
    unsigned through[kMaxDolls];    /* corpses he appeared inside, by number */
    int passed = 0;
    Walk walk;
    Impact impact;
};
Man g_man[kMaxMen];
Walk g_player_walk;

/* Every corpse brings its own floor and walls, with its number as user data.
   Ground of one corpse does not exist for the others. A man's user data is his
   slot, and the corpses he appeared inside do not feel him. */
void support_contact(const Body& a, const Body& b, const ContactManifold& m);
void brace_contact(const Body& a, const Body& b, const ContactManifold& m);
void landing_contact(const Body& a, const Body& b, const ContactManifold& m);
bool reverse_door_contact(const Body& a, const Body& b, Vec3Arg axis);
int g_balancing = 0;

class OwnGround final : public ContactListener {
public:
    unsigned thrown = 0;
    Vec3 travel = Vec3::sZero();

    // Jolt serializes callbacks for each pair. A supporting foot accepts
    // exactly one ground body and writes only its own contact accumulator.
    // Player impacts can involve many different pairs, so their steps
    // run on the game thread. Never call the game from a Jolt callback.
    void OnContactAdded(const Body& a, const Body& b, const ContactManifold& m, ContactSettings&) override {
        if (!a.IsDynamic() || !b.IsDynamic()) {
            landing_contact(a, b, m);
            if (g_balancing) {
                support_contact(a, b, m);
                brace_contact(a, b, m);
            }
        }
        if (!thrown || (a.GetObjectLayer() != kMan && b.GetObjectLayer() != kMan))
            return;
        bool first = a.GetObjectLayer() == kMan;
        const Body& part = first ? b : a;
        const Body& standing = first ? a : b;
        if (part.GetUserData() != thrown)
            return;
        Vec3 normal = first ? -m.mWorldSpaceNormal : m.mWorldSpaceNormal;
        float approach = travel.Dot(normal);
        if (approach < 0.85f)
            return; // brushing past, a flailing hand, or landing at rest
        Man& man = g_man[standing.GetUserData()];
        for (uint i = 0; i < m.mRelativeContactPointsOn1.size(); ++i) {
            RVec3 p = first ? m.GetWorldSpaceContactPointOn1(i) : m.GetWorldSpaceContactPointOn2(i);
            float closing = (part.GetPointVelocity(p) - standing.GetPointVelocity(p)).Dot(normal);
            if (closing < 1.15f || m.mPenetrationDepth < -closing * (0.5f * kStep))
                continue; // a speculative contact must reach the surface this substep
            float speed = min(closing, approach + 1.5f);
            if (speed <= man.impact.speed)
                continue;
            Vec3 dir(normal.GetX(), 0, normal.GetZ());
            if (dir.LengthSq() < 0.04f)
                dir = Vec3(travel.GetX(), 0, travel.GetZ());
            man.impact = { Vec3(part.GetCenterOfMassPosition()), Vec3(p) + normal * kManRadius,
                dir.NormalizedOr(Vec3::sAxisZ()), speed, p.GetY() < man.walk.feet.GetY() + 0.85f };
        }
    }

    void OnContactPersisted(const Body& a, const Body& b, const ContactManifold& m, ContactSettings& s) override {
        OnContactAdded(a, b, m, s);
    }

    ValidateResult OnContactValidate(const Body& a, const Body& b, RVec3Arg, const CollideShapeResult& hit) override {
        if (g_balancing && (a.GetObjectLayer() == kDoor || b.GetObjectLayer() == kDoor) &&
            reverse_door_contact(a, b, hit.mPenetrationAxis))
            return ValidateResult::RejectContact;
        if ((a.GetUserData() | b.GetUserData()) & kWeaponTag) {
            // Items use their own level mesh. No artificial hits on the previous owner.
            if (a.GetUserData() != b.GetUserData())
                return ValidateResult::RejectAllContactsForThisBodyPair;
            return ValidateResult::AcceptAllContactsForThisBodyPair;
        }
        bool first = a.GetObjectLayer() == kMan;
        if (first || b.GetObjectLayer() == kMan) {
            const Man& man = g_man[(first ? a : b).GetUserData()];
            for (int i = 0; i < man.passed; i++)
                if (man.through[i] == (first ? b : a).GetUserData())
                    return ValidateResult::RejectAllContactsForThisBodyPair;
            return ValidateResult::AcceptAllContactsForThisBodyPair;
        }
        if ((a.IsStatic() || b.IsStatic()) && a.GetUserData() != b.GetUserData())
            return ValidateResult::RejectAllContactsForThisBodyPair;
        return ValidateResult::AcceptAllContactsForThisBodyPair;
    }
};

/* Data kept per joint, to measure how far the doll is from its limits. */
struct Joint {
    int parent;        /* part index, -1 for the pelvis */
    Vec3 anchor;       /* pivot in the parent's body space */
    int hinge;
    Vec3 axis;         /* flex axis, parent body space */
    Vec3 upper;        /* parent segment, parent body space */
    Vec3 lower;        /* child segment, child body space */
    Quat frame1;       /* constraint frames in parent and child. For a hinge these */
    Quat frame2;       /* hold the inverse frames used for active two-link IK. */
    float swing, side, twist;  /* anatomical limits, radians; `swing` is the most flexion of a hinge */
    float lo, hi;              /* what a hinge starts with */
    float wide_swing, wide_side, wide_twist;  /* and the others, to hold the pose he died in */
};

struct Wave {
    Vec3 center = Vec3::sZero();
    float from = 0.0f, inner = 0.0f, outer = 0.0f, peak = 0.0f, rim = 0.0f;
    float lift = 0.0f;  /* upward speed of a lying body per m/s of the wave */
};

struct Push {
    Vec3 velocity = Vec3::sZero();
    float limit = 0.0f;
    int part = 0;
};

float top_speed(int part) {
    switch (part) {
    case kLoArmR: case kLoArmL: case kHandR: case kHandL: case kFootR: case kFootL:
        return kTipSpeed;
    default:
        return kTopSpeed;
    }
}

// A get-up uses model-space hips and rotations relative to each named
// parent part. Never borrow the player's limb lengths, gun or scene nodes.
struct RiseFrame {
    float time;
    Vec3 hips;
    Quat turn[RAGDOLL_PARTS];
};
struct RiseClip {
    RiseFrame frame[120];
    int count = 0, id = 0;
    Vec3 face, across, shoulder[2];
    float brace, quality;
    float duration() const { return frame[count - 1].time; }
    float playback() const { return Clamp(duration(), 0.62f, 1.4f); }
    float finish() const { return frame[count - 1].hips.GetY() < 0.68f ? 0.29f : 0.22f; }
};
RiseClip g_rises[4]; // immutable once filled, shared by simultaneous falls
struct RiseCapture {
    void* player = nullptr;
    GameSkeleton skel;
    float age;
    RiseClip clip;
} g_capture;

// A blast can interrupt a dive or its native get-up. Keep the stance
// from before the dive, in bone locals so it follows the new landing.
struct DodgeStance {
    void* player = nullptr;
    GameSkeleton skel;
    Mat44 local[RAG_MAX_NODES];
} g_dodgeStance;

struct Rise {
    const RiseClip* clip = nullptr;
    float yaw = 0;
    Quat kneel[RAGDOLL_PARTS], push[RAGDOLL_PARTS]; // joint-local turns from the saved animation
    Quat start[RAGDOLL_PARTS];    // last simulated pose before the rise
    Quat prop[RAGDOLL_PARTS], tuck[RAGDOLL_PARTS]; // only when landing face up
    Quat before[RAGDOLL_PARTS], after[RAGDOLL_PARTS]; // local to constraint frame
    Vec3 arc[RAGDOLL_PARTS][6];   // swing Y/Z and twist at each pose
    Vec3 hips, from, feet, pelvis, initialFeet, focus;
    Vec3 seated, tucked, plant, ahead;
    int support = -1;
    bool onBack = false, propped = false, upright = false;
    float knee_y, palm_y;
    float over = 0;
    int worst = 0;
    bool ready = false, checked = false, landed = false;
    bool player = false, blast = false, door = false, airborne = false, dodgePending = false;
    float delay = 0, quiet = 0, nextLanding = 0, shownAt = -1;
    float fallingTime = 0, fallSpeed = 0, nextDrawDrop = 3;
    float blockedAt = -1;
    int slides = 0, landingRing = 1;
};

#include "reaction_arms.h"
#include "reaction_state.h"

struct Support {
    Vec3 point = Vec3::sZero(), normal = Vec3::sZero();
    int hand = -1;
    float reach = 0, nextProbe = 0, hold = 0;
    bool palm = false, forearm = false, elbow = false, protecting = false, clearing = false;
    bool touching() const { return palm || forearm || elbow; }
};

struct Cab {
    const void* key = nullptr;
    Ref<TwoBodyConstraint> restraint;
    Vec3 current = Vec3::sZero(), target = Vec3::sZero(), velocity = Vec3::sZero();
    Quat turn = Quat::sIdentity();
    bool starting = true, openDeck = false;
};

struct Rider {
    BodyID floor;
    Vec3 velocity = Vec3::sZero();
    bool moved = false;
};

enum class Dust { Armed, Pending, Sent };

struct Doll {
    void* character = nullptr;
    GameSkeleton skel = {};
    Mat44 frozen[RAG_MAX_NODES];   /* bone locals at death or the target of a get-up */
    float corpsePose[RAG_MAX_NODES][12];  /* local transforms from the last physical draw */
    bool corpsePoseReady = false;
    std::atomic<Dust> dust{Dust::Armed};
    Vec3 dustPoint, dustNormal;
    RagdollShadowContact shadows[2 * (RAGDOLL_PARTS + 1)];
    Vec3 shadowRay = Vec3::sZero();
    int shadowCount = -1; /* cache only while asleep on a stationary surface */
    int part_of_node[RAG_MAX_NODES];
    Ref<Ragdoll> ragdoll;
    char name[RAG_MAX_NODES][24];
    BodyID floor;                  /* slab; a safety net once there is a level */
    Cab cab;                       /* a moving shell replaces the slab for port operators */
    Rider rider;                   /* valid only while an actual moving surface is underfoot */
    Vec3 support_velocity() const { return cab.key ? cab.velocity : rider.velocity; }
    BodyID level;                  /* nearby triangles or the driver's kinematic cab */
    RefConst<MeshShape> level_shape;
    bool scanned = false;          /* level geometry looked up */
    Vec3 rest_step = Vec3::sZero();
    int rest_steps = 0;
    int doorPressSteps = 0;
    int clear_steps = 0;           /* recover limbs left across a wall by animation */
    int floor_attempts = 0;
    float retry_at = FLT_MAX;
    bool checked_edge = false;
    Vec3 scan_at = Vec3::sZero();  /* where it was last looked up */
    BodyID body[RAGDOLL_PARTS];
    Mat44 offset[RAGDOLL_PARTS];   /* body frame -> bone world */
    Vec3 was_at[RAGDOLL_PARTS];    /* the bodies one step ago */
    Quat was_turned[RAGDOLL_PARTS];
    Vec3 axis_a[RAGDOLL_PARTS];    /* capsule ends in the body frame */
    Vec3 axis_b[RAGDOLL_PARTS];
    Joint joint[RAGDOLL_PARTS];
    TwoBodyConstraint* constraint[RAGDOLL_PARTS];  /* owned by the ragdoll */
    float ease = 0.0f;             /* seconds the limits still take to close */
    Vec3 shoulder_a, shoulder_b;   /* the shoulders' capsule in the torso body frame */
    Vec3 way_out[2];               /* torso body frame: where an arm sunk in the chest leaves it */
    bool shoulders = false;
    Vec3 arm_rest[2];              /* torso body frame: the middle of each shoulder's reach */
    Ref<GroupFilterTable> filter;  /* which parts of this body collide */
    int group_of[RAGDOLL_PARTS];   /* a part's number in it */
    uint32 apart[RAGDOLL_PARTS];   /* bit k: not colliding with the later part k until they part */
    float parting = 0.0f;          /* seconds of pushing them apart left */
    float loose = 0.0f;            /* seconds tossed arms still pass through the rest */
    Push pending[kMaxPushes];
    int pending_count = 0;
    Vec3 blow = Vec3::sZero();     /* throw of an explosion that came before the bodies */
    float follow = 0.0f;           /* seconds the game's animation still has */
    bool burning = false;          /* that animation is the burning one */
    float played = 0.0f;           /* and seconds it has run */
    float blow_at = 0.0f;          /* when in them the blow below came */
    float carry = 1.0f;            /* share of its speed the bodies keep */
    float since = 0.0f;            /* seconds since the pose below was taken */
    bool sampled = false;
    Mat44 sample[RAGDOLL_PARTS];   /* animated bones, and how fast they move */
    Vec3 flying[RAGDOLL_PARTS];
    Vec3 turning[RAGDOLL_PARTS];
    Vec3 last = Vec3::sZero();     /* the pelvis a frame ago */
    Vec3 over = Vec3::sZero();     /* the last place with a floor under it */
    float ground = 0.0f;           /* and the height of that floor */
    int lost = 0;                  /* steps since then */
    bool look = false;             /* wants the level looked up again */
    int caught = 0;                /* times it was kept inside the level */
    float floor_y = 0.0f;
    float age = 0.0f;
    float next_log = 0.0f;
    float identity_mm = 0.0f;
    float identity_deg = 0.0f;
    unsigned born = 0;
    ObjectLayer layer = kStill;
    float anchor[12];              /* base for pose queries, before any temporary player draw offset */
    bool drawn = false;
    bool checked = false;          /* engine agrees with our matrix math */
    bool built = false;
    bool live = false;
    bool down = false;             /* living, temporarily under physics control */
    Reaction reaction;
    Support support;
    Rise rise;
};

constexpr float kBraceTime = 0.35f;
constexpr float kRiseAt = 0.75f;
constexpr float kLandingLead = 0.12f; // check support this long before starting a get-up
constexpr float kRiseTime = 1.55f;
constexpr float kBackExtra = 0.64f;

float rise_length(const Rise& r) {
    if (r.clip)
        return r.clip->playback() + 0.22f + r.clip->finish();
    return kRiseTime + (r.onBack ? kBackExtra : 0);
}

PhysicsSystem* g_world;
TempAllocatorImpl* g_temp;
JobSystemSingleThreaded* g_jobs;
JobSystemThreadPool* g_pool;
BroadMap* g_broad;
ObjectVsBroadPhaseLayerFilter g_vs_broad;
Pairs g_vs_layer;
OwnGround g_own_ground;
Doll g_doll[kMaxDolls];
Doll* g_thrown;
float g_throw_end;

// Different limbs can hit in parallel. Just one solver callback claims the
// impact. The game reads its point only after Update has joined all workers.
void landing_contact(const Body& a, const Body& b, const ContactManifold& m) {
    const bool first = !a.IsDynamic();
    const Body& part = first ? b : a;
    const Body& surface = first ? a : b;
    const ObjectLayer layer = part.GetObjectLayer();
    if (layer < kDollLayers || layer >= kGunLayers || !(layer & 1))
        return;
    Doll& d = g_doll[(layer - kDollLayers) / 2];
    if (!d.live || !d.built || d.down || part.GetUserData() != d.born ||
        d.dust.load(std::memory_order_relaxed) != Dust::Armed ||
        (surface.GetID() != d.level && surface.GetObjectLayer() != kDoor))
        return; // excludes the private catch plane
    const Vec3 normal = first ? m.mWorldSpaceNormal : -m.mWorldSpaceNormal;
    if (normal.GetY() < .6f)
        return;
    const BodyID id = part.GetID();
    const bool core = id == d.body[kPelvis] || id == d.body[kTorso] || id == d.body[kHead];
    const bool hip = id == d.body[kUpLegL] || id == d.body[kUpLegR];
    if (!core && !hip && id != d.body[kUpArmL] && id != d.body[kUpArmR])
        return;
    for (uint i = 0; i < m.mRelativeContactPointsOn1.size(); ++i) {
        const RVec3 p = first ? m.GetWorldSpaceContactPointOn1(i) : m.GetWorldSpaceContactPointOn2(i);
        // A folded thigh or upper arm may support the torso. A first knee
        // touch with the hips still high is not the body's landing.
        if (!core && (d.was_at[hip ? kPelvis : kTorso] - Vec3(p)).Dot(normal) > .36f)
            continue;
        const float closing = (surface.GetPointVelocity(p) - part.GetPointVelocity(p)).Dot(normal);
        if (!(closing > .9f) || m.mPenetrationDepth < -closing * (.5f * kStep))
            continue;
        Dust expected = Dust::Armed;
        if (d.dust.compare_exchange_strong(expected, Dust::Pending, std::memory_order_relaxed)) {
            d.dustPoint = Vec3(p);
            d.dustNormal = normal;
        }
        return;
    }
}

void track_throw(Doll& d) {
    if (config_knockdown() && d.character == game_player()) {
        g_thrown = &d;
        g_throw_end = d.age + 2.4f;
    }
}
// Only the static level mesh survives the return of player control.
// The recovered skeleton and all of its dynamic bodies are released.
BodyID g_cameraLevel;
void* g_cameraOwner = nullptr;
uint32 g_group = 1;
unsigned g_born;
float g_ahead;    /* seconds the physics is ahead of the frame on screen */

uint32 g_dice = 2463534242u;

/* -1..1 */
float chance() {
    g_dice ^= g_dice << 13;
    g_dice ^= g_dice >> 17;
    g_dice ^= g_dice << 5;
    return float(g_dice & 0xFFFF) / 32767.5f - 1.0f;
}

int worker_target() {
    DWORD_PTR cores, system;
    int workers = config_workers();
    if (!workers || !GetProcessAffinityMask(GetCurrentProcess(), &cores, &system))
        return 0;
    int available = 0;
    for (; cores; cores &= cores - 1)
        ++available;
    return max(0, min(workers < 0 ? 2 : workers, available - 2));
}

int worker_count() {
    return g_pool ? g_pool->GetMaxConcurrency() - 1 : 0;
}

// Update waits for its jobs. Resize only between updates, outside DllMain.
// The single-threaded job system and the physics world stay in place.
void set_workers() {
    int workers = worker_target();
    if (workers == worker_count())
        return;
    try {
        if (!workers) {
            delete g_pool;
            g_pool = nullptr;
        } else if (g_pool) {
            g_pool->SetNumThreads(workers);
        } else {
            g_pool = new JobSystemThreadPool();
            unsigned control = _mm_getcsr();
            g_pool->SetThreadInitFunction([control](int) { _mm_setcsr(control); });
            g_pool->Init(cMaxPhysicsJobs, cMaxPhysicsBarriers, workers);
        }
        game_log("physics worker threads %d", workers);
    } catch (...) {
        delete g_pool;
        g_pool = nullptr;
        game_log("physics worker pool unavailable, using game thread");
    }
}

void ensure_world() {
    if (g_world)
        return;
    RegisterDefaultAllocator();
    Factory::sInstance = new Factory();
    RegisterTypes();
    g_broad = new BroadMap();
    g_temp = new TempAllocatorImpl(16 * 1024 * 1024);
    g_jobs = new JobSystemSingleThreaded(cMaxPhysicsJobs);
    g_world = new PhysicsSystem();
    g_world->Init(1024, 0, 8192, 8192, *g_broad, g_vs_broad, g_vs_layer);
    g_world->SetContactListener(&g_own_ground);
    PhysicsSettings settings = g_world->GetPhysicsSettings();
    settings.mNumVelocitySteps = 20;
    settings.mNumPositionSteps = 8;
    g_world->SetPhysicsSettings(settings);
    ragdoll_apply_settings();
}

Mat44 load(const float m[12]) {
    return Mat44(Vec4(m[0], m[1], m[2], 0.0f), Vec4(m[3], m[4], m[5], 0.0f),
        Vec4(m[6], m[7], m[8], 0.0f), Vec4(m[9], m[10], m[11], 1.0f));
}

void store(Mat44Arg a, float m[12]) {
    for (uint c = 0; c < 4; c++) {
        Vec4 v = a.GetColumn4(c);
        m[c * 3] = v.GetX();
        m[c * 3 + 1] = v.GetY();
        m[c * 3 + 2] = v.GetZ();
    }
}

Quat rotation_of(Mat44Arg a) {
    Vec3 x = a.GetAxisX().NormalizedOr(Vec3::sAxisX());
    Vec3 y = a.GetAxisY() - x * a.GetAxisY().Dot(x);
    y = y.NormalizedOr(x.GetNormalizedPerpendicular());
    Vec3 z = x.Cross(y);
    return Mat44(Vec4(x, 0.0f), Vec4(y, 0.0f), Vec4(z, 0.0f), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized();
}

Mat44 body_matrix(BodyID id) {
    RVec3 p;
    Quat q;
    g_world->GetBodyInterface().GetPositionAndRotation(id, p, q);
    return Mat44::sRotationTranslation(q, Vec3(p));
}

// Called only by the owning thread between synchronous Jolt updates.
// Borrow a body for a single read, never across an Update or game call.
const Body* read_part(BodyID id) {
    return g_world->GetBodyLockInterfaceNoLock().TryGetBody(id);
}

/* Keeps where the bodies are, to draw them between this step and the next. */
void remember(Doll& d) {
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        if (const Body* b = read_part(d.body[i])) {
            d.was_at[i] = Vec3(b->GetPosition());
            d.was_turned[i] = b->GetRotation();
        }
    }
}

/* A part as it is at the time of the frame on screen. */
Mat44 shown_matrix(const Doll& d, int i) {
    // Drawing runs after the synchronous step. Read both values together
    // just as remember() does, without a separate lock for every bone.
    const Body* part = read_part(d.body[i]);
    if (!part)
        return Mat44::sIdentity();
    Vec3 p(part->GetPosition());
    Quat q = part->GetRotation();
    float back = g_ahead / kStep;
    if (back < 0.001f)
        return Mat44::sRotationTranslation(q, p);
    back = min(back, 1.0f);
    Vec3 at = p + (d.was_at[i] - p) * back;
    return Mat44::sRotationTranslation(q.SLERP(d.was_turned[i], back).Normalized(), at);
}

int find(void* character) {
    for (int i = 0; i < kMaxDolls; i++)
        if (g_doll[i].live && g_doll[i].character == character)
            return i;
    return -1;
}

void drop_body(BodyID& id) {
    if (id.IsInvalid())
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    bi.RemoveBody(id);
    bi.DestroyBody(id);
    id = BodyID();
}

const char* why_gone(const Doll& d) {
    return game_is_dead(d.character) ? "its skeleton was replaced" : "alive again";
}

bool valid_owner(const Doll& d) {
    if (d.down)
        return !game_is_dead(d.character) && game_skeleton_matches(d.character, &d.skel);
    return game_skeleton_alive(d.character, &d.skel) != 0;
}

bool same_skeleton(const GameSkeleton& a, const GameSkeleton& b) {
    return a.top == b.top && a.count == b.count && !memcmp(a.node, b.node, a.count * sizeof(void*));
}

void resume_animation(Doll& d) {
    GameSkeleton now;
    if (!d.drawn || !valid_owner(d) || !game_skeleton(d.character, &now) ||
        !same_skeleton(now, d.skel))
        return;
    for (int n = 0; n < now.count; ++n) {
        float m[12];
        store(d.frozen[n], m);
        game_write_local(now.node[n], m);
    }
    game_invalidate(now.top);
    game_log("knock released %p t %.3f excess %.1f deg at %s", d.character, d.age,
        d.rise.over, d.rise.worst ? kBoneName[d.rise.worst] : "-");
}

void destroy(Doll& d) {
    if (!d.live)
        return;
    weapon_forget_owner(d.character);
    if (g_thrown == &d)
        g_thrown = nullptr;
    if (d.down)
        resume_animation(d);
    if (d.reaction.active) {
        d.reaction.active = false;
        --g_balancing;
    }
    d.down = false;
    if (d.cab.restraint)
        g_world->RemoveConstraint(d.cab.restraint);
    d.cab = Cab();
    d.rider = Rider();
    if (d.ragdoll != nullptr) {
        d.ragdoll->RemoveFromPhysicsSystem();
        d.ragdoll = nullptr;
    }
    for (BodyID& id : d.body)
        id = BodyID();
    drop_body(d.floor);
    drop_body(d.level);
    d.level_shape = nullptr;
    d.live = false;
    d.built = false;
    d.character = nullptr;
}

/* Where the capsule of a part ends: the next joint down the limb. */
Vec3 segment_end(const Doll& d, int part, const Vec3* origin, Vec3Arg forward) {
    auto present = [&](int p) { return d.skel.part[p] >= 0; };
    auto along = [&](int from, int to, float length) {
        return origin[to] + (origin[to] - origin[from]).NormalizedOr(Vec3::sAxisY()) * length;
    };
    switch (part) {
    case kTorso:
        return origin[kHead];
    case kHead:
        return along(kTorso, kHead, 0.10f);
    case kUpArmR: return origin[kLoArmR];
    case kUpArmL: return origin[kLoArmL];
    case kLoArmR: return present(kHandR) ? origin[kHandR] : along(kUpArmR, kLoArmR, 0.28f);
    case kLoArmL: return present(kHandL) ? origin[kHandL] : along(kUpArmL, kLoArmL, 0.28f);
    case kHandR: return along(kLoArmR, kHandR, 0.08f);
    case kHandL: return along(kLoArmL, kHandL, 0.08f);
    case kUpLegR: return origin[kLoLegR];
    case kUpLegL: return origin[kLoLegL];
    case kLoLegR: return present(kFootR) ? origin[kFootR] : along(kUpLegR, kLoLegR, 0.40f);
    case kLoLegL: return present(kFootL) ? origin[kFootL] : along(kUpLegL, kLoLegL, 0.40f);
    case kFootR:
        return d.skel.toe[0] >= 0 ? origin[RAGDOLL_PARTS] : origin[kFootR] + forward * 0.14f;
    case kFootL:
        return d.skel.toe[1] >= 0 ? origin[RAGDOLL_PARTS + 1] : origin[kFootL] + forward * 0.14f;
    default:
        return origin[part] + Vec3::sAxisY() * 0.1f;
    }
}

/* A part's capsule stops short of the joints it runs between: the ends of the
   line down its middle. */
void core(Vec3& a, Vec3& b, float radius) {
    Vec3 middle = (a + b) * 0.5f, way = b - a;
    float length = way.Length();
    way = length > 0.001f ? way / length : Vec3::sAxisY();
    float half = max(length * 0.5f - radius * 0.6f, 0.01f);
    a = middle - way * half;
    b = middle + way * half;
}

RefConst<Shape> capsule(Vec3Arg a, Vec3Arg b, float radius, Mat44Arg body_inverse) {
    Vec3 la = body_inverse * a;
    Vec3 lb = body_inverse * b;
    core(la, lb, radius);
    Vec3 dir = lb - la;
    float half = dir.Length() * 0.5f;
    Quat turn = Quat::sFromTo(Vec3::sAxisY(), dir.Normalized());
    RotatedTranslatedShapeSettings settings((la + lb) * 0.5f, turn, new CapsuleShape(half, radius));
    settings.SetEmbedded();
    return settings.Create().Get();
}

/* Columns right, up and forward. */
Mat44 frame_of(Vec3Arg right, Vec3Arg up) {
    Vec3 x = (right - up * right.Dot(up)).NormalizedOr(up.GetNormalizedPerpendicular());
    return Mat44(Vec4(x, 0.0f), Vec4(up, 0.0f), Vec4(x.Cross(up), 0.0f), Vec4(0, 0, 0, 1));
}

/* A constraint's frame as Jolt builds it from its twist and plane axes. */
Quat basis(Vec3Arg twist, Vec3Arg plane) {
    return Mat44(Vec4(twist, 0.0f), Vec4(plane.Cross(twist), 0.0f), Vec4(plane, 0.0f), Vec4(0, 0, 0, 1))
        .GetQuaternion().Normalized();
}

/* The turn from the parent's frame to the child's, split as Jolt splits it: the
   swing as the y and z of its quaternion, and the twist in radians. */
void split(Quat q, float& y, float& z, float& twist) {
    if (q.GetW() < 0.0f)
        q = -q;
    float x = q.GetX(), w = q.GetW(), s = Sqrt(x * x + w * w);
    Quat around = s > 1.0e-6f ? Quat(x / s, 0.0f, 0.0f, w / s) : Quat::sIdentity();
    Quat sw = q * around.Conjugated();
    y = sw.GetY();
    z = sw.GetZ();
    twist = 2.0f * ATan2(around.GetX(), around.GetW());
}

/* How far out the swing is in an elliptic cone of these half angles: 1 on it. */
float cone_share(float y, float z, float swing, float side) {
    float a = y / Sin(0.5f * swing), b = z / Sin(0.5f * side);
    return Sqrt(a * a + b * b);
}

/* Degrees by which a joint is past its anatomical limits now. */
float over_limit(const Joint& j, Mat44Arg parent, Mat44Arg child) {
    if (j.hinge) {
        Vec3 axis = parent.Multiply3x3(j.axis);
        Vec3 upper = parent.Multiply3x3(j.upper);
        Vec3 lower = child.Multiply3x3(j.lower);
        upper = (upper - axis * upper.Dot(axis)).NormalizedOr(upper);
        lower = (lower - axis * lower.Dot(axis)).NormalizedOr(lower);
        float flex = ATan2(upper.Cross(lower).Dot(axis), upper.Dot(lower));
        return RadiansToDegrees(max(max(-flex, flex - j.swing), 0.0f));
    }
    Quat q = (rotation_of(parent) * j.frame1).Conjugated() * (rotation_of(child) * j.frame2);
    float y, z, twist;
    split(q, y, z, twist);
    float over = max(std::abs(twist) - j.twist, 0.0f);
    float share = cone_share(y, z, j.swing, j.side);
    if (share > 1.0f) {
        float half = Sqrt(y * y + z * z);
        over = max(over, 2.0f * (ASin(min(half, 1.0f)) - ASin(min(half / share, 1.0f))));
    }
    return RadiansToDegrees(over);
}

/* Closest points of the segments p..q and r..s. */
void closest(Vec3Arg p, Vec3Arg q, Vec3Arg r, Vec3Arg s, Vec3& on_a, Vec3& on_b) {
    Vec3 u = q - p, v = s - r, w = p - r;
    float a = u.LengthSq(), e = v.LengthSq(), f = v.Dot(w);
    float t = 0.0f, k = 0.0f;       /* how far along u and along v */
    if (a > 1.0e-10f) {
        float c = u.Dot(w), b = u.Dot(v), denom = a * e - b * b;
        t = denom > 1.0e-10f ? Clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
        k = e > 1.0e-10f ? (b * t + f) / e : 0.0f;
        if (k < 0.0f || k > 1.0f || e <= 1.0e-10f) {
            k = Clamp(k, 0.0f, 1.0f);
            t = Clamp((b * k - c) / a, 0.0f, 1.0f);
        }
    } else if (e > 1.0e-10f) {
        k = Clamp(f / e, 0.0f, 1.0f);
    }
    on_a = p + u * t;
    on_b = r + v * k;
}

/* Parts joined to each other never collide. */
bool joined(int i, int j) {
    return kBoneParent[i] == j || kBoneParent[j] == i;
}

/* How deep two parts of one corpse are in each other, m, and where: `from_b`
   points out of the second into the first. */
float overlap(const Doll& d, int i, int j, Vec3& from_b, const Mat44* initial = nullptr) {
    Vec3 a[2], b[2];
    float radius[2], deepest = -1.0f;
    int parts[2] = { i, j };
    Mat44 m[2] = { initial ? initial[i] : body_matrix(d.body[i]),
                   initial ? initial[j] : body_matrix(d.body[j]) };
    int count[2] = { 1, 1 };
    for (int k = 0; k < 2; k++)
        count[k] = parts[k] == kTorso && d.shoulders ? 2 : 1;
    for (int x = 0; x < count[0]; x++) {
        for (int y = 0; y < count[1]; y++) {
            int pick[2] = { x, y };
            for (int k = 0; k < 2; k++) {
                bool shoulders = pick[k] == 1;
                a[k] = m[k] * (shoulders ? d.shoulder_a : d.axis_a[parts[k]]);
                b[k] = m[k] * (shoulders ? d.shoulder_b : d.axis_b[parts[k]]);
                radius[k] = shoulders ? kShoulderRadius : kRadius[parts[k]];
                core(a[k], b[k], radius[k]);
            }
            Vec3 on_a, on_b;
            closest(a[0], b[0], a[1], b[1], on_a, on_b);
            float depth = radius[0] + radius[1] - (on_a - on_b).Length();
            if (depth > deepest) {
                deepest = depth;
                from_b = on_a - on_b;
            }
        }
    }
    return deepest;
}

/* The joint of a trunk, neck, shoulder, hip, wrist or ankle: `middle` and
   `toward` are the parent's side of it, `along` and `roll` the child's, all in
   the world. A pose outside the anatomical limits gets them wide enough. */
TwoBodyConstraintSettings* swing_twist(Vec3Arg pivot, Vec3Arg middle, Vec3Arg toward, Vec3Arg along, Vec3Arg roll,
    Joint& j, float friction) {
    float y, z, twist;
    split(basis(middle, toward).Conjugated() * basis(along, roll), y, z, twist);
    j.wide_swing = j.swing;
    j.wide_side = j.side;
    float share = cone_share(y, z, j.swing, j.side) * 1.02f;
    if (share > 1.0f) {
        j.wide_swing = min(2.0f * ASin(min(Sin(0.5f * j.swing) * share, 1.0f)), kWidest);
        j.wide_side = min(2.0f * ASin(min(Sin(0.5f * j.side) * share, 1.0f)), kWidest);
    }
    j.wide_twist = min(max(std::abs(twist) + kPast, j.twist), JPH_PI);

    SwingTwistConstraintSettings* c = new SwingTwistConstraintSettings();
    c->mPosition1 = c->mPosition2 = RVec3(pivot);
    c->mTwistAxis1 = middle;
    c->mPlaneAxis1 = toward;
    c->mTwistAxis2 = along;
    c->mPlaneAxis2 = roll;
    c->mPlaneHalfConeAngle = j.wide_swing;
    c->mNormalHalfConeAngle = j.wide_side;
    c->mTwistMinAngle = -j.wide_twist;
    c->mTwistMaxAngle = j.wide_twist;
    c->mMaxFrictionTorque = friction;
    return c;
}

/* Knee or elbow: `lower` turns away from `upper` about one axis, `bone_axis`
   unless the limb is bent enough to show its own. */
TwoBodyConstraintSettings* hinge(Vec3Arg pivot, Vec3Arg upper, Vec3Arg lower, Vec3Arg bone_axis, const Bend& bend,
    Joint& j, float friction, Vec3& axis_out) {
    Vec3 current = upper.Cross(lower);
    Vec3 axis = bone_axis;
    if (current.Length() > 0.26f && current.Normalized().Dot(bone_axis) > bend.agrees)
        axis = current;
    axis = (axis - upper * upper.Dot(axis)).NormalizedOr(upper.GetNormalizedPerpendicular());
    Vec3 d = (upper - axis * upper.Dot(axis)).NormalizedOr(upper);
    Vec3 s = (lower - axis * lower.Dot(axis)).NormalizedOr(d);
    float flex = ATan2(d.Cross(s).Dot(axis), d.Dot(s));
    j.lo = max(min(flex - kPast, 0.0f), -JPH_PI);
    j.hi = min(max(flex + kPast, j.swing), JPH_PI);

    HingeConstraintSettings* c = new HingeConstraintSettings();
    c->mPoint1 = c->mPoint2 = RVec3(pivot);
    c->mHingeAxis1 = c->mHingeAxis2 = axis;
    c->mNormalAxis1 = d;
    c->mNormalAxis2 = s;
    c->mLimitsMin = j.lo;
    c->mLimitsMax = j.hi;
    c->mMaxFrictionTorque = friction;
    axis_out = axis;
    return c;
}

/* The limits of the joints with `left` of the way to normal still to go. */
void set_limits(Doll& d, float left) {
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        const Joint& j = d.joint[i];
        if (!d.constraint[i])
            continue;
        if (j.hinge) {
            if (j.lo != 0.0f || j.hi != j.swing)
                static_cast<HingeConstraint*>(d.constraint[i])->SetLimits(j.lo * left, j.swing + (j.hi - j.swing) * left);
            continue;
        }
        // Each setter rebuilds Jolt's limit data. Only expanded axes need easing.
        SwingTwistConstraint* c = static_cast<SwingTwistConstraint*>(d.constraint[i]);
        if (j.wide_swing != j.swing)
            c->SetPlaneHalfConeAngle(j.swing + (j.wide_swing - j.swing) * left);
        if (j.wide_side != j.side)
            c->SetNormalHalfConeAngle(j.side + (j.wide_side - j.side) * left);
        if (j.wide_twist != j.twist) {
            float twist = j.twist + (j.wide_twist - j.twist) * left;
            c->SetTwistMinAngle(-twist);
            c->SetTwistMaxAngle(twist);
        }
    }
}

/* Bone world matrices of the frozen pose under the given model placement. */
void frozen_world(const Doll& d, Mat44Arg top, Mat44* world) {
    world[0] = top * d.frozen[0];
    for (int n = 1; n < d.skel.count; n++)
        world[n] = world[d.skel.parent[n]] * d.frozen[n];
}

/* Turns wanted bone world matrices of the simulated parts into local ones.
   With `write` the model root is set to `top` and the locals go to the game;
   that is only safe while the renderer is drawing the model, because it resets
   the root afterwards. */
void pose(Doll& d, Mat44Arg top, const Mat44* desired, bool write, Mat44* world, float* err_mm, float* err_deg) {
    float m[12];
    if (write) {
        store(top, m);
        game_write_top(d.skel.top, m);
        store(d.frozen[0], d.corpsePose[0]);
        game_write_local(d.skel.node[0], d.corpsePose[0]);
    }
    world[0] = top * d.frozen[0];
    for (int n = 1; n < d.skel.count; n++) {
        Mat44 parent = world[d.skel.parent[n]];
        Mat44 local = d.frozen[n];
        int part = d.part_of_node[n];
        if (part >= 0) {
            Mat44 wanted = parent.Inversed() * desired[part];
            if (err_mm) {
                /* At build time the wanted local must equal the frozen one. */
                *err_mm = max(*err_mm, (wanted.GetTranslation() - local.GetTranslation()).Length() * 1000.0f);
                Quat delta = rotation_of(wanted) * rotation_of(local).Conjugated();
                *err_deg = max(*err_deg, RadiansToDegrees(2.0f * ACos(min(std::abs(delta.GetW()), 1.0f))));
            }
            if (part != kPelvis)
                wanted.SetTranslation(local.GetTranslation());
            local = wanted;
        }
        world[n] = parent * local;
        if (write) {
            store(local, d.corpsePose[n]);
            game_write_local(d.skel.node[n], d.corpsePose[n]);
        }
    }
    if (write) {
        d.corpsePoseReady = !d.down;
        game_invalidate(d.skel.top);
    }
}

float floor_below(const Doll& d, Vec3Arg at, float depth);
Quat rise_turn(const Doll& d, int i, float fold, float push, float extend, float side = 0, float tuck = 0);

Vec3 joint_angles(const Joint& j, QuatArg rotation, bool limit) {
    float y, z, twist;
    split(rotation, y, z, twist);
    if (limit) {
        float scale = max(1.0f, cone_share(y, z, j.swing, j.side));
        y /= scale;
        z /= scale;
        twist = Clamp(twist, -j.twist, j.twist);
    }
    return Vec3(y, z, twist);
}

// The pole chooses which side of the line to the support point the
// elbow or knee bends toward. Respect the hinge stop at short reaches.
void two_link(float a, float b, float bend, Vec3 span, Vec3Arg pole, Vec3& upper, Vec3& lower) {
    a = max(a, 0.01f);
    b = max(b, 0.01f);
    float shortest = Sqrt(max(0.000001f, a * a + b * b + 2 * a * b * Cos(bend - DegreesToRadians(2.0f))));
    if (span.LengthSq() < shortest * shortest) {
        // A low shoulder on a side landing leaves too little room to
        // fold the arm. Slide the support out along the ground plane.
        float y = span.GetY();
        span.SetY(0);
        span = span.NormalizedOr(Vec3::sAxisZ()) * Sqrt(max(0.0f, shortest * shortest - y * y));
        span.SetY(y);
    }
    float reach = Clamp(span.Length(), shortest, a + b - 0.001f);
    Vec3 line = span.NormalizedOr(-Vec3::sAxisY());
    Vec3 side = (pole - line * pole.Dot(line)).NormalizedOr(line.GetNormalizedPerpendicular());
    float x = (a * a + reach * reach - b * b) / (2 * reach);
    Vec3 elbow = line * x + side * Sqrt(max(0.0f, a * a - x * x));
    upper = elbow.NormalizedOr(line);
    lower = (line * reach - elbow).NormalizedOr(line);
}

bool append_rise(RiseClip& clip, const Mat44* model, const int* nodes, float time) {
    auto at = [&](int part) { return model[nodes[part]].GetTranslation(); };
    RiseFrame& f = clip.frame[clip.count];
    f.time = time;
    f.hips = at(kPelvis);
    if (!(f.hips.LengthSq() < 4) || (clip.count && (f.hips - clip.frame[clip.count - 1].hips).LengthSq() > 0.25f)) {
        return false;
    }
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        Quat parent = i ? rotation_of(model[nodes[kBoneParent[i]]]) : Quat::sIdentity();
        f.turn[i] = nodes[i] < 0 ? Quat::sIdentity() :
            (parent.Conjugated() * rotation_of(model[nodes[i]])).Normalized();
    }
    Vec3 right = at(kUpArmR), left = at(kUpArmL);
    if (!clip.count) {
        clip.across = (right - left).NormalizedOr(Vec3::sAxisX());
        clip.face = clip.across.Cross(at(kHead) - at(kTorso)).NormalizedOr(Vec3::sAxisZ());
    }
    // Prefer a moment with level shoulders and enough reach for both arms.
    float height = max(left.GetY(), right.GetY());
    float quality = std::abs(height - 0.47f) + 0.35f * std::abs(left.GetY() - right.GetY())
        + 2.0f * max(0.0f, height - 0.56f);
    if (f.time >= 0.06f && quality < clip.quality) {
        clip.quality = quality;
        clip.brace = f.time;
        clip.shoulder[0] = right;
        clip.shoulder[1] = left;
    }
    ++clip.count;
    return true;
}

// Read the installed motion in skeleton order. Helper nodes (notably
// Neck) contribute to the rotation of the next named physical part.
bool read_getup(const unsigned char* bytes, unsigned size, int slot) {
    rise_file::Track tracks[64];
    int parents[64], parts[RAGDOLL_PARTS];
    for (int& part : parts)
        part = -1;
    int count = 0;
    while (size) {
        if (count == (int)std::size(tracks))
            return false;
        rise_file::Track& track = tracks[count];
        if (!track.parse(bytes, size))
            return false;
        parents[count] = -1;
        if (track.parent[0]) {
            for (int p = 0; p < count; ++p)
                if (!_stricmp(track.parent, tracks[p].name))
                    parents[count] = p;
            if (parents[count] < 0)
                return false;
        }
        for (int i = 0; i < RAGDOLL_PARTS; ++i)
            if (!_stricmp(track.name, kBoneName[i]))
                parts[i] = count;
        ++count;
    }
    for (int part : parts)
        if (part < 0)
            return false;
    const rise_file::Track& root = tracks[parts[kPelvis]];
    if (root.frames < 5 || root.frames > root.fps * 2)
        return false;
    RiseClip clip;
    clip.id = 34 + slot;
    clip.quality = FLT_MAX;
    unsigned current[64] = {};
    Mat44 model[64];
    for (unsigned frame = 0; frame < root.frames; ++frame) {
        for (int n = 0; n < count; ++n) {
            const rise_file::Track& t = tracks[n];
            if (t.fps != root.fps)
                return false;
            unsigned& k = current[n];
            while (k + 1 < t.keys && t.index(k + 1) <= frame)
                ++k;
            float m[12];
            t.matrix(k, m);
            Mat44 local = load(m);
            if (frame > t.index(k) && k + 1 < t.keys) {
                t.matrix(k + 1, m);
                Mat44 next = load(m);
                float blend = float(frame - t.index(k)) / float(t.index(k + 1) - t.index(k));
                local = Mat44::sRotationTranslation(rotation_of(local).SLERP(rotation_of(next), blend).Normalized(),
                    local.GetTranslation() + (next.GetTranslation() - local.GetTranslation()) * blend);
            }
            if (!(local.GetTranslation().LengthSq() < 9 && local.GetDeterminant3x3() > 0.1f &&
                local.GetDeterminant3x3() < 4))
                return false;
            model[n] = parents[n] < 0 ? local : model[parents[n]] * local;
        }
        if (!append_rise(clip, model, parts, float(frame) / root.fps))
            return false;
    }
    float low = clip.frame[0].hips.GetY(), high = clip.frame[clip.count - 1].hips.GetY();
    if (!(high > 0.44f && high - low > 0.25f))
        return false;
    g_rises[slot] = clip;
    game_log("knock getup KF2 %d ready frames %d span %.3f hips %.3f..%.3f face %.2f side %.2f brace %.3f",
        clip.id, clip.count, clip.duration(), low, high, clip.face.GetY(), clip.across.GetY(), clip.brace);
    return true;
}

void load_getups() {
    static bool tried;
    if (tried)
        return;
    HMODULE library = GetModuleHandleW(L"rlmfc.dll");
    if (!library)
        return;
    tried = true;
    for (int slot = 0; slot < 4; ++slot)
        if (!g_rises[slot].count && !rise_file::read(library, slot, read_getup))
            game_log("knock getup KF2 %d unavailable, observing player", slot + 34);
}

void prepare_rise(Doll& d, Mat44Arg top, const Mat44* fallen) {
    load_getups();
    Rise& r = d.rise;
    Mat44 world[RAG_MAX_NODES];
    frozen_world(d, top, world);
    auto at = [&](int i) { return world[d.skel.part[i]].GetTranslation(); };
    auto rot = [&](int i) { return rotation_of(world[d.skel.part[i]]); };
    auto length = [&](int i, float fallback) {
        return d.skel.part[i + 1] < 0 ? fallback : (at(i + 1) - at(i)).Length();
    };
    auto ground = [&](Vec3 pos) {
        pos.SetY(d.floor_y + 0.26f);
        float below = floor_below(d, pos, 0.52f);
        return below >= 0 ? pos.GetY() - below : d.floor_y;
    };
    Vec3 up = Vec3::sAxisY();
    Vec3 right = at(kUpLegR) - at(kUpLegL);
    right.SetY(0);
    right = right.NormalizedOr(Vec3::sAxisX());
    Vec3 ahead = right.Cross(up);
    // The part of the boot that bears weight. A running pose may end
    // with the heel raised, so prefer the ball of the foot.
    r.support = d.skel.toe[1] >= 0 ? d.skel.toe[1] : d.skel.part[kFootL];
    if (r.support >= 0)
        r.plant = world[r.support].GetTranslation();
    r.ahead = ahead;
    auto down = [&](int i) { return fallen[d.skel.part[i]].GetTranslation(); };
    Vec3 fallenSpine = (down(kHead) - down(kTorso)).NormalizedOr(up);
    Vec3 shoulders = down(kUpArmR) - down(kUpArmL);
    Vec3 face = shoulders.Cross(fallenSpine).NormalizedOr(ahead);
    float faceUp = face.GetY();
    // Let gravity decide which landing to use. Heading is independent
    // of the camera and of the direction of the original hit.
    Vec3 lateral = shoulders.NormalizedOr(right);
    float best = -0.10f;
    for (const RiseClip& clip : g_rises) {
        if (!clip.count)
            continue;
        float score = faceUp * clip.face.GetY() + lateral.GetY() * clip.across.GetY();
        if (score <= best)
            continue;
        best = score;
        r.clip = &clip;
    }
    if (r.clip) {
        Quat heading = rotation_of(top);
        Vec3 a = heading * r.clip->across, f = heading * r.clip->face;
        float sine = (a.Cross(lateral) + f.Cross(face)).GetY();
        float cosine = a.Cross(up).Dot(lateral.Cross(up)) + f.Cross(up).Dot(face.Cross(up));
        r.yaw = ATan2(sine, cosine);
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            int n = d.skel.part[i];
            if (n < 0)
                continue;
            Mat44 local = fallen[d.skel.parent[n]].Inversed() * fallen[n];
            r.start[i] = rotation_of(local) * rotation_of(d.frozen[n]).Conjugated();
            if (i == kPelvis)
                r.from = local.GetTranslation();
        }
        r.ready = true;
        game_log("knock rise %p %s native %d score %.2f facing %.2f yaw %.1f", d.character,
            r.player ? "player" : "enemy", r.clip->id, best, faceUp, RadiansToDegrees(r.yaw));
        return;
    }
    // No suitable dive yet. Build a two-handed push using this
    // actor's reach and the floor under each support point.
    r.onBack = faceUp > 0.38f && fallenSpine.GetY() < 0.68f;
    game_log("knock rise %p %s facing %.2f spine %.2f", d.character,
        r.onBack ? "back" : "direct", faceUp, fallenSpine.GetY());
    // Keep the side roll close to the axis along which he came to rest.
    Vec3 along = -fallenSpine;
    along.SetY(0);
    along = (ahead + along * 0.8f).NormalizedOr(ahead);
    Vec3 across = up.Cross(along).NormalizedOr(right);
    r.seated = down(kPelvis);
    r.seated -= across * 0.07f;
    r.seated.SetY(ground(r.seated) + 0.185f);
    Vec3 hips = (at(kUpLegR) + at(kUpLegL)) * 0.5f;
    Quat pelvis = Quat::sRotation(right, DegreesToRadians(39.0f)) *
        Quat::sFromTo((at(kTorso) - hips).NormalizedOr(up), up);
    Vec3 knee = at(kPelvis) + pelvis * (at(kUpLegR) - at(kPelvis))
        - (up * 0.758f + ahead * 0.652f).Normalized() * length(kUpLegR, 0.41f);
    r.knee_y = ground(knee) + kRadius[kLoLegR];
    r.hips = at(kPelvis) + up * (r.knee_y - knee.GetY());
    r.tucked = r.seated + (r.hips - r.seated) * 0.60f;
    r.tucked.SetY(ground(r.tucked) + 0.315f);
    knee.SetY(r.knee_y);
    auto carried = [&](int i) { return r.hips + pelvis * (at(i) - at(kPelvis)); };
    Vec3 chest = carried(kTorso);
    Vec3 spine = (at(kHead) - at(kTorso)).NormalizedOr(up);
    Quat oldChest = rotation_of(frame_of(at(kUpArmR) - at(kUpArmL), spine));
    Vec3 arm = at(kUpArmL) - at(kTorso);
    float reach = length(kUpArmL, 0.30f) + length(kLoArmL, 0.28f);
    Vec3 otherArm = at(kUpArmR) - at(kTorso);
    float otherReach = length(kUpArmR, 0.30f) + length(kLoArmR, 0.28f);
    Vec3 palm = chest + ahead * (arm.Length() * 0.75f) - right * 0.32f;
    Vec3 grip = chest + ahead * (otherArm.Length() * 0.75f) + right * 0.32f;
    grip.SetY(ground(grip) + 0.065f);
    r.palm_y = ground(palm) + kRadius[kHandL];
    palm.SetY(r.palm_y);
    Vec3 ankle = carried(kUpLegL) + ahead * 0.38f - right * 0.055f;
    ankle.SetY(ground(ankle) + 0.11f);

    for (int stage = 0; stage < (r.onBack ? 4 : 2); ++stage) {
        bool push = stage == 1;
        // World-space changes of orientation. Preserve each bone's scale.
        Quat delta[RAGDOLL_PARTS];
        auto aim = [&](int root, Vec3Arg upper, Vec3Arg lower, Vec3Arg axis) {
            const Joint& j = d.joint[root + 1];
            Vec3 normal = upper.Cross(lower).NormalizedOr(axis);
            Quat q = basis(upper, normal) * basis(j.upper, j.axis).Conjugated();
            delta[root] = (q * rot(root).Conjugated()).Normalized();
            Vec3 from = delta[root] * (rot(root + 1) * j.lower);
            delta[root + 1] = Quat::sFromTo(from, lower) * delta[root];
        };
        auto plant = [&](int root, Vec3Arg from, Vec3Arg to, Vec3Arg pole) {
            Vec3 upper, lower;
            two_link(length(root, 0.30f), length(root + 1, root == kUpLegL ? 0.41f : 0.28f),
                d.joint[root + 1].swing, to - from, pole, upper, lower);
            aim(root, upper, lower, right);
        };
        if (stage < 2) {
            // Limit the initial reach. Once the foot bears weight, the
            // chest comes upright independently of the supporting hand.
            Quat base = rotation_of(frame_of(right, up)) * oldChest.Conjugated();
            Quat bow = Quat::sRotation(right, DegreesToRadians(16.0f)) * base;
            if (!push) {
                Quat roll = Quat::sRotation(ahead, DegreesToRadians(2.0f));
                auto gap = [&](float pitch) {
                    bow = roll * Quat::sRotation(right, DegreesToRadians(pitch)) * base;
                    return max((chest + bow * arm - palm).Length() - reach,
                        (chest + bow * otherArm - grip).Length() - otherReach);
                };
                // Taller torsos may need a little more reach just during
                // contact. Keep the same upright pose on release.
                float lo = 32, hi = 63 + Clamp((gap(63) - 0.045f) * 112.0f, 0.0f, 14.0f);
                for (int pass = 0; pass < 9; ++pass) {
                    float pitch = (lo + hi) * 0.5f;
                    if (gap(pitch) > -0.009f)
                        lo = pitch;
                    else
                        hi = pitch;
                }
            }
            delta[kPelvis] = pelvis;
            delta[kTorso] = bow;
            delta[kHead] = Quat::sRotation(right, DegreesToRadians(push ? -11.0f : -30.0f)) * bow;
            aim(kUpLegR, (knee - carried(kUpLegR)).NormalizedOr(-up), (-ahead + up * 0.30f).Normalized(), right);
            plant(kUpLegL, carried(kUpLegL), ankle, ahead);
            if (push)
                aim(kUpArmL, (-up - right * 0.47f + ahead * 0.18f).Normalized(),
                    (ahead - up * 0.42f + right * 0.22f).Normalized(), -right);
            else
                plant(kUpArmL, chest + bow * arm, palm, -ahead - right * 0.52f);
            if (push)
                aim(kUpArmR, (-up + right * 0.29f - ahead * 0.25f).Normalized(),
                    (ahead + up * 0.42f - right * 0.18f).Normalized(), -right);
            else
                plant(kUpArmR, chest + bow * otherArm, grip, -ahead + right * 0.52f);
            delta[kHandR] = delta[kLoArmR];
            delta[kHandL] = delta[kLoArmL];
            if (!push && d.skel.part[kHandR] >= 0) {
                Vec3 barrel = (ahead + right * 0.20f + up * 0.08f).Normalized();
                Vec3 resting = delta[kLoArmR] * (rot(kHandR) * Vec3::sAxisZ());
                delta[kHandR] = Quat::sFromTo(resting, barrel) * delta[kLoArmR];
            }
            if (!push && d.skel.part[kHandL] >= 0) {
                Vec3 fingers = (ahead - right * 0.22f - up * 0.26f).Normalized();
                Vec3 resting = delta[kLoArmL] * (rot(kHandL) * Vec3::sAxisZ());
                delta[kHandL] = Quat::sFromTo(resting, fingers) * delta[kLoArmL];
            }
            for (int foot : {kFootR, kFootL}) {
                if (d.skel.part[foot] < 0)
                    continue;
                Vec3 toe = foot == kFootR ? (-ahead * 0.58f - up).Normalized() : (ahead - up * 0.35f).Normalized();
                Vec3 axis = rot(foot) * Vec3(0, -0.857f, 0.515f).Normalized();
                delta[foot] = Quat::sFromTo(delta[foot - 1] * axis, toe) * delta[foot - 1];
            }
        } else {
            bool seated = stage == 2;
            Vec3 f = seated ? along : ahead;
            Vec3 side = seated ? across : right;
            Quat base = rotation_of(frame_of(side, up));
            auto tilt = [&](float back, float left) {
                return Quat::sRotation(f, DegreesToRadians(left)) *
                    Quat::sRotation(side, DegreesToRadians(back)) * base;
            };
            Quat oldHips = rotation_of(frame_of(at(kUpLegR) - at(kUpLegL),
                (at(kTorso) - hips).NormalizedOr(up)));
            delta[kPelvis] = (seated ? tilt(-53, 18) : tilt(3, 21)) * oldHips.Conjugated();
            delta[kTorso] = (seated ? tilt(-34, 36) : tilt(46, 31)) * oldChest.Conjugated();
            delta[kHead] = Quat::sRotation(side, DegreesToRadians(seated ? 30.0f : -10.0f)) * delta[kTorso];
            if (seated) {
                // Roll onto the left forearm. Keep both heels in front
                // until the chest has separated from the floor.
                aim(kUpArmL, (-up - side * 0.18f - f * 0.12f).Normalized(),
                    (f - up * 0.09f).Normalized(), -side);
                aim(kUpLegR, (f + up * 0.40f + side * 0.32f).Normalized(),
                    (f - up * 0.68f + side * 0.15f).Normalized(), side);
                aim(kUpLegL, (f + up * 1.05f - side * 0.15f).Normalized(),
                    (f - up * 1.08f).Normalized(), side);
            } else {
                // Bring the right heel around the outside of the hip
                // while the left foot and palm take the weight.
                Vec3 hipL = r.tucked + delta[kPelvis] * (at(kUpLegL) - at(kPelvis));
                Vec3 shoulder = r.tucked + delta[kPelvis] * (at(kTorso) - at(kPelvis)) + delta[kTorso] * arm;
                plant(kUpArmL, shoulder, palm, -f - side * 0.6f);
                plant(kUpLegL, hipL, ankle, f);
                aim(kUpLegR, (f + side * 0.66f + up * 0.12f).Normalized(),
                    (-f - up * 0.68f + side * 0.10f).Normalized(), side);
            }
            aim(kUpArmR, (-up + side * 0.46f + f * 0.10f).Normalized(),
                (f + up * 0.58f - side * 0.32f).Normalized(), -side);
            delta[kHandR] = delta[kLoArmR];
            delta[kHandL] = delta[kLoArmL];
            delta[kFootR] = delta[kLoLegR];
            delta[kFootL] = delta[kLoLegL];
        }
        Quat* local = stage == 2 ? r.prop : stage == 3 ? r.tuck : push ? r.push : r.kneel;
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            int n = d.skel.part[i];
            if (n < 0)
                continue;
            Quat parent = rotation_of(world[d.skel.parent[n]]);
            Quat above = i == kPelvis ? Quat::sIdentity() : delta[kBoneParent[i]];
            local[i] = (parent.Conjugated() * above.Conjugated() * delta[i] * parent).Normalized();
            if (stage != 0)
                continue;
            Mat44 physical = fallen[d.skel.parent[n]].Inversed() * fallen[n];
            r.start[i] = rotation_of(physical) * rotation_of(d.frozen[n]).Conjugated();
            const Joint& j = d.joint[i];
            if (i == kPelvis)
                r.from = physical.GetTranslation();
            else if (!j.hinge) {
                r.before[i] = (rot(j.parent) * j.frame1).Conjugated() * parent;
                r.after[i] = parent.Conjugated() * rot(i) * j.frame2;
            }
        }
    }
    for (int i = 1; i < RAGDOLL_PARTS; ++i) {
        const Joint& j = d.joint[i];
        if (!d.constraint[i] || j.hinge)
            continue;
        const Quat poses[] = {r.start[i], r.kneel[i], r.push[i], Quat::sIdentity()};
        for (int p = 0; p < 4; ++p)
            r.arc[i][p] = joint_angles(j, r.before[i] * poses[p] * r.after[i], p == 1 || p == 2);
        if (r.onBack) {
            r.arc[i][4] = joint_angles(j, r.before[i] * r.prop[i] * r.after[i], true);
            r.arc[i][5] = joint_angles(j, r.before[i] * r.tuck[i] * r.after[i], true);
        }
    }
    // The hip cone can shorten the reach of the planted leg. Re-solve
    // the knee against the floor using the constrained thigh, keeping
    // the heel clear without raising the hand and opposite knee.
    if (d.constraint[kFootL]) {
        const Joint& j = d.joint[kLoLegL];
        Quat hip = pelvis * rot(kPelvis);
        Quat thigh = hip * rise_turn(d, kUpLegL, 1, 0, 0) * rot(kPelvis).Conjugated() * rot(kUpLegL);
        Quat shin = thigh * r.kneel[kLoLegL] * rot(kUpLegL).Conjugated() * rot(kLoLegL);
        Vec3 pivot = carried(kUpLegL) + (thigh * j.upper) * length(kUpLegL, 0.4f);
        Vec3 axis = thigh * j.axis, lower = shin * j.lower;
        float flex = ATan2((thigh * j.upper).Cross(lower).Dot(axis), (thigh * j.upper).Dot(lower));
        float lo = 0, hi = max(0.0f, j.swing - flex);
        float calf = length(kLoLegL, 0.4f);
        if (pivot.GetY() + lower.GetY() * calf < ankle.GetY()) {
            for (int pass = 0; pass < 9; ++pass) {
                float bend = (lo + hi) * 0.5f;
                Vec3 end = pivot + (Quat::sRotation(axis, bend) * lower) * calf;
                if (end.GetY() < ankle.GetY())
                    lo = bend;
                else
                    hi = bend;
            }
            Quat correction = Quat::sRotation(j.axis, hi);
            r.kneel[kLoLegL] = r.push[kLoLegL] = correction * r.kneel[kLoLegL];
            // Counter-rotate the ankle so the toe still points forward.
            Quat finalShin = Quat::sRotation(axis, hi) * shin;
            Vec3 toe = rot(kFootL) * Vec3(0, -0.857f, 0.515f).Normalized();
            if (d.skel.toe[1] >= 0)
                toe = (world[d.skel.toe[1]].GetTranslation() - at(kFootL)).NormalizedOr(toe);
            Vec3 resting = (finalShin * rot(kLoLegL).Conjugated()) * toe;
            Quat foot = finalShin.Conjugated() * Quat::sFromTo(resting, (ahead - up * 0.35f).Normalized()) * finalShin;
            Vec3 adjusted = joint_angles(d.joint[kFootL], r.before[kFootL] * foot * r.after[kFootL], true);
            r.arc[kFootL][1] = r.arc[kFootL][2] = adjusted;
        }
    }
    r.ready = true;
}

// Interpolate inside the joint's elliptical cone. A shortest path in
// quaternion space can go through a backwards shoulder or a reversed
// ankle even when the two end poses are both legal.
Quat rise_turn(const Doll& d, int i, float fold, float push, float extend, float side, float tuck) {
    const Rise& r = d.rise;
    if (i == kPelvis || d.joint[i].hinge) {
        Quat middle = r.kneel[i].SLERP(r.push[i], push).Normalized();
        Quat initial = r.start[i];
        if (r.onBack)
            initial = initial.SLERP(r.prop[i], side).Normalized().SLERP(r.tuck[i], tuck).Normalized();
        return initial.SLERP(middle, fold).Normalized().SLERP(Quat::sIdentity(), extend).Normalized();
    }
    const Vec3* poses = r.arc[i];
    Vec3 middle = poses[1] + (poses[2] - poses[1]) * push;
    Vec3 initial = poses[0];
    if (r.onBack) {
        initial += (poses[4] - initial) * side;
        initial += (poses[5] - initial) * tuck;
    }
    Vec3 start = initial + (middle - initial) * fold;
    Vec3 v = start + (poses[3] - start) * extend;
    Quat swing(0, v.GetX(), v.GetY(), Sqrt(max(0.0f, 1 - v.GetX() * v.GetX() - v.GetY() * v.GetY())));
    Quat twist = Quat::sRotation(Vec3::sAxisX(), v.GetZ());
    return (r.before[i].Conjugated() * swing * twist * r.after[i].Conjugated()).Normalized();
}

// Only rendered frames can become the starting pose of a new impact.
// Equipment queries also evaluate the pose but may run more than once.
void sample_motion(Doll& d, const Mat44* world, float dt, float limit) {
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        int node = d.skel.part[i];
        if (node < 0)
            continue;
        if (dt > 0.0001f) {
            Vec3 v = (world[node].GetTranslation() - d.sample[i].GetTranslation()) / dt;
            float speed = v.Length();
            d.flying[i] = speed > limit ? v * (limit / speed) : v;
            Quat turn = (rotation_of(world[node]) * rotation_of(d.sample[i]).Conjugated()).Normalized();
            Vec3 axis;
            float angle;
            turn.GetAxisAngle(axis, angle);
            if (angle > JPH_PI)
                angle -= 2.0f * JPH_PI;
            d.turning[i] = axis * Clamp(angle / dt, -12.0f, 12.0f);
        } else if (dt < 0) {
            d.flying[i] = d.turning[i] = Vec3::sZero();
        }
        d.sample[i] = world[node];
    }
}

float smooth(float x) {
    x = Clamp(x, 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

void turn_local(Mat44& local, QuatArg turn) {
    Vec3 pos = local.GetTranslation();
    local = Mat44::sRotation(turn) * local;
    local.SetTranslation(pos);
}

// Keep the opponent's hands on either side of the chest while he
// pushes off. The grip is slightly higher than the empty palm.
void brace_hands(const Doll& d, Mat44Arg top, Mat44* local, const Mat44* world, float weight, float yaw) {
    const RiseClip& clip = *d.rise.clip;
    Vec3 up = Vec3::sAxisY();
    Quat heading = Quat::sRotation(up, yaw);
    Vec3 right = heading * top.Multiply3x3(clip.shoulder[0] - clip.shoulder[1]);
    right.SetY(0);
    right = right.NormalizedOr(Vec3::sAxisX());
    Vec3 ahead = right.Cross(up);
    for (int root : {kUpArmR, kUpArmL}) {
        int arm = d.skel.part[root], elbow = d.skel.part[root + 1], hand = d.skel.part[root + 2];
        if (hand < 0)
            continue;
        bool gun = root == kUpArmR;
        Vec3 side = gun ? right : -right;
        Vec3 at = world[arm].GetTranslation();
        Vec3 to = top.GetTranslation() + heading * top.Multiply3x3(clip.shoulder[gun ? 0 : 1]) + side * 0.09f;
        to.SetY(d.floor_y + 0.24f);
        float below = floor_below(d, to, 0.50f);
        to.SetY((below < 0 ? d.floor_y : to.GetY() - below) + (gun ? 0.065f : 0.04f));
        Vec3 upper, lower;
        Vec3 a = world[elbow].GetTranslation() - at;
        Vec3 b = world[hand].GetTranslation() - world[elbow].GetTranslation();
        const Joint& hinge = d.joint[root + 1];
        two_link(a.Length(), b.Length(), hinge.swing, to - at, side * 0.70f - ahead, upper, lower);
        Quat shoulder = basis(upper, upper.Cross(lower).NormalizedOr(right)) *
            basis(hinge.upper, hinge.axis).Conjugated();
        Quat delta = shoulder * rotation_of(world[arm]).Conjugated();
        Quat forearm = Quat::sFromTo(delta * b.NormalizedOr(-up), lower) * delta;
        Vec3 fingers = (ahead + side * 0.20f + up * (gun ? 0.08f : -0.22f)).Normalized();
        Quat wrist = Quat::sFromTo(forearm * (rotation_of(world[hand]) * Vec3::sAxisZ()), fingers) * forearm;
        auto bend = [&](int n, QuatArg parent, QuatArg child) {
            Quat axis = rotation_of(world[d.skel.parent[n]]);
            Quat turn = (axis.Conjugated() * parent.Conjugated() * child * axis).Normalized();
            turn_local(local[n], Quat::sIdentity().SLERP(turn, weight).Normalized());
        };
        bend(arm, Quat::sIdentity(), delta);
        bend(elbow, delta, forearm);
        bend(hand, forearm, wrist);
    }
}

void play_rise(Doll& d, Mat44Arg top, float elapsed, Mat44* local, Mat44* world, bool write) {
    Rise& r = d.rise;
    const RiseClip& clip = *r.clip;
    float span = clip.playback();
    float enter = smooth(elapsed / 0.26f), leave = smooth((elapsed - span - 0.22f) / clip.finish());
    float u = Clamp((elapsed - 0.22f) / span, 0.0f, 1.0f);
    float t = u * clip.duration();
    int next = 1;
    while (next < clip.count - 1 && clip.frame[next].time < t)
        ++next;
    const RiseFrame& a = clip.frame[next - 1];
    const RiseFrame& b = clip.frame[next];
    float mix = Clamp((t - a.time) / (b.time - a.time), 0.0f, 1.0f);
    auto angle = [&](float phase) { return r.yaw * (1 - smooth((phase - 0.12f) / 0.88f)); };
    Quat yaw = Quat::sRotation(Vec3::sAxisY(), angle(u));
    Vec3 hip = top.GetTranslation() + yaw * top.Multiply3x3(a.hips + (b.hips - a.hips) * mix);
    int pelvis = d.skel.part[kPelvis];
    float lowest = FLT_MAX;
    for (int n = 1; n < d.skel.count; ++n) {
        local[n] = d.frozen[n];
        Mat44 parent = world[d.skel.parent[n]];
        int i = d.part_of_node[n];
        if (i >= 0) {
            Quat above = i ? rotation_of(world[d.skel.part[kBoneParent[i]]]) : yaw * rotation_of(top);
            Quat target = above * a.turn[i].SLERP(b.turn[i], mix);
            Quat change = (rotation_of(parent).Conjugated() * target * rotation_of(local[n]).Conjugated()).Normalized();
            Quat turn = r.start[i].SLERP(change, enter).Normalized();
            turn_local(local[n], turn.SLERP(Quat::sIdentity(), leave).Normalized());
            if (n == pelvis) {
                Vec3 pos = r.from + (parent.Inversed() * hip - r.from) * enter;
                local[n].SetTranslation(pos + (local[n].GetTranslation() - pos) * leave);
            }
        }
        world[n] = parent * local[n];
        if (i >= 0 && (i < kUpArmR || i >= kUpLegR))
            lowest = min(lowest, world[n].GetTranslation().GetY() - kRadius[i]);
        else if (n == d.skel.toe[0] || n == d.skel.toe[1])
            lowest = min(lowest, world[n].GetTranslation().GetY() - 0.01f);
    }
    float lift = Clamp(d.floor_y - lowest, -0.12f, 0.35f) * enter * (1 - leave);
    Vec3 offset = world[d.skel.parent[pelvis]].Inversed().Multiply3x3(Vec3(0, lift, 0));
    local[pelvis].SetTranslation(local[pelvis].GetTranslation() + offset);
    auto update = [&]() {
        for (int n = 1; n < d.skel.count; ++n)
            world[n] = world[d.skel.parent[n]] * local[n];
    };
    update();
    float peak = clip.brace / clip.duration();
    float dt = (u - peak) * span;
    float weight = smooth((dt + 0.22f) / 0.19f) * (1 - smooth((dt - 0.03f) / 0.21f)) * enter * (1 - leave);
    if (!r.player && weight > 0) {
        brace_hands(d, top, local, world, weight, angle(peak));
        update();
    }
    // Even when both poses are clear of the floor, the arc between
    // them may take the forearm through it. Lift the arm at the shoulder
    // without straightening the elbow or displacing the rest of the body.
    bool changed = false;
    for (int root : {kUpArmR, kUpArmL}) {
        int arm = d.skel.part[root];
        Vec3 pivot = world[arm].GetTranslation();
        Quat change = Quat::sIdentity();
        for (int i : {root + 1, root + 2}) {
            int n = d.skel.part[i];
            if (n < 0)
                continue;
            Vec3 from = change * (world[n].GetTranslation() - pivot);
            float radius = i == kHandR ? 0.065f : kRadius[i];
            float height = d.floor_y + radius - pivot.GetY();
            if (from.GetY() >= height || from.LengthSq() < 0.0001f)
                continue;
            float y = min(height, from.Length() * 0.98f);
            Vec3 to = from;
            to.SetY(0);
            to = to.NormalizedOr(root == kUpArmR ? Vec3::sAxisX() : -Vec3::sAxisX())
                * Sqrt(max(0.0f, from.LengthSq() - y * y));
            to.SetY(y);
            change = Quat::sFromTo(from.Normalized(), to.Normalized()) * change;
        }
        if (change.GetW() < 0.999999f) {
            Quat parent = rotation_of(world[d.skel.parent[arm]]);
            float fade = smooth(elapsed / 0.065f) * (1 - leave);
            Quat turn = (parent.Conjugated() * change * parent).Normalized();
            turn_local(local[arm], Quat::sIdentity().SLERP(turn, fade).Normalized());
            changed = true;
        }
    }
    if (changed)
        update();
    if (write && !r.player && !r.checked && weight > 0.98f && d.skel.part[kHandR] >= 0 && d.skel.part[kHandL] >= 0) {
        r.checked = true;
        game_log("knock native support %p palm %.3f grip %.3f", d.character,
            world[d.skel.part[kHandL]].GetTranslation().GetY() - d.floor_y,
            world[d.skel.part[kHandR]].GetTranslation().GetY() - d.floor_y);
    }
}

// The engine culls a model by its root. Keep that root near the hips
// while the bones are simulated far from the character's placement.
Mat44 body_root(Mat44Arg placement, Vec3Arg pelvis) {
    Mat44 root = placement;
    root.SetTranslation(pelvis - Vec3(0, 0.3f, 0));
    return root;
}

void blend_to_pose(Doll& d, Mat44Arg anchor, Mat44* desired, bool write, Mat44* world, float w);

// Both the renderer and equipment queries sample this exact animation.
void down_pose(Doll& d, Mat44Arg placement, Mat44* desired, bool write, Mat44* world) {
    Rise& r = d.rise;
    float elapsed = d.age - g_ahead - kRiseAt - r.delay;
    if (d.cab.key) {
        // Return to the scripted crouch in the moving frame. A standing
        // recovery would put the head through the roof and move the feet.
        blend_to_pose(d, placement, desired, write, world, smooth(elapsed / kRiseTime));
        if (write && elapsed > 0) {
            r.ready = true;
            sample_motion(d, world, r.shownAt < 0 ? -1 : elapsed - r.shownAt, 10.0f);
            r.shownAt = elapsed;
        }
        return;
    }
    Mat44 top = placement;
    if (!r.landed && elapsed <= 0 &&
        (r.player || desired[kPelvis].GetTranslation().GetY() < r.feet.GetY() - 0.5f)) {
        // Move only the transient draw root. Recompute the local pose
        // against it so the bones stay at their Jolt world positions.
        // The controller and the get-up still use the real placement.
        top = body_root(placement, desired[kPelvis].GetTranslation());
        if (write) {
            float m[12];
            store(top, m);
            game_write_top(d.skel.top, m);
        }
    }
    pose(d, top, desired, false, world, nullptr, nullptr);
    if (elapsed > 0 && !r.ready)
        prepare_rise(d, top, world);
    float time = elapsed - (r.onBack ? kBackExtra : 0);
    float gather = r.onBack ? smooth((time - 0.18f) / 0.56f) : smooth(time / 0.74f);
    float push = smooth((time - 0.805f) / 0.27f);
    float stand = smooth((time - 1.065f) / (kRiseTime - 1.065f));
    float loadFoot = smooth((time - 0.84f) / 0.32f) * (1 - smooth((time - 1.16f) / 0.39f));
    Mat44 local[RAG_MAX_NODES];
    local[0] = d.frozen[0];
    int pelvis = d.skel.part[kPelvis];
    if (r.clip)
        play_rise(d, top, elapsed, local, world, write);
    for (int n = 1; !r.clip && n < d.skel.count; ++n) {
        int part = d.part_of_node[n];
        local[n] = d.frozen[n];
        if (part < 0)
            continue;
        Mat44 parent = world[d.skel.parent[n]];
        if (elapsed <= 0) {
            local[n] = parent.Inversed() * world[n];
            continue;
        }
        bool trunk = part == kTorso || part == kHead;
        float fold = trunk ? smooth((time - 0.12f) / 0.62f) : gather;
        // The gun comes up first. The free arm trails the body, while
        // the trailing shin unfolds after the foot starts taking weight.
        float extend = trunk ? smooth((time - 1.09f) / 0.46f) :
            part >= kUpArmR && part <= kHandR ? smooth((time - 0.97f) / 0.51f) :
            part >= kUpArmL && part <= kHandL ? smooth((time - 1.11f) / 0.44f) :
            part == kLoLegR || part == kFootR ? smooth((time - 1.09f) / 0.46f) : stand;
        float side = 0, tuck = 0;
        if (r.onBack) {
            bool early = trunk || part == kLoArmR;
            side = early ? smooth(elapsed / 0.46f) : smooth((elapsed - 0.09f) / 0.48f);
            tuck = smooth((elapsed - (trunk ? 0.46f : 0.51f)) / 0.51f);
            fold = gather;
            if (part == kLoLegR)
                fold = smooth((time - 0.36f) / 0.38f);
        }
        float release = part == kHead ? smooth((time - 0.705f) / 0.30f) : push;
        Quat turn = rise_turn(d, part, fold, release, extend, side, tuck);
        Vec3 at = local[n].GetTranslation();
        if (n == pelvis) {
            Mat44 inverse = parent.Inversed();
            Vec3 start = r.from;
            if (r.onBack) {
                start += (inverse * r.seated - start) * side;
                start += (inverse * r.tucked - start) * tuck;
            }
            Vec3 low = start + (inverse * r.hips - start) * gather;
            at = low + (at - low) * stand;
        }
        local[n] = Mat44::sRotation(turn) * local[n];
        local[n].SetTranslation(at);
    }
    if (!r.clip && elapsed > 0) {
        float lowest = FLT_MAX;
        for (int n = 1; n < d.skel.count; ++n) {
            int part = d.part_of_node[n];
            Mat44 parent = world[d.skel.parent[n]];
            // Adduct the supporting thigh slightly. With the boot planted
            // below, this shifts the hips over it as the rear knee lifts.
            if (part == kUpLegL && r.support >= 0 && loadFoot > 0) {
                Vec3 axis = rotation_of(parent).Conjugated() * r.ahead;
                Vec3 at = local[n].GetTranslation();
                local[n] = Mat44::sRotation(Quat::sRotation(axis, 0.095f * loadFoot)) * local[n];
                local[n].SetTranslation(at);
            }
            world[n] = parent * local[n];
            if (part >= 0)
                lowest = min(lowest, world[n].GetTranslation().GetY() - kRadius[part]);
            else if (n == d.skel.toe[0] || n == d.skel.toe[1])
                lowest = min(lowest, world[n].GetTranslation().GetY() - 0.01f);
            if (write && part > 0 && config_log() && elapsed > 0.10f && time < 1.10f) {
                float excess = over_limit(d.joint[part], world[d.skel.part[kBoneParent[part]]], world[n]);
                if (excess > r.over) {
                    r.over = excess;
                    r.worst = part;
                }
            }
        }
        // During the push the three contacts define the height. Blend
        // floor correction out before contact and back in on leaving it.
        float free = 1 - smooth((time - 0.56f) / 0.18f) + smooth((time - 1.065f) / 0.18f);
        float lift = Clamp(d.floor_y - lowest, -0.18f, 0.48f) * free * smooth(elapsed * 6) * smooth((kRiseTime - time) * 6);
        Vec3 correction = Vec3::sZero();
        if (r.support >= 0 && time > 0.15f) {
            Vec3 delta = r.plant - world[r.support].GetTranslation();
            delta.SetY(0);
            // A long stride in the interrupted animation should not drag
            // the entire actor across the room. Keep the controller fixed.
            correction = delta * (smooth((time - 0.15f) / 0.58f) * 0.16f / max(0.16f, delta.Length()));
        }
        correction.SetY(lift);
        Vec3 offset = world[d.skel.parent[pelvis]].Inversed().Multiply3x3(correction);
        local[pelvis].SetTranslation(local[pelvis].GetTranslation() + offset);
        for (int n = 1; n < d.skel.count; ++n)
            world[n] = world[d.skel.parent[n]] * local[n];
        if (write && r.onBack && !r.propped && elapsed >= 0.52f && elapsed < 0.63f) {
            r.propped = true;
            auto height = [&](int part) {
                return world[d.skel.part[part]].GetTranslation().GetY() - d.floor_y;
            };
            game_log("knock prop %p hip %.3f head %.3f elbow %.3f", d.character,
                height(kPelvis), height(kHead), height(kLoArmL));
        }
        if (write && !r.checked && time >= 0.74f && time < 0.83f && d.skel.part[kHandL] >= 0) {
            r.checked = true;
            game_log("knock support %p knee %.3f palm %.3f grip %.3f above floor", d.character,
                world[d.skel.part[kLoLegR]].GetTranslation().GetY() - r.knee_y + kRadius[kLoLegR],
                world[d.skel.part[kHandL]].GetTranslation().GetY() - r.palm_y + kRadius[kHandL],
                d.skel.part[kHandR] >= 0 ? world[d.skel.part[kHandR]].GetTranslation().GetY() - d.floor_y : -1.0f);
        }
        if (write && !r.upright && time >= 1.03f && time < 1.13f) {
            r.upright = true;
            Vec3 head = world[d.skel.part[kHead]].GetTranslation();
            Vec3 spine = (head - world[d.skel.part[kTorso]].GetTranslation()).NormalizedOr(Vec3::sAxisY());
            game_log("knock kneel %p lean %.1f deg head %.3f knee %.3f", d.character,
                RadiansToDegrees(ACos(Clamp(spine.GetY(), -1.0f, 1.0f))), head.GetY() - d.floor_y,
                world[d.skel.part[kLoLegR]].GetTranslation().GetY() - r.knee_y + kRadius[kLoLegR]);
        }
    }
    if (write) {
        if (elapsed > 0) {
            sample_motion(d, world, r.shownAt < 0 ? -1 : elapsed - r.shownAt, 3.5f);
            r.shownAt = elapsed;
        }
        if (r.player) {
            // Track the drawn torso, including the roll and kneel. Blend
            // back to the normal camera pivot just before handing off.
            Vec3 hips = world[pelvis].GetTranslation();
            Vec3 chest = world[d.skel.part[kTorso]].GetTranslation();
            Vec3 head = world[d.skel.part[kHead]].GetTranslation();
            Vec3 follow = hips * 0.50f + chest * 0.25f + head * 0.25f;
            follow.SetY(max(d.ground + 0.38f, follow.GetY() - 0.13f));
            Vec3 upright = placement.GetTranslation() + Vec3(0, 0.975f, 0);
            r.focus = follow + (upright - follow) * smooth((elapsed - rise_length(r) + 0.40f) / 0.32f);
        }
        for (int n = 0; n < d.skel.count; ++n) {
            float m[12];
            store(local[n], m);
            game_write_local(d.skel.node[n], m);
        }
        game_invalidate(d.skel.top);
    }
}

// These casts only accept the owner's level geometry. Use the same transformed
// shape as NarrowPhaseQuery without searching the other bodies in the world.
TransformedShape level_for_cast(BodyID id) {
    const Body* level = id.IsInvalid() ? nullptr : read_part(id);
    return level && level->IsInBroadPhase() ? level->GetTransformedShape() : TransformedShape();
}

/* The first surface of the level on the way, if any; `normal` points to the side
   it is seen from. */
bool first_surface(const TransformedShape& level, Vec3Arg from, Vec3Arg way, float& fraction, Vec3& normal) {
    RayCastResult hit;
    if (!level.CastRay(RRayCast(RVec3(from), way), hit) || !(hit.mFraction <= 1.0f))
        return false;
    fraction = hit.mFraction;
    normal = level.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, from + way * fraction);
    return true;
}

bool door_surface(Vec3Arg from, Vec3Arg way, float& fraction, Vec3& normal);

bool meets(const Doll& d, Vec3Arg from, Vec3Arg way, float& fraction, Vec3& normal, bool doors = true) {
    bool hit = first_surface(level_for_cast(d.level), from, way, fraction, normal);
    if (!doors)
        return hit;
    if (!hit)
        fraction = 1.0f;
    return door_surface(from, way, fraction, normal) || hit;
}

/* How far below `at` the floor is, or -1 without one within `depth`. The ceiling
   of the storey underneath is not a floor: from above it is seen from behind and
   holds nothing, and what is under it is out of reach. But the underside of some
   thing right over a floor does not take the floor away, nor does a lintel high
   above the floor he comes from. */
float static_floor_below(const Doll& d, Vec3Arg at, float depth) {
    if (d.level.IsInvalid())
        return -1.0f;
    const TransformedShape level = level_for_cast(d.level);
    Vec3 down(0.0f, -depth, 0.0f);
    float fraction;
    Vec3 normal;
    if (!first_surface(level, at, down, fraction, normal))
        return -1.0f;
    if (normal.GetY() > 0.0f)
        return fraction * depth;
    RayCastSettings both_sides;
    both_sides.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);
    AllHitCollisionCollector<CastRayCollector> all;
    level.CastRay(RRayCast(RVec3(at), down), both_sides, all);
    all.Sort();
    float underside = fraction * depth;
    for (const RayCastResult& hit : all.mHits) {
        float below = hit.mFraction * depth;
        if (below > underside + kUnderside && std::abs(at.GetY() - below - d.ground) > kSameFloor)
            continue;
        if (level.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, at + down * hit.mFraction).GetY() > 0.0f)
            return below;
    }
    return -1.0f;
}

float platform_below(Vec3Arg at, float depth, int* slot);

float floor_below(const Doll& d, Vec3Arg at, float depth) {
    float below = static_floor_below(d, at, depth);
    if (d.cab.key || below == 0)
        return below;
    float moving = platform_below(at, below > 0 ? below : depth, nullptr);
    return moving < 0 ? below : moving;
}

float drop_depth(const Doll& d) {
    return d.down ? RAG_LANDING_DROP : kDrop;
}

bool over_floor(const Doll& d, Vec3Arg at) {
    return floor_below(d, at, drop_depth(d) + 0.3f) >= 0.0f;
}

Vec3 part_position(const Doll& d, int i) {
    const Body* part = read_part(d.body[i]);
    return part ? Vec3(part->GetPosition()) : Vec3::sZero();
}

// The hips have already travelled a collision-tested arc under Jolt.
// Check the short move from where they landed and the room to stand
// there. Sweeping a standing man across the roof instead can hit a lip
// that the falling body cleared and send him back up to the roof.
// Return true both on landing and while Jolt still owns the descent.
bool lower_landing(Doll& d) {
    float controller[3], radius;
    if (d.level.IsInvalid() || !game_knock_target(d.character, controller, &radius))
        return false;
    Vec3 from(controller[0], controller[1] - 0.975f, controller[2]);
    const Body* hipsBody = read_part(d.body[kPelvis]);
    Vec3 pelvis = hipsBody ? Vec3(hipsBody->GetPosition()) : Vec3::sZero();
    Vec3 shift = from - d.rise.feet;
    // On a narrow railing the ground probe can see a walkway below
    // the controller. Use the actual controller height for the landing.
    if (d.rise.airborne)
        shift.SetY(0);
    if (pelvis.GetY() >= from.GetY() || shift.LengthSq() > 0.50f * 0.50f)
        return false;
    // The animation pivot can be less than a sweep radius above the
    // surface when upside down. Start inside the physical hip capsule.
    BodyInterface& bi = g_world->GetBodyInterface();
    Vec3 center = hipsBody ? Vec3(hipsBody->GetCenterOfMassPosition()) : Vec3::sZero();
    // Match the standing capsule used for horizontal travel in settle_knock.
    bool player = d.rise.player;
    SphereShape hips(0.055f), standing(player ? 0.48f : 0.32f);
    hips.SetEmbedded();
    standing.SetEmbedded();
    auto clear = [&](const SphereShape& shape, Vec3Arg a, Vec3Arg b) {
        if ((b - a).LengthSq() < 1.0e-8f)
            return true;
        RShapeCast sweep(&shape, Vec3::sReplicate(1), RMat44::sTranslation(a), b - a);
        ShapeCastSettings settings;
        settings.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);
        ClosestHitCollisionCollector<CastShapeCollector> hit;
        level_for_cast(d.level).CastShape(sweep, settings, a, hit);
        return !hit.HadHit();
    };
    int supportBlocked = 0, pathBlocked = 0, occupied = 0, rejected = 0;
    auto land = [&](Vec3 to, bool slide) {
        Vec3 travel = to - d.rise.initialFeet;
        travel.SetY(0);
        // A single ray beneath the pelvis can hit the edge of a bumper.
        // Measure the ground independently under each proposed footprint.
        float below = floor_below(d, to + Vec3(0, 0.12f, 0), slide ? 4.12f : 0.82f);
        if (below < 0.12f || (slide && below <= 0.82f)) {
            ++supportBlocked;
            return false;
        }
        float floor = to.GetY() + 0.12f - below;
        float drop = from.GetY() - floor;
        float reach = 6.0f + max(0.0f, drop - 3.2f) * 0.5f;
        if (!(drop > 0.18f && drop <= RAG_LANDING_DROP) || travel.LengthSq() > reach * reach) {
            ++supportBlocked;
            return false;
        }
        to.SetY(floor);
        float margin = player ? 0.35f : 0.30f;
        Vec3 x(margin, 0, 0), z(0, 0, margin);
        for (Vec3 offset : { x, -x, z, -z }) {
            float depth = floor_below(d, to + offset + Vec3(0, 0.25f, 0), 0.4f);
            if (std::abs(depth - 0.25f) > 0.08f) {
                ++supportBlocked;
                return false;
            }
        }
        // A vertical sphere sweep covers precisely the standing capsule.
        // The small sweep cannot cross a car panel or a thin partition.
        Vec3 edge(to.GetX(), center.GetY(), to.GetZ());
        if ((slide && !clear(hips, center, edge)) ||
            !clear(hips, slide ? edge : center, to + Vec3(0, 0.16f, 0)) ||
            !clear(standing, to + Vec3(0, player ? 0.515f : 0.40f, 0), to + Vec3(0, player ? 1.435f : 1.48f, 0))) {
            ++pathBlocked;
            return false;
        }
        ++occupied;
        if (!player && g_player_walk.known && (g_player_walk.feet - to).LengthSq() < 0.80f * 0.80f)
            return false;
        for (const Man& man : g_man)
            if (man.top && man.top != d.skel.top && man.walk.known && (man.walk.feet - to).LengthSq() < 0.80f * 0.80f)
                return false;
        for (const Doll& other : g_doll)
            if (&other != &d && other.live && other.down && (other.rise.feet - to).LengthSq() < 0.80f * 0.80f)
                return false;
        --occupied;
        if (slide) {
            // Jolt still owns the entire drop. Bias a stalled body off
            // the lip towards a clear footprint, then check support anew.
            Vec3 dir = (edge - center).Normalized();
            float speed = 1.8f + 0.45f * d.rise.slides;
            for (BodyID id : d.body)
                if (!id.IsInvalid())
                    bi.AddLinearVelocity(id, dir * speed + Vec3(0, 0.65f, 0));
            ++d.rise.slides;
            game_log("knock slide %p attempt %d ground %.2f below", d.character, d.rise.slides, below - 0.12f);
            return true;
        }
        float a[] = {from.GetX(), from.GetY(), from.GetZ()};
        float b[] = {to.GetX(), to.GetY(), to.GetZ()};
        if (!game_knock_shift(d.character, a, b)) {
            ++rejected;
            return false;
        }
        d.rise.feet = to;
        d.rise.airborne = false;
        d.rise.landed = true;
        d.floor_y = floor;
        Vec3 gap = to - pelvis;
        gap.SetY(0);
        game_log("knock lower landing %p drop %.3f travel %.3f gap %.3f", d.character, drop, travel.Length(), gap.Length());
        // Only charge for the descent that Jolt took over from the game.
        // The controller may already have fallen under native jump gravity.
        // The stock level settings describe 5 m as safe and 10 m as lethal.
        if (player && drop > 5.0f && d.rise.fallingTime >= 0.30f) {
            float fraction = min(1.0f, (drop - 5.0f) / 5.0f);
            game_log("knock fall impact %p drop %.2f time %.2f speed %.2f fraction %.3f", d.character,
                drop, d.rise.fallingTime, d.rise.fallSpeed, fraction);
            // This can synchronously turn the same rig into a dead body.
            game_fall_damage(d.character, fraction);
        }
        return true;
    };
    if (land(pelvis, false))
        return true;
    // The hips fit closer to a bumper than a standing capsule. Search
    // outwards on the same patch of ground, preferring the throw direction.
    Vec3 forward = pelvis - d.rise.initialFeet;
    forward.SetY(0);
    forward = forward.NormalizedOr(Vec3::sAxisZ());
    Vec3 side = forward.Cross(Vec3::sAxisY());
    float height = from.GetY() - pelvis.GetY();
    int rings = height > 3.0f ? 10 : 5;
    auto search = [&](bool slide) {
        if (slide) {
            // A body draped over a panel has limbs on both sides.
            // Slide along its face towards the nearest open end.
            Vec3 at = pelvis - Vec3(0, 0.32f, 0);
            for (Vec3 axis : {forward, side}) {
                Vec3 normal;
                float fraction;
                if (!meets(d, at - axis * 0.35f, axis * 0.70f, fraction, normal) || std::abs(normal.GetY()) > 0.3f)
                    continue;
                Vec3 along = normal.Cross(Vec3::sAxisY()).Normalized();
                for (int ring = 4; ring <= rings; ++ring) {
                    Vec3 move = along * (ring * 0.17f);
                    if (land(pelvis + move, true) || land(pelvis - move, true))
                        return true;
                }
            }
        }
        int first = slide ? 4 : 1, last = rings;
        if (!player && !slide && height > 0.18f) {
            // Always try directly under the hips. Spread the wider search
            // over retries when several enemies fall into the same spot.
            if (d.rise.landingRing <= rings)
                first = d.rise.landingRing;
            last = min(first + 1, rings);
            d.rise.landingRing = last == rings ? 1 : last + 1;
        }
        for (int ring = first; ring <= last; ++ring) {
            float distance = ring * 0.17f;
            for (Vec3 dir : {forward, side, -side, -forward, (forward + side) * 0.7071f, (forward - side) * 0.7071f,
                             (side - forward) * 0.7071f, (-side - forward) * 0.7071f})
                if (land(pelvis + dir * distance, slide))
                    return true;
        }
        return false;
    };
    if (search(false))
        return true;
    Rise& r = d.rise;
    bool retry = height > 2.0f || (!player && (height > 0.18f || rejected || occupied));
    if (retry && r.blockedAt < 0)
        r.blockedAt = d.age;
    float waiting = r.blockedAt < 0 ? 0 : d.age - r.blockedAt;
    if (waiting == 0 || d.age >= kRiseAt + r.delay)
        game_log("knock lower blocked %p height %.3f support %d path %d occupied %d rejected %d wait %.2f",
            d.character, height, supportBlocked, pathBlocked, occupied, rejected, waiting);
    // A leg can catch on a door or rail and slow the body almost to
    // rest several metres above the road. Allow time to slide clear.
    // Keep a finite timeout for invalid geometry or a lost game room.
    if (retry && waiting < 2.2f) {
        if (height > 2.0f && !rejected && !occupied && r.slides < 3 && waiting >= 0.25f + 0.55f * r.slides &&
            bi.GetLinearVelocity(d.body[kPelvis]).LengthSq() < 1.0f)
            search(true);
        r.nextLanding = d.age + 0.10f;
        r.delay = max(r.delay, r.nextLanding + kLandingLead - kRiseAt);
        return true;
    }
    return false;
}

// The camera follows the drawn body. Move the controller in short swept
// steps on level ground. A door can push an NPC across a room portal
// before landing, so keep following that fall with short sweeps too.
void settle_knock(Doll& d, float seconds, bool landing) {
    Rise& r = d.rise;
    if (landing && (r.player || part_position(d, kPelvis).GetY() < r.feet.GetY()) &&
        (d.age >= r.nextLanding || d.age >= kRiseAt + r.delay)) {
        if (lower_landing(d))
            return;
        // A failed attempt can precede the last bounce. Retry until
        // the first frame of the get-up, without polling every draw.
        r.nextLanding = d.age + 0.05f;
    }
    // Do not walk the controller along the launch ledge between retries.
    if (r.blockedAt >= 0)
        return;
    r.landed = landing && !r.player;
    Vec3 way = part_position(d, kPelvis) - r.pelvis;
    way.SetY(0);
    float travel = way.Length();
    // Let a player thrown in mid-jump get up where the hips landed.
    // The limit bounds travel only. Every step still needs a clear sweep.
    float limit = r.player ? 4.0f : (r.blast || r.door) ? 1.65f : 0.95f;
    if (travel > limit)
        way *= limit / travel;
    way -= r.feet - r.initialFeet;
    float remaining = way.Length();
    float safe = 0;
    if (remaining > (r.player ? 0.008f : 0.09f) && !d.level.IsInvalid()) {
        Vec3 dir = way / remaining;
        float distance = r.player ? min(remaining, 4.5f * seconds) : r.door ? min(.24f, remaining) : remaining;
        if (r.door) {
            float fraction = 1.f;
            Vec3 normal;
            if (door_surface(r.feet + Vec3(0, .94f, 0), dir * (distance + .32f), fraction, normal))
                distance = max(0.f, (distance + .32f) * fraction - .32f);
            if (distance <= .06f)
                return;
        }
        CapsuleShape capsule(r.player ? 0.46f : 0.54f, r.player ? 0.48f : 0.32f);
        capsule.SetEmbedded();
        RVec3 center(r.feet + Vec3(0, r.player ? 0.975f : 0.94f, 0));
        RShapeCast sweep(&capsule, Vec3::sReplicate(1), RMat44::sTranslation(center), dir * distance);
        ShapeCastSettings settings;
        settings.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);
        ClosestHitCollisionCollector<CastShapeCollector> hit;
        level_for_cast(d.level).CastShape(sweep, settings, center, hit);
        if (hit.HadHit())
            distance = max(0.0f, distance * hit.mHit.mFraction - 0.03f);
        auto supported = [&](Vec3 at) {
            float depth = floor_below(d, at + Vec3(0, 0.25f, 0), 0.40f);
            return std::abs(depth - 0.25f) <= 0.08f;
        };
        auto clear = [&](Vec3 pos) {
            auto crowded = [&](Vec3 other) {
                if (std::abs(other.GetY() - pos.GetY()) > 1.0f)
                    return false;
                other.SetY(pos.GetY());
                return (other - pos).LengthSq() < 0.60f * 0.60f &&
                    (other - pos).LengthSq() < (other - r.feet).LengthSq();
            };
            for (const Doll& other : g_doll)
                if (&other != &d && other.live && other.down && crowded(other.rise.feet))
                    return false;
            for (const Man& man : g_man)
                if (man.top && man.top != d.skel.top && man.walk.known && crowded(man.walk.feet))
                    return false;
            return r.player || !g_player_walk.known || !crowded(g_player_walk.feet);
        };
        Vec3 side = dir.Cross(Vec3::sAxisY()) * 0.18f;
        int steps = r.blast ? 1 + int(distance / 0.10f) : 8;
        for (int step = 1; step <= steps; ++step) {
            Vec3 at = r.feet + dir * (distance * step / steps);
            if (!supported(at) || !clear(at))
                break;
            // The pelvis can swing sideways as it lands. Sample a fixed
            // footprint so the safety margin does not rotate with each step.
            if (r.blast) {
                Vec3 x(0.30f, 0, 0), z(0, 0, 0.30f);
                if (!supported(at + x) || !supported(at - x) || !supported(at + z) || !supported(at - z))
                    break;
            } else if (!supported(at + side) || !supported(at - side) || !supported(at + dir * 0.19f))
                break;
            safe = distance * step / steps;
        }
        Vec3 to = r.feet + dir * safe;
        float a[] = { r.feet.GetX(), r.feet.GetY(), r.feet.GetZ() };
        float b[] = { to.GetX(), to.GetY(), to.GetZ() };
        if (safe > (r.player ? 0.0001f : 0.06f) &&
            (r.door ? game_door_shift(d.character, a, b) : game_knock_shift(d.character, a, b)))
            r.feet = to;
    }
    if (landing && r.door && config_log()) {
        Vec3 shift = r.feet - d.reaction.doorStart;
        game_log("door landing %p actor %p outward %.3f m at %.2f %.2f drawn %d",
                 d.reaction.doorKey, d.character, shift.Dot(d.reaction.doorOut),
                 r.feet.GetX(), r.feet.GetZ(), d.drawn);
    }
    if (landing && (!r.player || d.age >= kRiseAt + r.delay))
        game_log("knock travel %p pelvis %.3f controller %.3f", d.character, travel, (r.feet - r.initialFeet).Length());
}

/* The distance between the segments p..q and r..s. */
float apart(Vec3Arg p, Vec3Arg q, Vec3Arg r, Vec3Arg s) {
    Vec3 on_a, on_b;
    closest(p, q, r, s, on_a, on_b);
    return (on_a - on_b).Length();
}

/* How deep a corpse is inside a man, m; 0 or less when they are apart. */
float inside(const Man& man, const Doll& d) {
    float deepest = -1.0f;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Mat44 body = body_matrix(d.body[i]);
        deepest = max(deepest, kManRadius + kRadius[i]
            - apart(body * d.axis_a[i], body * d.axis_b[i], man.a, man.b));
    }
    return deepest;
}

/* A corpse well inside a man when the two meet would be shot out of him: it
   does not feel him until they have parted. */
void let_pass(Man& man, const Doll& d) {
    if (man.passed < kMaxDolls && inside(man, d) > kManDeep)
        man.through[man.passed++] = d.born;
}

void forget_passed(Man& man) {
    for (int i = man.passed - 1; i >= 0; i--) {
        bool still = false;
        for (const Doll& d : g_doll)
            still = still || (d.live && d.built && d.born == man.through[i] && inside(man, d) > 0.0f);
        if (!still)
            man.through[i] = man.through[--man.passed];
    }
}

void look_at_walk(Walk& walk, float seconds) {
    walk.time += seconds;
    if (!walk.known) {
        walk.seen = walk.feet;
        walk.time = 0.0f;
        walk.velocity = Vec3::sZero();
        walk.known = true;
    } else if (walk.time >= kWalkSample) {
        Vec3 way = walk.feet - walk.seen;
        way.SetY(0.0f);
        walk.velocity = way / walk.time;
        if (walk.velocity.Length() < kWalkFrom || walk.velocity.Length() > kWalkMost)
            walk.velocity = Vec3::sZero();
        walk.seen = walk.feet;
        walk.time = 0.0f;
    }
}

/* One step of somebody walking through the lying: whatever his legs touch in
   front of him moves on with him and to the side, slower than he does. */
void brush(const Walk& walk) {
    float speed = walk.velocity.Length();
    if (!walk.known || speed <= 0.0f)
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    Vec3 way = walk.velocity / speed;
    Vec3 low = walk.feet + Vec3(0.0f, 0.05f, 0.0f), high = walk.feet + Vec3(0.0f, kManClear, 0.0f);
    float wanted = min(speed * kBrush, kBrushMost) / config_weight();
    for (Doll& d : g_doll) {
        if (!d.live || d.down || !d.built || (body_matrix(d.body[kPelvis]).GetTranslation() - walk.feet).LengthSq() > 4.0f)
            continue;
        for (int i = 0; i < RAGDOLL_PARTS; i++) {
            if (d.body[i].IsInvalid())
                continue;
            Mat44 body = body_matrix(d.body[i]);
            if (apart(body * d.axis_a[i], body * d.axis_b[i], low, high) > kLegRadius + kRadius[i])
                continue;
            Vec3 out = Vec3(bi.GetCenterOfMassPosition(d.body[i])) - walk.feet;
            out.SetY(0.0f);
            out = out.NormalizedOr(way);
            if (out.Dot(way) < -0.3f)
                continue;
            Vec3 push = (way + out * 0.6f + Vec3(0.0f, 0.15f, 0.0f)).Normalized();
            Vec3 v = bi.GetLinearVelocity(d.body[i]);
            float more = min(wanted - v.Dot(push), kBrushForce * speed * kStep);
            if (more <= 0.0f)
                continue;
            bi.ActivateBody(d.body[i]);
            bi.SetLinearVelocity(d.body[i], v + push * more);
        }
    }
}

void man_target(const Man& man, RVec3& at, Quat& turn) {
    at = RVec3((man.a + man.b) * 0.5f);
    turn = Quat::sFromTo(Vec3::sAxisY(), (man.b - man.a).NormalizedOr(Vec3::sAxisY()));
}

void remove_man(Man& man) {
    if (!man.top)
        return;
    drop_body(man.body);
    man.top = nullptr;
    man.impact.speed = 0;
    man.passed = 0;
}

/* Is the animation carrying him from `from` to `to` into one of the living? */
bool meets_man(Vec3Arg from, Vec3Arg to) {
    const float reach = kManRadius + kRadius[kPelvis] + 0.15f;
    for (const Man& man : g_man)
        if (man.top && apart(from, from, man.a, man.b) >= reach && apart(from, to, man.a, man.b) < reach)
            return true;
    return false;
}

/* Stand-in for the level: a slab under this corpse only. */
void add_floor(Doll& d, Vec3Arg under) {
    RefConst<Shape> shape = new BoxShape(Vec3(15.0f, 0.25f, 15.0f));
    BodyCreationSettings settings(shape, RVec3(under.GetX(), d.floor_y - 0.25f, under.GetZ()),
        Quat::sIdentity(), EMotionType::Static, d.layer);
    settings.mFriction = 0.9f;
    settings.mUserData = d.born;
    drop_body(d.floor);
    d.floor = g_world->GetBodyInterface().CreateAndAddBody(settings, EActivation::DontActivate);
}

/* Points along the trunk, the head and the arms: what a man wears or holds
   touches them. The legs are left out, they may stand on something small. */
int upper_body(const Doll& d, float* out) {
    static const int kUpper[] = { kPelvis, kTorso, kHead, kUpArmR, kLoArmR, kHandR, kUpArmL, kLoArmL, kHandL };
    int count = 0;
    auto add = [&](Vec3Arg p) {
        out[count * 3] = p.GetX();
        out[count * 3 + 1] = p.GetY();
        out[count * 3 + 2] = p.GetZ();
        count++;
    };
    for (int i : kUpper) {
        if (d.built && !d.body[i].IsInvalid()) {
            Mat44 body = body_matrix(d.body[i]);
            Vec3 a = body * d.axis_a[i], b = body * d.axis_b[i];
            add(a);
            add((a + b) * 0.5f);
            add(b);
        } else if (!d.built && d.sampled && d.skel.part[i] >= 0) {
            Vec3 at = d.sample[i].GetTranslation();
            int parent = kBoneParent[i];
            add(at);
            if (parent >= 0 && d.skel.part[parent] >= 0)
                add((at + d.sample[parent].GetTranslation()) * 0.5f);
        }
    }
    return count;
}

/* Counts the time of the enclosing block as `part` of the frame. */
struct Timed {
    explicit Timed(int part) { stats_enter(part); }
    ~Timed() { stats_leave(); }
};

/* In a doorway the floor may be missing, with only the underside of the sill
   there, level with the floor on either side. It gets an upper side. */
void close_gaps(TriangleList& triangles) {
    struct Flat {
        int triangle;
        float y, x0, x1, z0, z1;
    };
    static Array<Flat> up, down;
    up.clear();
    down.clear();
    for (int i = 0; i < int(triangles.size()); i++) {
        const Float3* v = triangles[i].mV;
        Vec3 n = (Vec3(v[1]) - Vec3(v[0])).Cross(Vec3(v[2]) - Vec3(v[0])).NormalizedOr(Vec3::sZero());
        if (std::abs(n.GetY()) < 0.999f)
            continue;
        Flat flat = { i, v[0].y, min(v[0].x, min(v[1].x, v[2].x)), max(v[0].x, max(v[1].x, v[2].x)),
            min(v[0].z, min(v[1].z, v[2].z)), max(v[0].z, max(v[1].z, v[2].z)) };
        (n.GetY() > 0.0f ? up : down).push_back(flat);
    }
    if (down.empty() || up.empty())
        return;
    // Only the existence of an overlapping floor matters. Sorting the
    // lookup array leaves the output triangle order unchanged.
    bool sorted = up.size() > 64 && down.size() > 16;
    if (sorted)
        std::sort(up.begin(), up.end(), [](const Flat& a, const Flat& b) { return a.y < b.y; });
    for (const Flat& a : down) {
        auto start = up.begin();
        if (sorted)
            start = std::lower_bound(start, up.end(), a.y,
                [](const Flat& b, float y) { return y - b.y >= kLevelWith; });
        for (auto it = start; it != up.end(); ++it) {
            const Flat& b = *it;
            if (sorted && b.y - a.y >= kLevelWith)
                break;
            if (std::abs(a.y - b.y) < kLevelWith && a.x0 < b.x1 + kLevelWith && b.x0 < a.x1 + kLevelWith
                && a.z0 < b.z1 + kLevelWith && b.z0 < a.z1 + kLevelWith) {
                const Float3* v = triangles[a.triangle].mV;
                Triangle turned(v[0], v[2], v[1]);
                triangles.push_back(turned);
                break;
            }
        }
    }
}

// The game has already culled geometry against this character. Only
// identical ordered vertex streams can share a cooked Jolt mesh. Each
// character keeps its own body, floor test, material and collision layer.
// Cap both the number of references and the size of their input copies.
struct LevelMesh {
    Array<float> vertices;
    RefConst<MeshShape> shape;
};
// Keep a full crowd's small meshes across rescans, with a shared cap of
// 2.25 MiB for vertex keys. Eviction only releases the cache's reference.
constexpr int kMeshTriangles = 8192, kMeshBudget = 65536;
LevelMesh g_meshCache[kMaxDolls];
int g_meshFirst, g_meshCount, g_meshTriangles;

const MeshShape* cached_level(const float* raw, int count) {
    if (count < 1 || count > kMeshTriangles)
        return nullptr;
    size_t size = size_t(count) * 9;
    for (int i = 0; i < g_meshCount; ++i) {
        const auto& entry = g_meshCache[(g_meshFirst + i) % kMaxDolls];
        if (entry.vertices.size() == size && !memcmp(entry.vertices.data(), raw, size * sizeof(float)))
            return entry.shape.GetPtr();
    }
    return nullptr;
}

void cache_level(const float* raw, int count, const MeshShape* shape) {
    if (count < 1 || count > kMeshTriangles)
        return;
    while (g_meshCount == kMaxDolls || g_meshTriangles + count > kMeshBudget) {
        auto& oldest = g_meshCache[g_meshFirst];
        g_meshTriangles -= int(oldest.vertices.size() / 9);
        oldest = LevelMesh();
        g_meshFirst = (g_meshFirst + 1) % kMaxDolls;
        --g_meshCount;
    }
    auto& entry = g_meshCache[(g_meshFirst + g_meshCount) % kMaxDolls];
    entry.vertices.resize(size_t(count) * 9);
    memcpy(entry.vertices.data(), raw, entry.vertices.size() * sizeof(float));
    entry.shape = shape;
    ++g_meshCount;
    g_meshTriangles += count;
}

/* Puts the real triangles around the corpse in place of the slab, when they
   are there: something roughly level must lie under the body. The slab moves
   down and stays, so a hole in the mesh cannot swallow the body. */
void add_level(Doll& d, Vec3Arg at) {
    if (d.cab.key)
        return;
    Timed timed(STAT_LEVEL);
    static float raw[kMaxTriangles * 9];
    /* At death the floor is known; a thrown corpse may be anywhere above one. */
    bool first = !d.scanned || (!d.down && d.level.IsInvalid() &&
        (at - d.scan_at).LengthSq() <= 1.0f);
    float under = first ? d.floor_y : at.GetY() - 0.3f;
    float depth = first && !d.down && !d.rider.moved ? 0.6f : drop_depth(d);
    float center[3] = { at.GetX(), under, at.GetZ() };
    if (first)
        d.ground = d.floor_y;
    // At a room boundary the render list may still be missing its floor.
    // Retry twice even if the body hardly moves. Keep the existing support.
    d.retry_at = FLT_MAX;
    if (d.level.IsInvalid()) {
        if (!d.scanned || !first)
            d.floor_attempts = 0;
        if (++d.floor_attempts <= 2)
            d.retry_at = d.age + (d.floor_attempts == 1 ? 0.10f : 0.35f);
    }
    d.scanned = true;
    d.scan_at = at;
    float upper[3 * 3 * RAGDOLL_PARTS];
    int points = first ? upper_body(d, upper) : 0;
    int count = game_level_triangles(d.character, upper, points, center, kLevelReach, raw, kMaxTriangles);
    /* The game winds every surface the same way: up for a floor. Seen from above
       a ceiling below looks down, and says nothing about the rest. */
    int floors = 0;
    RefConst<MeshShape> shape = cached_level(raw, count);
    bool reused = shape != nullptr;
    TriangleList triangles;
    if (!reused && count > 0)
        triangles.reserve(count);
    for (int i = 0; i < count; i++) {
        const float* v = raw + i * 9;
        Vec3 a(v[0], v[1], v[2]), b(v[3], v[4], v[5]), c(v[6], v[7], v[8]);
        Vec3 n = (b - a).Cross(c - a);
        if (n.LengthSq() < 1.0e-10f)
            continue;
        n = n.Normalized();
        float area = (b.GetX() - a.GetX()) * (c.GetZ() - a.GetZ()) - (c.GetX() - a.GetX()) * (b.GetZ() - a.GetZ());
        if (n.GetY() > 0.7f && std::abs(area) > 1.0e-6f) {
            float u = ((at.GetX() - a.GetX()) * (c.GetZ() - a.GetZ()) - (c.GetX() - a.GetX()) * (at.GetZ() - a.GetZ())) / area;
            float w = ((b.GetX() - a.GetX()) * (at.GetZ() - a.GetZ()) - (at.GetX() - a.GetX()) * (b.GetZ() - a.GetZ())) / area;
            if (u >= -0.01f && w >= -0.01f && u + w <= 1.02f) {
                float y = a.GetY() + u * (b.GetY() - a.GetY()) + w * (c.GetY() - a.GetY());
                if (y < under + 0.25f && y > under - depth)
                    floors++;
            }
        }
        if (!reused)
            triangles.push_back(Triangle(Float3(v[0], v[1], v[2]), Float3(v[3], v[4], v[5]), Float3(v[6], v[7], v[8])));
    }
    if (!floors) {
        game_log("rag %p level %d triangles, no floor under it, keeping what it has", d.character, count);
        return;
    }
    if (!reused) {
        close_gaps(triangles);
        MeshShapeSettings mesh;
        level::index_mesh(triangles, mesh.mTriangleVertices, mesh.mIndexedTriangles);
        mesh.Sanitize();
        mesh.SetEmbedded();
        auto created = mesh.Create();
        if (created.HasError()) {
            game_log("rag %p level mesh error %s", d.character, created.GetError().c_str());
            return;
        }
        shape = static_cast<const MeshShape*>(created.Get().GetPtr());
        cache_level(raw, count, shape.GetPtr());
    }
    BodyCreationSettings settings(shape.GetPtr(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, d.layer);
    settings.mFriction = 0.9f;
    settings.mUserData = d.born;
    BodyInterface& bi = g_world->GetBodyInterface();
    BodyID body = bi.CreateAndAddBody(settings, EActivation::DontActivate);
    if (body.IsInvalid())
        return;
    // The loose barycentric test can extend metres beyond a large triangle.
    // Check the cooked mesh before lowering the only support under a corpse.
    if (!d.down) {
        RayCastSettings front;
        front.SetBackFaceMode(EBackFaceMode::IgnoreBackFaces);
        ClosestHitCollisionCollector<CastRayCollector> hit;
        level_for_cast(body).CastRay(RRayCast(Vec3(at.GetX(), under + 0.25f, at.GetZ()),
            Vec3(0, -depth - 0.25f, 0)), front, hit);
        if (!hit.HadHit()) {
            drop_body(body);
            return;
        }
    }
    // The body may already be asleep on the temporary slab when the room
    // appears. Moving a static body alone won't wake its former passengers.
    if (d.level.IsInvalid() && d.built && !d.down && !d.ragdoll->IsActive())
        d.ragdoll->Activate();
    bi.SetPosition(d.floor, RVec3(at.GetX(), under - 0.75f - drop_depth(d), at.GetZ()),
        EActivation::DontActivate);
    drop_body(d.level);
    d.level = body;
    d.level_shape = shape;
    d.shadowCount = -1;
    d.retry_at = FLT_MAX;
    d.rest_steps = 0;
    d.clear_steps = 12;
    /* The search for floors above takes a point just past an edge too. */
    if (over_floor(d, at))
        d.over = at;
    d.lost = 0;
    game_log("rag %p level %d triangles, floors %d%s", d.character,
        reused ? count : int(triangles.size()), floors, reused ? " reused" : "");
}

/* A killing shot or a hit to the trunk can throw the body. A follow-up
   shot to a grounded extremity only drives the struck part. */
void apply_hit(Doll& d, const Push& push, bool local = false) {
    BodyInterface& bi = g_world->GetBodyInterface();
    int part = d.body[push.part].IsInvalid() ? int(kTorso) : push.part;
    float size = push.velocity.Length();
    if (size <= 0.0f)
        return;
    Vec3 way = push.velocity / size;
    /* A heavy part takes the point's momentum at a lower speed, a light one
       faster; kSnap keeps the latter in hand. */
    float speed_of_point = size;
    size *= kPointKg[part] / kMass[part];
    float mass = 0.0f, along = 0.0f;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        mass += kMass[i];
        along += kMass[i] * bi.GetLinearVelocity(d.body[i]).Dot(way);
    }
    along /= mass;
    /* What the hit does to the body as a whole, cut to what the limit leaves. */
    float gain = kMass[part] * size / mass;
    float added = size * Clamp((push.limit - along) / gain, 0.0f, 1.0f);
    float ahead = bi.GetLinearVelocity(d.body[part]).Dot(way) - along;
    if (local) {
        // A grounded limb absorbs a bounded impulse. Leave the torso and
        // other limbs to the joints and contacts, including any rotation.
        // Limit momentum as well as speed so a thigh cannot tow the pelvis.
        float cap = min(kSnap[part], kLocalImpulse / kMass[part]);
        float kick = cap * added / (cap + added);
        kick = min(kick, max(0.0f, cap - ahead));
        if (kick > 0.0f)
            bi.AddImpulse(d.body[part], way * (kMass[part] * kick));
        return;
    }
    float snap = Clamp(kSnap[part] - ahead, 0.0f, added);
    float shared = (added - snap) * kMass[part] / mass;

    /* A hit off the middle turns the body about the vertical. */
    float turn = 0.0f;
    Vec3 middle = Vec3(bi.GetCenterOfMassPosition(d.body[kPelvis]));
    Vec3 off = Vec3(bi.GetCenterOfMassPosition(d.body[part])) - middle;
    off.SetY(0.0f);
    Vec3 flat(way.GetX(), 0.0f, way.GetZ());
    if (off.Length() > kOffCentre && flat.LengthSq() > 1.0e-6f) {
        off = off.Normalized();
        flat = flat.Normalized();
        float now = bi.GetAngularVelocity(d.body[kTorso]).GetY();
        float wanted = now + kSpin * speed_of_point * (off.GetZ() * flat.GetX() - off.GetX() * flat.GetZ());
        turn = Clamp(wanted, min(now, -kSpinLimit), max(now, kSpinLimit)) - now;
    }
    Vec3 spin(0.0f, turn, 0.0f);
    d.ragdoll->Activate();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Vec3 v = bi.GetLinearVelocity(d.body[i]) + way * (i == part ? shared + snap : shared);
        v += spin.Cross(Vec3(bi.GetCenterOfMassPosition(d.body[i])) - middle);
        float speed = v.Length();
        if (speed > top_speed(i))
            v *= top_speed(i) / speed;
        bi.SetLinearVelocity(d.body[i], v);
        bi.SetAngularVelocity(d.body[i], bi.GetAngularVelocity(d.body[i]) + spin);
    }
}

/* The throw a wave gives a body whose pelvis is at `pelvis`: away from the
   centre and up. Max Payne 2 pushes from a point two metres under the
   explosion, which sends a man next to a grenade straight to the ceiling;
   here he flies off to the side. */
Vec3 blast(const Wave& w, Vec3Arg pelvis) {
    Vec3 way = pelvis - w.center;
    float distance = way.Length();
    if (distance < w.from || distance >= w.outer)
        return Vec3::sZero();
    float k = distance <= w.inner ? 0.0f : (distance - w.inner) / (w.outer - w.inner);
    float speed = w.peak + (w.rim - w.peak) * k;
    Vec3 flat(way.GetX(), 0.0f, way.GetZ());
    float side = flat.Length();
    if (side < 0.15f) {
        float turn = JPH_PI * chance();
        flat = Vec3(Cos(turn), 0.0f, Sin(turn));
    } else {
        flat /= side;
    }
    float rise = Clamp(way.GetY() / max(side, 0.1f), 0.45f, 0.9f);
    return (flat + Vec3(0.0f, rise, 0.0f)).Normalized() * speed;
}

/* Is there a wall between the explosion and the body? */
bool sheltered(const Doll& d, const Wave& w, Vec3Arg pelvis) {
    Vec3 from = w.center + Vec3(0.0f, 0.4f, 0.0f);
    for (float up : { 0.1f, 0.5f }) {
        Vec3 way = pelvis + Vec3(0.0f, up, 0.0f) - from;
        float fraction;
        Vec3 normal;
        if (!meets(d, from, way, fraction, normal) || way.Length() * (1.0f - fraction) < 0.2f)
            return false;
    }
    return true;
}

/* A body on the ground cannot be swept sideways, the blast under it tosses it
   up, a little away from the centre. */
bool lying(const Doll& d, Vec3Arg pelvis) {
    if (d.level.IsInvalid() && d.rider.floor.IsInvalid())
        return pelvis.GetY() - d.floor_y < kLying;
    return floor_below(d, pelvis, kLying) >= 0.0f;
}

Vec3 toss(const Wave& w, Vec3Arg blow) {
    float up = blow.Length() * w.lift;
    Vec3 away(blow.GetX(), 0.0f, blow.GetZ());
    return Vec3(0.0f, up, 0.0f) + away.NormalizedOr(Vec3::sZero()) * (up * kTossAway);
}

/* Throws the whole body; no two parts fly quite alike, and it tumbles as much
   as `tumble` says. */
void apply_blow(Doll& d, Vec3Arg blow, float tumble = 1.0f) {
    BodyInterface& bi = g_world->GetBodyInterface();
    float size = blow.Length();
    if (size < 0.01f)
        return;
    Vec3 way = blow / size;
    float mass = 0.0f, along = 0.0f;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        mass += kMass[i];
        along += kMass[i] * bi.GetLinearVelocity(d.body[i]).Dot(way);
    }
    /* A body already flying that way, by its animation, is brought up to speed. */
    float added = size - max(along / mass, 0.0f);
    if (added <= 0.0f)
        return;
    Vec3 middle = Vec3(bi.GetCenterOfMassPosition(d.body[kPelvis]));
    Vec3 roll = Vec3::sAxisY().Cross(Vec3(way.GetX(), 0.0f, way.GetZ())).NormalizedOr(Vec3::sAxisX());
    Vec3 spin = (roll * (added * 0.35f * (0.6f + 0.4f * chance())) + Vec3(0.0f, added * 0.25f * chance(), 0.0f))
        * tumble;
    d.ragdoll->Activate();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Vec3 off = Vec3(bi.GetCenterOfMassPosition(d.body[i])) - middle;
        Vec3 v = bi.GetLinearVelocity(d.body[i]) + way * (added * (1.0f + 0.15f * chance())) + spin.Cross(off);
        float speed = v.Length();
        if (speed > top_speed(i))
            v *= top_speed(i) / speed;
        bi.SetLinearVelocity(d.body[i], v);
        bi.SetAngularVelocity(d.body[i], bi.GetAngularVelocity(d.body[i]) + spin);
    }
}

/* Turns the parts `first`..`last` about `pivot` at `spin` rad/s on top of what
   they do already. */
void swing(Doll& d, int first, int last, Vec3Arg pivot, Vec3Arg spin) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = first; i <= last; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Vec3 v = bi.GetLinearVelocity(d.body[i]) + spin.Cross(Vec3(bi.GetCenterOfMassPosition(d.body[i])) - pivot);
        float speed = v.Length();
        if (speed > top_speed(i))
            v *= top_speed(i) / speed;
        bi.SetLinearVelocity(d.body[i], v);
        bi.SetAngularVelocity(d.body[i], bi.GetAngularVelocity(d.body[i]) + spin);
    }
}

bool is_arm(int part) {
    return part >= kUpArmR && part <= kHandL;
}

/* Stops the parts `i` and `k` colliding until they are found apart. */
void keep_apart(Doll& d, int i, int k) {
    d.filter->DisableCollision(d.group_of[i], d.group_of[k]);
    d.apart[min(i, k)] |= 1u << max(i, k);
}

/* A tossed body often lies on an arm or has one between its legs. For a moment
   the arms pass through the rest of it, so that they can get out. */
void free_arms(Doll& d, bool free) {
    for (int i = kUpArmR; i <= kHandL; i++) {
        /* A folded arm has little inertia about the shoulder. Normal friction
           can stop it before it unfolds. Ease it only during a corpse's toss,
           then restore it when the arm can collide with the torso again. */
        if (!d.down && (i == kUpArmR || i == kUpArmL) && d.constraint[i]) {
            auto* shoulder = static_cast<SwingTwistConstraint*>(d.constraint[i]);
            shoulder->SetMaxFrictionTorque(free ? kTossShoulderFriction : kShoulderFriction);
        }
        for (int k = 0; k < RAGDOLL_PARTS; k++) {
            if (is_arm(k) || joined(i, k) || d.body[i].IsInvalid() || d.body[k].IsInvalid())
                continue;
            if (free) {
                d.filter->DisableCollision(d.group_of[i], d.group_of[k]);
                d.apart[min(i, k)] &= ~(1u << max(i, k));
            } else {
                keep_apart(d, i, k);
            }
        }
    }
    if (!free)
        d.parting = kPartTime;
}

/* One step for the parts which wait to collide again. */
void part_ways(Doll& d) {
    // The last tick of this window has already re-enabled every pair.
    if (d.parting < 0.0f)
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    bool push = d.parting > 0.0f && d.ragdoll->IsActive();
    d.parting -= kStep;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        for (int k = i + 1; d.apart[i] && k < RAGDOLL_PARTS; k++) {
            if (!(d.apart[i] & (1u << k)))
                continue;
            Vec3 from;
            float depth = overlap(d, i, k, from);
            if (depth < kTouching || d.parting < 0.0f) {
                d.filter->EnableCollision(d.group_of[i], d.group_of[k]);
                d.apart[i] &= ~(1u << k);
                /* Jolt keeps what it found for a pair which has not moved. */
                bi.InvalidateContactCache(d.body[i]);
                if (depth >= kTouching)
                    bi.ActivateBody(d.body[i]);
                continue;
            }
            if (!push)
                continue;
            Vec3 way = from.NormalizedOr(Vec3(bi.GetCenterOfMassPosition(d.body[i])
                - bi.GetCenterOfMassPosition(d.body[k])).NormalizedOr(Vec3::sAxisY()));
            /* An arm sunk to the middle of the trunk has no nearest way out of
               it. It leaves by its own side, which the ground does not close. */
            if (i == kTorso && is_arm(k) && d.shoulders && depth > 0.5f * (kRadius[i] + kRadius[k]))
                way = -(bi.GetRotation(d.body[kTorso]) * d.way_out[k >= kUpArmL]);
            Vec3 a = bi.GetLinearVelocity(d.body[i]), b = bi.GetLinearVelocity(d.body[k]);
            float more = min(depth * 8.0f, kPartSpeed) - (a - b).Dot(way);
            if (more <= 0.0f)
                continue;
            /* The lighter one gives way the more. */
            float share = kMass[k] / (kMass[i] + kMass[k]);
            bi.SetLinearVelocity(d.body[i], a + way * (more * share));
            bi.SetLinearVelocity(d.body[k], b - way * (more * (1.0f - share)));
        }
    }
}

/* Where a flung arm should go: as far from where it lies as the shoulder lets
   it, upwards rather than into the ground, and not through the chest, which is
   the other way from `out`. */
Vec3 reach(Vec3Arg rest, Vec3Arg along, Vec3Arg out) {
    Vec3 side = rest.GetNormalizedPerpendicular(), other = rest.Cross(side);
    float turn = chance() * JPH_PI, best = -10.0f;
    Vec3 to = rest;
    for (int i = 0; i < 8; i++) {
        float t = turn + i * 0.25f * JPH_PI;
        Vec3 c = rest * Cos(kArmReach) + (side * Cos(t) + other * Sin(t)) * Sin(kArmReach);
        Vec3 halfway = (along + c).NormalizedOr(out);
        float score = min(ACos(Clamp(along.Dot(c), -1.0f, 1.0f)), kArmFarEnough) + c.GetY()
            + 2.0f * min(halfway.Dot(out), 0.0f);
        if (score > best) {
            best = score;
            to = c;
        }
    }
    return to;
}

/* A body thrown off the ground flings its limbs about: the arms rise and
   spread, the legs part, elbows and knees work. `strength` is 0..1. */
void flail(Doll& d, float strength) {
    static const struct { int root, other; float rate; } kLimb[] = {
        { kUpArmR, kUpArmL, kArmSwing }, { kUpArmL, kUpArmR, kArmSwing },
        { kUpLegR, kUpLegL, kLegSwing }, { kUpLegL, kUpLegR, kLegSwing }
    };
    if (strength <= 0.0f)
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    free_arms(d, true);
    d.loose = kArmsFree;
    for (const auto& limb : kLimb) {
        int middle = limb.root + 1, end = limb.root + 2;
        if (d.body[limb.root].IsInvalid() || d.body[middle].IsInvalid() || d.body[limb.other].IsInvalid())
            continue;
        /* A body's origin is the joint it hangs on: shoulder, hip, elbow, knee. */
        Vec3 pivot = Vec3(bi.GetPosition(d.body[limb.root]));
        Vec3 along = (Vec3(bi.GetCenterOfMassPosition(d.body[middle])) - pivot).NormalizedOr(Vec3::sAxisY());
        Vec3 out = (pivot - Vec3(bi.GetPosition(d.body[limb.other]))).NormalizedOr(Vec3::sZero());
        Vec3 up(0.0f, 0.7f + 0.3f * chance(), 0.0f);
        Vec3 spread = (out + up).NormalizedOr(Vec3::sAxisY());
        Vec3 to = spread;
        if (limb.root == kUpArmR || limb.root == kUpArmL) {
            Vec3 rest = bi.GetRotation(d.body[kTorso]) * d.arm_rest[limb.root == kUpArmL];
            to = reach(rest.NormalizedOr(spread), along, out);
        }
        Vec3 axis = along.Cross(to).NormalizedOr(along.GetNormalizedPerpendicular());
        /* A folded arm loses more of its swing to joint friction. Keep
           the same peak, but allow a smaller random loss on a toss. */
        bool tossed_arm = !d.down && is_arm(limb.root);
        float variation = tossed_arm ? 0.1f : 0.2f;
        float rate = limb.rate * strength * ((1.0f - variation) + variation * chance());
        swing(d, limb.root, end, pivot, axis * rate);
        Vec3 joint = Vec3(bi.GetPosition(d.body[middle]));
        Vec3 bend(chance(), chance(), chance());
        if (tossed_arm) {
            /* An elbow can only turn about its hinge. Other components
               would feed straight back into the shoulder. */
            Vec3 hinge = bi.GetRotation(d.body[limb.root]) * d.joint[middle].axis;
            bend = hinge * bend.Dot(hinge);
        }
        swing(d, middle, end, joint, bend * (rate * 0.5f));
    }
}

/* Mass-weighted speed of the whole body, including only the parts present
   on this skeleton. Diagnostics also need the fastest part. */
float vertical_speed(const Doll& d, float* fastest = nullptr) {
    BodyInterface& bi = g_world->GetBodyInterface();
    float momentum = 0.0f, mass = 0.0f;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Vec3 velocity = bi.GetLinearVelocity(d.body[i]);
        momentum += kMass[i] * velocity.GetY();
        if (fastest)
            *fastest = max(*fastest, velocity.Length());
        mass += kMass[i];
    }
    return mass > 0.0f ? momentum / mass : 0.0f;
}

/* The scatter in the blast and the swinging limbs can add up to a second
   lift. Take only the surplus off every part together, preserving their
   relative velocities, spin and sideways motion. */
void toss_body(Doll& d, Vec3Arg up) {
    float limit = max(up.GetY(), vertical_speed(d));
    apply_blow(d, up, kTossTumble);
    flail(d, Clamp((up.GetY() - kFlailFrom) / (kFlailFull - kFlailFrom), 0.0f, 1.0f));
    float excess = vertical_speed(d) - limit;
    if (excess <= 0.0f)
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    Vec3 correction(0.0f, excess, 0.0f);
    for (BodyID id : d.body)
        if (!id.IsInvalid())
            bi.SetLinearVelocity(id, bi.GetLinearVelocity(id) - correction);
}

/* The game's own animation still moves the dead man: note the pose and how fast
   every bone goes, for the bodies to carry on from. */
void watch_animation(Doll& d, const float placement[12]) {
    Mat44 world[RAG_MAX_NODES];
    for (int n = 0; n < d.skel.count; n++) {
        float m[12];
        game_read_local(d.skel.node[n], m);
        d.frozen[n] = load(m);
    }
    if (d.sampled && d.since < 0.008f)
        return;
    frozen_world(d, load(placement), world);
    sample_motion(d, world, d.sampled ? d.since : -1, kFlySpeed);
    d.sampled = true;
    d.since = 0.0f;
}

// Both the live and dead rigs share the same masses, pivot frames and
// anatomical joint limits. The live rig has its own integration clock.
int assemble(Doll& d, const Mat44* world, Mat44Arg top, PhysicsSystem& system, bool driven, float drag) {
    Vec3 origin[RAGDOLL_PARTS + 2];
    Mat44 rest[RAGDOLL_PARTS];
    int joint_of[RAGDOLL_PARTS];
    int order[RAGDOLL_PARTS];
    int count = 0;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        int node = d.skel.part[i];
        origin[i] = node >= 0 ? world[node].GetTranslation() : Vec3::sZero();
        joint_of[i] = -1;
    }
    for (int t = 0; t < 2; t++)
        origin[RAGDOLL_PARTS + t] = d.skel.toe[t] >= 0 ? world[d.skel.toe[t]].GetTranslation() : Vec3::sZero();

    Vec3 hips = (origin[kUpLegR] + origin[kUpLegL]) * 0.5f;
    Vec3 pelvis_up = (origin[kTorso] - hips).NormalizedOr(Vec3::sAxisY());
    Vec3 torso_up = (origin[kHead] - origin[kTorso]).NormalizedOr(pelvis_up);
    Vec3 right = (origin[kUpLegR] - origin[kUpLegL]).NormalizedOr(top.GetAxisX());
    Vec3 forward = right.Cross(pelvis_up).NormalizedOr(top.GetAxisZ());
    Vec3 chest_right = (origin[kUpArmR] - origin[kUpArmL]).NormalizedOr(right);
    Vec3 chest_forward = chest_right.Cross(torso_up).NormalizedOr(forward);
    Mat44 hips_frame = frame_of(right, pelvis_up);
    Mat44 chest_frame = frame_of(chest_right, torso_up);
    d.shoulders = d.skel.part[kUpArmR] >= 0 && d.skel.part[kUpArmL] >= 0 && d.skel.part[kTorso] >= 0;

    Ref<Skeleton> skeleton = new Skeleton();
    Ref<RagdollSettings> settings = new RagdollSettings();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.skel.part[i] < 0 || (kBoneParent[i] >= 0 && joint_of[kBoneParent[i]] < 0))
            continue;
        joint_of[i] = count;
        order[count++] = i;
        skeleton->AddJoint(kBoneName[i], kBoneParent[i] >= 0 ? joint_of[kBoneParent[i]] : -1);
    }
    settings->mSkeleton = skeleton;
    settings->mParts.resize(count);

    for (int k = 0; k < count; k++) {
        int i = order[k];
        int node = d.skel.part[i];
        int parent = kBoneParent[i];
        RagdollSettings::Part& part = settings->mParts[k];
        Quat q = rotation_of(world[node]);
        Mat44 body = Mat44::sRotationTranslation(q, origin[i]);
        Mat44 inverse = body.InversedRotationTranslation();
        rest[k] = body;
        d.offset[i] = inverse * world[node];

        Vec3 a = origin[i];
        Vec3 b = i == kPelvis ? origin[i] : segment_end(d, i, origin, forward);
        if (i == kPelvis) {
            a = origin[kUpLegL] + pelvis_up * 0.05f;
            b = origin[kUpLegR] + pelvis_up * 0.05f;
        }
        // The head's capsule would have only 2 cm between its poles.
        // A sphere keeps a single contact even when the head rolls upright.
        RefConst<Shape> shape;
        if (i == kHead && !driven)
            shape = new RotatedTranslatedShape(inverse * ((a + b) * 0.5f),
                Quat::sIdentity(), new SphereShape(kRadius[i]));
        else
            shape = capsule(a, b, kRadius[i], inverse);
        if (d.reaction.active && (i == kFootR || i == kFootL))
            shape = reaction_sole(d.reaction, i, a, b, inverse, forward, right);
        part.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
        part.mMassPropertiesOverride.mMass = kMass[i];
        if (i == kTorso && d.shoulders) {
            Vec3 left = origin[kUpArmL] + chest_right * kShoulderInset;
            Vec3 right_end = origin[kUpArmR] - chest_right * kShoulderInset;
            for (int k = 0; k < 2; k++)
                d.way_out[k] = inverse.Multiply3x3(((k ? -chest_right : chest_right) + chest_forward * 0.5f).Normalized());
            d.shoulder_a = inverse * left;
            d.shoulder_b = inverse * right_end;
            StaticCompoundShapeSettings both;
            both.SetEmbedded();
            both.AddShape(Vec3::sZero(), Quat::sIdentity(), shape.GetPtr());
            both.AddShape(Vec3::sZero(), Quat::sIdentity(),
                capsule(left, right_end, kShoulderRadius, inverse).GetPtr());
            /* The shoulders only take up room: the trunk weighs and turns as
               its own capsule does. */
            MassProperties own = shape->GetMassProperties();
            own.ScaleToMass(kMass[i]);
            Vec3 middle = shape->GetCenterOfMass();
            shape = both.Create().Get();
            shape = new OffsetCenterOfMassShape(shape, middle - shape->GetCenterOfMass());
            part.mOverrideMassProperties = EOverrideMassProperties::MassAndInertiaProvided;
            part.mMassPropertiesOverride = own;
        }
        part.SetShape(shape);
        d.axis_a[i] = inverse * a;
        d.axis_b[i] = inverse * b;
        part.mPosition = RVec3(origin[i]);
        part.mRotation = q;
        part.mMotionType = EMotionType::Dynamic;
        part.mMotionQuality = driven && !d.cab.key ? EMotionQuality::Discrete : EMotionQuality::LinearCast;
        part.mObjectLayer = d.layer | kMove;
        part.mFriction = d.reaction.active && (i == kFootR || i == kFootL) ? 1.15f : 0.8f;
        part.mRestitution = 0.0f;
        part.mLinearDamping = driven ? drag : 0.05f;
        part.mAngularDamping = driven ? 3.0f : 0.20f;
        part.mAllowSleeping = !driven;
        part.mMaxLinearVelocity = top_speed(i);
        part.mMaxAngularVelocity = 12.0f;

        Joint& j = d.joint[i];
        j = Joint();
        j.parent = parent;
        if (parent < 0)
            continue;
        Mat44 parent_body = rest[joint_of[parent]];
        Mat44 parent_inverse = parent_body.InversedRotationTranslation();
        Vec3 now = (b - a).NormalizedOr(Vec3::sAxisY());
        Vec3 pivot = origin[i];
        j.anchor = parent_inverse * pivot;

        float friction = i == kTorso ? 6.0f
            : i == kUpArmR || i == kUpArmL ? kShoulderFriction
            : i == kLoLegR || i == kLoLegL ? 1.5f : 3.0f;
        if (i == kLoArmR || i == kLoArmL || i == kLoLegR || i == kLoLegL) {
            const Bend& bend = i == kLoLegR || i == kLoLegL ? kKnee : i == kLoArmR ? kElbowR : kElbowL;
            j.swing = DegreesToRadians(bend.most);
            Vec3 upper = (origin[i] - origin[parent]).NormalizedOr(now);
            Vec3 bone_axis = rotation_of(world[d.skel.part[parent]])
                * Vec3(bend.axis[0], bend.axis[1], bend.axis[2]).Normalized();
            Vec3 axis;
            part.mToParent = hinge(pivot, upper, now, bone_axis, bend, j, friction, axis);
            j.hinge = 1;
            j.axis = parent_inverse.Multiply3x3(axis);
            j.upper = parent_inverse.Multiply3x3(upper);
            j.lower = inverse.Multiply3x3(now);
            continue;
        }
        const Anatomy& a_ = kAnatomy[i];
        Mat44 above = i == kTorso || i == kUpLegR || i == kUpLegL ? hips_frame : chest_frame;
        if (i == kHandR || i == kHandL || i == kFootR || i == kFootL)
            above = Mat44::sRotation(rotation_of(world[d.skel.part[parent]]));
        Vec3 middle = above.Multiply3x3(Vec3(a_.middle[0], a_.middle[1], a_.middle[2])).Normalized();
        Vec3 toward = above.Multiply3x3(Vec3(a_.toward[0], a_.toward[1], a_.toward[2]));
        toward = (toward - middle * toward.Dot(middle)).NormalizedOr(middle.GetNormalizedPerpendicular());
        Vec3 along = q * Vec3(a_.along[0], a_.along[1], a_.along[2]);
        if (along.IsNearZero())
            along = i == kTorso ? torso_up : now;
        along = along.Normalized();
        Vec3 roll = q * Vec3(a_.roll[0], a_.roll[1], a_.roll[2]);
        roll = (roll - along * roll.Dot(along)).NormalizedOr(along.GetNormalizedPerpendicular());
        j.frame1 = rotation_of(parent_body).Conjugated() * basis(middle, toward);
        j.frame2 = q.Conjugated() * basis(along, roll);
        j.swing = DegreesToRadians(a_.swing);
        j.side = DegreesToRadians(a_.side);
        j.twist = DegreesToRadians(a_.twist);
        part.mToParent = swing_twist(pivot, middle, toward, along, roll, j, friction);
        if (i == kUpArmR || i == kUpArmL) {
            /* Where a tossed arm swings around, not a limit. */
            Vec3 out = i == kUpArmR ? chest_right : -chest_right;
            d.arm_rest[i == kUpArmL] = parent_inverse.Multiply3x3(
                (out * 0.5f - torso_up + chest_forward * 0.3f).Normalized());
        }
    }
    /* Stabilize() raises the inertia of parent parts, which keeps the joints together. It also evens
       out the masses of neighbours (a 4 kg hand, an 8 kg torso), which robs a torso hit of two thirds
       of its momentum, so the real masses go back afterwards. */
    settings->Stabilize();
    for (int k = 0; k < count; k++) {
        MassProperties& m = settings->mParts[k].mMassPropertiesOverride;
        float ratio = kMass[order[k]] / m.mMass;
        m.mMass = kMass[order[k]];
        m.mInertia *= ratio;
        m.mInertia.SetColumn4(3, Vec4(0, 0, 0, 1));
    }
    /* A live animation can cross its own limbs while aiming. Don't let
       contacts inside that pose inject a second impulse. */
    Ref<GroupFilterTable> filter = new GroupFilterTable(count);
    for (int k = 0; k < count; k++) {
        int parent = kBoneParent[order[k]];
        if (driven) {
            for (int j = 0; j < k; ++j)
                filter->DisableCollision(k, j);
        } else if (parent >= 0)
            filter->DisableCollision(k, joint_of[parent]);
        settings->mParts[k].mCollisionGroup.SetSubGroupID(k);
        settings->mParts[k].mCollisionGroup.SetGroupFilter(filter);
    }
    d.filter = filter;
    d.loose = 0.0f;
    d.parting = kPartTime;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        d.group_of[i] = joint_of[i];
        d.apart[i] = 0;
    }

    d.ragdoll = settings->CreateRagdoll(g_group++, d.born, &system);
    if (d.ragdoll == nullptr)
        return 0;
    d.ragdoll->AddToPhysicsSystem(EActivation::Activate);
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        d.body[i] = joint_of[i] >= 0 ? d.ragdoll->GetBodyID(joint_of[i]) : BodyID();
        d.constraint[i] = nullptr;
    }
    for (size_t c = 0; c < d.ragdoll->GetConstraintCount(); c++) {
        TwoBodyConstraint* constraint = d.ragdoll->GetConstraint(int(c));
        for (int i = 0; i < RAGDOLL_PARTS; i++)
            if (!d.body[i].IsInvalid() && constraint->GetBody2()->GetID() == d.body[i])
                d.constraint[i] = constraint;
    }
    return count;
}

#include "cab_physics.inl"

bool build(Doll& d, const float placement[12]) {
    Mat44 world[RAG_MAX_NODES];
    Mat44 top = load(placement);
    frozen_world(d, top, world);
    int count = assemble(d, world, top, *g_world, false, 0.05f);
    if (!count)
        return false;
    Vec3 origin[RAGDOLL_PARTS];
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        origin[i] = d.skel.part[i] >= 0 ? world[d.skel.part[i]].GetTranslation() : Vec3::sZero();
    d.ease = kEase;
    // keep_apart only changes collision filtering during this pass.
    Mat44 initial[RAGDOLL_PARTS];
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        if (!d.body[i].IsInvalid())
            initial[i] = body_matrix(d.body[i]);
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        for (int k = i + 1; k < RAGDOLL_PARTS; k++) {
            Vec3 from;
            if (!d.body[i].IsInvalid() && !d.body[k].IsInvalid() && !joined(i, k) && overlap(d, i, k, from, initial) > kTouching)
                keep_apart(d, i, k);
        }
    }
    for (int n = 0; n < d.skel.count; n++)
        d.part_of_node[n] = -1;
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        if (!d.body[i].IsInvalid())
            d.part_of_node[d.skel.part[i]] = i;
    remember(d);

    d.last = d.over = origin[kPelvis];
    d.lost = 0;
    if (d.cab.key) {
        if (!d.cab.openDeck && !restrain_driver(d))
            return false;
    } else if (d.floor.IsInvalid())
        add_floor(d, origin[kPelvis]);
    d.built = true;

    /* The untouched ragdoll must reproduce the frozen pose exactly. */
    Mat44 desired[RAGDOLL_PARTS];
    Mat44 posed[RAG_MAX_NODES];
    for (int i = 0; i < RAGDOLL_PARTS; i++)
        if (!d.body[i].IsInvalid())
            desired[i] = body_matrix(d.body[i]) * d.offset[i];
    d.identity_mm = d.identity_deg = 0.0f;
    pose(d, top, desired, false, posed, &d.identity_mm, &d.identity_deg);
    game_log("rag %p built parts %d/%d nodes %d at %.2f %.2f %.2f identity %.2f mm %.3f deg",
        d.character, count, RAGDOLL_PARTS, d.skel.count,
        origin[kPelvis].GetX(), origin[kPelvis].GetY(), origin[kPelvis].GetZ(),
        d.identity_mm, d.identity_deg);

    if (d.sampled) {
        BodyInterface& bi = g_world->GetBodyInterface();
        for (int i = 0; i < RAGDOLL_PARTS; i++) {
            if (d.body[i].IsInvalid())
                continue;
            Vec3 arm = Vec3(bi.GetCenterOfMassPosition(d.body[i])) - origin[i];
            bi.SetLinearAndAngularVelocity(d.body[i], (d.flying[i] + d.turning[i].Cross(arm)) * d.carry,
                d.turning[i] * d.carry);
        }
        game_log("rag %p leaves its animation at %.1f m/s, thrown at %.1f", d.character,
            d.flying[kPelvis].Length(), d.blow.Length());
    }
    for (int i = 0; i < d.pending_count; i++)
        apply_hit(d, d.pending[i]);
    d.pending_count = 0;
    float spent = (d.played - d.blow_at - kBlowFresh) / (kBlowSpent - kBlowFresh);
    apply_blow(d, d.blow * (1.0f - Clamp(spent, 0.0f, 1.0f)));
    d.blow = Vec3::sZero();
    for (Man& man : g_man)
        if (man.top)
            let_pass(man, d);
    return true;
}

#include "reaction_arms.inl"
void reach_support(Doll& d, Quat* goal, int held);
void start_protection(Doll& d);
void reset_support(Doll& d) { d.support = Support(); }
#include "reaction_balance.inl"
#include "reaction_support.inl"

void measure(const Doll& d, RagdollState& s, bool detailed = true) {
    BodyInterface& bi = g_world->GetBodyInterface();
    bool first = true;
    s = RagdollState();
    s.built = d.built;
    s.support_hand = d.support.hand;
    s.support_touch = d.support.touching();
    s.protecting = d.support.protecting;
    s.identity_mm = d.identity_mm;
    s.identity_deg = d.identity_deg;
    if (!d.built)
        return;
    s.awake = d.ragdoll->IsActive();
    s.vertical_speed = vertical_speed(d, &s.max_speed);
    s.lowest = 1.0e6f;
    for (float& bound : s.bounds_min)
        bound = FLT_MAX;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Mat44 body = body_matrix(d.body[i]);
        Vec3 center(bi.GetCenterOfMassPosition(d.body[i]));
        s.lowest = min(s.lowest, center.GetY() - d.floor_y);
        if (detailed) {
            Vec3 edge = read_part(d.body[i])->GetWorldSpaceBounds().mMin;
            for (int axis = 0; axis < 3; ++axis)
                s.bounds_min[axis] = min(s.bounds_min[axis], edge[axis]);
        }
        if (detailed && d.cab.key) {
            Vec3 local = d.cab.turn.Conjugated() * (center - d.cab.current);
            for (int axis = 0; axis < 3; ++axis)
                s.cab_local[i][axis] = local[axis];
        }
        for (int k = i + 1; detailed && k < RAGDOLL_PARTS; k++) {
            if (d.body[k].IsInvalid() || joined(i, k))
                continue;
            Vec3 from;
            float depth = overlap(d, i, k, from);
            if (depth > s.depth) {
                s.depth = depth;
                s.deep[0] = i;
                s.deep[1] = k;
            }
        }
        const Joint& j = d.joint[i];
        if (j.parent < 0)
            continue;
        Mat44 parent = body_matrix(d.body[j.parent]);
        s.max_gap = max(s.max_gap, (parent * j.anchor - body.GetTranslation()).Length());
        float over = detailed ? over_limit(j, parent, body) : 0;
        if (over > s.over_limit) {
            s.over_limit = over;
            s.over_part = i;
        }
        if (!j.hinge)
            continue;
        Vec3 axis = parent.Multiply3x3(j.axis);
        Vec3 upper = parent.Multiply3x3(j.upper);
        Vec3 lower = body.Multiply3x3(j.lower);
        upper = (upper - axis * upper.Dot(axis)).NormalizedOr(upper);
        lower = (lower - axis * lower.Dot(axis)).NormalizedOr(lower);
        float flex = RadiansToDegrees(ATan2(upper.Cross(lower).Dot(axis), upper.Dot(lower)));
        s.min_flex = first ? flex : min(s.min_flex, flex);
        s.max_flex = first ? flex : max(s.max_flex, flex);
        first = false;
    }
    Vec3 pelvis = body_matrix(d.body[kPelvis]).GetTranslation();
    s.pelvis[0] = pelvis.GetX();
    s.pelvis[1] = pelvis.GetY();
    s.pelvis[2] = pelvis.GetZ();
}

} // namespace

namespace active {
namespace {
// The controller already carries the falling and sliding frame of reference.
// Simulate the relative motion caused by contact alone. This system is never
// stepped inside the corpse update, so both can reuse the same scratch space.
PhysicsSystem* system = nullptr;
Doll rig;
Vec3 direction = Vec3::sZero();
float mass = 0, elapsed = 0, distance = 0;
Quat target[RAGDOLL_PARTS];

void motors(const Pose& pose) {
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        target[i] = rotation_of(pose.world[i]);
        if (i == kPelvis)
            continue;
        Quat local = target[kBoneParent[i]].Conjugated() * target[i];
        if (rig.joint[i].hinge)
            static_cast<HingeConstraint*>(rig.constraint[i])->SetTargetOrientationBS(local);
        else
            static_cast<SwingTwistConstraint*>(rig.constraint[i])->SetTargetOrientationBS(local);
    }
}

float outward_speed() {
    Vec3 momentum = Vec3::sZero();
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        momentum += system->GetBodyInterface().GetLinearVelocity(rig.body[i]) * kMass[i];
    return momentum.Dot(direction) / mass;
}
} // namespace

bool running() {
    return rig.ragdoll != nullptr;
}

void stop() {
    if (!running())
        return;
    game_log("active ragdoll end t %.3f travel %.4f", elapsed, distance);
    rig.ragdoll->RemoveFromPhysicsSystem();
    rig.ragdoll = nullptr;
    rig.filter = nullptr;
}

bool start(const Pose& pose, int struck, Vec3Arg point, Vec3Arg normal, float speed, float drag) {
    stop();
    // dive_animation chose the mode at takeoff. Pausing before contact
    // must not change how an already airborne dive hits the wall.
    if (!(speed > 0) || struck >= RAGDOLL_PARTS)
        return false;
    ensure_world();
    if (!system) {
        system = new PhysicsSystem();
        system->Init(32, 0, 256, 128, *g_broad, g_vs_broad, g_vs_layer);
        system->SetGravity(Vec3::sZero());
        PhysicsSettings settings = g_world->GetPhysicsSettings();
        settings.mNumVelocitySteps = 24;
        system->SetPhysicsSettings(settings);
    }
    mass = elapsed = distance = 0;
    direction = normal;
    rig.skel.toe[0] = rig.skel.toe[1] = -1;
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        rig.skel.part[i] = i;
        mass += kMass[i];
    }
    if (assemble(rig, pose.world, pose.world[kPelvis], *system, true, drag) != RAGDOLL_PARTS) {
        stop();
        return false;
    }
    for (int i = 1; i < RAGDOLL_PARTS; ++i) {
        if (!rig.constraint[i]) {
            stop();
            return false;
        }
        bool arm = i >= kUpArmR && i <= kHandL;
        MotorSettings motor(arm ? 7.5f : 4.0f, 0.95f);
        motor.SetTorqueLimit(i == kTorso ? 210.0f : arm ? 55.0f : 105.0f);
        if (rig.joint[i].hinge) {
            auto* c = static_cast<HingeConstraint*>(rig.constraint[i]);
            c->GetMotorSettings() = motor;
            c->SetMotorState(EMotorState::Position);
        } else {
            auto* c = static_cast<SwingTwistConstraint*>(rig.constraint[i]);
            c->GetSwingMotorSettings() = c->GetTwistMotorSettings() = motor;
            c->SetSwingMotorState(EMotorState::Position);
            c->SetTwistMotorState(EMotorState::Position);
        }
    }
    motors(pose);
    BodyInterface& bi = system->GetBodyInterface();
    // A hit on the controller shell has no bone name. Use the closest
    // physical segment to its contact point.
    if (struck < 0) {
        float nearest = FLT_MAX;
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            float gap = (Vec3(bi.GetCenterOfMassPosition(rig.body[i])) - point).Length() - kRadius[i];
            if (gap < nearest) {
                nearest = gap;
                struck = i;
            }
        }
    }
    if (struck < 0) {
        stop();
        return false;
    }
    // Apply the impulse at the struck part. A light hand cannot absorb the
    // whole blow in a single substep. Pass the excess up its own chain.
    float remaining = mass * speed;
    for (int i = struck; i >= 0 && remaining > 0; i = kBoneParent[i]) {
        float amount = min(remaining, 9.0f * kMass[i]);
        Vec3 center(bi.GetCenterOfMassPosition(rig.body[i]));
        Vec3 lever = point - center;
        float arm = min(lever.Length(), i == struck ? kRadius[i] : 0.04f);
        bi.AddImpulse(rig.body[i], direction * amount, RVec3(center + lever.NormalizedOr(Vec3::sZero()) * arm));
        remaining -= amount;
    }
    // At high speed a pelvis or leg hit can exhaust its chain. Distribute
    // the remaining linear impulse over the whole mass without extra torque.
    if (remaining > 0) {
        for (int i = 0; i < RAGDOLL_PARTS; ++i)
            bi.AddImpulse(rig.body[i], direction * (remaining * kMass[i] / mass));
    }
    game_log("active ragdoll start parts %d motors %d hit %s impulse %.2f Ns speed %.3f",
        RAGDOLL_PARTS, RAGDOLL_PARTS - 1, kBoneName[struck], mass * speed, outward_speed());
    return true;
}

Motion step(float seconds) {
    Motion out;
    if (!running())
        return out;
    Timed timed(STAT_PHYSICS);
    BodyInterface& bi = system->GetBodyInterface();
    BodyID pelvis = rig.body[kPelvis];
    int steps = max(1, int(std::ceil(seconds * 120.0f)));
    float dt = seconds / steps;
    for (int k = 0; k < steps && dt > 1.0e-6f; ++k) {
        // Joint motors only set relative orientations. Stabilise absolute
        // pitch and roll with a bounded restoring torque at the pelvis.
        Quat error = (target[kPelvis] * bi.GetRotation(pelvis).Conjugated()).EnsureWPositive();
        Vec3 torque = error.GetXYZ() * 650.0f - bi.GetAngularVelocity(pelvis) * 32.0f;
        bi.AddTorque(pelvis, torque.NormalizedOr(Vec3::sZero()) * min(torque.Length(), 165.0f));
        if (system->Update(dt, 1, g_temp, g_jobs) != EPhysicsUpdateError::None) {
            game_log("active ragdoll solver failed");
            stop();
            return {};
        }
        out.speed = outward_speed();
        if (!(out.speed >= -0.02f && out.speed < 10.0f)) {
            game_log("active ragdoll invalid velocity %.3f", out.speed);
            stop();
            return {};
        }
        out.travel += max(0.0f, out.speed) * dt;
    }
    elapsed += seconds;
    distance += out.travel;
    out.speed = max(0.0f, outward_speed());
    out.chest = (bi.GetRotation(rig.body[kTorso]) * target[kTorso].Conjugated()).Normalized().EnsureWPositive();
    return out;
}

Vec3 drive(const Pose& pose, Quat delta[RAGDOLL_PARTS]) {
    motors(pose);
    Quat actual[RAGDOLL_PARTS];
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        actual[i] = system->GetBodyInterface().GetRotation(rig.body[i]);
        int parent = kBoneParent[i];
        Quat physical = parent < 0 ? actual[i] : actual[parent].Conjugated() * actual[i];
        Quat wanted = parent < 0 ? target[i] : target[parent].Conjugated() * target[i];
        delta[i] = (physical * wanted.Conjugated()).Normalized().EnsureWPositive();
    }
    return (rig.axis_a[kPelvis] + rig.axis_b[kPelvis]) * 0.5f;
}
} // namespace active

extern "C" void ragdoll_rise_animation(void* player, int lower) {
    if (lower < 0)
        return; // the upper track changed independently
    load_getups();
    RiseCapture& c = g_capture;
    int id = lower % 70;
    bool getup = id >= 34 && id <= 37 && lower <= 247;
    bool dodge = jump_kind(lower) == JumpShootDodge;
    DodgeStance& stance = g_dodgeStance;
    if (player != stance.player || (!dodge && !getup))
        stance.player = nullptr;
    // Called before the engine starts the lower track. Re-selecting a
    // direction during the same dive must not replace the standing pose.
    if (dodge && player && !stance.player && config_any_blast(1) &&
        !game_is_dead(player) && game_skeleton(player, &stance.skel)) {
        stance.player = player;
        for (int n = 0; n < stance.skel.count; ++n) {
            float m[12];
            game_read_local(stance.skel.node[n], m);
            stance.local[n] = load(m);
        }
    }
    if (c.player && c.player == player && c.clip.id == id)
        return;
    if (c.player && c.player == player && c.clip.count >= 5 && !game_is_dead(player)) {
        const RiseClip& clip = c.clip;
        float low = clip.frame[0].hips.GetY(), high = clip.frame[clip.count - 1].hips.GetY();
        // The game can switch to running or aiming mid-extension.
        // The last get-up key then has hips at 0.53..0.67 m. Keep the
        // push and blend the remaining extension into the actor's pose.
        bool complete = low < 0.65f && high - low > 0.25f &&
            ((clip.duration() >= 0.14f && high > 0.68f) || (clip.duration() >= 0.40f && high > 0.44f));
        game_log("knock rise capture %d %s frames %d span %.3f hips %.3f..%.3f face %.2f side %.2f",
            clip.id, complete ? "ready" : "incomplete", clip.count, clip.duration(), low, high,
            clip.face.GetY(), clip.across.GetY());
        if (complete)
            g_rises[clip.id - 34] = clip;
    }
    c.player = nullptr;
    // Four landing directions in each of the player's weapon sets.
    if (!getup || g_rises[id - 34].count ||
        !player || game_is_dead(player) || !game_skeleton(player, &c.skel))
        return;
    c.player = player;
    c.age = 0;
    c.clip.id = id;
    c.clip.count = 0;
    c.clip.quality = FLT_MAX;
    c.clip.brace = 0;
    game_log("knock rise observing %d", lower);
}

extern "C" void ragdoll_record_rise(void* top) {
    RiseCapture& c = g_capture;
    const GameSkeleton& s = c.skel;
    if (!c.player || s.top != top)
        return;
    RiseClip& clip = c.clip;
    if (game_player() != c.player || ragdoll_downed(c.player) || game_is_dead(c.player) ||
        !game_skeleton_matches(c.player, &s)) {
        c.player = nullptr;
        return;
    }
    if (!clip.count)
        c.age = 0;
    else if (c.age - clip.duration() < 1.0f / 60.0f)
        return;
    if (clip.count >= (int)std::size(clip.frame) || (clip.count && c.age - clip.duration() > 0.125f)) {
        c.player = nullptr;
        return;
    }
    Mat44 model[RAG_MAX_NODES];
    for (int n = 0; n < s.count; ++n) {
        float m[12];
        game_read_local(s.node[n], m);
        model[n] = n ? model[s.parent[n]] * load(m) : load(m);
    }
    if (!append_rise(clip, model, s.part, c.age))
        c.player = nullptr;
}

namespace { void forget_doors(); void forget_misses(); }

extern "C" void ragdoll_drop_all(void) {
    forget_doors();
    for (auto& entry : g_meshCache)
        entry = LevelMesh();
    g_meshFirst = g_meshCount = g_meshTriangles = 0;
    forget_reactions();
    forget_misses();
    weapon_reset();
    ragdoll_camera_done();
    g_capture.player = nullptr;
    g_dodgeStance.player = nullptr;
    g_player_walk.known = false;
    for (Doll& d : g_doll)
        destroy(d);
    for (Man& man : g_man)
        remove_man(man);
}

extern "C" int ragdoll_has(void* character) {
    int slot = find(character);
    return slot >= 0 && !g_doll[slot].down;
}

extern "C" int ragdoll_owns_landing(void* character) {
    const int slot = find(character);
    if (slot < 0) return 0;
    const Doll& d = g_doll[slot];
    return d.built && !d.down && valid_owner(d);
}

static bool shadow_model(const Doll& d) {
    return d.live && !d.down && d.built && d.drawn && d.corpsePoseReady;
}

extern "C" int ragdoll_shadow_models(void** out, int capacity) {
    const bool any = !out && !capacity;
    if (!any && (!out || capacity <= 0)) return 0;
    int count = 0;
    for (const Doll& d : g_doll) {
        if (!shadow_model(d)) continue;
        if (any) return 1;
        out[count++] = d.skel.top;
        if (count == capacity) break;
    }
    return count;
}

extern "C" int ragdoll_has_corpse_pose(void) {
    return ragdoll_shadow_models(nullptr, 0);
}

extern "C" int ragdoll_restore_corpse_pose(void* character) {
    const int slot = find(character);
    if (slot < 0) return 0;
    const Doll& d = g_doll[slot];
    if (d.down || !d.built || !d.drawn || !d.corpsePoseReady || !valid_owner(d)) return 0;
    // The animation tick runs for sounds, equipment and scripts. Its
    // intermediate pose must not escape to the shadow or scene passes.
    // Leave the room-relative model root to the renderer.
    for (int n = 0; n < d.skel.count; ++n)
        game_write_local(d.skel.node[n], d.corpsePose[n]);
    game_invalidate(d.skel.top);
    return 1;
}

extern "C" int ragdoll_downed(void* character) {
    int slot = find(character);
    return slot >= 0 && g_doll[slot].down && !g_doll[slot].reaction.active && valid_owner(g_doll[slot]);
}

extern "C" int ragdoll_riding(void* character) {
    int slot = find(character);
    return slot >= 0 && (g_doll[slot].cab.key || !g_doll[slot].rider.floor.IsInvalid());
}

extern "C" int ragdoll_has_falls(void) {
    for (const Doll& d : g_doll)
        if (d.live && (d.down || d.reaction.active))
            return 1;
    return 0;
}

extern "C" int ragdoll_camera_target(void* player, float target[3]) {
    int slot = find(player);
    if (slot < 0)
        return 0;
    const Doll& d = g_doll[slot];
    if (!d.down || !d.drawn || !d.rise.player || !valid_owner(d))
        return 0;
    for (int i = 0; i < 3; ++i)
        target[i] = d.rise.focus[i];
    return 1;
}

extern "C" int ragdoll_camera_landed(void* player) {
    return player && g_cameraOwner == player && !g_cameraLevel.IsInvalid();
}

extern "C" void ragdoll_camera_done(void) {
    drop_body(g_cameraLevel);
    g_cameraOwner = nullptr;
}

// Keep the lens on the clear side of walls, including when a blast
// pushes the torso farther than the standing capsule can travel.
extern "C" int ragdoll_camera_clear(void* player, const float eye[3], float to[3]) {
    int slot = find(player);
    BodyID level;
    if (slot >= 0 && g_doll[slot].down && g_doll[slot].rise.player)
        level = g_doll[slot].level;
    else if (ragdoll_camera_landed(player))
        level = g_cameraLevel;
    if (level.IsInvalid())
        return 0;
    Vec3 start(eye[0], eye[1], eye[2]);
    Vec3 delta = Vec3(to[0], to[1], to[2]) - start;
    float length = delta.Length();
    if (!(length > 0.0001f && (length < 6.0f ||
        (delta.GetY() < -3.2f && length < RAG_LANDING_DROP + 3.0f))))
        return 0;
    SphereShape lens(0.10f);
    lens.SetEmbedded();
    RShapeCast sweep(&lens, Vec3::sReplicate(1), RMat44::sTranslation(start), delta);
    ShapeCastSettings settings;
    settings.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);
    ClosestHitCollisionCollector<CastShapeCollector> hit;
    level_for_cast(level).CastShape(sweep, settings, start, hit);
    if (hit.HadHit())
        delta *= max(0.0f, hit.mHit.mFraction - 0.025f / length);
    Vec3 result = start + delta;
    for (int i = 0; i < 3; ++i)
        to[i] = result[i];
    return 1;
}

// Keep native jump gravity running until the controller actually lands.
// The rendered model and camera are already following the Jolt simulation.
extern "C" int ragdoll_landing(void* player, const float controller[3]) {
    int slot = find(player);
    if (slot < 0)
        return 0;
    Doll& d = g_doll[slot];
    Rise& r = d.rise;
    if (!d.down || !r.player || !r.airborne)
        return 0;
    Vec3 feet(controller[0], controller[1] - 0.975f, controller[2]);
    if ((feet - r.feet).Length() < 5.0f) {
        r.feet.SetX(feet.GetX());
        r.feet.SetZ(feet.GetZ());
    }
    if (feet.GetY() <= d.floor_y + 0.01f || d.age >= kRiseAt + r.delay - 0.14f) {
        r.airborne = false;
        r.feet.SetY(feet.GetY());
        r.initialFeet.SetY(feet.GetY());
        game_log("knock player landing %p t %.3f floor gap %.3f", player, d.age, feet.GetY() - d.floor_y);
    }
    return r.airborne;
}

extern "C" int ragdoll_dodge_pending(void* player) {
    int slot = find(player);
    return slot >= 0 && g_doll[slot].down && g_doll[slot].rise.dodgePending;
}

extern "C" void ragdoll_dodge_progress(void* player, int clip) {
    int slot = find(player);
    if (slot < 0)
        return;
    Doll& d = g_doll[slot];
    Rise& r = d.rise;
    if (!d.down || !r.dodgePending)
        return;
    if (clip < 26 || clip > 37) {
        r.dodgePending = false;
        game_log("knock player shoot dodge finished %p", player);
    } else if (clip < 34 && !r.landed && !r.ready) {
        // A very early blast can leave most of the dive to play. The
        // native get-up (0.67 s) fits inside the physical one. Allow
        // time for it to start, but never wait forever on a custom clip.
        r.delay = max(r.delay, min(1.25f, d.age + 0.16f - kRiseAt));
    }
}

extern "C" void ragdoll_release_down(void) {
    // The next sample after a load or pause is a pose, not a sweep.
    forget_doors();
    forget_reactions();
    forget_misses();
    ragdoll_camera_done();
    g_capture.player = nullptr;
    g_dodgeStance.player = nullptr;
    for (Doll& d : g_doll)
        if (d.live && d.down)
            destroy(d);
}

static void release_brace(Doll& d) {
    end_protection(d);
    for (int i : {kLoLegR, kLoLegL, kLoArmR, kLoArmL})
        if (d.constraint[i])
            static_cast<HingeConstraint*>(d.constraint[i])->SetMotorState(EMotorState::Off);
}

static void interrupt_rise(Doll& d) {
    if (!d.drawn || d.rise.shownAt < 0)
        return; // still falling, the simulated bodies already have the correct momentum
    BodyInterface& bi = g_world->GetBodyInterface();
    float moved = (body_matrix(d.body[kPelvis]).GetTranslation() - d.sample[kPelvis].GetTranslation()).Length();
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        if (d.body[i].IsInvalid())
            continue;
        // The animation can carry non-uniform bone scale. Keep that
        // residual in the bone offset, outside Jolt's rigid transform.
        Quat rotation = rotation_of(d.sample[i]);
        Vec3 pivot = d.sample[i].GetTranslation();
        d.offset[i] = Mat44::sRotationTranslation(rotation, pivot).InversedRotationTranslation() * d.sample[i];
        bi.SetPositionAndRotation(d.body[i], pivot, rotation, EActivation::Activate);
        Vec3 arm = Vec3(bi.GetCenterOfMassPosition(d.body[i])) - d.sample[i].GetTranslation();
        bi.SetLinearAndAngularVelocity(d.body[i], d.flying[i] + d.turning[i].Cross(arm), d.turning[i]);
    }
    d.ragdoll->ResetWarmStart();
    d.last = body_matrix(d.body[kPelvis]).GetTranslation();
    if (over_floor(d, d.last))
        d.over = d.last;
    remember(d);
    game_log("knock interrupt %p rise %.3f pelvis shift %.3f speed %.3f", d.character,
        d.rise.shownAt, moved, d.flying[kPelvis].Length());
}

static int spawn_doll(void* character, float follow, bool down, bool reacting = false,
                      const float* contactPose = nullptr) {
    int slot = find(character);
    if (slot >= 0 && !game_skeleton_matches(character, &g_doll[slot].skel)) {
        destroy(g_doll[slot]);
        slot = -1;
    }
    if (slot >= 0) {
        if (down)
            return 0;
        // A real kill during a fall keeps the existing bodies and velocities.
        // No recovery and no second spawn at the standing pose.
        Doll& prior = g_doll[slot];
        if (prior.down && prior.reaction.active) {
            end_living_reaction(prior, follow);
            return 1;
        }
        if (prior.down) {
            release_brace(prior);
            interrupt_rise(prior);
            prior.down = false;
            game_log("knock transferred to death %p t %.3f", character, prior.age);
        }
        return 1;
    }
    for (int i = 0; i < kMaxDolls; i++) {
        if (!g_doll[i].live) {
            slot = i;
            break;
        }
        if (!g_doll[i].down && !g_doll[i].reaction.active && (!down || reacting) &&
            (slot < 0 || g_doll[i].born < g_doll[slot].born))
            slot = i;
    }
    if (slot < 0)
        return 0;
    ensure_world();
    g_world->SetGravity(Vec3(0.0f, -kGravity * config_gravity(), 0.0f));
    Doll& d = g_doll[slot];
    destroy(d);
    if (!game_skeleton(character, &d.skel)) {
        game_log("rag %p no skeleton", character);
        return 0;
    }
    /* A physical skeleton replaces this character's walking collider. */
    for (Man& man : g_man)
        if (man.top == d.skel.top)
            remove_man(man);
    for (int n = 0; n < d.skel.count; n++) {
        float m[12];
        game_read_local(d.skel.node[n], m);
        d.frozen[n] = load(m);
        game_node_name(d.skel.node[n], d.name[n], sizeof d.name[n]);
    }
    d.character = character;
    d.live = true;
    d.down = down;
    d.rise.dodgePending = false;
    d.reaction = Reaction();
    reset_support(d);
    if (reacting) {
        d.reaction.active = true;
        ++g_balancing;
        d.rise = Rise();
    }
    d.built = false;
    d.born = ++g_born;
    d.layer = ObjectLayer(kDollLayers + 2 * slot);
    d.checked = false;
    d.drawn = false;
    d.corpsePoseReady = false;
    d.dust = Dust::Armed;
    d.shadowCount = -1;
    d.scanned = false;
    d.rest_steps = 0;
    d.doorPressSteps = 0;
    d.clear_steps = 0;
    d.floor_attempts = 0;
    d.retry_at = FLT_MAX;
    d.checked_edge = false;
    d.age = 0.0f;
    d.next_log = 0.5f;
    d.pending_count = 0;
    d.blow = Vec3::sZero();
    d.follow = follow;
    d.burning = false;
    d.played = 0.0f;
    d.blow_at = 0.0f;
    d.carry = 1.0f;
    d.since = 0.0f;
    d.sampled = false;
    for (int i = 0; i < RAGDOLL_PARTS; i++)
        d.flying[i] = d.turning[i] = Vec3::sZero();
    d.lost = 0;
    d.look = false;
    d.caught = 0;
    d.floor_y = 0.0f;

    float placement[12];
    bool known = contactPose || game_placement(d.skel.top, placement);
    if (contactPose)
        memcpy(placement, contactPose, sizeof placement);
    if (known && down)
        d.rise.feet = load(placement).GetTranslation();
    /* The model origin is between the feet, so it is the floor under the corpse. */
    if (known)
        d.floor_y = placement[10];
    if (!attach_cab(d, known ? placement : nullptr)) {
        destroy(d);
        return 0;
    }
    if (d.cab.key)
        d.follow = follow = 0.0f;
    if (known && reacting && !d.cab.key)
        inherit_motion(d, load(placement));
    if (known && follow > 0.0f)
        watch_animation(d, placement);
    else if (known && !build(d, placement))
        destroy(d);
    else if (!known && down)
        destroy(d);
    else if (!known)
        game_log("rag %p waits for its first draw", character);
    return d.live;
}

extern "C" int ragdoll_spawn(void* character, float follow) {
    return spawn_doll(character, follow, false);
}

#include "reaction_game.inl"

static void launch_knock(Doll& d, Vec3Arg along, float strength, bool low, bool explosion) {
    end_protection(d);
    if (d.character == game_player())
        ragdoll_camera_done();
    BodyInterface& bi = g_world->GetBodyInterface();
    Vec3 right = Vec3(bi.GetPosition(d.body[kUpLegR]) - bi.GetPosition(d.body[kUpLegL]));
    right.SetY(0);
    right = right.NormalizedOr(Vec3::sAxisX());
    int lead = along.Dot(right) < 0 ? kUpLegR : kUpLegL;
    d.rise.clip = nullptr;
    d.rise.ready = d.rise.checked = d.rise.landed = false;
    d.rise.onBack = d.rise.propped = d.rise.upright = false;
    d.rise.over = 0;
    d.rise.worst = 0;
    d.rise.player = d.character == game_player();
    d.rise.blast = explosion;
    d.rise.door = false;
    d.rise.airborne = false;
    d.rise.delay = explosion ? 0.16f : 0.0f;
    d.rise.quiet = 0;
    d.rise.fallingTime = d.rise.fallSpeed = 0;
    d.rise.nextDrawDrop = 3;
    d.rise.blockedAt = -1;
    d.rise.slides = 0;
    d.rise.landingRing = 1;
    d.rise.nextLanding = 0;
    d.rise.shownAt = -1;
    d.rise.initialFeet = d.rise.feet;
    d.rise.pelvis = Vec3(bi.GetPosition(d.body[kPelvis]));

    if (d.rise.player) {
        // The player takes the same free pressure wave as a loose body.
        // No pose targets or bracing motors until he is down. The
        // different velocities at the extremities let the joints yield.
        release_brace(d);
        Vec3 wave = along * (1.16f + 2.64f * strength) + Vec3::sAxisY() * (0.95f + 1.50f * strength);
        apply_blow(d, wave, 1.95f);
        flail(d, 0.40f + 0.32f * strength);
        return;
    }

    // Load the struck segments. Let the constraints transmit the impulse
    // to the head and arms. The near knee buckles first.
    for (int thigh : {kUpLegR, kUpLegL}) {
        int shin = thigh + 1;
        if (!d.constraint[shin])
            continue;
        bool nearSide = thigh == lead;
        brace_limb(d, shin, nearSide ? 106.0f : 58.0f, nearSide ? 90.0f : 60.0f);
        Vec3 axis = bi.GetRotation(d.body[thigh]) * d.joint[shin].axis;
        swing(d, thigh, thigh + 2, Vec3(bi.GetPosition(d.body[thigh])), axis * (nearSide ? -2.6f : -0.9f));
        if (low)
            bi.AddImpulse(d.body[shin], (along * (nearSide ? 31.0f : 23.0f) + Vec3(0, 6, 0)) * strength);
    }
    brace_limb(d, kLoArmR, lead == kUpLegR ? 80.0f : 43.0f, 23.0f);
    brace_limb(d, kLoArmL, lead == kUpLegL ? 80.0f : 43.0f, 23.0f);
    // A small whole-body launch unloads the feet. The separate shoulder
    // or shin impulse above/below the centre of mass still turns the body.
    Vec3 launch = along * (0.53f + 0.49f * strength) + Vec3::sAxisY() * (0.63f + 0.48f * strength);
    if (explosion)
        launch = along * (0.56f + 1.50f * strength) + Vec3::sAxisY() * (0.55f + 1.35f * strength);
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        if (!d.body[i].IsInvalid())
            bi.AddImpulse(d.body[i], launch * kMass[i]);
    bi.AddImpulse(d.body[kPelvis], along * (low ? 8.0f : 14.0f) * strength + Vec3(0, -5, 0));
    if (!low) {
        Vec3 side = right * (lead == kUpLegR ? 0.085f : -0.085f);
        RVec3 hit = bi.GetCenterOfMassPosition(d.body[kTorso]) + Vec3(0, 0.06f, 0) + side;
        bi.AddImpulse(d.body[kTorso], (along * 85.0f + Vec3(0, -12, 0)) * strength, hit);
    }
}

extern "C" int ragdoll_knock(void* character, const float direction[3], float speed, int low) {
    if (!config_knockdown() || !character || character == game_player() || game_is_dead(character) ||
        !direction || !(speed > 0))
        return 0;
    Vec3 along(direction[0], 0, direction[2]);
    if (!(along.LengthSq() > 0.01f))
        return 0;
    int slot = find(character);
    if (slot >= 0) {
        if (!ragdoll_reacting(character) || !g_doll[slot].built)
            return 0;
        drop_balance(g_doll[slot]);
    } else if (!spawn_doll(character, 0, true))
        return 0;
    launch_knock(g_doll[find(character)], along.Normalized(), Clamp(speed / 6.0f, 0.35f, 1.25f), low != 0, false);
    return 1;
}

extern "C" int ragdoll_blast_knock(void* character, const float center[3], float strength) {
    bool player = character == game_player();
    if (!config_any_blast(player) || !character || game_is_dead(character) || !(strength > 0))
        return 0;
    if (!player && !config_boss_blast() && game_boss(character))
        return 0;
    int slot = find(character);
    bool repeat = slot >= 0;
    if (repeat) {
        if (!g_doll[slot].down || !valid_owner(g_doll[slot]) || !g_doll[slot].built)
            return 0;
    } else {
        if (!spawn_doll(character, 0, true))
            return 0;
        slot = find(character);
    }
    Doll& d = g_doll[slot];
    Vec3 pelvis = body_matrix(d.body[kPelvis]).GetTranslation();
    if (!d.scanned)
        add_level(d, pelvis);
    Vec3 away;
    float distance = -1;
    if (center) {
        Wave wave;
        wave.center = Vec3(center[0], center[1], center[2]);
        away = pelvis - wave.center;
        distance = away.Length();
        if (!(distance < 10.8f) || sheltered(d, wave, pelvis)) {
            game_log("knock blast blocked %p at %.2f m", character, distance);
            if (!repeat)
                destroy(d);
            return 0;
        }
    } else {
        // A script supplied only damage. Recoil backwards relative to
        // this actor instead of guessing an explosion at a world point.
        Vec3 right = body_matrix(d.body[kUpLegR]).GetTranslation() - body_matrix(d.body[kUpLegL]).GetTranslation();
        away = Vec3::sAxisY().Cross(right);
    }
    if (repeat) {
        if (d.reaction.active)
            drop_balance(d);
        interrupt_rise(d);
        d.age = 0;
        d.next_log = 0.5f;
    } else if (player && g_dodgeStance.player == character) {
        // Jolt already built the bodies in the actual dive pose. Change
        // only the recovery target, once, after the blast passed cover.
        d.rise.dodgePending = true;
        if (same_skeleton(d.skel, g_dodgeStance.skel)) {
            std::copy_n(g_dodgeStance.local, d.skel.count, d.frozen);
            game_log("knock blast interrupted shoot dodge %p", character);
        }
        g_dodgeStance.player = nullptr;
        g_capture.player = nullptr;
    }
    away.SetY(0);
    // The full corpse wave can send a body across the room. Keep living
    // characters within reach of a safe place to stand and their camera.
    float attenuation = Clamp(1.0f - 0.08f * (distance - 2.0f), 0.30f, 1.0f);
    float scale = Clamp(strength * attenuation / 2.5f, 0.24f, 1.10f);
    launch_knock(d, away.NormalizedOr(Vec3::sAxisZ()), scale, false, true);
    track_throw(d);
    if (player && !d.level.IsInvalid()) {
        Rise& r = d.rise;
        float below = floor_below(d, r.feet + Vec3(0, 0.12f, 0), 5.2f);
        if (below > 0.30f) {
            float height = below - 0.12f;
            r.airborne = true;
            r.delay += min(0.9f, height * 0.17f);
            r.feet.SetY(r.feet.GetY() - height);
            r.initialFeet = r.feet;
            d.floor_y = r.feet.GetY();
            game_log("knock blast airborne %p height %.3f delay %.3f", character, height, r.delay);
        }
    }
    game_log("knock blast hit %p%s at %.2f m scale %.2f repeat %d", character,
        player ? " (player)" : "", distance, scale, repeat);
    return 1;
}

extern "C" int ragdoll_player_thrown(void) {
    return g_thrown && g_thrown->built && g_thrown->age < g_throw_end &&
        (!g_thrown->down || (!g_thrown->rise.ready && !g_thrown->rise.landed &&
            g_thrown->age < kRiseAt + g_thrown->rise.delay));
}

extern "C" int ragdoll_player_contact(void* top, float direction[3], float* speed, int* low) {
    if (!ragdoll_player_thrown())
        return 0;
    for (Man& man : g_man) {
        if (man.top != top || man.impact.speed <= 0)
            continue;
        Impact impact = man.impact;
        man.impact.speed = 0;
        // A thin wall can separate two capsules even when their radii overlap.
        float fraction;
        Vec3 normal;
        if (meets(*g_thrown, impact.from, impact.to - impact.from, fraction, normal))
            return 0;
        for (int i = 0; i < 3; ++i)
            direction[i] = impact.direction[i];
        *speed = impact.speed;
        *low = impact.low;
        return 1;
    }
    return 0;
}

extern "C" void ragdoll_moving(void* character, const float velocity[3]) {
    int slot = find(character);
    if (slot < 0 || !g_doll[slot].built)
        return;
    BodyInterface& bi = g_world->GetBodyInterface();
    for (const BodyID& body : g_doll[slot].body)
        if (!body.IsInvalid())
            bi.AddLinearVelocity(body, Vec3(velocity[0], velocity[1], velocity[2]));
}

extern "C" void ragdoll_man(void* top, const float feet[3], const float knees[3], const float pelvis[3],
    const float head[3]) {
    if (!g_world)
        return;
    Man* man = nullptr;
    Man* spare = nullptr;
    for (Man& m : g_man) {
        if (m.top == top)
            man = &m;
        else if (!m.top && !spare)
            spare = &m;
    }
    bool corpse = false;
    for (const Doll& d : g_doll)
        corpse = corpse || (d.live && d.skel.top == top);
    if (corpse || !(head[1] - feet[1] > kManUpright)) {
        if (man)
            remove_man(*man);
        return;
    }
    if (!man)
        man = spare;
    if (!man)
        return;
    Vec3 knee(knees[0], knees[1], knees[2]);
    Vec3 a = knee + (Vec3(pelvis[0], pelvis[1], pelvis[2]) - knee) * 0.5f;
    Vec3 b(head[0], head[1], head[2]);
    a.SetY(max(a.GetY(), feet[1] + kManClear + kManRadius));
    b.SetY(max(b.GetY(), a.GetY() + 0.1f));
    bool fresh = !man->top || ((a + b) - (man->a + man->b)).Length() * 0.5f > kManJump;
    float half = max((b - a).Length() * 0.5f, 0.05f);
    man->top = top;
    man->a = a;
    man->b = b;
    man->unseen = 0.0f;
    man->walk.feet = Vec3(feet[0], feet[1], feet[2]);
    if (fresh)
        man->walk.known = false;
    BodyInterface& bi = g_world->GetBodyInterface();
    RVec3 at;
    Quat turn;
    man_target(*man, at, turn);
    if (man->body.IsInvalid()) {
        man->half = half;
        BodyCreationSettings settings(new CapsuleShape(half, kManRadius), at, turn, EMotionType::Kinematic, kMan);
        settings.mFriction = 0.4f;
        settings.mRestitution = kManBounce;
        settings.mUserData = uint64(man - g_man);
        man->body = bi.CreateAndAddBody(settings, EActivation::Activate);
        if (man->body.IsInvalid()) {
            man->top = nullptr;
            return;
        }
    } else {
        /* He has crouched or stood up. */
        if (std::abs(half - man->half) > 0.05f) {
            man->half = half;
            bi.SetShape(man->body, new CapsuleShape(half, kManRadius), false, EActivation::DontActivate);
        }
        if (fresh)
            bi.SetPositionAndRotation(man->body, at, turn, EActivation::Activate);
    }
    if (fresh) {
        man->passed = 0;
        for (const Doll& d : g_doll)
            if (d.live && d.built)
                let_pass(*man, d);
    }
}

extern "C" void ragdoll_burning(void* character) {
    int slot = find(character);
    if (slot >= 0)
        g_doll[slot].burning = true;
}

extern "C" void ragdoll_carry(void* character, float share) {
    int slot = find(character);
    if (slot >= 0)
        g_doll[slot].carry = share;
}

extern "C" void ragdoll_place(void* top, const float placement[12]) {
    Timed timed(STAT_POSE);
    if (config_enemy_reactions())
        observe_draw(top, placement);
    for (Doll& d : g_doll) {
        if (!d.live || d.skel.top != top)
            continue;
        if (!valid_owner(d)) {
            game_log("rag %p released: %s", d.character, why_gone(d));
            destroy(d);
            continue;
        }
        if (!d.built) {
            float from[12];
            memcpy(from, placement, sizeof from);
            if (d.follow > 0.0f || d.sampled) {
                Vec3 before = d.sample[kPelvis].GetTranslation();
                bool had = d.sampled;
                if (!had)
                    d.floor_y = placement[10];
                watch_animation(d, placement);
                Vec3 at = d.sample[kPelvis].GetTranslation();
                /* The walls must be there before the animation reaches them. */
                if (!d.scanned) {
                    add_floor(d, at);
                    add_level(d, had ? before : at);
                } else if (Vec3(at.GetX() - d.scan_at.GetX(), 0.0f, at.GetZ() - d.scan_at.GetZ()).Length() > kRescan) {
                    add_level(d, at);
                }
                /* It knows nothing of the level: at the first wall, or where the
                   floor ends, the bodies take over. */
                float fraction;
                Vec3 normal;
                Vec3 way = at - before;
                Vec3 ahead = way.NormalizedOr(Vec3::sZero()) * kRadius[kPelvis];
                bool wall = had && way.LengthSq() > 1.0e-8f && meets(d, before, way + ahead, fraction, normal)
                    && way.Dot(normal) < 0.0f;
                bool edge = had && !d.level.IsInvalid() && !over_floor(d, at);
                bool man = had && meets_man(before, at);
                if (wall || edge || man) {
                    game_log("rag %p animation met %s", d.character,
                        wall ? "a wall" : edge ? "the end of the floor" : "a man");
                    d.follow = 0.0f;
                    for (int k = 0; k < 3; k++)
                        from[9 + k] -= way[k];
                }
            } else {
                d.floor_y = placement[10];
            }
            /* The game draws its own pose. Past its time it goes on drawing
               until the next sample: the bodies must not start from a place
               that has not been checked for walls and edges. */
            if (d.follow > 0.0f || (d.sampled && d.since > 0.0f))
                continue;
            if (!build(d, from)) {
                destroy(d);
                continue;
            }
        }
        Vec3 now = body_matrix(d.body[kPelvis]).GetTranslation();
        Vec3 moved = now - d.scan_at;
        if (!d.down || (!d.rise.player && moved.GetY() > 0))
            moved.SetY(0.0f);
        bool retry = !d.down && d.age >= d.retry_at;
        if (!d.cab.key && (!d.scanned || retry || moved.Length() > (d.level.IsInvalid() ? 1.0f : kRescan) ||
            (d.look && moved.Length() > 0.5f)))
            add_level(d, now);
        d.look = false;
        Mat44 world[RAG_MAX_NODES];
        Mat44 desired[RAGDOLL_PARTS];
        for (int i = 0; i < RAGDOLL_PARTS; i++)
            if (!d.body[i].IsInvalid())
                desired[i] = shown_matrix(d, i) * d.offset[i];
        Mat44 anchor = load(placement);
        if (d.down && d.reaction.active) {
            reaction_pose(d, anchor, desired, true, world);
        } else if (d.down) {
            down_pose(d, anchor, desired, true, world);
            if (d.rise.player && !d.rise.landed && config_log()) {
                Vec3 hips = world[d.skel.part[kPelvis]].GetTranslation();
                float drop = placement[10] - hips.GetY();
                if (drop >= d.rise.nextDrawDrop) {
                    float m[12];
                    float gap = game_engine_world(top, m) ? (load(m).GetTranslation() - hips).Length() : -1;
                    game_log("knock fall draw %p drop %.2f root gap %.3f", d.character, drop, gap);
                    d.rise.nextDrawDrop = drop + 4;
                }
            }
        } else {
            anchor = body_root(anchor, desired[kPelvis].GetTranslation());
            pose(d, anchor, desired, true, world, nullptr, nullptr);
        }
        store(anchor, d.anchor);
        d.drawn = true;
        if (!d.checked) {
            /* Once per corpse: the engine must compose the matrices as we do. */
            float worst = 0.0f;
            int seen = 0;
            for (int i = 0; i < RAGDOLL_PARTS; i++) {
                float m[12];
                int node = d.skel.part[i];
                if (node < 0 || !game_engine_world(d.skel.node[node], m))
                    continue;
                worst = max(worst, (load(m).GetTranslation() - world[node].GetTranslation()).Length() * 1000.0f);
                seen++;
            }
            game_log("rag %p drawn parts %d engine error %.2f mm", d.character, seen, worst);
            d.checked = true;
        }
    }
}

extern "C" int ragdoll_bone(void* character, const char* name, const float place[12], float m[12]) {
    int slot = find(character);
    if (slot < 0 || !g_doll[slot].drawn)
        return 0;
    Doll& d = g_doll[slot];
    if (!valid_owner(d))
        return 0;
    for (int n = 0; n < d.skel.count; n++) {
        if (_stricmp(d.name[n], name))
            continue;
        Mat44 world[RAG_MAX_NODES];
        Mat44 desired[RAGDOLL_PARTS];
        for (int i = 0; i < RAGDOLL_PARTS; i++)
            if (!d.body[i].IsInvalid())
                desired[i] = shown_matrix(d, i) * d.offset[i];
        if (d.down && d.reaction.active)
            reaction_pose(d, load(d.anchor), desired, false, world);
        else if (d.down)
            down_pose(d, load(d.anchor), desired, false, world);
        else
            pose(d, load(d.anchor), desired, false, world, nullptr, nullptr);
        store(place ? load(place).InversedRotationTranslation() * world[n] : world[n], m);
        return 1;
    }
    return 0;
}

namespace {

/* Move the body back and keep at least `separation` m/s along the normal. */
void put_back(Doll& d, Vec3Arg by, Vec3Arg normal, const char* why, float separation = 0.0f) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Vec3 v = bi.GetLinearVelocity(d.body[i]);
        bi.SetPosition(d.body[i], bi.GetPosition(d.body[i]) + RVec3(by), EActivation::Activate);
        bi.SetLinearVelocity(d.body[i], v - normal * min(v.Dot(normal) - separation, 0.0f));
    }
    if (d.caught++ < 5)
        game_log("rag %p %s, moved back %.2f", d.character, why, by.Length());
}

/* Stops the limbs at the end of the floor too: flying on past it they would hang
   over the brink and drag the body down after them. */
void hold_limbs(Doll& d) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (i == kPelvis || d.body[i].IsInvalid())
            continue;
        const Body* part = read_part(d.body[i]);
        if (!part)
            continue;
        Vec3 at(part->GetPosition());
        Vec3 in = d.over - at;
        in.SetY(0.0f);
        float far_off = in.Length();
        if (far_off < 0.05f)
            continue;
        in /= far_off;
        Vec3 v = part->GetLinearVelocity();
        float out = -v.Dot(in);
        if (out > 0.3f && !over_floor(d, at)) {
            bi.SetLinearVelocity(d.body[i], v + in * (out + kEdgeReturn));
            d.look = true;
        }
    }
}

/* Keeps a thrown body inside the level. The pelvis is too thick to pass a
   surface, so one crossed from its front means the body was driven through.
   And past the last known floor there is only emptiness: the level is looked
   up again there, and when nothing turns up the body goes no further. */
void hold_inside(Doll& d) {
    Vec3 now = part_position(d, kPelvis);
    if (d.level.IsInvalid()) {
        d.last = now;
        return;
    }
    Vec3 way = now - d.last;
    float fraction;
    Vec3 normal;
    // Doors are already swept by the solver. A ray against the new
    // pose alone could undo a moving leaf's push from the previous pose.
    if (way.LengthSq() > 1.0e-6f && meets(d, d.last, way, fraction, normal, false) && way.Dot(normal) < 0.0f) {
        Vec3 back = d.last + normal * 0.02f - now;
        put_back(d, back, normal, "kept from passing a surface");
        now += back;
    }
    float depth = drop_depth(d) + 0.3f;
    float under = floor_below(d, now, depth);
    if (under >= 0.0f) {
        d.over = now;
        d.ground = now.GetY() - under;
        // A fresh fall from a ledge or an explosion can lift a corpse clear
        // again. Keep the latch through bounces and floor-level hits.
        if (under > .65f && d.dust == Dust::Sent && part_position(d, kTorso).GetY() > d.ground + .65f)
            d.dust = Dust::Armed;
        d.lost = 0;
    } else {
        Vec3 back = d.over - now;
        back.SetY(0.0f);
        Vec3 beside = now - d.scan_at;
        beside.SetY(0.0f);
        d.lost++;
        d.look = true;
        // A seam can be closer than the normal rescan threshold. Give the
        // next room one chance to appear, even if the hips were pushed back.
        if (!d.down && !d.checked_edge && beside.LengthSq() <= 0.25f) {
            d.checked_edge = true;
            d.retry_at = d.age + 0.05f;
        }
        /* Looked up here already, or not drawn for a while. */
        if (back.Length() > 0.001f && (beside.Length() <= 0.5f || d.lost > 12)) {
            if (d.caught < 5) {
                bool some = meets(d, now, Vec3(0.0f, -depth, 0.0f), fraction, normal);
                game_log("rag %p no floor at %.2f %.2f %.2f, first below %.2f facing %.2f", d.character,
                    now.GetX(), now.GetY(), now.GetZ(), some ? fraction * depth : -1.0f,
                    some ? normal.GetY() : 0.0f);
            }
            float below = floor_below(d, d.over, depth);
            /* A corpse stopped exactly on the lip can pivot below the floor.
               Give it the same small inward speed as an overhanging limb. */
            Vec3 inward = back.Normalized();
            float separation = !d.down && below >= 0.0f ? kEdgeReturn : 0.0f;
            /* Slipped over a brink and already under that floor: moving him
               sideways alone would leave him beneath it for good. */
            float floor = d.over.GetY() - below;
            if (below >= 0.0f && now.GetY() < floor)
                back.SetY(floor + kRadius[kPelvis] + 0.02f - now.GetY());
            put_back(d, back, inward, "kept over the floor", separation);
            now += back;
            d.lost = 0;
        }
    }
    hold_limbs(d);
    d.last = now;
}

#include "corpse_contact.inl"

} // namespace

#include "weapon_physics.inl"
#include "door_physics.inl"
#include "weapon_roll.inl"
#include "near_pose.inl"
#include "near_miss.inl"

extern "C" void ragdoll_apply_settings(void) {
    if (!g_world)
        return;
    set_workers();
    g_world->SetGravity(Vec3(0, -kGravity * config_gravity(), 0));
}

extern "C" void ragdoll_advance(float seconds) {
    if (seconds > 0 && config_near_miss_reactions())
        age_misses(seconds);
    if (seconds > 0 && (config_enemy_reactions() || g_recentCount || g_balancing))
        age_observations(seconds);
    for (Man& man : g_man)
        man.impact.speed = 0;
    if (g_capture.player && seconds > 0 && (g_capture.age += seconds) > 2.1f)
        g_capture.player = nullptr;
    if (g_dodgeStance.player && (game_player() != g_dodgeStance.player ||
        !config_any_blast(1) || game_is_dead(g_dodgeStance.player)))
        g_dodgeStance.player = nullptr;
    if (seconds > 0 && (g_world || game_reactions_ready()))
        sample_doors(seconds);
    if (!g_world || !(seconds > 0.0f))
        return;
    Timed timed(STAT_PHYSICS);
    /* The game revives the dead, and a level change or a loaded save frees the
       characters we hold. */
    for (Doll& d : g_doll) {
        if (d.live && (!valid_owner(d) || (d.cab.key && !sample_cab(d, seconds)))) {
            game_log("rag %p gone: %s", d.character, why_gone(d));
            destroy(d);
        }
    }
    for (Man& man : g_man)
        if (man.top)
            look_at_walk(man.walk, seconds);
    look_at_walk(g_player_walk, seconds);
    for (Man& man : g_man)
        if (man.top && (man.unseen += seconds) > kManGone)
            remove_man(man);
    for (Doll& d : g_doll) {
        if (!d.live || d.built)
            continue;
        d.follow -= seconds;
        d.played += seconds;
        d.since += seconds;
        /* Out of sight nothing draws him, and the bodies cannot wait for ever. */
        float placement[12];
        if (d.sampled && d.follow < -0.5f && game_placement(d.skel.top, placement) && !build(d, placement))
            destroy(d);
    }
    /* The physics runs just ahead of the screen, and the pose drawn lies
       between its last two steps: smooth at any frame rate and in slow motion. */
    g_ahead -= min(seconds, 0.25f);
    bool stepped = g_ahead < -kStepTolerance;
    weapon_start_frame();
    for (int n = 0; n < kMaxSteps && g_ahead < -kStepTolerance; n++) {
        int moving[MAX_DOORS], moves = 0;
        if (g_doorCount)
            moves = step_doors(min(kMaxSteps - n, max(1, int(ceilf((-g_ahead - kStepTolerance) / kStep)))), moving);
        for (Doll& d : g_doll)
            if (d.live && d.built) {
                remember(d);
                if (d.cab.key)
                    step_cab(d, min(kMaxSteps - n, max(1, int(ceilf((-g_ahead - kStepTolerance) / kStep)))));
                else if (g_platformCount || !d.rider.floor.IsInvalid())
                    ride_platform(d);
                if (d.support.protecting)
                    protect_fall(d);
            }
        for (Man& man : g_man) {
            if (!man.top)
                continue;
            RVec3 at;
            Quat turn;
            man_target(man, at, turn);
            g_world->GetBodyInterface().MoveKinematic(man.body, at, turn, kStep);
            forget_passed(man);
        }
        for (const Man& man : g_man)
            if (man.top)
                brush(man.walk);
        brush(g_player_walk);
        for (Doll& d : g_doll)
            if (d.live && d.built) {
                free_trapped_limbs(d);
                part_ways(d);
            }

        if (g_balancing)
            for (Doll& d : g_doll)
                if (d.live && d.built && d.reaction.active)
                    balance_step(d);
        g_own_ground.thrown = 0;
        if (ragdoll_player_thrown()) {
            BodyInterface& bi = g_world->GetBodyInterface();
            g_own_ground.thrown = g_thrown->born;
            g_own_ground.travel = (bi.GetLinearVelocity(g_thrown->body[kPelvis]) +
                bi.GetLinearVelocity(g_thrown->body[kTorso])) * 0.5f;
        }
        /* Hard hits need substeps of 1/120 s to keep the joints shut. */
        JobSystem* jobs = g_jobs;
        if (g_pool && !g_own_ground.thrown &&
            g_world->GetNumActiveBodies(EBodyType::RigidBody) >= 6 * RAGDOLL_PARTS)
            jobs = g_pool;
        weapon_grip_step();
        g_world->Update(kStep, 2, g_temp, jobs);
        weapon_sample_step();
        g_ahead += kStep;
        for (Doll& d : g_doll) {
            if (d.live && d.dust == Dust::Pending) {
                d.dust = Dust::Sent;
                const Vec3 p = d.dustPoint, n = d.dustNormal;
                const float point[] = {p.GetX(), p.GetY(), p.GetZ()};
                const float normal[] = {n.GetX(), n.GetY(), n.GetZ()};
                game_corpse_landed(d.character, point, normal);
            }
            if (!d.live || !d.built || d.cab.key || d.reaction.active)
                continue;
            if (d.ragdoll->IsActive()) {
                d.rest_steps = 0;
                d.shadowCount = -1;
                hold_inside(d);
                if (moves || d.doorPressSteps)
                    free_pinned_corpse(d, moving, moves);
            } else {
                d.doorPressSteps = 0;
                int previous = d.rest_steps;
                settle_corpse(d);
                if (previous != d.rest_steps) d.shadowCount = -1;
            }
        }
        for (Doll& d : g_doll) {
            if (!d.live || !d.built)
                continue;
            d.age += kStep;
            // A scripted death may never produce an item for one or both hands.
            if (d.reaction.fatalArms && d.age - d.reaction.deathAge >= kGripTime)
                d.reaction.fatalArms = 0;
            if (d.reaction.active) {
                if (d.ease > 0.0f) {
                    d.ease -= kStep;
                    set_limits(d, max(d.ease, 0.0f) / kEase);
                }
                balance_result(d);
                continue;
            }
            if (d.down && !d.cab.key && !d.rise.ready && !d.rise.landed && d.age >= 0.5f &&
                d.age < kRiseAt + d.rise.delay &&
                (d.rise.player || d.ground < d.rise.feet.GetY() - 0.18f ||
                 part_position(d, kPelvis).GetY() < d.rise.feet.GetY())) {
                // Stay fully simulated through the first bounce. Wait
                // for both the hips and the trunk to slow near the floor.
                Rise& r = d.rise;
                BodyInterface& bi = g_world->GetBodyInterface();
                Vec3 hips = bi.GetLinearVelocity(d.body[kPelvis]) - d.rider.velocity;
                Vec3 chest = bi.GetLinearVelocity(d.body[kTorso]) - d.rider.velocity;
                Vec3 at = body_matrix(d.body[kPelvis]).GetTranslation();
                float down = -0.5f * (hips.GetY() + chest.GetY());
                bool falling = down > 2.0f && !lying(d, at);
                if (falling) {
                    r.fallingTime += kStep;
                    r.fallSpeed = max(r.fallSpeed, down);
                }
                bool resting = max(hips.Length(), chest.Length()) < 1.05f && lying(d, at);
                r.quiet = resting ? r.quiet + kStep : 0.0f;
                // A finite bounce timeout is useful on debris, but must
                // never start a get-up while still dropping past a storey.
                if (falling)
                    r.delay = max(r.delay, d.age + 0.32f - kRiseAt);
                else if (r.quiet < 0.15f)
                    r.delay = max(r.delay, min(1.50f, d.age + 0.16f - kRiseAt));
            }
            if (d.down && !d.rise.player && d.age >= kBraceTime && d.age - kStep < kBraceTime) {
                release_brace(d);
                auto angle = [&](int i) {
                    auto* c = static_cast<HingeConstraint*>(d.constraint[i]);
                    return c ? RadiansToDegrees(c->GetCurrentAngle()) : 0.0f;
                };
                game_log("knock bend %p knees %.1f %.1f elbows %.1f %.1f", d.character,
                    angle(kLoLegR), angle(kLoLegL), angle(kLoArmR), angle(kLoArmL));
            }
            if (d.down && d.age >= kRiseAt + d.rise.delay + rise_length(d.rise)) {
                if (d.rise.player && d.drawn && !d.level.IsInvalid()) {
                    ragdoll_camera_done();
                    g_cameraOwner = d.character;
                    g_cameraLevel = d.level;
                    d.level = BodyID();
                }
                destroy(d);
                continue;
            }
            if (d.ease > 0.0f) {
                d.ease -= kStep;
                set_limits(d, max(d.ease, 0.0f) / kEase);
            }
            if (d.loose > 0.0f && (d.loose -= kStep) <= 0.0f)
                free_arms(d, false);
            if (d.age < d.next_log || d.next_log > 6.0f || !config_log())
                continue;
            RagdollState s;
            measure(d, s, false);
            game_log("rag %p t %.1f pelvis %.2f %.2f %.2f low %.2f gap %.3f flex %.0f..%.0f speed %.2f %s",
                d.character, d.age, s.pelvis[0], s.pelvis[1], s.pelvis[2], s.lowest, s.max_gap,
                s.min_flex, s.max_flex, s.max_speed, s.awake ? "moving" : "asleep");
            d.next_log += d.next_log < 1.0f ? 0.5f : 2.5f;
        }
    }
    // Keep fractions below the step tolerance. Dropping one every few
    // frames loses whole physics steps in bullet time and at high FPS.
    if (g_ahead < -kStepTolerance)
        g_ahead = 0.0f; // exhausted the catch-up budget after a long frame
    for (Doll& d : g_doll) {
        // The script owns the driver's controller and the cab owns its floor.
        // Never seek a lower landing or park the corpse at yard level.
        if (d.cab.key || (!d.rider.floor.IsInvalid() && d.character != game_player()))
            continue;
        if (d.live && d.down && d.built && d.reaction.active) {
            follow_reaction(d, seconds);
            continue;
        }
        if (d.live && d.down && d.built && (d.drawn || d.rise.door) && !d.rise.landed && !d.rise.ready) {
            bool landing = d.age >= kRiseAt - kLandingLead + d.rise.delay;
            if (d.rise.player || (d.rise.door && stepped) || landing)
                settle_knock(d, seconds, landing);
        }
        if (!d.live || d.down || !d.built || !game_skeleton_alive(d.character, &d.skel))
            continue;
        Vec3 pelvis = shown_matrix(d, kPelvis).GetTranslation();
        float at[3] = { pelvis.GetX(), pelvis.GetY(), pelvis.GetZ() };
        game_follow(d.character, at, d.ground);
    }
}

extern "C" int ragdoll_count(int* moving) {
    int count = 0;
    *moving = 0;
    for (const Doll& d : g_doll) {
        if (!d.live)
            continue;
        count++;
        if (!d.built || d.ragdoll->IsActive())
            (*moving)++;
    }
    return count;
}

extern "C" void ragdoll_hit(void* character, int part, const float velocity[3], float limit) {
    int slot = find(character);
    if (slot < 0 || part < 0 || part >= RAGDOLL_PARTS)
        return;
    Doll& d = g_doll[slot];
    Push push;
    push.velocity = Vec3(velocity[0], velocity[1], velocity[2]);
    push.limit = limit;
    push.part = part;
    if (d.built) {
        if (!d.down && (d.reaction.active || d.reaction.fatalArms) && (part == kHead || push.velocity.Length() >= 36.0f))
            stop_muscles(d);
        else if (!d.down && (part == kHandR || part == kHandL))
            d.reaction.fatalArms &= ~gripBit(part);
        apply_hit(d, push);
        return;
    }
    if (d.pending_count < kMaxPushes)
        d.pending[d.pending_count++] = push;
    if (d.burning)
        d.follow = 0.0f;
}

extern "C" void ragdoll_corpse_hit(void* character, int part, const float velocity[3], float limit) {
    int slot = find(character);
    if (slot < 0 || part < 0 || part >= RAGDOLL_PARTS)
        return;
    Doll& d = g_doll[slot];
    if (!d.reaction.active && !d.reaction.fatalArms && part != kTorso && part != kPelvis && d.built && !d.body[part].IsInvalid() &&
        lying(d, body_matrix(d.body[kPelvis]).GetTranslation())) {
        apply_hit(d, { Vec3(velocity[0], velocity[1], velocity[2]), limit, part }, true);
        return;
    }
    ragdoll_hit(character, part, velocity, limit);
}

/* Does the path from `from` to `to` pass through a part of this corpse? The
   first part on the way wins; `along` is how far down the path, 0..1. */
extern "C" int ragdoll_segment(void* character, const float from[3], const float to[3], float margin,
    int* part, float* along) {
    int slot = find(character);
    if (slot < 0 || !g_doll[slot].built)
        return 0;
    const Doll& d = g_doll[slot];
    Vec3 p(from[0], from[1], from[2]);
    Vec3 way = Vec3(to[0], to[1], to[2]) - p;
    float length_sq = way.LengthSq();
    if (length_sq < 1.0e-8f)
        return 0;
    float best = 2.0f;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Mat44 body = body_matrix(d.body[i]);
        Vec3 a = body * d.axis_a[i];
        Vec3 axis = body * d.axis_b[i] - a;
        // Use the entry point at the skin for both hit selection and the
        // blood effect. The closest point on the axis is inside the mesh.
        Vec3 center = a + axis * 0.5f;
        float half = 0.5f * axis.Length();
        if (RaySphere(p, way, center, half + kRadius[i] + margin) > 1.0f)
            continue;
        Quat turn = Quat::sFromTo(axis.NormalizedOr(Vec3::sAxisY()), Vec3::sAxisY());
        Vec3 start = turn * (p - center);
        Vec3 direction = turn * way;
        float s = RayCapsule(start, direction, half, kRadius[i]);
        if (s > 1.0f && margin > 0.0f)
            s = RayCapsule(start, direction, half, kRadius[i] + margin);
        if (s > 1.0f || s >= best)
            continue;
        best = s;
        *part = i;
    }
    if (best > 1.0f)
        return 0;
    *along = best;
    return 1;
}

namespace {
constexpr float kShadowHeight = .70f;

struct FootOfShadow {
    Vec3 point, normal;
    float gap;
};

Vec3 shadow_ray(const Doll& d) {
    const int part = d.body[kTorso].IsInvalid() ? kPelvis : kTorso;
    const Vec3 center = shown_matrix(d, part) * ((d.axis_a[part] + d.axis_b[part]) * .5f);
    float at[] = {center.GetX(), center.GetY(), center.GetZ()}, ray[3];
    if (!game_shadow_ray(d.skel.top, at, ray)) return Vec3::sZero();
    const Vec3 dir(ray[0], ray[1], ray[2]);
    // A light straight overhead already coincides with the contact shadow.
    if (!(dir.GetY() < 0 && std::isfinite(dir.LengthSq()) &&
          ray[0]*ray[0] + ray[2]*ray[2] > .0001f)) return Vec3::sZero();
    return dir;
}

// Unlike permanent stains, a shadow can follow a moving lift or cab.
// Never cast against the private catch slab beneath an open shaft.
bool shadow_point(const TransformedShape& level, Vec3Arg axis, float radius, Vec3Arg ray, FootOfShadow& out) {
    if (!std::isfinite(axis.LengthSq())) return false;
    // Trace from the displayed axis, not the contact point. Even a resting
    // capsule intercepts light a radius above the floor.
    const bool cast = !ray.IsNearZero();
    const Vec3 from = cast ? axis : axis + Vec3(0, .02f, 0);
    const Vec3 way = cast ? ray * 2.35f : Vec3(0, -2.f, 0);
    float fraction = 1.f;
    Vec3 normal;
    bool hit = level.mShape && first_surface(level, from, way, fraction, normal);
    if (cast) {
        // A slant ray can cross the edge of a lift or strike a wall first.
        // Stop at that surface even if it cannot receive a floor shadow.
        hit = door_surface(from, way, fraction, normal) || hit;
        if (!hit || !(normal.Dot(ray) < -.25f)) return false;
    } else if (g_platformCount) {
        int slot = -1;
        if (platform_below(from, hit ? fraction * 2.f : 2.f, &slot) >= 0) {
            const auto lift = level_for_cast(g_doors[slot].body);
            hit = lift.mShape && first_surface(lift, from, way, fraction, normal);
        }
    }
    if (!hit || !(normal.GetY() >= .55f)) return false;
    out.point = from + way * fraction;
    out.normal = normal;
    out.gap = max(0.f, (axis - out.point).Dot(normal) - radius);
    return true;
}

bool same_shadow_plane(const FootOfShadow& a, const FootOfShadow& b) {
    Vec3 delta = a.point - b.point;
    return a.normal.Dot(b.normal) > .97f && std::abs(delta.Dot(a.normal)) < .018f &&
           std::abs(delta.Dot(b.normal)) < .018f;
}

int project_shadow(Doll& d, Vec3Arg ray) {
    const TransformedShape level = level_for_cast(d.level);
    if (!level.mShape && !g_platformCount) return 0;
    int count = 0;
    auto project = [&](int part, Vec3Arg a, Vec3Arg b, float radius, Vec3Arg direction) {
        FootOfShadow x, y;
        bool left = shadow_point(level, a, radius, direction, x);
        bool right = part == kHead ? left : shadow_point(level, b, radius, direction, y);
        if (part == kHead && left) y = x;
        if (!left && !right) return;
        // A foot over a ledge must not stretch a shadow down the riser.
        // For long limbs check the middle too, to catch gaps between floors.
        if (!left || !right || (a - b).LengthSq() > .15f*.15f || !same_shadow_plane(x, y)) {
            FootOfShadow mid;
            if (!shadow_point(level, (a + b)*.5f, radius, direction, mid)) return;
            if (!left || !same_shadow_plane(x, mid)) x = mid;
            if (!right || !same_shadow_plane(y, mid)) y = mid;
        }
        if (min(x.gap, y.gap) >= kShadowHeight) return;
        auto& contact = d.shadows[count++];
        contact.character = d.character;
        contact.part = part;
        contact.cast = direction.IsNearZero() ? 0.f : 1.f;
        contact.radius = radius;
        contact.gapA = x.gap;
        contact.gapB = y.gap;
        for (int j = 0; j < 3; ++j) {
            contact.a[j] = x.point[j];
            contact.b[j] = y.point[j];
            contact.normal[j] = x.normal[j];
        }
    };
    auto capsule = [&](int part, Vec3 a, Vec3 b, float radius) {
        if (part == kHead) a = b = (a + b) * .5f;
        else core(a, b, radius);
        const int first = count;
        project(part, a, b, radius, Vec3::sZero());
        if (!ray.IsNearZero()) {
            project(part, a, b, radius, ray);
            if (count == first + 2) d.shadows[first].cast = -1.f;
        }
    };
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        if (d.body[i].IsInvalid()) continue;
        const Mat44 m = shown_matrix(d, i);
        capsule(i, m * d.axis_a[i], m * d.axis_b[i], kRadius[i]);
        if (i == kTorso && d.shoulders)
            capsule(i, m * d.shoulder_a, m * d.shoulder_b, kShoulderRadius);
    }
    return count;
}
} // namespace

extern "C" int ragdoll_shadow_contacts(RagdollShadowContact* out, int capacity) {
    if (!g_world || !out || capacity <= 0) return 0;
    bool movingDoor = false;
    for (int i = 0; i < g_doorCount; ++i) movingDoor |= g_doors[i].moving;
    int count = 0;
    for (Doll& d : g_doll) {
        if (!shadow_model(d) || d.body[kPelvis].IsInvalid() || !valid_owner(d)) continue;
        const Vec3 ray = shadow_ray(d);
        const bool stationary = d.rest_steps && !d.cab.key && !g_platformCount && d.rider.floor.IsInvalid() &&
                                (!movingDoor || ray.IsNearZero());
        int size = d.shadowCount;
        if (size < 0 || !stationary || ray != d.shadowRay) {
            size = project_shadow(d, ray);
            d.shadowRay = ray;
            d.shadowCount = stationary ? size : -1;
        }
        size = min(size, capacity - count);
        memcpy(out + count, d.shadows, size * sizeof(*out));
        count += size;
        if (count == capacity) break;
    }
    return count;
}

// A pool stays in level space. Exclude living knockdowns, moving supports
// and the private safety slab that keeps a body from falling into a void.
static bool pool_source(const Doll& d) {
    return d.live && !d.down && d.built && !d.cab.key && d.rider.floor.IsInvalid() &&
        !d.level.IsInvalid() && !d.body[kPelvis].IsInvalid() && valid_owner(d);
}

static constexpr float kPoolUp = .6f;

static bool pool_surface(const TransformedShape& level, Vec3Arg from, float depth, Vec3& point, Vec3& normal) {
    const Vec3 down(0, -depth, 0);
    float fraction;
    if (!std::isfinite(from.LengthSq()) || !first_surface(level, from, down, fraction, normal) ||
        !(normal.GetY() >= kPoolUp) || platform_below(from, depth * fraction, nullptr) >= 0)
        return false;
    point = from + down * fraction;
    return true;
}

// On his side or curled against a wall he can rest on the head or an
// upper arm. Verify that support on the same floor before accepting a
// higher chest, so a body lifted off the floor still breaks its trail.
static bool pool_braced(const Doll& d, const TransformedShape& level, Vec3Arg floor, Vec3Arg up) {
    for (int i : {kHead, kUpArmL, kUpArmR}) {
        if (d.body[i].IsInvalid())
            continue;
        Mat44 m = shown_matrix(d, i);
        Vec3 a = m * d.axis_a[i], b = m * d.axis_b[i];
        if (i == kHead) a = b = (a + b) * .5f;
        else core(a, b, kRadius[i]);
        Vec3 low = a.Dot(up) < b.Dot(up) ? a : b;
        float reach = kRadius[i] + .025f;
        Vec3 point, normal;
        if ((low - floor).Dot(up) <= reach && pool_surface(level, low, reach / kPoolUp, point, normal) &&
            (low.GetY() - point.GetY()) * normal.GetY() <= reach && std::abs((point - floor).Dot(up)) < .03f)
            return true;
    }
    return false;
}

extern "C" int ragdoll_pool_contacts(RagdollPoolContact* out, int capacity) {
    if (!out || capacity <= 0)
        return 0;
    int count = 0;
    for (const Doll& d : g_doll) {
        if (!pool_source(d))
            continue;
        const TransformedShape level = level_for_cast(d.level);
        for (int i : {kTorso, kPelvis}) {
            if (d.body[i].IsInvalid())
                continue;
            // Follow one capsule centre, even as the body rolls. Measure
            // clearance along the normal so sloping ground still counts.
            Vec3 from = shown_matrix(d, i) * ((d.axis_a[i] + d.axis_b[i]) * .5f);
            float reach = kRadius[i] + .04f;
            float limit = i == kTorso ? .33f : reach;
            Vec3 point, normal;
            if (!pool_surface(level, from, limit / kPoolUp, point, normal))
                continue;
            float gap = (from.GetY() - point.GetY()) * normal.GetY();
            if (gap > limit || (gap > reach && !pool_braced(d, level, point, normal)))
                continue;
            out[count++] = {d.character, d.skel.top, {point.GetX(), point.GetY(), point.GetZ()},
                {normal.GetX(), normal.GetY(), normal.GetZ()}, d.born, i};
            break;
        }
        if (count == capacity)
            break;
    }
    return count;
}

extern "C" int ragdoll_pool_floor(void* character, const float from[3], float depth, const float center[3],
    float point[3], float normal[3]) {
    if (!from || !point || !normal || !(depth > 0 && depth <= 3.f))
        return 0;
    int slot = find(character);
    if (slot < 0 || !pool_source(g_doll[slot]))
        return 0;
    const TransformedShape level = level_for_cast(g_doll[slot].level);
    Vec3 p, n;
    if (!pool_surface(level, Vec3(from[0], from[1], from[2]), depth, p, n))
        return 0;
    if (center) {
        // A floor can continue uninterrupted behind a thin wall. Keep the
        // test just above the floor at both ends, including on ramps.
        Vec3 start(center[0], center[1], center[2]);
        Vec3 way = p - start;
        float distanceSq = way.LengthSq();
        if (!std::isfinite(distanceSq))
            return 0;
        if (distanceSq > 1.e-8f) {
            start += Vec3(0, .03f, 0);
            RayCastResult hit;
            float fraction = 1.f;
            Vec3 ignored;
            if (level.CastRay(RRayCast(start, way), hit) || door_surface(start, way, fraction, ignored))
                return 0;
        }
    }
    for (int i = 0; i < 3; ++i) {
        point[i] = p[i];
        normal[i] = n[i];
    }
    return 1;
}

extern "C" int ragdoll_step_floor(const float from[3], float depth, float point[3], float normal[3]) {
    if (!g_world || !from || !point || !normal || !(depth > 0 && depth <= 3.f))
        return 0;
    Vec3 at(from[0], from[1], from[2]);
    if (!std::isfinite(at.LengthSq()))
        return 0;
    // The render list may already be detached during the camera tick.
    // Nearby bodies keep the real room triangles in level coordinates.
    // Shared cooked meshes have the same transform. Skip duplicate casts.
    const MeshShape* seen[kMaxDolls];
    int count = 0;
    Vec3 up;
    float below = depth;
    bool found = false;
    for (const Doll& d : g_doll) {
        if (!d.live || !d.built || d.cab.key || d.level.IsInvalid() || !d.level_shape)
            continue;
        Vec3 offset = (at - d.scan_at).Abs();
        if (max(offset.GetX(), offset.GetZ()) > kLevelReach)
            continue;
        const MeshShape* shape = d.level_shape.GetPtr();
        if (std::find(seen, seen + count, shape) != seen + count)
            continue;
        seen[count++] = shape;
        float fraction;
        Vec3 n;
        if (first_surface(level_for_cast(d.level), at, Vec3(0, -below, 0), fraction, n) &&
            n.GetY() >= kPoolUp) {
            found = true;
            up = n;
            below *= fraction;
            if (below <= 0) break;
        }
    }
    if (platform_below(at, below, nullptr) >= 0)
        return -1;
    if (!found)
        return 0;
    point[0] = at.GetX();
    point[1] = at.GetY() - below;
    point[2] = at.GetZ();
    for (int i = 0; i < 3; ++i)
        normal[i] = up[i];
    return 1;
}

extern "C" int ragdoll_area_contacts(const float center[3], float radius, RagdollAreaContact* out, int capacity) {
    if (!center || !out || capacity <= 0 || !(radius > 0 && radius < 100))
        return 0;
    Wave wave;
    wave.center = Vec3(center[0], center[1], center[2]);
    int count = 0;
    for (const Doll& d : g_doll) {
        if (!d.live || d.down || !d.built || d.body[kPelvis].IsInvalid())
            continue;
        // A Molotov can send many small pulses per frame. Reject distant
        // bodies before resolving ownership or visiting individual limbs.
        const Mat44 pelvis = shown_matrix(d, kPelvis);
        const float reach = radius + 2.0f;
        if (!((pelvis.GetTranslation() - wave.center).LengthSq() <= reach*reach) || !valid_owner(d))
            continue;
        float best = radius;
        Vec3 point = Vec3::sZero();
        int site = -1;
        auto consider = [&](int part, Vec3Arg a, Vec3Arg b, float thickness) {
            Vec3 axis = b - a;
            float lengthSq = axis.LengthSq();
            float t = lengthSq > 1e-10f ? Clamp((wave.center - a).Dot(axis) / lengthSq, 0.f, 1.f) : 0.f;
            Vec3 at = a + axis*t;
            Vec3 to = at - wave.center;
            float limit = best + thickness;
            if (limit <= 0 || to.LengthSq() > limit*limit)
                return;
            float length = to.Length();
            best = length - thickness;
            // Inside a capsule keep the direction towards the axis rather
            // than projecting back through the source and reversing it.
            point = best > 0 ? wave.center + to * (best / length) : at;
            site = part;
        };
        for (int i = 0; i < RAGDOLL_PARTS; ++i) {
            if (d.body[i].IsInvalid()) continue;
            Mat44 m = i == kPelvis ? pelvis : shown_matrix(d, i);
            Vec3 a = m * d.axis_a[i], b = m * d.axis_b[i];
            if (i == kHead) a = b = (a + b)*.5f;
            else core(a, b, kRadius[i]);
            consider(i, a, b, kRadius[i]);
            if (i == kTorso && d.shoulders) {
                a = m * d.shoulder_a;
                b = m * d.shoulder_b;
                core(a, b, kShoulderRadius);
                consider(i, a, b, kShoulderRadius);
            }
        }
        if (site < 0 || sheltered(d, wave, point))
            continue;
        out[count++] = {d.character, d.skel.top, site,
            {point.GetX(), point.GetY(), point.GetZ()}, max(0.f, best)};
        if (count == capacity) break;
    }
    return count;
}

extern "C" void ragdoll_wave(const float center[3], float from, float inner, float outer, float peak, float rim,
    float lift, int bursting) {
    Wave w;
    w.center = Vec3(center[0], center[1], center[2]);
    w.from = from;
    w.inner = inner;
    w.outer = outer;
    w.peak = peak;
    w.rim = rim;
    w.lift = lift;
    for (Doll& d : g_doll) {
        // A surviving target gets one bounded impulse on its next draw.
        // A fatal hit has already converted the rig into a normal corpse.
        if (!d.live || (d.down && bursting))
            continue;
        if (d.built) {
            Vec3 pelvis = body_matrix(d.body[kPelvis]).GetTranslation();
            Vec3 blow = blast(w, pelvis);
            if (blow.IsNearZero() || sheltered(d, w, pelvis))
                continue;
            if (!d.down && (d.reaction.active || d.reaction.fatalArms) && bursting)
                stop_muscles(d);
            if (bursting)
                track_throw(d);
            if (w.lift > 0.0f && lying(d, pelvis)) {
                toss_body(d, toss(w, blow));
            } else {
                apply_blow(d, blow);
            }
        } else if (d.sampled) {
            /* Killed by this very explosion: it is felt when the bodies take over. */
            Vec3 blow = blast(w, d.sample[kPelvis].GetTranslation());
            if (bursting && !blow.IsNearZero())
                track_throw(d);
            if (d.burning && bursting && !blow.IsNearZero()) {
                d.burning = false;
                d.follow = 0.0f;
                d.blow = blow;
                d.blow_at = d.played;
            } else if (blow.LengthSq() > d.blow.LengthSq()) {
                d.blow = blow;
                d.blow_at = d.played;
            }
        }
    }
}

extern "C" void ragdoll_player(const float feet[3]) {
    if (!feet) {
        g_player_walk.known = false;
        return;
    }
    g_player_walk.feet = Vec3(feet[0], feet[1], feet[2]);
}

extern "C" int ragdoll_state(void* character, struct RagdollState* out) {
    int slot = find(character);
    if (slot < 0 || !out)
        return 0;
    measure(g_doll[slot], *out);
    return 1;
}

extern "C" int ragdoll_world_state(struct RagdollWorldState* out) {
    if (!out || !g_world)
        return 0;
    out->world = g_world;
    out->workers = worker_count();
    out->bodies = g_world->GetNumBodies();
    out->active = g_world->GetNumActiveBodies(EBodyType::RigidBody);
    out->gravity_y = g_world->GetGravity().GetY();
    out->ahead = g_ahead;
    return 1;
}
