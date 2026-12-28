static int chaseCommand, rangedSent, expectMerc, chaseShots;

static void* __fastcall parse_chase_command(const char* text, void* names, const char* owner) {
    const char* melee = "this->C_SetStateMachine( MeleeCombat );";
    chaseCommand = strcmp(text, melee) != 0;
    if (chaseCommand)
        CHECK(!strcmp(text, expectMerc ? "this->C_SetStateMachine( MercCombat );"
                                      : "this->C_SetStateMachine( MobsterCombat );"));
    return parse_actor_command(melee, names, owner);
}

static void __fastcall send_chase_command(void* message, const unsigned* sender, void* locals, void* context) {
    if (!chaseCommand) {
        send_actor_command(message, sender, locals, context);
        return;
    }
    CHECK(message == ai_message && ai_pending && !wrong_target && sender[0] == 123 && sender[1] == 29);
    CHECK(game_weapon_id(actor) >= 3 && gun_clip(arsenal, 0) > 0);
    ++rangedSent;
}

static void __fastcall chase_shot(void* sys, void* edx, void* msg, unsigned owner, void* here, const float* from,
                                 const float* at, const float* axes, void* extra) {
    CHECK(owner == 123 && !strcmp((char*)msg + kCreateName, "bullet_beretta"));
    ++chaseShots;
}

static void chase_frame(float dt) {
    unsigned char action[kChoiceBytes] = {0}, legs[kChoiceBytes] = {0};
    int id = game_weapon_id(actor);
    *(int*)(action + kChoiceNumber) = 310 + id;
    *(int*)(legs + kChoiceNumber) = id == kBat ? 142 : 2;
    guns_actor(actor);
    play_detour(image + 100, NULL, action, legs, 1, 2);
    ragdoll_advance(dt);
    if (g_drop[0].shot)
        CHECK(gun_in_flight(flying));
    guns_frame(dt);
}

static void chase_start(int melee, int fps) {
    float line[] = {0, 1.2f, -1}, way[] = {0, 0, 1};
    fallback_scene(3);
    expectMerc = melee == kBat;
    rangedSent = chaseShots = 0;
    *(const char**)(skin + kSkinName) = expectMerc ? "C5_All_Mercenary" : "C1_All_Johnny";
    *(float*)(image + kPlaceOff + 44) = -1;
    if (melee)
        flags[melee] = 1;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && g_gun_count == 1);
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
    float* pos = (float*)(actor + kPlaceOff);
    pos[0] = pos[8] = -1.f; // face Max during the melee attack
    for (int i = 0; i < 2 * fps; ++i)
        chase_frame(1.f / fps);
    pos[0] = pos[8] = 1.f;
    if (!melee)
        melee = game_weapon_id(actor);
    CHECK((melee == kPipe || melee == kBat) && ai_sent == 1 && !rangedSent && game_weapon_id(actor) == melee);
    CHECK(gun_lookup(123)->pursuit && !gun_lookup(123)->goal && weapon_grounded(0));
    CHECK(!g_drop[0].runner && !g_drop[0].recover && g_drop[0].ammo == 3);
}

