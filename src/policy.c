/* When a corpse appears and what pushes it. All speeds are in m/s. A corpse
   moves only when a bullet reaches it: the game's own report for the living,
   the bullet's real path for the lying. The reference is Max Payne 2: the
   explosion waves follow its database, and a bullet gives a small spot of the
   body what Max Payne 2 would, half of its own damage there in m/s, tilted a
   little upwards. */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <string.h>
#include "bones.h"
#include "wounds.h"
#include "policy.h"
#include "game.h"
#include "knockdown.h"
#include "ragdoll.h"
#include "config.h"

enum {
    kVolleyMs = 150,     /* hits this close to the death throw the body together */
    kHits = 32,
    kDead = 48,
    kFlights = 64,       /* projectiles followed at once */
    kBurning = 16,       /* living characters remembered as on fire */
    kBurnMs = 1500,      /* a death this soon after fire damage is by burning */
    kFireDamage = 2,     /* the game's damage type of flames */
    kBlastDamage = 4,    /* the game's damage type of a pressure wave */
    kPassed = 4          /* characters one bullet can go through */
};

static const float kPushScale = 1.0f;   /* 1 is Max Payne 2 */
/* The fastest a bullet may drive the body as a whole, along the shot. */
static const float kKillLimit = 7.0f;
static const float kCorpseLimit = 4.0f;
/* An automatic weapon holds the body at its limit for as long as it fires. */
static const float kBurstLimit = 2.0f;
static const float kHitRise = 0.4f;     /* Max Payne 2 tilts every hit up */
static const float kMinRise = 0.25f;    /* a shot from above still moves a lying body */
/* The game may stop a bullet at the skin, a little short of the capsules. */
static const float kSkin = 0.04f;
static const float kOvershoot = 0.15f;
/* Speed of bullets fired into corpses by anyone but the player. */
static const int kOthersWeapon = 8;

/* P_PressureWave(full-speed radius, reach, speed there, speed at the edge);
   nothing happens nearer than `from`. Max Payne's grenade reaches further than
   the one of Max Payne 2, so the wave goes on, weaker, as its second blast.
   Max Payne 2 has 9 m/s for a grenade, but mostly upwards; sent sideways that
   carries a man ten metres. So the men it kills fly off to the side, and the
   bodies already lying are tossed up: `lift` is their upward speed per m/s of
   the wave, about 2 m of height next to a grenade. */
struct wave { float from, inner, outer, peak, rim, lift; };
static const struct wave kGrenadeWave = { 0.0f, 2.0f, 5.0f, 7.0f, 3.0f, 0.9f };
static const struct wave kFarWave = { 5.0f, 5.0f, 10.0f, 3.0f, 1.0f, 0.9f };
static const struct wave kMolotovWave = { 0.0f, 1.0f, 1.5f, 2.0f, 1.0f, 0.6f };
static const struct wave kMeleeWave = { 0.0f, 0.5f, 1.0f, 0.5f, 0.49f, 0.0f };

/* Speed one bullet gives the bone it hits, half of Max Payne 2's bullet
   damage, and milliseconds between shots. */
struct weapon { float speed; int interval; };

/* Weapon numbers are the game's WEAPONID_* values. */
static struct weapon weapon_of(int id) {
    static const struct weapon kWeapons[] = {
        { 8.5f, 200 },  /* unknown */
        { 1.8f, 500 },  /* lead pipe */
        { 2.2f, 500 },  /* baseball bat */
        { 8.5f, 200 },  /* Beretta */
        { 8.5f, 110 },  /* two Berettas */
        { 20.5f, 450 }, /* Desert Eagle */
        { 4.5f, 400 },  /* sawed-off, per pellet */
        { 4.5f, 900 },  /* pump shotgun, per pellet */
        { 6.0f, 80 },   /* Ingram */
        { 6.0f, 45 },   /* two Ingrams */
        { 11.5f, 90 },  /* Colt Commando, "mp5" to the game */
        { 4.5f, 250 },  /* Jackhammer, per pellet */
        { 0.0f, 500 },  /* Molotov: thrown, pushes with its wave */
        { 0.0f, 500 },  /* grenade: separate contact and pressure wave */
        { 0.0f, 500 },  /* M79 */
        { 35.0f, 1500 } /* sniper rifle */
    };
    if (id < 0 || id >= (int)(sizeof kWeapons / sizeof kWeapons[0]))
        id = 0;
    return kWeapons[id];
}

/* How many times as hard as usual a weapon throws, as the player has set it:
   its own strength against the weight of bodies. */
static float force(int id) {
    return config_push(id) / config_weight();
}

/* The speed one bullet of a weapon gives. The limits on the body as a whole go
   up and down with the same settings. */
static float push_speed(int id) {
    return weapon_of(id).speed * kPushScale * force(id);
}

static float kill_limit(int id) {
    return kKillLimit * force(id);
}

static float corpse_limit(int id) {
    return (weapon_of(id).interval < 150 ? kBurstLimit : kCorpseLimit) * force(id);
}

static int g_inside;       /* BLAST_* while the game's explosion code runs */
static int g_blast_weapon; /* and the weapon it came from */
/* Damage arrives inside the explosion handler, before health is updated.
   The centre and final health are both available when the handler returns. */
static const void* g_blast_projectile;
static int g_weapon_blast;
static void* g_blast_targets[64];
static int g_blast_count;

/* Bullets into the living, kept in case one of them is the last. */
struct hit {
    void* character;
    DWORD tick;
    int part;      /* -1 when the game named no bone */
    int weapon;
    float dir[3];
};
static struct hit g_hit[kHits];
static int g_next_hit;

