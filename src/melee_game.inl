// The native MeleeCombat state owns navigation and attack timing. Only
// gate its pipe/bat tracks, their two contact events, and their damage.
static int melee_type(const char* name) {
    return !_stricmp(name, "bullet_leadpipe") ? kPipe : !_stricmp(name, "bullet_baseballbat") ? kBat : 0;
}

// A direct hit changes the projectile's owner to its victim. Keep the
// original source through the delayed area hit, including Max's attacks.
static struct SwingShot {
    void *shot, *type, *actor;
    unsigned number;
    int id;
} g_swings[kMen + 1];
static int g_swingCount;

static void melee_forget(void* shot) {
    for (int i = 0; i < g_swingCount; ++i)
        if (g_swings[i].shot == shot) {
            g_swings[i] = g_swings[--g_swingCount];
            return;
        }
}

static void melee_track(void* shot, unsigned number) {
    struct GunOwner* o;
    unsigned player;
    int id;
    char name[32];
    void* type;
    melee_forget(shot);
    if (gun_number(g_player, &player) && player == number) {
        o = NULL;
        id = game_weapon_id(g_player);
    } else {
        if (g_gun_frame > g_meleeUntil)
            return;
        o = gun_lookup(number);
        id = o ? o->id : 0;
    }
    if ((id != kPipe && id != kBat) || g_swingCount >= kMen + 1)
        return;
    type = rd_ptr(shot, kShotTypeOff);
    read_text((const char*)rd_ptr(type, kTypeName), name, sizeof name);
    if (melee_type(name) == id) {
        struct SwingShot* s = &g_swings[g_swingCount++];
        s->shot = shot;
        s->type = type;
        s->actor = o ? o->actor : NULL;
        s->number = number;
        s->id = id;
    }
}

static struct GunOwner* melee_source(void* shot, int swing) {
    static struct GunOwner expired;
    struct GunOwner* o;
    unsigned number;
    for (int i = 0; i < g_swingCount; ++i) {
        const struct SwingShot* s = &g_swings[i];
        if (s->shot != shot || s->type != rd_ptr(shot, kShotTypeOff))
            continue;
        if (!s->actor)
            return NULL;
        o = gun_lookup(s->number);
        return o && o->actor == s->actor && o->id == s->id ? o : &expired;
    }
    if (!g_weapon_enabled || g_gun_frame > g_meleeUntil || !shot ||
        !rd((unsigned char*)shot + kShotOwnerOff, &number, 4) ||
        !(o = gun_lookup(number)) || (o->id != kPipe && o->id != kBat) || o->actor == g_player)
        return NULL;
    if (!swing) {
        char name[32];
        read_text((const char*)rd_ptr(rd_ptr(shot, kShotTypeOff), kTypeName), name, sizeof name);
        if (!melee_type(name))
            return NULL; // a previously fired grenade still belongs to this actor
    }
    return o;
}

static float melee_range(int id) {
    return id == kPipe ? 1.60f : 1.90f;
}

