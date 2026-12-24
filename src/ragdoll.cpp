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
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Skeleton/Skeleton.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" {
#include "bones.h"
#include "game.h"
#include "ragdoll.h"
}
#include "config.h"
#include "stats.h"

using namespace JPH;

namespace {

constexpr ObjectLayer kStill = 0;
constexpr ObjectLayer kMove = 1;
constexpr ObjectLayer kMan = 2;              /* the living, as flying bodies feel them */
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
constexpr int kMaxTriangles = 20000;
constexpr int kMaxSteps = 8;                 /* a frame longer than that slows the bodies down */
constexpr float kLevelReach = 9.0f;          /* thrown corpses travel metres */
constexpr float kRescan = 4.0f;              /* a corpse thrown further gets new level geometry */
constexpr float kNetDepth = 13.5f;           /* the safety net lies this far under a level */
constexpr float kDrop = 13.0f;               /* a floor this far below still counts as one */
constexpr float kUnderside = 1.1f;           /* and this far under the underside of a thing; a storey is higher */
constexpr float kSameFloor = 0.3f;           /* a height this near the last floor's is that floor going on */
constexpr float kLevelWith = 0.02f;
constexpr float kGravity = 9.81f;
constexpr float kFlySpeed = 10.0f;           /* most that is taken over from an animation */

enum Part {
    kPelvis, kTorso, kHead,
    kUpArmR, kLoArmR, kHandR,
    kUpArmL, kLoArmL, kHandL,
    kUpLegR, kLoLegR, kFootR,
    kUpLegL, kLoLegL, kFootL
};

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
        return BroadPhaseLayer(static_cast<BroadPhaseLayer::Type>(layer == kMan ? kMove : layer));
    }
};

/* The living are felt by moving bodies only. */
class Pairs final : public ObjectLayerPairFilter {
public:
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
        if (a == kMan || b == kMan)
            return a == kMove || b == kMove;
        return true;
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
};
Man g_man[kMaxMen];
Walk g_player_walk;

/* Every corpse brings its own floor and walls, with its number as user data.
   Ground of one corpse does not exist for the others. A man's user data is his
   slot, and the corpses he appeared inside do not feel him. */
class OwnGround final : public ContactListener {
public:
    ValidateResult OnContactValidate(const Body& a, const Body& b, RVec3Arg, const CollideShapeResult&) override {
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

/* Rays ask about one body only: the level of one corpse. */
class OnlyBody final : public BodyFilter {
public:
    explicit OnlyBody(BodyID body) : mBody(body) {}
    bool ShouldCollide(const BodyID& id) const override { return id == mBody; }
private:
    BodyID mBody;
};

/* Data kept per joint, to measure how far the doll is from its limits. */
struct Joint {
    int parent;        /* part index, -1 for the pelvis */
    Vec3 anchor;       /* pivot in the parent's body space */
    int hinge;
    Vec3 axis;         /* flex axis, parent body space */
    Vec3 upper;        /* parent segment, parent body space */
    Vec3 lower;        /* child segment, child body space */
    Quat frame1;       /* other joints: the constraint's frame in the parent body */
    Quat frame2;       /* and in the child body */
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

struct Doll {
    void* character = nullptr;
    GameSkeleton skel = {};
    Mat44 frozen[RAG_MAX_NODES];   /* bone locals at the moment of death */
    int part_of_node[RAG_MAX_NODES];
    Ref<Ragdoll> ragdoll;
    char name[RAG_MAX_NODES][24];
    BodyID floor;                  /* slab; a safety net once there is a level */
    BodyID level;                  /* real triangles around the corpse */
    RefConst<MeshShape> level_shape;
    bool scanned = false;          /* level geometry looked up */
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
    float anchor[12];              /* model placement of the last draw */
    bool drawn = false;
    bool checked = false;          /* engine agrees with our matrix math */
    bool built = false;
    bool live = false;
};

PhysicsSystem* g_world;
TempAllocatorImpl* g_temp;
JobSystemSingleThreaded* g_jobs;
BroadMap* g_broad;
ObjectVsBroadPhaseLayerFilter g_vs_broad;
Pairs g_vs_layer;
OwnGround g_own_ground;
Doll g_doll[kMaxDolls];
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

/* Keeps where the bodies are, to draw them between this step and the next. */
void remember(Doll& d) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        RVec3 p;
        Quat q;
        bi.GetPositionAndRotation(d.body[i], p, q);
        d.was_at[i] = Vec3(p);
        d.was_turned[i] = q;
    }
}

/* A part as it is at the time of the frame on screen. */
Mat44 shown_matrix(const Doll& d, int i) {
    float back = g_ahead / kStep;
    if (back < 0.001f)
        return body_matrix(d.body[i]);
    back = min(back, 1.0f);
    RVec3 p;
    Quat q;
    g_world->GetBodyInterface().GetPositionAndRotation(d.body[i], p, q);
    Vec3 at = Vec3(p) + (d.was_at[i] - Vec3(p)) * back;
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

void destroy(Doll& d) {
    if (!d.live)
        return;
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
float overlap(const Doll& d, int i, int j, Vec3& from_b) {
    Vec3 a[2], b[2];
    float radius[2], deepest = -1.0f;
    int parts[2] = { i, j };
    Mat44 m[2] = { body_matrix(d.body[i]), body_matrix(d.body[j]) };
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
            static_cast<HingeConstraint*>(d.constraint[i])->SetLimits(j.lo * left, j.swing + (j.hi - j.swing) * left);
            continue;
        }
        SwingTwistConstraint* c = static_cast<SwingTwistConstraint*>(d.constraint[i]);
        float twist = j.twist + (j.wide_twist - j.twist) * left;
        c->SetPlaneHalfConeAngle(j.swing + (j.wide_swing - j.swing) * left);
        c->SetNormalHalfConeAngle(j.side + (j.wide_side - j.side) * left);
        c->SetTwistMinAngle(-twist);
        c->SetTwistMaxAngle(twist);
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
        store(d.frozen[0], m);
        game_write_local(d.skel.node[0], m);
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
            store(local, m);
            game_write_local(d.skel.node[n], m);
        }
    }
    if (write)
        game_invalidate(d.skel.top);
}