static struct dead {
    void* character;
    DWORD tick;
} g_dead[kDead];
static int g_next_dead;

/* One record per projectile in the air, so a bullet pushes a body once. */
static struct flight {
    void* projectile;
    DWORD tick;
    float origin[3];        /* first position in level space, across all rooms */
    float end[3];           /* where it was left; a new shot starts elsewhere */
    int weapon;             /* what fired it, noted when it first moved */
    float way[3];           /* where it is going now, zero when unknown */
    void* done[kPassed];    /* characters this bullet has already dealt with */
    int next_done;
    /* A wound on an unrigged corpse need not consume a physical impact. */
    void* wounded[kPassed];
    int next_wound;
} g_flight[kFlights];
/* The projectile the game is moving right now, and the corpse hit it reports
   while doing so. */
static struct flight* g_moving;
static void* g_reported;
static int g_reported_part;
static float g_reported_dir[3]; /* zero when the shooter's line is unknown */
static float g_reported_damage;
static int g_reported_wound;
static int g_reported_site;
static PolicyWoundFn g_wound;
static PolicySwingSoundFn g_swingSound;

/* Direct contact and the small melee wave share a projectile. They can
   arrive on separate updates and need not have the same shooter ID. */
enum { kSwingMark = 1, kSwingSound = 2 };
static struct {
    const void* projectile;
    void* victim;
    int effects;
} g_swingHits[kHits];
static int g_swingHitsUsed;

void policy_forget_swing(const void* projectile) {
    for (int i = g_swingHitsUsed - 1; i >= 0; --i)
        if (g_swingHits[i].projectile == projectile)
            g_swingHits[i] = g_swingHits[--g_swingHitsUsed];
}

void policy_projectile_init(const void* projectile) {
    if (!projectile)
        return;
    policy_forget_swing(projectile);
    /* A pooled round can start exactly where its predecessor stopped.
       Keep the other rounds' origins and contact lists untouched. */
    for (int i = 0; i < kFlights; ++i) {
        if (g_flight[i].projectile != projectile)
            continue;
        if (g_moving == &g_flight[i]) {
            g_moving = NULL;
            g_reported = NULL;
        }
        memset(&g_flight[i], 0, sizeof g_flight[i]);
        break;
    }
}

void policy_set_wound_handler(PolicyWoundFn callback) {
    g_wound = callback;
}

void policy_set_swing_sound(PolicySwingSoundFn callback) {
    g_swingSound = callback;
}

void policy_clear_flights(void) {
    g_moving = NULL;
    g_reported = NULL;
    g_swingHitsUsed = 0;
    memset(g_flight, 0, sizeof g_flight);
}

static int bullet_wound(int weapon) {
    return g_wound && g_inside == BLAST_NONE &&
           weapon != 1 && weapon != 2 && weapon_of(weapon).speed > 0;
}

static void report_wound(struct flight* f, void* actor, int part, const float point[3],
                         const float dir[3], int weapon, float damage, int dead, void* shooter) {
    float muzzle[3];
    const float* origin = NULL;
    if (f) {
        for (int i = 0; i < kPassed; ++i)
            if (f->wounded[i] == actor)
                return;
        f->wounded[f->next_wound] = actor;
        f->next_wound = (f->next_wound + 1) % kPassed;
        origin = f->origin;
    } else if (shooter && shooter != actor &&
               (game_bone_point(shooter, "Gun", muzzle) ||
                game_bone_point(shooter, "Hand-R", muzzle) ||
                game_bone_point(shooter, "Torso", muzzle))) {
        /* Synchronous hits have no flight. The third-person camera can
           be several metres behind the actual weapon. */
        origin = muzzle;
    }
    g_wound(actor, part < 0 ? kTorso : part, point, dir, weapon, damage, dead, origin);
}

/* The living who have just taken fire damage. */
static struct burning {
    void* character;
    DWORD tick;
} g_burning[kBurning];
static int g_next_burning;

static struct burning* find_burning(const void* character) {
    int i;
    for (i = 0; i < kBurning; i++)
        if (g_burning[i].character == character)
            return &g_burning[i];
    return NULL;
}

static void set_on_fire(void* character, int on_fire) {
    struct burning* b = find_burning(character);
    if (!on_fire) {
        if (b)
            b->character = NULL;
        return;
    }
    if (!b) {
        b = &g_burning[g_next_burning];
        g_next_burning = (g_next_burning + 1) % kBurning;
    }
    b->character = character;
    b->tick = GetTickCount();
}

static int on_fire(const void* character) {
    const struct burning* b = find_burning(character);
    return b && (int)(GetTickCount() - b->tick) <= kBurnMs;
}

static struct dead* find_dead(const void* character) {
    int i;
    for (i = 0; i < kDead; i++)
        if (g_dead[i].character == character)
            return &g_dead[i];
    return NULL;
}

static int passed(const struct flight* f, const void* character) {
    int i;
    for (i = 0; i < kPassed; i++)
        if (f->done[i] == character)
            return 1;
    return 0;
}

static void mark(struct flight* f, void* character) {
    if (!f || passed(f, character))
        return;
    f->done[f->next_done] = character;
    f->next_done = (f->next_done + 1) % kPassed;
}

