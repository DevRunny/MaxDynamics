static const float kChaseDrawDistance = 6.f;

// Reach takes priority over steering. A pursuer can step over a gun even
// while facing away from it or swinging at Max.
static int chase_target(struct GunOwner* o, const float feet[3], const float player[3], float dt, int* touching) {
    float x = player[0] - feet[0], z = player[2] - feet[2], gap = hypotf(x, z);
    float best = 4.5f;
    int slot = -1, scan, first, end;
    int steer = gap > 3.f && o->draw <= 0 && !o->busy;
    *touching = 0;
    if ((o->retry -= dt) <= 0)
        o->avoid = 0;
    scan = (o->search -= dt) <= 0;
    if (scan)
        o->search = .16f;
    if (!scan && !o->chaseSerial)
        return -1;
    if (steer) {
        x /= gap;
        z /= gap;
    }
    // Keep steering toward the same item. During a scan another item
    // can take priority only if the pursuer is already stepping over it.
    first = scan ? 0 : o->goal - 1;
    end = scan ? WEAPON_SLOTS : o->goal;
    if (first < 0 || end > WEAPON_SLOTS)
        return -1;
    for (int i = first; i < end; ++i) {
        struct GunDrop* d = &g_drop[i];
        float pose[12], dx, dz, ahead, distance;
        int contact;
        if (!d->shot || d->retired || !d->serial || d->runner || !gun_can_carry(d->id, d->ammo) ||
            (o->chaseSerial && o->goal == i + 1 && o->chaseSerial != d->serial) ||
            !gun_valid(d) || rd_ptr(d->shot, kShotRoomOff) != o->startRoom || !weapon_pose(i, pose))
            continue;
        dx = pose[9] - feet[0];
        dz = pose[11] - feet[2];
        distance = hypotf(dx, dz);
        ahead = dx * x + dz * z;
        if (fabsf(pose[10] - feet[1]) > .55f)
            continue;
        contact = distance <= 1.1f && weapon_reach(i, 0, o->start, feet) <= 1;
        if ((*touching && !contact) || (*touching == contact && distance > best))
            continue;
        if (!contact && (!steer || o->avoid == i + 1 || (o->chaseSerial && o->goal != i + 1) ||
                         ahead < -.10f || ahead > gap - .75f || fabsf(dx * z - dz * x) > 1.4f ||
                         (distance > .75f && ahead < .65f * distance)))
            continue;
        if (gun_claimed(d, i) || weapon_gripped(i) ||
            (!(o->motion == kGunRoll && o->roll.serial == d->serial) && !weapon_grounded(i)) ||
            (scan && (!g_definition(o->arsenal, NULL, d->id) || !weapon_accessible(i, feet))) ||
            !weapon_melee_clear(feet, pose + 9))
            continue;
        slot = i;
        best = distance;
        *touching = contact;
    }
    if (slot < 0 || *touching)
        return slot;
    if (!o->chaseSerial) {
        o->approach = best;
        o->timeout = 0;
    }
    if (gun_stalled(o, best, dt)) {
        o->avoid = slot + 1;
        o->retry = 2.f;
        return -1;
    }
    return slot;
}

static void chase_stop(struct GunOwner* o) {
    o->motion = o->goal = 0;
    o->chaseSerial = 0;
    if (!o->playing[0] && !o->playing[1] && !o->reachPhase) {
        o->unarmedAnims = NULL;
        o->busy = 0;
    }
}

static int chase_arm(struct GunOwner* o, struct GunDrop* d);

// The engine can select a bat on its own after a second disarm. It can
// also drop the pursuit order when an interrupted attack loses its target.
// Keep navigation with the game and only repeat the actor's own order.
static void chase_resume(struct GunOwner* o, const float feet[3], float gap, float dt) {
    unsigned sender[2];
    if (o->resumeDelay > 0)
        o->resumeDelay -= dt;
    if (!o->pendingMelee) {
        if (o->draw > 0 || o->busy || o->playing[0] || o->playing[1]) {
            o->stationary = 0;
            return;
        }
        if (!o->stationary || hypotf(feet[0] - o->chaseOrigin[0], feet[2] - o->chaseOrigin[1]) >= .18f) {
            o->chaseOrigin[0] = feet[0];
            o->chaseOrigin[1] = feet[2];
            o->stationary = 0;
        }
        o->stationary += dt;
        if (o->stationary < 1.15f)
            return;
        if (gap <= melee_range(o->id) && melee_reaches(o)) {
            o->stationary = 0;
            return;
        }
    }
    if (o->resumeDelay > 0)
        return;
    void* message = gun_combat_message(o, "this->C_SetStateMachine( MeleeCombat );", sender);
    if (!message) {
        o->resumeDelay = .35f;
        return;
    }
    __try {
        g_send_pickup(message, sender, NULL, NULL);
        game_log("weapon melee resume owner %u id %d gap %.2f stationary %.2f", o->number, o->id, gap, o->stationary);
        o->pendingMelee = 0;
        o->stationary = 0;
        o->resumeDelay = 2.5f;
    } __finally {
        g_free_pickup(message, NULL);
    }
}

