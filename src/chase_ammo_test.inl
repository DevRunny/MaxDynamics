static void chase_ammo_test(void) {
    // The shot that emptied the first gun must not strand the only
    // loaded pistol in the off hand or duplicate the shared reserve.
    for (int id = 3; id <= 8; id += 5) {
        for (int reserve = 0; reserve <= 5; reserve += 5) {
            struct GunDrop item = {0};
            setup(id);
            *(int*)pocket[id] = reserve;
            item.id = id;
            item.ammo = 7;
            CHECK(gun_receive(&item, actor) && game_weapon_id(actor) == weapon_pair(id));
            CHECK(gun_clip(arsenal, 0) > 0);
            CHECK(gun_clip(arsenal, 0) + gun_clip(arsenal, 1) + *(int*)pocket[id] == 7 + reserve);
        }
    }
    {
        struct GunDrop own = {0};
        setup(0);
        own.actor = actor;
        own.id = 7;
        own.recover = 1;
        CHECK(!gun_receive(&own, actor) && !flags[7]);
        *(int*)pocket[7] = 5;
        CHECK(gun_receive(&own, actor) && game_weapon_id(actor) == 7);
        CHECK(gun_clip(arsenal, 0) == 5 && !*(int*)pocket[7]);
    }
    const int reserves[] = {0, 5, 22, 161, 162};
    for (int melee = kPipe; melee <= kBat; ++melee) {
        for (int id = 3; id <= 8; id += 5) { // Beretta and Ingram
            int dual = weapon_pair(id);
            for (int owned = 0; owned <= 2; ++owned) {
                for (int i = 0; i < sizeof reserves / sizeof *reserves; ++i) {
                    struct GunDrop item = {0};
                    int spare = reserves[i];
                    int first = owned ? (spare < 18 ? spare : 18) : 0;
                    setup(melee);
                    flags[id] = owned > 0;
                    flags[dual] = owned == 2;
                    pocket[melee][kInfiniteAmmo] = 1;
                    gun_load_clip(arsenal, 0, 1);
                    *(int*)pocket[id] = spare;
                    item.id = id;
                    CHECK(!gun_receive(&item, actor));
                    CHECK(game_weapon_id(actor) == melee && gun_clip(arsenal, 0) == 1);
                    CHECK(flags[id] == (owned > 0) && flags[dual] == (owned == 2) && *(int*)pocket[id] == spare);

                    item.ammo = 3;
                    CHECK(gun_receive(&item, actor));
                    CHECK(game_weapon_id(actor) == (owned ? dual : id));
                    CHECK(gun_clip(arsenal, 0) == (first ? first : 3) && gun_clip(arsenal, 1) == (first ? 3 : 0));
                    CHECK(*(int*)pocket[id] + gun_clip(arsenal, 0) + gun_clip(arsenal, 1) == spare + item.ammo);
                    CHECK(!pocket[id][kInfiniteAmmo] && pocket[melee][kInfiniteAmmo]);

                    // Stowing then drawing must match an immediate pickup,
                    // even when the magazine would overflow the pocket.
                    struct GunOwner owner = {0};
                    owner.actor = actor;
                    owner.arsenal = arsenal;
                    setup(melee);
                    flags[id] = owned > 0;
                    flags[dual] = owned == 2;
                    pocket[melee][kInfiniteAmmo] = 1;
                    gun_load_clip(arsenal, 0, 1);
                    *(int*)pocket[id] = spare;
                    CHECK(chase_stow(&owner, &item) && !chase_stow(&owner, &item));
                    CHECK(owner.stowedId == id && owner.stowedRounds == 3);
                    CHECK(game_weapon_id(actor) == melee && gun_clip(arsenal, 0) == 1 && !gun_clip(arsenal, 1));
                    CHECK(flags[id] == (owned > 0) && flags[dual] == (owned == 2) && *(int*)pocket[id] == spare);
                    CHECK(chase_draw(&owner) && game_weapon_id(actor) == (owned ? dual : id));
                    CHECK(!chase_draw(&owner) && !owner.stowedId && !owner.stowedRounds);
                    CHECK(gun_clip(arsenal, 0) == (first ? first : 3) && gun_clip(arsenal, 1) == (first ? 3 : 0));
                    CHECK(*(int*)pocket[id] + gun_clip(arsenal, 0) + gun_clip(arsenal, 1) == spare + item.ammo);
                    CHECK(!pocket[id][kInfiniteAmmo] && pocket[melee][kInfiniteAmmo]);
                }
            }
        }
    }

    struct GunDrop item = {0};
    setup(kBat);
    item.id = 3;
    item.ammo = 7;
    flags[3] = pocket[3][kInfiniteAmmo] = 1;
    CHECK(gun_receive(&item, actor) && game_weapon_id(actor) == 4);
    CHECK(gun_clip(arsenal, 0) == 18 && gun_clip(arsenal, 1) == 7);
    CHECK(pocket[3][kInfiniteAmmo] && !*(int*)pocket[3]);

    struct GunOwner owner = {0};
    owner.actor = actor;
    owner.arsenal = arsenal;
    setup(kBat);
    flags[3] = pocket[3][kInfiniteAmmo] = 1;
    CHECK(chase_stow(&owner, &item) && game_weapon_id(actor) == kBat && owner.stowedId == 3 && !flags[4]);
    CHECK(chase_draw(&owner) && game_weapon_id(actor) == 4);
    CHECK(gun_clip(arsenal, 0) == 18 && gun_clip(arsenal, 1) == 7);
    CHECK(pocket[3][kInfiniteAmmo] && !*(int*)pocket[3]);

    setup(kPipe);
    item.id = 7;
    *(int*)pocket[7] = 22;
    CHECK(gun_receive(&item, actor) && game_weapon_id(actor) == 7);
    CHECK(gun_clip(arsenal, 0) == 7 && *(int*)pocket[7] == 22);

    setup(kPipe);
    CHECK(chase_stow(&owner, &item) && !*(int*)pocket[7] && !flags[7]);
    // Changes to the reserve cannot change the contents of a carried magazine.
    *(int*)pocket[7] = 2;
    CHECK(chase_draw(&owner) && gun_clip(arsenal, 0) == 7 && *(int*)pocket[7] == 2);
    setup(kBat);
    CHECK(chase_stow(&owner, &item) && owner.stowedId == 7);
    pocket[7][kInfiniteAmmo] = 2;
    CHECK(!chase_draw(&owner) && owner.stowedId == 7 && !flags[7] && game_weapon_id(actor) == kBat);
    pocket[7][kInfiniteAmmo] = 0;
    CHECK(chase_draw(&owner) && !owner.stowedId && game_weapon_id(actor) == 7 && gun_clip(arsenal, 0) == 7);
    if (!failed)
        puts("melee pursuit pickups preserve finite and infinite ammunition, including dual pistols");
}