/* The velocity a hit of `speed` along `dir` gives the struck bone. */
static void push_of(const float dir[3], float speed, float out[3]) {
    float v[3];
    float length;
    v[0] = dir[0];
    v[1] = dir[1] + kHitRise;
    v[2] = dir[2];
    if (v[1] < kMinRise)
        v[1] = kMinRise;
    length = (float)sqrt((double)(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
    out[0] = v[0] * speed / length;
    out[1] = v[1] * speed / length;
    out[2] = v[2] * speed / length;
}

/* The bone closest to the aim line, for when the game names none. */
static int struck_part(void* character, const float eye[3], const float dir[3]) {
    static const struct { const char* bone; int part; } kAim[] = {
        { "Head", 2 }, { "Torso", 1 }, { "Pelvis", 0 },
        { "LoArm-R", 4 }, { "LoArm-L", 7 }, { "LoLeg-R", 10 }, { "LoLeg-L", 13 }
    };
    float best = 0.8f * 0.8f;
    int i, part = 1;
    for (i = 0; i < (int)(sizeof kAim / sizeof kAim[0]); i++) {
        float p[3], v[3], t, d;
        if (!game_bone_point(character, kAim[i].bone, p))
            continue;
        v[0] = p[0] - eye[0];
        v[1] = p[1] - eye[1];
        v[2] = p[2] - eye[2];
        t = v[0] * dir[0] + v[1] * dir[1] + v[2] * dir[2];
        if (t < 0.0f)
            continue;
        v[0] -= dir[0] * t;
        v[1] -= dir[1] * t;
        v[2] -= dir[2] * t;
        d = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (d < best) {
            best = d;
            part = kAim[i].part;
        }
    }
    return part;
}

/* The part a bone of the game belongs to. Bones we do not simulate (a coat,
   a belt) go to the nearest part; -1 when the game names none. */
static int part_of(void* character, const char* bone) {
    float at[3], p[3], best = 1.0e9f;
    int i, part = -1;
    if (!bone[0])
        return -1;
    for (i = 0; i < RAGDOLL_PARTS; i++)
        if (!_stricmp(bone, kBoneName[i]))
            return i;
    if (!_stricmp(bone, "Neck"))
        return 2;
    if (!_stricmp(bone, "Toe-R"))
        return 11;
    if (!_stricmp(bone, "Toe-L"))
        return 14;
    if (!game_bone_point(character, bone, at))
        return -1;
    for (i = 0; i < RAGDOLL_PARTS; i++) {
        float d;
        if (!game_bone_point(character, kBoneName[i], p))
            continue;
        d = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]) + (p[2] - at[2]) * (p[2] - at[2]);
        if (d < best) {
            best = d;
            part = i;
        }
    }
    return part;
}

/* The camera leaves the aim to follow a sniper bullet. Prefer the actual
   projectile, including the start of its current flight segment. The line
   between two characters only gives a direction, not a wound position. */
enum { kNoDirection, kDirectionOnly, kShotRay };
static int hit_ray(void* victim, void* shooter, float eye[3], float dir[3]) {
    float from[3], to[3];
    if (g_moving && (g_moving->way[0] != 0.0f || g_moving->way[1] != 0.0f || g_moving->way[2] != 0.0f)) {
        memcpy(eye, g_moving->end, sizeof g_moving->end);
        memcpy(dir, g_moving->way, sizeof g_moving->way);
        return kShotRay;
    }
    if (shooter && shooter == game_player() && game_aim_ray(eye, dir))
        return kShotRay;
    if (shooter && shooter != victim && game_bone_point(shooter, "Pelvis", from)
        && game_bone_point(victim, "Pelvis", to)) {
        float length;
        dir[0] = to[0] - from[0];
        dir[1] = to[1] - from[1];
        dir[2] = to[2] - from[2];
        length = (float)sqrt((double)(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]));
        if (length > 0.1f) {
            dir[0] /= length;
            dir[1] /= length;
            dir[2] /= length;
            return kDirectionOnly;
        }
    }
    return kNoDirection;
}

static int hit_direction(void* victim, void* shooter, float dir[3]) {
    float eye[3];
    return hit_ray(victim, shooter, eye, dir) != kNoDirection;
}

/* The origin of the upper jacket is by the collar, often closer to
   Head than Torso. Map the stock clothing panels to the part underneath
   before estimating the actual point of entry from the projectile. */
static int garment_part(const char* bone) {
    if (!_stricmp(bone, "JBack") || !_stricmp(bone, "JfUL") || !_stricmp(bone, "JfUR"))
        return kTorso;
    if (!_stricmp(bone, "Belt") || !_stricmp(bone, "JFLR") || !_stricmp(bone, "JFLL") ||
        !_stricmp(bone, "JBLL") || !_stricmp(bone, "JBRL"))
        return kPelvis;
    return -1;
}

static int reaction_part(const char* bone, int part) {
    int garment = garment_part(bone);
    if (garment >= 0)
        return garment;
    return !_stricmp(bone, "shoulders") ? kTorso : part;
}

static const int kWoundNext[RAGDOLL_PARTS] = {
    kTorso, kHead, -1, kLoArmR, kHandR, -1, kLoArmL, kHandL, -1,
    kLoLegR, kFootR, -1, kLoLegL, kFootL, -1
};
static const float kWoundRadius[RAGDOLL_PARTS] = {
    .13f, .16f, .10f, .06f, .05f, .04f, .06f, .05f, .04f,
    .08f, .06f, .05f, .08f, .06f, .05f
};

/* CharacterHit names the bone but not the point on its skin. Project the
   reported segment onto the plane normal to the shot and find the nearest
   point there. A small sphere at that point estimates the entry side. A
   mismatched aim ray (e.g. another target) must not pull the hand away. */