/* The first surface of the level on the way, if any; `normal` points to the side
   it is seen from. */
bool meets(const Doll& d, Vec3Arg from, Vec3Arg way, float& fraction, Vec3& normal) {
    if (d.level.IsInvalid())
        return false;
    RayCastResult hit;
    if (!g_world->GetNarrowPhaseQuery().CastRay(RRayCast(RVec3(from), way), hit, {}, {}, OnlyBody(d.level)))
        return false;
    fraction = hit.mFraction;
    normal = d.level_shape->GetSurfaceNormal(hit.mSubShapeID2, from + way * fraction);
    return true;
}

/* How far below `at` the floor is, or -1 without one within `depth`. The ceiling
   of the storey underneath is not a floor: from above it is seen from behind and
   holds nothing, and what is under it is out of reach. But the underside of some
   thing right over a floor does not take the floor away, nor does a lintel high
   above the floor he comes from. */
float floor_below(const Doll& d, Vec3Arg at, float depth) {
    Vec3 down(0.0f, -depth, 0.0f);
    float fraction;
    Vec3 normal;
    if (!meets(d, at, down, fraction, normal))
        return -1.0f;
    if (normal.GetY() > 0.0f)
        return fraction * depth;
    RayCastSettings both_sides;
    both_sides.SetBackFaceMode(EBackFaceMode::CollideWithBackFaces);
    AllHitCollisionCollector<CastRayCollector> all;
    g_world->GetNarrowPhaseQuery().CastRay(RRayCast(RVec3(at), down), both_sides, all, {}, {}, OnlyBody(d.level));
    all.Sort();
    float underside = fraction * depth;
    for (const RayCastResult& hit : all.mHits) {
        float below = hit.mFraction * depth;
        if (below > underside + kUnderside && std::abs(at.GetY() - below - d.ground) > kSameFloor)
            continue;
        if (d.level_shape->GetSurfaceNormal(hit.mSubShapeID2, at + down * hit.mFraction).GetY() > 0.0f)
            return below;
    }
    return -1.0f;
}

