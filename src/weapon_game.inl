/* Steam 1.05 weapon bridge, included by game.c. The native projectile is the
   renderer for a tracked drop. Its normal flight (and thus the late creation
   of a second level item) is skipped only while we own that exact instance. */
static void* find_sig(DWORD rva, const unsigned char* sig, size_t n);
static int install_hook(void* target, void* detour, void** original);
typedef void(__fastcall* GunInitFn)(void*, void*, unsigned, void*, void*, const float*, const float*, const float*);
typedef unsigned char*(__fastcall* PocketFn)(void*, void*, int);
typedef unsigned char(__fastcall* OwnsFn)(void*, void*, int);
typedef void(__fastcall* GiveFn)(void*, void*, int, int);
typedef void(__fastcall* ExpireFn)(void*, void*, int);
typedef unsigned char(__fastcall* WeaponChoiceFn)(void*, void*, int*);
typedef void*(__fastcall* ParseMessageFn)(const char*, const char*);
typedef void*(__fastcall* ParseActorMessageFn)(const char*, void*, const char*);
typedef void(__fastcall* DispatchMessageFn)(void*, const unsigned*, void*, void*);
static WeaponChoiceFn g_weapon_choice;
static ParseMessageFn g_parse_pickup;
static ParseActorMessageFn g_parse_actor;
static DispatchMessageFn g_send_pickup;
static ThisFn g_free_pickup;
static GunInitFn g_gun_init;
static CreateProjectileFn g_gun_create;
static int g_gun_fire_ready;
static int g_gun_clip_clock;
static PocketFn g_pocket, g_definition;
static OwnsFn g_owned;
static GiveFn g_give;
static ThisFn g_equip;
static ThisFn g_gun_destroy;
static ThisFn g_gun_pool_clear;
static ExpireFn g_expire;

enum { kArsenal = 0x398, kHandObjects = 0x0c, kHandBytes = 0x26d, kClip = 0x1cb,
       kInfiniteAmmo = 0x0c, kActorNames = 0x1a4, kPipe = 1, kBat = 2 };
static const char* const g_drop_type[] = {NULL,
                                          NULL,
                                          NULL,
                                          "enemy_beretta",
                                          "enemy_berettadual",
                                          "enemy_deserteagle",
                                          "enemy_sawedshotgun",
                                          "enemy_pumpshotgun",
                                          "enemy_ingram",
                                          "enemy_ingramdual",
                                          "enemy_mp5",
                                          "enemy_jackhammer",
                                          "enemy_molotov",
                                          "enemy_grenade",
                                          "enemy_m79",
                                          "enemy_sniper"};

enum { kGunRoll = 20 }; // CHARANIM_DODGEFORWARD
enum { kReachRequested = 1, kReaching, kDrawMelee };
enum { kEmptyGun, kDisarmed, kBossDisarmed };
static const float kReachDuration = 7.f / 30.f; // last HolsterWeapon frame matches GetWeapon frame 0
static const float kHurtTail = 2.f / 30.f;
struct GunRoll {
    unsigned serial; // nonzero once this search has used its roll
    int resumeFrame;
    void* room;
    float retry, remaining, speed, clipStart;
};
struct GunMelee {
    int id, owned;
    unsigned char infinite;
};
struct GunOwner {
    void *actor, *arsenal, *skeleton;
    void* unarmedAnims;
    void* meleeAnims;
    int meleeBlocked, meleeMessages, meleeFrame, meleeStride;
    int pursuit, stowedId, stowedRounds, watchShot;
    struct GunMelee melee;
    int pendingMelee;
    int reachPhase, reachStart;
    float reachElapsed, reachWait;
    float chaseOrigin[2], stationary, resumeDelay;
    unsigned chaseSerial;
    int lostWeapon, disarmed, closeDisarm, idleLogs, hadAmmo;
    float empty, noGun, rollTail, rootTail;
    int goal, avoid, motion, playing[2], seen, busy, wounded, ticked, diagnostics, waits;
    float delay, retry, timeout, approach, heading, start[3], search, speed, hurt;
    void* startRoom;
    struct GunRoll roll;
    unsigned number;
    int id, clip[2], ledger[2], last_shot[2], death, used, bothHands;
    float ttl, hands[2][3], draw;
    float gripLoss[2], gripWindow[2];
    int bossGrip;
    int attached[2];
    float mount[2][12];
};
struct GunDrop {
    unsigned char *shot, *type;
    struct GunOwner* runner;
    unsigned number, serial;
    void *actor, *arsenal, *skeleton;
    int id, ammo, hand, recover, retired, fresh, seen;
    int blocked, samples, lastNear;
    float hitAt[3], checkMotion;
    float age, previous[3], previous_max[3], retreat, initial[3];
};
struct GunRay {
    void *shot, *time;
    float from[3], dir[3];
    int inFlight, touched, body;
};
static struct GunRay g_gun_ray;
static void* g_gun_system;
static struct GunOwner g_gun_owner[kMen];
static struct GunDrop g_drop[WEAPON_SLOTS];
static unsigned g_dropSerial;
static int g_gun_next, g_gun_frame, g_gun_count;
static int g_gun_finishing;
static int g_meleeUntil = -1;
static int g_queued_draws, g_unarmed;
static float g_full_cooldown;
static void* g_gun_contacts[WEAPON_SLOTS];
static struct GunRequest {
    struct GunOwner* owner;
    int id, side, disarm, created, aiming, carried;
    float pose[12], velocity[3], deviation[3];
}* g_request;

static int gun_number(void* actor, unsigned* number) {
    return actor && rd((unsigned char*)actor + kIdOff, number, sizeof *number);
}

static int gun_enemy(void* actor) {
    unsigned char tag = 0, *skin = rd_ptr(actor, kSkinOff);
    return actor && actor != g_player && skin && rd(skin + kAutoAimTarget, &tag, 1) && tag == 1;
}

static int gun_reacting(void* actor) {
    return ragdoll_reacting(actor);
}

static int gun_alive(void* actor, float at[3]) {
    float hp, m[12];
    if (!actor || !health_of(actor, &hp) || hp <= 0 || marked_dead(actor) || !character_place(actor, m))
        return 0;
    memcpy(at, m + 9, 12);
    // The placed object's pivot is just under a metre ABOVE the floor.
    // The reach capsule and steering probes both start at the feet.
    at[1] -= kStands;
    return 1;
}

static unsigned char* gun_arsenal(void* actor) {
    unsigned char* a = rd_ptr(actor, kArsenal);
    return a && rd_ptr(a, 0) == g_base + 0x3d8c10 && rd_ptr(a, kHandObjects) && rd_ptr(a, 0x10) ? a : NULL;
}

static int gun_clip(void* a, int hand) {
    unsigned char* sets = rd_ptr(a, kHandObjects);
    int rounds;
    if (!sets || !rd(sets + kHandBytes * hand + kClip, &rounds, 4) || rounds < 0 || rounds > 512)
        return -1;
    return rounds;
}

static int gun_load_clip(void* a, int hand, int rounds) {
    unsigned char* sets = rd_ptr(a, kHandObjects);
    return rounds >= 0 && rounds <= 512 && sets && wr(sets + kHandBytes * hand + kClip, &rounds, 4);
}

// A stock enemy often has zero stored rounds and unlimited reloads.
// Only a confirmed zero means that the weapon cannot be reloaded.
static int gun_reserve(void* a, int id) {
    unsigned char infinite, *p = g_pocket(a, NULL, id);
    int rounds;
    if (!p || !rd(p + kInfiniteAmmo, &infinite, 1) || infinite > 1 || !rd(p, &rounds, 4) || rounds < 0)
        return -1;
    return infinite || rounds > 0;
}

static void gun_lost(struct GunOwner* o, int id, int reason) {
    // The cab script owns the driver's movement and combat state even
    // after his last round. A boss can search only after a real disarm.
    if (scripted_driver(o->actor) || (reason == kEmptyGun && game_boss(o->actor))) {
        o->hadAmmo = 0;
        o->empty = 0;
        return;
    }
    memset(&o->roll, 0, sizeof o->roll);
    o->unarmedAnims = rd_ptr(o->actor, kAnimsOff);
    o->lostWeapon = id;
    o->disarmed = reason;
    o->delay = .16f;
    g_unarmed = 1;
}

static void gun_queue_draw(struct GunOwner* o, int id) {
    if (o && o->id == id) {
        if (id >= 3)
            o->rootTail = .16f;
        o->draw = .85f;
        if (!g_weapon_enabled)
            g_gun_finishing = 1;
        ++g_queued_draws;
        game_log("weapon draw queued owner %u spare %d", o->number, id);
    }
}

static int gun_mounts(void* actor, float hands[2][3]) {
    float place[12];
    int right = game_bone_point(actor, "Gun", hands[0]) || game_bone_point(actor, "Hand-R", hands[0]);
    int left = game_bone_point(actor, "Hand-L", hands[1]);
    if (!right && character_place(actor, place)) {
        memcpy(hands[0], place + 9, 12);
        hands[0][1] += 1.2f - kStands;
    }
    if (!left)
        memcpy(hands[1], hands[0], 12);
    return right && left;
}

static void chase_put_away(struct GunOwner* o);

static struct GunOwner* gun_record(void* actor) {
    unsigned number;
    unsigned char* a;
    int i, id, hand, changed;
    struct GunOwner* o = NULL;
    if (!gun_enemy(actor) || !gun_number(actor, &number) || !(a = gun_arsenal(actor)))
        return NULL;
    id = game_weapon_id(actor);
    if (id < 0 || id >= 16)
        return NULL;
    for (i = 0; i < kMen; i++) {
        struct GunOwner* s = &g_gun_owner[(number + i) % kMen];
        if (!s->actor || s->actor == actor) {
            o = s;
            break;
        }
    }
    if (!o)
        o = &g_gun_owner[g_gun_next++ % kMen];
    changed = o->actor != actor || o->number != number || o->arsenal != a || o->id != id || o->death;
    if (changed) {
        int same = !o->death && o->actor == actor && o->number == number && o->arsenal == a &&
                   o->skeleton == skeleton_of(actor);
        float tail = same ? o->rootTail : 0, rollTail = same ? o->rollTail : 0;
        int ticked = tail > 0 && o->ticked;
        void* startRoom = o->startRoom;
        float start[3];
        memcpy(start, o->start, sizeof start);
        int restore = same && (o->lostWeapon || o->chaseSerial || tail > 0) && id &&
                      (o->playing[0] || o->playing[1]);
        // The native AI can finish discarding an empty gun before our next
        // update. Do not start a search on spawn or on a scripted holster.
        int discarded = same && !id && g_weapon_enabled && o->id >= 3 && o->hadAmmo &&
                        !o->ledger[0] && (weapon_single(o->id) == o->id || !o->ledger[1]) &&
                        gun_reserve(a, o->id) == 0 ? o->id : 0;
        // The native selector may holster to ID 0 before drawing a spare.
        // Only our own MeleeCombat switch needs a matching ranged command.
        int pending = same && o->lostWeapon && (id == kPipe || id == kBat) && !game_boss(actor);
        int pursuit = pending || (same && o->pursuit && !discarded && id != 12 && id != 13);
        struct GunMelee melee = o->melee;
        int stowed = same ? o->stowedId : 0, rounds = same ? o->stowedRounds : 0;
        int lower = o->playing[0], upper = o->playing[1];
        memset(o, 0, sizeof *o);
        o->actor = actor;
        o->number = number;
        o->arsenal = a;
        o->skeleton = skeleton_of(actor);
        o->id = id;
        o->pursuit = pursuit;
        o->pendingMelee = pending;
        if (same)
            o->melee = melee;
        if (o->melee.id && !o->pursuit && id >= 3 && game_boss(actor))
            chase_put_away(o); // a scripted weapon change ended the fallback
        o->stowedId = stowed;
        o->stowedRounds = rounds;
        o->rootTail = tail;
        o->rollTail = rollTail;
        if (ticked) {
            o->ticked = 1;
            o->startRoom = startRoom;
            memcpy(o->start, start, sizeof start);
        }
        if (discarded)
            gun_lost(o, discarded, kEmptyGun);
        if (restore) {
            o->unarmedAnims = rd_ptr(actor, kAnimsOff);
            o->playing[0] = lower;
            o->playing[1] = upper;
        }
    }
    o->seen = g_gun_frame;
    if (id == kPipe || id == kBat) {
        o->meleeAnims = rd_ptr(actor, kAnimsOff);
        g_meleeUntil = g_gun_frame + 3;
    }
    for (hand = 0; hand < 2; ++hand) {
        int n = gun_clip(a, hand);
        if (changed || (n >= 0 && n != o->clip[hand]))
            o->ledger[hand] = n;
        o->clip[hand] = n;
    }
    if (id >= 3 && (o->clip[0] > 0 || (weapon_single(id) != id && o->clip[1] > 0)))
        o->hadAmmo = 1;
    return o;
}

static struct GunOwner* gun_lookup(unsigned number) {
    int i;
    for (i = 0; i < kMen; ++i) {
        struct GunOwner* o = &g_gun_owner[(number + i) % kMen];
        if (!o->actor)
            break;
        if (o->number == number)
            return o;
    }
    return NULL;
}

// Both Ingrams share their rounds. All three shotguns fire the same
// centre pellet. Only the weapon at launch can distinguish these cases.
enum { kIngramRound = -1, kStraightPellet = -2 };