static int melee_reaches(const struct GunOwner* o) {
    float m[12], maxAt[12], dx, dz, dy, range, forward, length;
    unsigned number;
    if (!g_player || !o || o->death || (o->id != kPipe && o->id != kBat) || !gun_enemy(o->actor) ||
        !gun_number(o->actor, &number) || number != o->number || game_weapon_id(o->actor) != o->id ||
        gun_arsenal(o->actor) != o->arsenal || game_is_dead(o->actor) || game_is_dead(g_player) ||
        ragdoll_downed(o->actor) || gun_reacting(o->actor) ||
        !character_place(o->actor, m) || !character_place(g_player, maxAt))
        return 0;

    // A conservative reach inside the native strike volume. The hit still
    // has to be produced by the game. Compare placements in level space.
    dx = maxAt[9] - m[9];
    dy = maxAt[10] - m[10];
    dz = maxAt[11] - m[11];
    length = dx * dx + dz * dz;
    range = melee_range(o->id);
    forward = dx * m[6] + dz * m[8];
    if (length < .0001f || length + dy * dy > range * range || fabsf(dy) > .85f || forward <= 0 ||
        forward * forward < .67f * length * (m[6] * m[6] + m[8] * m[8]))
        return 0;

    // An ally need not have been shot or drawn yet. Use all opponents
    // seen by CharacterTick, including the ones still waiting to draw.
    for (int i = 0; i < kMen; ++i) {
        const struct GunOwner* other = &g_gun_owner[i];
        float at[3], x, z, t, along, cross;
        if (!other->actor || other->actor == o->actor || other->actor == g_player || other->death ||
            g_gun_frame - other->seen > 3 || !gun_number(other->actor, &number) || number != other->number ||
            !gun_alive(other->actor, at))
            continue;
        x = at[0] - m[9];
        z = at[2] - m[11];
        t = (x * dx + z * dz) / length;
        if (fabsf(at[1] + kStands - m[10] - t * dy) > 1.1f)
            continue;
        // The weapon travels along the facing direction even if Max is
        // near the side of the attack cone.
        along = x * m[6] + z * m[8];
        cross = x * m[8] - z * m[6];
        if (along > 0 && along <= forward && cross * cross <= .40f * .40f)
            return 0;
        if (t <= 0 || t > 1.f)
            continue;
        x -= t * dx;
        z -= t * dz;
        if (x * x + z * z <= .50f * .50f)
            return 0;
    }
    return weapon_melee_clear(m + 9, maxAt + 9);
}

// Reload aliases, straight, high and low attacks. The message track can
// point at a different clip than the visual track.
static int melee_clip(int clip) {
    return (clip >= 281 && clip <= 372 && (clip % 30 == 11 || clip % 30 == 12));
}

static int melee_stand(int clip) {
    return clip >= 0 && clip < 280 && clip % 70 == 12;
}

// While a swing is blocked, the legs still drive the character. Play
// the same walk, run or turn on the torso, including the wounded and
// two-handed variants. Never copy footstep or health events across.
static void melee_stride(struct GunOwner* o, void** action, const void* legs, unsigned char* copy,
                         int pose, int step) {
    int before = o->meleeStride;
    int moving = step >= 0 && step < 280 && step % 70 >= 1 && step % 70 <= 11;
    o->meleeStride = 0;
    if (!melee_stand(pose) || (!moving && !before) || o->reachPhase || o->death ||
        (o->id != kPipe && o->id != kBat) ||
        game_weapon_id(o->actor) != o->id || gun_reacting(o->actor) || ragdoll_downed(o->actor))
        return;
    if (*action != copy && !rd(*action, copy, kChoiceBytes))
        return;
    if (moving) {
        unsigned char start;
        int transition;
        if (!rd((const unsigned char*)legs + kChoiceStarts, &start, 1) ||
            !rd((const unsigned char*)legs + kChoiceTransition, &transition, 4))
            return;
        if (before != step || start) {
            gun_start_clip(copy, step, 0, .08f);
            if (before != step && config_log() && o->idleLogs < 40) {
                ++o->idleLogs;
                game_log("weapon melee stride owner %u id %d clip %d", o->number, o->id, step);
            }
            // Play transition 5 reads the other layer's live clock. If
            // the legs are themselves following the arms, lead once.
            if (!start || transition != 5) {
                int follow = 5;
                memcpy(copy + kChoiceTransition, &follow, 4);
            }
        } else {
            memcpy(copy + kChoiceNumber, &step, 4);
            copy[kChoiceStarts] = 0;
        }
        o->meleeStride = step;
    } else if (!copy[kChoiceStarts]) {
        // The selector still believes it has been standing all along.
        gun_start_clip(copy, pose, 0, .08f);
    }
    *action = copy;
}