static int wound_point(void* character, int part, const float eye[3], const float dir[3], float point[3]) {
    float a[3], b[3], lateral[3], axis[3];
    float t = 0, slope = 0, span = 0, offset = 0, gap = 0, u, r, depth;
    int i;
    if (!game_bone_point(character, kBoneName[part], a))
        return 0;
    if (kWoundNext[part] < 0 || !game_bone_point(character, kBoneName[kWoundNext[part]], b))
        memcpy(b, a, sizeof a);
    for (i = 0; i < 3; ++i) {
        t += (a[i] - eye[i]) * dir[i];
        slope += (b[i] - a[i]) * dir[i];
    }
    for (i = 0; i < 3; ++i) {
        lateral[i] = eye[i] + t * dir[i] - a[i];
        axis[i] = b[i] - a[i] - slope * dir[i];
        span += axis[i] * axis[i];
        offset += lateral[i] * axis[i];
    }
    u = span > 1.0e-6f ? fminf(1, fmaxf(0, offset / span)) : (slope < 0 ? 1.f : 0.f);
    for (i = 0; i < 3; ++i) {
        lateral[i] -= axis[i] * u;
        gap += lateral[i] * lateral[i];
    }
    r = kWoundRadius[part];
    if (!(t + u * slope >= -r && gap <= (r + kSkin) * (r + kSkin)))
        return 0;
    /* A coat can extend a little beyond this estimate. Keep the point on
       the body when the ray grazes clothing. */
    depth = sqrtf(fmaxf(0, r * r - gap));
    if (gap > r * r) {
        float scale = r / sqrtf(gap);
        for (i = 0; i < 3; ++i)
            lateral[i] *= scale;
    }
    for (i = 0; i < 3; ++i)
        point[i] = a[i] + u * (b[i] - a[i]) + lateral[i] - depth * dir[i];
    return 1;
}

/* A melee wave often supplies only its centre. Find the closest body
   segment, including covered ones, before looking at surface materials. */
static int swing_site(void* victim, const float at[3], float joint[3]) {
    float p[RAGDOLL_PARTS][3], best = 0;
    int ok[RAGDOLL_PARTS], site = -1;
    for (int i = 0; i < RAGDOLL_PARTS; ++i)
        ok[i] = game_bone_point(victim, kBoneName[i], p[i]);
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        if (!ok[i])
            continue;
        int next = kWoundNext[i];
        const float *a = p[i], *b = next >= 0 && ok[next] ? p[next] : a;
        float length = 0, along = 0, d2 = 0, closest[3];
        for (int j = 0; j < 3; ++j) {
            float axis = b[j] - a[j];
            length += axis * axis;
            along += (at[j] - a[j]) * axis;
        }
        float t = length > 1.e-6f ? fminf(1, fmaxf(0, along / length)) : 0;
        /* Past the joint the child owns the contact, e.g. a head
           above the collar or a hand beyond the end of a sleeve. */
        if (t >= 1)
            continue;
        for (int j = 0; j < 3; ++j) {
            closest[j] = a[j] + t * (b[j] - a[j]);
            d2 += (at[j] - closest[j]) * (at[j] - closest[j]);
        }
        float gap = sqrtf(d2) - kWoundRadius[i];
        if (isfinite(gap) && (site < 0 || gap < best)) {
            best = gap;
            site = i;
            memcpy(joint, closest, sizeof closest);
        }
    }
    return site;
}

static int first_swing_contact(void* victim, const void* projectile, int effects) {
    for (int i = 0; i < g_swingHitsUsed; ++i)
        if (g_swingHits[i].projectile == projectile && g_swingHits[i].victim == victim) {
            int fresh = effects & ~g_swingHits[i].effects;
            g_swingHits[i].effects |= effects;
            return fresh;
        }
    if (g_swingHitsUsed == kHits) {
        memmove(g_swingHits, g_swingHits + 1, (kHits - 1) * sizeof g_swingHits[0]);
        --g_swingHitsUsed;
    }
    g_swingHits[g_swingHitsUsed].projectile = projectile;
    g_swingHits[g_swingHitsUsed].victim = victim;
    g_swingHits[g_swingHitsUsed++].effects = effects;
    return effects;
}

void policy_swing_contact(void* victim, const void* projectile, int kind, int part,
                          const float point[3], const float way[3]) {
    if ((!g_wound && !g_swingSound) || !victim || !projectile || !point || !way ||
        part < 0 || part >= RAGDOLL_PARTS || (kind != WOUNDS_PIPE && kind != WOUNDS_BAT) || !game_is_dead(victim))
        return;
    int fresh = first_swing_contact(victim, projectile, kSwingMark | kSwingSound);
    if ((fresh & kSwingSound) && g_swingSound)
        g_swingSound(victim, part, kind);
    /* A direct pipe/bat hit has visual strength 1. No gameplay damage,
       knockback, extra blood or flinch is generated here. */
    if ((fresh & kSwingMark) && g_wound)
        g_wound(victim, part, point, way, kind, 1.f, 1, NULL);
}

