/* Fake the engine's two timed clips. The native actor must advance until
   both have ended, then pause for the remainder of the physical rise. */
static int pending_dodge, dodge_ticks, dodge_rises, dodge_launches;

int test_dodge_pending(void* who) {
    return who == actor && pending_dodge;
}

void test_dodge_progress(void* who, int clip) {
    CHECK(who == actor && knocked_down && pending_dodge);
    pending_dodge = clip;
}

static void __fastcall dodge_jump(void* who, void* edx, void* message) {
    ++dodge_launches;
}

static void __fastcall dodge_evaluate(void* evaluator, void* edx) {
    int* clip = (int*)(pf_dodge + kStateClip);
    CHECK(evaluator == pf_eval && !pf_shoot[0x0a]);
    CHECK(!g_prone.player && !pf_input[kConfirmed]);
    if (*clip < 34 && pf_props[kCanGetUp]) {
        CHECK(pf_dodge[kStateDone]);
        ++dodge_rises;
        *clip = 37;
        pf_dodge[kStateDone] = 0;
    } else if (*clip >= 34 && pf_dodge[kStateDone]) {
        *clip = 0;
        pf_dodge[kStateActive] = 0;
    }
}

static void __fastcall dodge_tick(void* who, void* edx, void* time) {
    CHECK(who == actor && pending_dodge && knocked_down);
    ++dodge_ticks;
    if (dodge_ticks == 1)
        jump_detour(who, NULL, NULL);  // a late launch must not lift Max twice
    prone_evaluate(pf_eval, NULL);
    ((float*)(actor + kPlaceOff))[9] += .04f;
}

static void interrupted_dodge_test(void) {
    float* place = (float*)(actor + kPlaceOff);
    int i;
    g_ready.prone = g_knock_enabled = 1;
    g_character_tick = dodge_tick;
    g_jump_start = dodge_jump;
    g_set_place = fake_place;
    g_refresh = fake_refresh;
    for (i = 0; i < 4; ++i) {
        g_prone_enabled = i & 1;
        g_prone_evaluate = pf_original;
        pf_start(i & 1 ? 9 : 14, PF_FIRE);
        if (i == 1)
            pf_frame(PF_HOLD, PF_FIRE);
        *(void**)(actor + kRoomOff) = room;
        rooms_identity(place);
        dodge_ticks = dodge_rises = dodge_launches = 0;
        knocked_down = 1;
        g_prone_evaluate = dodge_evaluate;
        pf_props[kAirborne] = (i == 0);
        pf_props[kCanGetUp] = pf_dodge[kStateDone] = 0;
        *(int*)(pf_dodge + kStateClip) = pending_dodge = i == 3 ? 36 : 28;
        character_tick_detour(actor, NULL, NULL);
        CHECK(dodge_ticks == 1 && !dodge_launches && !dodge_rises && !g_interrupted_dodge);
        CHECK(pf_shoot[0x0a] && !pf_dodge[kStateDone] && place[9] == 0);
        pf_props[kAirborne] = 0;
        pf_props[kCanGetUp] = 1;
        character_tick_detour(actor, NULL, NULL);
        CHECK(dodge_ticks == 2 && pending_dodge >= 34 && dodge_rises == (i != 3));
        pf_dodge[kStateDone] = 1;
        character_tick_detour(actor, NULL, NULL);
        CHECK(dodge_ticks == 3 && !pending_dodge && !pf_dodge[kStateActive]);
        character_tick_detour(actor, NULL, NULL);
        CHECK(dodge_ticks == 3 && !g_prone.player && !g_interrupted_dodge);
        CHECK(place[9] == 0 && gun_clip(arsenal, 0) == 3 && pf_shoot[0x0a]);
        knocked_down = 0;
    }
    g_prone_enabled = 1;
    g_prone_evaluate = pf_original;
    pf_start(3, PF_FIRE);
    pf_frame(PF_HOLD, PF_FIRE); // a new, uninterrupted dive still allows prone fire
    jump_detour(actor, NULL, NULL);
    CHECK(dodge_launches == 1);
    prone_reset();
    g_player = g_jump_player = NULL;
    g_ready.prone = g_prone_enabled = g_knock_enabled = 0;
    g_jump_start = NULL;
    g_character_tick = NULL;
    g_set_place = NULL;
    g_refresh = NULL;
    if (!failed)
        puts("blast during shoot dodge and native get-up test ok");
}