static int gun_round_weapon(const unsigned char* type) {
    static const struct { const char* name; int id; } rounds[] = {
        {"beretta", 3}, {"berettadual", 4}, {"deserteagle", 5},
        {"sniper", 15}, {"sniper2x", 15}, {"sniper4x", 15},
        {"ingram", kIngramRound}, {"ingram_noeffects", kIngramRound}, {"mp5", 10},
        {"shotgun_straight", kStraightPellet},
        {"sawedshotgun", 6}, {"sawedshotgun_group", 6},
        {"pumpshotgun", 7}, {"pumpshotgun_group", 7},
        {"jackhammer", 11}, {"jackhammer_group", 11}
    };
    const char* name = (const char*)rd_ptr(type, kTypeName);
    __try {
        if (name && !_strnicmp(name, "bullet_", 7))
            for (size_t i = 0; i < sizeof rounds / sizeof rounds[0]; ++i)
                if (!_stricmp(name + 7, rounds[i].name))
                    return rounds[i].id;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

// Bound the work per flight even in a burst. Store the source, never the
// switch value: a change on the pause screen applies to the next impact.
static struct GunRound {
    void *shot, *type;
    int weapon;
} g_rounds[256];

static struct GunRound* gun_round_slot(void* shot) {
    unsigned key = PtrToUlong(shot) >> 4;
    struct GunRound* freeSlot = NULL;
    for (unsigned i = 0; i < 8; ++i) {
        struct GunRound* r = &g_rounds[((key ^ (key >> 8)) + i) & 255];
        if (r->shot == shot)
            return r;
        if (!r->shot && !freeSlot)
            freeSlot = r;
    }
    return freeSlot;
}

static void gun_track_round(void* shot, unsigned owner) {
    struct GunRound* r = gun_round_slot(shot);
    unsigned char harms, *type = rd_ptr(shot, kShotTypeOff);
    if (!r)
        return;
    r->shot = NULL; // the pool can reinitialise a live address in place
    if (!type || !rd(type + kTypeHarmsOff, &harms, 1) || !harms)
        return;
    int weapon = gun_round_weapon(type);
    if (!weapon)
        return;
    if (weapon < 0) {
        unsigned player;
        int id;
        if (gun_number(g_player, &player) && player == owner)
            id = game_weapon_id(g_player);
        else {
            struct GunOwner* o = gun_lookup(owner);
            id = o ? o->id : 0;
        }
        if (weapon == kIngramRound ? (id == 8 || id == 9) : (id == 6 || id == 7 || id == 11))
            weapon = id;
    }
    r->shot = shot;
    r->type = type;
    r->weapon = weapon;
}

static void gun_start_clip(unsigned char* choice, int clip, float time, float blend);
#include "melee_game.inl"

// Existing pickups still own their native projectile and magazine. Keep
// the flight and pickup callbacks paired until the last such item leaves.
static int guns_running(void) {
    return g_weapon_enabled || g_gun_count || g_gun_finishing || g_swingCount;
}

static void gun_reset_grip_damage(struct GunOwner* o) {
    o->bossGrip = 0;
    for (int h = 0; h < 2; ++h)
        o->gripWindow[h] = o->gripLoss[h] = 0;
}

static void guns_settings_changed(int enabled) {
    if (!enabled || !config_hold_weapon_on_death())
        weapon_release_grips();
    if (enabled == g_weapon_enabled) {
        int reactions = config_enemy_reactions();
        if (!reactions || !config_boss_disarm())
            for (int i = 0; i < kMen; ++i)
                if (!reactions || g_gun_owner[i].bossGrip)
                    gun_reset_grip_damage(&g_gun_owner[i]);
        return;
    }
    g_gun_finishing = !enabled;
    memset(g_rounds, 0, sizeof g_rounds);
    memset(g_gun_contacts, 0, sizeof g_gun_contacts);
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
    for (int i = 0; i < kMen; ++i) {
        struct GunOwner* o = &g_gun_owner[i];
        // A disabled interval can span an entire reload or a change of
        // level. Never infer a new disarm from the old clips or mounts.
        o->hadAmmo = 0;
        o->empty = 0;
        o->ttl = 0;
        gun_reset_grip_damage(o);
        for (int h = 0; h < 2; ++h) {
            o->last_shot[h] = o->attached[h] = 0;
            o->clip[h] = -1;
        }
    }
}

// These are the game's final attachment transforms, including animation
// and knockdown corrections. No skeleton walk per bystander per bullet.
static void gun_mount(void* actor, const char* bone, const float place[12], const float relative[12]) {
    unsigned number;
    struct GunOwner* o;
    int side = !_stricmp(bone, "Hand-L");
    if ((!side && _stricmp(bone, "Gun")) || !gun_number(actor, &number))
        return;
    o = gun_lookup(number);
    if (!o || o->actor != actor || o->death || o->id < 3 || (side && o->id == weapon_single(o->id)) ||
        !matrix_ok(relative))
        return;
    rooms_compose(place, relative, o->mount[side]);
    o->attached[side] = g_gun_frame + 1;
}

static int gun_attached(const struct GunOwner* o, int side) {
    return o->attached[side] && (g_gun_frame + 1 - o->attached[side]) <= 2;
}

// State_WeaponSpecific normally sets its draw flag after holstering the
// previous gun. The previous gun has already left the hand. Start at the
// second half of that transition and let the native evaluator select the
// upper-body animation and deliver its weapon messages.
static unsigned char __fastcall gun_choose(void* state, void* edx, int* choice) {
    unsigned char *props, *flag = (unsigned char*)state + 0x22, prior, yes = 1, result;
    struct GunOwner* o;
    unsigned number;
    void* actor;
    if (!g_queued_draws || !choice || !(props = rd_ptr(state, 0x10)))
        return g_weapon_choice(state, edx, choice);
    actor = props - 0x22e;
    if (!gun_number(actor, &number) || !(o = gun_lookup(number)) || o->actor != actor || actor == g_player ||
        o->draw <= 0 || o->death || o->id != game_weapon_id(actor) || o->arsenal != rd_ptr(state, 0x19) ||
        !rd_ptr(state, 0x0c) || game_is_dead(actor) || ragdoll_downed(actor) || gun_reacting(actor) || !rd(flag, &prior, 1) ||
        !wr(flag, &yes, 1))
        return g_weapon_choice(state, edx, choice);
    result = g_weapon_choice(state, edx, choice);
    if (result && *choice == 45) {
        o->draw = 0;
        game_log("weapon draw owner %u spare %d animation %d", number, o->id, *choice);
    } else if (!prior)
        wr(flag, &prior, 1);
    return result;
}

static struct GunOwner* guns_actor(void* actor) {
    if (!g_weapon_enabled && !g_gun_finishing)
        return NULL;
    if (!marked_dead(actor) && !game_is_dead(actor)) {
        struct GunOwner* o = gun_record(actor);
        if (o && (o->lostWeapon || o->playing[0] || o->playing[1] || o->rootTail > 0 || o->pursuit)) {
            o->startRoom = rd_ptr(actor, kRoomOff);
            o->ticked = gun_alive(actor, o->start);
            if (o->ticked && (o->motion || o->playing[0] || o->playing[1] || o->rootTail > 0))
                return o;
        }
    }
    return NULL;
}

// A change of locomotion can apply a whole run cycle (up to 3 m) in
// one character tick. The recovery controller supplies the horizontal
// step itself. Remove excess root motion before any reach or melee tests.
static void guns_finish_actor(struct GunOwner* o, void* actor) {
    float place[12], frame[12], back[12], world[3], dest[3], drift;
    unsigned char* room;
    // On exit the upper layer may already be drawing a gun. Keep ordinary
    // steps, but discard a delayed jump from a run, turn or roll.
    int exiting = o->rootTail > 0 && (!o->motion || o->busy);
    if (o->actor != actor || !o->ticked || o->death || (o->busy && !exiting) || o->hurt > 0 ||
        !g_set_place || !g_refresh ||
        game_is_dead(actor) || ragdoll_downed(actor) || gun_reacting(actor) ||
        !read_place(actor, &room, place) || room != o->startRoom ||
        !room_frame(room, frame))
        return;
    rooms_point(frame, place + 9, world);
    drift = hypotf(world[0] - o->start[0], world[2] - o->start[2]);
    if (drift < (exiting ? .22f : .01f) || drift > (o->rollTail > 0 ? 3.8f : 3.6f) ||
        fabsf(world[1] - kStands - o->start[1]) > (exiting ? .2f : .65f) ||
        !rooms_invert(frame, back))
        return;
    world[0] = o->start[0];
    world[2] = o->start[2];
    if (drift > .22f && world[1] > o->start[1] + kStands + .06f)
        world[1] = o->start[1] + kStands;
    rooms_point(back, world, dest);
    if (room_holds(room, dest) && set_place(actor, room, dest, place) && drift > .14f && config_log() &&
        o->diagnostics++ < 12)
        game_log("weapon root corrected owner %u native %.3f motion %d", o->number, drift, o->motion);
}

static void chase_drop(struct GunOwner* o);

static void guns_death(void* actor) {
    if (!g_weapon_enabled && !g_gun_finishing)
        return;
    struct GunOwner* o = gun_record(actor);
    if (!o)
        return;
    o->unarmedAnims = NULL;
    o->lostWeapon = 0;
    o->reachPhase = 0;
    o->reachElapsed = o->reachWait = 0;
    if (!o->id && !o->stowedId)
        return;
    o->death = 1;
    o->ttl = g_weapon_enabled ? 8.f : 0.f;
    if (o->stowedId)
        chase_drop(o);
    if (!o->id || !g_weapon_enabled)
        return;
    o->bothHands = gun_mounts(actor, o->hands);
    game_log("weapon death %p owner %u id %d magazines %d %d frame %d both hands %d", actor, o->number,
             o->id, o->ledger[0], o->ledger[1], g_gun_frame, o->bothHands);
}

// On the game's default skeleton the third custom idle is a chair sequence.
// Both two-handed variants revert to the one-handed sit / get-up clips.
// Use a normal stand without the wounded stand's health message. Only adjust
// this playback call. The evaluator's persistent choices belong to the game.
static int gun_chair(int clip) {
    return clip == 16 || clip == 86 || clip == 156 || clip == 226;
}

static int gun_locomotion(int clip) {
    return (clip >= 1 && clip < 280 && clip % 70 >= 1 && clip % 70 <= 13) || gun_chair(clip) || clip == 310 ||
           clip == 340 || clip == 370;
}

static void gun_start_clip(unsigned char* choice, int clip, float time, float blend) {
    int transition = 1;
    memcpy(choice + kChoiceTransition, &transition, 4);
    memcpy(choice + kChoiceBlend, &blend, 4);
    memcpy(choice + kChoiceNumber, &clip, 4);
    memcpy(choice + kChoiceTime, &time, 4);
    choice[kChoiceStarts] = 1;
}

static void gun_start_messages(unsigned char* choice, int clip) {
    float time = 0;
    memcpy(choice + kChoiceMessageNumber, &clip, 4);
    memcpy(choice + kChoiceMessageNumber + 4, &time, 4);
    choice[kChoiceSpeaks] = 1;
}

// Play reads the duration from the model on each track. A fixed start
// time can lie past the end of a shorter skin's clip. CharacterTick then
// subtracts a negative interval from its frame budget indefinitely.
static float gun_clip_start(void* anims, int layer, int clip, float requested) {
    typedef float (__fastcall *DurationFn)(void* model, void* edx, int clip);
    if (!g_gun_clip_clock)
        return 0;
    unsigned char* track = rd_ptr(rd_ptr(anims, 0x25), 4 * layer);
    unsigned char* model = rd_ptr(track, 0x22);
    DurationFn duration = (DurationFn)rd_ptr(rd_ptr(model, 0), 0x78);
    if (!duration)
        return 0;
    float length;
    __try {
        length = duration(model, NULL, clip);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    if (!isfinite(length) || length <= kHurtTail)
        return 0;
    float latest = length - kHurtTail;
    if (hurt_clip(clip))
        return latest;
    return requested > 0 && isfinite(requested) ? fminf(requested, latest) : 0;
}

// Only start the substitute once. On exit the game may still think it is
// playing the old idle, so explicitly return control to the selected clip.
static int gun_idle_layer(void* anims, int index, void** layer, unsigned char* copy, int number, int motion,
                          int* playing, int disarmed) {
    int event, want = motion ? motion : (disarmed && gun_chair(number) ? 12 : number);
    int finishing = 0;
    float start = 0;
    // Let the damage state finish in the last 67 ms of its own clip.
    // The long idle can leave the actor sliding until the next action.
    if (*playing && !motion && !copy[kChoiceStarts] && (hurt_clip(number) || gun_chair(number))) {
        if (hurt_clip(number)) {
            finishing = 1;
            start = gun_clip_start(anims, index, number, 0);
        } else
            want = 12;
        memcpy(&event, copy + kChoiceMessageNumber, 4);
        if (hurt_clip(event) || gun_chair(event))
            copy[kChoiceSpeaks] = 0;
    } else if (!gun_locomotion(number) && !(motion && hurt_clip(number))) {
        *playing = 0;
        return 0;
    }
    if (!motion && !*playing && (!copy[kChoiceStarts] || number == want))
        return 0;
    if (motion != *playing)
        gun_start_clip(copy, want, start, finishing ? .045f : .10f);
    else if (motion)
        copy[kChoiceStarts] = 0;
    *playing = motion;
    memcpy(copy + kChoiceNumber, &want, 4);
    memcpy(&event, copy + kChoiceMessageNumber, 4);
    if ((motion || finishing) && (gun_locomotion(event) || hurt_clip(event)))
        copy[kChoiceSpeaks] = 0;
    else if (copy[kChoiceSpeaks] && gun_locomotion(event))
        memcpy(copy + kChoiceMessageNumber, &want, 4);
    *layer = copy;
    return finishing;
}

// The first Play argument carries the weapon action (45/2 on a running
// draw). Keep the second argument free for the actor's legs.
static void gun_reach_clip(struct GunOwner* o, void** layer, unsigned char* choice, int selected) {
    if (o->reachPhase == kDrawMelee) {
        o->reachPhase = 0;
        // Prefer the normal draw selected by State_WeaponSpecific.
        if (selected >= 0 && selected < 280 && selected % 70 == 45 && choice[kChoiceStarts]) {
            o->draw = 0;
            return;
        }
        if (o->draw <= 0 || o->busy || o->hurt > 0)
            return;
        gun_start_clip(choice, 45, 0, .04f);
        gun_start_messages(choice, 45);
        o->draw = 0;
    } else {
        if (o->busy || o->hurt > 0 || o->id)
            return;
        if (o->reachPhase == kReachRequested) {
            gun_start_clip(choice, 46, 0, .065f);
            o->reachPhase = kReaching;
            o->reachStart = g_gun_frame + 1;
            o->reachElapsed = 0;
            game_log("weapon reach owner %u animation 46", o->number);
        } else {
            int clip = 46;
            memcpy(choice + kChoiceNumber, &clip, 4);
            choice[kChoiceStarts] = 0;
        }
        choice[kChoiceSpeaks] = 0;
    }
    *layer = choice;
}

// A disarmed actor can retain the previous gun's reload, shot or discard
// choice indefinitely. Leave new starts and frame messages to the game.
static int gun_stale_choice(const struct GunOwner* o, int clip, const unsigned char* choice) {
    if (o->id || !o->lostWeapon || choice[kChoiceStarts] || choice[kChoiceSpeaks])
        return 0;
    int base = clip - o->lostWeapon;
    return base == 280 || base == 310 || base == 340 || base == 370 || base == 400;
}

static int gun_idle(void* anims, void** action, void** movement, unsigned char* copies) {
    int i, lo, hi, motion, started, previous;
    unsigned number;
    if (!g_unarmed)
        return 0;
    for (i = 0; i < kMen; ++i) {
        struct GunOwner* o = &g_gun_owner[i];
        if (o->unarmedAnims != anims)
            continue;
        if (o->death || !gun_enemy(o->actor) || !gun_number(o->actor, &number) || number != o->number ||
            rd_ptr(o->actor, kAnimsOff) != anims || gun_arsenal(o->actor) != o->arsenal ||
            skeleton_of(o->actor) != o->skeleton || game_weapon_id(o->actor) != o->id || game_is_dead(o->actor) ||
            ragdoll_downed(o->actor) || gun_reacting(o->actor) || !rd(*action, copies, kChoiceBytes) ||
            !rd(*movement, copies + kChoiceBytes, kChoiceBytes))
            continue;
        memcpy(&lo, copies + kChoiceNumber, 4);
        memcpy(&hi, copies + kChoiceBytes + kChoiceNumber, 4);
        if (gun_stale_choice(o, lo, copies))
            lo = 12;
        if (gun_stale_choice(o, hi, copies + kChoiceBytes))
            hi = 12;
        if ((hurt_clip(lo) && copies[kChoiceStarts]) || (hurt_clip(hi) && copies[kChoiceBytes + kChoiceStarts]))
            o->hurt = .38f;
        if (lo >= 0 && lo < 280 && (gun_locomotion(lo) || hurt_clip(lo)))
            o->wounded = (lo / 70) & 1;
        else if (hi >= 0 && hi < 280 && (gun_locomotion(hi) || hurt_clip(hi)))
            o->wounded = (hi / 70) & 1;
        o->busy = (!gun_locomotion(lo) && !hurt_clip(lo)) || (!gun_locomotion(hi) && !hurt_clip(hi));
        motion = o->busy || o->hurt > 0 ? 0 : o->motion;
        // The wounded roll (90) is a redirect to 20 in the stock skeleton.
        // Start the concrete clip on both layers, regardless of stance.
        if (motion == 2 && o->pursuit && (hi == 142 || hi == 212))
            motion = hi; // keep the native two-handed run with a bat or pipe
        else if (motion && motion != kGunRoll && o->wounded)
            motion += 70;
        started = copies[kChoiceStarts] || copies[kChoiceBytes + kChoiceStarts] || motion != o->playing[0];
        previous = o->playing[1];
        int finishingHit = gun_idle_layer(anims, 0, action, copies, lo, motion, &o->playing[0], o->lostWeapon);
        finishingHit |= gun_idle_layer(anims, 1, movement, copies + kChoiceBytes, hi, motion,
                                        &o->playing[1], o->lostWeapon);
        if (motion)
            o->rootTail = .16f;
        if (motion == kGunRoll) {
            o->rollTail = .16f;
            // Borrow only the visual track. The recovery controller owns
            // movement and pickup, even if the original choice had events.
            const float blend = .065f;
            for (int layer = 0; layer < 2; ++layer) {
                unsigned char* choice = copies + layer * kChoiceBytes;
                choice[kChoiceSpeaks] = 0;
                if (choice[kChoiceStarts]) {
                    float start = gun_clip_start(anims, layer, kGunRoll, o->roll.clipStart);
                    memcpy(choice + kChoiceBlend, &blend, 4);
                    memcpy(choice + kChoiceTime, &start, 4);
                }
            }
        }
        // Play refreshes the movement curve only when both the clip and
        // the message track start on layer 1. Use an event-free stand
        // track so a turn, run or roll cannot replay damage or grant HP.
        unsigned char* legs = copies + kChoiceBytes;
        if ((motion || previous) && *movement == legs && legs[kChoiceStarts] && !legs[kChoiceSpeaks])
            gun_start_messages(legs, 12);
        if (previous && !motion && hurt_clip(hi) && *movement == legs && config_log())
            game_log("weapon movement handoff owner %u from %d finish %d", number, previous, hi);
        // A knockdown can interrupt the run to a dropped gun. If Max
        // takes it, both layers must finish the old hit before clip 46
        // starts at zero. Keep correcting movement during this handoff.
        if (finishingHit && o->lostWeapon && !o->id) {
            o->reachWait = kHurtTail;
            o->reachStart = g_gun_frame + 1;
            o->rootTail = .16f;
            if (o->reachPhase == kReaching)
                o->reachPhase = kReachRequested;
        }
        if (o->reachPhase && o->reachWait <= 0)
            gun_reach_clip(o, action, copies, lo);
        if (!o->lostWeapon && !o->chaseSerial)
            o->unarmedAnims = NULL;
        if (config_log() && started && o->idleLogs < 40) {
            ++o->idleLogs;
            game_log("weapon idle owner %u lost %d choice %d/%d motion %d chair %d", number, o->lostWeapon, lo, hi,
                     motion, gun_chair(lo) || gun_chair(hi));
        }
        if (motion == kGunRoll && copies[kChoiceStarts] && config_log()) {
            float start;
            memcpy(&start, copies + kChoiceTime, 4);
            game_log("weapon roll start owner %u anims %p time %.3f wounded %d", number, anims,
                     start, o->wounded);
            return 1;
        }
        break;
    }
    return 0;
}

static int gun_same(struct GunDrop* d) {
    unsigned number;
    return gun_number(d->actor, &number) && number == d->number && gun_arsenal(d->actor) == d->arsenal &&
           skeleton_of(d->actor) == d->skeleton;
}

static void guns_clear(void) {
    g_swing = NULL;
    g_swingCount = 0;
    g_meleeUntil = -1;
    weapon_reset();
    memset(g_drop, 0, sizeof g_drop);
    memset(g_gun_owner, 0, sizeof g_gun_owner);
    memset(g_rounds, 0, sizeof g_rounds);
    memset(g_gun_contacts, 0, sizeof g_gun_contacts);
    g_gun_count = 0;
    g_gun_finishing = 0;
    g_queued_draws = 0;
    g_unarmed = 0;
    g_full_cooldown = 0;
    g_gun_system = NULL;
    g_request = NULL;
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
}

static void gun_forget(int i) {
    if (g_drop[i].shot)
        --g_gun_count;
    weapon_remove(i);
    g_gun_contacts[i] = NULL;
    memset(&g_drop[i], 0, sizeof g_drop[i]);
}

static void __fastcall gun_destroy(void* shot, void* edx) {
    int i;
    if (g_weapon_enabled) {
        struct GunRound* r = gun_round_slot(shot);
        if (r && r->shot == shot)
            r->shot = NULL;
    }
    melee_forget(shot);
    if (g_gun_count)
        for (i = 0; i < WEAPON_SLOTS; i++) {
            if (g_drop[i].shot == shot)
                gun_forget(i);
            if (g_gun_contacts[i] == shot)
                g_gun_contacts[i] = NULL;
        }
    g_gun_destroy(shot, edx);
}

static int gun_valid(struct GunDrop* d) {
    unsigned owner;
    return d->shot && rd_ptr(d->shot, kShotTypeOff) == d->type && rd(d->shot + kShotOwnerOff, &owner, 4) &&
           owner == d->number && rd_ptr(rd_ptr(d->shot, kShotRoomOff), kRoomLevel) == g_rooms.level;
}

static void __fastcall gun_pool_clear(void* system, void* edx) {
    // Loading a save can restore the same level with the same room and
    // actor addresses. No previous flight or pickup may survive the load.
    int loading = (unsigned char*)_ReturnAddress() == g_base + 0x25a6d8;
    if (loading)
        game_menu_loaded_save();
    if (loading && g_near_enabled)
        ragdoll_near_reset();
    if (loading && (!g_gun_system || system == g_gun_system)) {
        int i;
        game_log("weapon load reset %d drops", g_gun_count);
        for (i = 0; i < WEAPON_SLOTS; ++i)
            if (gun_valid(&g_drop[i]) && rd_ptr(g_drop[i].shot, kShotSystemOff) == system)
                g_expire(g_drop[i].shot, NULL, 1);
        guns_clear();
    }
    g_gun_pool_clear(system, edx);
}

static int gun_in_flight(void* shot) {
    int i;
    if (!g_gun_count)
        return 0;
    for (i = 0; i < WEAPON_SLOTS; i++)
        if (g_drop[i].shot == shot) {
            if (!gun_valid(&g_drop[i])) {
                gun_forget(i);
                return 0;
            }
            g_drop[i].seen = g_gun_frame;
            return 1;
        }
    return 0;
}

static float gun_distance(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* Blocking both hands before CharacterTick keeps the firing animation,
   sounds and ammunition in sync. A pair with one usable hand still runs
   the game's choice of shot, which only names a muzzle at gun_create. */
static int gun_pause_reaction(void* actor, struct GunOwner** ready) {
    int mask = ragdoll_reaction_aim(actor, NULL);
    struct GunOwner* o;
    *ready = NULL;
    if (mask < 0)
        return 0;
    if (game_is_dead(actor) || !(o = gun_record(actor)) || o->id < 3 || !mask || !g_gun_fire_ready || o->draw > 0)
        return 1;
    if (o->id != weapon_single(o->id)) {
        if (mask != 3 && o->clip[mask == 2] <= 0)
            return 1;
    } else if (!(mask & 1))
        return 1;
    *ready = o;
    return 0;
}

/* CharacterTick may spend a round before issuing CreateProjectile. Only
   reimburse a single, unambiguous blocked event in that same tick. The
   live inventory can change on reload, death or disarming during a tick. */
static struct GunTurn {
    struct GunOwner* owner;
    void *actor, *arsenal, *skeleton, *hands, *pocket;
    unsigned number;
    int id, clip[2], reserve, blocked, fired, uncertain;
}* g_gun_turn;

static void gun_refund(struct GunTurn* t) {
    struct GunOwner* o = t->owner;
    unsigned number;
    int reserve, other, side = t->blocked == 2;
    if (t->uncertain || !t->pocket || (t->blocked != 1 && t->blocked != 2) || (t->blocked & t->fired) ||
        o->actor != t->actor || o->number != t->number || o->death || o->id != t->id ||
        !gun_number(t->actor, &number) || number != t->number || game_is_dead(t->actor) ||
        game_weapon_id(t->actor) != t->id || gun_arsenal(t->actor) != t->arsenal ||
        skeleton_of(t->actor) != t->skeleton || rd_ptr(t->arsenal, kHandObjects) != t->hands ||
        t->pocket != g_pocket(t->arsenal, NULL, t->id) ||
        !rd(t->pocket, &reserve, 4) || reserve != t->reserve || t->clip[side] <= 0 ||
        gun_clip(t->arsenal, side) != t->clip[side] - 1)
        return;
    other = gun_clip(t->arsenal, 1 - side);
    if (other < 0 || (other != t->clip[1 - side] &&
        (!(t->fired & (1 << (1 - side))) || other != t->clip[1 - side] - 1)))
        return;
    if (gun_load_clip(t->arsenal, side, t->clip[side]))
        o->clip[side] = o->ledger[side] = t->clip[side];
}

static void gun_reaction_tick(struct GunOwner* o, void* edx, void* time) {
    struct GunTurn t = {0}, *previous = g_gun_turn;
    if (o->id != weapon_single(o->id) && g_pocket) {
        t.owner = o;
        t.actor = o->actor;
        t.number = o->number;
        t.id = o->id;
        t.arsenal = o->arsenal;
        t.skeleton = o->skeleton;
        t.hands = rd_ptr(t.arsenal, kHandObjects);
        t.clip[0] = o->clip[0];
        t.clip[1] = o->clip[1];
        t.pocket = g_pocket(t.arsenal, NULL, t.id);
        if (!t.pocket || !rd(t.pocket, &t.reserve, 4))
            t.pocket = NULL;
    }
    g_gun_turn = &t;
    __try {
        g_character_tick(o->actor, edx, time);
    } __finally {
        g_gun_turn = previous;
    }
    if (t.blocked)
        gun_refund(&t);
}

/* The solver supplies a level-space angle error. Apply it once to the
   initialized velocity, preserving muzzle speed and each pellet's spread. */
static void gun_deflect(void* shot, void* room, const float error[3]) {
    float frame[12], back[12], local[3], v[3], length, next;
    unsigned char* velocity = (unsigned char*)shot + kShotWayOff;
    if (!room_frame(room, frame) || !rooms_invert(frame, back) || !rd(velocity, v, sizeof v))
        return;
    rooms_direction(back, error, local);
    length = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    if (!(length > .5f && length < 1.e5f))
        return;
    for (int i = 0; i < 3; ++i)
        v[i] += local[i] * length;
    next = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    if (!(next > .75f * length && next < 1.25f * length))
        return;
    for (int i = 0; i < 3; ++i)
        v[i] *= length / next;
    wr(velocity, v, sizeof v);
}

static int gun_explosive(void* shot);

/* This call happens inside CreateProjectile before its first flight. The pool
   can reuse an address. Never identify an item solely by that address. */
static void __fastcall gun_init(void* shot, void* edx, unsigned owner, void* manager, void* room, const float* from,
                                const float* at, const float* axes) {
    struct GunRequest* q = g_request;
    struct GunOwner* o;
    struct GunDrop* d;
    unsigned char* type;
    float frame[12], m[12], velocity[3], speed[3];
    int i, slot = -1, side, certain = 1;
    if (g_gun_count || (q && !q->aiming))
        for (i = 0; i < WEAPON_SLOTS; i++) {
            if (g_drop[i].shot == shot)
                gun_forget(i);
            if (g_gun_contacts[i] == shot)
                g_gun_contacts[i] = NULL;
            if (!g_drop[i].shot && !g_drop[i].retired && slot < 0)
                slot = i;
        }
    policy_projectile_init(shot);
    g_gun_init(shot, edx, owner, manager, room, from, at, axes);
    /* Max's step cues also drive the original snow decals. Observe only,
       leaving the projectile, its sound and any material effects intact. */
    if (g_step_tick && owner == g_step_tick->owner) {
        char name[32];
        read_text((const char*)rd_ptr(rd_ptr(shot, kShotTypeOff), kTypeName), name, sizeof name);
        if (!_stricmp(name, "dummy_footstep_right")) g_step_tick->hints |= 1;
        if (!_stricmp(name, "dummy_footstep_left"))  g_step_tick->hints |= 2;
    }
    if (g_weapon_enabled) {
        gun_track_round(shot, owner);
        melee_track(shot, owner);
    } else if (g_swingCount)
        melee_forget(shot);
    if (q && q->aiming) {
        unsigned source;
        if (owner == q->owner->number && rd_ptr(shot, kShotRoomOff) == room &&
            rd((unsigned char*)shot + kShotOwnerOff, &source, sizeof source) && source == owner)
            gun_deflect(shot, room, q->deviation);
        return;
    }
    if (!q || slot < 0 || (!g_weapon_enabled && !q->carried) || owner != q->owner->number ||
        !(type = rd_ptr(shot, kShotTypeOff)) || !room_frame(room, frame))
        return;
    // Both halves of a pair may arrive in a single engine call.
    if (q->created && (q->disarm || weapon_single(q->id) == q->id ||
                       !config_hold_weapon_on_death() || g_drop[q->created - 1].type != type))
        return;
    o = q->owner;
    if (q->disarm) {
        memcpy(m, q->pose, 48);
        memcpy(velocity, q->velocity, 12);
        side = q->side;
    } else {
        // An enemy_m79 item is distinct from a live launcher round, even
        // when the game reuses the same projectile address and owner.
        unsigned char harms;
        if (!o->death || o->ttl <= 0 ||
            (config_hold_weapon_on_death() && (!rd(type + kTypeHarmsOff, &harms, 1) || harms || gun_explosive(shot) != 0)) ||
            !rd((unsigned char*)shot + kShotAxesOff, m, 48) || !matrix_ok(m) ||
            !rd((unsigned char*)shot + kShotWayOff, speed, 12))
            return;
        rooms_compose(frame, m, m);
        rooms_direction(frame, speed, velocity);
        side = 0;
        if (o->id != weapon_single(o->id)) {
            float left = gun_distance(m + 9, o->hands[1]), right = gun_distance(m + 9, o->hands[0]);
            side = left < right;
            certain = o->bothHands && fabsf(left - right) > .04f && !(o->used & (1 << side));
            if (o->used & (1 << side))
                side = 1 - side;
        }
        if (o->used & (1 << side))
            return;
    }
    if (o->ledger[side] < 0 ||
        !(q->carried ? weapon_return_carried(slot, q->id, m, velocity)
                     : weapon_spawn(slot, weapon_single(q->id), m, velocity, q->disarm ? NULL : o->actor))) {
        game_log("weapon native drop owner %u id %d no mesh or magazine", owner, q->id);
        return;
    }
    d = &g_drop[slot];
    g_gun_contacts[slot] = NULL;
    d->shot = shot;
    d->serial = ++g_dropSerial;
    if (!d->serial)
        d->serial = ++g_dropSerial;
    d->type = type;
    d->actor = o->actor;
    d->number = owner;
    d->arsenal = o->arsenal;
    d->skeleton = o->skeleton;
    d->id = weapon_single(q->id);
    d->ammo = o->ledger[side];
    d->hand = side;
    d->seen = g_gun_frame;
    d->fresh = 1;
    memcpy(d->initial, m + 9, 12);
    q->created = slot + 1;
    o->used |= 1 << side;
    ++g_gun_count;
    if (!q->disarm && config_hold_weapon_on_death()) {
        int linked = certain && gun_valid(d) && gun_same(d) && weapon_grip(slot, o->actor, q->id, side);
        game_log("weapon death item %d owner %u frame %d after %.3f s hand %d gap %.3f certain %d grip %d",
                 slot, owner, g_gun_frame, 8.f - o->ttl, side, gun_distance(m + 9, o->hands[side]), certain, linked);
    }
    game_log("weapon drop %d %s owner %u id %d hand %d magazine %d projectile %p", slot,
             q->disarm ? "disarmed" : "death", owner, d->id, side, d->ammo, shot);
}

// Stock death clips can send this torso cue twice, long after the physical
// impact. Live landings use the pelvis. Never filter them or a scripted fall.
static int g_landing_failed;
static int physical_landing_cue(void* system, void* message, unsigned owner) {
    char name[28], bone[12];
    unsigned char *table, *slot, *actor, occupied;
    unsigned capacity, id;
    int amount;
    if (!g_gun_fire_ready || g_landing_failed || !message || !g_base ||
        rd_ptr(message, 0) != g_base + kBoneMessageVtableRva)
        return 0;
    read_text((const char*)message + kCreateName, name, sizeof name);
    if (_stricmp(name, "dummy_character_land")) return 0;
    read_text((const char*)message + kCreateBone, bone, sizeof bone);
    if (_stricmp(bone, "torso") || !rd((unsigned char*)message + kCreateCount, &amount, 4) || amount != 1 ||
        owner > 0xffff || !rd(g_base + kCharacterCapacity, &capacity, 4) || owner >= capacity ||
        !(table = rd_ptr(g_base, kCharacterTable)))
        return 0;
    slot = table + owner * kCharacterStride;
    if (!rd(slot + kCharacterOccupied, &occupied, 1) || occupied != 1 || !(actor = rd_ptr(slot, 0)) ||
        !rd(actor + kIdOff, &id, 4) || id != owner || rd_ptr(actor, kCharacterProjectiles) != system ||
        rd_ptr(rd_ptr(system, 0), 0x2c) != (unsigned char*)g_create_projectile)
        return 0;
    return ragdoll_owns_landing(actor);
}

// Use the original zero-damage floor probe. The game picks particles and
// decals for this surface (including snow and water). Start just above the
// actual contact, in the room the body reached, with this frame's time.
void game_corpse_landed(void* character, const float at[3], const float normal[3]) {
    unsigned char msg[0x60] = {0}, *room, *system;
    float frame[12], inverse[12], place[12], local[12], turn[12], point[3];
    unsigned owner;
    int amount = 1;
    struct GunRequest* save = g_request;
    if (!g_gun_fire_ready || !g_gun_create || g_landing_failed || !character || !at || !normal ||
        !rd((unsigned char*)character + kIdOff, &owner, 4) || wound_slot_live(character, owner) != 1 ||
        !(system = rd_ptr(character, kCharacterProjectiles)) ||
        rd_ptr(rd_ptr(system, 0), 0x2c) != (unsigned char*)g_create_projectile ||
        !read_place(character, &room, place) || !room_frame(room, frame) || !rooms_invert(frame, inverse))
        return;
    for (int i = 0; i < 3; ++i)
        point[i] = at[i] + .015f * normal[i];
    rooms_point(inverse, point, point);
    room = room_after(room, place + 9, point, turn);
    if (!room) return;
    rooms_compose(turn, inverse, local);
    memcpy(local + 9, point, sizeof point);
    if (!matrix_ok(local)) return;
    *(void**)msg = g_base + kBoneMessageVtableRva;
    if (g_landing_time && rd_ptr(g_landing_time, 0) == g_base + kTimeVtableRva)
        rd(g_landing_time, msg + 0x11, 0x1c);
    strcpy_s((char*)msg + kCreateName, 28, "dummy_character_land");
    memcpy(msg + kCreateCount, &amount, 4);
    strcpy_s((char*)msg + kCreateBone, 12, "torso");
    msg[0x2f] = msg[0x50] = msg[0x5d] = 1;
    // Call the original directly, bypassing animation filtering and keeping
    // the landing independent of weapon physics and the Wounds switch.
    g_request = NULL;
    __try {
        g_gun_create(system, NULL, msg, owner, room, local + 9, local + 9, local, NULL);
        if (config_log())
            game_log("rag %p landing dust at %.2f %.2f %.2f", character, at[0], at[1], at[2]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_landing_failed = 1;
        game_log("physics landing effects unavailable, keeping animation cues");
    }
    g_request = save;
}

static void __fastcall gun_create(void* system, void* edx, void* message, unsigned owner, void* room,
                                  const float* from, const float* at, const float* axes, void* extra) {
    struct GunRequest q = {0}, *save = g_request;
    struct GunOwner* o = gun_lookup(owner);
    char name[32] = {0};
    if (physical_landing_cue(system, message, owner))
        return;
    g_request = NULL;
    if (g_weapon_enabled)
        g_gun_system = system;
    // Each animation emits two CreateProjectileToBone messages, which
    // need not have the ordinary CreateProjectile message's vtable.
    if (o && message && (g_weapon_enabled || (g_gun_finishing && (o->pursuit || o->draw > 0)))) {
        int swing;
        read_text((char*)message + kCreateName, name, sizeof name);
        // A late second contact can arrive after this actor drew a gun.
        swing = melee_type(name);
        if (swing && (swing != o->id || !melee_reaches(o))) {
            g_request = save;
            return;
        }
    }
    if (o && o->id > 0 && rd_ptr(message, 0) == g_base + kCreateMessageVtableRva) {
        if (!name[0])
            read_text((char*)message + kCreateName, name, sizeof name);
        if (g_weapon_enabled && o->death && o->ttl > 0 && g_drop_type[o->id] && !_stricmp(name, g_drop_type[o->id])) {
            q.owner = o;
            q.id = o->id;
            g_request = &q;
        } else if (!o->death && o->id >= 3 && !_strnicmp(name, "bullet_", 7)) {
            // A real shot, not the sound or casing. Pellets share one charge.
            // A falling shooter can still aim after the balance motors stop.
            int mask = ragdoll_reaction_aim(o->actor, q.deviation);
            int pair = o->id != weapon_single(o->id), side = 0, certain = !pair;
            // Drivers use the native firing tick, including ammunition.
            if (mask >= 0 && scripted_driver(o->actor))
                mask = -1;
            if (pair && from && (g_weapon_enabled || mask >= 0)) {
                float frame[12], point[3], right, left;
                if (room_frame(room, frame) && rd(from, point, sizeof point)) {
                    rooms_point(frame, point, point);
                    certain = gun_mounts(o->actor, o->hands);
                    right = gun_distance(point, o->hands[0]);
                    left = gun_distance(point, o->hands[1]);
                    side = left < right;
                    certain = certain && fminf(right, left) < .85f && fabsf(left - right) > .04f;
                }
            }
            if (mask >= 0) {
                unsigned number;
                int bit = 1 << side;
                struct GunTurn* t = g_gun_turn && g_gun_turn->owner == o ? g_gun_turn : NULL;
                if (gun_number(o->actor, &number) && number == owner &&
                    game_weapon_id(o->actor) == o->id && gun_arsenal(o->actor) == o->arsenal) {
                    if (t && !certain)
                        t->uncertain = 1;
                    if (!(mask & bit) || (mask != 3 && !certain)) {
                        if (t) {
                            if (t->blocked)
                                t->uncertain = 1;
                            t->blocked |= bit;
                        }
                        g_request = save;
                        return;
                    }
                    if (t)
                        t->fired |= bit;
                    q.owner = o;
                    q.aiming = 1;
                    g_request = &q;
                }
            }
            if (g_weapon_enabled && o->last_shot[side] != g_gun_frame + 1) {
                int n = gun_clip(o->arsenal, side);
                if (o->watchShot) {
                    float feet[3], player[3];
                    o->watchShot = 0;
                    if (gun_alive(o->actor, feet) && gun_alive(g_player, player))
                        game_log("weapon first ranged shot owner %u id %d distance %.2f", owner, o->id,
                                 hypotf(player[0] - feet[0], player[2] - feet[2]));
                }
                o->hadAmmo = 1;
                if (n >= 0 && n != o->clip[side])
                    o->ledger[side] = n;
                else if (o->ledger[side] > 0)
                    --o->ledger[side];
                o->clip[side] = n;
                o->last_shot[side] = g_gun_frame + 1;
            }
        }
    }
    __try {
        g_gun_create(system, edx, message, owner, room, from, at, axes, extra);
    } __finally {
        g_request = save;
    }
}

static int gun_has(void* a, int id) {
    unsigned char* pocket = g_pocket(a, NULL, id);
    return pocket && g_owned(pocket, NULL, id);
}

static int gun_spare(void* arsenal, int skip) {
    for (int id = 15; id >= 3; --id)
        if (weapon_single(id) != weapon_single(skip) && gun_has(arsenal, id) &&
            gun_reserve(arsenal, id) == 1 && g_definition(arsenal, NULL, id))
            return id;
    return 0;
}

/* Equip through the same transition the engine uses when replacing a loadout.
   The two weapon sets share a pocket, but each has its own live magazine. */
static int gun_equip(unsigned char* actor, int id) {
    unsigned char yes = 1;
    if (!wr(actor + kWeaponOff, &id, 4) || !wr(actor + kWeaponOff + 4, &id, 4) || !wr(actor + 0x2f5, &id, 4) ||
        !wr(actor + 0x2a8, &yes, 1))
        return 0;
    g_equip(actor, NULL);
    return game_weapon_id(actor) == id;
}

static int gun_switch(struct GunOwner* o, int hand, int skipSpare, int* replacement) {
    int pair = o->id != weapon_single(o->id), id = 0, saved = 0, reserve = 0;
    unsigned char* pocket = g_pocket(o->arsenal, NULL, o->id);
    if (!pocket || !gun_has(o->arsenal, o->id))
        return 0;
    if (pair) {
        id = weapon_single(o->id);
        saved = o->ledger[1 - hand];
        if (saved < 0 || !rd(pocket, &reserve, 4))
            return 0;
    } else if (!skipSpare)
        id = gun_spare(o->arsenal, o->id);
    if (!g_definition(o->arsenal, NULL, id))
        return 0;
    // Do not let the normal switch recycle the ejected rounds into the reserve.
    if (!gun_load_clip(o->arsenal, hand, 0))
        return 0;
    if (pair) {
        gun_load_clip(o->arsenal, 1 - hand, 0);
        g_give(pocket, NULL, id, 1);
    }
    g_give(pocket, NULL, o->id, 0);
    if (!pair && weapon_pair(o->id) && gun_has(o->arsenal, weapon_pair(o->id)))
        g_give(pocket, NULL, weapon_pair(o->id), 0);
    if (!gun_equip(o->actor, id))
        return 0;
    if (pair) {
        // A native swap may refill the selected gun from the shared pocket.
        // Restore the exact other magazine without charging the pocket twice.
        wr(pocket, &reserve, 4);
        gun_load_clip(o->arsenal, 0, saved);
    }
    *replacement = id;
    return 1;
}

/* The launcher can be holstered long before its round reaches a weapon.
   Only consume a projectile when its own database entry rules out both
   an impact explosion and a fuse. Expiring one also stops its animation
   and would discard any blast messages the engine has already queued. */
static int gun_explosive(void* shot) {
    const unsigned char* type = rd_ptr(shot, kShotTypeOff);
    unsigned char flags[2];
    if (!type || !rd(type + kTypeExplosionsOff, flags, sizeof flags))
        return -1;
    return flags[0] || flags[1];
}

/* During flight the projectile identifies the weapon even after a switch.
   Only a synchronous hit outside a flight uses the shooter's current gun. */
static int gun_disarming_round(void* shooter) {
    void* shot = g_gun_ray.shot;
    if (!g_gun_ray.inFlight)
        return config_disarm_weapon(game_weapon_id(shooter));
    if (!shot || gun_explosive(shot) != 0)
        return 0;
    unsigned char* type = rd_ptr(shot, kShotTypeOff);
    const struct GunRound* r = gun_round_slot(shot);
    int weapon = r && r->shot == shot && r->type == type ? r->weapon : gun_round_weapon(type);
    // A round restored from a save may have no launch record. Never
    // guess from the gun held now when the possible sources differ.
    if (weapon == kIngramRound)
        return config_disarm_weapon(8) && config_disarm_weapon(9);
    if (weapon == kStraightPellet)
        return config_disarm_weapon(6) && config_disarm_weapon(7) && config_disarm_weapon(11);
    return config_disarm_weapon(weapon);
}

static int gun_contacted(void* shot) {
    if (g_gun_count)
        for (int i = 0; i < WEAPON_SLOTS; ++i)
            if (g_gun_contacts[i] == shot)
                return 1;
    return 0;
}

// Both a shot-out gun and a holstered gun falling from a dead pursuer
// need a real level item, independent of the currently equipped weapon.
static int gun_create_item(struct GunRequest* q) {
    struct GunRequest* save = g_request;
    unsigned char message[0x60] = {0}, *system, *room = rd_ptr(q->owner->actor, kRoomOff);
    float frame[12], inverse[12], local[12];
    int amount = 1;
    system = g_gun_ray.shot ? rd_ptr(g_gun_ray.shot, kShotSystemOff) : g_gun_system;
    if (g_gun_count >= WEAPON_SLOTS || !system ||
        rd_ptr(rd_ptr(system, 0), 0x2c) != (unsigned char*)g_create_projectile ||
        !room_frame(room, frame) || !rooms_invert(frame, inverse))
        return 0;
    rooms_compose(inverse, q->pose, local);
    if (!matrix_ok(local))
        return 0;
    // CreateProjectile reads an inline name, count and the current time.
    // Its constructor defaults the trailing option to true.
    *(void**)message = g_base + kCreateMessageVtableRva;
    if (g_gun_ray.time)
        rd(g_gun_ray.time, message + 0x11, 0x1c);
    strcpy_s((char*)message + kCreateName, 28, g_drop_type[q->id]);
    memcpy(message + kCreateCount, &amount, 4);
    message[0x50] = 1;
    g_gun_system = system;
    g_request = q;
    __try {
        g_gun_create(system, NULL, message, q->owner->number, room, local + 9, local + 9, local, NULL);
    } __finally {
        g_request = save;
    }
    return q->created;
}

static int gun_close(const float feet[3], const float player[3], const float* hand) {
    if (!g_parse_actor || !g_send_pickup || !g_free_pickup || fabsf(feet[1] - player[1]) > 1.25f)
        return 0;
    return hypotf(feet[0] - player[0], feet[2] - player[2]) <= 3.f ||
           (hand && hypotf(hand[0] - feet[0], hand[2] - feet[2]) <= 1.25f &&
            hypotf(hand[0] - player[0], hand[2] - player[2]) <= 3.f);
}

static int gun_release(void* actor, int side) {
    struct GunOwner* o;
    struct GunRequest q = {0};
    float feet[3], player[3];
    int id, replacement = 0, closeDisarm, boss, driver;
    if (!g_weapon_enabled || !config_weapon_physics() || g_gun_count >= WEAPON_SLOTS || !(o = gun_record(actor)))
        return 0;
    // CharacterHit, barrel traces and wounded hands share this gate.
    // A native drop on death has its own path.
    boss = game_boss(actor);
    if (boss && !config_boss_disarm())
        return 0;
    id = weapon_single(o->id);
    if (!g_drop_type[id] || !gun_has(o->arsenal, o->id))
        return 0;
    gun_mounts(actor, o->hands);
    for (int h = 0; h < 2; ++h)
        if (gun_attached(o, h))
            memcpy(o->hands[h], o->mount[h] + 9, 12);
    q.owner = o;
    q.id = id;
    q.disarm = 1;
    if (id != o->id)
        q.side = side >= 0 ? side : weapon_hand(g_gun_ray.from, g_gun_ray.dir, o->hands[0], o->hands[1]);
    if (gun_attached(o, q.side))
        memcpy(q.pose, o->mount[q.side], 48);
    else if (!bone_matrix(actor, q.side ? "Hand-L" : "Gun", q.pose) && !character_place(actor, q.pose))
        return 0;
    memcpy(q.pose + 9, o->hands[q.side], 12);
    q.velocity[0] = g_gun_ray.dir[0] * 4.f;
    q.velocity[1] = 2.15f + g_gun_ray.dir[1] * 2.f;
    q.velocity[2] = g_gun_ray.dir[2] * 4.f;
    if (!gun_create_item(&q))
        return 0;
    // Remember close contact even if a stagger pushes the owner away.
    // A surviving pistol always stays in the hand.
    // Keep a boss in the scripted fight if a spare or pickup is available.
    driver = scripted_driver(actor) != 0;
    closeDisarm = !driver && !boss && id == o->id && gun_alive(actor, feet) && gun_alive(g_player, player) &&
                  gun_close(feet, player, q.pose + 9);
    if (!gun_switch(o, q.side, driver || closeDisarm, &replacement)) {
        g_expire(g_drop[q.created - 1].shot, NULL, 1);
        gun_forget(q.created - 1);
        return 0;
    }
    // Owner pickup runs independently of the search and melee logic.
    g_drop[q.created - 1].recover = !driver && !replacement && !closeDisarm;
    game_log("weapon disarm owner %u side %d remaining id %d", o->number, q.side, replacement);
    o = gun_record(actor);
    if (o && !replacement && !o->id) {
        gun_lost(o, id, boss ? kBossDisarmed : kDisarmed);
        if (closeDisarm) {
            o->closeDisarm = 1;
            o->delay = 0;
        }
    }
    if (o && replacement == id && !o->clip[0])
        o->hadAmmo = 1; // the other pistol survived, but it may be empty
    if (replacement && replacement != id)
        gun_queue_draw(o, replacement);
    return 1;
}

static int gun_detach(void* actor, int side, const char* reason) {
    int ok = 0;
    __try {
        ok = gun_release(actor, side);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        game_log("weapon disarm failed %p", actor);
    }
    if (ok) {
        game_log("weapon contact %p via %s", actor, reason);
        g_gun_ray.touched = 1;
    } else
        game_log("weapon hit %p id %d unable to detach, keeping native weapon", actor, game_weapon_id(actor));
    return ok;
}

/* Exact anatomical labels only. A coat, a belt or an unnamed hit mapped to
   the nearest arm for posing must never disarm the owner. */
static int gun_arm_bone(const char* bone) {
    for (int i = kUpArmR; i <= kHandL; ++i)
        if (!_stricmp(bone, kBoneName[i]))
            return i;
    return -1;
}

static void gun_arm_wound(void* actor, void* shooter, const char* bone, float damage) {
    int part = gun_arm_bone(bone), side = part >= kUpArmL, boss;
    struct GunOwner* o;
    if (part < 0 || !g_weapon_enabled || !config_enemy_reactions() || !(damage > 0) ||
        (g_gun_ray.shot && g_gun_ray.touched) || !gun_disarming_round(shooter) ||
        !(o = gun_record(actor)) ||
        o->id < 3 || o->id == 12 || o->id == 13 || o->draw > 0 ||
        (side && o->id == weapon_single(o->id)))
        return;
    boss = game_boss(actor);
    if (boss && !config_boss_disarm())
        return;
    /* A direct hand wound opens the grip. Only eligible shots to the
       same arm add up. A shoulder needs more damage than a forearm. */
    if (part != kHandR && part != kHandL) {
        if (o->bossGrip != boss) {
            gun_reset_grip_damage(o);
            o->bossGrip = boss;
        }
        if (o->gripWindow[side] <= 0) {
            o->gripLoss[side] = 0;
            o->gripWindow[side] = .12f;
        }
        o->gripLoss[side] += damage / (part == kLoArmR || part == kLoArmL ? 8.f : 12.f);
        if (o->gripLoss[side] < 1.f)
            return;
    }
    if (!g_gun_ray.shot) {
        /* Synchronous hits may have no flight segment. A short upward
           toss is safer than reusing the previous shooter's direction. */
        memset(g_gun_ray.dir, 0, sizeof g_gun_ray.dir);
    }
    gun_detach(actor, side, bone);
}

static int gun_trace_hands(struct GunOwner* o, const float from[3], const float dir[3], float* range, int resolve) {
    int h, side = -1, id = weapon_single(o->id);
    for (h = 0; h <= (id != o->id); ++h) {
        float m[12], entry;
        if (gun_attached(o, h))
            memcpy(m, o->mount[h], 48);
        else if (!resolve || !bone_matrix(o->actor, h ? "Hand-L" : "Gun", m))
            continue;
        entry = weapon_held(id, m, from, dir, *range);
        if (entry >= 0 && (side < 0 || entry < *range)) {
            *range = entry;
            side = h;
        }
    }
    return side;
}

static int gun_hit(void* actor, void* shooter, const char* bone) {
    int native = !_stricmp(bone, "Gun"), side = -1;
    struct GunOwner* o;
    if (g_gun_ray.shot) {
        g_gun_ray.body = 1;
        if (gun_contacted(g_gun_ray.shot) && gun_explosive(g_gun_ray.shot) > 0) {
            g_gun_ray.touched = 1;
            return native;
        }
    }
    /* The grip overlaps the hand. For a named wound the game determines
       damage first, then gun_arm_wound considers its effect on the grip. */
    if (gun_arm_bone(bone) >= 0 && (config_enemy_reactions() || game_boss(actor)))
        return 0;
    if ((g_gun_ray.shot && g_gun_ray.touched) || shooter == actor || !gun_enemy(actor) ||
        (!native && (!g_player || shooter != g_player)) || !(o = gun_record(actor)) || !g_drop_type[o->id])
        return 0;
    // A hit on the weapon alone still deals no damage. Pass all body
    // hits from other weapons through to the normal damage handler.
    if (!gun_disarming_round(shooter))
        return native;
    if (!g_gun_ray.shot) {
        float target[3], length;
        int k;
        // The sniper's immediate hit can arrive outside a projectile update.
        if (shooter != g_player || !game_aim_ray(g_gun_ray.from, g_gun_ray.dir)) {
            if (!native)
                return 0;
            if (!game_bone_point(shooter, "Gun", g_gun_ray.from) || !game_bone_point(actor, "Gun", target))
                return 0;
            length = gun_distance(target, g_gun_ray.from);
            if (length < .001f)
                return 0;
            for (k = 0; k < 3; k++)
                g_gun_ray.dir[k] = (target[k] - g_gun_ray.from[k]) / length;
        }
    }
    if (!native || o->id != weapon_single(o->id)) {
        float target[3], range = 0;
        int k;
        // The engine often labels a hit on the grip Hand-R or LoArm-R.
        // Stop at the reported body part. A gun behind it cannot shield it.
        if (game_bone_point(actor, bone, target)) {
            for (k = 0; k < 3; ++k)
                range += (target[k] - g_gun_ray.from[k]) * g_gun_ray.dir[k];
            range += .065f;
            side = gun_trace_hands(o, g_gun_ray.from, g_gun_ray.dir, &range, 1);
        }
        if (!native && side < 0)
            return 0;
    }
    // A confirmed weapon hit never contributes damage or a later death impulse.
    return gun_detach(actor, side, bone) || native;
}

static void gun_ray_begin(void* projectile, void* time, int valid, const float from[3], const float dir[3]) {
    g_gun_ray.inFlight = 1;
    g_gun_ray.shot = valid ? projectile : NULL;
    g_gun_ray.time = time;
    g_gun_ray.touched = 0;
    g_gun_ray.body = 0;
    if (valid) {
        memcpy(g_gun_ray.from, from, 12);
        memcpy(g_gun_ray.dir, dir, 12);
    }
}

static void gun_ray_end(void* projectile, const float from[3], const float to[3], int by_player) {
    int i, slot = -1, side = -1;
    struct GunOwner* hit = NULL;
    float end[3], dir[3], range;
    if (g_gun_ray.touched || !g_gun_ray.shot || (!g_gun_count && !by_player))
        return;
    if (gun_contacted(projectile))
        return;
    range = gun_distance(from, to);
    if (range < .00001f)
        return;
    memcpy(end, to, 12);
    if (by_player && !g_gun_ray.body && gun_disarming_round(NULL)) {
        for (i = 0; i < 3; ++i)
            dir[i] = (to[i] - from[i]) / range;
        // A bullet can cross the muzzle without ever hitting a character.
        // Only use fresh mounts and the segment the engine actually travelled.
        for (i = 0; i < kMen; ++i) {
            struct GunOwner* o = &g_gun_owner[i];
            float t = range;
            int h;
            unsigned number;
            if (!o->actor || o->death || o->id < 3 || (!gun_attached(o, 0) && !gun_attached(o, 1)))
                continue;
            h = gun_trace_hands(o, from, dir, &t, 0);
            if (h < 0 || !gun_number(o->actor, &number) || number != o->number ||
                gun_arsenal(o->actor) != o->arsenal || game_weapon_id(o->actor) != o->id || game_is_dead(o->actor))
                continue;
            range = t;
            side = h;
            hit = o;
        }
        if (hit)
            for (i = 0; i < 3; ++i)
                end[i] = from[i] + dir[i] * range;
    }
    if (g_gun_count)
        slot = weapon_strike(from, end, 4.7f);
    if (slot >= 0) {
        struct GunDrop* d = &g_drop[slot];
        float pose[12];
        g_gun_contacts[slot] = projectile;
        if (weapon_pose(slot, pose)) {
            memcpy(d->hitAt, pose + 9, 12);
            d->checkMotion = d->age + .22f;
        }
        game_log("weapon impulse slot %d shot %p player %d", slot, projectile, by_player);
    } else if (hit && gun_detach(hit->actor, side, "barrel") && gun_explosive(projectile) == 0)
        g_expire(projectile, NULL, 1);
}

static int gun_move_model(struct GunDrop* d, float m[12]) {
    float last[12], frame[12], back[12], pose[12], turn[12], dest[3];
    unsigned char *room = rd_ptr(d->shot, kShotRoomOff), *next;
    if (!rd(d->shot + kShotAxesOff, last, sizeof last) || !room_frame(room, frame) || !rooms_invert(frame, back))
        return 0;
    rooms_compose(back, m, pose);
    // At high frame rates the same Jolt pose may be presented several
    // times. Compare against the actual game object in its current room
    // so moving, rotating or picking up a resting gun still works.
    if (!d->fresh && !memcmp(last, pose, sizeof last) && matrix_ok(pose) && room_holds(room, pose + 9))
        return 1;
    memcpy(dest, pose + 9, 12);
    next = room_after(room, last + 9, dest, turn);
    if (!next)
        return 0;
    if (next != room)
        rooms_compose(turn, pose, pose);
    if (!matrix_ok(pose))
        return 0;
    g_set_place(d->shot + 0x3d, NULL, next, dest, pose);
    g_refresh(d->shot + 0x3d, NULL);
    return 1;
}

// Use the game's immediate message path (also used by its save-game UI).
// The only inputs here are fixed stock sound names and localization keys.
// Inventory is already credited, so never replay the level item's ammo grant.
static int gun_notice(const char* text) {
    unsigned sender[2] = {0xffffffffu, 0xffffffffu};
    void* message = NULL;
    int ok = 0;
    if (!g_parse_pickup || !g_send_pickup || !g_free_pickup)
        return 0;
    __try {
        message = g_parse_pickup(text, "MaxDynamics");
        if (message) {
            __try {
                g_send_pickup(message, sender, NULL, NULL);
                ok = 1;
            } __finally {
                g_free_pickup(message, NULL);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    return ok;
}

static void gun_feedback(int id, int full) {
    static const char* const names[] = {NULL,          NULL,          NULL,           "BERETTA",
                                        "BERETTADUAL", "DESERTEAGLE", "SAWEDSHOTGUN", "PUMPSHOTGUN",
                                        "INGRAM",      "INGRAMDUAL",  "COLTCOMMANDO", "JACKHAMMER",
                                        "MOLOTOV",     "GRENADE",     "M79",          "SNIPER"};
    const char* key;
    char text[128];
    int sound, hud;
    if (id < 3 || id > 15 || (full && g_full_cooldown > 0))
        return;
    if (full)
        g_full_cooldown = 1.0f;
    key = full && (id == 6 || id == 7) ? "SHOTGUN" : names[full ? weapon_single(id) : id];
    sound = gun_notice(full ? "MaxPayne_GameMode->A_PlaySound( level_items, pickup_ammo_full );"
                       : (id == 7 || id == 10 || id == 11 || id >= 14)
                           ? "MaxPayne_GameMode->A_PlaySound( level_items, pickup_rifle );"
                           : "MaxPayne_GameMode->A_PlaySound( level_items, pickup_handgun );");
    sprintf_s(text, sizeof text, "MaxPayne_HUDMode->MPHM_Print( \"HUDPRINT_PICKUP_%s%s\" );", key,
              full ? "_AMMO_FULL" : "");
    hud = gun_notice(text);
    game_log("weapon feedback id %d full %d sound %d hud %d", id, full, sound, hud);
}

// Each physical item represents one loaded firearm, even for paired guns.
static int gun_single_firearm(int id) {
    return id >= 3 && id <= 15 && id != 12 && id != 13 && id == weapon_single(id);
}

static int gun_can_carry(int id, int rounds) {
    return gun_single_firearm(id) && rounds > 0 && rounds <= 512;
}

// Give the gun and equip it in the same tick as the ranged combat command.
// The game's weapon selector can see any gun in the arsenal immediately.
static int gun_draw_pickup(void* actor, int id, int rounds) {
    void* a = gun_arsenal(actor);
    unsigned char *p, infinite;
    int spare, dual = weapon_pair(id), grant, hand, selected;
    if (!a || !gun_can_carry(id, rounds) || !(p = g_pocket(a, NULL, id)) ||
        !rd(p, &spare, 4) || spare < 0 || !rd(p + kInfiniteAmmo, &infinite, 1) || infinite > 1)
        return 0;
    hand = dual && gun_has(a, id);
    selected = hand ? dual : id;
    if (!g_definition(a, NULL, selected))
        return 0;
    grant = !gun_has(a, selected);
    if (grant)
        g_give(p, NULL, selected, 1);
    if (!gun_has(a, selected) || !gun_equip(actor, selected)) {
        if (grant)
            g_give(p, NULL, selected, 0);
        return 0;
    }
    if (hand) {
        // Equip may fill both guns from the shared pocket. Only the
        // holstered pistol draws on it. The drop brings its own clip.
        int first = gun_clip(a, 0);
        if (first < 0)
            return 0;
        if (!infinite) {
            if (first > spare)
                first = spare;
            spare -= first;
        }
        if (!first)
            hand = 0; // keep the only loaded pistol in the firing hand
        if (!gun_load_clip(a, 1 - hand, first))
            return 0;
    }
    return wr(p, &spare, 4) && gun_load_clip(a, hand, rounds);
}

/* Return rounds once. The normal level item scripts grant fixed ammunition
   even for empty clips, so they must not be replayed after this transfer. */
static int gun_receive(struct GunDrop* d, void* actor) {
    unsigned char *a = gun_arsenal(actor), *p;
    int id = d->id, dual = weapon_pair(id), newGun, pair, spare, limit, active, rounds, used = 0;
    if (d->retired || !a || !(p = g_pocket(a, NULL, id)))
        return 0;
    active = game_weapon_id(actor);
    if (actor != g_player) {
        unsigned receiver = 0;
        if (gun_can_carry(id, d->ammo)) {
            if (!gun_draw_pickup(actor, id, d->ammo))
                return 0;
        } else {
            // Only the original owner can recover an empty gun. Keep
            // the magazine the native equip loaded from his own reserve.
            if (active || d->ammo || d->actor != actor || !d->recover || !gun_single_firearm(id) ||
                gun_reserve(a, id) != 1 ||
                !g_definition(a, NULL, id))
                return 0;
            int grant = !gun_has(a, id);
            if (grant)
                g_give(p, NULL, id, 1);
            if (!gun_has(a, id) || !gun_equip(actor, id)) {
                if (grant)
                    g_give(p, NULL, id, 0);
                return 0;
            }
        }
        gun_number(actor, &receiver);
        game_log("weapon pickup %s id %d magazine %d owner %u receiver %u after %.3f game seconds active %d clip %d",
                 actor == d->actor ? "owner" : "enemy", id, d->ammo, d->number, receiver, d->age,
                 game_weapon_id(actor), gun_clip(a, 0));
        return 1;
    }
    if (!rd(p, &spare, 4) || !rd(p + 8, &limit, 4) || spare < 0 || limit < 0 || limit > 100000)
        return 0;
    newGun = !gun_has(a, id);
    pair = !newGun && dual && !gun_has(a, dual);
    if (weapon_single(active) == id) {
        int first = gun_clip(a, 0), second = active == dual ? gun_clip(a, 1) : 0;
        if (first < 0 || second < 0)
            return 0;
        used = first + second;
    }
    rounds = d->ammo;
    {
        int freeRounds = limit - spare - used;
        if (rounds > freeRounds)
            rounds = freeRounds > 0 ? freeRounds : 0;
        // Full ammunition must not prevent collecting a missing weapon
        // (including the second pistol). An empty duplicate stays in play.
        if (!rounds && !newGun && !pair) {
            if (!d->blocked && freeRounds <= 0)
                gun_feedback(id, 1);
            if (!d->blocked)
                game_log("weapon pickup blocked id %d magazine %d reserve %d loaded %d limit %d", id, d->ammo,
                         spare, used, limit);
            d->blocked = 1;
            return 0;
        }
    }
    if (newGun)
        g_give(p, NULL, id, 1);
    if (pair)
        g_give(p, NULL, dual, 1);
    if (!gun_has(a, pair ? dual : id))
        return 0;
    if (!active) {
        if (!gun_equip(actor, pair ? dual : id) || !wr(p, &spare, 4) || !gun_load_clip(a, pair, rounds))
            return 0;
    } else if (rounds) {
        spare += rounds;
        if (!wr(p, &spare, 4))
            return 0;
    }
    {
        int now = 0;
        if (!rd(p, &now, 4) || now != spare || (!active && gun_clip(a, pair ? 1 : 0) != rounds)) {
            game_log("weapon inventory unconfirmed id %d expected %d got %d", id, spare, now);
            return 0;
        }
        game_log("weapon inventory verified id %d reserve %d active %d", pair ? dual : id, now,
                 game_weapon_id(actor));
        gun_feedback(pair ? dual : id, 0);
    }
    {
        unsigned receiver = 0;
        gun_number(actor, &receiver);
        game_log("weapon pickup player id %d magazine %d taken %d owner %u receiver %u after %.3f game seconds",
                 id, d->ammo, rounds, d->number, receiver, d->age);
    }
    return 1;
}

// Avoid overlapping forced forward rolls. Other runners keep approaching
// their own items and can roll once the first actor has blended out.
static int gun_roll_busy(const struct GunOwner* o) {
    for (int i = 0; i < kMen; ++i) {
        const struct GunOwner* other = &g_gun_owner[i];
        if (other != o && other->actor && !other->death && g_gun_frame - other->seen <= 2 &&
            (other->motion == kGunRoll || other->rollTail > 0))
            return 1;
    }
    return 0;
}

// Commit once, on a straight final stretch. The weapon must have landed
// even when the runner is its original owner and could catch it in flight.
static int gun_start_roll(int slot, struct GunOwner* o, const float player[3], const float dir[3],
                          const float back[12], const float place[12], float step, float dt) {
    struct GunDrop* d = &g_drop[slot];
    float pose[12], end[3], local[3], turn[12], dx, dz, distance, reach;
    if (o->roll.serial || o->motion != 2 || o->speed < 2.f || d->runner != o || !d->serial ||
        o->playing[0] % 70 != 2 || o->playing[1] % 70 != 2 || (o->roll.retry -= dt) > 0 ||
        !weapon_pose(slot, pose))
        return 0;
    dx = pose[9] - o->start[0];
    dz = pose[11] - o->start[2];
    distance = hypotf(dx, dz);
    if (distance < 1.9f || distance > 3.55f || dx * dir[0] + dz * dir[2] < .998f * distance)
        return 0;
    o->roll.retry = .10f;
    if (gun_roll_busy(o) || !weapon_grounded(slot) || !weapon_accessible(slot, o->start) || game_boss(o->actor))
        return 0;
    end[0] = pose[9];
    end[1] = o->start[1] + kStands;
    end[2] = pose[11];
    rooms_point(back, end, local);
    end[1] = o->start[1];
    if (room_after(o->startRoom, place + 9, local, turn) != o->startRoom || !room_holds(o->startRoom, local) ||
        !weapon_roll_clear(slot, model_of(o->skeleton), o->start, end, player, 1))
        return 0;
    o->roll.serial = d->serial;
    o->roll.room = o->startRoom;
    o->roll.remaining = distance - step - .30f;
    // Skip part of the wind-up on short runs so the hands reach the
    // pickup radius near the end of the tumble, around frame 31 at 30 Hz.
    reach = distance - step - .72f;
    o->roll.speed = fminf(4.65f, reach / .30f);
    o->roll.clipStart = fminf(.69f, 1.03f - reach / o->roll.speed);
    return 1;
}

// Keep the initial heading. A bounced or replaced gun cannot redirect a
// roll, and a door or another character can still interrupt it mid-step.
static float gun_roll_step(int slot, struct GunOwner* o, const float player[3], float dt, float dir[3]) {
    float pose[12], next[3], dx, dz, ahead, step;
    if (o->roll.room != o->startRoom || o->roll.serial != g_drop[slot].serial ||
        o->playing[0] % 70 != kGunRoll || o->playing[1] % 70 != kGunRoll ||
        !weapon_pose(slot, pose))
        return 0;
    dir[0] = sinf(o->heading);
    dir[1] = 0;
    dir[2] = cosf(o->heading);
    dx = pose[9] - o->start[0];
    dz = pose[11] - o->start[2];
    // A small bounce can briefly exceed weapon_grounded's speed limit.
    // Bound displacement from the original landing spot instead.
    ahead = dx * dir[0] + dz * dir[2] - .30f;
    if (fabsf(dx * dir[2] - dz * dir[0]) > .35f || fabsf(ahead - o->roll.remaining) > .45f ||
        fabsf(pose[10] - o->start[1]) > .35f)
        return 0;
    step = fminf(o->roll.speed * dt, fminf(o->roll.remaining, ahead));
    if (step <= 0)
        return 0;
    next[0] = o->start[0] + step * dir[0];
    next[1] = o->start[1];
    next[2] = o->start[2] + step * dir[2];
    if (!weapon_roll_clear(slot, model_of(o->skeleton), o->start, next, player, 0))
        return 0;
    o->roll.remaining -= step;
    return step;
}

// The combat AI turns back to Max every tick. Keep a heading in world space
// for the short recovery run and turn in place before taking the first step.
static int gun_run(int slot, struct GunOwner* o, const float feet[3], const float player[3], float dt,
                   int retreat) {
    unsigned char* room;
    float dir[3], frame[12], back[12], place[12], world[12], local[12], turn[12];
    float yaw, angle, step, c, s, drift, correction, limit, speed;
    int motion;
    if (!o->ticked || !g_set_place || !g_refresh || !read_place(o->actor, &room, place) || room != o->startRoom ||
        !room_frame(room, frame) || !rooms_invert(frame, back))
        return 0;
    // Sample the start of this actor's own simulation step. Never pull him
    // back to a position saved before a skipped tick or a collision.
    dt = fminf(dt, .04f);
    limit = 9.f * dt;
    drift = gun_distance(o->start, feet);
    if (drift > fminf(.12f, .01f + 4.5f * dt) || fabsf(feet[1] - o->start[1]) > .055f) {
        if (config_log() && o->diagnostics++ < 12)
            game_log("weapon step yielded owner %u native %.3f dt %.4f dy %.3f motion %d tail %.3f",
                     o->number, drift, dt, feet[1] - o->start[1], o->motion, o->rootTail);
        return 0;
    }
    rooms_compose(frame, place, world);
    // On interruption the AI is already facing Max again. Keep the
    // runner's heading for one tick if he still pursues the same gun.
    yaw = o->motion || (!retreat && o->roll.serial && o->roll.serial == g_drop[slot].serial &&
                        o->roll.room == room && o->roll.resumeFrame == g_gun_frame)
              ? o->heading : atan2f(world[6], world[8]);
    if (o->motion == kGunRoll) {
        if (retreat)
            return 0;
        step = gun_roll_step(slot, o, player, dt, dir);
        if (step <= 0) {
            o->roll.resumeFrame = g_gun_frame + 1;
            return 0;
        }
        motion = kGunRoll;
    } else {
        if (!weapon_route(slot, o->start, player, retreat, dir))
            return 0;
        angle = atan2f(dir[0], dir[2]) - yaw;
        angle = atan2f(sinf(angle), cosf(angle));
        // Let a runner correct a small error without alternating between a
        // stationary turn and a run when the gun bounces or rolls sideways.
        motion = fabsf(angle) > limit + (o->motion == 2 ? .14f : 0) ? (angle < 0 ? 10 : 11) : 2;
        yaw += fmaxf(-limit, fminf(limit, angle));
        // The animation selector runs before steering. Wait for the
        // legs to leave the turn before applying a forward step.
        speed = motion == 2 && o->playing[1] % 70 == 2 ? (o->wounded ? 2.53f : 3.f) : 0;
        o->speed = fminf(speed, (o->motion == 2 ? o->speed : 0) + dt * 15.f);
        step = dt * o->speed;
        if (!retreat && fabsf(angle) <= limit && gun_start_roll(slot, o, player, dir, back, place, step, dt))
            motion = kGunRoll;
    }
    c = cosf(yaw);
    s = sinf(yaw);
    world[0] = world[8] = c;
    world[2] = -s;
    world[6] = s;
    world[1] = world[3] = world[5] = world[7] = 0;
    world[4] = 1;
    world[9] = o->start[0] + step * dir[0];
    world[11] = o->start[2] + step * dir[2];
    correction = hypotf(world[9] - feet[0], world[11] - feet[2]);
    if (o->motion == kGunRoll) {
        if (correction > .22f)
            return 0;
    } else if (correction > .14f) {
        float factor = .14f / correction;
        world[9] = feet[0] + (world[9] - feet[0]) * factor;
        world[11] = feet[2] + (world[11] - feet[2]) * factor;
    }
    rooms_compose(back, world, local);
    if (room_after(room, place + 9, local + 9, turn) != room || !room_holds(room, local + 9) ||
        !set_place(o->actor, room, local + 9, local))
        return 0;
    o->heading = yaw;
    if (config_log() && o->diagnostics < 12) {
        float screen[12], actual[3];
        void* top = model_of(o->skeleton);
        float shown =
            top && game_placement(top, screen) ? hypotf(screen[9] - world[9], screen[11] - world[11]) : -1;
        float applied = gun_alive(o->actor, actual) ? gun_distance(o->start, actual) : -1;
        if (applied > .13f || shown > .25f || (motion == 2 && o->motion != 2)) {
            ++o->diagnostics;
            game_log("weapon step owner %u wounded %d dt %.4f native %.3f step %.3f actual %.3f drawGap %.3f",
                     o->number, o->wounded, dt, drift, step, applied, shown);
        }
    }
    if (motion != o->motion && config_log())
        game_log("weapon run owner %u slot %d motion %d retreat %d yaw %.2f", o->number, slot, motion, retreat,
                 yaw);
    return motion;
}

static int gun_owner_drop(const struct GunDrop* d, const struct GunOwner* o) {
    return d->recover && d->actor == o->actor && d->number == o->number && d->arsenal == o->arsenal &&
           d->skeleton == o->skeleton;
}

// Do not treat a reload, a temporarily empty hand or a missing inventory
// as a reason to interrupt the character's current action.
static int gun_empty(const struct GunOwner* o) {
    return gun_clip(o->arsenal, 0) == 0 &&
           (o->id == weapon_single(o->id) || gun_clip(o->arsenal, 1) == 0) &&
           gun_reserve(o->arsenal, o->id) == 0;
}

static void gun_end_search(struct GunOwner* o) {
    memset(&o->roll, 0, sizeof o->roll);
    o->reachPhase = 0;
    o->reachElapsed = o->reachWait = 0;
    o->empty = o->noGun = o->delay = o->search = o->retry = 0;
    o->lostWeapon = o->disarmed = o->closeDisarm = o->goal = o->avoid = o->motion = 0;
    if (!o->playing[0] && !o->playing[1])
        o->unarmedAnims = NULL;
}

static void gun_check_ammo(struct GunOwner* o, float dt) {
    if (o->clip[0] || (weapon_single(o->id) != o->id && o->clip[1]) ||
        game_weapon_id(o->actor) != o->id || gun_arsenal(o->actor) != o->arsenal || !gun_empty(o)) {
        if (o->lostWeapon)
            gun_end_search(o);
        o->empty = 0;
        return;
    }
    if (o->lostWeapon || ragdoll_downed(o->actor) || gun_reacting(o->actor))
        return;
    // Let the last shot finish and give the AI time to select its own spare.
    o->empty += dt;
    if (o->empty >= .4f)
        gun_lost(o, o->id, kEmptyGun);
}

// Keep this choice independent of the game's random stream.
static int gun_melee_id(void* arsenal) {
    static unsigned state;
    if (gun_has(arsenal, kBat))
        return kBat;
    if (gun_has(arsenal, kPipe))
        return kPipe;
    if (!state)
        state = GetTickCount() | 1u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (state & 1) ? kBat : kPipe;
}

// Use the same actor-local "this" binding as the skin's OnInit messages.
// The sender alone does not select a recipient. A null destination would
// broadcast the message. Verify both parts of the resolved ID before dispatch.
static void* actor_message(void* actor, unsigned expected, const char* text, unsigned sender[2]) {
    unsigned number, type;
    unsigned char *message, *dest;
    if (!g_parse_actor || !g_send_pickup || !g_free_pickup ||
        !rd((unsigned char*)actor + kIdOff, sender, 2 * sizeof *sender) || sender[0] != expected)
        return NULL;
    message = g_parse_actor(text, (unsigned char*)actor + kActorNames, "MaxDynamics");
    if (!message)
        return NULL;
    dest = rd_ptr(message, 8);
    if (dest && rd(dest, &type, 4) && type == sender[1] &&
        rd(message + 12, &number, 4) && number == sender[0])
        return message;
    g_free_pickup(message, NULL);
    return NULL;
}

static void* gun_combat_message(const struct GunOwner* o, const char* text, unsigned sender[2]) {
    return actor_message(o->actor, o->number, text, sender);
}

static int gun_melee(struct GunOwner* o) {
    unsigned sender[2];
    unsigned char *message, *pocket, yes = 1, infinite;
    int id = gun_melee_id(o->arsenal), owned, ok = 0, reached = o->reachPhase == kReaching;
    if (!g_definition(o->arsenal, NULL, id) || !(pocket = g_pocket(o->arsenal, NULL, id)) ||
        !rd(pocket + kInfiniteAmmo, &infinite, 1))
        return 0;
    message = gun_combat_message(o, "this->C_SetStateMachine( MeleeCombat );", sender);
    if (!message)
        return 0;
    __try {
        owned = gun_has(o->arsenal, id);
        if (!owned)
            g_give(pocket, NULL, id, 1);
        if (!gun_has(o->arsenal, id) || !wr(pocket + kInfiniteAmmo, &yes, 1) || !gun_equip(o->actor, id)) {
            wr(pocket + kInfiniteAmmo, &infinite, 1);
            if (!owned)
                g_give(pocket, NULL, id, 0);
            __leave;
        }
        // MeleeCombat supplies navigation and both stock attack animations.
        // Their frame events already generate the hits.
        g_send_pickup(message, sender, NULL, NULL);
        ok = 1;
    } __finally {
        g_free_pickup(message, NULL);
    }
    if (ok) {
        game_log("weapon melee owner %u lost %d equipped %s reach %.3f", o->number, o->lostWeapon,
                 id == kPipe ? "leadpipe" : "baseballbat", o->reachElapsed);
        gun_end_search(o);
        o = gun_record(o->actor);
        gun_queue_draw(o, id);
        if (reached && o && o->id == id) {
            o->reachPhase = kDrawMelee;
            o->unarmedAnims = rd_ptr(o->actor, kAnimsOff);
            g_unarmed = 1;
        }
        // A disarmed boss gets only the fallback melee command. A later
        // scripted weapon change must never select a generic ranged AI.
        if (o && o->id == id) {
            o->pursuit = !game_boss(o->actor);
            o->pendingMelee = 0;
            if (!o->pursuit)
                for (int i = 0; i < WEAPON_SLOTS; ++i)
                    if (gun_owner_drop(&g_drop[i], o))
                        g_drop[i].recover = 0;
            if (!o->melee.id) {
                o->melee.id = id;
                o->melee.owned = owned;
                o->melee.infinite = infinite;
            }
        }
    }
    return ok;
}

// Do not put an item into the visible hand until it has reached the
// jacket. Only count game time after the actual playback callback.
static int gun_prepare_melee(struct GunOwner* o, float dt) {
    if (!o->id && o->unarmedAnims && g_play) {
        if (!o->reachPhase) {
            o->reachPhase = kReachRequested;
            o->goal = 0;
            return 1;
        }
        if (o->reachPhase == kReachRequested || o->reachStart == g_gun_frame)
            return 1;
        o->reachElapsed += dt;
        if (o->reachElapsed < kReachDuration)
            return 1;
    }
    return gun_melee(o);
}

static int gun_stalled(struct GunOwner* o, float distance, float dt) {
    // The gun can keep flying away throughout the turn. Measure progress
    // from the largest separation since the last successful step.
    o->approach = fmaxf(o->approach, distance);
    if (distance < o->approach - .12f) {
        o->approach = distance;
        o->timeout = 0;
    }
    o->timeout += dt;
    return o->timeout >= 1.5f;
}

// Another enemy may scavenge a loose gun, but must not take over a
// pursuit just because its owner flinched or is still turning around.
static int gun_claimed(struct GunDrop* d, int slot) {
    struct GunOwner* owner = d->recover ? gun_lookup(d->number) : NULL;
    return owner && owner->lostWeapon && gun_owner_drop(d, owner) && g_gun_frame - owner->seen <= 3 &&
           owner->avoid != slot + 1 &&
           (d->age < 1.15f || (owner->goal == slot + 1 && (owner->motion || owner->hurt > 0)));
}

static int chase_draw(struct GunOwner* o);

// Only real enemy drops enter g_drop. Reevaluate nearby alternatives at
// intervals, but check a moving target and its reservation on every frame.
static int gun_seek(struct GunOwner* o, const float player[3], float dt) {
    unsigned number;
    float feet[3], pose[12], best = 100, distance = 0;
    int i, goal = 0, fallback = -1, scan, nearby = 0;
    if (g_gun_frame - o->seen > 3 || !gun_number(o->actor, &number) || number != o->number ||
        !gun_enemy(o->actor) || gun_arsenal(o->actor) != o->arsenal || skeleton_of(o->actor) != o->skeleton ||
        !gun_alive(o->actor, feet) || game_weapon_id(o->actor) != o->id)
        return 0;
    if (o->disarmed == kDisarmed && !o->closeDisarm && gun_close(feet, player, NULL)) {
        o->closeDisarm = 1;
        o->delay = 0;
        o->goal = 0;
        for (i = 0; i < WEAPON_SLOTS; ++i)
            if (gun_owner_drop(&g_drop[i], o))
                g_drop[i].recover = 0;
        game_log("weapon close disarm owner %u cancelled search", number);
    }
    if (ragdoll_downed(o->actor) || gun_reacting(o->actor) || o->busy || (o->delay -= dt) > 0 || o->hurt > 0) {
        if (o->reachPhase == kReaching)
            o->reachPhase = kReachRequested;
        return 0;
    }
    if (!o->ticked)
        return o->motion == kGunRoll ? 0 : o->motion;
    // Physics can suspend the native tracks again during the handoff.
    if (o->reachWait > 0 && o->reachStart != g_gun_frame)
        o->reachWait -= dt;
    // Retry a failed command without running back to the dropped gun.
    if (o->closeDisarm || o->reachPhase) {
        if (!gun_prepare_melee(o, dt)) {
            o->reachPhase = 0;
            int spare = gun_spare(o->arsenal, o->id);
            if (spare && gun_equip(o->actor, spare))
                gun_queue_draw(gun_record(o->actor), spare);
            else
                o->delay = .35f;
        }
        return 0;
    }
    if ((o->retry -= dt) <= 0)
        o->avoid = 0;
    scan = (o->search -= dt) <= 0;
    if (scan) {
        if (o->stowedId && chase_draw(o)) {
            struct GunOwner* armed = gun_record(o->actor);
            if (armed) {
                gun_end_search(armed);
                gun_queue_draw(armed, armed->id);
            }
            return 0;
        }
        int spare = gun_spare(o->arsenal, o->id);
        if (spare) {
            if (gun_equip(o->actor, spare))
                gun_queue_draw(gun_record(o->actor), spare);
            else
                o->delay = .5f;
            return 0;
        }
    }
    for (i = 0; i < WEAPON_SLOTS; ++i) {
        struct GunDrop* d = &g_drop[i];
        float dist, score;
        int own = gun_owner_drop(d, o);
        if (d->shot && !gun_single_firearm(d->id))
            continue;
        if (own) {
            if (!d->retired && !d->ammo && gun_reserve(o->arsenal, d->id) != 1)
                continue;
            fallback = i;
        }
        if (!d->shot || d->runner || weapon_gripped(i) || i + 1 == o->avoid || (!own && !scan && o->goal != i + 1) ||
            !gun_valid(d) || rd_ptr(d->shot, kShotRoomOff) != rd_ptr(o->actor, kRoomOff) || !weapon_pose(i, pose))
            continue;
        dist = gun_distance(feet, pose + 9);
        score = dist - (o->goal == i + 1 ? .55f : 0) - (own ? .35f : 0);
        if (dist > 8.f || score >= best)
            continue;
        nearby = 1;
        if (!own && (!d->ammo || gun_claimed(d, i) ||
                     (!(o->motion == kGunRoll && o->roll.serial == d->serial) && !weapon_grounded(i)) ||
                     !g_definition(o->arsenal, NULL, d->id) || (scan && !weapon_accessible(i, feet))))
            continue;
        goal = i + 1;
        best = score;
        distance = dist;
    }
    if (scan && !goal && config_log() && o->waits < 25 && (o->waits++ % 6) == 0) {
        game_log("weapon search owner %u wounded %d xyz %.2f %.2f %.2f drops %d", number, o->wounded, feet[0],
                 feet[1], feet[2], g_gun_count);
        for (i = 0; i < WEAPON_SLOTS; i++) {
            struct GunDrop* d = &g_drop[i];
            if (d->shot && gun_valid(d) && weapon_pose(i, pose) && gun_distance(feet, pose + 9) <= 10.f)
                game_log("weapon nearby slot %d dist %.2f ammo %d sameRoom %d ground %d path %d taken %d", i,
                         gun_distance(feet, pose + 9), d->ammo,
                         rd_ptr(d->shot, kShotRoomOff) == rd_ptr(o->actor, kRoomOff), weapon_grounded(i),
                         weapon_accessible(i, feet), d->runner != NULL || gun_claimed(d, i));
        }
    }
    if (scan)
        o->search = .18f;
    if (goal != o->goal) {
        o->goal = goal;
        o->approach = distance;
        o->timeout = 0;
        if (goal)
            game_log("weapon seek owner %u slot %d from %u id %d distance %.2f", number, goal - 1,
                     g_drop[goal - 1].number, g_drop[goal - 1].id, distance);
    }
    if (goal) {
        struct GunDrop* d = &g_drop[goal - 1];
        if (!gun_stalled(o, distance, dt)) {
            o->noGun = 0;
            d->runner = o;
            return gun_run(goal - 1, o, feet, player, dt, 0);
        }
        o->avoid = goal;
        o->retry = 3.f;
        o->goal = 0;
        o->search = 0;
        return 0;
    }
    // Give loose guns time to land. If there are none left, draw sooner.
    // Commit only after a fresh scan, never between two pickup checks.
    o->noGun += dt;
    if (scan && o->noGun >= (nearby ? 2.25f : .65f)) {
        if (!gun_prepare_melee(o, dt)) {
            game_log("weapon melee unavailable owner %u", o->number);
            o->noGun = 0;
            o->delay = 2.f;
        }
        return 0;
    }
    if (fallback >= 0) {
        struct GunDrop* d = &g_drop[fallback];
        if (!d->retreat)
            d->retreat = 2.3f;
        if (!d->retired && (d->retreat -= dt) <= 0) {
            d->recover = 0;
            return 0;
        }
        return gun_run(fallback, o, feet, player, dt, 1);
    }
    return 0;
}

#include "chase_game.inl"

static void gun_update(int i, float dt) {
    struct GunDrop* d = &g_drop[i];
    float pose[12], player[3], at[3], maxT = 2, ownerT = 2;
    struct GunOwner* runner = d->runner;
    void* npc = d->actor;
    int maxAlive = gun_alive(g_player, player), ownerAlive = d->recover && gun_same(d) && gun_alive(d->actor, at);
    int who = 0;
    if (d->retired) {
        if (!ownerAlive || !maxAlive || game_weapon_id(d->actor) || (d->retreat -= dt) <= 0)
            gun_forget(i);
        return;
    }
    if (!gun_valid(d) || g_gun_frame - d->seen > 90 || !weapon_pose(i, pose)) {
        game_log("weapon lost %d age %.2f last tick %d frames ago", i, d->age, g_gun_frame - d->seen);
        gun_forget(i);
        return;
    }
    d->age += dt;
    if ((d->age > .45f && !weapon_supported(i)) || pose[10] < d->initial[1] - 80 || !gun_move_model(d, pose)) {
        game_log("weapon released to native flight %d", i);
        gun_forget(i);
        return;
    }
    if (maxAlive && !ragdoll_downed(g_player))
        maxT = weapon_reach(i, 0, d->fresh ? player : d->previous_max, player);
    if (ownerAlive && !ragdoll_downed(d->actor) && !gun_reacting(d->actor) && !game_weapon_id(d->actor) &&
        (d->ammo || gun_reserve(d->arsenal, d->id) == 1)) {
        if (d->fresh)
            memcpy(d->previous, at, 12);
        ownerT = weapon_reach(i, 1, d->previous, at);
    }
    if (runner && !runner->pursuit && (!ownerAlive || runner->actor != d->actor) &&
        game_weapon_id(runner->actor) == runner->id &&
        (!runner->id || gun_empty(runner)) && d->ammo > 0 &&
        rd_ptr(d->shot, kShotRoomOff) == rd_ptr(runner->actor, kRoomOff) && weapon_grounded(i)) {
        float feet[3];
        if (gun_alive(runner->actor, feet) && gun_distance(feet, pose + 9) < 1.5f && weapon_accessible(i, feet)) {
            float t = weapon_reach(i, 0, runner->motion == kGunRoll ? runner->start : feet, feet);
            if (t < ownerT) {
                ownerT = t;
                npc = runner->actor;
            }
        }
    }
    if (maxT > 1)
        d->blocked = 0;
    if (config_log()) {
        const float samples[] = {.25f, 1.f, 2.5f};
        float distance = maxAlive ? gun_distance(pose + 9, player) : -1;
        int nearPlayer = maxAlive && distance < 1.15f;
        int sample = d->samples < 3 && d->age >= samples[d->samples];
        if (sample || (nearPlayer && !d->lastNear) || (d->checkMotion && d->age >= d->checkMotion)) {
            float actual[3];
            game_log("weapon state %d age %.2f xyz %.2f %.2f %.2f placedErr %.3f player %.2f dy %.2f "
                     "reach %d owner %.2f",
                     i, d->age, pose[9], pose[10], pose[11],
                     shot_place(d->shot, actual) ? gun_distance(actual, pose + 9) : -1, distance,
                     maxAlive ? pose[10] - player[1] : 0, maxT <= 1, ownerAlive ? gun_distance(pose + 9, at) : -1);
            if (sample)
                ++d->samples;
            if (d->checkMotion && d->age >= d->checkMotion) {
                game_log("weapon motion %d after shot %.3f m", i, gun_distance(d->hitAt, pose + 9));
                d->checkMotion = 0;
            }
        }
        d->lastNear = nearPlayer;
    }
    if (maxT <= 1 && maxT <= ownerT && gun_receive(d, g_player))
        who = 1;
    else if (ownerT <= 1 && gun_receive(d, npc))
        who = 2;
    else if (maxT <= 1 && maxT > ownerT && gun_receive(d, g_player))
        who = 1;
    else if (runner && runner->pursuit && maxAlive && chase_pickup(i, runner, pose, player)) {
        npc = runner->actor;
        who = 3;
    }
    if (who) {
        if (who >= 2) {
            int j;
            struct GunOwner* armed = gun_record(npc);
            if (armed && armed->lostWeapon)
                gun_end_search(armed); // a pickup can refill the same weapon ID
            if (armed && who == 2 && armed->id >= 3) {
                gun_queue_draw(armed, armed->id);
                armed->watchShot = config_log();
            }
            for (j = 0; j < WEAPON_SLOTS; ++j)
                if (g_drop[j].actor == npc)
                    g_drop[j].recover = 0;
        }
        // The inventory transfer succeeded. Failed attempts, including
        // a full reserve, must leave the same object attached and available.
        weapon_release(i);
        g_expire(d->shot, NULL, 1);
        if ((who == 1 || npc != d->actor) && ownerAlive && !game_weapon_id(d->actor)) {
            d->retired = 1;
            d->retreat = 2.3f;
            d->shot = NULL;
            --g_gun_count;
            weapon_retire(i);
            memcpy(d->previous, at, 12);
        } else
            gun_forget(i);
        return;
    }
    if (maxAlive)
        memcpy(d->previous_max, player, 12);
    if (ownerAlive)
        memcpy(d->previous, at, 12);
    d->fresh = 0;
}

static void guns_frame(float dt) {
    int i, pursuit = 0;
    int owners = g_weapon_enabled || g_gun_finishing ? kMen : 0;
    float player[3];
    int canRun = g_unarmed && gun_alive(g_player, player);
    ++g_gun_frame;
    if (g_full_cooldown > 0)
        g_full_cooldown -= dt;
    g_queued_draws = 0;
    g_unarmed = 0;
    for (i = 0; i < WEAPON_SLOTS; ++i)
        g_drop[i].runner = NULL;
    for (i = 0; i < owners; i++) {
        struct GunOwner* o = &g_gun_owner[i];
        for (int h = 0; h < 2; ++h)
            if (o->gripWindow[h] > 0)
                o->gripWindow[h] -= dt;
        // A pickup can clear motion and both animation overrides before
        // the engine commits its final root displacement for this tick.
        if (o->rollTail > 0)
            o->rollTail -= dt;
        if (o->rootTail > 0) {
            if (o->ticked && !o->motion && o->seen == g_gun_frame - 1)
                guns_finish_actor(o, o->actor);
            o->rootTail -= dt;
        }
        if (g_weapon_enabled && o->hadAmmo && (!o->clip[0] || o->empty > 0) &&
            !o->death && o->seen == g_gun_frame - 1) {
            __try {
                gun_check_ammo(o, dt);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                gun_end_search(o);
                o->hadAmmo = 0;
                game_log("weapon reserve unavailable owner %u", o->number);
            }
        }
        if (o->pursuit) {
            if (o->ticked || o->chaseSerial || o->unarmedAnims)
                pursuit = 1;
        } else if (o->unarmedAnims || o->lostWeapon) {
            g_unarmed = 1;
            if (o->hurt > 0)
                o->hurt -= dt;
            __try {
                // Some animation moves are committed after CharacterTick.
                if (o->motion && o->ticked)
                    guns_finish_actor(o, o->actor);
                o->motion = canRun && o->lostWeapon ? gun_seek(o, player, dt) : 0;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                o->motion = 0;
                o->lostWeapon = 0;
                game_log("weapon seek unavailable owner %u", o->number);
            }
        }
        if (!o->pursuit)
            o->ticked = 0;
        if (g_gun_owner[i].death && g_gun_owner[i].ttl > 0)
            g_gun_owner[i].ttl -= dt;
        if (g_gun_owner[i].draw > 0) {
            if (gun_reacting(o->actor) || (g_gun_owner[i].draw -= dt) > 0)
                ++g_queued_draws;
            else
                game_log("weapon draw expired owner %u", g_gun_owner[i].number);
        }
    }
    // Let ordinary recovery claim its gun before an armed pursuer looks.
    if (pursuit) {
        int alive = canRun || gun_alive(g_player, player);
        for (i = 0; i < kMen; ++i) {
            struct GunOwner* o = &g_gun_owner[i];
            if (!o->pursuit)
                continue;
            __try {
                chase_tick(o, alive ? player : NULL, dt);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                chase_stop(o);
                o->pursuit = 0;
                game_log("weapon chase unavailable owner %u", o->number);
            }
            if (o->unarmedAnims)
                g_unarmed = 1;
            o->ticked = 0;
        }
    }
    for (i = 0; i < WEAPON_SLOTS; i++)
        if (g_drop[i].shot || g_drop[i].retired) {
            __try {
                gun_update(i, dt);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                game_log("weapon lost slot %d, native object unavailable", i);
                gun_forget(i);
            }
        }
    if (!g_weapon_enabled && g_gun_finishing) {
        g_gun_finishing = 0;
        for (i = 0; i < kMen; ++i) {
            const struct GunOwner* o = &g_gun_owner[i];
            if (o->death || !o->actor)
                continue;
            if (o->stowedId || o->lostWeapon || o->pendingMelee || o->chaseSerial ||
                (o->pursuit && o->id != kPipe && o->id != kBat) || o->reachPhase ||
                o->draw > 0 || o->rootTail > 0 || o->playing[0] || o->playing[1]) {
                g_gun_finishing = 1;
                break;
            }
        }
        // Retired slots hold only temporary geometry for retreating NPCs.
        if (!g_gun_finishing)
            for (i = 0; i < WEAPON_SLOTS; ++i)
                if (g_drop[i].retired)
                    gun_forget(i);
    }
}

static PocketFn gun_pocket_function(void) {
    static const unsigned char pocket[] = {0x8b, 0x44, 0x24, 0x04, 0x56, 0x8b, 0xf1, 0x50, 0x8d, 0x4c, 0x24, 0x0c};
    return (PocketFn)find_sig(0x329ed0, pocket, sizeof pocket);
}

/* Pausing and deflecting shots do not require physical inventory drops. */
static int guns_install_fire(void) {
    static const unsigned char init[] = {0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0x39, 0x01, 0x7c, 0x00, 0x64, 0xa1};
    if (!g_pocket)
        g_pocket = gun_pocket_function();
    g_gun_fire_ready =
        install_hook(find_sig(0x3065d0, init, sizeof init), (void*)gun_init, (void**)&g_gun_init) &&
        install_hook((void*)g_create_projectile, (void*)gun_create, (void**)&g_gun_create);
    return g_gun_fire_ready;
}

static int install_pool_clear(void) {
    static const unsigned char pool[] = {0x56, 0x57, 0x8b, 0xf9, 0x8b, 0x47, 0x08,
                                         0x8b, 0x48, 0x04, 0x33, 0xf6, 0x85, 0xc9};
    return install_hook(find_sig(0x25a9e0, pool, sizeof pool), (void*)gun_pool_clear, (void**)&g_gun_pool_clear);
}

/* The corpse impact cue also needs the native dispatcher when weapon
   pickup, inventory or attachment hooks are unavailable. */
static void resolve_game_messages(void) {
    static const unsigned char parse[] = {0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0x70, 0xce, 0x79, 0, 0x64, 0xa1};
    static const unsigned char actorParse[] = {0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0x90, 0xce, 0x79, 0, 0x64, 0xa1};
    static const unsigned char send[] = {0x6a, 0xff, 0x68, 0x69, 0xcb, 0x79, 0, 0x64, 0xa1, 0, 0, 0, 0, 0x50};
    static const unsigned char release[] = {0x85, 0xc9, 0x74, 0x0e, 0x8b, 0x41, 0x04,
                                            0x8b, 0x40, 0x08, 0x8b, 0x10, 0x51, 0x8b};
    g_parse_pickup = (ParseMessageFn)find_sig(0x11e7c0, parse, sizeof parse);
    g_parse_actor = (ParseActorMessageFn)find_sig(0x11e8c0, actorParse, sizeof actorParse);
    g_send_pickup = (DispatchMessageFn)find_sig(0x11b6a0, send, sizeof send);
    g_free_pickup = (ThisFn)find_sig(0x11fdf0, release, sizeof release);
}

static int guns_install(void) {
    static const unsigned char clock[] = {0x8b, 0x4e, 0x22, 0x8b, 0x46, 0x5a, 0x8b, 0x11, 0x50, 0xff, 0x52, 0x78};
    static const unsigned char choose[] = {0x51, 0x53, 0x55, 0x56, 0x8b, 0xf1, 0x32,
                                           0xdb, 0xc7, 0x44, 0x24, 0x0c, 0,    0};
    static const unsigned char def[] = {0x8b, 0x44, 0x24, 0x04, 0x57, 0x8b, 0xf9, 0x50, 0x8d, 0x4c, 0x24, 0x0c};
    static const unsigned char owns[] = {0x83, 0xec, 0x08, 0x56, 0x57, 0x8b, 0xf9, 0x8d, 0x44, 0x24, 0x14};
    static const unsigned char give[] = {0x83, 0xec, 0x58, 0x8b, 0x15, 0x14, 0x73, 0x8b, 0x00, 0x55, 0x56};
    static const unsigned char equip[] = {0x56, 0x8b, 0xf1, 0xe8, 0xa8, 0x4f, 0x00, 0x00, 0x8b, 0xc8};
    static const unsigned char expire[] = {0x8a, 0x44, 0x24, 0x04, 0x84, 0xc0, 0x88, 0x81, 0x1f, 0x02, 0, 0};
    static const unsigned char destroy[] = {0x56, 0x8b, 0xf1, 0xe8, 0x68, 0x46, 0xe8, 0xff, 0x8d, 0x4e, 0x1e};
    g_gun_clip_clock = find_sig(0x34a369, clock, sizeof clock) != NULL;
    g_pocket = gun_pocket_function();
    g_definition = (PocketFn)find_sig(0x329f20, def, sizeof def);
    g_owned = (OwnsFn)find_sig(0x348310, owns, sizeof owns);
    g_give = (GiveFn)find_sig(0x348370, give, sizeof give);
    g_equip = (ThisFn)find_sig(0x28f480, equip, sizeof equip);
    g_expire = (ExpireFn)find_sig(0x3078b0, expire, sizeof expire);
    return g_pocket && g_definition && g_owned && g_give && g_equip && g_expire && g_parse_pickup &&
           g_send_pickup && g_free_pickup &&
           install_hook(find_sig(0x365530, choose, sizeof choose), (void*)gun_choose, (void**)&g_weapon_choice) &&
           install_hook(find_sig(0x307900, destroy, sizeof destroy), (void*)gun_destroy, (void**)&g_gun_destroy) &&
           guns_install_fire();
}