static void chase_rearm(int melee, int fps, int stow) {
    float* pos = (float*)(actor + kPlaceOff);
    float* player = (float*)(image + kPlaceOff);
    float dt = 1.f / fps;
    int before = consumed, rolls = 0;
    unsigned char state[64] = {0}, message[0x60] = {0};
    struct GunOwner* o;
    int choice = -1;
    chase_start(melee, fps);
    o = gun_lookup(123);
    if (melee == kBat) {
        g_drop[0].actor = image + 0x1000;
        g_drop[0].number = *(unsigned*)(flying + kShotOwnerOff) = 124;
    }
    CHECK(g_drop[0].id == 3);
    // At medium range a pursuer can already roll towards an item.
    player[11] = stow ? 5.99f : 10.f;
    for (int i = 0; i < fps && !o->goal; ++i)
        chase_frame(dt);
    CHECK(o->goal == 1 && g_drop[0].runner == o && game_weapon_id(actor) == melee);
    player[11] = 10;
    for (int i = 0; i < fps * 3 && g_gun_count; ++i) {
        int rolling = o->motion == kGunRoll;
        float z = pos[11];
        chase_frame(dt);
        if (!rolling && o->motion == kGunRoll) {
            ++rolls;
            if (stow)
                player[11] = 7; // Max gets closer while the enemy is rolling.
        }
        CHECK(pos[11] >= z && pos[11] - z < dt * 4.65f + .001f);
    }
    CHECK(rolls == 1 && consumed == before + 1 && !g_gun_count && !ai_pending);
    // Both the immediate draw and the stowed pickup clear the roll goal.
    // Neither may add the clip's root offset on the following tick.
    {
        float z = pos[11];
        CHECK(o->rollTail > 0 && guns_actor(actor) == o);
        pos[11] += 3.5f;
        guns_frame(dt);
        CHECK(fabsf(pos[11] - z) < .001f);
    }
    if (stow) {
        CHECK(!rangedSent && o->pursuit && o->stowedId == 3 && o->stowedRounds == 3);
        CHECK(!o->chaseSerial && !o->goal && !o->motion && o->draw <= 0);
        CHECK(game_weapon_id(actor) == melee && gun_clip(arsenal, 0) == 1 && *(int*)pocket[3] == 22 && !flags[3]);
        player[11] = pos[11] + 5.99f;
        for (int i = 0; i < fps; ++i)
            chase_frame(dt);
        CHECK(!rangedSent && !o->playing[0] && !o->playing[1] && !o->unarmedAnims);
        // The last physical item is gone. Distance alone now triggers draw.
        player[9] = pos[9] + 6.f;
        player[11] = pos[11];
        chase_frame(dt);
    }
    CHECK(rangedSent == 1 && !o->stowedId && flags[3] && !flags[4] && *(int*)pocket[3] == 22);
    CHECK(game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3 && o->draw > 0 && !o->pursuit);
    CHECK(!o->goal && !o->lostWeapon && !o->chaseSerial && o->hadAmmo);
    *(void**)(state + 0x0c) = image;
    *(void**)(state + 0x10) = actor + 0x22e;
    *(void**)(state + 0x19) = arsenal;
    CHECK(gun_choose(state, NULL, &choice) && choice == 45 && o->draw == 0);
    for (int i = 0; i < fps / 2; ++i)
        chase_frame(dt);
    // Let the game's next firing message through with the recovered clip.
    g_gun_create = chase_shot;
    *(void**)message = image + kCreateMessageVtableRva;
    strcpy_s((char*)message + kCreateName, 28, melee == kPipe ? "bullet_leadpipe" : "bullet_baseballbat");
    gun_create(system_object, NULL, message, 123, room, pos + 9, pos + 9, pos, NULL);
    CHECK(!chaseShots && o->ledger[0] == 3);
    strcpy_s((char*)message + kCreateName, 28, "bullet_beretta");
    gun_load_clip(arsenal, 0, 2);
    gun_create(system_object, NULL, message, 123, room, pos + 9, pos + 9, pos, NULL);
    CHECK(chaseShots == 1 && o->ledger[0] == 2 && !o->watchShot);
    chase_frame(dt);
    CHECK(!o->playing[0] && !o->playing[1] && !o->unarmedAnims && rangedSent == 1 && ai_sent == 1);
}

static int chase_scan(struct GunOwner* o, float z) {
    float here[] = {0, 0, 0}, max[] = {0, 0, z};
    int touching;
    struct GunOwner copy = *o;
    copy.search = 0;
    copy.startRoom = room;
    return chase_target(&copy, here, max, 1.f / 60, &touching);
}

