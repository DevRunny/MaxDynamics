/* Hooks for maxpayne.exe 1.05 (Steam) and its e2mfc.dll.
   Exe addresses are RVAs from base 0x400000, checked against the game's code.

   How the game draws a character: it asks the character for its model, sets
   the model root's local matrix to the character's place in the level, calls
   addTo to hang it into a draw list, renders, removes it and resets the root
   to identity. So a character is only "somewhere" between addTo and remove.
   The ragdoll pose is written right after addTo; the engine then builds world
   matrices and the skin palette from it on its own.

   Every room has coordinates of its own, and the renderer hands each model
   over in those of the room the camera stands in. Everything this file gives
   to the physics is in one system for the whole level (rooms.h), and what
   goes back to the game is converted again. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "game.h"
#include "wounds.h"
#include "policy.h"
#include "portal.h"
#include "rooms.h"
#include "door.h"
#include "park.h"
#include "ragdoll.h"
#include "dive.h"
#include "jump.h"
#include "knockdown.h"
#include "config.h"
#include "stats.h"
#include "version.h"
#include "weapon.h"
#include "MinHook.h"

static int g_weapon_enabled;
static int g_prone_enabled;
static void* g_interrupted_dodge;
static int guns_running(void);
static void guns_settings_changed(int enabled);
static void prone_reset(void);
static int prone_repeat(int lower, int upper);
static int player_move_intent(float direction[3]);
static void prone_tick(void* actor, void* edx, void* time);
static void guns_clear(void);
static struct GunOwner* guns_actor(void* actor);
static void guns_finish_actor(struct GunOwner* owner, void* actor);
static void guns_death(void* actor);
static void guns_frame(float dt);
static int gun_hit(void* actor, void* shooter, const char* bone);
static void gun_arm_wound(void* actor, void* shooter, const char* bone, float damage);
static int gun_pause_reaction(void* actor, struct GunOwner** ready);
static void gun_reaction_tick(struct GunOwner* owner, void* edx, void* time);
static void gun_mount(void* actor, const char* bone, const float place[12], const float relative[12]);
static int gun_idle(void* anims, void** lower, void** upper, unsigned char* copies);
static void melee_play(void* anims, void** lower, void** upper, unsigned char* copies);
static struct GunOwner* melee_source(void* shot, int swing);
static int melee_reaches(const struct GunOwner* owner);
static struct GunOwner* g_swing;
static void corpse_swing_sound(void* actor, int part, int kind);
static void wound_swing(void* projectile, void* victim, void* attacker, int dead,
                        float damage, int type, const char* bone);

enum {
    kDieRva = 0x002963F0,         /* X_Character: dies, whatever the reason */
    kCameraRva = 0x00104130,
    kCameraVtableRva = 0x003D00DC,
    kExplosionRva = 0x00308040,   /* X_Projectile explosion handler */
    kTimeVtableRva = 0x003D142C,  /* X_TimeUpdate */
    kModelVtableRva = 0x003D1074, /* KF2::KF_VertexAnimationLODs */
    kCrosshairVtableRva = 0x003D7404, /* X_Crosshair */
    kBulletRva = 0x00295EB0,      /* X_Character: a bullet hit a named bone */
    kDamageRva = 0x00295B10,      /* X_Character: subtract damage, including falls */
    kMaxHealthRva = 0x00291BD0,
    kFlightRva = 0x00307070,      /* X_Projectile: one frame of flight */
    kCreateProjectileRva = 0x0025AE10, /* X_ProjectileImplementation, slot +2C */
    kCreateMessageVtableRva = 0x003D8C50, /* X_ProjectileMessage_CreateProjectile */
    kBoneMessageVtableRva = 0x003D9698, /* X_ProjectileMessage_CreateProjectileToBone */
    kParticleCacheRva = 0x002740B0, /* X_ParticleSystemImplementation, slot +10 */
    kPlayEffectRva = 0x00268AF0,    /* play a named particle animation on its receiver */
    kParticleBoneReturn = 0x00294347, /* particle receiver asking for an attachment */
    kBoneRva = 0x00293BC0,        /* X_Character: where a named bone is */
    kSetPlaceRva = 0x00242ED0,    /* placed object: room, position, rotation */
    kRefreshRva = 0x002461C0,     /* placed object: list it in the rooms it touches */
    kSettleRva = 0x002972A0,      /* X_Character: a corpse at rest (1) or alive (0) */
    kShadowUpdateRva = 0x0028BA90, /* X_Character: update the two projected shadows */
    kShadowSettingRva = 0x0025A410,
    kCharacterShadowsRva = 0x0048F7E0, /* Advanced Settings / Character Shadows */
    kTakenAwayRva = 0x00287FE3,   /* where it returns to after a script has moved a character */
    kPlayRva = 0x00344E60,        /* a character's animations: start the chosen ones */
    kCharacterTickRva = 0x00287F20, /* X_Character simulation, one call per actor */
    kGravityStepRva = 0x0032C540,   /* gravity displacement, then velocity integration */
    kGravityCallRva = 0x0028CEF6,   /* character movement, before the collision sweep */
    kJumpRva = 0x00299820,          /* X_Character: C_Jump animation message */
    kJumpCallRva = 0x002998FA,      /* C_Jump sets velocity and arms a half-second timer */
    kJumpTimerRva = 0x0029585E,
    kAccessoriesTickRva = 0x00347590, /* skin items updated inside the character tick */
    kAccessoryBoneReturn = 0x0034772E, /* after the item's call to X_Character for its bone */
    kWeaponCheckRva = 0x0028A7DE,   /* later equipment pass tests and consumes +21D */
    kCpuCheckRva = 0x000255D0,    /* in rlmfc.dll: what the processor can do, asked once */
    kJpegRva = 0x000256ED,        /* and where that goes wrong */
    kViewRva = 0x00279E80         /* renderer: collect the rooms in sight */
};

static const unsigned char kDieSig[] = {
    0x83, 0xEC, 0x14, 0x56, 0x8B, 0xF1, 0xE8, 0x35, 0xE0, 0xFF, 0xFF, 0x8B, 0xC8
};
static const unsigned char kExplosionSig[] = {
    0x83, 0xEC, 0x24, 0x55, 0x8B, 0xE9, 0x56, 0x8D, 0x75, 0x3D, 0x57, 0x8B, 0xCE
};
static const unsigned char kCameraSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0xE7, 0xB4, 0x79, 0x00
};
static const unsigned char kBulletSig[] = {
    0x83, 0xEC, 0x0C, 0x53, 0x55, 0x56, 0x57, 0x8B, 0xF9, 0x89, 0x7C, 0x24, 0x18, 0xC7, 0x44, 0x24
};

static const unsigned char kFlightSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x62, 0x01, 0x7C, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};

static const unsigned char kBoneSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x52, 0x77, 0x7B, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};

static const unsigned char kSetPlaceSig[] = {
    0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x53, 0x89, 0x4D, 0xF8, 0x56, 0x83, 0xC1, 0x30
};
static const unsigned char kViewSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x33, 0x69, 0x7B, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};
static const unsigned char kShadowSettingSig[] = { 0xA1, 0xE0, 0xF7, 0x88, 0x00, 0xC3 };
static const unsigned char kShadowUpdateSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0xE3, 0x74, 0x7B, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};
static const unsigned char kShadowSettledSig[] = {
    0x8A, 0x86, 0x24, 0x02, 0x00, 0x00, 0x84, 0xC0, 0x0F, 0x85, 0x09, 0x09, 0x00, 0x00
};
static const unsigned char kSettleSig[] = {
    0x8A, 0x44, 0x24, 0x04, 0x53, 0x56, 0x8B, 0xF1, 0x33, 0xDB, 0x3A, 0xC3, 0x88, 0x86, 0x24, 0x02, 0x00, 0x00
};
static const unsigned char kPlaySig[] = {
    0x51, 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x10, 0x56, 0x8B, 0xF1, 0x57, 0x8B, 0xCD, 0x33, 0xFF, 0xE8
};
static const unsigned char kCreateProjectileSig[] = {
    0x6A, 0xFF, 0x68, 0xA2, 0x48, 0x7B, 0x00, 0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x64, 0x89, 0x25
};
static const unsigned char kDamageSig[] = {
    0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x48, 0x53, 0x56, 0x8B, 0xF1, 0x57, 0x89, 0x75, 0xF4, 0xE8, 0x8D
};
static const unsigned char kMaxHealthSig[] = {
    0x51, 0x56, 0x8B, 0xF1, 0xE8, 0x27, 0xFB, 0xFF, 0xFF, 0x8B, 0xC8, 0xE8, 0xC0, 0xF4, 0xE9, 0xFF
};
static const unsigned char kParticleCacheSig[] = {
    0x64, 0xA1, 0, 0, 0, 0, 0x6A, 0xFF, 0x68, 0x7B, 0x64, 0x7B, 0, 0x50, 0xA0, 0x78, 0x41, 0x8B, 0
};
static const unsigned char kPlayEffectSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x10, 0x5A, 0x7B, 0, 0x64, 0xA1, 0, 0, 0, 0
};
static const unsigned char kCharacterTickSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x2F, 0x74, 0x7B, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};
static const unsigned char kGravityStepSig[] = {
    0x8B, 0x44, 0x24, 0x04, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10, 0x8B, 0xF1, 0x33, 0xC9
};
static const unsigned char kGravityCallSig[] = {
    0x53, 0x8D, 0x55, 0xAC, 0x52, 0x8D, 0x8F, 0x04, 0x04, 0, 0, 0xE8, 0x3A, 0xF6, 0x09, 0
};
static const unsigned char kJumpSig[] = {
    0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14, 0x56, 0x57, 0x8B, 0xF9, 0x8D, 0xB7, 0x04, 0x04, 0, 0
};
static const unsigned char kJumpCallSig[] = {
    0xE8, 0xA1, 0x2C, 0x09, 0, 0x68, 0, 0, 0, 0x3F, 0x8B, 0xCF, 0xE8, 0x35, 0xBF, 0xFF, 0xFF
};
static const unsigned char kJumpTimerSig[] = {
    0x8B, 0x44, 0x24, 0x04, 0x89, 0x81, 0x28, 0x02, 0, 0, 0xC2, 0x04, 0
};
static const unsigned char kAccessoriesTickSig[] = {
    0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0xD0, 0x44, 0x7C, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};
static const unsigned char kWeaponCheckSig[] = {
    0x8A, 0x86, 0x1D, 0x02, 0, 0, 0x84, 0xC0, 0x89, 0x75, 0xEC, 0x0F,
    0x84, 0x40, 0x12, 0, 0, 0xC6, 0x86, 0x1D, 0x02, 0, 0, 0
};
static const unsigned char kRefreshSig[] = {
    0x6A, 0xFF, 0x68, 0x42, 0x3A, 0x7B, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00
};

/* Character: health float at +0x2B3, weapon id at +0x2A9, skeleton through
   +0x53C -> +0x111 -> LOD 0 -> +0x111 -> [0].
   P_BaseObject: first child +0x8, name +0x1C, local 3x4 +0x2C, world +0x5C,
   next sibling +0xEC, parent +0xF4. */
enum {
    kHealthOff = 0x2B3,
    kWeaponOff = 0x2A9,   /* both live in the properties block at +0x22E */
    kSettledOff = 0x224,  /* native shadow update detaches both projections when set */
    kDeadOff = 0x235,     /* the byte the game sets when he dies */
    kDeathMode = 0x2E5,   /* C_Kill(1) selects custom death 1 at properties +0xB7 */
    kCustomDeath1 = 7,
    kPlacedOff = 0x1E,    /* the placed object inside him */
    kPlaceOff = 0x4E,     /* its rotation and position, 12 floats */
    kRoomOff = 0x7E,      /* and its room */
    kJumpTimerOff = 0x228,
    kGravityOff = 0x404,  /* embedded motion, acceleration at +1, velocity at +0xD */
    kGravityY = 0x05,
    kVelocityY = 0x11,
    kIdOff = 0x198,       /* the number projectiles know their shooter by */
    kCharacterTable = 0x4B84CD, kCharacterCapacity = 0x4B84D1,
    kCharacterStride = 13, kCharacterName = 4, kCharacterOccupied = 12,
    kParticlesOff = 0x15B, /* X_Character's particle receiver */
    kParticlesHead = 0x04, /* its most recently attached particle system */
    kParticleManager = 0x16,
    kParticleBone = 0x377, /* mount name copied into a playing effect */
    kCharacterProjectiles = 0x180, /* X_Character projectile receiver's system */
    kAccessoriesOff = 0x39C, /* backpack, pouches and other skin items */
    kAccessoriesOwner = 0x1C, /* character queried by the accessories for each mount */
    kAnimsOff = 0x3A0,    /* what plays his animations */
    kSkinOff = 0x718,     /* X_Character's database skin */
    kSkinCastsShadow = 0x76,
    kSkinName = 0x04,     /* text in the skin's first engine string */
    kSkinRadius = 0x4C,   /* CapsuleRadius */
    kAutoAimTarget = 0x71,
    kUpdateEquipment = 0x21D,
    kChoiceTransition = 0x01,
    kChoiceBlend = 0x05,
    kChoiceStarts = 0x09, /* an animation chosen for him: it is to be started, */
    kChoiceNumber = 0x0A, /* its number, */
    kChoiceTime = 0x16,
    kChoiceSpeaks = 0x1C, /* and its messages, sounds among them, start as well */
    kChoiceMessageNumber = 0x1D,
    kChoiceBytes = 0x25, /* final field is the message time at +0x21 */
    kShotAxesOff = 0x6D,  /* projectile's placed object, rotation followed by position */
    kShotPosOff = 0x91,   /* projectile: place in the level */
    kShotRoomOff = 0x9D,  /* and its room */
    kShotSystemOff = 0x16F,
    kCharacterHitBegin = 0x291, /* pointers to the projectile's CharacterHit messages */
    kCharacterHitEnd = 0x295,
    kCreateName = 0x30,   /* inline projectile name, 28 bytes */
    kCreateCount = 0x4C,
    kCreateBone = 0x51,
    kShotOwnerOff = 0x1FD,
    kShotTypeOff = 0x1F1, /* projectile: the database entry it was made from */
    kTypeName = 0x04,     /* projectile type's first engine string, without .txt */
    kTypeExplosionsOff = 0x66, /* consecutive CollisionExplosion and DelayedExplosion bytes */
    kTypeHarmsOff = 0x74, /* and in that entry: DamagesCharacter */
    kShotWayOff = 0x20E,  /* projectile: velocity, in its room */
    kSkelOff = 0x53C,
    kCrosshair = 0x540, /* embedded X_Crosshair in X_Character */
    kCrosshairMesh = 0x166, /* current weapon's KF2 root in X_Crosshair */
    kListOff = 0x111,
    kChild = 0x08,
    kName = 0x1C,
    kLocal = 0x2C,
    kWorld = 0x5C,
    kNext = 0xEC,
    kParent = 0xF4,
    kCamActorDelta = 0x17C,
    kCamPaths = 0x64E,    /* player camera: what plays camera paths */
    kPathNow = 0x13F,     /* there: the path being played */
    kPathObject = 0x143,  /* the object it goes along with */
    kPathTarget = 0x147,  /* or the player as the camera sees him */
    kPathParented = 0x14B,
    kPathOnPlayer = 0x14C,
    kCameraMatrix = 0x30,
    kViewRoom = 0x60,     /* the renderer is a placed camera: its room */
    kViewScene = 0x5B4,   /* and the list it draws */
    kViewPassBegin = 0x5DC,
    kViewPassEnd = 0x5E0,
    kViewPassIndex = 0x5F8,
    kViewPassBytes = 0x74
};

/* Room: level +0x4, exits +0x10..+0x14, bounds +0x38 and +0x44. Level: rooms
   +0x8..+0xC. Exit: normal +0x18, the turn and shift into the next room +0x24,
   its description +0x80 with the number of that room, corners +0x8C..+0x90. */
enum {
    kRoomLevel = 0x04,
    kRoomExits = 0x10,
    kRoomMeshes = 0x2C, kLevelMeshes = 0x18,
    kRoomBounds = 0x38,
    kLevelRooms = 0x08,
    kExitNormal = 0x18,
    kExitMatrix = 0x24,
    kExitTarget = 0x80,
    kExitCorners = 0x8C,
    kTargetRoom = 0x184
};

typedef void (__fastcall *AddToFn)(void* object, void* edx, void* container);
#include "game_common.inl"
static void* g_camera;
static void* g_player;
static void* g_camera_orig;
typedef void (__fastcall *ExplodeFn)(void* projectile, void* edx, void* message);
static ExplodeFn g_explode;
typedef int (__fastcall *BulletFn)(void* character, void* edx, float damage, int type, void* shooter, void* bone);
static BulletFn g_bullet;
typedef float (__fastcall *MaxHealthFn)(void* actor, void* edx);
typedef unsigned char (__fastcall *DamageFn)(void* actor, void* edx, float amount, int type);
static MaxHealthFn g_max_health;
static DamageFn g_damage;
typedef int (__fastcall *FlightFn)(void* projectile, void* edx, void* time);
static FlightFn g_flight;
typedef void (__fastcall *CreateProjectileFn)(void* system, void* edx, void* message, unsigned owner,
    void* room, const float* from, const float* at, const float* axes, void* extra);
