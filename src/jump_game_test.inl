/* A native character tick may be split by a C_Jump animation message. */
struct TestJumpTime {
    void* vtable;
    float dt, end, rate, real;
};
static float jump_impulse, jump_y;
static int jump_calls;

static void __fastcall launch_test_jump(void* who, void* edx, void* message) {
    *(float*)((unsigned char*)who + kGravityOff + kVelocityY) += *(float*)message;
    *(float*)((unsigned char*)who + kJumpTimerOff) = .5f;
    ++jump_calls;
}

static void __fastcall tick_test_jump(void* who, void* edx, void* time) {
    unsigned char* motion = (unsigned char*)who + kGravityOff;
    struct TestJumpTime slice = *(struct TestJumpTime*)time;
    float *velocity = (float*)(motion + kVelocityY), g = *(float*)(motion + kGravityY);
    if (jump_impulse > 0) {
        jump_detour(who, NULL, &jump_impulse);
        slice.dt *= .5f;
    }
    if (!slice.dt)
        return;
    float dy = slice.dt * (*velocity + .5f * g * slice.dt);
    float delta[] = { .25f, dy, -.75f };
    float integrated = *velocity + g * slice.dt;
    *velocity = integrated;
    jump_displacement(motion, delta, (unsigned char*)&slice);
    CHECK(*velocity == integrated && delta[0] == .25f && delta[2] == -.75f);
    jump_y = delta[1];
    *(float*)((unsigned char*)who + kJumpTimerOff) -= slice.dt;
}

static void jump_game_test(const wchar_t* ini) {
    static unsigned char player[sizeof actor];
    unsigned char skin[0x80] = {0};
    const char** name = (const char**)(skin + kSkinName);
    const char* vinnie = "Gognitti_Vinnie";
    struct TestJumpTime frame = { image + kTimeVtableRva, 0, 0, 1, 0 };
    float* vy = (float*)(actor + kGravityOff + kVelocityY);
    static const float rates[] = { 30, 60, 120, 144, 240, 360 };
    setup(0);
    config_load(ini);
    g_player = player;
    *(float*)(player + kHealthOff) = *(float*)(actor + kHealthOff) = 100;
    *(void**)(actor + kSkinOff) = skin;
    g_ready.jump = 1;
    g_character_tick = tick_test_jump;
    g_jump_start = launch_test_jump;
    for (int on = 0; on <= 1; ++on) {
        CHECK(config_menu_set(MENU_FPS, (float)on));
        game_menu_changed(MENU_FPS);
        for (int i = 0; i < sizeof rates / sizeof rates[0]; ++i) {
            frame.real = 1.f / rates[i];
            frame.rate = i % 2 ? .4f : 1.f;
            frame.dt = frame.real * frame.rate;
            for (int test = 0; test < 4; ++test) {
                *name = test == 1 ? "gognitti_vinnie_custom" : test == 2 ? "lupino_jack" : vinnie;
                jump_impulse = test == 3 ? 3.f : 6.f;
                *vy = 0;
                jump_calls = 0;
                character_tick_detour(actor, NULL, &frame);
                float step = on && !test && rates[i] > 60 ? frame.rate / 60.f : frame.dt * .5f;
                CHECK(fabsf(jump_y - jump_impulse * step) < 1.e-6f);
                CHECK(jump_calls == 1 && *vy == jump_impulse && !g_jump_frame);
            }
        }
    }
    // Let Vinnie and Max take off in consecutive ticks, then move Vinnie
    // again. The two advances must be repaid independently.
    *name = vinnie;
    frame.dt = frame.real = 1.f / 144;
    frame.rate = 1;
    jump_impulse = 6;
    *vy = 0;
    character_tick_detour(actor, NULL, &frame);
    CHECK(g_vinnie_jump.actor == actor && !g_jump.actor);
    float advance = g_vinnie_jump.rise.advance;
    CHECK(advance > 0);
    jump_impulse = 4.5f;
    character_tick_detour(player, NULL, &frame);
    CHECK(g_jump.actor == player && g_vinnie_jump.actor == actor);
    float other = g_jump.rise.advance;
    jump_impulse = 0;
    character_tick_detour(actor, NULL, &frame);
    CHECK(g_vinnie_jump.rise.advance < advance && g_jump.rise.advance == other);
    game_menu_loaded_save();
    CHECK(!g_jump.actor && !g_vinnie_jump.actor);

    // A timer without the event, even on Vinnie, cannot arm the correction.
    *(float*)(actor + kJumpTimerOff) = .5f;
    character_tick_detour(actor, NULL, &frame);
    CHECK(jump_y == frame.dt * *vy && !g_vinnie_jump.actor);
    jump_impulse = 6;
    *vy = 0;
    character_tick_detour(actor, NULL, &frame);
    CHECK(g_vinnie_jump.actor == actor);
    CHECK(config_menu_set(MENU_FPS, 0));
    game_menu_changed(MENU_FPS);
    CHECK(!g_vinnie_jump.actor);
    CHECK(config_menu_set(MENU_FPS, 1));
    game_menu_changed(MENU_FPS);
    frame.dt = 0;
    *vy = 0;
    character_tick_detour(actor, NULL, &frame);
    CHECK(g_vinnie_jump.actor == actor && g_vinnie_jump.pending);
    jump_impulse = 0;
    frame.dt = frame.real;
    character_tick_detour(actor, NULL, &frame);
    CHECK(fabsf(jump_y - 6.f / 60.f) < 1.e-6f && !g_vinnie_jump.pending);
    *vy = 0;
    jump_impulse = 6;
    character_tick_detour(actor, NULL, &frame);
    CHECK(g_vinnie_jump.actor == actor);
    actor[kDeadOff] = 1;
    jump_impulse = 0;
    character_tick_detour(actor, NULL, &frame);
    CHECK(!g_vinnie_jump.actor && jump_y == *vy * frame.dt);
    g_jump_enabled = g_ready.jump = 0;
    g_player = NULL;
    g_jump_start = NULL;
    g_character_tick = NULL;
    setup(0);
    if (!failed)
        puts("Vinnie rooftop jump and independent player takeoff test ok");
}