void policy_wound_swing(void* victim, void* attacker, int dead, float damage, int type,
    const char* bone, const void* projectile, int kind, const float at[3], const float way[3]) {
    if ((!g_wound && !g_swingSound) || !victim || !projectile || !(damage >= 0) || !isfinite(damage) ||
        (kind != WOUNDS_PIPE && kind != WOUNDS_BAT) || (g_inside != BLAST_NONE && g_inside != BLAST_MELEE) ||
        (type != 0 && type != 1 && !(g_inside == BLAST_MELEE && type == kBlastDamage)))
        return;
    /* A direct CharacterHit and a swept tip can both describe the same
       strike. Claim the flesh sound even for a living victim so a fatal
       blow won't sound a second time after death. A pressure wave alone
       can also reach bystanders and does not qualify as contact. */
    int effects = g_inside == BLAST_NONE ? kSwingSound : 0;
    if (g_wound && damage > 0 && (bone[0] || at))
        effects |= kSwingMark;
    int fresh = effects ? first_swing_contact(victim, projectile, effects) : 0;
    if (!fresh || !_stricmp(bone, "Gun"))
        return;

    /* Clothing still sounds at the part underneath. Never move a bruise
       to nearby exposed skin or replay the gameplay hit. */
    float joint[3], point[3], dir[3], hand[3], eye[3];
    int covered = garment_part(bone), part = covered;
    if (!bone[0])
        part = at ? swing_site(victim, at, joint) : -1;
    else if (covered < 0)
        part = reaction_part(bone, part_of(victim, bone));
    if ((fresh & kSwingSound) && dead && g_swingSound && game_is_dead(victim))
        g_swingSound(victim, part < 0 ? kTorso : part, kind);
    if (!(fresh & kSwingMark) || covered >= 0 || part < 0 ||
        (bone[0] && !game_bone_point(victim, kBoneName[part], joint)))
        return;
    /* The camera can be far from the swing. Prefer the moving tip,
       then the attacker's actual hand and finally a placed wave. */
    if (!way && g_moving && g_moving->projectile == projectile &&
        (g_moving->way[0] || g_moving->way[1] || g_moving->way[2]))
        way = g_moving->way;
    const float* source = at;
    if (!way && attacker && attacker != victim &&
        (game_bone_point(attacker, "Hand-R", hand) || game_bone_point(attacker, "Torso", hand)))
        source = hand;
    if (!way && !source)
        return;
    float d2 = 0;
    for (int i = 0; i < 3; ++i) {
        dir[i] = way ? way[i] : joint[i] - source[i];
        d2 += dir[i] * dir[i];
    }
    if (!(d2 > 1.e-6f) || !isfinite(d2))
        return;
    float inv = 1.f / sqrtf(d2);
    for (int i = 0; i < 3; ++i) {
        dir[i] *= inv;
        eye[i] = (at ? at[i] : joint[i]) - .3f * dir[i];
    }
    if (!wound_point(victim, part, eye, dir, point))
        for (int i = 0; i < 3; ++i)
            point[i] = joint[i] - kWoundRadius[part] * dir[i];
    g_wound(victim, part, point, dir, kind, damage, dead, source);
}

/* One bullet into a corpse. */
static void hit_corpse(void* character, int part, int weapon, const float dir[3]) {
    struct dead* dead = find_dead(character);
    int volley = dead && (int)(GetTickCount() - dead->tick) <= kVolleyMs;
    float push[3];
    float speed = push_speed(weapon);
    if (speed <= 0.0f)
        return;
    push_of(dir, speed, push);
    if (volley)
        ragdoll_hit(character, part < 0 ? kTorso : part, push, kill_limit(weapon));
    else
        ragdoll_corpse_hit(character, part < 0 ? kTorso : part, push, corpse_limit(weapon));
    game_log("corpse hit %p weapon %d part %d way %.2f %.2f %.2f", character, weapon, part, dir[0], dir[1], dir[2]);
}

void policy_flight_begin(void* projectile, const float from[3], int by_player, int other, const float way[3]) {
    struct flight* f = NULL;
    struct flight* oldest = &g_flight[0];
    int i;
    g_moving = NULL;
    g_reported = NULL;
    if (!from)
        return;
    for (i = 0; i < kFlights; i++) {
        if (g_flight[i].projectile == projectile) {
            f = &g_flight[i];
            break;
        }
        if (!g_flight[i].projectile || (oldest->projectile && (int)(g_flight[i].tick - oldest->tick) < 0))
            oldest = &g_flight[i];
    }
    if (!f || fabs(f->end[0] - from[0]) + fabs(f->end[1] - from[1]) + fabs(f->end[2] - from[2]) > 0.01) {
        /* A new shot, possibly in a projectile the game reuses. */
        if (!f)
            f = oldest;
        memset(f, 0, sizeof *f);
        f->projectile = projectile;
        memcpy(f->origin, from, sizeof f->origin);
        /* Later the player may hold something else, and a bullet that passes
           through a body is no longer his in the game's eyes. */
        f->weapon = by_player ? game_weapon_id(game_player()) : other ? other : kOthersWeapon;
    }
    f->tick = GetTickCount();
    memcpy(f->end, from, sizeof f->end);
    if (way)
        memcpy(f->way, way, sizeof f->way);
    else
        memset(f->way, 0, sizeof f->way);
    g_moving = f;
}

/* The corpse the path reaches first. Gives the part and the direction. */
static void* first_on_path(const struct flight* f, const float from[3], const float to[3],
    int* part, float dir[3], float hit[3]) {
    void* character = NULL;
    float way[3], end[3], length, best = 2.0f;
    int i;

    for (i = 0; i < 3; i++)
        way[i] = to[i] - from[i];
    length = (float)sqrt((double)(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]));
    /* Standing still, or moved by a level load. */
    if (!(length > 0.001f && length < 100.0f))
        return NULL;
    for (i = 0; i < 3; i++) {
        dir[i] = way[i] / length;
        end[i] = to[i] + dir[i] * kOvershoot;
    }
    for (i = 0; i < kDead; i++) {
        void* dead = g_dead[i].character;
        float along;
        int p;
        if (!dead || passed(f, dead))
            continue;
        /* A restored save can reuse a corpse's address for a live rig. */
        if (ragdoll_segment(dead, from, end, kSkin, &p, &along) && along < best && ragdoll_has(dead)) {
            best = along;
            *part = p;
            character = dead;
        }
    }
    if (character)
        for (i = 0; i < 3; i++)
            hit[i] = from[i] + (end[i] - from[i]) * best;
    return character;
}