static void chase_stow_close(int melee, int fps) {
    float pose[12], dt = 1.f / fps;
    float* pos = (float*)(actor + kPlaceOff);
    float* player = (float*)(image + kPlaceOff);
    int before = consumed;
    chase_start(melee, fps);
    struct GunOwner* o = gun_lookup(123);
    CHECK(weapon_pose(0, pose));
    // The gun is behind the attacker and Max is within striking distance.
    player[9] = pos[9] = pose[9];
    pos[11] = pose[11] + .4f;
    player[11] = pos[11] + 1.3f;
    if (melee == kBat)
        gun_queue_draw(o, melee);
    for (int i = 0; i < fps && g_gun_count; ++i)
        chase_frame(dt);
    CHECK(!g_gun_count && consumed == before + 1 && !rangedSent && o->stowedId == 3);
    CHECK(!o->goal && !o->motion && !o->unarmedAnims && pos[11] == pose[11] + .4f);
    CHECK(melee_reaches(o) && *(int*)(meleePose[0] + kChoiceNumber) == 310 + melee);
    CHECK(game_weapon_id(actor) == melee && gun_clip(arsenal, 0) == 1 && *(int*)pocket[3] == 22);
    // The game can select any usable firearm on the next AI tick.
    // Reproduce that choice without sending a ranged AI command.
    for (int i = 0; i < fps; ++i) {
        if (game_weapon_id(actor) == melee && flags[3] && gun_reserve(arsenal, 3) == 1)
            CHECK(gun_equip(actor, 3));
        chase_frame(dt);
    }
    CHECK(game_weapon_id(actor) == melee && !rangedSent && o->pursuit && o->stowedId == 3 && !flags[3] && !flags[4]);
    // Max leaves striking distance after the pickup. Keep the arms in
    // phase with the running legs until it is time to draw the pistol.
    player[11] = pos[11] + 4.f;
    for (int i = 0; i < fps / 2; ++i) {
        int run = melee == kBat ? 142 : 2;
        chase_frame(dt);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == run && *(int*)(meleePose[1] + kChoiceNumber) == run);
        CHECK(meleePose[0][kChoiceStarts] == !i && !meleePose[0][kChoiceSpeaks]);
        CHECK(!meleePose[1][kChoiceStarts] && !meleePose[1][kChoiceSpeaks]);
        CHECK(o->stowedId == 3 && o->id == melee && !rangedSent);
    }
    player[11] = pos[11] + 7.f;
    knocked_down = 1;
    chase_frame(dt);
    knocked_down = 0;
    firing_mask = 0;
    chase_frame(dt);
    firing_mask = -1;
    CHECK(!rangedSent && game_weapon_id(actor) == melee && o->stowedId == 3);
    wrong_target = 1;
    chase_frame(dt);
    CHECK(!ai_pending && !rangedSent && o->retry > 0 && o->stowedId == 3 && *(int*)pocket[3] == 22 && !flags[3]);
    wrong_target = 0;
    for (int i = 0; i < fps; ++i)
        chase_frame(dt);
    CHECK(rangedSent == 1 && !o->pursuit && !o->stowedId && consumed == before + 1);
    CHECK(game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3 && *(int*)pocket[3] == 22 && !flags[4]);
}

static void chase_stow_death(int holster) {
    float pose[12];
    float* pos = (float*)(actor + kPlaceOff);
    float* player = (float*)(image + kPlaceOff);
    chase_start(kPipe, 60);
    struct GunOwner* o = gun_lookup(123);
    CHECK(weapon_pose(0, pose));
    player[9] = pos[9] = pose[9];
    player[11] = pos[11] = pose[11]; // coincident positions, no direction for steering
    for (int i = 0; i < 20 && g_gun_count; ++i)
        chase_frame(1.f / 60);
    CHECK(!g_gun_count && o->stowedId == 3 && !rangedSent);
    if (holster)
        CHECK(gun_equip(actor, 0));
    guns_death(actor);
    CHECK(g_gun_count == 1 && !o->stowedId && !rangedSent && game_weapon_id(actor) == (holster ? 0 : kPipe));
    CHECK(!flags[3] && *(int*)pocket[3] == 22);
    CHECK(g_drop[0].id == 3 && g_drop[0].ammo == 3 && !g_drop[0].recover && !weapon_gripped(0));
    guns_death(actor);
    CHECK(g_gun_count == 1);
    guns_clear();
}

static void chase_native_spare(int melee, int fps) {
    float dt = 1.f / fps;
    chase_start(melee, fps);
    struct GunOwner* o = gun_lookup(123);
    gun_forget(0);
    CHECK(!g_gun_count && o->pursuit);
    if (melee == kBat) {
        CHECK(gun_equip(actor, 0));
        chase_frame(dt);
        CHECK(o->pursuit && !rangedSent);
    }
    // The engine has already equipped and loaded a different weapon.
    // Returning to ranged AI must leave that weapon and its ammo alone.
    flags[5] = 1;
    *(int*)pocket[5] = 9;
    CHECK(gun_equip(actor, 5) && gun_clip(arsenal, 0) == 9);
    *(float*)(image + kPlaceOff + 44) = 8.f;
    knocked_down = 1;
    chase_frame(dt);
    knocked_down = 0;
    CHECK(!rangedSent && o->pursuit && !o->goal && !o->motion);
    wrong_target = 2;
    chase_frame(dt);
    CHECK(!rangedSent && !ai_pending && o->pursuit && o->retry > 0);
    wrong_target = 0;
    for (int i = 0; i < fps; ++i)
        chase_frame(dt);
    CHECK(rangedSent == 1 && !o->pursuit && !o->draw && ai_sent == 1);
    CHECK(game_weapon_id(actor) == 5 && gun_clip(arsenal, 0) == 9 && !*(int*)pocket[5]);
}

