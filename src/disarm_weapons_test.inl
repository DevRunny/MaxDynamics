/* Keep the victim's gun constant. Each switch belongs to the shooter. */
static void fire_disarm_round(int weapon, const char* name) {
    float m[12];
    rooms_identity(m);
    *(int*)(image + kWeaponOff) = weapon;
    *(const char**)(round_type + kTypeName) = name;
    gun_init(bullet, NULL, *(unsigned*)(image + kIdOff), round_type, room, m + 9, m + 9, m);
    // Switch before contact. A projectile can also acquire a different owner.
    *(int*)(image + kWeaponOff) = weapon == 8 ? 9 : weapon == 9 ? 8 : weapon == 7 ? 6 : 7;
    *(unsigned*)(bullet + kShotOwnerOff) = 456;
}

static void disarm_barrel(void) {
    float relative[12], from[] = {-1, 1.26f, .18f}, to[] = {1, 1.26f, .18f}, way[] = {1, 0, 0};
    guns_actor(actor);
    rooms_identity(relative);
    relative[10] = 1.2f - kStands;
    gun_mount(actor, "Gun", (float*)(actor + kPlaceOff), relative);
    gun_ray_begin(bullet, NULL, 1, from, way);
    gun_ray_end(bullet, from, to, 1);
}

static void disarm_weapons_test(void) {
    static const struct { int id; const char* type; } cases[] = {
        {3, "bullet_beretta"}, {4, "bullet_berettadual"}, {5, "bullet_deserteagle"},
        {6, "bullet_sawedshotgun"}, {6, "bullet_sawedshotgun_group"}, {6, "bullet_shotgun_straight"},
        {7, "bullet_pumpshotgun"}, {7, "bullet_pumpshotgun_group"}, {7, "bullet_shotgun_straight"},
        {8, "bullet_ingram"}, {8, "BULLET_INGRAM_NOEFFECTS"},
        {9, "bullet_ingram"}, {9, "bullet_ingram_noeffects"}, {10, "bullet_mp5"},
        {11, "bullet_jackhammer"}, {11, "bullet_jackhammer_group"}, {11, "bullet_shotgun_straight"},
        {15, "bullet_sniper"}, {15, "bullet_sniper2x"}, {15, "bullet_sniper4x"}
    };
    const int served = g_menu.served;
    g_menu.served = 1;
    for (int id = MENU_DISARM_BERETTA; id <= MENU_DISARM_SNIPER; ++id)
        menu_set_toggle(NULL, NULL, id, 0);
    CHECK(config_weapon_physics() && config_enemy_reactions());
    death_drop_test();

    // Enable one source at a time. Exercise named gun hits, wounded hands,
    // barrel-only traces and hits reported without a flight callback.
    for (int option = MENU_DISARM_BERETTA; option <= MENU_DISARM_SNIPER; ++option) {
        int selected = option == MENU_DISARM_SNIPER ? 15 : 3 + option - MENU_DISARM_BERETTA;
        menu_set_toggle(NULL, NULL, option, 1);
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
            int allowed = cases[i].id == selected;
            for (int method = 0; method < 3; ++method) {
                enemy_scene(3);
                fire_disarm_round(cases[i].id, cases[i].type);
                if (method == 2)
                    disarm_barrel();
                else
                    hit_arm(method ? "Hand-R" : "Gun", 10, 0);
                CHECK(g_gun_count == allowed && game_weapon_id(actor) == (allowed ? 0 : 3));
                CHECK(allowed ? g_drop[0].ammo == 3 : gun_clip(arsenal, 0) == 3);
            }
        }
        guns_clear();
        for (int id = 0; id <= 15; ++id) {
            *(int*)(image + kWeaponOff) = id;
            CHECK(gun_disarming_round(g_player) == (id == selected));
        }
        menu_set_toggle(NULL, NULL, option, 0);
    }

    // Change the rules while pellets are in flight. Boss protection still
    // applies, and removing a source never recalls a gun already on the floor.
    enemy_scene(3);
    *(const char**)(skin + kSkinName) = "bb";
    fire_disarm_round(7, "bullet_shotgun_straight");
    menu_set_toggle(NULL, NULL, MENU_DISARM_PUMP, 1);
    hit_arm("Gun", 10, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 3);
    CHECK(config_menu_set(MENU_BOSS_DISARM, 1));
    hit_arm("LoArm-R", 4, 0);
    menu_set_toggle(NULL, NULL, MENU_DISARM_PUMP, 0);
    hit_arm("Hand-R", 10, 0);
    menu_set_toggle(NULL, NULL, MENU_DISARM_PUMP, 1);
    hit_arm("LoArm-R", 4, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 3 && damages == 3);
    hit_arm("LoArm-R", 4, 0);
    menu_set_toggle(NULL, NULL, MENU_DISARM_PUMP, 0);
    CHECK(g_gun_count == 1 && g_drop[0].ammo == 3 && !game_weapon_id(actor));
    CHECK(config_menu_set(MENU_BOSS_DISARM, 0));

    // Same projectile address and type, different firing weapon.
    enemy_scene(3);
    menu_set_toggle(NULL, NULL, MENU_DISARM_INGRAM, 1);
    fire_disarm_round(8, "bullet_ingram");
    fire_disarm_round(9, "bullet_ingram");
    hit_arm("Gun", 10, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 3);
    guns_clear();
    hit_arm("Gun", 10, 0); // no launch record and only one Ingram enabled
    CHECK(!g_gun_count);
    for (int id = MENU_DISARM_BERETTA; id <= MENU_DISARM_SNIPER; ++id)
        menu_set_toggle(NULL, NULL, id, 1);
    hit_arm("Gun", 10, 0);
    CHECK(g_gun_count == 1);
    enemy_scene(3);
    fire_disarm_round(8, "bullet_ingram_custom");
    hit_arm("Hand-R", 10, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 3);
    explosive_disarm_test();
    for (int id = MENU_DISARM_BERETTA; id <= MENU_DISARM_SNIPER; ++id)
        menu_set_toggle(NULL, NULL, id, (unsigned)menu_setting(id)->usual);
    g_menu.served = served;
    guns_clear();
    if (!failed)
        puts("disarm selection: 10 guns, 20 round variants, weapon swaps, menu changes and boss protection ok");
}