int policy_flight_end_swing(const float from[3], const float to[3], int kind) {
    struct flight* f = g_moving;
    void* reported = g_reported;
    void* character = NULL;
    float dir[3] = { 0, 0, 0 }, hit[3];
    const float* contact = NULL;
    int part = -1;

    g_moving = NULL;
    g_reported = NULL;
    if (!f)
        return 0;
    if (from && to) {
        memcpy(f->end, to, sizeof f->end);
        character = first_on_path(f, from, to, &part, dir, hit);
    }
    if (character)
        contact = hit;
    else {
        /* The game says it hit a corpse the path missed: a coat, a skirt, or a
           bullet it did not move in the frame it struck. */
        if (!reported || passed(f, reported))
            return 0;
        character = reported;
        part = g_reported_part;
        memcpy(dir, g_reported_dir, sizeof dir);
    }
    /* A native report and a capsule crossing can describe the same wound.
       Keep one entry, using the physical contact when available. */
    if (kind && contact)
        policy_swing_contact(character, f->projectile, kind, part, contact, dir);
    else if (!kind && bullet_wound(f->weapon) && (character != reported || g_reported_wound)) {
        /* The torso capsule can overlap the jaw. Keep Max's native head
           report for the visual layer without changing the physical hit. */
        int head = character == reported && g_reported_site == kHead && character == game_player();
        int site = contact && !head ? part : g_reported_site;
        report_wound(f, character, site, head && part != kHead ? NULL : contact, dir, f->weapon,
                     character == reported ? g_reported_damage : 0, 1, NULL);
    }
    if (!contact && dir[0] == 0.0f && dir[1] == 0.0f && dir[2] == 0.0f)
        return 0;
    mark(f, character);
    /* Native CharacterHit already leaves a decal, but does not spray.
       Visuals are independent of the configured impulse strength. */
    if (weapon_of(f->weapon).speed > 0.0f)
        game_corpse_blood(f->projectile, character, part, contact, dir, character != reported);
    hit_corpse(character, part, f->weapon, dir);
    return contact != NULL;
}

void policy_flight_end(const float from[3], const float to[3]) {
    policy_flight_end_swing(from, to, 0);
}

int policy_on_bullet(void* character, void* shooter, int dead, float health, float damage, int type,
    const char* bone) {
    float eye[3], dir[3];
    int weapon, part, shot, react, ray;

    if (!character)
        return 0;
    weapon = game_weapon_id(shooter);
    part = part_of(character, bone);
    game_log("hit %p by %p%s weapon %d damage %.0f type %d bone '%s' health %.0f flight %d launch %d", character,
        shooter, shooter == game_player() ? " (player)" : "", weapon, damage, type, bone, health,
        g_moving != NULL, g_moving ? g_moving->weapon : 0);

    /* A pressure wave alone leaves no mark. Scripted props can supply
       the same source position for a visual mark and a physical fall. */
    int area = g_wound && (type == kFireDamage || type == kBlastDamage) && g_inside != BLAST_MELEE &&
               damage > 0 && isfinite(damage);
    int scripted = !dead && g_inside == BLAST_NONE && type == kBlastDamage;
    int push = scripted && damage > 0 && config_object_blast(character == game_player());
    float at[3];
    int placed = (area || push) && g_inside == BLAST_NONE && shooter && shooter != character &&
                 game_blast_center(shooter, at);
    if (area) {
        int fire = type == kFireDamage, site = reaction_part(bone, part);
        const float fallback[3] = {0, .6f, -.8f};
        if (site < 0)
            site = fire ? kPelvis : kTorso;
        // Preserve the actual named contact on living actors. A wave
        // without a site still uses the closest part in the current pose.
        float contact[3];
        int named = fire && !dead && bone[0] && part >= 0 &&
                    game_bone_point(character, kBoneName[site], contact);
        g_wound(character, site, named ? contact : NULL, fallback, fire ? WOUNDS_FIRE : WOUNDS_BLAST,
                damage, dead, placed ? at : NULL);
    }

    if (!dead)
        set_on_fire(character, type == kFireDamage);
    /* Flames push nothing, whatever the one who lit them holds by now. */
    if (type == kFireDamage)
        return 0;

    if (!dead && g_inside == BLAST_EXPLOSION && type == kBlastDamage) {
        int player = character == game_player();
        int enabled = g_weapon_blast ? config_grenade_blast(player) : config_object_blast(player);
        if (damage > 0 && enabled &&
            g_blast_count < (int)(sizeof g_blast_targets / sizeof g_blast_targets[0]))
            g_blast_targets[g_blast_count++] = character;
        return 0;
    }

    /* Level scripts can apply explosion damage without a projectile
       pass. Do not treat the gun that ignited a barrel as the blast. */
    if (scripted) {
        float victim[3], radius;
        int known;
        if (!push)
            return 0;
        known = placed && game_knock_target(character, victim, &radius);
        if (known) {
            float x = at[0] - victim[0], y = at[1] - victim[1], z = at[2] - victim[2];
            known = x*x + y*y + z*z < 10.8f * 10.8f;
        }
        game_log("knock object blast %p damage %.1f origin %s", character, damage, known ? "placed" : "unknown");
        knock_blast(character, known ? at : NULL,
            force(0) * (known ? 1.0f : 0.4f + 0.6f * fminf(1.0f, damage / 45.0f)), NULL, 0);
        return 0;
    }

    /* A hand grenade reports a direct hit as type 0 and its two pressure
       waves as type 4. Use the weapon at launch even after a switch.
       Keep the direct hit out of the bullet volley on a subsequent kill. */
    if (!dead && g_moving && g_moving->weapon == 13 && type == 0 && g_inside == BLAST_NONE) {
        if (!passed(g_moving, character)) {
            mark(g_moving, character);
            if (config_grenade_impact() && shooter && shooter == game_player() &&
                hit_direction(character, shooter, dir))
                knock_grenade(character, part, dir, force(13));
        }
        return 0;
    }

    shot = g_moving ? g_moving->weapon : weapon;
    int repeated = g_moving && passed(g_moving, character);
    int report = !repeated && (type == 0 || type == 1) && bullet_wound(shot) &&
                 _stricmp(bone, "Gun");
    if (dead) {
        int physical = ragdoll_has(character);
        if (physical && g_moving) {
            /* Where the bullet flies decides, once it has moved. */
            g_reported = character;
            g_reported_part = part;
            g_reported_site = reaction_part(bone, part);
            g_reported_damage = damage;
            g_reported_wound = report;
            if (!hit_direction(character, shooter, g_reported_dir))
                memset(g_reported_dir, 0, sizeof g_reported_dir);
        } else if (physical || report) {
            /* Synchronous shot, or a body no longer occupying a Jolt slot. */
            ray = hit_ray(character, shooter, eye, dir);
            if (report) {
                int struck = reaction_part(bone, part);
                float point[3];
                if (struck < 0)
                    struck = ray == kShotRay ? struck_part(character, eye, dir) : kTorso;
                int known = ray == kShotRay && wound_point(character, struck, eye, dir, point);
                if (ray == kNoDirection)
                    memset(dir, 0, sizeof dir);
                report_wound(g_moving, character, struck, known ? point : NULL, dir, shot, damage, 1, shooter);
            }
            if (physical && ray != kNoDirection)
                hit_corpse(character, part, weapon, dir);
        }
        return 0;
    }
    /* A projectile can outlive a weapon switch. Only actual bullets should
       start a reaction, not an explosion, melee hit or fire damage. */
    react = config_enemy_reactions() && character != game_player() && g_inside == BLAST_NONE &&
        health > 0 && damage > 0 && (type == 0 || type == 1) &&
        shot != 1 && shot != 2 && weapon_of(shot).speed > 0;
    if (react && repeated)
        return 0;
    /* This bullet has had its say: it must not push the corpse it makes. */
    mark(g_moving, character);
    ray = hit_ray(character, shooter, eye, dir);
    report = report && health > 0 && damage > 0;
    if ((react && ray != kNoDirection) || report) {
        float point[3];
        int struck = reaction_part(bone, part);
        if (struck < 0)
            struck = ray == kShotRay ? struck_part(character, eye, dir) : kTorso;
        int known = ray == kShotRay && wound_point(character, struck, eye, dir, point);
        if (report) {
            if (ray == kNoDirection)
                memset(dir, 0, sizeof dir);
            report_wound(g_moving, character, struck, known ? point : NULL, dir, shot, damage, 0, shooter);
        }
        /* The live rig carries its own momentum into death, including a
           fatal hit delivered here just before the engine takes health. */
        if (react && ray != kNoDirection) {
            if (ragdoll_react(character, struck, known ? point : NULL, dir, push_speed(shot), damage, shot))
                return 1;
            part = struck;
        }
    }
    if (ray == kNoDirection)
        return react;
    {
        struct hit* h = &g_hit[g_next_hit];
        g_next_hit = (g_next_hit + 1) % kHits;
        h->character = character;
        h->tick = GetTickCount();
        h->part = part;
        /* A shot during recovery can still kill after a weapon switch. */
        h->weapon = react ? shot : weapon;
        memcpy(h->dir, dir, sizeof h->dir);
    }
    return react;
}