bool over_floor(const Doll& d, Vec3Arg at) {
    return floor_below(d, at, kDrop + 0.3f) >= 0.0f;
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
        if (!d.live || !d.built || (body_matrix(d.body[kPelvis]).GetTranslation() - walk.feet).LengthSq() > 4.0f)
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
        Quat::sIdentity(), EMotionType::Static, kStill);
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
    for (const Flat& a : down) {
        for (const Flat& b : up) {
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

/* Puts the real triangles around the corpse in place of the slab, when they
   are there: something roughly level must lie under the body. The slab moves
   down and stays, so a hole in the mesh cannot swallow the body. */
void add_level(Doll& d, Vec3Arg at) {
    Timed timed(STAT_LEVEL);
    static float raw[kMaxTriangles * 9];
    /* At death the floor is known; a thrown corpse may be anywhere above one. */
    bool first = !d.scanned;
    float under = first ? d.floor_y : at.GetY() - 0.3f;
    float depth = first ? 0.6f : kDrop;
    float center[3] = { at.GetX(), under, at.GetZ() };
    if (first)
        d.ground = d.floor_y;
    d.scanned = true;
    d.scan_at = at;
    float upper[3 * 3 * RAGDOLL_PARTS];
    int points = first ? upper_body(d, upper) : 0;
    int count = game_level_triangles(d.character, upper, points, center, kLevelReach, raw, kMaxTriangles);
    /* The game winds every surface the same way: up for a floor. Seen from above
       a ceiling below looks down, and says nothing about the rest. */
    int floors = 0;
    TriangleList triangles;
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
        triangles.push_back(Triangle(Float3(v[0], v[1], v[2]), Float3(v[3], v[4], v[5]), Float3(v[6], v[7], v[8])));
    }
    if (!floors) {
        game_log("rag %p level %d triangles, no floor under it, keeping what it has", d.character, count);
        return;
    }
    close_gaps(triangles);
    MeshShapeSettings mesh(triangles);
    mesh.SetEmbedded();
    ShapeSettings::ShapeResult shape = mesh.Create();
    if (shape.HasError()) {
        game_log("rag %p level mesh error %s", d.character, shape.GetError().c_str());
        return;
    }
    BodyCreationSettings settings(shape.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, kStill);
    settings.mFriction = 0.9f;
    settings.mUserData = d.born;
    BodyInterface& bi = g_world->GetBodyInterface();
    BodyID body = bi.CreateAndAddBody(settings, EActivation::DontActivate);
    if (body.IsInvalid())
        return;
    bi.SetPosition(d.floor, RVec3(at.GetX(), under - 0.25f - kNetDepth, at.GetZ()),
        EActivation::DontActivate);
    drop_body(d.level);
    d.level = body;
    d.level_shape = static_cast<const MeshShape*>(shape.Get().GetPtr());
    /* The search for floors above takes a point just past an edge too. */
    if (floor_below(d, at, kDrop + 0.3f) >= 0.0f)
        d.over = at;
    d.lost = 0;
    game_log("rag %p level %d triangles, floors %d", d.character, int(triangles.size()), floors);
}

/* The struck part jerks ahead of the body by at most its kSnap; the rest of the
   bullet's momentum moves every part alike, so a heavy bullet throws the body
   instead of spinning it. */
void apply_hit(Doll& d, const Push& push) {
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
    if (d.level.IsInvalid())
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
        float rate = limb.rate * strength * (0.8f + 0.2f * chance());
        swing(d, limb.root, end, pivot, axis * rate);
        Vec3 joint = Vec3(bi.GetPosition(d.body[middle]));
        swing(d, middle, end, joint, Vec3(chance(), chance(), chance()) * (rate * 0.5f));
    }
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
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        int node = d.skel.part[i];
        if (node < 0)
            continue;
        if (d.sampled) {
            Vec3 v = (world[node].GetTranslation() - d.sample[i].GetTranslation()) / d.since;
            float speed = v.Length();
            d.flying[i] = speed > kFlySpeed ? v * (kFlySpeed / speed) : v;
            Quat turn = (rotation_of(world[node]) * rotation_of(d.sample[i]).Conjugated()).Normalized();
            Vec3 axis;
            float angle;
            turn.GetAxisAngle(axis, angle);
            if (angle > JPH_PI)
                angle -= 2.0f * JPH_PI;
            d.turning[i] = axis * Clamp(angle / d.since, -12.0f, 12.0f);
        }
        d.sample[i] = world[node];
    }
    d.sampled = true;
    d.since = 0.0f;
}