static void chase_candidates(void) {
    unsigned char other[0x300] = {0};
    struct GunDrop* d = &g_drop[1];
    struct GunOwner* o;
    float pose[12], still[3] = {0};
    chase_start(kPipe, 60);
    o = gun_lookup(123);
    CHECK(chase_scan(o, 8) == 0 && chase_scan(o, -8) == -1);
    // The nearer gun has a higher slot. It lands a little off the path.
    rooms_identity(pose);
    pose[9] = .55f;
    pose[10] = .17f;
    pose[11] = 1.65f;
    CHECK(weapon_spawn(1, 3, pose, still, NULL));
    fake_init(other, NULL, 101, round_type, room, pose + 9, pose + 9, pose);
    d->shot = other;
    d->type = round_type;
    d->number = 101;
    d->serial = ++g_dropSerial;
    d->id = 3;
    d->ammo = 6;
    for (int i = 0; i < 80; ++i)
        ragdoll_advance(1.f / 60);
    CHECK(weapon_grounded(1) && chase_scan(o, 8) == 1);
    {
        struct GunOwner approaching = *o;
        int touching;
        float max[] = {0, 0, 8}, at[] = {.55f, 0, 1.65f};
        memcpy(approaching.start, at, sizeof at);
        approaching.startRoom = room;
        approaching.search = 0;
        approaching.goal = 1;
        approaching.chaseSerial = g_drop[0].serial;
        CHECK(chase_target(&approaching, at, max, 1.f / 60, &touching) == 1 && touching);
    }
    d->runner = o;
    CHECK(chase_scan(o, 8) == 0);
    d->runner = NULL;
    d->ammo = 0;
    CHECK(chase_scan(o, 8) == 0);
    d->ammo = 6;
    for (d->id = 12; d->id <= 13; ++d->id)
        CHECK(chase_scan(o, 8) == 0);
    d->id = 3;
    g_drop[0].ammo = 0;
    float here[] = {0, 0, 0}, side[] = {8, 0, 0};
    int touching;
    CHECK(chase_target(o, here, side, 1.f / 60, &touching) == -1);
    // A replacement in the same slot must not inherit a running roll.
    o->chaseSerial = d->serial;
    o->goal = 2;
    d->serial = ++g_dropSerial;
    CHECK(chase_scan(o, 8) == -1);
    guns_clear();
}