/* Throws a new corpse with the bullets that have just hit it. Returns how many
   there were. */
static int push_hits(void* character, int unnamed_part) {
    DWORD now = GetTickCount();
    int count = 0, i;

    for (i = 0; i < kHits; i++) {
        /* Oldest first: the next free slot holds the oldest hit. */
        struct hit* h = &g_hit[(g_next_hit + i) % kHits];
        float speed, push[3];
        if (h->character != character)
            continue;
        h->character = NULL;
        if ((int)(now - h->tick) > kVolleyMs)
            continue;
        speed = push_speed(h->weapon);
        count++;
        if (speed <= 0.0f)
            continue;
        push_of(h->dir, speed, push);
        ragdoll_hit(character, h->part < 0 ? unnamed_part : h->part, push, kill_limit(h->weapon));
        game_log("death hit %p weapon %d part %d way %.2f %.2f %.2f", character, h->weapon,
            h->part < 0 ? unnamed_part : h->part, h->dir[0], h->dir[1], h->dir[2]);
    }
    return count;
}

/* How fast the player goes: he may die in the middle of a dive. */
static struct { float at[3], velocity[3], time; int known; } g_run;

static void watch_run(const float pelvis[3], float dt) {
    float way = 0.0f;
    int i;
    g_run.time += dt;
    if (g_run.known && g_run.time < 0.04f)
        return;
    for (i = 0; i < 3; i++) {
        g_run.velocity[i] = g_run.known ? (pelvis[i] - g_run.at[i]) / g_run.time : 0.0f;
        way += g_run.velocity[i] * g_run.velocity[i];
        g_run.at[i] = pelvis[i];
    }
    /* Nobody is that fast: he was moved. */
    if (way > 15.0f * 15.0f)
        memset(g_run.velocity, 0, sizeof g_run.velocity);
    g_run.time = 0.0f;
    g_run.known = 1;
}