bool build(Doll& d, const float placement[12]) {
    Mat44 world[RAG_MAX_NODES];
    Vec3 origin[RAGDOLL_PARTS + 2];
    Mat44 rest[RAGDOLL_PARTS];
    int joint_of[RAGDOLL_PARTS];
    int order[RAGDOLL_PARTS];
    int count = 0;
    Mat44 top = load(placement);
    frozen_world(d, top, world);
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
        RefConst<Shape> shape = capsule(a, b, kRadius[i], inverse);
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
        part.mMotionQuality = EMotionQuality::LinearCast;
        part.mObjectLayer = kMove;
        part.mFriction = 0.8f;
        part.mRestitution = 0.0f;
        part.mLinearDamping = 0.05f;
        part.mAngularDamping = 0.20f;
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

        float friction = i == kTorso || i == kUpArmR || i == kUpArmL ? 6.0f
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
    /* Only parts joined to each other never collide. */
    Ref<GroupFilterTable> filter = new GroupFilterTable(count);
    for (int k = 0; k < count; k++) {
        int parent = kBoneParent[order[k]];
        if (parent >= 0)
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

    d.ragdoll = settings->CreateRagdoll(g_group++, d.born, g_world);
    if (d.ragdoll == nullptr)
        return false;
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
    d.ease = kEase;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        for (int k = i + 1; k < RAGDOLL_PARTS; k++) {
            Vec3 from;
            if (!d.body[i].IsInvalid() && !d.body[k].IsInvalid() && !joined(i, k) && overlap(d, i, k, from) > kTouching)
                keep_apart(d, i, k);
        }
    }
    for (int n = 0; n < d.skel.count; n++)
        d.part_of_node[n] = -1;
    for (int k = 0; k < count; k++)
        d.part_of_node[d.skel.part[order[k]]] = order[k];
    remember(d);

    d.last = d.over = origin[kPelvis];
    d.lost = 0;
    if (d.floor.IsInvalid())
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

void measure(const Doll& d, RagdollState& s) {
    BodyInterface& bi = g_world->GetBodyInterface();
    bool first = true;
    s = RagdollState();
    s.built = d.built;
    s.identity_mm = d.identity_mm;
    s.identity_deg = d.identity_deg;
    if (!d.built)
        return;
    s.awake = d.ragdoll->IsActive();
    s.lowest = 1.0e6f;
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Mat44 body = body_matrix(d.body[i]);
        s.max_speed = max(s.max_speed, bi.GetLinearVelocity(d.body[i]).Length());
        s.lowest = min(s.lowest, float(bi.GetCenterOfMassPosition(d.body[i]).GetY()) - d.floor_y);
        for (int k = i + 1; k < RAGDOLL_PARTS; k++) {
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
        float over = over_limit(j, parent, body);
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

extern "C" void ragdoll_drop_all(void) {
    g_player_walk.known = false;
    for (Doll& d : g_doll)
        destroy(d);
    for (Man& man : g_man)
        remove_man(man);
}

extern "C" int ragdoll_has(void* character) {
    return find(character) >= 0;
}

extern "C" int ragdoll_spawn(void* character, float follow) {
    int slot = find(character);
    if (slot >= 0)
        return 1;
    for (int i = 0; i < kMaxDolls; i++) {
        if (!g_doll[i].live) {
            slot = i;
            break;
        }
        if (slot < 0 || g_doll[i].born < g_doll[slot].born)
            slot = i;
    }
    ensure_world();
    g_world->SetGravity(Vec3(0.0f, -kGravity * config_gravity(), 0.0f));
    Doll& d = g_doll[slot];
    destroy(d);
    if (!game_skeleton(character, &d.skel)) {
        game_log("rag %p no skeleton", character);
        return 0;
    }
    /* He is no longer one of the living. */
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
    d.built = false;
    d.born = ++g_born;
    d.checked = false;
    d.drawn = false;
    d.scanned = false;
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
    bool known = game_placement(d.skel.top, placement) != 0;
    /* The model origin is between the feet, so it is the floor under the corpse. */
    if (known)
        d.floor_y = placement[10];
    if (known && follow > 0.0f)
        watch_animation(d, placement);
    else if (known && !build(d, placement))
        destroy(d);
    else if (!known)
        game_log("rag %p waits for its first draw", character);
    return d.live;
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
    for (Doll& d : g_doll) {
        if (!d.live || d.skel.top != top)
            continue;
        if (!game_skeleton_alive(d.character, &d.skel)) {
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
        moved.SetY(0.0f);
        if (!d.scanned || moved.Length() > (d.level.IsInvalid() ? 1.0f : kRescan) || (d.look && moved.Length() > 0.5f))
            add_level(d, now);
        d.look = false;
        Mat44 world[RAG_MAX_NODES];
        Mat44 desired[RAGDOLL_PARTS];
        for (int i = 0; i < RAGDOLL_PARTS; i++)
            if (!d.body[i].IsInvalid())
                desired[i] = shown_matrix(d, i) * d.offset[i];
        /* The engine culls by the model position, so keep it with the body. */
        Mat44 anchor = load(placement);
        Vec3 pelvis = desired[kPelvis].GetTranslation();
        anchor.SetTranslation(Vec3(pelvis.GetX(), pelvis.GetY() - 0.3f, pelvis.GetZ()));
        pose(d, anchor, desired, true, world, nullptr, nullptr);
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
    if (!game_skeleton_alive(d.character, &d.skel))
        return 0;
    for (int n = 0; n < d.skel.count; n++) {
        if (_stricmp(d.name[n], name))
            continue;
        Mat44 world[RAG_MAX_NODES];
        Mat44 desired[RAGDOLL_PARTS];
        for (int i = 0; i < RAGDOLL_PARTS; i++)
            if (!d.body[i].IsInvalid())
                desired[i] = shown_matrix(d, i) * d.offset[i];
        pose(d, load(d.anchor), desired, false, world, nullptr, nullptr);
        store(place ? load(place).InversedRotationTranslation() * world[n] : world[n], m);
        return 1;
    }
    return 0;
}

namespace {

/* Moves the whole body and takes away its speed against `normal`. */
void put_back(Doll& d, Vec3Arg by, Vec3Arg normal, const char* why) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = 0; i < RAGDOLL_PARTS; i++) {
        if (d.body[i].IsInvalid())
            continue;
        Vec3 v = bi.GetLinearVelocity(d.body[i]);
        bi.SetPosition(d.body[i], bi.GetPosition(d.body[i]) + RVec3(by), EActivation::Activate);
        bi.SetLinearVelocity(d.body[i], v - normal * min(v.Dot(normal), 0.0f));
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
        Vec3 at = body_matrix(d.body[i]).GetTranslation();
        Vec3 in = d.over - at;
        in.SetY(0.0f);
        float far_off = in.Length();
        if (far_off < 0.05f)
            continue;
        in /= far_off;
        Vec3 v = bi.GetLinearVelocity(d.body[i]);
        float out = -v.Dot(in);
        if (out > 0.3f && !over_floor(d, at)) {
            bi.SetLinearVelocity(d.body[i], v + in * (out + 0.5f));
            d.look = true;
        }
    }
}

/* Keeps a thrown body inside the level. The pelvis is too thick to pass a
   surface, so one crossed from its front means the body was driven through.
   And past the last known floor there is only emptiness: the level is looked
   up again there, and when nothing turns up the body goes no further. */
void hold_inside(Doll& d) {
    Vec3 now = body_matrix(d.body[kPelvis]).GetTranslation();
    if (d.level.IsInvalid()) {
        d.last = now;
        return;
    }
    Vec3 way = now - d.last;
    float fraction;
    Vec3 normal;
    if (way.LengthSq() > 1.0e-6f && meets(d, d.last, way, fraction, normal) && way.Dot(normal) < 0.0f) {
        Vec3 back = d.last + normal * 0.02f - now;
        put_back(d, back, normal, "kept from passing a surface");
        now += back;
    }
    float under = floor_below(d, now, kDrop + 0.3f);
    if (under >= 0.0f) {
        d.over = now;
        d.ground = now.GetY() - under;
        d.lost = 0;
    } else {
        Vec3 back = d.over - now;
        back.SetY(0.0f);
        Vec3 beside = now - d.scan_at;
        beside.SetY(0.0f);
        d.lost++;
        d.look = true;
        /* Looked up here already, or not drawn for a while. */
        if (back.Length() > 0.001f && (beside.Length() <= 0.5f || d.lost > 12)) {
            if (d.caught < 5) {
                bool some = meets(d, now, Vec3(0.0f, -kDrop - 0.3f, 0.0f), fraction, normal);
                game_log("rag %p no floor at %.2f %.2f %.2f, first below %.2f facing %.2f", d.character,
                    now.GetX(), now.GetY(), now.GetZ(), some ? fraction * (kDrop + 0.3f) : -1.0f,
                    some ? normal.GetY() : 0.0f);
            }
            /* Slipped over a brink and already under that floor: moving him
               sideways alone would leave him beneath it for good. */
            float below = floor_below(d, d.over, kDrop + 0.3f);
            float floor = d.over.GetY() - below;
            if (below >= 0.0f && now.GetY() < floor)
                back.SetY(floor + kRadius[kPelvis] + 0.02f - now.GetY());
            put_back(d, back, Vec3(back.GetX(), 0.0f, back.GetZ()).Normalized(), "kept over the floor");
            now += back;
            d.lost = 0;
        }
    }
    hold_limbs(d);
    d.last = now;
}

} // namespace

extern "C" void ragdoll_advance(float seconds) {
    if (!g_world || !(seconds > 0.0f))
        return;
    Timed timed(STAT_PHYSICS);
    /* The game revives the dead, and a level change or a loaded save frees the
       characters we hold. */
    for (Doll& d : g_doll) {
        if (d.live && !game_skeleton_alive(d.character, &d.skel)) {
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
    for (int n = 0; n < kMaxSteps && g_ahead < -0.0001f; n++) {
        for (Doll& d : g_doll)
            if (d.live && d.built)
                remember(d);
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
            if (d.live && d.built)
                part_ways(d);

        /* Hard hits need substeps of 1/120 s to keep the joints shut. */
        g_world->Update(kStep, 2, g_temp, g_jobs);
        g_ahead += kStep;
        for (Doll& d : g_doll)
            if (d.live && d.built && d.ragdoll->IsActive())
                hold_inside(d);
        for (Doll& d : g_doll) {
            if (!d.live || !d.built)
                continue;
            d.age += kStep;
            if (d.ease > 0.0f) {
                d.ease -= kStep;
                set_limits(d, max(d.ease, 0.0f) / kEase);
            }
            if (d.loose > 0.0f && (d.loose -= kStep) <= 0.0f)
                free_arms(d, false);
            if (d.age < d.next_log || d.next_log > 6.0f)
                continue;
            RagdollState s;
            measure(d, s);
            game_log("rag %p t %.1f pelvis %.2f %.2f %.2f low %.2f gap %.3f flex %.0f..%.0f speed %.2f %s",
                d.character, d.age, s.pelvis[0], s.pelvis[1], s.pelvis[2], s.lowest, s.max_gap,
                s.min_flex, s.max_flex, s.max_speed, s.awake ? "moving" : "asleep");
            d.next_log += d.next_log < 1.0f ? 0.5f : 2.5f;
        }
    }
    /* Too slow a machine falls behind: that time is given up. */
    g_ahead = max(g_ahead, 0.0f);
    for (Doll& d : g_doll) {
        if (!d.live || !d.built || !game_skeleton_alive(d.character, &d.skel))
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
        apply_hit(d, push);
        return;
    }
    if (d.pending_count < kMaxPushes)
        d.pending[d.pending_count++] = push;
    if (d.burning)
        d.follow = 0.0f;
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
        /* Closest points of the path and the capsule's axis. */
        Vec3 r = p - a;
        float e = axis.LengthSq(), c = way.Dot(r), f = axis.Dot(r), b = way.Dot(axis);
        float denom = length_sq * e - b * b;
        float s = denom > 1.0e-10f ? Clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
        float t = e > 1.0e-10f ? (b * s + f) / e : 0.0f;
        if (t < 0.0f || t > 1.0f) {
            t = Clamp(t, 0.0f, 1.0f);
            s = Clamp((b * t - c) / length_sq, 0.0f, 1.0f);
        }
        float reach = kRadius[i] + margin;
        if ((p + way * s - a - axis * t).LengthSq() > reach * reach || s >= best)
            continue;
        best = s;
        *part = i;
    }
    if (best > 1.0f)
        return 0;
    *along = best;
    return 1;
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
        if (!d.live)
            continue;
        if (d.built) {
            Vec3 pelvis = body_matrix(d.body[kPelvis]).GetTranslation();
            Vec3 blow = blast(w, pelvis);
            if (blow.IsNearZero() || sheltered(d, w, pelvis))
                continue;
            if (w.lift > 0.0f && lying(d, pelvis)) {
                Vec3 up = toss(w, blow);
                apply_blow(d, up, kTossTumble);
                flail(d, Clamp((up.GetY() - kFlailFrom) / (kFlailFull - kFlailFrom), 0.0f, 1.0f));
            } else {
                apply_blow(d, blow);
            }
        } else if (d.sampled) {
            /* Killed by this very explosion: it is felt when the bodies take over. */
            Vec3 blow = blast(w, d.sample[kPelvis].GetTranslation());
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