static void chase_interruptions(void) {
    const float dt = 1.f / 60;
    float* pos = (float*)(actor + kPlaceOff);
    float* player = (float*)(image + kPlaceOff);
    struct GunOwner* o;
    float pose[12];
    chase_start(kBat, 60);
    o = gun_lookup(123);
    player[11] = 8;
    knocked_down = 1;
    chase_frame(dt);
    CHECK(!o->goal);
    knocked_down = 0;
    for (int i = 0; i < 8; ++i)
        chase_frame(dt);
    CHECK(o->goal == 1);
    player[11] = pos[11] + 2.95f;
    chase_frame(dt);
    CHECK(!o->goal && !o->motion && !g_drop[0].runner && o->pursuit && game_weapon_id(actor) == kBat);
    player[11] = 8;
    for (int i = 0; i < 15; ++i)
        chase_frame(dt);
    CHECK(o->goal == 1 && weapon_pose(0, pose));
    // Max gets there while the enemy is still approaching.
    *(void**)(image + kArsenal) = arsenal;
    player[9] = pose[9];
    player[11] = pose[11];
    for (int i = 0; i < 3; ++i)
        chase_frame(dt);
    CHECK(!g_gun_count && !rangedSent && !o->goal && !o->motion && o->pursuit && game_weapon_id(actor) == kBat);
    *(void**)(image + kArsenal) = NULL;
    chase_start(kPipe, 60);
    player[11] = 10;
    wrong_target = 1;
    for (int i = 0; i < 100; ++i)
        chase_frame(dt);
    o = gun_lookup(123);
    CHECK(!rangedSent && !ai_pending && !o->goal && o->avoid == 1);
    CHECK(g_gun_count == 1 && g_drop[0].ammo == 3 && !flags[3] && game_weapon_id(actor) == kPipe);
    wrong_target = 0;
    // Do not restart a failed approach, but retry a transient command
    // failure if the gun is already within reach.
    CHECK(weapon_pose(0, pose));
    pos[9] = pose[9];
    pos[11] = pose[11];
    player[11] = pos[11] + 8;
    for (int i = 0; i < 14 && g_gun_count; ++i)
        chase_frame(dt);
    CHECK(!g_gun_count && rangedSent == 1 && o->id == 3 && !o->pursuit);
    float z = pos[11];
    CHECK(guns_actor(actor) == o);
    pos[11] -= 1.6f;
    guns_frame(dt);
    CHECK(fabsf(pos[11] - z) < .001f);
    // Native melee characters do not acquire a new state machine on spawn.
    fallback_scene(kPipe);
    rangedSent = 0;
    CHECK(!gun_lookup(123)->pursuit);
    flags[5] = 1;
    *(int*)pocket[5] = 9;
    CHECK(gun_equip(actor, 5));
    chase_frame(dt);
    CHECK(!rangedSent && !gun_lookup(123)->pursuit);
}

static void chase_turn_first(int fps) {
    float dt = 1.f / fps;
    float* pos = (float*)(actor + kPlaceOff);
    float* player = (float*)(image + kPlaceOff);
    chase_start(kBat, fps);
    struct GunOwner* o = gun_lookup(123);
    player[11] = 9;
    pos[0] = pos[8] = cosf(.55f);
    pos[6] = sinf(.55f);
    pos[2] = -pos[6];
    o->search = 0;
    chase_frame(dt);
    CHECK(o->goal == 1 && o->motion == 10 && pos[11] == 0);
    int runs = 0;
    for (int i = 0; i < fps / 2 && !runs; ++i) {
        unsigned char run[kChoiceBytes] = {0};
        *(int*)(run + kChoiceNumber) = 142;
        guns_actor(actor);
        play_detour(image + 100, NULL, run, run, 0, 0);
        CHECK(*(int*)(meleePose[1] + kChoiceNumber) == (o->motion == 10 ? 10 : 142));
        if (o->motion == 2) {
            ++runs;
            CHECK(meleePose[1][kChoiceStarts] && meleePose[1][kChoiceSpeaks]);
            CHECK(*(int*)(meleePose[1] + kChoiceMessageNumber) == 12);
        }
        guns_frame(dt);
        CHECK(runs ? pos[11] > 0 : pos[11] == 0);
    }
    CHECK(runs == 1);
}

static void chase_second_disarm(int stock, int fps) {
    float line[] = {0, 1.2f, -1}, way[] = {0, 0, 1};
    float *pos = (float*)(actor + kPlaceOff), *player = (float*)(image + kPlaceOff);
    float pose[12], dt = 1.f / fps;
    chase_start(stock ? kPipe : 0, fps);
    struct GunOwner* o = gun_lookup(123);
    int melee = o->id;
    CHECK(o->melee.owned == stock && o->melee.id == melee && weapon_pose(0, pose));
    pos[9] = player[9] = pose[9];
    pos[11] = pose[11];
    player[11] = pos[11] + 8;
    for (int i = 0; i < fps && g_gun_count; ++i)
        chase_frame(dt);
    CHECK(rangedSent == 1 && !g_gun_count && !o->pursuit && o->id == 3 && !o->melee.id);
    CHECK(flags[melee] == stock && !pocket[melee][kInfiniteAmmo] && gun_clip(arsenal, 0) == 3);
    player[11] = pos[11] + 1.f;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && o->closeDisarm && !o->id);
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
    if (stock) {
        // Native auto-select of a pre-existing pipe still needs MeleeCombat.
        CHECK(gun_equip(actor, melee));
        wrong_target = 1;
        chase_frame(dt);
        CHECK(o->pendingMelee && ai_sent == 1 && !ai_pending && !o->goal);
        wrong_target = 0;
    }
    for (int i = 0; i < fps; ++i)
        chase_frame(dt);
    CHECK(ai_sent == 2 && rangedSent == 1 && o->pursuit && !o->pendingMelee && !o->lostWeapon);
    CHECK((o->id == kPipe || o->id == kBat) && !o->motion && !o->goal);
}