static void melee_play(void* anims, void** action, void** legs, unsigned char* copies) {
    void** layers[2] = {action, legs};
    struct GunOwner* o = NULL;
    int visual = 0, events = 0, allowed, pose[2] = {-1, -1};
    if ((!g_weapon_enabled && !g_gun_finishing) || g_gun_frame > g_meleeUntil ||
        !anims || anims == rd_ptr(g_player, kAnimsOff))
        return;
    for (int i = 0; i < 2; ++i) {
        const unsigned char* layer = *layers[i];
        int clip;
        unsigned char speaks;
        if (!layer || !rd(layer + kChoiceNumber, &pose[i], 4))
            continue;
        if (melee_clip(pose[i]))
            visual |= 1 << i;
        if (rd(layer + kChoiceSpeaks, &speaks, 1) && speaks &&
            rd(layer + kChoiceMessageNumber, &clip, 4) && melee_clip(clip))
            events |= 1 << i;
    }
    if (!(visual | events) && !melee_stand(pose[0]))
        return;
    for (int i = 0; i < kMen; ++i) {
        struct GunOwner* candidate = &g_gun_owner[i];
        if (candidate->meleeAnims == anims && candidate->actor != g_player &&
            g_gun_frame - candidate->seen <= 3 && rd_ptr(candidate->actor, kAnimsOff) == anims &&
            gun_arsenal(candidate->actor) == candidate->arsenal && skeleton_of(candidate->actor) == candidate->skeleton) {
            o = candidate;
            break;
        }
    }
    // A native melee stance on the upper layer can interrupt a roll
    // before gun_idle has restored both tracks.
    if (!o || (!g_weapon_enabled && !o->pursuit))
        return;

    if (g_gun_frame - o->meleeFrame > 1)
        o->meleeBlocked = o->meleeMessages = o->meleeStride = 0;
    o->meleeFrame = g_gun_frame;
    allowed = (visual || events) && melee_reaches(o);
    if (allowed)
        o->stationary = 0;
    for (int i = 0; i < 2; ++i) {
        int bit = 1 << i;
        int stand = 12, message = 310 + o->id;
        float start = 0;
        unsigned char* copy = copies + i * kChoiceBytes;
        if (!((visual | events) & bit) || (allowed && !(o->meleeBlocked & bit)) ||
            !rd(*layers[i], copy, kChoiceBytes))
            continue;
        // The selector can hold a looping attack without any new start
        // flag. Restart from frame zero when Max is reachable again.
        if (visual & bit) {
            if (!allowed)
                pose[i] = stand;
            copy[kChoiceStarts] = allowed || !(o->meleeBlocked & bit);
            if (copy[kChoiceStarts])
                gun_start_clip(copy, pose[i], 0, .08f);
            else
                memcpy(copy + kChoiceNumber, &pose[i], 4);
        }
        if (!allowed && (o->meleeMessages & bit) && !(o->meleeBlocked & bit) &&
            (!copy[kChoiceSpeaks] || (events & bit))) {
            // Cancel a previous swing's second contact as well as its pose.
            copy[kChoiceSpeaks] = 1;
            memcpy(copy + kChoiceMessageNumber, &stand, 4);
            memcpy(copy + kChoiceMessageNumber + 4, &start, 4);
        } else if (!allowed && (events & bit))
            copy[kChoiceSpeaks] = 0;
        else if (allowed && ((o->meleeMessages | events) & bit) && (visual & bit) &&
                 (!copy[kChoiceSpeaks] || (events & bit))) {
            copy[kChoiceSpeaks] = 1;
            memcpy(copy + kChoiceMessageNumber, &message, 4);
            memcpy(copy + kChoiceMessageNumber + 4, &start, 4);
        }
        *layers[i] = copy;
    }
    melee_stride(o, action, *legs, copies, pose[0], pose[1]);
    o->meleeBlocked = allowed ? 0 : visual;
    o->meleeMessages = (events | o->meleeMessages) & visual;
}
