/* Steam 1.05. Both animation layers consult the same State_DodgeSpecific.
   Intervene once around their joint evaluation, after movement has reported
   ground contact. No extra animation, ammo or projectile messages. */
enum {
    kDodgeState = 0xf0, kDodgeVtable = 0x3d9ee0, kPlayerInputVtable = 0x3cf974,
    kActorProperties = 0x22e, kAirborne = 0x3f, kCanGetUp = 0x45, kDodgeAngle = 0x67,
    kStateDone = 5, kStateActive = 6, kStateClip = 7, kStateInput = 0xc,
    kMenuWeapon = 0xc7, kConfirmed = 0x84,
    kForwardBack = 0x4a9168, kLeftRight = 0x4a9191, kFire = 0x4a91ba,
    kReload = 0x4a91e3, kBestWeapon = 0x4a9569
};
typedef int (__fastcall *ProneKeyFn)(void*, void*, int);
typedef int (__fastcall *ProneBestFn)(void*, void*);
static ProneKeyFn g_prone_held;
static ProneBestFn g_prone_best;
static ThisFn g_prone_evaluate;

enum PronePhase { ProneStart, ProneAir, ProneHold, ProneExit, ProneRise, ProneSkip };
static struct {
    void *player, *controller, *input, *arsenal;
    unsigned number;
    enum PronePhase phase;
    int weapon, moves, right, left, reload, target, firing;
} g_prone;

static void prone_reset(void) {
    memset(&g_prone, 0, sizeof g_prone);
}

/* Shots refresh the dodge choice. Deliver them to the engine without
   starting another wall sweep, knockdown window or takeoff adjustment. */
static int prone_repeat(int lower, int upper) {
    return g_prone_enabled && g_prone.player == g_player &&
        (g_prone.phase == ProneAir || g_prone.phase == ProneHold || g_prone.phase == ProneExit) &&
        (jump_kind(lower) == JumpShootDodge || (lower < 0 && jump_kind(upper) == JumpShootDodge));
}

static int movement_enabled(void) {
    unsigned char enabled;
    return rd(g_base + 0x47e6a0, &enabled, 1) && enabled &&
        rd_ptr(g_base, 0x4ac2e4) && rd_ptr(g_base, 0x4ac2e8);
}

static int prone_control(void* input, void* props) {
    unsigned char enabled, in_place;
    void* gate = rd_ptr(rd_ptr(input, 5), 0);
    unsigned char* paths = rd_ptr(g_camera, kCamPaths);
    /* CAM_AnimateInPlace is recoil for the Desert Eagle and pump shotgun.
       It leaves the player in control, even with an active camera path. */
    if (rd_ptr(paths, kPathNow) && (!rd(paths + 0x14d, &in_place, 1) || !in_place))
        return 0;
    return rd_ptr(input, 0) == g_base + kPlayerInputVtable && rd_ptr(input, 0x85) == props &&
        gate && rd(gate, &enabled, 1) && enabled &&
        movement_enabled() &&
        !game_is_dead(g_player) && !(g_knock_enabled && ragdoll_downed(g_player));
}

/* Read both bindings of each action, including opposing directions which
   cancel out in the movement vector. A held key can span many substeps. */
static int prone_key(int action, int side) {
    return g_prone_held(g_base + action, NULL, side) != 0;
}

static int prone_moves(void) {
    return prone_key(kForwardBack, 0) | (prone_key(kForwardBack, 1) << 1) |
        (prone_key(kLeftRight, 0) << 2) | (prone_key(kLeftRight, 1) << 3);
}

/* At a wedged panel the resolved velocity can be zero. Read the game's
   own bindings, including remapped controls, in the camera's level frame. */
static int player_move_intent(float direction[3]) {
    float eye[3], look[3], length;
    int keys, forward, right;
    if (!g_ready.prone || !g_prone_held || !g_camera || !movement_enabled())
        return 0;
    keys = prone_moves();
    forward = !!(keys & 1) - !!(keys & 2);
    right = !!(keys & 8) - !!(keys & 4);
    if ((!forward && !right) || !game_aim_ray(eye, look))
        return 0;
    length = sqrtf((look[0]*look[0] + look[2]*look[2]) * (forward*forward + right*right));
    if (!(length > .1f))
        return 0;
    direction[0] = (forward * look[0] + right * look[2]) / length;
    direction[1] = 0;
    direction[2] = (forward * look[2] - right * look[0]) / length;
    return 1;
}

static int prone_selection(unsigned char* input, unsigned char* props, int weapon) {
    unsigned char confirmed;
    int id = 0;
    /* Browsing the HUD changes the ID even before the player commits. */
    if (rd(input + kConfirmed, &confirmed, 1) && confirmed)
        rd(props + kMenuWeapon, &id, 4);
    else if (prone_key(kBestWeapon, 0))
        id = g_prone_best(input, NULL);
    return id > 0 && id < 16 && id != weapon ? id : 0;
}