static void chase_standstill(int fps, int stowed) {
    float *pos = (float*)(actor + kPlaceOff), *player = (float*)(image + kPlaceOff);
    float pose[12], dt = 1.f / fps;
    chase_start(kBat, fps);
    struct GunOwner* o = gun_lookup(123);
    if (stowed) {
        CHECK(weapon_pose(0, pose));
        pos[9] = player[9] = pose[9];
        pos[11] = pose[11];
        player[11] = pos[11] + 1;
        for (int i = 0; i < fps && g_gun_count; ++i)
            chase_frame(dt);
        CHECK(o->stowedId == 3 && o->stowedRounds == 3);
    } else
        gun_forget(0);
    CHECK(!g_gun_count);
    player[11] = pos[11] + 5;
    for (int i = 0; i < 2 * fps; ++i) {
        pos[11] += dt;
        chase_frame(dt);
    }
    CHECK(ai_sent == 1 && !rangedSent);
    knocked_down = 1;
    for (int i = 0; i < 2 * fps; ++i)
        chase_frame(dt);
    knocked_down = 0;
    CHECK(ai_sent == 1 && !rangedSent);
    float z = pos[11];
    for (int i = 0; i < 2 * fps; ++i)
        chase_frame(dt);
    CHECK(ai_sent == 2 && !rangedSent && !ai_pending && o->pursuit && pos[11] == z);
    player[11] = pos[11] + 1.5f;
    for (int i = 0; i < 3 * fps; ++i)
        chase_frame(dt);
    CHECK(ai_sent == 2 && !rangedSent && game_weapon_id(actor) == kBat);
    player[11] = pos[11] - 1.5f;
    for (int i = 0; i < 2 * fps; ++i)
        chase_frame(dt);
    CHECK(ai_sent == 3 && !rangedSent && !melee_reaches(o) && pos[11] == z);
    if (stowed) {
        // A brief native holster must not lose the saved clip. Resume
        // ranged combat even if the native selector never finishes.
        CHECK(gun_equip(actor, 0));
        player[11] = pos[11] + 7;
        chase_frame(dt);
        CHECK(!rangedSent && o->stowedId == 3 && !o->id);
        for (int i = 0; i < fps; ++i)
            chase_frame(dt);
        CHECK(rangedSent == 1 && !o->pursuit && !o->stowedId && o->id == 3 && gun_clip(arsenal, 0) == 3);
    }
}

static void chase_toggle_weapons(int enabled) {
    CHECK(config_menu_set(MENU_WEAPONS, (float)enabled));
    game_menu_changed(MENU_WEAPONS);
    CHECK(config_weapon_physics() == enabled && g_weapon_enabled == enabled);
}