static void chase_tick(struct GunOwner* o, const float player[3], float dt) {
    float feet[3];
    unsigned number;
    int slot = -1, touching = 0;
    if (o->hurt > 0)
        o->hurt -= dt;
    if (o->motion && o->ticked)
        guns_finish_actor(o, o->actor);
    if (player && o->ticked && !o->death && o->hurt <= 0 &&
        o->seen == g_gun_frame - 1 &&
        gun_number(o->actor, &number) && number == o->number && gun_enemy(o->actor) &&
        o->startRoom == rd_ptr(o->actor, kRoomOff) && gun_arsenal(o->actor) == o->arsenal &&
        skeleton_of(o->actor) == o->skeleton && game_weapon_id(o->actor) == o->id &&
        !gun_reacting(o->actor) && !ragdoll_downed(o->actor) && gun_alive(o->actor, feet)) {
        float gap = hypotf(player[0] - feet[0], player[2] - feet[2]);
        if (!o->id || (o->id >= 3 && gun_empty(o))) {
            // Give the native selector time to finish a holster. A stuck
            // empty hand must not hide a loaded gun carried from the chase.
            chase_stop(o);
            o->stationary += dt;
            if (o->stationary >= .45f && (o->retry -= dt) <= 0) {
                int ok = o->stowedId && (!g_weapon_enabled || gap >= kChaseDrawDistance)
                             ? chase_arm(o, NULL) : gun_melee(o);
                if (!ok)
                    o->retry = .35f;
            }
            return;
        }
        if (o->id >= 3) {
            // A spare chosen by the game already has a clip and a draw
            // animation. Only the combat command is still missing.
            chase_stop(o);
            if ((o->retry -= dt) <= 0 && !chase_arm(o, NULL))
                o->retry = .35f;
            return;
        }
        if (o->pendingMelee) {
            chase_stop(o);
            chase_resume(o, feet, gap, dt);
            return;
        }
        if (o->stowedId) {
            chase_stop(o);
            if (!g_weapon_enabled || gap >= kChaseDrawDistance) {
                o->stationary = 0;
                if ((o->retry -= dt) <= 0 && !o->busy && o->draw <= 0 && !chase_arm(o, NULL))
                    o->retry = .35f;
            } else
                chase_resume(o, feet, gap, dt);
            return;
        }
        // Let an existing roll finish. A melee fighter without a spare
        // already has a native combat state and needs no new destination.
        if (g_gun_count && (g_weapon_enabled || o->chaseSerial))
            slot = chase_target(o, feet, player, dt, &touching);
        if (slot < 0) {
            if (g_weapon_enabled)
                chase_resume(o, feet, gap, dt);
            chase_stop(o);
            return;
        }
    }
    o->stationary = 0;
    if (slot < 0) {
        chase_stop(o);
        return;
    }
    struct GunDrop* d = &g_drop[slot];
    d->runner = o;
    if (touching) {
        if (o->goal && o->goal != slot + 1)
            chase_stop(o);
        return;
    }
    if (!o->chaseSerial) {
        float m[12], dir[3];
        memset(&o->roll, 0, sizeof o->roll);
        o->chaseSerial = d->serial;
        o->goal = slot + 1;
        o->unarmedAnims = o->meleeAnims;
        o->speed = 0;
        // Choose the first clip from the actual route. Starting a run
        // for one tick before turning can apply an entire stride.
        if (character_place(o->actor, m) && weapon_route(slot, feet, player, 0, dir)) {
            o->heading = atan2f(m[6], m[8]);
            float angle = atan2f(dir[0], dir[2]) - o->heading;
            angle = atan2f(sinf(angle), cosf(angle));
            o->motion = fabsf(angle) > 9.f * fminf(dt, .04f) ? (angle < 0 ? 10 : 11) : 2;
        }
        game_log("weapon chase owner %u slot %d id %d distance %.2f", number, slot, d->id, o->approach);
    } else
        o->motion = gun_run(slot, o, feet, player, dt, 0);
}

static const char* chase_combat(void* actor) {
    char skin[64];
    read_text((const char*)rd_ptr(rd_ptr(actor, kSkinOff), kSkinName), skin, sizeof skin);
    if (!_stricmp(skin, "C5_All_Mercenary") || !_stricmp(skin, "C7_All_AesirSecurity") ||
        !_stricmp(skin, "C7_All_KillerSuit"))
        return "this->C_SetStateMachine( MercCombat );";
    return "this->C_SetStateMachine( MobsterCombat );";
}