/* The active GetUp has finished. Give a short key press to the ordinary
   weapon selector for this pass only. It checks reserves, ownership and
   capacity. A simultaneous Fire would otherwise clear reload at 7666FB. */
static void prone_command(unsigned char* evaluator, void* edx, unsigned char* props, unsigned char* input) {
    unsigned char *shoot = evaluator + 9, ready, queued, confirmed;
    unsigned char yes = 1, no = 0;
    int id, target = g_prone.target, reload = g_prone.reload;
    int more = gun_clip(g_prone.arsenal, 0) > g_prone.right ||
        (weapon_single(g_prone.weapon) != g_prone.weapon && gun_clip(g_prone.arsenal, 1) > g_prone.left);
    prone_reset();
    if (!rd(input + kConfirmed, &confirmed, 1) || !rd(props + kMenuWeapon, &id, 4) ||
        !rd(shoot + 0x0a, &ready, 1) || !rd(shoot + 0x0e, &queued, 1) ||
        (!target && (!reload || more || confirmed))) {
        g_prone_evaluate(evaluator, edx);
        return;
    }
    game_log("prone command reload %d switch %d native %d/%d", reload, target, queued, confirmed);
    if (target && !confirmed) {
        wr(props + kMenuWeapon, &target, 4);
        wr(input + kConfirmed, &yes, 1);
    }
    if (reload && !queued)
        wr(shoot + 0x0e, &yes, 1);
    if (ready)
        wr(shoot + 0x0a, &no, 1);
    g_prone_evaluate(evaluator, edx);
    if (ready)
        wr(shoot + 0x0a, &ready, 1);
    if (reload && !queued)
        wr(shoot + 0x0e, &queued, 1);
    if (target && !confirmed) {
        int selected;
        wr(input + kConfirmed, &confirmed, 1);
        if (rd(props + kMenuWeapon, &selected, 4) && selected == target)
            wr(props + kMenuWeapon, &id, 4);
    }
}

/* 7646C1 tests CanAbortShootDodge before choosing a directional get-up.
   762B3E also reads the completion bit BEFORE asking the dodge state.
   Keep both layers in that state, including its normal shooting branch.
   No flag is left patched between evaluations. */
static void prone_gate(unsigned char* evaluator, void* edx, unsigned char* props,
                       int clip, unsigned char ready, unsigned char done, int hold) {
    unsigned char *dodge = evaluator + kDodgeState, value = hold ? 0 : 1, active;
    int after;
    if (hold && ready)
        wr(props + kCanGetUp, &value, 1);
    if (value != done)
        wr(dodge + kStateDone, &value, 1);
    g_prone_evaluate(evaluator, edx);
    if (hold && ready)
        wr(props + kCanGetUp, &ready, 1);
    if (value != done && rd(dodge + kStateActive, &active, 1) && active &&
        rd(dodge + kStateClip, &after, 4) && after == clip)
        wr(dodge + kStateDone, &done, 1);
}

/* The dodge clears temporary invulnerability just before CanGetUp.
   The get-up unblocks bullet time on its last frame. Let the engine
   deliver both messages under the ragdoll, even with ProneFire off. */
static void interrupted_dodge_evaluate(unsigned char* evaluator, void* edx, unsigned char* props) {
    unsigned char *dodge = evaluator + kDodgeState, *shoot = evaluator + 9;
    unsigned char active, done, ready, fire, no = 0;
    int clip;
    if (rd_ptr(dodge, 0) != g_base + kDodgeVtable || rd_ptr(dodge, 0x10) != props ||
        rd_ptr(dodge, 0x15) != shoot || !rd(dodge + kStateActive, &active, 1) || !active ||
        !rd(dodge + kStateClip, &clip, 4) || clip < 26 || clip > 37 ||
        !rd(dodge + kStateDone, &done, 1) || !rd(props + kCanGetUp, &ready, 1) ||
        !rd(shoot + 0x0a, &fire, 1)) {
        ragdoll_dodge_progress(g_interrupted_dodge, 0);
        g_prone_evaluate(evaluator, edx);
        return;
    }
    if (fire)
        wr(shoot + 0x0a, &no, 1);
    if (clip < 34 && ready && !done)
        prone_gate(evaluator, edx, props, clip, ready, done, 0);
    else
        g_prone_evaluate(evaluator, edx);
    if (fire)
        wr(shoot + 0x0a, &fire, 1);
    if (!rd(dodge + kStateActive, &active, 1) || !active || !rd(dodge + kStateClip, &clip, 4))
        clip = 0;
    ragdoll_dodge_progress(g_interrupted_dodge, clip);
}