static void chase_toggle_test(void) {
    const float dt = 1.f / 60;
    float *pos = (float*)(actor + kPlaceOff), *player = (float*)(image + kPlaceOff), pose[12];
    int before = consumed;
    int wasReady = g_ready.weapons;
    g_ready.weapons = 1;
    guns_clear();
    g_weapon_enabled = 0;
    chase_toggle_weapons(0);
    CHECK(!guns_running());
    chase_toggle_weapons(1);
    chase_start(kBat, 60);
    player[11] = 10;
    for (int i = 0; i < 120 && gun_lookup(123)->motion != kGunRoll; ++i)
        chase_frame(dt);
    CHECK(gun_lookup(123)->motion == kGunRoll);
    chase_toggle_weapons(0);
    CHECK(guns_running() && gun_in_flight(flying));
    for (int i = 0; i < 180 && guns_running(); ++i) {
        float z = pos[11];
        chase_frame(dt);
        CHECK(fabsf(pos[11] - z) < dt * 4.65f + .001f);
    }
    CHECK(!guns_running() && rangedSent == 1 && consumed == before + 1);
    CHECK(game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3 && !gun_release(actor, 0));
    chase_toggle_weapons(1);
    CHECK(guns_running() && gun_release(actor, 0) && g_gun_count == 1);

    // A ground item outlives the controller. No new chase, and Max can
    // still collect exactly one gun with its original three rounds.
    before = consumed;
    chase_start(kPipe, 60);
    chase_toggle_weapons(0);
    player[11] = 10;
    for (int i = 0; i < 60; ++i)
        chase_frame(dt);
    CHECK(!g_gun_finishing && guns_running() && !g_drop[0].runner && weapon_pose(0, pose));
    CHECK(consumed == before && !rangedSent && game_weapon_id(actor) == kPipe);
    *(void**)(image + kArsenal) = arsenal;
    player[9] = pose[9];
    player[11] = pose[11];
    chase_frame(dt); // Discontinuous movement resets the pickup sweep.
    chase_frame(dt);
    CHECK(!guns_running() && consumed == before + 1 && flags[3] && *(int*)pocket[3] == 25);
    *(void**)(image + kArsenal) = NULL;
    chase_toggle_weapons(1);

    // The enemy already picked up the real item. Either finish the draw
    // or drop that same magazine if the owner dies before the next tick.
    for (int death = 0; death <= 1; ++death) {
        chase_start(kPipe, 60);
        struct GunOwner* o = gun_lookup(123);
        CHECK(weapon_pose(0, pose));
        player[9] = pos[9] = pose[9];
        player[11] = pos[11] = pose[11];
        for (int i = 0; i < 20 && g_gun_count; ++i)
            chase_frame(dt);
        CHECK(o->stowedId == 3 && o->stowedRounds == 3 && !g_gun_count);
        before = consumed;
        chase_toggle_weapons(0);
        CHECK(guns_running() && !config_hold_weapon_on_death());
        if (death) {
            guns_death(actor);
            CHECK(!o->stowedId && g_gun_count == 1 && gun_in_flight(flying) && g_drop[0].ammo == 3);
            // Reuse of the same pool address ends the old association.
            gun_init(flying, NULL, 765, skin, room, pose + 9, pose + 9, pose);
            CHECK(!g_gun_count && !weapon_pose(0, pose));
        } else {
            for (int i = 0; i < 120 && guns_running(); ++i)
                chase_frame(dt);
            CHECK(!guns_running() && !o->stowedId && !o->pursuit && rangedSent == 1);
            CHECK(game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3 && *(int*)pocket[3] == 22);
        }
        CHECK(consumed == before);
        chase_toggle_weapons(1);
    }
    g_ready.weapons = wasReady;
    if (!failed)
        puts("weapon toggle across a roll, ground pickup, stowed draw, death and projectile reuse ok");
}

static void chase_test(void) {
    ParseActorMessageFn parse = g_parse_actor;
    ParseMessageFn notices = g_parse_pickup;
    DispatchMessageFn send = g_send_pickup;
    ThisFn release = g_free_pickup;
    WeaponChoiceFn choose = g_weapon_choice;
    PlayFn play = g_play;
    const int rates[] = {25, 30, 60, 144};
    g_parse_actor = parse_chase_command;
    g_parse_pickup = NULL; // The fake dispatcher only accepts NPC commands.
    g_send_pickup = send_chase_command;
    g_free_pickup = free_actor_command;
    g_weapon_choice = test_choice;
    g_play = melee_capture;
    for (int i = 0; i < 4; ++i) {
        for (int stow = 0; stow <= 1; ++stow) {
            chase_rearm(kPipe, rates[i], stow);
            chase_rearm(kBat, rates[i], stow);
        }
        chase_stow_close(kPipe, rates[i]);
        chase_stow_close(kBat, rates[i]);
        chase_native_spare(kPipe, rates[i]);
        chase_native_spare(kBat, rates[i]);
        chase_turn_first(rates[i]);
        for (int scenario = 0; scenario < 2; ++scenario) {
            chase_second_disarm(scenario, rates[i]);
            chase_standstill(rates[i], scenario);
        }
    }
    chase_stow_death(0);
    chase_stow_death(1);
    chase_candidates();
    chase_interruptions();
    chase_toggle_test();
    guns_clear();
    g_play = play;
    g_weapon_choice = choose;
    g_free_pickup = release;
    g_send_pickup = send;
    g_parse_actor = parse;
    g_parse_pickup = notices;
    if (!failed)
        puts("pipe and bat: running pose, pickup, second disarm, chase, holster and ranged fire at 25/30/60/144 FPS ok");
}
