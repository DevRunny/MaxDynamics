/* Offline inventory tests. No game is launched. Only the weapon bridge gets
   fake engine callbacks. Link with /Gy and /OPT:REF to omit unused game code. */
#define game_level_triangles native_level_triangles
#include "game.c"
#undef game_level_triangles

static unsigned char actor[0x800], arsenal[64], hands[kHandBytes * 2], pocket[16][32], flags[16];
static unsigned char image[0x400000];
static int failed;
#define CHECK(x)                                                                                                   \
    do {                                                                                                           \
        if (!(x)) {                                                                                                \
            printf("weapon test line %d: %s\n", __LINE__, #x);                                                     \
            failed = 1;                                                                                            \
        }                                                                                                          \
    } while (0)

static unsigned char* __fastcall test_pocket(void* a, void* edx, int id) {
    return a == arsenal && id >= 0 && id < 16 ? pocket[weapon_single(id)] : NULL;
}
static unsigned char __fastcall test_has(void* p, void* edx, int id) {
    return flags[id];
}
static void __fastcall test_give(void* p, void* edx, int id, int value) {
    flags[id] = (unsigned char)value;
}
static void __fastcall test_equip(void* a, void* edx) {
    int id = game_weapon_id(a);
    int* reserve = (int*)pocket[weapon_single(id)];
    int count = *reserve < 18 ? *reserve : 18;
    *reserve -= count;
    gun_load_clip(arsenal, 0, count);
    gun_load_clip(arsenal, 1, 0);
}
static void setup(int id) {
    int i;
    g_pocket = g_definition = test_pocket;
    g_owned = test_has;
    g_equip = test_equip;
    g_give = test_give;
    g_base = image;
    g_player = NULL;
    memset(flags, 0, sizeof flags);
    memset(actor, 0, sizeof actor);
    memset(hands, 0, sizeof hands);
    memset(pocket, 0, sizeof pocket);
    *(unsigned char**)(actor + kArsenal) = arsenal;
    *(unsigned char**)arsenal = image + 0x3d8c10;
    *(unsigned char**)(arsenal + kHandObjects) = hands;
    *(unsigned char**)(arsenal + 0x10) = pocket[0];
    for (i = 0; i < 16; ++i)
        *(int*)(pocket[i] + 8) = 162;
    flags[id] = 1;
    *(int*)(actor + kWeaponOff) = id;
}
static unsigned char room[512], skin[256], bullet[0x300], flying[0x300], system_object[96], vtable[96];
static int consumed;
static int notices, releases;
static char feedback[2][128];
static void* __fastcall test_parse(const char* line, const char* context) {
    char* out = feedback[notices % 2];
    strcpy_s(out, sizeof feedback[0], line);
    return out;
}
static void __fastcall test_send(void* message, const unsigned* sender, void* locals, void* context) {
    CHECK(message == feedback[notices % 2] && sender[0] == 0xffffffffu && sender[1] == 0xffffffffu);
    ++notices;
}
static void __fastcall test_free(void* message, void* edx) {
    CHECK(message == feedback[releases % 2]);
    ++releases;
}
static unsigned char __fastcall test_choice(void* state, void* edx, int* result) {
    if (!((unsigned char*)state)[0x22])
        return 0;
    *result = 45;
    return 1;
}
int game_level_triangles(void* a, const float* parts, int n, const float* center, float reach, float* out,
                         int size) {
    const float floor[18] = {-25, 0, -25, -25, 0, 25, 25, 0, 25, -25, 0, -25, 25, 0, 25, 25, 0, -25};
    memcpy(out, floor, sizeof floor);
    return 2;
}
static void __fastcall fake_init(void* shot, void* edx, unsigned owner, void* db, void* here, const float* from,
                                 const float* at, const float* axes) {
    unsigned char* p = (unsigned char*)shot;
    *(unsigned*)(p + kShotOwnerOff) = owner;
    *(void**)(p + kShotRoomOff) = here;
    *(void**)(p + kShotTypeOff) = db;
    memcpy(p + kShotAxesOff, axes, 48);
}
static void __fastcall fake_create(void* sys, void* edx, void* msg, unsigned owner, void* here, const float* from,
                                   const float* at, const float* axes, void* extra) {
    CHECK(sys == system_object && here == room && owner == 123);
    CHECK(!strcmp((char*)msg + kCreateName, game_weapon_id(actor) == 7 ? "enemy_pumpshotgun" : "enemy_beretta"));
    gun_init(flying, NULL, owner, skin, here, from, at, axes);
}
static void __fastcall fake_place(void* placed, void* edx, void* r, const float* at, const float* axes) {
    if (placed == actor + kPlacedOff) {
        CHECK(r == room);
        memcpy(actor + kPlaceOff, axes, 36);
        memcpy(actor + kPlaceOff + 36, at, 12);
        return;
    }
    CHECK(placed == flying + 0x3d && r == room);
    memcpy(flying + kShotAxesOff, axes, 48);
    memcpy(flying + kShotPosOff, at, 12);
}
static void __fastcall fake_refresh(void* placed, void* edx) {}
static void __fastcall fake_expire(void* p, void* edx, int stop) {
    CHECK((p == flying || p == bullet) && stop);
    if (p == flying)
        ++consumed;
}
static void recovery_test(float from[3], float way[3], int foreign, int fps, int wounded) {
    const float dt = 1.f / fps;
    float* model = (float*)(actor + kPlaceOff);
    int i, turned = 0, ran = 0, initial = consumed;
    unsigned char idle[kChoiceBytes] = {0}, copies[kChoiceBytes * 2];
    struct GunOwner* o;
    rooms_identity(model);
    model[10] = kStands;
    model[0] = model[8] = -1;
    *(void**)(actor + kAnimsOff) = image + 100;
    *(void**)(image + kRoomOff) = room;
    *(float*)(image + kHealthOff) = 1;
    rooms_identity((float*)(image + kPlaceOff));
    *(float*)(image + kPlaceOff + 44) = -5;
    *(int*)(idle + kChoiceNumber) = wounded ? 82 : 12;
    memset(flags, 0, sizeof flags);
    flags[7] = 1;
    CHECK(gun_equip(actor, 7));
    gun_load_clip(arsenal, 0, 2);
    gun_ray_begin(bullet, NULL, 1, from, way);
    CHECK(gun_hit(actor, g_player, "Gun") && !game_weapon_id(actor));
    o = gun_lookup(123);
    CHECK(gun_claimed(&g_drop[0], 0));
    if (foreign) {
        // Replace the target with a pistol from another enemy's death.
        g_drop[0].actor = image + 0x1000;
        g_drop[0].recover = 0;
        g_drop[0].number = *(unsigned*)(flying + kShotOwnerOff) = 124;
        g_drop[0].id = 3;
        g_drop[0].ammo = 0;
    }
    for (i = 0; i < 6 * fps && !game_weapon_id(actor); ++i) {
        void *lo = idle, *hi = idle;
        float z = model[11];
        int previous = o->motion;
        struct GunOwner* runner = guns_actor(actor);
        if (wounded) {
            // A hurt clip can remain selected after its initial start.
            *(int*)(idle + kChoiceNumber) = i < fps ? 117 : 82;
            idle[kChoiceStarts] = i == 0;
        }
        gun_idle(image + 100, &lo, &hi, copies);
        if (previous) {
            CHECK(*(int*)((unsigned char*)lo + kChoiceNumber) == previous + 70 * wounded);
            CHECK(*(int*)((unsigned char*)hi + kChoiceNumber) == previous + 70 * wounded);
        }
        // Combat targeting tries to face the player again on every tick.
        model[0] = model[8] = -1;
        model[2] = model[6] = 0;
        if (previous == 2 && ran == 2) {
            CHECK(runner == o);
            model[11] += wounded ? 1.944f : 2.983f;
            guns_finish_actor(o, actor);
            CHECK(fabsf(model[11] - z) < .001f);
            model[11] += .505f; // delayed animation displacement before camera
        }
        ragdoll_advance(dt);
        CHECK(gun_in_flight(flying));
        if (foreign && i == 2 * fps) {
            CHECK(weapon_grounded(0) && !o->goal && !turned && !ran);
            g_drop[0].ammo = 5;
        }
        guns_frame(dt);
        CHECK(fabsf(model[11] - z) <= dt * (wounded ? 2.53f : 3.f) + .001f);
        if (wounded && (i + 1) * dt < .36f)
            CHECK(!o->motion);
        if (o->motion == 10 || o->motion == 11) {
            CHECK(fabsf(model[11] - z) < .001f);
            ++turned;
        } else if (o->motion == 2) {
            CHECK(model[8] > .9f && model[11] > z);
            if (!ran) {
                struct GunOwner probe = *o;
                float current[3], threat[3] = {0, 0, -5}, saved[12];
                memcpy(saved, model, sizeof saved);
                CHECK(gun_alive(actor, current));
                CHECK(!gun_run(0, &probe, current, threat, dt, 0)); // no second step on this tick
                probe.ticked = 1;
                memcpy(probe.start, current, sizeof current);
                model[11] += 1.f;
                probe.startRoom = NULL;
                guns_finish_actor(&probe, actor);
                CHECK(model[11] == saved[11] + 1.f);
                probe.startRoom = room;
                model[10] -= 1.f;
                guns_finish_actor(&probe, actor);
                CHECK(model[10] == saved[10] - 1.f && model[11] == saved[11] + 1.f);
                memcpy(model, saved, sizeof saved);
                probe.start[2] -= .30f;
                CHECK(!gun_run(0, &probe, current, threat, .2f, 0));
                CHECK(!memcmp(model, saved, sizeof saved));
                memcpy(probe.start, current, sizeof current);
                probe.speed = 3.f;
                CHECK(gun_run(0, &probe, current, threat, .20f, 0) == 2);
                CHECK(model[11] > current[2] && model[11] - current[2] <= .121f);
                memcpy(model, saved, sizeof saved);
            }
            ++ran;
        }
    }
    CHECK(turned * dt > .26f && turned * dt < .40f && ran * dt > .10f);
    CHECK(consumed == initial + 1 && !g_gun_count && game_weapon_id(actor) == (foreign ? 3 : 7));
    CHECK(gun_clip(arsenal, 0) == (foreign ? 5 : 2));
    {
        void *lo = idle, *hi = idle;
        *(int*)(idle + kChoiceNumber) = 12;
        gun_idle(image + 100, &lo, &hi, copies);
        CHECK(((unsigned char*)lo)[kChoiceStarts] && *(int*)((unsigned char*)lo + kChoiceNumber) == 12);
        CHECK(!o->playing[0] && !o->playing[1] && !o->unarmedAnims);
    }
    guns_clear();
}

static void shotgun_idle_test(float from[3], float way[3]) {
    unsigned char lower[kChoiceBytes] = {0}, upper[kChoiceBytes] = {0}, copies[kChoiceBytes * 2];
    const int clips[] = {16, 86, 156, 226, 1, 12, 13, 14, 45, 47, 82, 83, 152, 153};
    void *lo = lower, *hi = upper;
    int i;
    *(void**)(actor + kAnimsOff) = image + 100;
    memset(flags, 0, sizeof flags);
    flags[7] = 1;
    CHECK(gun_equip(actor, 7));
    gun_load_clip(arsenal, 0, 2);
    gun_ray_begin(bullet, NULL, 1, from, way);
    CHECK(gun_hit(actor, g_player, "Gun") && !game_weapon_id(actor) && g_drop[0].ammo == 2);
    // The enemy can stay unarmed after the dropped item leaves the world.
    gun_forget(0);
    lower[kChoiceStarts] = lower[kChoiceSpeaks] = upper[kChoiceStarts] = 1;
    *(int*)(upper + kChoiceNumber) = 47;
    for (i = 0; i < sizeof clips / sizeof clips[0]; ++i) {
        int want = i < 4 ? 12 : clips[i];
        lo = lower;
        memcpy(lower + kChoiceNumber, &clips[i], 4);
        memcpy(lower + kChoiceMessageNumber, &clips[i], 4);
        gun_idle(image + 101, &lo, &hi, copies);
        CHECK(lo == lower && hi == upper);
        gun_idle(image + 100, &lo, &hi, copies);
        CHECK(*(int*)((unsigned char*)lo + kChoiceNumber) == want);
        CHECK(*(int*)((unsigned char*)lo + kChoiceMessageNumber) == want);
        CHECK(*(int*)(lower + kChoiceNumber) == clips[i] && hi == upper);
    }
    *(int*)(upper + kChoiceNumber) = 86;
    *(float*)(actor + kHealthOff) = 0;
    gun_idle(image + 100, &lo, &hi, copies);
    CHECK(hi == upper);
    *(float*)(actor + kHealthOff) = 1.f;
    gun_idle(image + 100, &lo, &hi, copies);
    CHECK(hi != upper && *(int*)((unsigned char*)hi + kChoiceNumber) == 12);
    hi = upper;
    CHECK(gun_equip(actor, 7));
    gun_idle(image + 100, &lo, &hi, copies);
    CHECK(hi == upper);
    guns_clear();
}

static void drop_test(void) {
    int i;
    unsigned char message[0x60] = {0};
    unsigned char camera[1024] = {0};
    float line[3] = {0, 1.2f, -1}, way[3] = {0, 0, 1}, m[12];
    float bounds[] = {-30, -2, -30, 30, 30, 30};
    setup(3);
    g_weapon_enabled = 1;
    g_gun_init = fake_init;
    g_create_projectile = g_gun_create = fake_create;
    g_set_place = fake_place;
    g_refresh = fake_refresh;
    g_expire = fake_expire;
    g_rooms.count = 1;
    g_rooms.room[0] = room;
    g_rooms.level = image;
    rooms_identity(g_rooms.frame[0]);
    *(void**)(room + kRoomLevel) = image;
    memcpy(room + kRoomBounds, bounds, sizeof bounds);
    *(void**)(actor + kSkinOff) = skin;
    skin[kAutoAimTarget] = 1;
    *(void**)(actor + kRoomOff) = room;
    *(float*)(actor + kHealthOff) = 1.f;
    *(unsigned*)(actor + kIdOff) = 123;
    rooms_identity((float*)(actor + kPlaceOff));
    *(float*)(actor + kPlaceOff + 40) = kStands;
    *(void**)(bullet + kShotSystemOff) = system_object;
    *(void**)system_object = vtable;
    *(void**)(vtable + 0x2c) = (void*)fake_create;
    gun_load_clip(arsenal, 0, 3);
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(!gun_hit(actor, NULL, "Hand-R") && !g_gun_count);
    CHECK(gun_hit(actor, NULL, "Gun"));
    CHECK(g_gun_count == 1 && g_drop[0].ammo == 3 && !game_weapon_id(actor));
    CHECK(gun_in_flight(flying) && !gun_in_flight(bullet));
    CHECK(!gun_hit(actor, NULL, "Gun"));
    for (i = 0; i < 35; i++) {
        ragdoll_advance(1.f / 60.f);
        guns_frame(1.f / 60.f);
    }
    CHECK(g_gun_count == 1 && weapon_pose(0, m));
    CHECK(m[11] > 1 && !consumed);
    memcpy(actor + kPlaceOff + 36, m + 9, 12);
    *(float*)(actor + kPlaceOff + 40) = kStands;
    for (i = 0; i < 5; i++) {
        ragdoll_advance(1.f / 60.f);
        guns_frame(1.f / 60.f);
    }
    CHECK(consumed == 1 && !g_gun_count && game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 3);
    CHECK(!gun_in_flight(flying));
    // Same projectile name and owner cannot opt an item in without an actual death.
    *(void**)message = image + kCreateMessageVtableRva;
    strcpy_s((char*)message + kCreateName, 28, "enemy_beretta");
    gun_create(system_object, NULL, message, 123, room, m + 9, m + 9, m, NULL);
    CHECK(!g_gun_count && !gun_in_flight(flying));
    guns_death(actor);
    gun_create(system_object, NULL, message, 123, room, m + 9, m + 9, m, NULL);
    CHECK(g_gun_count == 1 && gun_in_flight(flying) && g_drop[0].ammo == 3 && !g_drop[0].recover);
    // The engine recycles the address into a completely unrelated projectile.
    gun_init(flying, NULL, 765, skin, room, m + 9, m + 9, m);
    CHECK(!g_gun_count && !weapon_pose(0, m));
    // A sniper can report the hit synchronously with no nested flight.
    g_camera = camera;
    g_player = image;
    rooms_identity((float*)(camera + kCameraMatrix));
    *(void**)(camera + kViewRoom) = room;
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
    CHECK(gun_hit(actor, g_player, "Gun"));
    CHECK(g_gun_count == 1 && !game_weapon_id(actor) && g_drop[0].ammo == 3);
    g_camera = NULL;
    guns_clear();
    // The engine reports no hit on a character when just the barrel is struck.
    rooms_identity((float*)(actor + kPlaceOff));
    *(float*)(actor + kPlaceOff + 40) = kStands;
    flags[3] = 1;
    CHECK(gun_equip(actor, 3));
    gun_load_clip(arsenal, 0, 5);
    guns_actor(actor);
    {
        float relative[12], start[3] = {-1, 1.26f, .18f}, end[3] = {1, 1.26f, .18f}, across[3] = {1, 0, 0};
        rooms_identity(relative);
        relative[10] = 1.2f - kStands;
        gun_mount(actor, "gun", (float*)(actor + kPlaceOff), relative);
        gun_ray_begin(bullet, NULL, 1, start, across);
        gun_ray_end(bullet, start, end, 1);
        CHECK(g_gun_count == 1 && !game_weapon_id(actor) && g_drop[0].ammo == 5);
        CHECK(weapon_pose(0, m) && fabsf(m[10] - 1.2f) < .001f);
    }
    guns_clear();
    {
        unsigned char state[64] = {0};
        int next = -1;
        flags[3] = flags[5] = 1;
        CHECK(gun_equip(actor, 3));
        gun_load_clip(arsenal, 0, 4);
        gun_ray_begin(bullet, NULL, 1, line, way);
        CHECK(gun_hit(actor, g_player, "Gun") && game_weapon_id(actor) == 5 && g_queued_draws);
        g_weapon_choice = test_choice;
        *(void**)(state + 0x0c) = image;
        *(void**)(state + 0x10) = actor + 0x22e;
        CHECK(!gun_choose(state, NULL, &next) && !state[0x22]);
        *(void**)(state + 0x19) = arsenal;
        CHECK(gun_choose(state, NULL, &next) && next == 45);
        state[0x22] = 0;
        CHECK(!gun_choose(state, NULL, &next));
        guns_clear();
    }
    shotgun_idle_test(line, way);
    {
        const int fps[] = {25, 30, 60, 144};
        for (i = 0; i < sizeof fps / sizeof fps[0]; ++i) {
            recovery_test(line, way, 0, fps[i], 0);
            recovery_test(line, way, 1, fps[i], 0);
            recovery_test(line, way, 0, fps[i], 1);
            recovery_test(line, way, 1, fps[i], 1);
        }
    }
}

int main(void) {
    wchar_t folder[MAX_PATH], ini[MAX_PATH];
    CHECK(!config_weapon_physics());
    if (!GetTempPathW(MAX_PATH, folder) || !GetTempFileNameW(folder, L"mrw", 0, ini))
        return 1;
    CHECK(WritePrivateProfileStringW(L"WeaponPhysics", L"Enabled", L"1", ini));
    config_load(ini);
    DeleteFileW(ini);
    if (!config_weapon_physics()) {
        puts("could not enable weapon physics for inventory tests");
        return 1;
    }
    struct GunOwner chase = {0};
    CHECK(!gun_stalled(&chase, 2.46f, .25f));
    CHECK(!gun_stalled(&chase, 6.99f, .75f));
    CHECK(!gun_stalled(&chase, 5.2f, .5f));
    CHECK(gun_stalled(&chase, 5.19f, 1.f));
    struct GunOwner owner = {0};
    struct GunDrop item = {0};
    int left, id, next = -1;
    owner.actor = actor;
    owner.arsenal = arsenal;
    owner.ledger[0] = 3;
    owner.ledger[1] = 7;
    for (id = 4; id <= 9; id += 5)
        for (left = 0; left < 2; ++left) {
            setup(id);
            owner.id = id;
            *(int*)pocket[id - 1] = 22;
            gun_load_clip(arsenal, 0, 3);
            gun_load_clip(arsenal, 1, 7);
            CHECK(gun_switch(&owner, left, &next));
            CHECK(next == id - 1 && flags[next] && !flags[id]);
            CHECK(game_weapon_id(actor) == next && gun_clip(arsenal, 0) == (left ? 3 : 7));
            CHECK(*(int*)pocket[id - 1] == 22);
            owner.id = id - 1;
            CHECK(gun_switch(&owner, 0, &next) && !next && !flags[id - 1]);
            CHECK(gun_clip(arsenal, 0) == 0);
            item.id = id - 1;
            item.ammo = left ? 7 : 3;
            CHECK(gun_receive(&item, actor));
            CHECK(game_weapon_id(actor) == id - 1 && gun_clip(arsenal, 0) == item.ammo);
            CHECK(*(int*)pocket[item.id] == 22);
        }
    setup(10);
    flags[5] = 1;
    owner.id = 10;
    CHECK(gun_switch(&owner, 0, &next) && next == 5 && !flags[10] && flags[5]);
    setup(10);
    g_player = actor;
    g_parse_pickup = test_parse;
    g_send_pickup = test_send;
    g_free_pickup = test_free;
    item.id = 3;
    item.ammo = 3;
    CHECK(gun_receive(&item, actor) && flags[3] && !flags[4]);
    CHECK(notices == 2 && releases == 2 && strstr(feedback[0], "pickup_handgun") &&
          strstr(feedback[1], "HUDPRINT_PICKUP_BERETTA"));
    CHECK(*(int*)pocket[3] == 3 && game_weapon_id(actor) == 10);
    item.ammo = 7;
    CHECK(gun_receive(&item, actor) && flags[4] && *(int*)pocket[3] == 10);
    CHECK(notices == 4 && strstr(feedback[1], "BERETTADUAL"));
    *(int*)pocket[3] = 162;
    CHECK(!gun_receive(&item, actor) && *(int*)pocket[3] == 162);
    CHECK(notices == 6 && strstr(feedback[1], "BERETTA_AMMO_FULL"));
    CHECK(!gun_receive(&item, actor) && notices == 6 && releases == 6);
    flags[4] = 0;
    CHECK(gun_receive(&item, actor) && flags[4] && *(int*)pocket[3] == 162);
    *(int*)pocket[3] = 160;
    CHECK(gun_receive(&item, actor) && *(int*)pocket[3] == 162);
    item.ammo = 0;
    item.id = 8;
    CHECK(gun_receive(&item, actor) && flags[8] && !*(int*)pocket[8]);
    item.retired = 1;
    CHECK(!gun_receive(&item, actor));
    drop_test();
    if (!failed)
        puts("weapon inventory and recovery test ok");
    return failed;
}