static void __fastcall prone_evaluate(void* controller, void* edx) {
    unsigned char *evaluator = controller, *dodge = evaluator + kDodgeState;
    unsigned char *props, *input, *arsenal, active, done, air, ready;
    unsigned number;
    int clip, weapon, right, left, fire, moves, target, reload, landed;
    float angle = 0;
    if (g_interrupted_dodge && g_interrupted_dodge == g_player &&
        rd_ptr(evaluator, 5) == (unsigned char*)g_player + kActorProperties) {
        interrupted_dodge_evaluate(evaluator, edx, (unsigned char*)g_player + kActorProperties);
        return;
    }
    /* A queued reload or weapon switch belongs to the current get-up. */
    if ((!g_prone_enabled && g_prone.phase != ProneExit && g_prone.phase != ProneRise) ||
        !g_player || rd_ptr(evaluator, 5) != (unsigned char*)g_player + kActorProperties)
        goto ordinary;
    props = (unsigned char*)g_player + kActorProperties;
    if (!rd(dodge + kStateActive, &active, 1) || !active ||
        !rd(dodge + kStateClip, &clip, 4) || clip < 26 || clip > 37)
        goto cancel;
    if (!rd(dodge + kStateDone, &done, 1) || rd_ptr(dodge, 0) != g_base + kDodgeVtable ||
        rd_ptr(dodge, 0x10) != props || !(input = rd_ptr(dodge, kStateInput)) ||
        !prone_control(input, props) || !gun_number(g_player, &number) ||
        !(arsenal = gun_arsenal(g_player)) || rd_ptr(dodge, 0x19) != arsenal ||
        rd_ptr(dodge, 0x15) != evaluator + 9) {
        static int reports;
        if (config_log() && reports < 4) {
            unsigned char* device = rd_ptr(dodge, kStateInput);
            ++reports;
            game_log("prone skip clip %d state %p input %p control %d ammo %d shooting %d", clip,
                rd_ptr(dodge, 0), rd_ptr(device, 0), prone_control(device, props),
                gun_arsenal(g_player) && gun_arsenal(g_player) == rd_ptr(dodge, 0x19),
                rd_ptr(dodge, 0x15) == evaluator + 9);
        }
        goto cancel;
    }
    weapon = game_weapon_id(g_player);
    if (g_prone.player && (g_prone.player != g_player || g_prone.number != number ||
        g_prone.controller != controller || g_prone.input != input ||
        g_prone.arsenal != arsenal || g_prone.weapon != weapon))
        goto cancel;
    if (clip >= 34) {
        if (g_prone.phase == ProneExit) {
            g_prone.phase = ProneRise;
            game_log("prone getup %d", clip);
        }
        if (g_prone.phase != ProneRise)
            goto cancel;
        if (done) {
            game_log("prone getup finished %d", clip);
            prone_command(evaluator, edx, props, input);
            return;
        }
        goto ordinary;
    }
    if (g_prone.phase == ProneRise)
        prone_reset();
    if (!g_prone_enabled && g_prone.phase != ProneExit)
        goto ordinary;
    if (g_prone.phase == ProneSkip)
        goto ordinary;
    if (!((weapon >= 3 && weapon <= 11) || weapon == 14) ||
        !rd(props + kAirborne, &air, 1) || !rd(props + kCanGetUp, &ready, 1))
        goto cancel;
    right = gun_clip(arsenal, 0);
    left = weapon_single(weapon) != weapon ? gun_clip(arsenal, 1) : 0;
    if (right < 0 || left < 0)
        goto cancel;
    if (!g_prone.player) {
        g_prone.player = g_player;
        g_prone.number = number;
        g_prone.controller = controller;
        g_prone.input = input;
        g_prone.weapon = weapon;
        g_prone.arsenal = arsenal;
        game_log("prone dodge %d player %u weapon %d clips %d/%d", clip, number, weapon, right, left);
    } else if (config_log() && (right < g_prone.right || left < g_prone.left))
        game_log("prone shot phase %d clips %d/%d", g_prone.phase, right, left);
    g_prone.right = right;
    g_prone.left = left;
    if (g_prone.phase == ProneStart) {
        if (!air)
            goto ordinary;
        g_prone.phase = ProneAir;
        game_log("prone airborne");
    }
    g_prone.firing = fire = prone_key(kFire, 0);
    if (g_prone.phase == ProneAir && air) {
        /* A high takeoff can outlast the clip. Wait for actual contact
           before deciding whether a held trigger qualifies. */
        if (fire && (right || left) && (ready || done)) {
            prone_gate(evaluator, edx, props, clip, ready, done, 1);
            return;
        }
        goto ordinary;
    }
    landed = g_prone.phase == ProneAir;
    moves = prone_moves();
    if (landed) {
        game_log("prone land fire %d moves %x clips %d/%d ready %d done %d", fire, moves, right, left, ready, done);
        if (!fire || !(right || left)) {
            g_prone.phase = ProneSkip;
            goto ordinary;
        }
        g_prone.phase = ProneHold;
        g_prone.moves = moves;
    }
    if (g_prone.phase == ProneHold) {
        target = prone_selection(input, props, weapon);
        reload = !target && prone_key(kReload, 0);
        if (target || reload || !fire || !(right || left) || (moves & ~g_prone.moves)) {
            const char* reason = target ? "switch" : reload ? "reload" : !fire ? "released" :
                !(right || left) ? "empty" : "movement";
            g_prone.target = target;
            g_prone.reload = reload;
            g_prone.phase = ProneExit;
            rd(props + kDodgeAngle, &angle, 4);
            game_log("prone exit %s clips %d/%d moves %x angle %.2f ready %d", reason, right, left, moves, angle, ready);
        } else {
            g_prone.moves = moves;
            prone_gate(evaluator, edx, props, clip, ready, done, 1);
            return;
        }
    }
    /* Wait for the native safe frame (after the invulnerability-off
       message) even on an early landing. No extra input grace period. */
    if (ready) {
        prone_gate(evaluator, edx, props, clip, ready, done, 0);
        return;
    }
    goto ordinary;
cancel:
    if (g_prone.player) {
        game_log("prone stop phase %d", g_prone.phase);
        prone_reset();
    }
ordinary:
    g_prone_evaluate(controller, edx);
}