static CreateProjectileFn g_create_projectile;
typedef void (__fastcall *ParticleFn)(void* self, void* edx, const void* request);
static ParticleFn g_cache_particle, g_play_effect;
typedef void (__fastcall *BoneFn)(void* character, void* edx, const char* name, float* out, int flag);
static BoneFn g_bone;
typedef void (__fastcall *DieFn)(void* character, void* edx);
static DieFn g_die;
static AddToFn g_add_to;
static ThisFn g_remove;
static ThisFn g_shadow_update;
static int g_dive_enabled;
static int g_near_enabled; /* All required hooks were installed at startup. */
static int g_near_active;
typedef void (__fastcall *CharacterTickFn)(void* character, void* edx, void* time);
static CharacterTickFn g_character_tick;
typedef void (__fastcall *JumpFn)(void* actor, void* edx, void* message);
static JumpFn g_jump_start;
static void* g_jump_player;
static enum JumpKind g_jump_kind;
typedef void (__fastcall *GravityStepFn)(void* motion, void* edx, float* delta, const void* time);
static GravityStepFn g_gravity_step;
static int g_jump_enabled;
static struct JumpState {
    void* actor;
    JumpRise rise;
    int pending, trace;
    float start, peak;
} g_jump, g_vinnie_jump;
static struct JumpFrame {
    void* actor;
    const void* time;
} *g_jump_frame;
typedef void (__fastcall *AccessoriesTickFn)(void* items, void* edx, void* time, void* placed);
static AccessoriesTickFn g_accessories_tick;
static int g_knock_enabled;
/* Which facilities exist is fixed at boot. Which ones are used is not. */
static struct {
    int weapons, prone, jump, knock, dive, wounds, pools, shadows;
} g_ready;
static void clear_wounds(void);
static int g_finishing_knock;
/* Log the input to the dive detector even when no dive is recognized. */
static struct {
    DWORD tick;
    int calls, matches, starts, drawn;
    int lower, upper, slow;
    float time4, time10, speed;
    void* player;
    void* top;
} g_dive_trace;
static ThisFn g_invalidate;
static ThisFn g_calc_world;
typedef void (__fastcall *SetPlaceFn)(void* placed, void* edx, void* room, const float* at, const float* axes);
static SetPlaceFn g_set_place;
static ThisFn g_refresh;
typedef void (__fastcall *SettleFn)(void* character, void* edx, int still);
static SettleFn g_settle;
typedef void (__fastcall *PlayFn)(void* anims, void* edx, void* lower, void* upper, int keep, int turn);
static PlayFn g_play;
typedef void* (__fastcall *ViewFn)(void* view, void* edx);
typedef void (__fastcall *RenderSceneFn)(void* scene, void* edx, void* camera);
typedef unsigned char (__fastcall *DoesRenderFn)(void* scene, void* edx);
static ViewFn g_view_begin;
static RenderSceneFn g_render_scene;
static DoesRenderFn g_does_render;
static void* g_view;
static void* g_view_scene;
static const void* g_floor_crosshair;
static int g_view_reticle;
/* From the coordinates the frame is drawn in into the common ones. */
static float g_draw[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
static HANDLE g_log = INVALID_HANDLE_VALUE;
static LARGE_INTEGER g_qpc_freq;
static LONGLONG g_qpc_prev;
static int g_hooks;

/* Last level placement of every character model the renderer has drawn. */
enum { kPlaces = 128 };
static struct Place {
    const void* top;
    float m[12];
    DWORD tick;
} g_place[kPlaces];

/* The dead the mod has moved, or may: where it left each of them, and where
   the game wanted him. */
enum { kBodies = 128 };
static struct Body {
    void* character;
    unsigned char* room;        /* where the mod left him */
    float place[12];            /* in that room's coordinates */
    float left[3];              /* the same in the common ones */
    float found[3];             /* and where that move found him */
    unsigned char* game_room;   /* NULL until the game has moved him */
    float game_place[12];
    int settled;                /* the mod has told the game that he is a corpse */
    DWORD since;                /* when the mod got him */
    int updates;                /* and how often the game has animated him since */
    float at[3];                /* his pelvis */
    float ground;               /* and the floor under it */
    int watched;                /* a camera goes along with him, */
    float eye[3], eye_speed[3]; /* and this is where it takes him to be */
} g_body[kBodies];
static int g_next_body;

static const float kStands = 0.97f;     /* a character's own place is this far above his feet */
static const float kEyeTime = 0.2f;     /* seconds a camera is behind the body it watches */
static float g_world_dt;                /* the last frame, in the time of the world */
static const void* g_landing_time;      /* borrowed only during the camera's physics step */

/* A paused enemy can still have a hit queued when he gets up. Track the
   original animation owner separately from the weapon, which can change
   hands or disappear as a result of the very same shot. */
static struct PhysicalHit {
    void *actor, *anims, *skeleton;
    unsigned number;
    float remaining;
} g_physical_hit[kBodies];

/* Which of the models drawn are men, and the bones that say where one stands. */
enum { kModels = 256 };
static struct Model {
    const void* top;
    unsigned char* skel;        /* NULL: not a man */
    unsigned char* pelvis;
    unsigned char* head;
    unsigned char* knee[2];
    unsigned char *foot[2], *toe[2];
    int feet_checked;
    DWORD tick;
} g_model[kModels];

#include "crash_log.inl"

void game_log(const char* fmt, ...) {
    char line[1200];
    char text[1000];
    wchar_t path[MAX_PATH];
    SYSTEMTIME st;
    va_list ap;
    DWORD wrote;
    int n;
    if (!config_log())
        return;
    if (g_log == INVALID_HANDLE_VALUE) {
        DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (len == 0 || len >= MAX_PATH)
            return;
        if (wcsrchr(path, L'\\'))
            *wcsrchr(path, L'\\') = 0;
        if (wcslen(path) + 20 >= MAX_PATH)
            return;
        wcscat_s(path, MAX_PATH, L"\\MaxDynamics.log");
        g_log = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (g_log == INVALID_HANDLE_VALUE)
            return;
        crash_open(g_log);
    }
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    GetLocalTime(&st);
    n = snprintf(line, sizeof line, "%02u:%02u:%02u %s\r\n",
        st.wHour, st.wMinute, st.wSecond, text);
    if (n > 0 && n < (int)sizeof line)
        WriteFile(g_log, line, (DWORD)n, &wrote, NULL);
}

static int large_address_flag(const BYTE* base) {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS nt;
    if (!base || !rd(base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < (LONG)sizeof dos || dos.e_lfanew > 0x100000 ||
        !rd(base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE)
        return -1;
    return !!(nt.FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE);
}

static void log_session(void) {
    if (!config_log()) return;
    game_log("MaxDynamics %s, build %s %s", MAXDYNAMICS_VERSION, __DATE__, __TIME__);
    game_log("diagnostics: crash log %s, large_address_aware=%d graphics=%s",
        g_crash.output ? "ready" : "unavailable",
        large_address_flag((const BYTE*)GetModuleHandleW(NULL)),
        g_crash.backend ? g_crash.backend : "initializing");
}

static void reset_jumps(void) {
    g_jump_player = NULL;
    memset(&g_jump, 0, sizeof g_jump);
    memset(&g_vinnie_jump, 0, sizeof g_vinnie_jump);
}

/* ---- guarded memory ---------------------------------------------------- */

static int wr(void* p, const void* in, size_t n) {
    __try {
        memcpy(p, in, n);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void node_name(const void* node, char* out, int cap) {
    read_text((const char*)rd_ptr(node, kName), out, cap);
}

void game_node_name(const void* node, char* out, int cap) {
    node_name(node, out, cap);
}

static int matrix_ok(const float m[12]) {
    int i;
    for (i = 0; i < 12; i++)
        if (!(m[i] > -1.0e5f && m[i] < 1.0e5f))
            return 0;
    for (i = 0; i < 9; i += 3) {
        float l = m[i] * m[i] + m[i + 1] * m[i + 1] + m[i + 2] * m[i + 2];
        if (l < 0.25f || l > 4.0f)
            return 0;
    }
    return 1;
}

/* Class name check through the MSVC type information of the object. */
static int is_a(const void* object, const char* want) {
    unsigned char* vtable = rd_ptr(object, 0);
    unsigned char* locator = vtable ? rd_ptr(vtable - 4, 0) : NULL;
    unsigned char* hierarchy = rd_ptr(locator, 16);
    unsigned char* bases = rd_ptr(hierarchy, 12);
    size_t length = strlen(want) + 1;
    int count = 0, i;
    if (!bases || !rd(hierarchy + 8, &count, 4) || count < 1 || count > 16)
        return 0;
    for (i = 0; i < count; i++) {
        unsigned char* type = rd_ptr(rd_ptr(bases, i * 4), 0);
        char name[64];
        if (type && rd(type + 8, name, length) && !memcmp(name, want, length))
            return 1;
    }
    return 0;
}

static void class_name(const void* object, char* out, int cap) {
    unsigned char* vtable = rd_ptr(object, 0);
    unsigned char* type = rd_ptr(rd_ptr(vtable ? vtable - 4 : NULL, 0), 12);
    int i;
    out[0] = 0;
    for (i = 0; type && i + 1 < cap; i++) {
        char c = 0;
        if (!rd(type + 8 + i, &c, 1) || !c)
            break;
        out[i] = c;
        out[i + 1] = 0;
    }
}

static int is_model(const void* object) {
    unsigned char* vtable = rd_ptr(object, 0);
    return g_base && vtable == g_base + kModelVtableRva;
}

/* ---- engine access ------------------------------------------------------ */

void game_read_local(const void* node, float m[12]) {
    if (!rd((const unsigned char*)node + kLocal, m, 48) || !matrix_ok(m)) {
        static const float identity[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
        memcpy(m, identity, 48);
    }
}

void game_write_local(void* node, const float m[12]) {
    if (node && matrix_ok(m))
        wr((unsigned char*)node + kLocal, m, 48);
}

void game_write_top(void* node, const float m[12]) {
    float back[12], local[12];
    rooms_invert(g_draw, back);
    rooms_compose(back, m, local);
    game_write_local(node, local);
}

void game_invalidate(void* node) {
    if (!node || !g_invalidate)
        return;
    __try {
        g_invalidate(node, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

int game_model_world(void* node, float m[12]) {
    if (!node || !g_calc_world)
        return 0;
    __try {
        g_calc_world(node, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return rd((const unsigned char*)node + kWorld, m, 48) && matrix_ok(m);
}

int game_engine_world(void* node, float m[12]) {
    if (!game_model_world(node, m))
        return 0;
    rooms_compose(g_draw, m, m);
    return 1;
}

int game_cached_world(void* node, float m[12]) {
    if (!node || !rd((const unsigned char*)node + kWorld, m, 48) || !matrix_ok(m))
        return 0;
    rooms_compose(g_draw, m, m);
    return 1;
}

static int health_of(const void* character, float* hp) {
    return character && rd((const unsigned char*)character + kHealthOff, hp, 4)
        && *hp == *hp && *hp > -1.0e4f && *hp < 1.0e5f;
}

/* P_LODObject::getLODObject(0) is *(*(this+0x11C) + 4). */
static unsigned char* skeleton_of(const void* character) {
    unsigned char* a = rd_ptr(character, kSkelOff);
    unsigned char* b = rd_ptr(a, kListOff);
    unsigned char* table = rd_ptr(b, 0x11C);
    unsigned char* lod = rd_ptr(table, 4);
    unsigned char* list = rd_ptr(lod, kListOff);
    unsigned char* skel = rd_ptr(list, 0);
    char name[96];
    node_name(skel, name, sizeof name);
    return strstr(name, "skeleton") ? skel : NULL;
}

static unsigned char* model_of(unsigned char* node) {
    int i;
    for (i = 0; node && i < 16; i++) {
        if (is_model(node))
            return node;
        node = rd_ptr(node, kParent);
    }
    return NULL;
}

int game_skeleton(void* character, struct GameSkeleton* out) {
    static const int needed[] = { 0, 1, 2, 3, 4, 6, 7, 9, 10, 12, 13 };
    unsigned char* skel = skeleton_of(character);
    struct { unsigned char* node; int parent; } stack[RAG_MAX_NODES];
    int top = 0, i;
    memset(out, 0, sizeof *out);
    for (i = 0; i < RAGDOLL_PARTS; i++)
        out->part[i] = -1;
    out->neck = out->toe[0] = out->toe[1] = -1;
    if (!skel)
        return 0;
    out->top = model_of(skel);
    if (!out->top)
        return 0;
    stack[top].node = skel;
    stack[top++].parent = -1;
    while (top > 0 && out->count < RAG_MAX_NODES) {
        unsigned char* node = stack[--top].node;
        int parent = stack[top].parent;
        int index = out->count++;
        unsigned char* child = rd_ptr(node, kChild);
        char name[32];
        out->node[index] = node;
        out->parent[index] = parent;
        node_name(node, name, sizeof name);
        for (i = 0; i < RAGDOLL_PARTS; i++)
            if (out->part[i] < 0 && !_stricmp(name, kBoneName[i]))
                out->part[i] = index;
        if (!_stricmp(name, "Neck"))
            out->neck = index;
        if (!_stricmp(name, "Toe-R"))
            out->toe[0] = index;
        if (!_stricmp(name, "Toe-L"))
            out->toe[1] = index;
        while (child && top < RAG_MAX_NODES) {
            stack[top].node = child;
            stack[top++].parent = index;
            child = rd_ptr(child, kNext);
        }
    }
    for (i = 0; i < (int)(sizeof needed / sizeof needed[0]); i++) {
        if (out->part[needed[i]] < 0) {
            static void* reported;
            if (reported != character)
                game_log("skeleton %p has no %s", character, kBoneName[needed[i]]);
            reported = character;
            return 0;
        }
    }
    return 1;
}

/* Scripts keep some characters at a tenth of a point of health, so health alone
   does not tell; the game's own mark does. */
static int marked_dead(const void* character) {
    unsigned char dead = 0;
    return rd((const unsigned char*)character + kDeadOff, &dead, 1) && dead;
}

int game_is_dead(const void* character) {
    float hp;
    return health_of(character, &hp) && (hp <= 0.0f || marked_dead(character));
}

/* The Finito brothers share a health class with ordinary enemies. Use
   the full campaign skin names and recheck them when actors are reused. */
int game_boss(void* character) {
    static const char* const names[] = {
        "finito_brother", "finito_brother2", "muerte_rico", "dawn_candy",
        "gognitti_vinnie", "lupino_jack", "frankie_the_bat", "boris_dime",
        "henchman_01", "henchman_02", "henchman_03", "bb"
    };
    const char* name;
    if (!character || character == g_player)
        return 0;
    name = (const char*)rd_ptr(rd_ptr(character, kSkinOff), kSkinName);
    if (!name)
        return 0;
    __try {
        /* Skip string comparisons for the common C1_ through C7_ skins. */
        int initial = (unsigned char)name[0] | 0x20;
        for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
            if (names[i][0] == initial && !_stricmp(name, names[i]))
                return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

/* Michelle has AutoAimTarget set. The prologue kills her in a staging
   room, teleports her onto the bed and asks for michelle_dead.kf2 again.
   The nightmare bedrooms also use this custom pose. Read the current
   skin every time, as a level load can reuse the character address. */
static int michelle_skin(const void* skin) {
    const char* text = (const char*)rd_ptr(skin, kSkinName);
    __try {
        return text && (*text == 'm' || *text == 'M') && !_stricmp(text, "michelle_payne");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static int scripted_bed_pose(const void* actor) {
    int mode;
    return actor && actor != g_player && rd((const unsigned char*)actor + kDeathMode, &mode, sizeof mode) &&
        mode == kCustomDeath1 && michelle_skin(rd_ptr(actor, kSkinOff));
}

/* The container handlers and the open crane deck carry their operators
   as part of the level script. Death can also animate the machinery.
   Steam 1.05 looks up the character and its full level name at 00459550
   and 00459590. Free slots contain list links. Recheck ownership on load. */
static int scripted_driver(const void* actor) {
    unsigned id, capacity;
    unsigned char *table, *slot, occupied;
    const char* name;
    if (!actor || actor == g_player || !g_base ||
        !rd((const unsigned char*)actor + kIdOff, &id, sizeof id) ||
        !rd(g_base + kCharacterCapacity, &capacity, sizeof capacity) ||
        id >= capacity || id > 0xffff || !(table = rd_ptr(g_base, kCharacterTable)))
        return 0;
    slot = table + id * kCharacterStride;
    if (!rd(slot + kCharacterOccupied, &occupied, 1) || occupied != 1 || rd_ptr(slot, 0) != actor)
        return 0;
    name = (const char*)rd_ptr(slot, kCharacterName);
    __try {
        if (name && name[0] == ':' && name[1] == ':') {
            if (!_stricmp(name, "::10_Containers1::truck01::enemy01")) return 1;
            if (!_stricmp(name, "::11_Containers2::truck01::enemy01")) return 2;
            if (!_stricmp(name, "::cr::ride::enemy02")) return CAB_RIDE;
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int game_skeleton_matches(void* character, const struct GameSkeleton* skel) {
    char name[32];
    if (skeleton_of(character) != (unsigned char*)skel->node[0])
        return 0;
    if (model_of((unsigned char*)skel->node[0]) != (unsigned char*)skel->top)
        return 0;
    node_name(skel->node[skel->part[0]], name, sizeof name);
    return !_stricmp(name, "Pelvis");
}

int game_skeleton_alive(void* character, const struct GameSkeleton* skel) {
    return game_is_dead(character) && game_skeleton_matches(character, skel) && !scripted_bed_pose(character);
}

int game_placement(const void* top, float out[12]) {
    int i;
    for (i = 0; i < kPlaces; i++) {
        if (g_place[i].top == top) {
            memcpy(out, g_place[i].m, 48);
            return 1;
        }
    }
    return 0;
}

/* ---- level geometry ------------------------------------------------------ */

/* Virtual slots shared by the DX8, DX11 and reference buffer classes. */
enum { kSlotGetPosition = 28, kSlotGetVertexIndex = 12 };

typedef int (__fastcall *MeshCountFn)(void* object, void* edx);
typedef void* (__fastcall *MeshFn)(void* object, void* edx, int index);
typedef void (__fastcall *PositionFn)(void* buffer, void* edx, float* out, int vertex);
typedef int (__fastcall *IndexFn)(void* buffer, void* edx, int triangle, int corner);

static MeshCountFn g_mesh_count;
static MeshFn g_mesh;
static void* g_scene;

/* The view adds objects while drawing it. Always walk the current scene and
   ask for fresh transforms and buffers. Only the expensive decoded vertices
   and faces of an unchanged mesh are shared between queries in this pass.
   The bounded pools fall back to streaming when full. */
enum { kBounds = 4096, kVertices = 65536, kLevelFaces = 32768 };
struct LevelFace {
    float lo[3], hi[3];
    unsigned short v[3];
};
static struct {
    unsigned pass;
    int vertices, faces;
    struct {
        const void* table;
        unsigned pass;
        int kind;
    } types[128];
    float point[kVertices][3];
    struct LevelFace face[kLevelFaces];
} g_geometry;
static const float kSmall = 0.45f;
static struct Bounds {
    const void *object, *mesh, *vb, *tb;
    int vertices, triangles;
    float world[12], lo[3], hi[3];
    unsigned pass;
    float (*point)[3];
    struct LevelFace* face;
    int decoded;
} g_bounds[kBounds];

static void geometry_pass(void) {
    g_geometry.vertices = g_geometry.faces = 0;
    if (!++g_geometry.pass) {
        memset(g_bounds, 0, sizeof g_bounds);
        memset(g_geometry.types, 0, sizeof g_geometry.types);
    }
}

static void geometry_reset(void* scene) {
    g_scene = scene;
    if (!scene)
        g_view_scene = NULL;
    geometry_pass();
}

/* All instances of one engine class have the same RTTI. The object's name,
   attachment and contents can differ, so check those separately every time. */
enum { kOtherClass, kSolidClass, kVerticesClass, kTrianglesClass };
static int geometry_class(const void* object) {
    static const char* const kSkip[] = {
        ".?AVX_CharacterShadow@@", ".?AVX_DecalMeshCombination@@", ".?AVP_Sprite@@",
        ".?AVX_AdvSprite@@", ".?AVX_SpriteDivider@@", ".?AVP_Text@@"
    };
    const void* table = rd_ptr(object, 0);
    int slot = ((size_t)table >> 3) % 128;
    int i, kind = kOtherClass;
    if (!table)
        return kOtherClass;
    if (g_geometry.types[slot].pass == g_geometry.pass && g_geometry.types[slot].table == table)
        return g_geometry.types[slot].kind;
    if (is_a(object, ".?AVP_VertexBuffer@@"))
        kind = kVerticesClass;
    else if (is_a(object, ".?AVP_TriangleBuffer@@"))
        kind = kTrianglesClass;
    else if (is_a(object, ".?AVP_VirtualObject@@")) {
        kind = kSolidClass;
        for (i = 0; i < (int)(sizeof kSkip / sizeof kSkip[0]); ++i)
            if (is_a(object, kSkip[i])) {
                kind = kOtherClass;
                break;
            }
    }
    g_geometry.types[slot].table = table;
    g_geometry.types[slot].pass = g_geometry.pass;
    g_geometry.types[slot].kind = kind;
    return kind;
}

/* Things found on a character when he died: his backpack, the gun in his hand.
   They move with the body, so for a corpse they are never part of the level. */
enum { kCarried = 64 };
static const float kCarriedSize = 1.2f;
static const float kTouch = 0.22f;
static struct Carried {
    const void* object;
    const void* owner;
} g_carried[kCarried];
static int g_next_carried;

struct Gather {
    void* character;
    const float* body;
    int points;
    const float* center;
    float reach, depth;
    float* out;
    int max, count;
    int nodes;
};

static int near_box(const struct Gather* g, const float lo[3], const float hi[3]) {
    return lo[0] <= g->center[0] + g->reach && hi[0] >= g->center[0] - g->reach
        && lo[1] <= g->center[1] + 2.0f && hi[1] >= g->center[1] - g->depth
        && lo[2] <= g->center[2] + g->reach && hi[2] >= g->center[2] - g->reach;
}

static int carried(const void* object) {
    int i;
    for (i = 0; i < kCarried; i++)
        if (g_carried[i].object == object && g_carried[i].owner)
            return game_is_dead(g_carried[i].owner);
    return 0;
}

/* Is this a small thing on the body? */
static int worn(struct Gather* g, const void* object, const float lo[3], const float hi[3]) {
    static int said;
    float size = fmaxf(hi[0] - lo[0], fmaxf(hi[1] - lo[1], hi[2] - lo[2]));
    char name[48], kind[64];
    int i, k;
    if (size > 2.5f)
        return 0;
    for (i = 0; i < g->points; i++) {
        float d = 0.0f;
        for (k = 0; k < 3; k++) {
            float p = g->body[i * 3 + k];
            float off = p < lo[k] ? lo[k] - p : p > hi[k] ? p - hi[k] : 0.0f;
            d += off * off;
        }
        if (d < kTouch * kTouch)
            break;
    }
    if (i == g->points)
        return 0;
    if (said < 60) {
        said++;
        node_name(object, name, sizeof name);
        class_name(object, kind, sizeof kind);
        game_log("%p touches '%s' %s %.2f x %.2f x %.2f: %s", g->character, name, kind,
            hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], size <= kCarriedSize ? "his own" : "level");
    }
    if (size > kCarriedSize)
        return 0;
    /* A living player's weapon must not enter the corpse equipment cache. */
    if (g->character == g_player && !game_is_dead(g_player))
        return 1;
    for (i = 0; i < kCarried; i++)
        if (g_carried[i].object == object)
            break;
    if (i == kCarried) {
        i = g_next_carried;
        g_next_carried = (g_next_carried + 1) % kCarried;
    }
    g_carried[i].object = object;
    g_carried[i].owner = g->character;
    return 1;
}

static void gather_mesh(struct Gather* g, void* object, void* mesh, const float world[12]) {
    static float scratch[kVertices][3];
    float (*point)[3];
    unsigned char* a = rd_ptr(mesh, 0x18);
    unsigned char* b = rd_ptr(mesh, 0x1C);
    unsigned char* vb;
    unsigned char* tb;
    struct Bounds* cached;
    float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
    int vertices = 0, triangles = 0, t, k, c, same;

    cached = &g_bounds[(((size_t)mesh >> 4) ^ ((size_t)object >> 9)) % kBounds];
    if (!a || !b || a == b)
        return;
    vb = geometry_class(a) == kVerticesClass ? a : b;
    tb = vb == a ? b : a;
    if ((vb != a && geometry_class(vb) != kVerticesClass) || geometry_class(tb) != kTrianglesClass
        || !rd(vb + 8, &vertices, 4) || !rd(tb + 8, &triangles, 4)
        || vertices < 3 || vertices > kVertices || triangles < 1 || triangles > 100000)
        return;
    same = cached->pass == g_geometry.pass && cached->mesh == mesh && cached->object == object &&
        cached->vb == vb && cached->tb == tb &&
        vertices == cached->vertices && triangles == cached->triangles && !memcmp(cached->world, world, 48);
    if (same && !g->points && !near_box(g, cached->lo, cached->hi))
        return;
    __try {
        PositionFn position = (PositionFn)(*(void***)vb)[kSlotGetPosition];
        IndexFn index = (IndexFn)(*(void***)tb)[kSlotGetVertexIndex];
        point = same ? cached->point : NULL;
        if (!point) {
            point = vertices <= kVertices - g_geometry.vertices ? g_geometry.point + g_geometry.vertices : scratch;
            for (t = 0; t < vertices; t++) {
                float p[3];
                position(vb, NULL, p, t);
                for (c = 0; c < 3; c++) {
                    point[t][c] = world[c] * p[0] + world[3 + c] * p[1] + world[6 + c] * p[2] + world[9 + c];
                    if (!(point[t][c] > -1.0e5f && point[t][c] < 1.0e5f))
                        return;
                    if (point[t][c] < lo[c]) lo[c] = point[t][c];
                    if (point[t][c] > hi[c]) hi[c] = point[t][c];
                }
            }
            if (point != scratch)
                g_geometry.vertices += vertices;
            cached->object = object;
            cached->mesh = mesh;
            cached->vb = vb;
            cached->tb = tb;
            cached->vertices = vertices;
            cached->triangles = triangles;
            memcpy(cached->world, world, 48);
            memcpy(cached->lo, lo, sizeof lo);
            memcpy(cached->hi, hi, sizeof hi);
            cached->pass = g_geometry.pass;
            cached->point = point == scratch ? NULL : point;
            cached->face = NULL;
            cached->decoded = 0;
        } else {
            memcpy(lo, cached->lo, sizeof lo);
            memcpy(hi, cached->hi, sizeof hi);
        }
        if (worn(g, object, lo, hi))
            return;
        /* Weapons, clips and other small items are not obstacles. */
        if (!near_box(g, lo, hi)
            || (hi[0] - lo[0] < kSmall && hi[1] - lo[1] < kSmall && hi[2] - lo[2] < kSmall))
            return;
        if (!cached->face && cached->point && triangles <= kLevelFaces - g_geometry.faces) {
            cached->face = g_geometry.face + g_geometry.faces;
            g_geometry.faces += triangles;
        }
        /* A shorter first query may stop before the rest of the mesh is
           decoded. Publish each face only after all three indices pass. */
        for (t = 0; t < triangles && g->count < g->max; t++) {
            struct LevelFace local;
            struct LevelFace* face = cached->face ? cached->face + t : &local;
            unsigned short* v = face->v;
            if (t >= cached->decoded) {
                for (k = 0; k < 3; k++) {
                    int vertex = index(tb, NULL, t, k);
                    if (vertex < 0 || vertex >= vertices)
                        return;
                    v[k] = (unsigned short)vertex;
                }
                for (c = 0; c < 3; c++) {
                    face->lo[c] = fminf(point[v[0]][c], fminf(point[v[1]][c], point[v[2]][c]));
                    face->hi[c] = fmaxf(point[v[0]][c], fmaxf(point[v[1]][c], point[v[2]][c]));
                }
                if (cached->face)
                    ++cached->decoded;
            }
            if (!near_box(g, face->lo, face->hi))
                continue;
            for (k = 0; k < 3; k++)
                memcpy(g->out + g->count * 9 + k * 3, point[v[k]], 12);
            g->count++;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

/* Things with triangles that a body must not rest on or bump into. */
static int not_solid(const void* object) {
    static const char* const kWeapon[] = {
        "Beretta", "DesertEagle", "Ingram", "PumpShotgun", "SawedoffShotgun", "Jackhammer",
        "ColtCommando", "M79", "Sniper", "BaseballBat", "LeadPipe", "Molotov", "Grenade", "Gun"
    };
    char name[48];
    int i;
    node_name(object, name, sizeof name);
    if (strstr(name, "tracer") || !strncmp(name, "case_", 5) || !strncmp(name, "ammo_", 5)
        || !strncmp(name, "clip_", 5) || !strncmp(name, "Merc_Bag", 8))
        return 1;
    /* A dropped weapon is still in the air when the body starts to fall. */
    for (i = 0; i < (int)(sizeof kWeapon / sizeof kWeapon[0]); i++)
        if (!_stricmp(name, kWeapon[i]))
            return 1;
    return 0;
}

static int door_dynamic(const void* object);
static void door_reset(void);

static void gather_object(struct Gather* g, void* object, const float* room) {
    float world[12];
    int count = 0, before = g->count, i;
    if (geometry_class(object) != kSolidClass || not_solid(object) || carried(object))
        return;
    __try {
        count = g_mesh_count(object, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (count < 1 || count > 256)
        return;
    if (!room) {
        __try {
            g_calc_world(object, NULL);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return;
        }
        if (!rd((unsigned char*)object + kWorld, world, 48))
            return;
        rooms_compose(g_draw, world, world);
    }
    for (i = 0; i < count; i++) {
        void* mesh = NULL;
        __try {
            mesh = g_mesh(object, NULL, i);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            mesh = NULL;
        }
        if (mesh)
            gather_mesh(g, object, mesh, room ? room : world);
        if (g->points && carried(object)) {
            g->count = before;
            return;
        }
    }
}

/* The renderer detaches static meshes behind closed doors. Keep a short
   list of room objects near this body's portal and cross off visible ones. */
struct RoomMeshes {
    unsigned mask;
    int count;
    struct {
        void* object;
        const float* frame;
    } mesh[64];
};
static void doorway_meshes(struct RoomMeshes* out, const struct Gather* g);
static unsigned room_mesh_bit(const void* node) {
    return 1u << (((size_t)node >> 4) & 31);
}

static int collect_triangles(void* character, const float* body, int points, const float center[3], float reach,
    float* out, int max_triangles, int cover) {
    static void* stack[8192];
    struct Gather g;
    struct RoomMeshes rooms = {0};
    int top = 0, separateDoors, living;
    unsigned char* child;
    memset(&g, 0, sizeof g);
    g.character = character;
    /* A moving leaf must not leave a second, frozen copy in a doll's
       private mesh. Short-lived dive and weapon queries still need it. */
    /* A bullet reaction can turn into a fall using the very same mesh. */
    living = character && (ragdoll_downed(character) || ragdoll_reacting(character));
    separateDoors = cover || living || (character && ragdoll_has(character));
    g.body = body;
    g.points = points;
    g.center = center;
    g.reach = reach;
    g.depth = cover ? 2.25f : living ? RAG_LANDING_DROP : 13.0f;
    g.out = out;
    g.max = max_triangles;
    if (!g_scene || !g_mesh || !g_mesh_count)
        return 0;
    if (separateDoors && !cover)
        doorway_meshes(&rooms, &g);
    for (child = rd_ptr(g_scene, kChild); child && top < 8192; child = rd_ptr(child, kNext))
        stack[top++] = child;
    while (top > 0 && g.nodes < 30000 && g.count < max_triangles) {
        unsigned char* node = (unsigned char*)stack[--top];
        g.nodes++;
        /* Characters and what they hold are not level geometry. */
        if (is_model(node) || (separateDoors && door_dynamic(node)))
            continue;
        if (rooms.mask & room_mesh_bit(node)) {
            int i;
            for (i = 0; i < rooms.count; ++i)
                if (rooms.mesh[i].object == node)
                    rooms.mesh[i].object = NULL;
        }
        gather_object(&g, node, NULL);
        for (child = rd_ptr(node, kChild); child && top < 8192; child = rd_ptr(child, kNext))
            stack[top++] = child;
    }
    /* A static room cannot be a weapon or accessory worn by the actor. */
    g.points = 0;
    for (int i = 0; i < rooms.count && g.count < g.max; ++i)
        if (rooms.mesh[i].object)
            gather_object(&g, rooms.mesh[i].object, rooms.mesh[i].frame);
    return g.count;
}

int game_level_triangles(void* character, const float* body, int points, const float center[3], float reach,
    float* out, int max_triangles) {
    return collect_triangles(character, body, points, center, reach, out, max_triangles, 0);
}

int game_cover_triangles(const float center[3], float reach, float* out, int capacity) {
    return collect_triangles(NULL, NULL, 0, center, reach, out, capacity, 1);
}

int game_shot_owner(void* actor, unsigned owner) {
    unsigned id;
    return !rd((const unsigned char*)actor + kIdOff, &id, sizeof id) || id == owner;
}

/* ---- rooms --------------------------------------------------------------- */

enum { kMaxRooms = 4096, kMaxLinks = 16384 };
static struct {
    unsigned char* level;
    unsigned char* begin;
    unsigned char* end;
    int count, links, recheck;
    unsigned char* room[kMaxRooms];
    float frame[kMaxRooms][12];
} g_rooms;

static int room_holds(const void* room, const float at[3]) {
    float box[6];
    int i;
    if (!room || !rd((const unsigned char*)room + kRoomBounds, box, sizeof box))
        return 0;
    for (i = 0; i < 3; i++)
        if (!(at[i] >= box[i] && at[i] <= box[3 + i]))
            return 0;
    return 1;
}

/* The number of the room behind an exit and the matrix that takes a point of
   this room into it, or -1. */
static int exit_target(const void* exit, int count, float m[12]) {
    unsigned char* target = rd_ptr(exit, kExitTarget);
    unsigned number;
    if (!target || !rd(target + kTargetRoom, &number, 4) || number >= (unsigned)count
        || !rd((const unsigned char*)exit + kExitMatrix, m, 48) || !matrix_ok(m))
        return -1;
    return (int)number;
}

/* A new level: every room gets its place in the common system, and what was
   remembered about the old one is forgotten. */
static int rooms_sync(const void* room) {
    static struct RoomLink link[kMaxLinks];
    static unsigned char known[kMaxRooms];
    static unsigned char* list[kMaxRooms];
    static unsigned warnings;
    unsigned char* level = rd_ptr(room, kRoomLevel);
    unsigned char* begin = rd_ptr(level, kLevelRooms);
    unsigned char* end = rd_ptr(level, kLevelRooms + 4);
    size_t bytes = (size_t)end - (size_t)begin;
    int count, links = 0, here = -1, bad, i, j, changed;

    /* A new chapter can reuse the level, the array and even room zero.
       Keep the slot numbers, including holes, since exits refer to them. */
    if (!level || !begin || !bytes || bytes > sizeof list || bytes % sizeof list[0] ||
        !rd(begin, list, bytes))
        goto unavailable;
    count = (int)(bytes / sizeof list[0]);
    for (i = 0; i < count; ++i) {
        if ((size_t)list[i] < 0x10000u || (size_t)list[i] >= 0xFFFF0000u)
            list[i] = NULL;
        if (list[i] == room)
            here = i;
    }
    if (here < 0)
        goto unavailable;
    changed = level != g_rooms.level || count != g_rooms.count || memcmp(list, g_rooms.room, bytes);
    if (!changed && !g_rooms.recheck && begin == g_rooms.begin && end == g_rooms.end)
        return 1;

    /* Loading can also replace portal transforms in place. A pause or a
       camera switch alone must not move or discard any simulated bodies. */
    for (i = 0; i < count; i++) {
        unsigned char* exits = rd_ptr(list[i], kRoomExits);
        unsigned char* last = rd_ptr(list[i], kRoomExits + 4);
        int n = exits && last > exits ? (int)(last - exits) / 4 : 0;
        for (j = 0; j < n && j < 256 && links < kMaxLinks; j++) {
            struct RoomLink edge;
            edge.from = i;
            edge.to = exit_target(rd_ptr(exits, j * 4), count, edge.m);
            if (edge.to < 0 || !list[edge.to])
                continue;
            if (!changed && (links >= g_rooms.links || link[links].from != i ||
                link[links].to != edge.to || memcmp(link[links].m, edge.m, sizeof edge.m)))
                changed = 1;
            link[links++] = edge;
        }
    }
    g_rooms.recheck = 0;
    g_rooms.begin = begin;
    g_rooms.end = end;
    if (!changed && links == g_rooms.links)
        return 1;
    if (g_rooms.level) {
        if (dive_active())
            game_log("dive stop: level changed");
        dive_reset();
        knock_reset();
        prone_reset();
        reset_jumps();
        guns_clear();
        clear_wounds();
        ragdoll_drop_all();
        memset(g_physical_hit, 0, sizeof g_physical_hit);
        memset(g_place, 0, sizeof g_place);
        memset(g_carried, 0, sizeof g_carried);
        memset(g_body, 0, sizeof g_body);
        memset(g_model, 0, sizeof g_model);
    }
    geometry_reset(NULL);
    door_reset();
    g_rooms.level = level;
    g_rooms.links = links;
    g_rooms.count = count;
    memcpy(g_rooms.room, list, bytes);
    bad = rooms_solve(count, link, links, here, g_rooms.frame, known);
    game_log("level %p rooms %d exits %d, %d do not agree", level, count, links, bad);
    return 1;

unavailable:
    g_rooms.recheck = 1;
    if (room && warnings < 8) {
        ++warnings;
        game_log("room map unavailable for view %p level %p list %p..%p", room, level, begin, end);
    }
    return 0;
}

/* From the coordinates of a room into the common ones. Identity and 0 for a
   room that is not of this level. */
static int room_frame(const void* room, float out[12]) {
    int i;
    for (i = 0; i < g_rooms.count; i++) {
        if (room && g_rooms.room[i] == room) {
            memcpy(out, g_rooms.frame[i], 48);
            return 1;
        }
    }
    rooms_identity(out);
    return 0;
}

#include "door_game.inl"
#include "doorway_mesh.inl"

/* Where a character stands, in the common coordinates. */
static int character_place(const void* character, float out[12]) {
    float frame[12];
    if (!rd((const unsigned char*)character + kPlaceOff, out, 48) || !matrix_ok(out)
        || !room_frame(rd_ptr(character, kRoomOff), frame))
        return 0;
    rooms_compose(frame, out, out);
    return 1;
}

/* A closed door can hide the character until the leaf is already
   moving. The controller's origin is 0.975 m above the model's feet. */
int game_door_placement(const void* actor, float out[12]) {
    if (!character_place(actor, out))
        return 0;
    out[10] -= .975f;
    return matrix_ok(out);
}

/* Where the way from `at` to `to`, both of `room`, ends up, going through the
   exits as the game's own movement does. `to` comes back in the coordinates of
   the room returned, and `turn` takes the first room's ones into those. NULL
   when that cannot be told. */
static unsigned char* room_path(unsigned char* room, const float from[3], float to[3], float turn[12],
                               int requirePortal) {
    float at[3];
    int hops, i, k;
    memcpy(at, from, sizeof at);
    rooms_identity(turn);
    for (hops = 0; room && hops < 8; hops++) {
        unsigned char* exits = rd_ptr(room, kRoomExits);
        unsigned char* end = rd_ptr(room, kRoomExits + 4);
        unsigned char* through = NULL;
        unsigned char* beside = NULL;
        int count = exits && end > exits ? (int)(end - exits) / 4 : 0, around = 0;
        float first = 2.0f, step[12], aside[12];
        if (count > 256)
            return NULL;
        for (i = 0; i < count; i++) {
            float corner[32][3], normal[3], moved[3], m[12], along;
            unsigned char* exit = rd_ptr(exits, i * 4);
            unsigned char* begin = rd_ptr(exit, kExitCorners);
            unsigned char* last = rd_ptr(exit, kExitCorners + 4);
            int number = exit_target(exit, g_rooms.count, m);
            unsigned char* next = number < 0 ? NULL : g_rooms.room[number];
            int corners = begin && last > begin ? (int)(last - begin) / 12 : 0;
            if (!next)
                continue;
            rooms_point(m, to, moved);
            if (next != beside && room_holds(next, moved)) {
                beside = next;
                memcpy(aside, m, sizeof aside);
                around++;
            }
            if (corners < 3 || corners > 32 || !rd(begin, corner, (size_t)corners * 12)
                || !rd(exit + kExitNormal, normal, 12))
                continue;
            if (portal_crossed(normal, (const float (*)[3])corner, corners, at, to, &along) && along < first) {
                first = along;
                through = next;
                memcpy(step, m, sizeof step);
            }
        }
        if (!through) {
            if (room_holds(room, to))
                return room;
            /* Slipped past the frame: only one neighbour can be meant. */
            if (requirePortal || around != 1)
                return NULL;
            rooms_point(aside, to, to);
            rooms_compose(aside, turn, turn);
            return beside;
        }
        for (k = 0; k < 3; k++)
            at[k] += (to[k] - at[k]) * first;
        rooms_point(step, at, at);
        rooms_point(step, to, to);
        rooms_compose(step, turn, turn);
        room = through;
    }
    return NULL;
}

static unsigned char* room_after(unsigned char* room, const float from[3], float to[3], float turn[12]) {
    return room_path(room, from, to, turn, 0);
}

static struct Body* body_of(const void* character) {
    int i;
    for (i = 0; i < kBodies; i++)
        if (g_body[i].character == character)
            return &g_body[i];
    return NULL;
}

/* A character's room and his place in it. */
static int read_place(const void* character, unsigned char** room, float place[12]) {
    *room = rd_ptr(character, kRoomOff);
    return *room && rd((const unsigned char*)character + kPlaceOff, place, 48) && matrix_ok(place);
}

static int common_point(const void* room, const float place[12], float out[3]) {
    float frame[12];
    if (!room_frame(room, frame))
        return 0;
    rooms_point(frame, place + 9, out);
    return 1;
}

static int set_place(void* character, void* room, const float at[3], const float axes[12]) {
    unsigned char* placed = (unsigned char*)character + kPlacedOff;
    __try {
        g_set_place(placed, NULL, room, at, axes);
        g_refresh(placed, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_set_place = NULL;
        game_log("moving a character failed; it is off");
        return 0;
    }
    return 1;
}

static void leave_body(struct Body* b, unsigned char* room, const float place[12]) {
    if (!common_point(room, place, b->left))
        return;
    b->room = room;
    memcpy(b->place, place, 48);
}

/* Moving a dead man away, the game makes him ready to live again: from then on
   he is a man without health, not a corpse. Where the game puts him nobody would
   notice, but lying in sight he stops everyone like a wall, and dies once more
   from every shot. So he stays a corpse until he gets his health back. */
static void settle(struct Body* b, int still) {
    if (!g_settle)
        return;
    __try {
        g_settle(b->character, NULL, still);
        b->settled = still;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_settle = NULL;
        game_log("settling a dead character failed; it is off");
    }
}

/* The character a camera is looking at, if it goes along with one of the dead:
   a scripted death camera, or the player's own camera once he is dead. */
static struct Body* watched_body(void) {
    unsigned char* paths = rd_ptr(g_camera, kCamPaths);
    unsigned char parented = 0, on_player = 0;
    int i;
    if (paths && rd_ptr(paths, kPathNow) && rd(paths + kPathParented, &parented, 1) && parented
        && rd(paths + kPathOnPlayer, &on_player, 1)) {
        /* The object is a part of the character, near his beginning. */
        unsigned char* object = rd_ptr(paths, on_player ? kPathTarget : kPathObject);
        for (i = 0; i < kBodies; i++) {
            unsigned char* character = g_body[i].character;
            if (character && object >= character && object < character + 0x200)
                return &g_body[i];
        }
    }
    return g_player && game_is_dead(g_player) ? body_of(g_player) : NULL;
}

/* A death camera keeps its distance from the character's own place. Were that
   to go after the body in steps, or to drop to the floor with it, the picture
   would jerk; so while somebody watches, it glides after the body at the height
   the game keeps it at. */
static void glide(void) {
    static int said;
    float place[12], frame[12], back[12], turn[12], now[3], want[3], to[3];
    unsigned char* here;
    unsigned char* there;
    struct Body* b = watched_body();
    int i;
    for (i = 0; i < kBodies; i++)
        if (&g_body[i] != b)
            g_body[i].watched = 0;
    if (!b || !g_set_place || !g_refresh || !game_is_dead(b->character) || !read_place(b->character, &here, place))
        return;
    if (!common_point(here, place, now))
        return;
    /* The game has just taken him away: he is brought back first. */
    if (park_far(now, b->left))
        return;
    if (!b->watched) {
        b->watched = 1;
        memcpy(b->eye, now, sizeof b->eye);
        memset(b->eye_speed, 0, sizeof b->eye_speed);
        if (said < 20) {
            said++;
            game_log("rag %p%s is watched by a camera from %.2f %.2f %.2f, body %.2f %.2f %.2f", b->character,
                b->character == g_player ? " (player)" : "", now[0], now[1], now[2], b->at[0], b->at[1], b->at[2]);
        }
    }
    memcpy(want, b->at, sizeof want);
    want[1] = fmaxf(want[1], b->ground + kStands);
    park_ease(b->eye, b->eye_speed, want, kEyeTime, g_world_dt);
    if (!room_frame(here, frame) || !rooms_invert(frame, back))
        return;
    rooms_point(back, b->eye, to);
    there = room_after(here, place + 9, to, turn);
    /* Cutting a corner: he waits until the way there is free. */
    if (!room_holds(there, to))
        return;
    rooms_compose(turn, place, place);
    if (set_place(b->character, there, to, place) && read_place(b->character, &here, place))
        leave_body(b, here, place);
}

void game_follow(void* character, const float at[3], float ground) {
    static int said, lost, brought, kept;
    static const void* last;
    float place[12], frame[12], back[12], turn[12], to[3], now[3], dx, dy, dz;
    unsigned char* here;
    unsigned char* there;
    struct Body* b;
    int taken = 0;
    if (!g_set_place || !g_refresh || !game_is_dead(character) || !read_place(character, &here, place))
        return;
    if (!common_point(here, place, now))
        return;
    b = body_of(character);
    if (!b) {
        b = &g_body[g_next_body];
        g_next_body = (g_next_body + 1) % kBodies;
        memset(b, 0, sizeof *b);
        b->character = character;
        b->since = GetTickCount();
        leave_body(b, here, place);
        memcpy(b->found, now, sizeof now);
    } else if (character == g_player && park_far(now, b->left)) {
        /* Nobody takes a dead player away but a saved game being loaded: he
           stays where that puts him. */
        return;
    } else if (park_far(now, b->left)) {
        /* The game has taken him away. Unless it has only taken our move back,
           this is where it wants him when it revives him. */
        if (park_far(now, b->found)) {
            b->game_room = here;
            memcpy(b->game_place, place, 48);
            if (brought < 40) {
                brought++;
                game_log("rag %p moved by the game to %.2f %.2f %.2f, brought back", character,
                    now[0], now[1], now[2]);
            }
        }
        here = b->room;
        memcpy(place, b->place, 48);
        taken = 1;
    }
    memcpy(b->at, at, sizeof b->at);
    b->ground = ground;
    if (character != g_player && !marked_dead(character)) {
        static int told;
        settle(b, 1);
        if (told < 40) {
            told++;
            game_log("rag %p was no longer a corpse to the game, now %s", character,
                marked_dead(character) ? "is again" : "still is not");
        }
    }
    if (b->watched && !taken)
        return;
    if (!room_frame(here, frame) || !rooms_invert(frame, back))
        return;
    rooms_point(back, at, to);
    dx = to[0] - place[9];
    dy = to[1] - place[10];
    dz = to[2] - place[11];
    if (!taken && dx * dx + dy * dy + dz * dz < 0.0625f) {
        leave_body(b, here, place);
        return;
    }
    there = room_after(here, place + 9, to, turn);
    if (!room_holds(there, to)) {
        if (lost < 40 && character != last) {
            lost++;
            last = character;
            game_log("rag %p room unknown from %.2f %.2f %.2f to %.2f %.2f %.2f", character,
                place[9], place[10], place[11], place[9] + dx, place[10] + dy, place[11] + dz);
        }
        if (!taken)
            return;
        /* Back to where he was left, at least. */
        there = here;
        memcpy(to, place + 9, sizeof to);
        rooms_identity(turn);
    }
    if (here != there && said < 60) {
        said++;
        game_log("rag %p goes to another room at %.2f %.2f %.2f", character, at[0], at[1], at[2]);
    }
    rooms_compose(turn, place, place);
    if (!set_place(character, there, to, place))
        return;
    memcpy(b->found, now, sizeof now);
    if (read_place(character, &here, place)) {
        if (here != there && kept < 5) {
            kept++;
            game_log("rag %p is still listed in his old room", character);
        }
        leave_body(b, here, place);
    }
}

/* The game has brought a dead man back. Unless it has placed him anew, he is
   still where the mod moved him, and goes back to where the game had him. */
static void release_revived(void) {
    int i;
    for (i = 0; i < kBodies; i++) {
        struct Body* b = &g_body[i];
        unsigned char* here;
        float place[12], now[3], hp;
        if (!b->character)
            continue;
        /* The game itself does this along with the health; just in case. */
        if (b->settled && health_of(b->character, &hp) && hp > 0.0f && marked_dead(b->character)) {
            game_log("rag %p has health but is a corpse, woken", b->character);
            settle(b, 0);
        }
        if (game_is_dead(b->character))
            continue;
        if (!b->game_room || b->character == g_player) {
            game_log("rag %p is back to life", b->character);
        } else if (g_set_place && g_refresh && health_of(b->character, &hp) && skeleton_of(b->character)
            && read_place(b->character, &here, place)) {
            if (!common_point(here, place, now) || !park_left_behind(now, b->left))
                game_log("rag %p is back to life where the game placed him", b->character);
            else if (set_place(b->character, b->game_room, b->game_place + 9, b->game_place))
                game_log("rag %p is back to life, returned to where the game had him", b->character);
        }
        b->character = NULL;
    }
}

/* The place a character's room gives and the place he is drawn at must be the
   same, or corpses appear away from where the man died. */
static void check_place(void* character) {
    static int said;
    struct GameSkeleton skel;
    float room[12], drawn[12], dx, dy, dz;
    if (said >= 60 || !character_place(character, room) || !game_skeleton(character, &skel)
        || !game_placement(skel.top, drawn))
        return;
    said++;
    dx = room[9] - drawn[9];
    dy = room[10] - drawn[10];
    dz = room[11] - drawn[11];
    game_log("place check %p room %.2f %.2f %.2f drawn %.2f %.2f %.2f differ %.2f", character,
        room[9], room[10], room[11], drawn[9], drawn[10], drawn[11], (float)sqrt((double)(dx * dx + dy * dy + dz * dz)));
}

static void remember_placement(const void* top, const float m[12]) {
    int i, oldest = 0;
    DWORD now = GetTickCount();
    for (i = 0; i < kPlaces; i++) {
        if (g_place[i].top == top || !g_place[i].top) {
            oldest = i;
            break;
        }
        if ((int)(g_place[i].tick - g_place[oldest].tick) < 0)
            oldest = i;
    }
    g_place[oldest].top = top;
    g_place[oldest].tick = now;
    memcpy(g_place[oldest].m, m, 48);
}

static void check_fall_view(void* view);

static void* __fastcall view_detour(void* view, void* edx) {
    unsigned char* room;
    stats_enter(STAT_HOOKS);
    g_view_reticle = 0;
    wounds_shadow_view();
    geometry_pass();
    room = rd_ptr(view, kViewRoom);
    if (rooms_sync(room) && room_frame(room, g_draw)) {
        g_view = view;
        g_view_scene = rd_ptr(view, kViewScene);
        /* Don't combine the previous view's scene with the new room frame
           when a platform releases a body before the first model is drawn. */
        if (g_scene && g_scene != g_view_scene)
            g_scene = NULL;
        check_fall_view(view);
    } else {
        /* Don't cache camera-local model matrices as level positions. */
        g_view = NULL;
        geometry_reset(NULL);
        rooms_identity(g_draw);
    }
    stats_leave();
    return g_view_begin(view, edx);
}

/* A node's place, composed from every local matrix up to the model root and the
   place the renderer last gave the model. 0 when it does not hang under it. */
static int node_place(unsigned char* node, const void* top, const float place[12], float out[12]) {
    int i, row, k;
    memset(out, 0, 48);
    out[0] = out[4] = out[8] = 1.0f;
    for (i = 0; node && i < 32; i++) {
        float m[12];
        if (node == (const unsigned char*)top)
            memcpy(m, place, 48);
        else
            game_read_local(node, m);
        /* Three axes turn, the fourth row (the position) also moves. */
        for (row = 0; row < 4; row++) {
            float v[3];
            float* p = out + row * 3;
            for (k = 0; k < 3; k++)
                v[k] = m[k] * p[0] + m[3 + k] * p[1] + m[6 + k] * p[2] + (row == 3 ? m[9 + k] : 0.0f);
            memcpy(p, v, sizeof v);
        }
        if (node == (const unsigned char*)top)
            return 1;
        node = rd_ptr(node, kParent);
    }
    return 0;
}

/* The lifetime of a wound follows the actor. A Jolt body can be released at
   the end of a reaction, and a model can leave the draw list every frame. */
static struct WoundOwner {
    void *actor, *top, *root, *skin;
    void* bone[RAGDOLL_PARTS];
    unsigned number;
    int dead, registered, player;
} g_woundOwner[kBodies];
static int g_woundEnd, g_wounds_enabled;
static struct WoundFlight {
    void *projectile, *type;
    int ignore, shooterWeapon;
    int swing;
    struct RagdollAreaContact tip;
    float tipDir[3];
} g_woundFlight;
/* Valid only during the synchronous damage callbacks of P_Explosion. */
static const float* g_woundCenter;
static void* g_woundMelee;
static struct WoundFlames {
    struct RagdollAreaContact* contacts;
    int count;
} g_woundFlames;
static int wound_weapon(int launch);
static struct {
    void* top;
    float level[12];
} g_woundDraw;

int game_wounds_ready(void) {
    return g_ready.wounds || g_ready.shadows;
}

static int character_shadows(void) {
    int mode;
    return g_ready.shadows && g_base && rd(g_base + kCharacterShadowsRva, &mode, sizeof mode) &&
           (mode == 1 || mode == 2);
}

int game_casts_shadow(const void* actor) {
    const unsigned char* skin = rd_ptr(actor, kSkinOff);
    unsigned char casts;
    return skin && rd(skin + kSkinCastsShadow, &casts, sizeof casts) && casts != 0;
}

int game_wounds_bone(void* actor, int part, float out[12]) {
    if (!actor || part < 0 || part >= RAGDOLL_PARTS || !out)
        return 0;
    for (int i = 0; i < g_woundEnd; ++i) {
        const struct WoundOwner* o = &g_woundOwner[i];
        float frame[12];
        if (o->actor != actor)
            continue;
        /* During rendering use the engine's final bone, just like the mesh
           palette. game_engine_world already includes the camera room.
           At impact a physical body may have advanced since the last draw. */
        if (o->top == g_woundDraw.top)
            return game_engine_world(o->bone[part], out) ||
                   node_place(o->bone[part], o->top, g_woundDraw.level, out);
        if (ragdoll_bone(actor, kBoneName[part], NULL, out))
            return 1;
        return (game_placement(o->top, frame) || game_door_placement(actor, frame)) &&
               node_place(o->bone[part], o->top, frame, out);
    }
    return 0;
}

static void draw_wounds(void* object) {
    /* A corpse's draw root follows the simulated pelvis. ragdoll_place
       writes this in room space and rewrites the locals relative to it.
       Keep the controller placement cached separately for gameplay queries. */
    const struct WoundOwner* owner = NULL;
    float root[12];
    for (int i = 0; i < g_woundEnd; ++i) {
        const struct WoundOwner* o = &g_woundOwner[i];
        if (o->actor && o->top == object) {
            owner = o;
            break;
        }
    }
    if (!owner || !rd((const unsigned char*)object + kLocal, root, sizeof root) || !matrix_ok(root))
        return;
    rooms_compose(g_draw, root, g_woundDraw.level);
    g_woundDraw.top = object;
    /* The fatal hit arrived before the damage was applied. A death camera
       can now be following something other than the player. */
    wounds_place(object, g_draw, g_woundDraw.level, owner->player, game_is_dead(owner->actor));
    g_woundDraw.top = NULL;
}

static void clear_wounds(void) {
    g_view_scene = NULL;
    g_floor_crosshair = NULL;
    g_view_reticle = 0;
    g_woundEnd = 0;
    policy_clear_flights();
    memset(&g_woundFlight, 0, sizeof g_woundFlight);
    if (g_ready.wounds)
        wounds_clear();
}

/* X_View reuses the same scene, camera and back buffer for a sequence
   of room groups. It advances the index before returning each scene.
   The next group can paint over the entire floor from the previous one.
   An unrecognised layout must not disable floor rendering. */
static int final_floor_pass(const unsigned char* view, unsigned* count) {
    ULONG_PTR begin = (ULONG_PTR)rd_ptr(view, kViewPassBegin);
    ULONG_PTR end = (ULONG_PTR)rd_ptr(view, kViewPassEnd);
    unsigned index;
    *count = 0;
    if (!begin || end <= begin || (end - begin) % kViewPassBytes ||
        !rd(view + kViewPassIndex, &index, sizeof index) || !index ||
        index > (end - begin) / kViewPassBytes)
        return 1;
    *count = (unsigned)((end - begin) / kViewPassBytes);
    return index == *count;
}

/* The sorted reticle primitive can arrive before opaque geometry.
   Record its presence here and leave the device alone until scene end. */
void game_wounds_before_output(const void* object) {
    int depth;
    if (!g_floor_crosshair) return;
    for (depth = 0; object && object != g_view_scene && depth < 32; ++depth) {
        if (object == g_floor_crosshair) {
            g_view_reticle = 1;
            g_floor_crosshair = NULL;
            return;
        }
        object = rd_ptr(object, kParent);
    }
}

static void __fastcall render_scene_detour(void* scene, void* edx, void* camera) {
    const void* previous = g_floor_crosshair;
    unsigned passCount = 0;
    int last = 0;
    /* Query visible static triangles while the room still owns its draw list.
       The camera tick can run before the room has attached any meshes. */
    int shadows = character_shadows() && ragdoll_has_corpse_pose();
    int mainView = (g_wounds_enabled || shadows) && g_ready.pools && camera && scene && scene == g_view_scene &&
                   g_does_render(scene, NULL);
    g_floor_crosshair = NULL;
    if (mainView) {
        if (g_scene != scene) geometry_reset(scene);
        if (g_wounds_enabled) wounds_pool_scene();
        last = final_floor_pass(g_view, &passCount);
        if (!g_view_reticle && (shadows || wounds_steps_active()) &&
            g_base && rd_ptr(g_player, kCrosshair) == g_base + kCrosshairVtableRva)
            g_floor_crosshair = rd_ptr(g_player, kCrosshair + kCrosshairMesh);
    }
    if (mainView && shadows) wounds_shadow_pass(g_draw);
    g_render_scene(scene, edx, camera);
    if (mainView && shadows) wounds_shadow_pass(NULL);
    g_floor_crosshair = previous;
    /* P_Scene has now finished the floor and its depth buffer. Use the
       camera room bound at scene end, as in the original floor pass. */
    if (last && scene == g_view_scene && (g_wounds_enabled || shadows)) {
        static unsigned reported;
        unsigned bit = 1u << (g_view_reticle + (passCount > 1 ? 2 : 0));
        if (wounds_floor_draw(g_draw, g_view_reticle, g_wounds_enabled, shadows) && !(reported & bit)) {
            reported |= bit;
            game_log("Wounds: scene-end floor, reticle %d, view passes %u", g_view_reticle, passCount);
        }
        g_view_reticle = 0;
    }
}

static void forget_wounds(struct WoundOwner* o) {
    wounds_forget(o->actor);
    o->actor = NULL;
}

static void trim_wound_owners(void) {
    while (g_woundEnd && !g_woundOwner[g_woundEnd-1].actor)
        --g_woundEnd;
}

/* Actors can be removed while their last model and health remain readable.
   The same table as scripted_driver identifies released and reused slots.
   Only use it for an actor whose slot we could first positively identify. */
static int wound_slot_live(void* actor, unsigned number) {
    unsigned capacity;
    unsigned char *table, *slot, occupied;
    if (!g_base || number > 0xffff || !rd(g_base + kCharacterCapacity, &capacity, 4) ||
        !(table = rd_ptr(g_base, kCharacterTable)))
        return -1;
    if (number >= capacity)
        return 0;
    slot = table + number * kCharacterStride;
    if (!rd(slot + kCharacterOccupied, &occupied, 1))
        return -1;
    return occupied == 1 && rd_ptr(slot, 0) == actor;
}

static void follow_wounds(float dt) {
    for (int i = 0; i < g_woundEnd; ++i) {
        struct WoundOwner* o = &g_woundOwner[i];
        unsigned id;
        if (!o->actor)
            continue;
        if ((o->registered && !wound_slot_live(o->actor, o->number)) ||
            !rd((unsigned char*)o->actor + kIdOff, &id, 4) || id != o->number ||
            rd_ptr(o->actor, kSkinOff) != o->skin || skeleton_of(o->actor) != o->root ||
            model_of(o->root) != o->top ||
            (o->dead && !game_is_dead(o->actor))) {
            forget_wounds(o);
            continue;
        }
        o->dead = game_is_dead(o->actor);
    }
    trim_wound_owners();
    wounds_frame(dt);
}

/* For a fire, include the exposed head in the nearest-site search.
   Keep the original estimate for explosive pressure waves. */
static int area_site(const struct WoundOwner* owner, const float source[3], float point[3], int fire) {
    static const int parts[] = { kTorso, kPelvis, kUpLegR, kUpLegL, kLoLegR, kLoLegL,
                                 kUpArmR, kUpArmL, kLoArmR, kLoArmL,
                                 kHead, kHandL, kHandR, kFootL, kFootR };
    int site = -1;
    float best = 0;
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; ++i) {
        int p = parts[i];
        if (!fire && p == kHead) break;
        float m[12];
        if ((p == kHead && !config_wounds(MENU_WOUNDS_HEAD)) ||
            !owner->bone[p] || !game_wounds_bone(owner->actor, p, m))
            continue;
        float x = m[9] - source[0], y = m[10] - source[1], z = m[11] - source[2];
        float d2 = x*x + y*y + z*z;
        if (isfinite(d2) && (site < 0 || d2 < best)) {
            memcpy(point, m + 9, 3 * sizeof(float));
            site = p;
            best = d2;
        }
    }
    return site;
}

static void body_hit(void* actor, int part, const float point[3], const float dir[3],
                     int weapon, float damage, int dead, const float origin[3]) {
    struct GameSkeleton skel;
    unsigned char* skin;
    unsigned char target;
    unsigned number;
    float center[12], incident[3];
    int fatalFire = weapon == WOUNDS_FATAL_FIRE;
    int area = weapon == WOUNDS_FIRE || weapon == WOUNDS_BLAST || fatalFire;
    int bruise = weapon == WOUNDS_PIPE || weapon == WOUNDS_BAT;
    int player = actor == g_player;
    if (!actor || (!area && !bruise && g_woundFlight.ignore) || part < 0 || part >= RAGDOLL_PARTS)
        return;
    /* A native tick may name no part even on a corpse. Consume the same
       physical contact that would otherwise be used after the callback. */
    if (dead && weapon == WOUNDS_FIRE && !point) {
        for (int i = 0; i < g_woundFlames.count; ++i) {
            struct RagdollAreaContact* hit = &g_woundFlames.contacts[i];
            if (hit->character != actor) continue;
            hit->character = NULL;
            if (hit->top != model_of(skeleton_of(actor))) return;
            point = hit->point;
            part = hit->part;
            origin = g_woundCenter;
            break;
        }
    }
    /* A pellet can have the physics fallback ID (Ingram). Filter by
       the actual round before walking the rig or allocating an owner. */
    if (!area && !bruise)
        weapon = wound_weapon(weapon);
    if (!config_wounds(wounds_hit_option(weapon)) ||
        (dead && weapon == WOUNDS_FIRE && !config_wounds(MENU_WOUNDS_CORPSE_BURNS)) ||
        (weapon == WOUNDS_PIPE && !config_wounds(MENU_WOUNDS_PIPE)) ||
        (weapon == WOUNDS_BAT && !config_wounds(MENU_WOUNDS_BAT)) ||
        (part == kHead && !config_wounds(MENU_WOUNDS_HEAD)) ||
        (dead && !config_wounds(MENU_WOUNDS_CORPSES)) ||
        (player && !config_wounds(MENU_WOUNDS_PLAYER)) ||
        !rd((unsigned char*)actor + kIdOff, &number, 4))
        return;
    if (dead && (bruise || weapon == WOUNDS_FIRE) && !wound_slot_live(actor, number))
        return;
    if (weapon == WOUNDS_FIRE && wounds_fire_cooling(actor, number, model_of(skeleton_of(actor))))
        return;
    if (!game_skeleton(actor, &skel))
        return;
    skin = rd_ptr(actor, kSkinOff);
    if (area && !fatalFire && skel.part[part] < 0)
        part = skel.part[kTorso] >= 0 ? kTorso : kPelvis;
    /* Never turn a headshot into a torso mark, including on custom skins. */
    if (!bruise && part != kHead && skel.part[part] < 0)
        part = kBoneParent[part];
    if (part < 0 || skel.part[part] < 0)
        return;
    struct WoundOwner* slot = NULL;
    for (int i = 0; i < g_woundEnd; ++i) {
        struct WoundOwner* o = &g_woundOwner[i];
        if (o->actor && (o->actor == actor || o->top == skel.top || o->number == number)) {
            if (o->actor != actor || o->number != number || o->top != skel.top ||
                o->root != skel.node[0] || o->skin != skin || (o->dead && !dead))
                forget_wounds(o);
            else {
                slot = o;
                player |= o->player;
                break;
            }
        }
        if (!o->actor)
            slot = o;
    }
    /* A death camera can change g_player. Check the stored owner before
       excluding enemies. AutoAimTarget describes NPC targets only. */
    if (!player && (!config_wounds(MENU_WOUNDS_ENEMIES) || !skin ||
                    !rd(skin + kAutoAimTarget, &target, 1) || target != 1 || michelle_skin(skin)))
        return;
    if (!slot) {
        if (g_woundEnd == kBodies)
            return;
        slot = &g_woundOwner[g_woundEnd++];
    }
    slot->actor = actor;
    slot->top = skel.top;
    slot->root = skel.node[0];
    for (int p = 0; p < RAGDOLL_PARTS; ++p)
        slot->bone[p] = skel.part[p] < 0 ? NULL : skel.node[skel.part[p]];
    slot->skin = skin;
    slot->number = number;
    slot->dead = dead;
    slot->player = player;
    slot->registered = wound_slot_live(actor, number) == 1;
    if (fatalFire) {
        // The death callback can precede both the dead flag and the
        // final pose. Resolve the head on the first actual corpse draw.
        wounds_hit(actor, number, skel.top, kHead, NULL, NULL, WOUNDS_FATAL_FIRE, 0, 1, player, -1.f);
        game_log("Wounds: actor %u fire death, head requested", number);
        return;
    }
    if (area && !point) {
        /* A capsule contact already supplies the exact site. Only a
           damage report without a point needs a nearest-bone estimate. */
        if (g_woundCenter)
            origin = g_woundCenter;
        int nearest = origin && !(weapon == WOUNDS_FIRE && part == kHead)
                    ? area_site(slot, origin, center + 9, weapon == WOUNDS_FIRE) : -1;
        if (nearest >= 0) {
            part = nearest;
            point = center + 9;
        }
    }
    if (!point) {
        if (!game_wounds_bone(actor, part, center))
            return;
        point = center + 9;
    }
    float rangeMeters = -1.f;
    if (area && g_woundCenter) origin = g_woundCenter;
    if (origin) {
        float x = point[0] - origin[0], y = point[1] - origin[1], z = point[2] - origin[2];
        float d2 = x*x + y*y + z*z;
        if (isfinite(d2))
            rangeMeters = sqrtf(d2);
        if (area && rangeMeters > .0001f) {
            incident[0] = x / rangeMeters;
            incident[1] = y / rangeMeters;
            incident[2] = z / rangeMeters;
            dir = incident;
        }
    }
    if (area && rangeMeters <= .0001f) {
        /* An unplaced fire tick rises from below in front of the actor. */
        float frame[12];
        if (game_placement(skel.top, frame)) {
            rooms_direction(frame, dir, incident);
            dir = incident;
        }
    }
    wounds_hit(actor, number, skel.top, part, point, dir, weapon, damage, dead, player, rangeMeters);
}

/* Device hooks remain available even if Wounds starts disabled. */
static void apply_wound_master(void) {
    g_wounds_enabled = g_ready.wounds && config_wounds(MENU_WOUNDS_MASTER);
    policy_set_wound_handler(g_wounds_enabled ? body_hit : NULL);
    policy_set_swing_sound(g_wounds_enabled ? corpse_swing_sound : NULL);
}

/* The first node at or under `from` called `name`, or with `name` somewhere in
   what it is called. */
static unsigned char* find_node(unsigned char* from, const char* name, int whole) {
    unsigned char* stack[128];
    int count = 0, seen = 0;
    stack[count++] = from;
    while (count && seen++ < 256) {
        unsigned char* node = stack[--count];
        unsigned char* child = rd_ptr(node, kChild);
        char got[96];
        node_name(node, got, sizeof got);
        if (whole ? !_stricmp(got, name) : strstr(got, name) != NULL)
            return node;
        for (; child && count < 128; child = rd_ptr(child, kNext))
            stack[count++] = child;
    }
    return NULL;
}

static struct Model* model_bones(const void* top, unsigned char* skeleton) {
    size_t slot = ((size_t)top >> 4) % kModels;
    struct Model* a = &g_model[slot];
    DWORD now = GetTickCount();
    char name[32];
    int i;
    /* A few slots to try: two models must not keep pushing each other out. */
    for (i = 0; i < 4; i++) {
        struct Model* m = &g_model[(slot + i) % kModels];
        if (m->top == top || !m->top) {
            a = m;
            break;
        }
        if ((int)(m->tick - a->tick) < 0)
            a = m;
    }
    if (a->top == top) {
        if (a->skel) {
            node_name(a->pelvis, name, sizeof name);
            if ((!skeleton || skeleton == a->skel) && !_stricmp(name, "Pelvis"))
                return a;
        } else if (now - a->tick < 2000) {
            return NULL;
        }
    }
    memset(a, 0, sizeof *a);
    a->top = top;
    a->tick = now;
    a->skel = skeleton ? skeleton : find_node((unsigned char*)top, "skeleton", 0);
    if (a->skel) {
        a->pelvis = find_node(a->skel, "Pelvis", 1);
        a->head = find_node(a->skel, "Head", 1);
        a->knee[0] = find_node(a->skel, "LoLeg-R", 1);
        a->knee[1] = find_node(a->skel, "LoLeg-L", 1);
        if (!a->pelvis || !a->head || !a->knee[0] || !a->knee[1])
            a->skel = NULL;
    }
    return a->skel ? a : NULL;
}

/* Tells the physics where a man stands, so that flying bodies do not pass
   through him. The dead among the models it knows about and leaves out. */
static void man_drawn(const void* top, const float place[12]) {
    struct Model* a;
    float pelvis[12], head[12], right[12], left[12], knees[3];
    int moving, k;
    if (!ragdoll_count(&moving))
        return;
    a = model_bones(top, NULL);
    if (!a || (g_player && a->skel == skeleton_of(g_player)))
        return;
    if (!node_place(a->pelvis, top, place, pelvis) || !node_place(a->head, top, place, head)
        || !node_place(a->knee[0], top, place, right) || !node_place(a->knee[1], top, place, left))
        return;
    for (k = 0; k < 3; k++)
        knees[k] = 0.5f * (right[9 + k] + left[9 + k]);
    ragdoll_man((void*)top, place + 9, knees, pelvis + 9, head + 9);
}

/* A shot or draw can precede the camera update after leaving the menu.
   Apply each change once on the game thread while the models are live. */
static int near_misses_active(void) {
    int active = g_near_enabled && config_near_miss_reactions();
    if (active != g_near_active) {
        g_near_active = active;
        if (!active)
            ragdoll_near_stop();
        game_log("near misses %d", active);
    }
    return active;
}

static void model_added(void* object, void* container) {
    float m[12];
    if (!g_view || (unsigned char*)container != rd_ptr(g_view, kViewScene) || !is_model(object)
        || !rd((const unsigned char*)object + kLocal, m, 48) || !matrix_ok(m))
        return;
    /* Identity means the model was not placed; keep the last real placement. */
    if (m[9] == 0.0f && m[10] == 0.0f && m[11] == 0.0f)
        return;
    if (g_scene != container)
        geometry_reset(container);
    if (guns_running()) weapon_collect_level();
    rooms_compose(g_draw, m, m);
    remember_placement(object, m);
    if (near_misses_active())
        ragdoll_near_restore(object);
    if (g_knock_enabled) {
        ragdoll_record_rise(object);
        knock_draw(object, m);
    }
    ragdoll_place(object, m);
    if (object == g_dive_trace.top)
        ++g_dive_trace.drawn;
    if (g_dive_enabled)
        dive_draw(object, m);
    man_drawn(object, m);
    if (g_near_active)
        ragdoll_near_draw(object);
    if (g_wounds_enabled && g_woundEnd)
        draw_wounds(object);
}

static void __fastcall remove_detour(void* object, void* edx) {
    if (g_near_active)
        ragdoll_near_restore(object);
    dive_remove(object);
    g_remove(object, edx);
}

static void __fastcall add_to_detour(void* object, void* edx, void* container) {
    g_add_to(object, edx, container);
    stats_enter(STAT_HOOKS);
    model_added(object, container);
    stats_leave();
}

/* Level matrix of a named bone of a character. */
static int bone_matrix(void* character, const char* name, float out[12]) {
    struct GameSkeleton skel;
    float place[12];
    unsigned char* node = NULL;
    int i;
    if (!game_skeleton(character, &skel) || !game_placement(skel.top, place))
        return 0;
    for (i = 0; i < skel.count; i++) {
        char got[32];
        node_name(skel.node[i], got, sizeof got);
        if (!_stricmp(got, name)) {
            node = (unsigned char*)skel.node[i];
            break;
        }
    }
    return node ? node_place(node, skel.top, place, out) : 0;
}

int game_bone_point(void* character, const char* name, float out[3]) {
    float m[12];
    if (!ragdoll_bone(character, name, NULL, m) && !bone_matrix(character, name, m))
        return 0;
    memcpy(out, m + 9, 12);
    return 1;
}

/* The receiver asks for the bone once at creation and again while emitting.
   Keep the entry point in that bone's frame, even when the arm swings.
   The key is the address of the mount name. Never change the bone returned
   for a weapon or for another particle system on the same limb. */
enum { kBloodMounts = 32 };
static struct BloodMount {
    const void* actor;
    const char* key;
    DWORD started;
    float offset[12];
} g_blood_mount[kBloodMounts];
static unsigned g_next_mount;

static void blood_mount(void* actor, const char* key, float m[12]) {
    unsigned i;
    /* The game can reuse a finished emitter during a burst. */
    for (i = 0; i < kBloodMounts; ++i) {
        const struct BloodMount* mount = &g_blood_mount[(g_next_mount - 1 - i) % kBloodMounts];
        if (mount->key == key && mount->actor == actor && GetTickCount() - mount->started < 1500) {
            rooms_compose(m, mount->offset, m);
            return;
        }
    }
}

/* The game asks where a bone is to hang things on it: the backpack and pouches
   of a skin, effects. It wants the bone relative to the character's own place
   and puts that place on top afterwards. During a fall or recovery the
   mount must follow the displayed pose, just as it does on a corpse. */
static void bone_asked(void* character, const char* name, float* out, const unsigned char* caller) {
    static int shown_alive, shown_dead;
    char bone[32];
    float m[12], game[12], ours[12], place[12];
    read_text(name, bone, sizeof bone);
    if (!bone[0] || !rd(out, game, 48) || !character_place(character, place))
        return;
    if (g_dive_enabled && character == g_player && dive_attachment(character, bone, place, game)) {
        wr(out, game, 48);
    } else if (ragdoll_bone(character, bone, place, m)) {
        int accessory = caller == g_base + kAccessoryBoneReturn;
        if (caller == g_base + kParticleBoneReturn)
            blood_mount(character, name, m);
        if (g_knock_enabled && config_log() && ragdoll_downed(character) &&
            (accessory || !_stricmp(bone, "Gun") || !_stricmp(bone, "Hand-L") || !_stricmp(bone, "Hand-R"))) {
            static DWORD tick[2];
            DWORD now = GetTickCount();
            if (now - tick[accessory] >= 300) {
                tick[accessory] = now;
                game_log("knock %smount %p %s relative %.3f %.3f %.3f", accessory ? "skin " : "",
                    character, bone, m[9], m[10], m[11]);
            }
        }
        if (shown_dead < 12) {
            shown_dead++;
            game_log("corpse bone %p %s animation %.2f %.2f %.2f ragdoll %.2f %.2f %.2f", character, bone,
                game[9], game[10], game[11], m[9], m[10], m[11]);
        }
        wr(out, m, 48);
    } else if (shown_alive < 12 && !ragdoll_has(character) && bone_matrix(character, bone, ours)) {
        /* For a living character both must agree, or corpses are posed wrong. */
        float back[12], turn = 0.0f;
        int i;
        rooms_compose(place, game, back);
        for (i = 0; i < 9; i++)
            turn = fabsf(back[i] - ours[i]) > turn ? fabsf(back[i] - ours[i]) : turn;
        shown_alive++;
        game_log("live bone %p %s engine %.2f %.2f %.2f own %.2f %.2f %.2f axes differ %.2f", character, bone,
            back[9], back[10], back[11], ours[9], ours[10], ours[11], turn);
    }
    if (g_weapon_enabled && character != g_player && rd(out, game, 48))
        gun_mount(character, bone, place, game);
}

static void __fastcall bone_detour(void* character, void* edx, const char* name, float* out, int flag) {
    g_bone(character, edx, name, out, flag);
    stats_enter(STAT_HOOKS);
    bone_asked(character, name, out, (const unsigned char*)_ReturnAddress());
    stats_leave();
}

/* ---- player, weapon, camera --------------------------------------------- */

void* game_player(void) {
    return g_player;
}

int game_weapon_id(const void* character) {
    int id = 0;
    if (!character || !rd((const unsigned char*)character + kWeaponOff, &id, 4) || id < 0 || id > 64)
        return 0;
    return id;
}

int game_aim_ray(float eye[3], float dir[3]) {
    float m[12], frame[12];
    float len;
    if (!g_camera || !rd((const unsigned char*)g_camera + kCameraMatrix, m, 48) || !matrix_ok(m)
        || !room_frame(rd_ptr(g_camera, kViewRoom), frame))
        return 0;
    rooms_compose(frame, m, m);
    memcpy(eye, m + 9, 12);
    memcpy(dir, m + 6, 12);
    len = dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2];
    if (len < 0.5f || len > 1.5f)
        return 0;
    len = 1.0f / (float)sqrt((double)len);
    dir[0] *= len;
    dir[1] *= len;
    dir[2] *= len;
    return 1;
}

/* The camera builds its own transform before the renderer collects
   rooms. Keep its original framing in camera coordinates and follow
   the actual drawn body. Never move the player for a camera correction. */
static struct {
    void* actor;
    void* camera;
    unsigned char* room;
    float original[3], shifted[3], local[3], focus[3], velocity[3];
    struct ParkLanding landing;
    int applied;
    DWORD log_tick;
} g_fall_cam;

static void restore_fall_camera(void* camera) {
    float pos[3];
    if (!g_fall_cam.applied)
        return;
    g_fall_cam.applied = 0;
    if (camera == g_fall_cam.camera && rd_ptr(camera, kViewRoom) == g_fall_cam.room &&
        rd((unsigned char*)camera + kCameraMatrix + 36, pos, 12) && !memcmp(pos, g_fall_cam.shifted, 12))
        wr((unsigned char*)camera + kCameraMatrix + 36, g_fall_cam.original, 12);
}

static void end_fall_camera(void) {
    g_fall_cam.actor = NULL;
    ragdoll_camera_done();
}

static void follow_fall(void) {
    float want[3], frame[12], back[12], turn[12], place[12], camera[12], world[12];
    float inverse[12], pivot[3], native[3], to[3], share, elapsed, blend;
    unsigned char* room;
    int i, falling, same;
    if (!g_knock_enabled || (!config_any_blast(1) && !g_fall_cam.actor &&
        !(g_player && ragdoll_downed(g_player))))
        return;
    falling = g_player && ragdoll_camera_target(g_player, want);
    same = g_fall_cam.actor == g_player && g_fall_cam.camera == g_camera;
    if (!g_player || !g_camera || (!falling && (!same || !ragdoll_camera_landed(g_player))) ||
        (!falling && game_is_dead(g_player)) || rd_ptr(rd_ptr(g_camera, kCamPaths), kPathNow) ||
        !read_place(g_player, &room, place) || !room_frame(room, frame)) {
        if (g_fall_cam.actor || ragdoll_camera_landed(g_player))
            end_fall_camera();
        return;
    }
    rooms_point(frame, place + 9, pivot);
    room = rd_ptr(g_camera, kViewRoom);
    if (!room_frame(room, frame) || !rooms_invert(frame, back) ||
        !rd((unsigned char*)g_camera + kCameraMatrix, camera, 48) || !matrix_ok(camera) ||
        (!falling && (room != g_fall_cam.room || park_far(pivot, g_fall_cam.landing.pivot)))) {
        end_fall_camera();
        return;
    }
    rooms_compose(frame, camera, world);
    elapsed = g_fall_cam.landing.elapsed;
    blend = g_fall_cam.landing.blend;
    if (!same || (falling && blend > 0)) {
        float local[3];
        if (!rooms_invert(world, inverse))
            return;
        rooms_point(inverse, pivot, local);
        /* A second blast during handoff starts from the blended framing.
           Restoring the first blast's full offset would jerk the view. */
        if (same)
            park_blend_eye(local, g_fall_cam.local, park_camera_share(blend));
        else
            memcpy(g_fall_cam.local, local, sizeof local);
        memcpy(g_fall_cam.focus, pivot, 12);
        memset(g_fall_cam.velocity, 0, sizeof g_fall_cam.velocity);
        g_fall_cam.actor = g_player;
        g_fall_cam.camera = g_camera;
    }
    /* Compare the game camera's current framing with the live controller,
       not with the last point on the animated chest. */
    rooms_point(world, g_fall_cam.local, native);
    share = park_camera_follow(&g_fall_cam.landing, g_fall_cam.focus, g_fall_cam.velocity,
        pivot, native, falling ? want : NULL, fminf(g_world_dt, 0.05f));
    if (!falling && config_log() && (elapsed == 0 || (blend == 0 && g_fall_cam.landing.blend > 0) || share == 0)) {
        float x = native[0] - pivot[0], y = native[1] - pivot[1], z = native[2] - pivot[2];
        game_log("knock camera %s after %.3f s native gap %.3f m",
            share == 0 ? "released" : g_fall_cam.landing.blend > 0 ? "blending" : "waiting",
            g_fall_cam.landing.elapsed, sqrtf(x * x + y * y + z * z));
    }
    if (share <= 0.0f) {
        end_fall_camera();
        return;
    }
    for (i = 0; i < 3; ++i)
        to[i] = world[9 + i] + (g_fall_cam.focus[i] - native[i]);
    if (!ragdoll_camera_clear(g_player, world + 9, to))
        return;
    /* The sweep has already checked the full segment from the native
       eye. Shortening it also eases out a wall-limited correction. */
    park_blend_eye(world + 9, to, share);
    rooms_point(back, to, g_fall_cam.shifted);
    if (room_after(room, camera + 9, g_fall_cam.shifted, turn) != room ||
        !room_holds(room, g_fall_cam.shifted))
        return;
    g_fall_cam.room = room;
    memcpy(g_fall_cam.original, camera + 9, 12);
    g_fall_cam.applied = wr((unsigned char*)g_camera + kCameraMatrix + 36, g_fall_cam.shifted, 12);
}

static void check_fall_view(void* view) {
    float m[12], at[3], expected[3], frame[12];
    if (!g_fall_cam.applied || !config_log() || GetTickCount() - g_fall_cam.log_tick < 250 ||
        !rd((unsigned char*)view + kCameraMatrix, m, 48) || !matrix_ok(m) ||
        !room_frame(g_fall_cam.room, frame))
        return;
    g_fall_cam.log_tick = GetTickCount();
    rooms_point(g_draw, m + 9, at);
    rooms_point(frame, g_fall_cam.shifted, expected);
    game_log("knock view %p camera %p eye %.2f %.2f %.2f target %.2f %.2f %.2f error %.3f %.3f %.3f",
        view, g_camera, at[0], at[1], at[2], g_fall_cam.focus[0], g_fall_cam.focus[1], g_fall_cam.focus[2],
        at[0] - expected[0], at[1] - expected[1], at[2] - expected[2]);
}

static void note_camera(void* camera, void* target) {
    float hp;
    void* previous = g_player;
    if (!camera || !g_base || rd_ptr(camera, 0) != g_base + kCameraVtableRva)
        return;
    restore_fall_camera(camera);
    g_camera = camera;
    if (!target)
        return;
    /* The camera often tracks actor+0x17C; health and skeleton are on the actor. */
    if (health_of((unsigned char*)target - kCamActorDelta, &hp) && skeleton_of((unsigned char*)target - kCamActorDelta))
        g_player = (unsigned char*)target - kCamActorDelta;
    else
        g_player = target;
    if (previous != g_player) {
        g_rooms.recheck = 1;
        prone_reset();
        reset_jumps();
    }
    glide();
}

/* The camera gets the frame's X_TimeUpdate. It holds the frame time both with
   and without slow motion (+4, +0x10, the factor at +0xC); the shorter one is
   the time the world lives through. */
static float world_time(const void* time, float real, int* slow) {
    float a, b, speed, game;
    static float shown = 1.0f;
    static DWORD shown_tick;
    static int said;
    if (!said) {
        said = 1;
        game_log("frame time object %s", rd_ptr(time, 0) == g_base + kTimeVtableRva ? "found" : "not found");
    }
    if (rd_ptr(time, 0) != g_base + kTimeVtableRva || !rd((const unsigned char*)time + 4, &a, 4)
        || !rd((const unsigned char*)time + 0x10, &b, 4) || !rd((const unsigned char*)time + 0x0C, &speed, 4)
        || !(a >= 0.0f && a < 10.0f && b >= 0.0f && b < 10.0f))
        return real;
    game = a < b ? a : b;
    *slow = game > 0.0f && game < 0.98f * fmaxf(a, b);
    if (config_log() && config_shoot_dodge()) {
        g_dive_trace.time4 = a;
        g_dive_trace.time10 = b;
        g_dive_trace.speed = speed;
    }
    /* Never run ahead of the wall clock. */
    if (game > real * 1.5f)
        game = real;
    if (real > 0.001f) {
        float ratio = game / real;
        if ((ratio < shown - 0.25f || ratio > shown + 0.25f) && GetTickCount() - shown_tick > 1000) {
            game_log("time real %.4f game %.4f (+4 %.4f +10 %.4f speed %.2f)", real, game, a, b, speed);
            shown = ratio;
            shown_tick = GetTickCount();
        }
    }
    return game;
}

static void trace_dive_frame(float dt, int slow) {
    DWORD now = GetTickCount();
    float place[12] = { 0 }, drawn[12] = { 0 };
    void* top;
    int positioned, placed;
    if (g_dive_trace.player == g_player && slow == g_dive_trace.slow &&
        now - g_dive_trace.tick < (slow || dive_active() ? 200u : 1500u))
        return;
    top = g_player ? model_of(skeleton_of(g_player)) : NULL;
    positioned = g_player && character_place(g_player, place);
    placed = top && game_placement(top, drawn);
    game_log("dive watch player %p anims %p top %p calls %d matched %d starts %d draws %d"
        " slow %d active %d dt %.5f +4 %.5f +10 %.5f factor %.3f"
        " at %d %.2f %.2f %.2f model %d %.2f %.2f %.2f",
        g_player, rd_ptr(g_player, kAnimsOff), top, g_dive_trace.calls, g_dive_trace.matches,
        g_dive_trace.starts, g_dive_trace.drawn, slow, dive_active(), dt,
        g_dive_trace.time4, g_dive_trace.time10, g_dive_trace.speed,
        positioned, place[9], place[10], place[11], placed, drawn[9], drawn[10], drawn[11]);
    g_dive_trace.tick = now;
    g_dive_trace.player = g_player;
    g_dive_trace.top = top;
    g_dive_trace.slow = slow;
    g_dive_trace.calls = g_dive_trace.matches = g_dive_trace.starts = g_dive_trace.drawn = 0;
}

/* Move only within the player's current room. Let the engine keep ownership
   of portals, vertical motion, turning, aiming and all animation messages. */
static void player_dive(float dt, int slow) {
    float frame[12], back[12], place[12], at[3], shift[3], to[3], turn[12], hp;
    unsigned char* here;
    if (!dive_active())
        return;
    if (!g_set_place || !g_refresh || !health_of(g_player, &hp) || hp <= 0.0f
        || !read_place(g_player, &here, place) || !room_frame(here, frame)) {
        game_log("dive stop: no live player position or room transform, player %p room %p", g_player, rd_ptr(g_player, kRoomOff));
        dive_reset();
        return;
    }
    rooms_point(frame, place + 9, at);
    if (!dive_frame(g_player, at, dt, slow, shift))
        return;
    at[0] += shift[0];
    at[2] += shift[2];
    if (!rooms_invert(frame, back)) {
        game_log("dive stop: cannot invert room transform");
        dive_reset();
        return;
    }
    rooms_point(back, at, to);
    if (room_after(here, place + 9, to, turn) != here || !room_holds(here, to)) {
        game_log("dive stop: rebound blocked by room boundary");
        dive_reset();
    } else if (!set_place(g_player, here, to, place)) {
        game_log("dive stop: set_place failed");
        dive_reset();
    } else if (config_log()) {
        static DWORD reported;
        DWORD now = GetTickCount();
        if (now - reported > 80) {
            float actual[12] = { 0 };
            int ok = character_place(g_player, actual);
            game_log("dive move %.4f %.4f target %.3f %.3f readback %d %.3f %.3f",
                shift[0], shift[2], at[0], at[2], ok, actual[9], actual[11]);
            reported = now;
        }
    }
}

static int shift_controller(void* actor, const float from[3], const float to[3], int door) {
    float frame[12], back[12], place[12], at[3], dest[3], turn[12], hp;
    unsigned char *room, *there;
    int driver = scripted_driver(actor);
    if (!g_knock_enabled || !g_set_place || !g_refresh ||
        (driver && !(driver == CAB_RIDE && to[1] < from[1] && !ragdoll_riding(actor))) ||
        (actor == g_player && !config_any_blast(1) && !ragdoll_downed(actor)) ||
        !health_of(actor, &hp) || hp <= 0.0f || marked_dead(actor) ||
        !read_place(actor, &room, place) || !room_frame(room, frame) || !rooms_invert(frame, back))
        return 0;
    rooms_point(frame, place + 9, at);
    // The model origin is at the feet. Only a verified lower landing
    // can change height. Keep facing and respect script moves.
    if (fabsf(at[0] - from[0]) > 0.14f || fabsf(at[2] - from[2]) > 0.14f)
        return 0;
    at[0] += to[0] - from[0];
    at[2] += to[2] - from[2];
    if (to[1] != from[1]) {
        float drop = from[1] - to[1];
        if (!ragdoll_downed(actor) || !(drop > 0.18f && drop <= RAG_LANDING_DROP) ||
            fabsf(at[1] - from[1] - 0.975f) > 0.06f)
            return 0;
        at[1] -= drop;
    }
    rooms_point(back, at, dest);
    there = room_path(room, place + 9, dest, turn, door);
    if (!there || !room_holds(there, dest) || (room != there && to[1] == from[1] && !door))
        return 0;
    if (room != there)
        rooms_compose(turn, place, place);
    return set_place(actor, there, dest, place);
}

int game_knock_shift(void* actor, const float from[3], const float to[3]) {
    return shift_controller(actor, from, to, 0);
}

/* The standing collider can already be on Max's side of a threshold.
   Only a short, floor-tested step through the actual opening may take
   the opener back across. Never infer a crossing from room bounds. */
int game_door_shift(void* actor, const float from[3], const float to[3]) {
    float dx = to[0] - from[0], dz = to[2] - from[2];
    if (actor == g_player || from[1] != to[1] || dx*dx + dz*dz > .25f*.25f ||
        (!ragdoll_reacting(actor) && !ragdoll_downed(actor)))
        return 0;
    return shift_controller(actor, from, to, 1);
}

/* Use the same health and damage calls as the game's landing at 0x68DD39.
   The engine owns invulnerability, the damage flash and any resulting death. */
void game_fall_damage(void* actor, float fraction) {
    float maximum, hp, after;
    if (actor != g_player || !g_damage || !g_max_health || !(fraction > 0 && fraction <= 1) ||
        !health_of(actor, &hp) || hp <= 0 || marked_dead(actor) || !ragdoll_downed(actor))
        return;
    __try {
        maximum = g_max_health(actor, NULL);
        if (!(maximum > 0 && maximum < 1.0e5f))
            return;
        g_damage(actor, NULL, maximum * fraction, 3);
        if (health_of(actor, &after))
            game_log("knock fall damage %p amount %.2f hp %.3f -> %.3f", actor, maximum * fraction, hp, after);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_damage = NULL;
        game_log("knock fall damage failed; it is off");
    }
}

int game_reactions_ready(void) {
    return g_knock_enabled && g_set_place && g_refresh && config_enemy_reactions();
}

int game_knock_target(void* actor, float at[3], float* radius) {
    unsigned char* skin;
    unsigned char target = 0;
    float place[12], hp;
    if (!g_knock_enabled ||
        !health_of(actor, &hp) || hp <= 0.0f || marked_dead(actor))
        return 0;
    if (actor == g_player) {
        if (!config_any_blast(1) || !character_place(actor, place))
            return 0;
        memcpy(at, place + 9, 12);
        *radius = 0.48f;
        return 1;
    }
    skin = rd_ptr(actor, kSkinOff);
    if (!skin || !rd(skin + kAutoAimTarget, &target, 1) || target != 1 || michelle_skin(skin) ||
        !rd(skin + kSkinRadius, radius, 4) || !character_place(actor, place))
        return 0;
    memcpy(at, place + 9, 12);
    return 1;
}

/* Unlike weapons, skin items have no later pass. Mirror the call at
   0x688B06 with the original time and embedded placed object. The game
   asks bone_detour for each item's mount and updates its room as well. */
static void tick_accessories(void* actor, void* time) {
    unsigned char* items = rd_ptr(actor, kAccessoriesOff);
    if (!g_accessories_tick || !time || !items || rd_ptr(items, kAccessoriesOwner) != actor)
        return;
    __try {
        g_accessories_tick(items, NULL, time, (unsigned char*)actor + kPlacedOff);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_accessories_tick = NULL;
        game_log("knock skin update failed; it is off");
    }
}

/* On the rooftops Vinnie's forward roll (clip 20) plays jumpForward.kf2
   and sends C_Jump(6) at frame 10. The player uses that clip for a roll. */
static int vinnie_skin(const void* actor) {
    const char* name = (const char*)rd_ptr(rd_ptr(actor, kSkinOff), kSkinName);
    __try {
        return name && !_stricmp(name, "gognitti_vinnie");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

/* The selected lower animation identifies the next launch. A roll can send
   the same message, and bullet time alone says nothing about the move.
   Apply height once, before the first gravity step at any frame rate. */
static void __fastcall jump_detour(void* actor, void* edx, void* message) {
    float before, after, adjusted, height;
    unsigned char* velocity;
    enum JumpKind kind = JumpNone;
    int vinnie = 0;
    // An early blast may precede the dive's timed C_Jump message.
    if (actor && actor == g_interrupted_dodge)
        return;
    if (actor && actor == g_player && actor == g_jump_player) {
        kind = g_jump_kind;
        g_jump_player = NULL;
    } else if (actor && actor != g_player && g_jump_enabled) {
        if (actor == g_vinnie_jump.actor)
            g_vinnie_jump.actor = NULL;
        vinnie = vinnie_skin(actor);
    }
    if ((!vinnie && kind == JumpNone) || game_is_dead(actor) || (g_knock_enabled && ragdoll_downed(actor))) {
        g_jump_start(actor, edx, message);
        return;
    }
    velocity = (unsigned char*)actor + kGravityOff + kVelocityY;
    if (!rd(velocity, &before, 4)) {
        g_jump_start(actor, edx, message);
        return;
    }
    g_jump_start(actor, edx, message);
    if (!rd(velocity, &after, 4))
        return;
    if (vinnie) {
        float timer;
        if (after > 0 && fabsf(after - before - 6.f) < 0.001f &&
            rd((unsigned char*)actor + kJumpTimerOff, &timer, 4) && timer == 0.5f) {
            memset(&g_vinnie_jump, 0, sizeof g_vinnie_jump);
            g_vinnie_jump.actor = actor;
            g_vinnie_jump.pending = 1;
        }
        return;
    }
    height = config_jump_height(kind == JumpShootDodge);
    adjusted = jump_velocity(before, after, height);
    if (adjusted != after && !wr(velocity, &adjusted, 4))
        adjusted = after;
    game_log("jump height %s x%.3f vy %.3f -> %.3f (before %.3f)",
        kind == JumpShootDodge ? "shoot dodge" : "normal", height, after, adjusted, before);
}

/* Only C_Jump sets the timer to exactly 0.5. Movement decrements it after
   the sweep, even for the short slice left over at an animation message.
   The outer tick supplies the real frame duration. Leave the game's time,
   velocity, horizontal motion and collision response intact. */
static void jump_displacement(void* motion, float* delta, const unsigned char* step) {
    const unsigned char* actor;
    const unsigned char* frame;
    struct JumpState* jump;
    float timer, dt, speed, gravity, seconds, real, place[12], original;
    if (!g_jump_frame)
        return;
    actor = g_jump_frame->actor;
    frame = g_jump_frame->time;
    if (!actor || !frame || motion != actor + kGravityOff)
        return;
    jump = actor == g_player ? &g_jump : &g_vinnie_jump;
    if (jump == &g_vinnie_jump && jump->actor != actor)
        return;
    if (!rd(actor + kJumpTimerOff, &timer, 4) || !(timer > 0.0f && timer <= 0.5f) ||
        (timer < 0.5f && jump->actor != actor))
        return;
    if (jump == &g_vinnie_jump && (jump->pending != (timer == 0.5f) || !vinnie_skin(actor))) {
        jump->actor = NULL;
        return;
    }
    if (rd_ptr(step, 0) != g_base + kTimeVtableRva || !rd(step + 4, &dt, 4) || !(dt > 0 && dt < 0.2f))
        return;
    if (timer < 0.5f) {
        if (jump->rise.remaining > 0.0f)
            delta[1] = jump_continue(&jump->rise, dt, delta[1]);
        return;
    }
    jump->actor = NULL;
    jump->pending = 0;
    if (rd_ptr(frame, 0) != g_base + kTimeVtableRva || !rd(frame + 4, &seconds, 4) ||
        !rd(frame + 0x10, &real, 4) || !rd(actor + kGravityOff + kGravityY, &gravity, 4) ||
        !rd(actor + kGravityOff + kVelocityY, &speed, 4) || game_is_dead(actor))
        return;
    /* The original call already advanced velocity by g * dt. */
    speed -= gravity * dt;
    original = delta[1];
    delta[1] = jump_takeoff(&jump->rise, seconds, real, dt, speed, gravity, original);
    jump->trace = config_log() && character_place(actor, place);
    if (jump->trace) {
        jump->start = place[10];
        jump->peak = 0.0f;
        game_log("%shigh fps jump frame %.6f real %.6f slice %.6f vy %.3f gravity %.3f dy %.5f -> %.5f advance %.5f",
            jump == &g_jump ? "" : "Vinnie ", seconds, real, dt, speed, gravity, original, delta[1], jump->rise.advance);
    }
    if (jump->trace || jump->rise.remaining > 0.0f)
        jump->actor = g_jump_frame->actor;
}

static void __fastcall gravity_step_detour(void* motion, void* edx, float* delta, const void* time) {
    g_gravity_step(motion, edx, delta, time);
    if (g_jump_frame && (unsigned char*)_ReturnAddress() == g_base + kGravityCallRva + sizeof kGravityCallSig)
        jump_displacement(motion, delta, time);
}

static void jump_after_move(struct JumpState* jump, const unsigned char* actor) {
    float speed, timer, place[12];
    if (!rd(actor + kGravityOff + kVelocityY, &speed, 4) || !rd(actor + kJumpTimerOff, &timer, 4)) {
        jump->actor = NULL;
        return;
    }
    if (jump->pending && timer == 0.5f && speed > 0)
        return; // the animation message may be the last thing in this tick
    if (jump->trace && character_place(actor, place))
        jump->peak = fmaxf(jump->peak, place[10] - jump->start);
    if (!(speed > 0.0f && timer > 0.0f) || (!jump->trace && jump->rise.remaining <= 0.0f)) {
        if (jump->trace)
            game_log("%shigh fps jump rise %.3f m at %.4f s, vy %.3f",
                jump == &g_jump ? "" : "Vinnie ", jump->peak, 0.5f - timer, speed);
        jump->actor = NULL;
    }
}

/* Keep native animation movement from displacing the physics landing.
   Leave room changes, scripted moves and death alone. */
static void undo_fall_movement(void* actor, unsigned char* room, const float start[12]) {
    unsigned char* after;
    float place[12];
    if (g_set_place && g_refresh && ragdoll_downed(actor) && !game_is_dead(actor) &&
        read_place(actor, &after, place) && room == after) {
        float x = place[9] - start[9], y = place[10] - start[10], z = place[11] - start[11];
        float drift = x*x + y*y + z*z;
        if (drift > 1.e-10f && drift <= .50f * .50f)
            set_place(actor, room, start + 9, place);
    }
}

static int falling_fire_tick(void* actor, struct GunOwner* aiming, void* edx, void* time) {
    unsigned char* room;
    float start[12];
    if (!g_set_place || !g_refresh || !read_place(actor, &room, start) || !room_holds(room, start + 9))
        return 0;
    gun_reaction_tick(aiming, edx, time);
    undo_fall_movement(actor, room, start);
    return 1;
}

static void interrupted_dodge_tick(void* actor, void* edx, void* time, int airborne) {
    unsigned char* room;
    float start[12];
    int pin = !airborne && read_place(actor, &room, start);
    g_interrupted_dodge = actor;
    g_character_tick(actor, edx, time);
    g_interrupted_dodge = NULL;
    if (pin)
        undo_fall_movement(actor, room, start);
}

/* Suspend only the affected character's actions. Damage, death, the camera
   clock and equipment remain live. No persistent input flag to clear. */
/* Native footstep projectiles can be created during the character tick.
   Keep their hints local to this actor and this one animation update. */
static struct StepTick {
    unsigned owner, hints;
} *g_step_tick;
static void sample_steps(void* actor, const struct StepTick* steps);

static void __fastcall character_tick_detour(void* actor, void* edx, void* time) {
    float radius, at[3];
    struct GunOwner *runner = NULL, *aiming = NULL;
    int down = g_knock_enabled && ragdoll_downed(actor);
    if (actor && actor == g_vinnie_jump.actor && (down || game_is_dead(actor)))
        g_vinnie_jump.actor = NULL;
    /* A driver's controller follows its parent even while the skeleton is
       simulated. Never undo that movement or suspend the level's events. */
    if ((down || (ragdoll_reaction_count() && ragdoll_reacting(actor))) && actor != g_player &&
        (scripted_driver(actor) || ragdoll_riding(actor))) {
        if (guns_running())
            guns_actor(actor);
        g_character_tick(actor, edx, time);
        return;
    }
    int pause = g_knock_enabled && actor != g_player && (down || config_enemy_reactions() || ragdoll_reaction_count()) &&
        gun_pause_reaction(actor, &aiming);
    if (guns_running() && actor != g_player && !pause && !aiming)
        runner = guns_actor(actor);
    if (down || pause) {
        // The normal tick queues a separate weapon pass. Retain that pass
        // while actions are suspended. It queries both hand mounts through
        // bone_asked and clears the flag itself, including on the last frame.
        unsigned char refresh = 1;
        if (down && aiming && falling_fire_tick(actor, aiming, edx, time))
            return;
        if (actor == g_player) {
            float place[12];
            int airborne = character_place(actor, place) && ragdoll_landing(actor, place + 9);
            prone_reset();
            g_jump_player = NULL;
            g_jump.actor = NULL;
            if (g_ready.prone && ragdoll_dodge_pending(actor) && !game_is_dead(actor)) {
                interrupted_dodge_tick(actor, edx, time, airborne);
                return;
            }
            if (airborne) {
                g_character_tick(actor, edx, time);
                return;
            }
        }
        if (actor == g_player && config_log()) {
            static DWORD tick;
            DWORD now = GetTickCount();
            if (now - tick > 500) {
                tick = now;
                game_log("knock player actions paused %p", actor);
            }
        }
        if (wr((unsigned char*)actor + kUpdateEquipment, &refresh, 1)) {
            tick_accessories(actor, time);
            if (!down && pause && knock_tracking() && game_knock_target(actor, at, &radius))
                knock_candidate(actor, at, radius);
        }
        return;
    }
    /* A timed C_Jump can arrive inside this very tick. Only inspect the
       skin on a launch, never on every tick of an ordinary NPC. */
    int player = actor == g_player && (g_jump_enabled || g_jump.actor || g_prone_enabled) && !game_is_dead(actor);
    int gravity = actor == g_player ? player && (g_jump_enabled || g_jump.actor == actor) : g_jump_enabled;
    struct JumpFrame frame = { actor, time }, *outer = g_jump_frame;
    struct StepTick steps = {0}, *previousSteps = g_step_tick;
    int sample = g_ready.pools && g_wounds_enabled && wounds_steps_active() && actor &&
        rd((unsigned char*)actor + kIdOff, &steps.owner, sizeof steps.owner);
    g_step_tick = sample ? &steps : NULL;
    g_jump_frame = gravity ? &frame : NULL;
    if (player && g_prone_enabled)
        prone_tick(actor, edx, time);
    else if (aiming)
        gun_reaction_tick(aiming, edx, time);
    else
        g_character_tick(actor, edx, time);
    g_jump_frame = outer;
    g_step_tick = previousSteps;
    if (sample)
        sample_steps(actor, &steps);
    if (player && actor == g_jump.actor)
        jump_after_move(&g_jump, actor);
    else if (actor && actor == g_vinnie_jump.actor)
        jump_after_move(&g_vinnie_jump, actor);
    if (player)
        return;
    if (g_knock_enabled && config_enemy_reactions() && actor != g_player)
        ragdoll_observe(actor);
    if (runner)
        guns_finish_actor(runner, actor);
    if (g_knock_enabled && actor != g_player && knock_tracking() && game_knock_target(actor, at, &radius))
        knock_candidate(actor, at, radius);
}

static int g_hit_pending;

static void remember_physical_hit(void* actor) {
    struct PhysicalHit* slot = g_physical_hit;
    unsigned number;
    void *anims, *skeleton;
    /* A boss between flinches still needs to consume the native hurt
       choice or automatic fire can lock him in the game's pain clip. */
    if (!actor || actor == g_player || (!ragdoll_reacting(actor) && !ragdoll_downed(actor) &&
        !(game_reactions_ready() && game_boss(actor))) ||
        !(anims = rd_ptr(actor, kAnimsOff)) || !(skeleton = skeleton_of(actor)) ||
        !rd((unsigned char*)actor + kIdOff, &number, 4))
        return;
    for (int i = 0; i < kBodies; ++i) {
        struct PhysicalHit* hit = &g_physical_hit[i];
        if (hit->actor == actor || hit->anims == anims) {
            slot = hit;
            break;
        }
        if (!hit->actor || hit->remaining < slot->remaining)
            slot = hit;
    }
    slot->actor = actor;
    slot->anims = anims;
    slot->skeleton = skeleton;
    slot->number = number;
    slot->remaining = .25f;
    g_hit_pending = 1;
}

/* Count only game time after control returns. The lower and upper
   selectors can start their two halves on separate resumed ticks. */
static void age_physical_hits(float dt) {
    g_hit_pending = 0;
    for (int i = 0; i < kBodies; ++i) {
        struct PhysicalHit* hit = &g_physical_hit[i];
        if (hit->actor && !ragdoll_reacting(hit->actor) && !ragdoll_downed(hit->actor) &&
            (hit->remaining -= dt) <= 0)
            memset(hit, 0, sizeof *hit);
        if (hit->actor) g_hit_pending = 1;
    }
}

/* A save load can reuse every object address. The projectile pool's
   load callback invalidates this marker even on the same level. */
static struct { void *player, *camera, *level; } g_paused_menu;

static void game_menu_seen(void) {
    g_paused_menu.player = g_player;
    g_paused_menu.camera = g_camera;
    g_paused_menu.level = g_rooms.level;
}

static void game_menu_loaded_save(void) {
    g_paused_menu.player = NULL;
    clear_wounds();
    reset_jumps();
}

static int menu_resumed(void) {
    int same = g_player && g_paused_menu.player == g_player &&
        g_camera == g_paused_menu.camera && g_rooms.level == g_paused_menu.level;
    g_paused_menu.player = NULL;
    return same;
}

static void after_camera(const void* time) {
    LARGE_INTEGER now;
    float dt = 0.0f;
    int slow = 0;
    near_misses_active();
    geometry_pass();
    if (g_qpc_freq.QuadPart && QueryPerformanceCounter(&now)) {
        if (g_qpc_prev)
            dt = (float)(now.QuadPart - g_qpc_prev) / (float)g_qpc_freq.QuadPart;
        g_qpc_prev = now.QuadPart;
    }
    /* No simulation time passes in Options. Keep the current falls and
       recoveries, but retain the full reset on a load or actor change. */
    if (menu_resumed() && dt > 0.25f)
        dt = 0.0f;
    if (dt > 0.25f) {
        g_rooms.recheck = 1;
        geometry_reset(NULL);
        /* A loaded save can re-use every address in the old door map. */
        door_reset();
        if (dive_active())
            game_log("dive stop: long frame %.3f", dt);
        dive_reset();
        knock_reset();
        prone_reset();
        reset_jumps();
        ragdoll_release_down();
        memset(g_physical_hit, 0, sizeof g_physical_hit);
        dt = 0.0f;
    }
    if (dt > 0.0f)
        dt = world_time(time, dt, &slow);
    g_world_dt = dt;
    stats_enter(STAT_HOOKS);
    if (g_near_active)
        ragdoll_near_restore(NULL);
    release_revived();
    if (g_wounds_enabled)
        follow_wounds(dt);
    if (config_log() && config_shoot_dodge())
        trace_dive_frame(dt, slow);
    if (g_dive_enabled) {
        player_dive(dt, slow);
        if (!config_shoot_dodge() && !dive_active())
            g_dive_enabled = 0;
    }
    if (g_knock_enabled) {
        float m[12];
        knock_frame(g_player, g_player && character_place(g_player, m) ? m + 9 : NULL, dt);
    }
    policy_frame(dt);
    if (g_hit_pending && dt > 0)
        age_physical_hits(dt);
    g_landing_time = time;
    ragdoll_advance(dt);
    g_landing_time = NULL;
    if (g_wounds_enabled && g_ready.pools)
        wounds_pool_frame(dt);
    if (guns_running() && dt > 0) guns_frame(dt);
    follow_fall();
    if (g_finishing_knock && !g_fall_cam.actor && !ragdoll_has_falls()) {
        g_finishing_knock = g_knock_enabled = 0;
        knock_reset();
    }
    stats_leave();
}

/* Has this man been dead all along? Then he is a body, whatever the game has
   done to its mark. One who has been revived has health. */
static int still_dead(void* character) {
    float hp;
    return character != g_player && (body_of(character) || ragdoll_has(character))
        && health_of(character, &hp) && hp <= 0.0f;
}

/* A script that takes a dead man away makes him one without health, but not
   dead, and the damage his body has taken since kills him again in the same
   frame. The script hears of that death and in a few seconds takes him away
   once more, and so on. So he stays dead; getting his health back wakes him. */
static void __fastcall settle_detour(void* character, void* edx, int still) {
    static int said;
    if (!(still & 0xFF) && (unsigned char*)_ReturnAddress() == g_base + kTakenAwayRva && still_dead(character)) {
        still = 1;
        if (said < 40) {
            said++;
            game_log("rag %p is taken away by a script, but stays dead", character);
        }
    }
    g_settle(character, edx, still);
}

/* The shadow update samples the native fall before the scene places the
   ragdoll. Let the engine remove both projected shadows in its own update.
   Never settle the actor, stop the death event or change the next tick. */
static void __fastcall shadow_update_detour(void* actor, void* edx) {
    unsigned char *flag, previous, hidden = 1;
    if (!actor || !ragdoll_restore_corpse_pose(actor)) {
        g_shadow_update(actor, edx);
        return;
    }
    flag = (unsigned char*)actor + kSettledOff;
    if (!rd(flag, &previous, 1) || previous || !wr(flag, &hidden, 1)) {
        g_shadow_update(actor, edx);
        return;
    }
    __try {
        g_shadow_update(actor, edx);
    } __finally {
        wr(flag, &previous, 1);
    }
}

static int starts(const void* choice, int* number) {
    unsigned char start = 0, speak = 0;
    *number = -1;
    if (!rd((const unsigned char*)choice + kChoiceStarts, &start, 1)
        || !rd((const unsigned char*)choice + kChoiceSpeaks, &speak, 1) || !(start || speak))
        return 0;
    rd((const unsigned char*)choice + kChoiceNumber, number, 4);
    return 1;
}

static void trace_dive_play(void* anims, const void* lower, const void* upper, int any, int a, int b) {
    int lo = -1, hi = -1;
    g_dive_trace.calls++;
    if (!anims || !g_player || anims != rd_ptr(g_player, kAnimsOff))
        return;
    ++g_dive_trace.matches;
    g_dive_trace.starts += any;
    if (lower)
        rd((const unsigned char*)lower + kChoiceNumber, &lo, 4);
    if (upper)
        rd((const unsigned char*)upper + kChoiceNumber, &hi, 4);
    if (lo != g_dive_trace.lower || hi != g_dive_trace.upper || (any && g_dive_trace.starts <= 8)) {
        game_log("dive anim selected %d/%d started %d/%d active %d", lo, hi, a, b, dive_active());
        g_dive_trace.lower = lo;
        g_dive_trace.upper = hi;
    }
}

/* The standing and wounded variants of the two weapon stances use
   four 70-clip banks. Each has two directional pain reactions. */
static int hurt_clip(int clip) {
    return clip >= 0 && clip < 280 && (clip % 70 == 47 || clip % 70 == 48);
}

static int physical_hit_owner(void* anims) {
    for (int i = 0; i < kBodies; ++i) {
        struct PhysicalHit* hit = &g_physical_hit[i];
        unsigned number;
        void* actor = hit->actor;
        if (!actor || hit->anims != anims)
            continue;
        if (actor != g_player && rd((unsigned char*)actor + kIdOff, &number, 4) &&
            number == hit->number && rd_ptr(actor, kAnimsOff) == anims &&
            skeleton_of(actor) == hit->skeleton && !game_is_dead(actor))
            return 1;
        memset(hit, 0, sizeof *hit);
    }
    return 0;
}

/* Consume the native choice without replaying the hit. Work on this
   call's copy only. A shot or reload message has its own clip number. */
static int skip_hurt(void** layer, unsigned char* copy) {
    int clip, event;
    if (!*layer || !rd(*layer, copy, kChoiceBytes))
        return 0;
    memcpy(&clip, copy + kChoiceNumber, 4);
    memcpy(&event, copy + kChoiceMessageNumber, 4);
    if (!(copy[kChoiceStarts] && hurt_clip(clip)) && !(copy[kChoiceSpeaks] && hurt_clip(event)))
        return 0;
    if (hurt_clip(clip))
        copy[kChoiceStarts] = 0;
    if (hurt_clip(event))
        copy[kChoiceSpeaks] = 0;
    *layer = copy;
    return 1;
}

/* The scream of a dying man belongs to the first frame of his death animation.
   He dies once, so once that has begun nothing more is started for him: neither
   the same animation again nor another one. */
static void __fastcall play_detour(void* anims, void* edx, void* lower, void* upper, int keep, int turn) {
    static int said;
    unsigned char copies[2 * kChoiceBytes], filtered[2 * kChoiceBytes], melee[2 * kChoiceBytes];
    int i, a, b, any, startedRoll = 0;
    stats_enter(STAT_HOOKS);
    any = starts(lower, &a);
    any |= starts(upper, &b);
    if (config_log() && config_shoot_dodge())
        trace_dive_play(anims, lower, upper, any, a, b);
    if ((g_dive_enabled || g_knock_enabled || g_jump_start) && any && g_player && anims &&
        rd_ptr(g_player, kAnimsOff) == anims && !prone_repeat(a, b)) {
        if (g_jump_start && a >= 0 && !g_interrupted_dodge) {
            g_jump_kind = jump_kind(a);
            g_jump_player = g_jump_kind != JumpNone ? g_player : NULL;
        }
        /* A jump can finish under the physics pose. The selector sends
           its return to idle only once. Let g_play consume it, or the
           falling animation sticks until the next movement command. */
        if (!(g_knock_enabled && ragdoll_downed(g_player))) {
            if (g_dive_enabled)
                dive_animation(g_player, a, b);
            if (g_knock_enabled) {
                ragdoll_rise_animation(g_player, a);
                knock_animation(g_player, a);
            }
        } else if (config_log()) {
            game_log("knock player underlying animation %d/%d", a, b);
        }
    }
    for (i = 0; i < kBodies; i++) {
        struct Body* body = &g_body[i];
        if (!body->character || rd_ptr(body->character, kAnimsOff) != anims)
            continue;
        /* The death itself may get here a frame or two after the mod. */
        if (body->updates++ < 3 || GetTickCount() - body->since < 300 || !any || !still_dead(body->character))
            break;
        if (said < 60) {
            said++;
            game_log("rag %p would start animation %d/%d, but is dead", body->character, a, b);
        }
        stats_leave();
        return;
    }
    if (any && anims && g_hit_pending && physical_hit_owner(anims)) {
        int skipped = skip_hurt(&lower, filtered);
        skipped |= skip_hurt(&upper, filtered + kChoiceBytes);
        if (skipped)
            game_log("reaction consumed native hurt %p choice %d/%d", anims, a, b);
    }
    if (guns_running() && anims) {
        melee_play(anims, &lower, &upper, melee);
        startedRoll = gun_idle(anims, &lower, &upper, copies);
    }
    stats_leave();
    g_play(anims, edx, lower, upper, keep, turn);
    if (startedRoll)
        game_log("weapon roll playback returned anims %p", anims);
}

/* Every death goes through here: shot, blown up, fallen, killed by a script. */
static void __fastcall die_detour(void* character, void* edx) {
    stats_enter(STAT_HOOKS);
    if (g_wounds_enabled) {
        for (int i = 0; i < g_woundEnd; ++i)
            if (g_woundOwner[i].actor == character)
                g_woundOwner[i].dead = 1;
    }
    if (character == g_vinnie_jump.actor)
        g_vinnie_jump.actor = NULL;
    if (character == g_player) {
        prone_reset();
        g_jump_player = NULL;
        g_jump.actor = NULL;
        if (dive_active())
            game_log("dive stop: player died");
        dive_reset();
        knock_reset();
    }
    if (scripted_bed_pose(character)) {
        struct Body* old = body_of(character);
        if (old)
            old->character = NULL;
        game_log("scripted Michelle pose %p left to the game", character);
    } else if (!marked_dead(character)) {
        if (guns_running() && character != g_player) guns_death(character);
        if (g_settle && still_dead(character)) {
            game_log("rag %p would die again, still the same corpse", character);
            g_settle(character, NULL, 1);
            stats_leave();
            return;
        }
        check_place(character);
        policy_on_death(character);
    }
    stats_leave();
    g_die(character, edx);
}

__declspec(naked) static void camera_detour(void) {
    __asm {
        push ebp
        mov ebp, esp
        push ecx
        push dword ptr [ebp+8]
        push ecx
        call note_camera
        add esp, 8
        pop ecx
        push dword ptr [ebp+0x0C]
        push dword ptr [ebp+8]
        call dword ptr [g_camera_orig]
        push dword ptr [ebp+0x0C]
        call after_camera
        add esp, 4
        mov esp, ebp
        pop ebp
        ret 8
    }
}

static int wound_melee_type(const void* projectile);
static int shot_way(const void* projectile, float out[3]);

static int current_contact(const struct RagdollAreaContact* hit) {
    return hit->character && game_is_dead(hit->character) &&
           model_of(skeleton_of(hit->character)) == hit->top;
}

/* CharacterHit often omits dead actors. Only the visual layer receives
   this estimate of fire intensity, never health or the physics policy. */
static float fire_strength(const float profile[4], float distance) {
    float inner = profile[0], outer = profile[1], center = profile[2], edge = profile[3];
    if (!(inner >= 0 && inner <= outer && center >= 0 && center < 1.e5f &&
          edge >= 0 && edge < 1.e5f))
        return 1.f;
    float t = distance > inner && outer > inner ? (distance - inner) / (outer - inner) : 0;
    float strength = center + (edge - center) * t;
    return strength > 1.f ? strength : 1.f;
}

static void wound_tip(const struct RagdollAreaContact* hit, void* projectile,
                      int kind, const float at[3], const float way[3]) {
    float dir[3];
    memcpy(dir, way, sizeof dir);
    if (!dir[0] && !dir[1] && !dir[2]) {
        float len2 = 0;
        for (int j = 0; j < 3; ++j) {
            dir[j] = hit->point[j] - at[j];
            len2 += dir[j]*dir[j];
        }
        if (len2 < 1.e-8f) {
            dir[0] = dir[2] = 0;
            dir[1] = -1;
        } else {
            float scale = 1.f / sqrtf(len2);
            for (int j = 0; j < 3; ++j) dir[j] *= scale;
        }
    }
    if (g_woundFlight.projectile == projectile) {
        /* Wait for the swept tip. It can reach a different part
           before the projectile stops on the floor. */
        g_woundFlight.tip = *hit;
        memcpy(g_woundFlight.tipDir, dir, sizeof dir);
    } else
        policy_swing_contact(hit->character, projectile, kind, hit->part, hit->point, dir);
}

/* Grenades, launcher shells, Molotov fire and melee swings all come through
   here. The projectile keeps its place at +0x91; the message is the database's
   P_Explosion(inner, outer, damage, edge damage, fire, explosion, melee,
   level): outer radius at +0x34, the four flags at +0x40. A projectile without
   its object at +0x9D is skipped by the game as well. */
static void __fastcall explosion_detour(void* projectile, void* edx, void* message) {
    struct GunOwner* previous = g_swing;
    const float* previousCenter = g_woundCenter;
    void* previousMelee = g_woundMelee;
    struct WoundFlames previousFlames = g_woundFlames;
    float at[3], outer = 0.0f;
    unsigned char flag[4] = { 0, 0, 0, 0 };
    int kind = BLAST_OTHER, weapon = 0, placed = 0;
    struct RagdollAreaContact contacts[kBodies];
    int count = 0, swingKind = 0;
    float profile[4] = {0}, swingDir[3] = {0};
    int ok;
    stats_enter(STAT_HOOKS);
    ok = rd_ptr(projectile, kShotRoomOff) != NULL
        && rd((const unsigned char*)projectile + kShotPosOff, at, 12)
        && rd((const unsigned char*)message + 0x34, &outer, 4)
        && rd((const unsigned char*)message + 0x40, flag, 4)
        && at[0] > -1.0e5f && at[0] < 1.0e5f && at[1] > -1.0e5f && at[1] < 1.0e5f
        && at[2] > -1.0e5f && at[2] < 1.0e5f && outer > 0.0f && outer < 100.0f;
    if (ok) {
        float frame[12];
        placed = room_frame(rd_ptr(projectile, kShotRoomOff), frame);
        if (!placed)
            game_log("blast in a room of no known level");
        rooms_point(frame, at, at);
        if (flag[2])
            kind = BLAST_MELEE;
        else if (flag[0])
            kind = BLAST_FIRE;
        else if (flag[1])
            kind = BLAST_EXPLOSION;
        if (kind == BLAST_MELEE && guns_running()) {
            // The game can change the projectile's owner on first contact.
            struct GunOwner* swing = melee_source(projectile, 1);
            if (swing && !melee_reaches(swing)) {
                stats_leave();
                return;
            }
            g_swing = swing;
        } else
            g_swing = NULL;
        game_log("blast %d flags %d%d%d%d radius %.2f at %.2f %.2f %.2f", kind,
            flag[0], flag[1], flag[2], flag[3], outer, at[0], at[1], at[2]);
        weapon = policy_before_explosion(kind, projectile);
        /* Query before native damage so a newly killed character cannot
           receive both a lethal mark and a synthetic corpse mark. */
        if (placed && g_wounds_enabled && (kind == BLAST_FIRE || kind == BLAST_MELEE) &&
            (config_wounds(MENU_WOUNDS_ENEMIES) || config_wounds(MENU_WOUNDS_PLAYER) ||
             (kind == BLAST_MELEE && config_wounds(MENU_WOUNDS_MELEE_SOUND)))) {
            if (kind == BLAST_FIRE && config_wounds(MENU_WOUNDS_CORPSE_BURNS)) {
                count = ragdoll_area_contacts(at, outer, contacts, kBodies);
                if (count)
                    rd((const unsigned char*)message + 0x30, profile, sizeof profile);
            } else if (kind == BLAST_MELEE && config_wounds(MENU_WOUNDS_CORPSES) &&
                       (swingKind = wound_melee_type(projectile)) != 0) {
                /* The game's 0.8/1.2 m wave also pushes bystanders. A
                   bruise needs the tip itself to be next to the skin. */
                count = ragdoll_area_contacts(at, outer < .16f ? outer : .16f, contacts, kBodies);
                if (count)
                    shot_way(projectile, swingDir);
            }
        }
    }
    stats_leave();
    g_woundCenter = placed ? at : NULL;
    g_woundMelee = kind == BLAST_MELEE ? projectile : NULL;
    g_woundFlames.contacts = contacts;
    g_woundFlames.count = kind == BLAST_FIRE ? count : 0;
    g_explode(projectile, edx, message);
    g_woundFlames = previousFlames;
    g_woundMelee = previousMelee;
    g_woundCenter = previousCenter;
    g_swing = previous;
    stats_enter(STAT_HOOKS);
    const struct RagdollAreaContact* nearestTip = NULL;
    for (int i = 0; i < count; ++i) {
        const struct RagdollAreaContact* hit = &contacts[i];
        if (!current_contact(hit))
            continue;
        if (kind == BLAST_FIRE) {
            /* Unreported corpse. The same per-actor cooldown applies. */
            const float fallback[3] = {0, .6f, -.8f};
            body_hit(hit->character, hit->part, hit->point, fallback, WOUNDS_FIRE,
                     fire_strength(profile, hit->distance), 1, at);
        } else if (!nearestTip || hit->distance < nearestTip->distance)
            nearestTip = hit;
    }
    if (nearestTip)
        wound_tip(nearestTip, projectile, swingKind, at, swingDir);
    if (ok)
        policy_after_explosion(kind, weapon, at, outer);
    stats_leave();
}

/* Characters seen so far, to find whose weapon fired a projectile. */
enum { kMen = 128 };
static void* g_men[kMen];
static int g_next_man;

static void note_man(void* character) {
    int i;
    for (i = 0; i < kMen; i++)
        if (g_men[i] == character)
            return;
    if (!skeleton_of(character))
        return;
    g_men[g_next_man] = character;
    g_next_man = (g_next_man + 1) % kMen;
}

static int shooter_weapon(const void* projectile) {
    unsigned owner = 0, id = 0;
    int i;
    if (!rd((const unsigned char*)projectile + kShotOwnerOff, &owner, 4))
        return 0;
    for (i = 0; i < kMen; i++)
        if (g_men[i] && rd((const unsigned char*)g_men[i] + kIdOff, &id, 4) && id == owner && skeleton_of(g_men[i]))
            return game_weapon_id(g_men[i]);
    return 0;
}

/* Every bullet that hits a character ends up here, before it takes health:
   the damage, the shooter and the name of the struck bone (the engine's string
   keeps its characters at +4). */
static int __fastcall bullet_detour(void* character, void* edx, float damage, int type, void* shooter,
    void* bone) {
    char name[32];
    float hp = 0, after;
    int corpse = 0, held = 0, result;
    // Both direct contact and the small melee blast use this callback.
    // Block collateral hits before health, flinches and disarms see them.
    if (g_swing && (character != g_player || !melee_reaches(g_swing)))
        return 0;
    stats_enter(STAT_HOOKS);
    read_text((const char*)rd_ptr(bone, 4), name, sizeof name);
    note_man(character);
    note_man(shooter);
    if (damage > 0 && near_misses_active())
        ragdoll_near_hit(character);
    if (health_of(character, &hp)) {
        if (g_weapon_enabled && hp > 0 && damage > 0 && (type == 0 || type == 1) && gun_hit(character, shooter, name)) {
            stats_leave();
            return 0;
        }
        if (g_woundFlight.type)
            g_woundFlight.shooterWeapon = game_weapon_id(shooter);
        int dead = game_is_dead(character);
        if (g_wounds_enabled && (damage > 0 || (dead && damage == 0)) &&
            (g_woundMelee || g_woundFlight.ignore))
            wound_swing(g_woundMelee ? g_woundMelee : g_woundFlight.projectile,
                        character, shooter, dead, damage, type, name);
        if (policy_on_bullet(character, shooter, dead, hp, damage, type, name)) {
            remember_physical_hit(character);
            if (g_weapon_enabled)
                held = game_weapon_id(character);
        }
        corpse = hp <= 0.0f && (marked_dead(character) || still_dead(character));
    }
    stats_leave();
    /* A corpse has nothing left to lose; the game would only wake him to be
       hurt. Blood and the sound of the hit are the projectile's own. */
    if (corpse)
        return 0;
    result = g_bullet(character, edx, damage, type, shooter, bone);
    /* A wounded hand takes ordinary damage. Only a survivor can lose
       the weapon this way. Death has its own one-shot drop and magazine. */
    if (held && health_of(character, &after) && after > 0 && after < hp && !marked_dead(character) &&
        held == game_weapon_id(character))
        gun_arm_wound(character, shooter, name, damage);
    return result;
}

/* PS_StartEffect and P_CreateProjectile are separate effects. The latter
   only leaves a decal. Use the same non-looping particle receiver the
   character uses for animation events, including its content/detail checks. */
static void blood_spray(void* actor, int part, const float hit[3], const float dir[3]) {
    /* The receiver reads these three inline strings synchronously from
       X_ParticleSystemMessage_PlayAnimation (+2F, +4D and +6D). */
    struct {
        unsigned char header[0x2F];
        char tag[30], effect[32], bone[12];
        unsigned char ready;
    } msg = { {0}, "", "blood_medium", "", 1 };
    static int missed;
    unsigned char* receiver = (unsigned char*)actor + kParticlesOff;
    unsigned char* manager = rd_ptr(receiver, kParticleManager);
    unsigned char *before, *after;
    struct BloodMount* mount;
    float bone[12], inverse[12], at[12];
    int i;
    if (!g_play_effect || !g_cache_particle ||
        rd_ptr(rd_ptr(manager, 0), 0x10) != (unsigned char*)g_cache_particle) {
        if (config_log() && missed < 5) {
            ++missed;
            game_log("corpse spray unavailable %p play %d cache %d manager %p", actor,
                g_play_effect != NULL, g_cache_particle != NULL, manager);
        }
        return;
    }
    if (part < 0 || part >= RAGDOLL_PARTS)
        part = kTorso;
    strcpy_s(msg.bone, sizeof msg.bone, kBoneName[part]);
    mount = &g_blood_mount[g_next_mount++ % kBloodMounts];
    rooms_identity(mount->offset);
    if (hit && ragdoll_bone(actor, msg.bone, NULL, bone) && rooms_invert(bone, inverse)) {
        // Just outside the skin on the shooter's side, clear of the mesh.
        rooms_identity(at);
        for (i = 0; i < 3; ++i)
            at[9 + i] = hit[i] - 0.035f * dir[i];
        rooms_compose(inverse, at, mount->offset);
    }
    mount->actor = actor;
    mount->key = msg.bone;
    mount->started = GetTickCount();
    before = rd_ptr(receiver, kParticlesHead);
    __try {
        g_cache_particle(manager, NULL, msg.effect);
        g_play_effect(receiver, NULL, &msg);
        after = rd_ptr(receiver, kParticlesHead);
        mount->key = after && after != before ? (const char*)after + kParticleBone : NULL;
        game_log("corpse spray %p %s %s %s", actor, msg.effect, msg.bone, mount->key ? "started" : "skipped");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        mount->key = NULL;
        g_play_effect = NULL;
        game_log("corpse spray failed; it is off");
    }
}

/* The normal impact code at 0x70A068 sends CharacterHit messages with the
   victim as owner. Use only its one-drop blood request, never replay damage
   or arbitrary scripts. As in 0x708340, the projectile manager handles the
   game's effects settings. Supply the actual contact without moving the shot. */
void game_corpse_blood(void* projectile, void* character, int part, const float hit[3], const float dir[3], int decal) {
    static int missed;
    unsigned char* system = rd_ptr(projectile, kShotSystemOff);
    unsigned char* first = rd_ptr(projectile, kCharacterHitBegin);
    unsigned char* last = rd_ptr(projectile, kCharacterHitEnd);
    unsigned char* room = rd_ptr(character, kRoomOff);
    unsigned owner;
    float frame[12], shot[12], world[12], back[12], local[12];
    int i, count;
    blood_spray(character, part, hit, dir);
    if (!decal || !hit || !g_create_projectile)
        return;
    count = (int)(((ULONG_PTR)last - (ULONG_PTR)first) / sizeof(void*));
    if (!first || !last || count < 1 || count > 32 ||
        rd_ptr(rd_ptr(system, 0), 0x2C) != (unsigned char*)g_create_projectile ||
        !rd((unsigned char*)character + kIdOff, &owner, sizeof owner) ||
        !rd((unsigned char*)projectile + kShotAxesOff, shot, sizeof shot) || !matrix_ok(shot) ||
        !room_frame(rd_ptr(projectile, kShotRoomOff), frame))
        goto unavailable;
    rooms_compose(frame, shot, world);
    memcpy(world + 9, hit, 3 * sizeof(float));
    if (!room_frame(room, frame) || !rooms_invert(frame, back))
        goto unavailable;
    rooms_compose(back, world, local);
    if (!matrix_ok(local))
        return;
    for (i = 0; i < count; ++i) {
        unsigned char* message = rd_ptr(first, i * sizeof(void*));
        char name[28];
        int amount;
        if (rd_ptr(message, 0) != g_base + kCreateMessageVtableRva ||
            !rd(message + kCreateCount, &amount, sizeof amount) || amount != 1)
            continue;
        read_text((const char*)message + kCreateName, name, sizeof name);
        if (_stricmp(name, "blood_bullet") && _stricmp(name, "blood_bullet_small") &&
            _stricmp(name, "blood_bullet_large"))
            continue;
        __try {
            g_create_projectile(system, NULL, message, owner, room, local + 9, local + 9, local, NULL);
            game_log("corpse blood %p %s at %.2f %.2f %.2f", character, name, hit[0], hit[1], hit[2]);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_create_projectile = NULL;
            game_log("corpse blood creation failed; it is off");
        }
        return;
    }
unavailable:
    if (config_log() && missed < 5) {
        char kind[80];
        class_name(rd_ptr(first, 0), kind, sizeof kind);
        game_log("corpse blood skipped %p messages %d first %s manager %d", character, count, kind,
            rd_ptr(rd_ptr(system, 0), 0x2C) == (unsigned char*)g_create_projectile);
        ++missed;
    }
}

static int shot_place(const void* projectile, float out[3]) {
    float frame[12];
    int i;
    if (!rd((const unsigned char*)projectile + kShotPosOff, out, 12))
        return 0;
    for (i = 0; i < 3; i++)
        if (!(out[i] > -1.0e5f && out[i] < 1.0e5f))
            return 0;
    if (!room_frame(rd_ptr(projectile, kShotRoomOff), frame))
        return 0;
    rooms_point(frame, out, out);
    return 1;
}

int game_blast_center(const void* source, float at[3]) {
    char kind[80];
    float m[12];
    if (!source || source == g_player)
        return 0;
    class_name(source, kind, sizeof kind);
    game_log("knock object blast source %p %s", source, kind);
    /* A character credited with the explosion is not its origin. */
    if (!kind[0] || strstr(kind, "Character") || skeleton_of(source))
        return 0;
    if (strstr(kind, "Projectile"))
        return shot_place(source, at);
    if (!character_place(source, m))
        return 0;
    memcpy(at, m + 9, 12);
    return 1;
}

/* Every projectile is moved here once a frame: the path it takes is what a
   lying corpse is tested against, so it reacts when the bullet gets there. */
/* The engine flies blood drops, shell casings, clips, debris and dropped guns
   as projectiles too, owned by whoever caused them. Only what the database says
   damages characters is a bullet. */
static int is_bullet(const void* projectile) {
    static const void* seen[40];
    static int count;
    const unsigned char* type = rd_ptr(projectile, kShotTypeOff);
    unsigned char harms = 1;
    int i;
    if (type)
        rd(type + kTypeHarmsOff, &harms, 1);
    for (i = 0; i < count && seen[i] != type; i++) {
    }
    if (i == count && count < (int)(sizeof seen / sizeof seen[0])) {
        seen[count++] = type;
        game_log("projectile type %p damages characters %d", type, harms);
    }
    return harms != 0;
}

/* Which way the projectile is going, a unit vector in the common coordinates. */
static int shot_way(const void* projectile, float out[3]) {
    float frame[12], v[3], length;
    if (!rd((const unsigned char*)projectile + kShotWayOff, v, 12)
        || !room_frame(rd_ptr(projectile, kShotRoomOff), frame))
        return 0;
    length = (float)sqrt((double)(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
    if (!(length > 0.5f && length < 1.0e5f))
        return 0;
    v[0] /= length;
    v[1] /= length;
    v[2] /= length;
    rooms_direction(frame, v, out);
    return 1;
}

#include "weapon_game.inl"
#include "prone_game.inl"

/* Sample the current animation at the controller's floor origin. The
   renderer may not have submitted this actor for several frames. */
static void sample_steps(void* actor, const struct StepTick* steps) {
    unsigned number;
    unsigned char air, *skel, *top, *lower;
    struct Model* model;
    float root[12];
    int clip;
    if (!gun_number(actor, &number) || number != steps->owner || game_is_dead(actor) ||
        !rd((unsigned char*)actor + kActorProperties + kAirborne, &air, 1) || air ||
        !game_door_placement(actor, root) || !wounds_steps_near(actor, number, root + 9) ||
        ragdoll_downed(actor) || ragdoll_riding(actor) || scripted_driver(actor) ||
        (actor == g_player && (dive_active() || g_prone.player == actor)))
        return;
    /* Native lower track, as in prone_tick. Each 70-clip bank has rolls,
       shoot dodges, get-ups, jumps and the fall at indices 18 through 42. */
    lower = rd_ptr(rd_ptr(rd_ptr(actor, kAnimsOff), 0x25), 0);
    if (lower && rd(lower + 0x5a, &clip, 4) && clip >= 0 && clip < 280 &&
        clip % 70 >= 18 && clip % 70 <= 42)
        return;
    if (!(skel = skeleton_of(actor)) || !(top = model_of(skel)) || !(model = model_bones(top, skel)))
        return;
    if (!model->feet_checked) {
        for (int left = 0; left < 2; ++left) {
            model->foot[left] = find_node(model->knee[left], kBoneName[left ? kFootL : kFootR], 1);
            if (model->foot[left])
                model->toe[left] = find_node(model->foot[left], left ? "Toe-L" : "Toe-R", 1);
        }
        model->feet_checked = 1;
    }
    for (int left = 0; left < 2; ++left) {
        float foot[12], toe[12], sole[3], facing[3] = {root[6], 0, root[8]};
        float length, height;
        if (!node_place(model->foot[left], top, root, foot) || !matrix_ok(foot))
            continue;
        /* Estimate the sole from the standing rig (ankle 9.5 cm, toe 4 cm).
           A missing toe still gives us an ankle and the actor's heading. */
        int hasToe = node_place(model->toe[left], top, root, toe) && matrix_ok(toe);
        if (hasToe) {
            float dx = toe[9] - foot[9], dy = toe[10] - foot[10], dz = toe[11] - foot[11];
            float span = dx * dx + dy * dy + dz * dz;
            hasToe = span > .03f*.03f && span < .35f*.35f;
            if (hasToe && dx * dx + dz * dz > .03f*.03f) {
                facing[0] = dx;
                facing[2] = dz;
            }
        }
        length = sqrtf(facing[0]*facing[0] + facing[2]*facing[2]);
        if (!(length > .001f))
            continue;
        facing[0] /= length;
        facing[2] /= length;
        for (int i = 0; i < 3; ++i)
            sole[i] = hasToe ? .5f * (foot[i+9] + toe[i+9]) : foot[i+9] + .07f * facing[i];
        sole[1] -= hasToe ? .0675f : .095f;
        height = sole[1] - root[10];
        int nativeStep = (steps->hints & (1u << left)) && fabsf(height) < .15f;
        wounds_foot_pose(actor, number, top, left, sole, facing, height, nativeStep);
    }
}

/* The projectile's own material cue can be the floor beneath a corpse.
   In the shared sounds database the subway category exposes the three
   character_hit variants as a 3D default, independent of surface type.
   Send only the sound at the contacted bone, no decal or blood projectile. */
static void corpse_swing_sound(void* actor, int part, int kind) {
    static int failed;
    unsigned number, sender[2];
    char text[112];
    const char* cue = "bullethit_character";
    if (failed || !config_wounds(MENU_WOUNDS_MELEE_SOUND) ||
        !rd((unsigned char*)actor + kIdOff, &number, sizeof number) || wound_slot_live(actor, number) != 1)
        return;
    sprintf_s(text, sizeof text, "this->A_Play3DSound( subway, %s, \"%s\" );", cue, kBoneName[part]);
    __try {
        void* message = actor_message(actor, number, text, sender);
        if (!message) {
            game_log("Wounds corpse sound unavailable %p subway/%s", actor, cue);
            return;
        }
        __try {
            g_send_pickup(message, sender, NULL, NULL);
            game_log("Wounds corpse sound %p subway/%s %s %s", actor, cue,
                     kind == WOUNDS_PIPE ? "pipe" : "bat", kBoneName[part]);
        } __finally {
            g_free_pickup(message, NULL);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        failed = 1;
        game_log("Wounds corpse sound dispatch failed subway/%s, disabling it", cue);
    }
}

/* Trust the actual contact projectile, even when Max switched weapons
   or the direct hit already changed its owner to the victim. */
static int wound_melee_type(const void* projectile) {
    char name[32];
    read_text((const char*)rd_ptr(rd_ptr(projectile, kShotTypeOff), kTypeName), name, sizeof name);
    int id = melee_type(name);
    if (id == kPipe && (config_wounds(MENU_WOUNDS_PIPE) || config_wounds(MENU_WOUNDS_MELEE_SOUND))) return WOUNDS_PIPE;
    if (id == kBat && (config_wounds(MENU_WOUNDS_BAT) || config_wounds(MENU_WOUNDS_MELEE_SOUND))) return WOUNDS_BAT;
    return 0;
}

static void wound_swing(void* projectile, void* victim, void* attacker, int dead,
                        float damage, int type, const char* bone) {
    float at[3], way[3];
    int kind = wound_melee_type(projectile);
    if (!kind)
        return;
    const float* point = g_woundMelee ? g_woundCenter : (shot_place(projectile, at) ? at : NULL);
    policy_wound_swing(victim, attacker, dead, damage, type, bone, projectile, kind,
        point, shot_way(projectile, way) ? way : NULL);
}

static int wound_shotgun(int weapon) {
    return weapon == 6 || weapon == 7 || weapon == 11;
}

/* An unseen shooter defaults to Ingram for impulses. Use the projectile's
   own database entry for the artwork, even after a weapon switch. */
static int wound_weapon(int launch) {
    if (!g_woundFlight.type)
        return launch;
    int id = gun_round_weapon(g_woundFlight.type);
    if (id >= 0)
        return id; /* 0 is an unknown bullet, not necessarily an Ingram. */
    /* Only the Ingrams and the shotguns share projectile names. Prefer
       the weapon captured when the engine created this round. */
    const struct GunRound* r = gun_round_slot(g_woundFlight.projectile);
    int tracked = r && r->shot == g_woundFlight.projectile && r->type == g_woundFlight.type ? r->weapon : 0;
    if (id == kIngramRound) {
        if (tracked == 8 || tracked == 9)
            return tracked;
        return launch == 9 ? 9 : 8;
    }
    if (wound_shotgun(tracked))
        return tracked;
    if (wound_shotgun(launch))
        return launch;
    /* The three guns share their central pellet and its wound size. */
    return wound_shotgun(g_woundFlight.shooterWeapon) ? g_woundFlight.shooterWeapon : 7;
}

/* Projectile ownership and weapon selection can change inside the flight
   callback. Classify the projectile itself while its type is still valid. */
static int near_round(void* shot) {
    const char* name = (const char*)rd_ptr(rd_ptr(shot, kShotTypeOff), kTypeName);
    if (!name || gun_explosive(shot) != 0)
        return 0;
    __try {
        return !_strnicmp(name, "bullet_", 7) && _strnicmp(name + 7, "m79", 3) &&
               _stricmp(name + 7, "leadpipe") && _stricmp(name + 7, "baseballbat");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static int __fastcall flight_detour(void* projectile, void* edx, void* time) {
    struct GunOwner* previous = g_swing;
    struct WoundFlight previousWound = g_woundFlight;
    float from[3], to[3], way[3] = { 0, 0, 0 };
    unsigned owner = 0, player = 0;
    int known, by_player, result, aimed, nearShot, hasOwner;
    struct GunRay outer = g_gun_ray;
    stats_enter(STAT_HOOKS);
    if (guns_running() && gun_in_flight(projectile)) {
        stats_leave();
        return 0;
    }
    if (!is_bullet(projectile)) {
        stats_leave();
        return g_flight(projectile, edx, time);
    }
    known = shot_place(projectile, from);
    aimed = shot_way(projectile, way);
    /* Read the shooter first: a bullet that passes through a man takes his
       number so as not to hit him again. */
    hasOwner = known && rd((const unsigned char*)projectile + kShotOwnerOff, &owner, 4);
    by_player = hasOwner && g_player && rd((const unsigned char*)g_player + kIdOff, &player, 4) && owner == player;
    nearShot = hasOwner && aimed && near_misses_active();
    int bulletRound = (nearShot || g_wounds_enabled) && near_round(projectile);
    nearShot = nearShot && bulletRound;
    g_woundFlight.ignore = g_wounds_enabled && !bulletRound;
    g_woundFlight.projectile = projectile;
    g_woundFlight.type = g_wounds_enabled && bulletRound ? rd_ptr(projectile, kShotTypeOff) : NULL;
    g_woundFlight.shooterWeapon = 0;
    g_woundFlight.swing = g_woundFlight.ignore && config_wounds(MENU_WOUNDS_CORPSES) ?
                          wound_melee_type(projectile) : 0;
    g_woundFlight.tip.character = NULL;
    policy_flight_begin(projectile, known ? from : NULL, by_player, by_player ? 0 : shooter_weapon(projectile),
        aimed ? way : NULL);
    g_swing = guns_running() ? melee_source(projectile, 0) : NULL;
    if (g_weapon_enabled) gun_ray_begin(projectile, time, known && aimed && !g_swing, from, way);
    stats_leave();
    result = g_flight(projectile, edx, time);
    g_swing = previous;
    stats_enter(STAT_HOOKS);
    known = known && shot_place(projectile, to);
    if (nearShot && known)
        ragdoll_near_flight(from, to, owner);
    if (g_weapon_enabled) {
        if (known) gun_ray_end(projectile, from, to, by_player);
        g_gun_ray = outer;
    }
    if (known && (from[0] != to[0] || from[1] != to[1] || from[2] != to[2])) {
        /* The first few moves go to the log, to check the shooter is known. */
        static int said;
        if (said < 24) {
            said++;
            game_log("flight %p owner %u player %u weapon %d from %.2f %.2f %.2f to %.2f %.2f %.2f way %.2f %.2f %.2f",
                projectile, owner, player, game_weapon_id(g_player), from[0], from[1], from[2],
                to[0], to[1], to[2], way[0], way[1], way[2]);
        }
    }
    int crossed = policy_flight_end_swing(known ? from : NULL, known ? to : NULL, g_woundFlight.swing);
    if (!crossed && g_woundFlight.swing && current_contact(&g_woundFlight.tip))
        policy_swing_contact(g_woundFlight.tip.character, projectile, g_woundFlight.swing,
                             g_woundFlight.tip.part, g_woundFlight.tip.point, g_woundFlight.tipDir);
    g_woundFlight = previousWound;
    stats_leave();
    return result;
}

/* ---- boot ---------------------------------------------------------------- */


static int wants_knock(void) {
    return config_knockdown() || config_any_blast(0) || config_any_blast(1) || config_enemy_reactions();
}

/* The native Options callbacks run on the game thread while simulation
   is paused. Never reinstall hooks, recreate the world or reset a level. */
static void game_menu_changed(int id) {
    if (id >= MENU_WOUNDS_MASTER && id <= MENU_WOUNDS_MELEE_SOUND) {
        if (id == MENU_WOUNDS_MASTER) {
            apply_wound_master();
            if (g_ready.wounds && !g_wounds_enabled) {
                /* Loading a save also resets shared projectile tracking.
                   Switching off a visual effect must leave it intact. */
                g_woundEnd = 0;
                wounds_clear();
            }
        } else if (g_wounds_enabled && !config_menu_get(id)) {
            if (id == MENU_WOUNDS_PLAYER || id == MENU_WOUNDS_ENEMIES) {
                int player = id == MENU_WOUNDS_PLAYER;
                for (int i = 0; i < g_woundEnd; ++i)
                    if (g_woundOwner[i].actor && g_woundOwner[i].player == player)
                        forget_wounds(&g_woundOwner[i]);
                trim_wound_owners();
            } else if ((id >= MENU_WOUNDS_BULLETS && id <= MENU_WOUNDS_MELEE_BLOOD) ||
                       id == MENU_WOUNDS_HEAD || (id >= MENU_WOUNDS_PIPE && id <= MENU_WOUNDS_CORPSE_FLOW) ||
                       id == MENU_WOUNDS_SOAK)
                wounds_disable(id);
            /* The remaining switches are sampled at impact or draw time. */
        }
        return;
    }
    // Partial forearm hits must not add up across two different disarm rules.
    if (id >= MENU_DISARM_BERETTA && id <= MENU_DISARM_SNIPER && !config_menu_get(id))
        for (int i = 0; i < kMen; ++i)
            gun_reset_grip_damage(&g_gun_owner[i]);
    switch (id) {
    case MENU_LOG:
        stats_reset();
        if (config_log()) {
            log_session();
        } else if (g_log != INVALID_HANDLE_VALUE) {
            crash_close();
            CloseHandle(g_log);
            g_log = INVALID_HANDLE_VALUE;
        }
        break;
    case MENU_WORKERS:
    case MENU_GRAVITY:
        ragdoll_apply_settings();
        break;
    case MENU_FPS:
        g_jump_enabled = g_ready.jump && config_high_fps_fix();
        if (!g_jump_enabled)
            g_vinnie_jump.actor = NULL;
        break;
    case MENU_PRONE:
        g_prone_enabled = g_ready.prone && config_prone_fire();
        if (!g_prone_enabled && g_prone.phase != ProneExit && g_prone.phase != ProneRise)
            prone_reset();
        break;
    case MENU_DODGE:
        g_dive_enabled = g_ready.dive && (config_shoot_dodge() || dive_active());
        break;
    case MENU_ENEMIES:
    case MENU_BOSS_BLAST:
    case MENU_KNOCK_MASTER:
    case MENU_KNOCK:
    case MENU_GRENADE_HIT:
    case MENU_BLAST_ENEMIES:
    case MENU_BLAST_PLAYER:
    case MENU_OBJECT_ENEMIES:
    case MENU_OBJECT_PLAYER: {
        int wanted = g_ready.knock && wants_knock();
        knock_apply_settings();
        g_finishing_knock = g_knock_enabled && !wanted && (g_fall_cam.actor || ragdoll_has_falls());
        g_knock_enabled = wanted || g_finishing_knock;
        if (!g_knock_enabled) knock_reset();
        break;
    }
    }
    if (id == MENU_ENEMIES || id == MENU_NEAR_ID) {
        near_misses_active();
        if (!config_enemy_reactions()) ragdoll_near_reset();
    }
    if (id == MENU_ENEMIES || id == MENU_WEAPONS || id == MENU_HOLD || id == MENU_BOSS_DISARM) {
        int enabled = g_ready.weapons && config_weapon_physics();
        guns_settings_changed(enabled);
        g_weapon_enabled = enabled;
    }
}

#include "load_probe.inl"
#include "menu_game.inl"
#include "menu_values.inl"
#include "character_guard.inl"

static void install_hooks(int pinned) {
    HMODULE e2;
    int die, camera, add, explosion, bullet, flight, bone, view, settled, played;
    int tick = 0;
    if (g_hooks)
        return;
    g_base = (unsigned char*)GetModuleHandleW(NULL);
    e2 = GetModuleHandleA("e2mfc.dll");
    if (!g_base || !e2)
        return;
    g_hooks = 1;
    int menuReady = menu_install();
    game_log("menu: native controls %s", menuReady ? "ready" : "unavailable");
    if (menuReady)
        game_log("menu: slider values %s", menu_values_install(e2) ? "ready" : "unavailable");
    game_log("door geometry capture %s", install_door_capture() ? "ready" : "unavailable");
    game_log("door player activations %s", install_door_commands() ? "ready" : "unavailable");
    game_log("door counter contact %s", install_door_contact() ? "ready" : "unavailable");
    game_log("door blocked step %s", install_door_reject() ? "ready" : "unavailable");
    g_invalidate = (ThisFn)GetProcAddress(e2, "?invalidateMatrices@P_BaseObject@@IAEXXZ");
    g_calc_world = (ThisFn)GetProcAddress(e2, "?calculateObjectToWorldMatrix@P_BaseObject@@IAEXXZ");
    g_mesh_count = (MeshCountFn)GetProcAddress(e2, "?getTriangleMeshCount@P_VirtualObject@@QBEHXZ");
    g_mesh = (MeshFn)GetProcAddress(e2, "?getTriangleMesh@P_VirtualObject@@QBEPAVP_TriangleMesh@@H@Z");
    QueryPerformanceFrequency(&g_qpc_freq);
    if (!g_invalidate || !g_calc_world) {
        game_log("e2mfc exports missing; mod is off");
        return;
    }
    if (pinned && g_qpc_freq.QuadPart)
        load_probe_install(g_menu_read != NULL, g_menu_size != NULL);
    view = install_hook(find_sig(kViewRva, kViewSig, sizeof kViewSig), (void*)view_detour, (void**)&g_view_begin);
    add = install_hook((void*)GetProcAddress(e2, "?addTo@P_BaseObject@@UAEXPAVP_ObjectContainer@@@Z"),
        (void*)add_to_detour, (void**)&g_add_to);
    die = install_hook(find_sig(kDieRva, kDieSig, sizeof kDieSig), (void*)die_detour, (void**)&g_die);
    camera = install_hook(find_sig(kCameraRva, kCameraSig, sizeof kCameraSig), (void*)camera_detour, &g_camera_orig);
    explosion = install_hook(find_sig(kExplosionRva, kExplosionSig, sizeof kExplosionSig),
        (void*)explosion_detour, (void**)&g_explode);
    bullet = install_hook(find_sig(kBulletRva, kBulletSig, sizeof kBulletSig), (void*)bullet_detour, (void**)&g_bullet);
    if (die) {
        g_damage = (DamageFn)find_sig(kDamageRva, kDamageSig, sizeof kDamageSig);
        g_max_health = (MaxHealthFn)find_sig(kMaxHealthRva, kMaxHealthSig, sizeof kMaxHealthSig);
        game_log("knock player fall damage %d", g_damage && g_max_health);
    }
    g_create_projectile = (CreateProjectileFn)find_sig(kCreateProjectileRva, kCreateProjectileSig, sizeof kCreateProjectileSig);
    g_cache_particle = (ParticleFn)find_sig(kParticleCacheRva, kParticleCacheSig, sizeof kParticleCacheSig);
    g_play_effect = (ParticleFn)find_sig(kPlayEffectRva, kPlayEffectSig, sizeof kPlayEffectSig);
    flight = install_hook(find_sig(kFlightRva, kFlightSig, sizeof kFlightSig), (void*)flight_detour, (void**)&g_flight);
    bone = install_hook(find_sig(kBoneRva, kBoneSig, sizeof kBoneSig), (void*)bone_detour, (void**)&g_bone);
    g_set_place = (SetPlaceFn)find_sig(kSetPlaceRva, kSetPlaceSig, sizeof kSetPlaceSig);
    g_refresh = (ThisFn)find_sig(kRefreshRva, kRefreshSig, sizeof kRefreshSig);
    settled = install_hook(find_sig(kSettleRva, kSettleSig, sizeof kSettleSig), (void*)settle_detour, (void**)&g_settle);
    game_log("hooks view %d add %d die %d camera %d explosion %d bullet %d flight %d bone %d place %d", view, add,
        die, camera, explosion, bullet, flight, bone, g_set_place && g_refresh);
    played = install_hook(find_sig(kPlayRva, kPlaySig, sizeof kPlaySig), (void*)play_detour, (void**)&g_play);
    game_log("hooks settle %d play %d", settled, played);
    if (camera && die && view && add) {
        g_ready.shadows = find_sig(kShadowUpdateRva + 0x126, kShadowSettledSig, sizeof kShadowSettledSig) &&
            find_sig(kShadowSettingRva, kShadowSettingSig, sizeof kShadowSettingSig) &&
            install_hook(find_sig(kShadowUpdateRva, kShadowUpdateSig, sizeof kShadowUpdateSig),
                         (void*)shadow_update_detour, (void**)&g_shadow_update);
        game_log("character: corpse shadow guard %d", g_ready.shadows);
    }
    /* Install capabilities once. Saving a setting later only changes the
       admission of new events, never the addresses of active callbacks. */
    if (camera && die)
        tick = install_hook(find_sig(kCharacterTickRva, kCharacterTickSig, sizeof kCharacterTickSig),
            pinned ? (void*)watched_character_tick : (void*)character_tick_detour, (void**)&g_character_tick);
    if (tick)
        game_log("character: animation step guard %d", install_step_guard());
    int jumpCall = camera && die && find_sig(kJumpCallRva, kJumpCallSig, sizeof kJumpCallSig);
    if (!jumpCall || !played ||
        !install_hook(find_sig(kJumpRva, kJumpSig, sizeof kJumpSig), (void*)jump_detour, (void**)&g_jump_start))
        g_jump_start = NULL;
    g_ready.jump = tick && jumpCall && find_sig(kJumpTimerRva, kJumpTimerSig, sizeof kJumpTimerSig) &&
        find_sig(kGravityCallRva, kGravityCallSig, sizeof kGravityCallSig) &&
        install_hook(find_sig(kGravityStepRva, kGravityStepSig, sizeof kGravityStepSig),
                     (void*)gravity_step_detour, (void**)&g_gravity_step);
    g_jump_enabled = g_ready.jump && config_high_fps_fix();
    g_ready.prone = tick && view && prone_install();
    g_prone_enabled = g_ready.prone && config_prone_fire();

    int poolReady = install_pool_clear();
    int removeReady = install_hook((void*)GetProcAddress(e2, "?remove@P_BaseObject@@UAEXXZ"),
        (void*)remove_detour, (void**)&g_remove);
    resolve_game_messages();
    g_ready.wounds = camera && die && view && add && bullet && poolReady;
    g_does_render = (DoesRenderFn)GetProcAddress(e2, "?doesRendering@P_Scene@@QAE_NXZ");
    g_ready.pools = (g_ready.wounds || g_ready.shadows) && g_does_render &&
        install_hook((void*)GetProcAddress(e2, "?render@P_Scene@@QAEXPAVP_Camera@@@Z"),
                     (void*)render_scene_detour, (void**)&g_render_scene);
    apply_wound_master();
    game_log("character: contact shadows %d", g_ready.pools && character_shadows());
    game_log("Wounds hits %d pools %d", g_ready.wounds, g_ready.pools);
    g_ready.weapons = poolReady && tick && bullet && flight && view && add && g_set_place && g_refresh &&
        g_mesh && g_mesh_count && g_create_projectile && guns_install();
    g_weapon_enabled = g_ready.weapons && config_weapon_physics();
    if (tick && bullet && g_create_projectile && !g_gun_init && !g_gun_create)
        guns_install_fire();

    g_accessories_tick = (AccessoriesTickFn)find_sig(kAccessoriesTickRva, kAccessoriesTickSig, sizeof kAccessoriesTickSig);
    g_ready.knock = tick && played && view && add && bone && g_mesh && g_mesh_count &&
        find_sig(kWeaponCheckRva, kWeaponCheckSig, sizeof kWeaponCheckSig);
    g_knock_enabled = g_ready.knock && wants_knock();
    g_near_enabled = g_ready.knock && g_set_place && g_refresh && removeReady && poolReady && flight && bullet;
    g_near_active = g_near_enabled && config_near_miss_reactions();
    g_ready.dive = played && view && camera && add && die && bone && g_set_place && g_refresh && g_mesh &&
        g_mesh_count && removeReady;
    g_dive_enabled = g_ready.dive && config_shoot_dodge();
    game_log("menu: ready jump %d height %d prone %d weapons %d fire %d knock %d near %d dive %d",
        g_ready.jump, !!g_jump_start, g_ready.prone, g_ready.weapons, g_gun_fire_ready, g_ready.knock,
        g_near_enabled, g_ready.dive);
    game_log("menu: active jump %d prone %d weapons %d knock %d reactions %d near %d dive %d",
        g_jump_enabled, g_prone_enabled, g_weapon_enabled, g_knock_enabled, game_reactions_ready(),
        g_near_active, g_dive_enabled);
}

/* When the game starts, rlmfc.dll asks the processor what it can do and keeps
   only the low four bits of the first answer. Current processors answer with a
   multiple of 16, the library takes that for "nothing" and copies memory the
   old way, which spoils JPEG images: levels stop loading with "Failed to decode
   JPG image". The bits are left whole and, as the game has asked already, it is
   made to ask again. In memory only: the file is not touched. */
static void fix_jpeg(void) {
    /* mov eax, [ebp-24h]; and eax, 0Fh; mov [ebp-24h], eax; je */
    static const unsigned char kAsShipped[] = { 0x8B, 0x45, 0xDC, 0x83, 0xE0, 0x0F, 0x89, 0x45, 0xDC, 0x0F, 0x84 };
    static const unsigned char kMended[] = { 0x8B, 0x45, 0xDC, 0x90, 0x90, 0x90, 0x89, 0x45, 0xDC, 0x0F, 0x84 };
    /* push ebp; mov ebp, esp; sub esp, 108h */
    static const unsigned char kCheck[] = { 0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x08, 0x01, 0x00, 0x00 };
    typedef unsigned (__fastcall *CapsFn)(void* system);
    typedef void (__fastcall *CheckFn)(void* system);
    unsigned char* lib = (unsigned char*)GetModuleHandleW(L"rlmfc.dll");
    unsigned char now[sizeof kAsShipped], start[sizeof kCheck];
    unsigned char* mask;
    void* system;
    CapsFn caps;
    DWORD old;
    if (!lib || !rd(lib + kJpegRva - 3, now, sizeof now)) {
        game_log("jpeg: no rlmfc.dll to look at");
        return;
    }
    if (!memcmp(now, kMended, sizeof now)) {
        game_log("jpeg: rlmfc.dll is mended already");
        return;
    }
    mask = lib + kJpegRva;
    if (memcmp(now, kAsShipped, sizeof now) || !VirtualProtect(mask, 3, PAGE_EXECUTE_READWRITE, &old)) {
        game_log("jpeg: rlmfc.dll is left alone");
        return;
    }
    memset(mask, 0x90, 3);
    VirtualProtect(mask, 3, old, &old);
    FlushInstructionCache(GetCurrentProcess(), mask, 3);

    caps = (CapsFn)GetProcAddress((HMODULE)lib, "?getProcessorCaps@R_System@@QAEIXZ");
    system = rd_ptr(GetProcAddress((HMODULE)lib, "?Sys@@3PAVR_System@@A"), 0);
    if (!caps || !system || !rd(lib + kCpuCheckRva, start, sizeof start) || memcmp(start, kCheck, sizeof start)) {
        game_log("jpeg: rlmfc.dll mended, but the processor cannot be asked again");
        return;
    }
    /* Nothing found means the check gave up; otherwise the game already knows. */
    if (!caps(system))
        ((CheckFn)(lib + kCpuCheckRva))(system);
    game_log("jpeg: rlmfc.dll mended in memory, processor %08X", caps(system));
}

/* The loader may change the working directory. Resolve both paths from
   loaded modules and let config_load remember the chosen path for menu edits. */
static int ini_beside(HMODULE module, wchar_t path[MAX_PATH]) {
    static const wchar_t ini[] = L"MaxDynamics.ini";
    DWORD len = GetModuleFileNameW(module, path, MAX_PATH);
    wchar_t* name;
    if (!len || len >= MAX_PATH || !(name = wcsrchr(path, L'\\'))) return 0;
    ++name;
    if (MAX_PATH - (name - path) < _countof(ini)) return 0;
    memcpy(name, ini, sizeof ini);
    return 1;
}

static const char* load_game_ini(void) {
    wchar_t legacy[MAX_PATH], current[MAX_PATH];
    HMODULE self;
    int haveRoot = ini_beside(NULL, legacy);
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)game_boot, &self) || !ini_beside(self, current)) {
        if (haveRoot) config_load(legacy);
        return "plugin path unavailable";
    }
    if (haveRoot && _wcsicmp(legacy, current) &&
        GetFileAttributesW(current) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) {
        DWORD attrs = GetFileAttributesW(legacy);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            /* A same-volume rename preserves all bytes. Never replace an
               existing plugin INI, even if it appeared during startup. */
            if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT) && MoveFileExW(legacy, current, MOVEFILE_WRITE_THROUGH)) {
                config_load(current);
                return "moved MaxDynamics.ini next to MaxDynamics.asi";
            }
            if (GetFileAttributesW(current) == INVALID_FILE_ATTRIBUTES) {
                config_load(legacy);
                return "move deferred, using MaxDynamics.ini in the game folder";
            }
        }
    }
    config_load(current);
    return "MaxDynamics.ini next to MaxDynamics.asi";
}

void game_boot(void) {
    /* InitializeASI checks the executable and pins the module first. */
    const char* settings = load_game_ini();
    g_crash.pinned = TRUE;
    log_session();
    game_log("settings: %s", settings);
    game_log("MaxRagdolls is now MaxDynamics. Only MaxDynamics.ini is used. MaxRagdolls.ini is ignored.");
    fix_jpeg();
    install_hooks(TRUE);
}