// Keep the physical item out of the game's weapon selector until the AI
// can leave MeleeCombat. Giving it now triggers a native holster and draw.
static int chase_stow(struct GunOwner* o, const struct GunDrop* d) {
    int id = d->id, active = game_weapon_id(o->actor);
    if (o->stowedId || d->retired || !gun_can_carry(id, d->ammo) ||
        (active != kPipe && active != kBat) || gun_arsenal(o->actor) != o->arsenal ||
        !g_pocket(o->arsenal, NULL, id) || !g_definition(o->arsenal, NULL, id))
        return 0;
    o->stowedId = id;
    o->stowedRounds = d->ammo;
    game_log("weapon stowed owner %u id %d magazine %d from %u", o->number, id, d->ammo, d->number);
    return 1;
}

static int chase_draw(struct GunOwner* o) {
    if (!o->stowedId || !gun_draw_pickup(o->actor, o->stowedId, o->stowedRounds))
        return 0;
    o->stowedId = o->stowedRounds = 0;
    return 1;
}

// The native weapon selector sees everything we gave the actor. Return
// only our temporary item and restore any pre-existing melee ammo flag.
static void chase_put_away(struct GunOwner* o) {
    int id = o->melee.id;
    if (!id || game_weapon_id(o->actor) < 3 || gun_arsenal(o->actor) != o->arsenal)
        return;
    unsigned char* pocket = g_pocket(o->arsenal, NULL, id);
    if (pocket) {
        if (!o->melee.owned)
            g_give(pocket, NULL, id, 0);
        wr(pocket + kInfiniteAmmo, &o->melee.infinite, 1);
        memset(&o->melee, 0, sizeof o->melee);
    }
}

// Validate the receiver before changing the equipped gun or combat AI.
static int chase_arm(struct GunOwner* o, struct GunDrop* d) {
    unsigned sender[2];
    const char* combat = chase_combat(o->actor);
    void* message = gun_combat_message(o, combat, sender);
    int native = o->id >= 3 && !gun_empty(o), ok = 0;
    if (message) {
        __try {
            if (native || (d ? gun_receive(d, o->actor) : chase_draw(o))) {
                chase_put_away(o);
                g_send_pickup(message, sender, NULL, NULL);
                o->pursuit = 0;
                game_log("weapon ranged owner %u id %d source %s sent %s", sender[0], game_weapon_id(o->actor),
                         native ? "native" : d ? "pickup" : "stowed", combat);
                ok = 1;
            }
        } __finally {
            g_free_pickup(message, NULL);
        }
    }
    if (ok) {
        struct GunOwner* armed = gun_record(o->actor);
        if (armed) {
            armed->watchShot = config_log();
            if (!native)
                gun_queue_draw(armed, armed->id);
            else
                armed->rootTail = .16f;
        }
    }
    return ok;
}

// Recheck reach after movement. Max and unarmed owners get first refusal.
static int chase_pickup(int slot, struct GunOwner* o, const float pose[12], const float player[3]) {
    struct GunDrop* d = &g_drop[slot];
    float feet[3];
    int ok;
    if ((o->id != kPipe && o->id != kBat) || o->stowedId || d->runner != o ||
        (o->chaseSerial && (o->chaseSerial != d->serial || o->goal != slot + 1)) ||
        d->ammo <= 0 || game_weapon_id(o->actor) != o->id || !gun_alive(o->actor, feet) ||
        gun_distance(feet, pose + 9) > 1.1f || rd_ptr(o->actor, kRoomOff) != rd_ptr(d->shot, kShotRoomOff) ||
        !weapon_grounded(slot) || !weapon_accessible(slot, feet) || weapon_reach(slot, 0, o->start, feet) > 1)
        return 0;
    if (o->busy || o->draw > 0 ||
        (g_weapon_enabled && hypotf(player[0] - feet[0], player[2] - feet[2]) < kChaseDrawDistance)) {
        ok = chase_stow(o, d);
        chase_stop(o);
        o->retry = 0;
    } else
        ok = chase_arm(o, d);
    if (!ok) {
        o->avoid = slot + 1;
        o->retry = 2.f;
        chase_stop(o);
    }
    return ok;
}

// The game's death script only drops the weapon in hand. Let a carried
// gun fall from belt height, including during a native holster.
static void chase_drop(struct GunOwner* o) {
    struct GunRequest q = {0};
    struct GunOwner item = *o;
    if (!character_place(o->actor, q.pose))
        return;
    item.ledger[0] = o->stowedRounds;
    q.owner = &item;
    q.id = o->stowedId;
    q.disarm = 1;
    q.carried = 1;
    if (!gun_create_item(&q))
        return;
    o->stowedId = o->stowedRounds = 0;
    game_log("weapon stowed drop owner %u id %d magazine %d", o->number, q.id, item.ledger[0]);
}