/* A dodge can be held past its last frame. Only suppress wrapping on the
   two dodge tracks and their own timed messages. A shot has its own ID.
   Restoring each bit inside the same actor tick also covers interruptions. */
struct ProneClock {
    unsigned char *flag, *clip;
    int id;
};

static void prone_clock(struct ProneClock* save, unsigned char* track, int messages) {
    unsigned char loop, no = 0;
    unsigned char* flag;
    if (!track)
        return;
    save->clip = track + (messages ? 0x1f : 0x5a);
    flag = track + (messages ? 0x16 : 0x3f);
    if (rd(save->clip, &save->id, 4) && jump_kind(save->id) == JumpShootDodge &&
        rd(flag, &loop, 1) && loop == 1 && wr(flag, &no, 1))
        save->flag = flag;
}

static void prone_tick(void* actor, void* edx, void* time) {
    struct ProneClock saved[4] = {0};
    unsigned char yes = 1, *anims, *tracks;
    int i, id;
    if (g_prone.player != actor || !g_prone.firing ||
        (g_prone.phase != ProneHold && g_prone.phase != ProneAir) ||
        !(anims = rd_ptr(actor, kAnimsOff))) {
        g_character_tick(actor, edx, time);
        return;
    }
    tracks = rd_ptr(anims, 0x25);
    for (i = 0; i < 2; ++i) {
        prone_clock(&saved[i], rd_ptr(tracks, 4 * i), 0);
        prone_clock(&saved[i + 2], anims + 0x3d + i * 0x33, 1);
    }
    g_character_tick(actor, edx, time);
    for (i = 0; i < 4; ++i)
        if (saved[i].flag && rd(saved[i].clip, &id, 4) && id == saved[i].id)
            wr(saved[i].flag, &yes, 1);
}

static int prone_install(void) {
    static const unsigned char evaluate[] = {
        0x6a, 0xff, 0x68, 0xe6, 0x2a, 0x7c, 0, 0x64, 0xa1, 0, 0, 0, 0, 0x50
    };
    static const unsigned char state[] = {0x8d, 0x8f, 0xf0, 0, 0, 0, 0x56, 0xe8, 0xf2, 0x9a, 3, 0};
    static const unsigned char gate[] = {0xe8, 0xda, 0x29, 0xf7, 0xff, 0x84, 0xc0, 0x0f, 0x84, 8, 1, 0, 0};
    static const unsigned char held[] = {
        0x56, 0x8b, 0xf1, 0x57, 0x8b, 0x7c, 0x24, 0x0c, 0x8d, 4, 0xfe, 0x8b, 0xcf, 3, 0xc8,
        0xe8, 0x5c, 0xb9, 4, 0
    };
    static const unsigned char best[] = {0x83, 0xc1, 0x5c, 0xe9, 0xb8, 0x55, 0x25, 0};
    g_prone_held = (ProneKeyFn)find_sig(0xce0a0, held, sizeof held);
    g_prone_best = (ProneBestFn)find_sig(0xcec20, best, sizeof best);
    return g_prone_held && g_prone_best && find_sig(0x32a5e2, state, sizeof state) &&
        find_sig(0x3646c1, gate, sizeof gate) &&
        install_hook(find_sig(0x32ace0, evaluate, sizeof evaluate), (void*)prone_evaluate, (void**)&g_prone_evaluate);
}