void policy_on_death(void* character) {
    float eye[3] = { 0, 0, 0 };
    float dir[3] = { 0, 0, 0 };
    float pelvis[3] = { 0, 0, 0 };
    struct dead* dead;
    int weapon, part = 1, known, count, burning, i, was_down;
    int player = character == game_player();

    if (!character)
        return;

    weapon = game_weapon_id(game_player());
    known = game_bone_point(character, "Pelvis", pelvis);
    if (!player && game_aim_ray(eye, dir) && known)
        part = struck_part(character, eye, dir);
    game_log("kill %p%s weapon %d blast %d part %d pelvis %d %.2f %.2f %.2f",
        character, player ? " (player)" : "", weapon, g_inside, part, known, pelvis[0], pelvis[1], pelvis[2]);

    /* Killed by the flames or while in them: he burns before he drops. */
    burning = g_inside == BLAST_FIRE || (g_inside == BLAST_NONE && on_fire(character));
    set_on_fire(character, 0);
    // Match the native fire death decision even if the last tick hit a
    // limb, is on cooldown, or there is no free physics slot for the body.
    if (burning && g_wound)
        g_wound(character, kHead, NULL, NULL, WOUNDS_FATAL_FIRE, 0.f, 1, NULL);
    was_down = player && ragdoll_downed(character);
    if (!ragdoll_spawn(character, g_inside == BLAST_EXPLOSION ? config_blast_time()
                                  : burning ? config_burn_time() : 0.0f))
        return;
    if (burning)
        ragdoll_burning(character);
    if (player && g_run.known && !was_down)
        ragdoll_moving(character, g_run.velocity);
    dead = find_dead(character);
    if (!dead) {
        dead = &g_dead[g_next_dead];
        g_next_dead = (g_next_dead + 1) % kDead;
    }
    dead->character = character;
    dead->tick = GetTickCount();
    /* The game's blown-away animation is part of the explosion's push. */
    if (g_inside == BLAST_EXPLOSION)
        ragdoll_carry(character, force(g_blast_weapon) < 1.0f ? force(g_blast_weapon) : 1.0f);

    /* An explosion throws with its wave, which follows; fire only burns. */
    if (g_inside == BLAST_EXPLOSION || burning) {
        for (i = 0; i < kHits; i++)
            if (g_hit[i].character == character)
                g_hit[i].character = NULL;
        return;
    }
    count = push_hits(character, part);
    if (count)
        game_log("kill %p thrown by %d bullets", character, count);
}

/* The weapon behind an explosion, going by what fired the projectile. */
static int blast_weapon(int kind, const void* projectile) {
    int weapon = 0, i;
    for (i = 0; i < kFlights; i++)
        if (projectile && g_flight[i].projectile == projectile)
            weapon = g_flight[i].weapon;
    /* A level blast need not have an associated weapon or even a flight. */
    g_blast_projectile = kind == BLAST_EXPLOSION ? projectile : NULL;
    g_weapon_blast = g_blast_projectile && (weapon == 13 || weapon == 14);
    if (kind == BLAST_FIRE)
        return 12;                          /* Molotov */
    if (kind == BLAST_MELEE) {
        /* A swing may have no projectile of its own: the weapon in the player's hands. */
        if (!weapon)
            weapon = game_weapon_id(game_player());
        return weapon == 1 || weapon == 2 ? weapon : 0;
    }
    return weapon == 14 ? 14 : 13;          /* M79, otherwise a grenade */
}

int policy_before_explosion(int kind, const void* projectile) {
    g_blast_count = 0;
    g_inside = kind;
    g_blast_weapon = blast_weapon(kind, projectile);
    return g_blast_weapon;
}

void policy_after_explosion(int kind, int weapon, const float center[3], float outer) {
    const struct wave* w = NULL;
    float times = force(weapon);
    int i;
    g_inside = BLAST_NONE;
    /* A grenade goes off twice, at 5 m and then at 10 m; a Molotov burns in
       many small steps after its first 5 m burst and gets one wave. */
    if (kind == BLAST_EXPLOSION)
        w = outer <= 5.5f ? &kGrenadeWave : &kFarWave;
    else if (kind == BLAST_FIRE && outer >= 4.5f)
        w = &kMolotovWave;
    else if (kind == BLAST_MELEE)
        w = &kMeleeWave;
    if (w && times > 0.0f) {
        ragdoll_wave(center, w->from, w->inner, w->outer, w->peak * times, w->rim * times, w->lift,
            kind == BLAST_EXPLOSION);
    }
    if (kind == BLAST_EXPLOSION) {
        /* Exploding props can also send the paired 5 m and 10 m waves.
           A smaller single pressure burst needs no wait for a second pass. */
        int paired = outer <= 5.5f && (g_weapon_blast || outer >= 4.99f);
        if (!g_weapon_blast)
            times = force(0);
        if (g_blast_projectile && outer > 5.5f)
            knock_blast_finish(g_blast_projectile);
        if (g_blast_count)
            game_log("knock blast source %s radius %.2f hits %d", !g_weapon_blast ? "object" :
                weapon == 14 ? "M79" : "grenade", outer, g_blast_count);
        for (i = 0; i < g_blast_count; ++i)
            if (!game_is_dead(g_blast_targets[i]))
                knock_blast(g_blast_targets[i], center, times, paired ? g_blast_projectile : NULL, g_weapon_blast);
    }
    g_blast_count = 0;
    g_blast_projectile = NULL;
    g_weapon_blast = 0;
}

/* A player walking through a corpse nudges it. */
void policy_frame(float dt) {
    float pelvis[3];
    void* player = game_player();
    if (!player || game_is_dead(player) || ragdoll_downed(player) || !game_bone_point(player, "Pelvis", pelvis)) {
        ragdoll_player(NULL);
        g_run.known = 0;
        g_run.time = 0.0f;
        return;
    }
    watch_run(pelvis, dt);
    pelvis[1] -= 0.95f;
    ragdoll_player(pelvis);
}
