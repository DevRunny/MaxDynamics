/* Offline inventory, wound and fire tests with fake engine callbacks.
   Link with /Gy and /OPT:REF to omit unused game code. */
#define game_level_triangles native_level_triangles
#define ragdoll_bone test_bone
#define ragdoll_restore_corpse_pose test_corpse_pose
#define ragdoll_has_corpse_pose test_has_corpse_pose
#define ragdoll_owns_landing test_owns_landing
#define ragdoll_area_contacts test_area_contacts
#define ragdoll_reaction_aim test_aim
#define ragdoll_reacting test_reacting
#define ragdoll_downed test_down
#define ragdoll_dodge_pending test_dodge_pending
#define ragdoll_dodge_progress test_dodge_progress
#define policy_on_death test_physical_death
#define wounds_hit test_wound_hit
#define wounds_place test_wound_place
#define wounds_frame test_wound_frame
#define wounds_disable test_wound_disable
#define wounds_clear test_wound_clear
#define wounds_forget test_wound_forget
#include "game.c"
#undef wounds_hit
#undef wounds_place
#undef wounds_frame
#undef wounds_disable
#undef wounds_clear
#undef wounds_forget
#undef policy_on_death
#undef game_level_triangles
#undef ragdoll_bone
#undef ragdoll_restore_corpse_pose
#undef ragdoll_has_corpse_pose
#undef ragdoll_owns_landing
#undef ragdoll_area_contacts
#undef ragdoll_reaction_aim
#undef ragdoll_reacting
#undef ragdoll_downed
#undef ragdoll_dodge_pending
#undef ragdoll_dodge_progress

static unsigned char actor[0x800], arsenal[64], hands[kHandBytes * 2], pocket[16][32], flags[16];
static unsigned char image[0x500000];
static int firing_mask = -1;
static int knocked_down;
static void* fallenOpener;

int test_down(void* who) {
    return (who && who == fallenOpener) || (who == actor && knocked_down);
}

int test_reacting(void* who) {
    return who == actor && !knocked_down && firing_mask >= 0;
}
int test_aim(void* who, float direction[3]) {
    if (who != actor || firing_mask < 0)
        return -1;
    if (direction) {
        direction[0] = .10f;
        direction[1] = direction[2] = 0;
    }
    return firing_mask;
}
int test_bone(void* who, const char* name, const float place[12], float m[12]) {
    if (who != actor || firing_mask < 0 || (_stricmp(name, "Gun") && _stricmp(name, "Hand-L")))
        return 0;
    rooms_identity(m);
    m[9] = !_stricmp(name, "Gun") ? .25f : -.25f;
    m[10] = 1.20f;
    return 1;
}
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
    int capacity = id == 1 || id == 2 ? 1 : 18;
    int infinite = pocket[weapon_single(id)][0x0c];
    int count = infinite || *reserve >= capacity ? capacity : *reserve;
    if (!infinite)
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
        *(int*)(pocket[i] + 8) = i == 1 || i == 2 ? 1 : 162;
    flags[id] = 1;
    *(int*)(actor + kWeaponOff) = id;
}
/* The evaluator must see the temporary hold or command, and the rest of
   the game must see the original landing flags after that call returns. */
enum { PF_FORWARD = 1, PF_BACK = 2, PF_LEFT = 4, PF_RIGHT = 8, PF_FIRE = 16, PF_RELOAD = 32 };
enum { PF_AIR, PF_HOLD, PF_RISE, PF_FINISH, PF_LOAD, PF_SWITCH, PF_NORMAL };
static unsigned char pf_eval[0x300], pf_input[0x100], pf_bindings[8], pf_gate = 1;
static unsigned char *pf_props = actor + 0x22e, *pf_dodge = pf_eval + 0xf0, *pf_shoot = pf_eval + 9;
static int pf_keys, pf_phase, pf_calls;

static int __fastcall pf_held(void* action, void* edx, int side) {
    CHECK(side == 0 || side == 1);
    if (action == image + 0x4a9168) return !!(pf_keys & (PF_FORWARD << side));
    if (action == image + 0x4a9191) return !!(pf_keys & (PF_LEFT << side));
    if (action == image + 0x4a91ba) return !!(pf_keys & PF_FIRE);
    if (action == image + 0x4a91e3) return !!(pf_keys & PF_RELOAD);
    return 0;
}
static int __fastcall pf_best(void* input, void* edx) {
    CHECK(input == pf_input);
    return 5;
}
static void __fastcall pf_original(void* evaluator, void* edx) {
    ++pf_calls;
    CHECK(evaluator == pf_eval);
    if (pf_phase == PF_HOLD) {
        CHECK(!pf_props[0x45] && !pf_dodge[5] && pf_dodge[6] && *(int*)(pf_dodge + 7) == 28);
    } else if (pf_phase == PF_RISE) {
        CHECK(pf_props[0x45] && pf_dodge[5]);
        *(int*)(pf_dodge + 7) = 36;
        pf_dodge[5] = 0;
    } else if (pf_phase == PF_FINISH || pf_phase == PF_LOAD || pf_phase == PF_SWITCH) {
        CHECK(pf_dodge[5] && pf_dodge[6] && *(int*)(pf_dodge + 7) == 36);
        CHECK(!!pf_shoot[0x0e] == (pf_phase == PF_LOAD));
        CHECK(!!pf_input[0x84] == (pf_phase == PF_SWITCH));
        if (pf_phase == PF_LOAD) CHECK(!pf_shoot[0x0a]);
        if (pf_phase == PF_SWITCH) CHECK(*(int*)(pf_props + 0xc7) == 5);
        pf_dodge[5] = pf_dodge[6] = 0;
        *(int*)(pf_dodge + 7) = 0;
    } else if (pf_phase == PF_NORMAL) {
        CHECK(pf_shoot[0x0a] && !pf_shoot[0x0e] && !pf_input[0x84]);
    }
}
static void pf_frame(int phase, int keys) {
    pf_keys = keys;
    pf_phase = phase;
    pf_calls = 0;
    prone_evaluate(pf_eval, NULL);
    CHECK(pf_calls == 1);
    if (phase == PF_HOLD)
        CHECK(pf_props[0x45] && pf_dodge[5]);
}
static void pf_start(int id, int keys) {
    setup(id);
    prone_reset();
    g_player = actor;
    *(float*)(actor + kHealthOff) = 100;
    *(unsigned*)(actor + kIdOff) = 123;
    gun_load_clip(arsenal, 0, 3);
    memset(pf_eval, 0, sizeof pf_eval);
    memset(pf_input, 0, sizeof pf_input);
    *(void**)pf_input = image + 0x3cf974;
    *(void**)(pf_input + 5) = pf_bindings;
    *(void**)pf_bindings = &pf_gate;
    *(void**)(pf_input + 0x85) = *(void**)(pf_eval + 5) = pf_props;
    *(void**)pf_dodge = image + 0x3d9ee0;
    *(void**)(pf_dodge + 0x0c) = pf_input;
    *(void**)(pf_dodge + 0x10) = pf_props;
    *(void**)(pf_dodge + 0x15) = pf_shoot;
    *(void**)(pf_dodge + 0x19) = arsenal;
    pf_shoot[0x0a] = pf_shoot[0x0b] = pf_dodge[6] = 1;
    *(int*)(pf_dodge + 7) = 28;
    pf_props[0x3f] = 1;
    pf_frame(PF_AIR, keys);
    pf_props[0x3f] = 0;
    pf_props[0x45] = pf_dodge[5] = 1;
}

static void __fastcall pf_clocks(void* player, void* edx, void* time) {
    unsigned char* anims = rd_ptr(player, kAnimsOff);
    unsigned char* tracks = rd_ptr(anims, 0x25);
    CHECK(!rd_ptr(tracks, 0)[0x3f] && !rd_ptr(tracks, 4)[0x3f]);
    CHECK(!anims[0x3d + 0x16] && anims[0x70 + 0x16]); // fire messages still run
    *(int*)(rd_ptr(tracks, 4) + 0x5a) = 176; // a new clip owns its own loop bit
}

static void pf_clock_test(void) {
    unsigned char anims[0xb0] = {0}, lower[0x60] = {0}, upper[0x60] = {0};
    unsigned char* tracks[] = {lower, upper};
    pf_start(3, PF_FIRE);
    pf_frame(PF_HOLD, PF_FIRE);
    CHECK(prone_repeat(28, -1) && prone_repeat(-1, 168) && !prone_repeat(176, -1));
    *(void**)(actor + kAnimsOff) = anims;
    *(void**)(anims + 0x25) = tracks;
    *(int*)(lower + 0x5a) = *(int*)(upper + 0x5a) = *(int*)(anims + 0x3d + 0x1f) = 168;
    *(int*)(anims + 0x70 + 0x1f) = 152;
    lower[0x3f] = upper[0x3f] = anims[0x3d + 0x16] = anims[0x70 + 0x16] = 1;
    g_character_tick = pf_clocks;
    prone_tick(actor, NULL, NULL);
    CHECK(lower[0x3f] && !upper[0x3f] && anims[0x3d + 0x16] && anims[0x70 + 0x16]);
    g_character_tick = NULL;
    *(void**)(actor + kAnimsOff) = NULL;
}

static void prone_test(void) {
    unsigned char camera[0x660] = {0}, paths[0x150] = {0};
    const int fps[] = {25, 30, 60, 144};
    const int move[] = {PF_LEFT, PF_BACK, PF_RIGHT, PF_LEFT | PF_BACK};
    int i, frame;
    g_prone_enabled = 1;
    g_prone_evaluate = pf_original;
    g_prone_held = pf_held;
    g_prone_best = pf_best;
    image[0x47e6a0] = 1;
    *(void**)(image + 0x4ac2e4) = *(void**)(image + 0x4ac2e8) = image;
    pf_clock_test();
    pf_start(5, PF_FIRE);
    g_camera = camera;
    *(void**)(camera + kCamPaths) = paths;
    *(void**)(paths + kPathNow) = image;
    paths[0x14d] = 1;
    pf_frame(PF_HOLD, PF_FIRE);
    paths[0x14d] = 0;
    pf_frame(PF_RISE, PF_FIRE);
    CHECK(!g_prone.player);
    g_camera = NULL;
    for (i = 0; i < sizeof fps / sizeof fps[0]; ++i) {
        g_world_dt = 1.f / fps[i];
        pf_start(7, PF_FIRE | PF_FORWARD);
        for (frame = 0; frame < fps[i]; ++frame)
            pf_frame(PF_HOLD, PF_FIRE | PF_FORWARD); // pause between shotgun shots
        pf_frame(PF_HOLD, PF_FIRE);
        pf_frame(PF_RISE, PF_FIRE | PF_FORWARD);
        pf_start(8, PF_FIRE | PF_FORWARD);
        pf_frame(PF_HOLD, PF_FIRE | PF_FORWARD);
        pf_frame(PF_RISE, PF_FIRE | PF_FORWARD | move[i]);
        pf_start(i & 1 ? 4 : 9, PF_FIRE);
        gun_load_clip(arsenal, 1, 2);
        pf_frame(PF_HOLD, PF_FIRE);
        gun_load_clip(arsenal, i & 1, 0);
        pf_frame(PF_HOLD, PF_FIRE);
        gun_load_clip(arsenal, !(i & 1), 0);
        pf_frame(PF_RISE, PF_FIRE);
    }
    pf_start(3, PF_FIRE);
    pf_props[0x3f] = 1; // a high jump outlasts the dodge animation
    pf_frame(PF_HOLD, PF_FIRE);
    pf_props[0x3f] = 0;
    pf_frame(PF_HOLD, PF_FIRE | PF_FORWARD);
    pf_frame(PF_HOLD, PF_FIRE);
    pf_frame(PF_RISE, 0);
    pf_start(3, 0);
    pf_dodge[5] = 0;
    pf_frame(PF_NORMAL, 0);
    CHECK(g_prone.phase == ProneSkip);
    pf_frame(PF_NORMAL, PF_FIRE);
    CHECK(g_prone.phase == ProneSkip);
    pf_dodge[5] = 1;
    pf_frame(PF_RISE, 0);
    pf_frame(PF_NORMAL, PF_FIRE); // pressing after landing cannot resume the dive
    for (i = 0; i < 3; ++i) {
        pf_start(3, PF_FIRE);
        pf_frame(PF_HOLD, PF_FIRE);
        if (i == 1) {
            flags[5] = pf_input[0x84] = 1;
            *(int*)(pf_props + 0xc7) = 5;
        }
        pf_frame(PF_RISE, PF_FIRE | (i == 1 ? 0 : PF_RELOAD));
        pf_input[0x84] = 0;
        *(int*)(pf_props + 0xc7) = 3;
        pf_dodge[5] = 1;
        if (i == 2) *(float*)(actor + kHealthOff) = 0;
        pf_frame(i == 0 ? PF_LOAD : i == 1 ? PF_SWITCH : PF_FINISH, PF_FIRE);
        CHECK(*(int*)(pf_props + 0xc7) == 3);
        *(float*)(actor + kHealthOff) = 100;
        pf_frame(PF_NORMAL, PF_FIRE);
    }
    pf_start(3, PF_FIRE);
    g_player = image; // another actor's landing
    pf_frame(PF_RISE, PF_FIRE);
    prone_reset();
    g_world_dt = 0;
    g_prone_enabled = 0;
    if (!failed)
        puts("prone fire input, magazines, animation clocks and get-up test ok");
}

static unsigned char room[512], skin[256], bullet[0x300], flying[0x300], system_object[96], vtable[96];
static unsigned char round_type[0x80];
static int consumed, stopped_shots;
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
    int id = game_weapon_id(actor);
    if (!id || id == kPipe || id == kBat) {
        CHECK(g_request && g_request->owner->death);
        id = 3; // the Beretta picked up by the pursuer before death
    }
    CHECK(!strcmp((char*)msg + kCreateName, g_drop_type[weapon_single(id)]));
    gun_init(flying, NULL, owner, skin, here, from, at, axes);
}
static int gun_placements;
static void __fastcall fake_place(void* placed, void* edx, void* r, const float* at, const float* axes) {
    if (placed == actor + kPlacedOff) {
        CHECK(r == room);
        memcpy(actor + kPlaceOff, axes, 36);
        memcpy(actor + kPlaceOff + 36, at, 12);
        return;
    }
    CHECK(placed == flying + 0x3d && r == room);
    ++gun_placements;
    memcpy(flying + kShotAxesOff, axes, 48);
    memcpy(flying + kShotPosOff, at, 12);
}
static void __fastcall fake_refresh(void* placed, void* edx) {}

#include "dodge_blast_test.inl"

static int script_deaths, physical_deaths;
void test_physical_death(void* who) {
    CHECK(who == actor);
    ++physical_deaths;
}

static void __fastcall test_native_death(void* who, void* edx) {
    CHECK(who == actor);
    ++script_deaths;
    actor[kDeadOff] = 1;
}

static void boss_skin_test(void) {
    static const char* const bosses[] = {
        "Finito_Brother", "finito_brother2", "Muerte_Rico", "dawn_candy",
        "Gognitti_Vinnie", "LUPINO_JACK", "frankie_the_bat", "boris_dime",
        "henchman_01", "Henchman_02", "henchman_03", "BB"
    };
    static const char* const others[] = {
        "C7_All_KillerSuit", "C7_All_AesirSecurity", "michelle_payne", "punchinello_don",
        "horne_nicole", "henchman_04", "finito_brother20", "lupino_jack_custom", "bb2", "npc_bb", "", NULL
    };
    unsigned char db[0x80] = {0};
    setup(0);
    CHECK(!game_boss(NULL) && !game_boss(actor));
    *(void**)(actor + kSkinOff) = db;
    for (size_t i = 0; i < sizeof bosses / sizeof bosses[0]; ++i) {
        *(const char**)(db + kSkinName) = bosses[i];
        CHECK(game_boss(actor));
    }
    g_player = actor;
    CHECK(!game_boss(actor));
    g_player = NULL;
    for (size_t i = 0; i < sizeof others / sizeof others[0]; ++i) {
        *(const char**)(db + kSkinName) = others[i];
        CHECK(!game_boss(actor));
    }
    *(void**)(actor + kSkinOff) = NULL;
    if (!failed)
        puts("campaign boss skin recognition test ok");
}

static void scripted_bed_test(void) {
    unsigned char db[0x80] = {0}, staging[4] = {0}, bedroom[4] = {0};
    float at[3], radius;
    setup(0);
    g_die = test_native_death;
    g_knock_enabled = 1;
    g_rooms.count = 2;
    g_rooms.room[0] = staging;
    g_rooms.room[1] = bedroom;
    rooms_identity(g_rooms.frame[0]);
    rooms_identity(g_rooms.frame[1]);
    rooms_identity((float*)(actor + kPlaceOff));
    *(void**)(actor + kSkinOff) = db;
    db[kAutoAimTarget] = 1;
    *(float*)(db + kSkinRadius) = .4f;
    *(float*)(actor + kHealthOff) = 30;
    *(void**)(actor + kRoomOff) = staging;
    *(const char**)(db + kSkinName) = "Michelle_Payne";
    CHECK(!game_knock_target(actor, at, &radius));
    CHECK(!scripted_bed_pose(actor));
    *(int*)(actor + kDeathMode) = kCustomDeath1;
    g_body[0].character = actor; /* stale owner from a previous map */
    die_detour(actor, NULL);
    CHECK(script_deaths == 1 && !physical_deaths && !body_of(actor));
    actor[kDeadOff] = 0;
    *(void**)(actor + kRoomOff) = bedroom;
    *(float*)(actor + kPlaceOff + 40) = 1.5f;
    die_detour(actor, NULL);
    CHECK(script_deaths == 2 && !physical_deaths && !body_of(actor));
    CHECK(*(float*)(actor + kPlaceOff + 40) == 1.5f && rd_ptr(actor, kRoomOff) == bedroom);
    g_player = actor;
    CHECK(!scripted_bed_pose(actor));
    g_player = NULL;
    actor[kDeadOff] = 0;
    *(const char**)(db + kSkinName) = "michelle_payne_custom";
    CHECK(game_knock_target(actor, at, &radius));
    die_detour(actor, NULL);
    CHECK(script_deaths == 3 && physical_deaths == 1);
    *(const char**)(db + kSkinName) = NULL;
    CHECK(!scripted_bed_pose(actor));
    g_die = NULL;
    g_knock_enabled = 0;
    memset(&g_rooms, 0, sizeof g_rooms);
    memset(actor, 0, sizeof actor);
    if (!failed)
        puts("scripted bedroom death, teleport and character reuse test ok");
}

static int corpse_moves;
static void __fastcall count_corpse_move(void* placed, void* edx, void* r, const float* at, const float* axes) {
    ++corpse_moves;
}

/* A level load can reuse the room array and its first entry. The camera
   and a corpse across the portal must still agree about the same spot. */
static void room_reload_test(void) {
    unsigned char level[16] = {0}, entry[96] = {0}, old[96] = {0}, hall[96] = {0};
    unsigned char exits[2][0x94] = {0}, targets[2][kTargetRoom + 4] = {0};
    unsigned char *list[] = {entry, old}, *doors[] = {exits[0], exits[1]};
    unsigned char victim[0x300] = {0};
    const float bounds[] = {-100, -10, -100, 100, 10, 100};
    float *out = (float*)(exits[0] + kExitMatrix), *back = (float*)(exits[1] + kExitMatrix);
    float *local = (float*)(victim + kPlaceOff);
    float camera[12], frame[12], drawn[12], shown[12], place[12], saved[12];
    int i;
    *(void**)(level + kLevelRooms) = list;
    *(void**)(level + kLevelRooms + 4) = list + 2;
    for (i = 0; i < 2; ++i) {
        *(void**)(list[i] + kRoomLevel) = level;
        *(void**)(list[i] + kRoomExits) = doors + i;
        *(void**)(list[i] + kRoomExits + 4) = doors + i + 1;
        memcpy(list[i] + kRoomBounds, bounds, sizeof bounds);
        *(void**)(exits[i] + kExitTarget) = targets[i];
        *(unsigned*)(targets[i] + kTargetRoom) = 1 - i;
    }
    rooms_identity(out);
    rooms_identity(back);
    rooms_sync(entry);
    CHECK(room_frame(old, frame) && !room_frame(hall, frame));

    memcpy(hall, old, sizeof hall);
    list[1] = hall;
    back[9] = 61.5f;
    back[10] = 3.f;
    back[11] = -17.f;
    CHECK(rooms_invert(back, out));
    rooms_sync(hall);
    CHECK(!room_frame(old, frame) && room_frame(hall, frame));
    CHECK(room_frame(entry, camera));
    /* The game places the actor at standing height and draws the root
       between the feet. These coordinates are from the first chapter. */
    *(void**)(victim + kRoomOff) = hall;
    victim[kDeadOff] = 1;
    rooms_identity(local);
    local[9] = -69.47f;
    local[10] = -1.51f;
    local[11] = 12.87f;
    rooms_identity(drawn);
    drawn[9] = -7.97f;
    drawn[10] = .52f;
    drawn[11] = -4.13f;
    rooms_compose(camera, drawn, shown);
    CHECK(character_place(victim, place));
    CHECK(fabsf(place[9] - shown[9]) < .001f && fabsf(place[10] - shown[10] - kStands) < .001f &&
        fabsf(place[11] - shown[11]) < .001f);

    remember_placement(victim, shown);
    g_set_place = count_corpse_move;
    g_refresh = fake_refresh;
    corpse_moves = 0;
    game_follow(victim, place + 9, shown[10]);
    CHECK(body_of(victim) && !corpse_moves);
    rooms_sync(entry);
    CHECK(room_frame(entry, saved) && !memcmp(camera, saved, sizeof saved));
    g_rooms.recheck = 1; /* A pause may request a rescan of the same map. */
    rooms_sync(entry);
    CHECK(room_frame(hall, saved) && !memcmp(frame, saved, sizeof saved));
    CHECK(game_placement(victim, saved) && !memcmp(shown, saved, sizeof saved));
    CHECK(body_of(victim) && character_place(victim, saved) && !memcmp(place, saved, sizeof saved));

    /* A temporary view outside the room list must not replace the map
       or clear bodies when the game returns to the level view. */
    CHECK(!rooms_sync(old));
    CHECK(rooms_sync(hall));
    CHECK(body_of(victim) && room_frame(entry, saved) && !memcmp(camera, saved, sizeof saved));

    /* A missing room transform must not look like the game moving a
       corpse to a remote respawn point. */
    *(void**)(victim + kRoomOff) = old;
    local[9] = 90;
    game_follow(victim, place + 9, shown[10]);
    CHECK(!corpse_moves && body_of(victim) && !body_of(victim)->game_room);
    g_set_place = NULL;
    g_refresh = NULL;

    /* Even the room pointers may be unchanged after loading a new map.
       Verify the relative transform independently of the chosen origin. */
    back[9] = 4;
    CHECK(rooms_invert(back, out));
    g_rooms.recheck = 1;
    rooms_sync(entry);
    CHECK(room_frame(entry, camera) && room_frame(hall, frame));
    rooms_compose(camera, back, saved);
    for (i = 0; i < 12; ++i)
        CHECK(fabsf(frame[i] - saved[i]) < .001f);
    CHECK(!body_of(victim) && !game_placement(victim, saved));
    list[0] = NULL;
    rooms_sync(hall);
    CHECK(!room_frame(entry, saved) && room_frame(hall, saved));

    memset(&g_rooms, 0, sizeof g_rooms);
    memset(g_place, 0, sizeof g_place);
    memset(g_body, 0, sizeof g_body);
    g_next_body = 0;
    if (!failed)
        puts("room reload, portal continuity and corpse placement test ok");
}

/* Fake the three RTTI descriptors used by the real scene walker. Count the
   expensive engine calls, not elapsed time on the machine running the test. */
struct SceneType {
    void* slots[kSlotGetPosition + 2];
    void* locator[5];
    void* hierarchy[4];
    void* base;
    void* type;
    char name[80];
};
static void** scene_type(struct SceneType* type, const char* name) {
    type->slots[0] = type->locator;
    type->locator[4] = type->hierarchy;
    type->hierarchy[2] = (void*)1;
    type->hierarchy[3] = &type->base;
    type->base = &type->type;
    type->type = type->name;
    strcpy_s(type->name + 8, sizeof type->name - 8, name);
    return type->slots + 1;
}

static unsigned char scene_mesh[32];
static int positions, indices;
static float scene_y;
static int __fastcall scene_count(void* object, void* edx) { return 1; }
static void* __fastcall scene_get(void* object, void* edx, int i) { return scene_mesh; }
static void __fastcall scene_position(void* buffer, void* edx, float* out, int i) {
    ++positions;
    out[0] = (i >= 3 ? 5.f : 0.f) + (i % 3 == 2 ? 1.f : 0.f);
    out[1] = scene_y;
    out[2] = i % 3 == 1 ? 1.f : 0.f;
}
static int __fastcall scene_index(void* buffer, void* edx, int t, int k) {
    ++indices;
    return 3 * t + k;
}

static void scene_test(void) {
    static struct SceneType solid, vertices, triangles;
    static unsigned char scene[2][16], object[256], vb[12], tb[12], replacement[12];
    float center[3] = {0}, out[18], *world = (float*)(object + kWorld);
    *(void**)(scene[0] + kChild) = *(void**)(scene[1] + kChild) = object;
    *(void***)object = scene_type(&solid, ".?AVP_VirtualObject@@");
    *(void***)vb = scene_type(&vertices, ".?AVP_VertexBuffer@@");
    *(void***)tb = scene_type(&triangles, ".?AVP_TriangleBuffer@@");
    (*(void***)vb)[kSlotGetPosition] = (void*)scene_position;
    (*(void***)tb)[kSlotGetVertexIndex] = (void*)scene_index;
    *(int*)(vb + 8) = 6;
    *(int*)(tb + 8) = 2;
    *(void**)(scene_mesh + 0x18) = vb;
    *(void**)(scene_mesh + 0x1c) = tb;
    g_mesh_count = scene_count;
    g_mesh = scene_get;
    g_calc_world = fake_refresh;
    rooms_identity(world);
    geometry_reset(scene[0]);
    /* A limited first query must not truncate the next body's mesh. */
    CHECK(native_level_triangles(actor, NULL, 0, center, 8, out, 1) == 1 && out[0] == 0);
    CHECK(positions == 6 && indices == 3);
    center[0] = 5;
    CHECK(native_level_triangles(skin, NULL, 0, center, 1, out, 2) == 1 && out[0] == 5);
    CHECK(native_level_triangles(actor, NULL, 0, center, 8, out, 2) == 2 && out[0] == 0 && out[9] == 5);
    CHECK(positions == 6 && indices == 6);
    *(void**)(scene[0] + kChild) = NULL;
    CHECK(native_level_triangles(actor, NULL, 0, center, 8, out, 2) == 0);
    *(void**)(scene[0] + kChild) = object;

    /* Rotation without translation, buffer replacement, a new pass and a
       new scene must all read fresh data, even at the same object address. */
    world[0] = world[8] = -1;
    center[0] = -5;
    CHECK(native_level_triangles(actor, NULL, 0, center, 1, out, 2) == 1 && out[0] == -5);
    memcpy(replacement, vb, sizeof vb);
    *(void**)(scene_mesh + 0x18) = replacement;
    scene_y = .25f;
    CHECK(native_level_triangles(actor, NULL, 0, center, 1, out, 2) == 1 && out[1] == .25f);
    geometry_pass();
    center[1] = scene_y = -4.f; /* now entirely outside the previous bounds */
    CHECK(native_level_triangles(actor, NULL, 0, center, 1, out, 2) == 1 && out[1] == -4.f);
    geometry_reset(scene[1]);
    center[1] = scene_y = .75f;
    CHECK(native_level_triangles(actor, NULL, 0, center, 1, out, 2) == 1 && out[1] == .75f);
    CHECK(positions == 30 && indices == 30);

    /* The same small object touches only one query's body. */
    *(int*)(replacement + 8) = 3;
    *(int*)(tb + 8) = 1;
    center[0] = 0;
    center[1] = scene_y;
    g_player = actor;
    *(float*)(actor + kHealthOff) = 1;
    CHECK(native_level_triangles(actor, center, 1, center, 2, out, 2) == 0);
    CHECK(native_level_triangles(skin, NULL, 0, center, 2, out, 2) == 1);
    CHECK(positions == 33 && indices == 33);
    *(void**)(object + kName) = "M79";
    CHECK(native_level_triangles(skin, NULL, 0, center, 2, out, 2) == 0);
    *(void**)(object + kName) = NULL;
    geometry_pass();
    g_geometry.faces = kLevelFaces;
    CHECK(native_level_triangles(actor, NULL, 0, center, 2, out, 2) == 1);
    CHECK(native_level_triangles(actor, NULL, 0, center, 2, out, 2) == 1);
    CHECK(positions == 36 && indices == 39);
    geometry_pass();
    g_geometry.vertices = kVertices;
    CHECK(native_level_triangles(actor, NULL, 0, center, 2, out, 2) == 1);
    CHECK(native_level_triangles(actor, NULL, 0, center, 2, out, 2) == 1);
    CHECK(positions == 42 && indices == 45);
    geometry_reset(NULL);
    CHECK(native_level_triangles(actor, NULL, 0, center, 2, out, 2) == 0);
    g_player = NULL;
    g_mesh_count = NULL;
    g_mesh = NULL;
    g_calc_world = NULL;
    if (!failed)
        puts("scene geometry reuse, per-body filters, invalidation and capacity test ok");
}
static void __fastcall fake_expire(void* p, void* edx, int stop) {
    CHECK((p == flying || p == bullet) && stop);
    if (p == flying)
        ++consumed;
    else
        ++stopped_shots;
}
static void interrupt_roll_test(const struct GunOwner* owner, float dt) {
    struct GunOwner probe = *owner;
    float player[3] = {0, 0, -5}, blocker[3] = {0, 0, owner->start[2] + .81f};
    float saved[12];
    memcpy(saved, actor + kPlaceOff, sizeof saved);
    CHECK(!gun_run(0, &probe, probe.start, blocker, dt, 0));
    CHECK(probe.roll.resumeFrame == g_gun_frame + 1);
    probe.motion = 0;
    ((float*)(actor + kPlaceOff))[0] = ((float*)(actor + kPlaceOff))[8] = -1;
    ++g_gun_frame;
    CHECK(gun_run(0, &probe, probe.start, player, dt, 0) == 2);
    --g_gun_frame;
    memcpy(actor + kPlaceOff, saved, sizeof saved);
    probe = *owner;
    CHECK(!gun_run(0, &probe, probe.start, player, dt, 1));
    probe.roll.serial++;
    CHECK(!gun_run(0, &probe, probe.start, player, dt, 0)); // reused drop slot
    probe = *owner;
    probe.roll.room = NULL;
    CHECK(!gun_run(0, &probe, probe.start, player, dt, 0));
    probe = *owner;
    probe.playing[1] = 0;
    CHECK(!gun_run(0, &probe, probe.start, player, dt, 0));
    probe = *owner;
    probe.ticked = 0;
    CHECK(!gun_seek(&probe, player, dt));
    probe = *owner;
    knocked_down = 1;
    CHECK(!gun_seek(&probe, player, dt));
    knocked_down = 0;
    CHECK(!memcmp(saved, actor + kPlaceOff, sizeof saved));
}

static struct TestClipModel {
    void** table;
    float length;
} clip_model[2];

static float __fastcall test_duration(struct TestClipModel* model, void* edx, int clip) {
    CHECK(clip == kGunRoll || hurt_clip(clip));
    return model->length;
}

static void attach_clips(unsigned char* anims, float action, float movement) {
    static void* table[0x78 / 4 + 1];
    static unsigned char layers[2][0x30];
    static unsigned char* tracks[] = {layers[0], layers[1]};
    table[0x78 / 4] = test_duration;
    for (int i = 0; i < 2; ++i) {
        clip_model[i].table = table;
        clip_model[i].length = i ? movement : action;
        *(void**)(layers[i] + 0x22) = &clip_model[i];
    }
    *(void**)(anims + 0x25) = tracks;
    g_gun_clip_clock = 1;
}

static void character_guard_test(void) {
    unsigned char anims[0x30] = {0};
    const float shortHit = 61.f * (1.f / 120.f);
    float lengths[] = {.2f, .25f, .35f, shortHit, .65f, .8f, 1.f, 1.25f};
    for (int i = 0; i < 8; ++i) {
        attach_clips(anims, lengths[i], lengths[7-i]);
        for (int k = 0; k < 2; ++k) {
            int clip = 47 + 70 * (i / 2) + (i & 1);
            float start = gun_clip_start(anims, k, clip, 0);
            CHECK(fabsf(clip_model[k].length - start - kHurtTail) < .00001f);
            start = gun_clip_start(anims, k, kGunRoll, .69f);
            CHECK(start > 0 && start <= .69f && start < clip_model[k].length);
        }
    }
    attach_clips(anims, NAN, .01f);
    CHECK(!gun_clip_start(anims, 0, 47, 0) && !gun_clip_start(anims, 1, kGunRoll, .69f));
    CHECK(!gun_clip_start(NULL, 0, 47, 0));
    g_gun_clip_clock = 0;
    // Reproduce the observed 0xbed99998 when starting the short clip at 0.933 s.
    float overrun = shortHit - (1.f - kHurtTail);
    CHECK(overrun == -.42499995f);
    float steps[] = {overrun, 0, NAN, INFINITY, 1.e-20f, .001f};
    for (int i = 0; i < 6; ++i) {
        float left = .00581f, step = steps[i];
        guard_character_step(&left, &step);
        CHECK(left == .00581f && step > 0 && step <= left && left - step < left);
        CHECK(i == 5 ? step == steps[i] : step == left);
    }
    float stuck = 8388608.f, bad = overrun;
    guard_character_step(&stuck, &bad);
    CHECK(!stuck);
    float paused = 0, next = 0;
    guard_character_step(&paused, &next);
    CHECK(!paused && !next);

    struct TickWatch busy = {0}, idle = {0}, slow = {0}, changing = {0}, gap = {0}, suspended = {0};
    for (int i = 0; i <= 20; ++i) {
        DWORD now = 0xffffe000u + 1000 * i; // include GetTickCount wraparound
        ULONGLONG cpu = i * 9000000ULL;
        CHECK(tick_stalled(&busy, 1, now, cpu) == (i >= 15));
        CHECK(!tick_stalled(&idle, 2, now, cpu));
        CHECK(!tick_stalled(&slow, 3, now, cpu / 4));
        CHECK(!tick_stalled(&changing, 5 + 2 * (i / 14), now, cpu));
        CHECK(!tick_stalled(&gap, 7, now + (i < 12 ? 0 : 5000), cpu));
        CHECK(!tick_stalled(&suspended, 9, now, i < 12 ? cpu : 11 * 9000000ULL));
    }
    if (!failed)
        puts("animation step, clip duration and busy tick watchdog test ok");
}

static void roll_exit_test(struct GunOwner* o, float dt, int wounded, int draw) {
    float* model = (float*)(actor + kPlaceOff);
    float z = model[11];
    unsigned char lower[kChoiceBytes] = {0}, upper[kChoiceBytes] = {0}, copies[kChoiceBytes * 2];
    void *lo = lower, *hi = upper;
    // Recorded after pickup: 47/47 still selected, with no new hit.
    // The upper layer may instead start a legitimate draw.
    *(int*)(lower + kChoiceNumber) = *(int*)(lower + kChoiceMessageNumber) = wounded ? 117 : 47;
    lower[kChoiceSpeaks] = 1;
    memcpy(upper, lower, sizeof upper);
    if (draw) {
        lower[kChoiceStarts] = 1;
        *(int*)(lower + kChoiceNumber) = *(int*)(lower + kChoiceMessageNumber) = 45;
        *(int*)(upper + kChoiceNumber) = *(int*)(upper + kChoiceMessageNumber) = wounded ? 118 : 48;
    }
    CHECK(o->rollTail > 0 && o->playing[0] == kGunRoll && guns_actor(actor) == o);
    // Both layers can select 47 after the pickup but have different lengths.
    float actionLength = wounded ? 1.f : 61.f * (1.f / 120.f);
    float movementLength = draw ? .75f : .35f;
    attach_clips(image + 100, actionLength, movementLength);
    gun_idle(image + 100, &lo, &hi, copies);
    if (draw)
        CHECK(lo == lower && lower[kChoiceStarts] && lower[kChoiceSpeaks]);
    else {
        CHECK(lo != lower && copies[kChoiceStarts] && !copies[kChoiceSpeaks]);
        CHECK(*(int*)(copies + kChoiceNumber) == (wounded ? 117 : 47));
        CHECK(fabsf(*(float*)(copies + kChoiceTime) - (actionLength - kHurtTail)) < .001f);
    }
    unsigned char* legs = copies + kChoiceBytes;
    CHECK(hi != upper && legs[kChoiceStarts] && legs[kChoiceSpeaks]);
    CHECK(*(int*)(legs + kChoiceMessageNumber) == 12 && *(int*)(legs + kChoiceNumber) == (wounded ? 117 : 47) + draw);
    CHECK(fabsf(*(float*)(legs + kChoiceTime) - (movementLength - kHurtTail)) < .001f);
    CHECK(!o->playing[0] && !o->playing[1] && !o->unarmedAnims);
    model[11] += 1.6f;
    guns_finish_actor(o, actor);
    CHECK(fabsf(model[11] - z) < .001f);
    model[11] -= 3.5f; // late root displacement after CharacterTick
    guns_frame(dt);
    CHECK(!o->ticked && fabsf(model[11] - z) < .001f);
    CHECK(guns_actor(actor) == o);
    model[11] += .09f; // ordinary movement belongs to the game
    guns_finish_actor(o, actor);
    guns_frame(dt);
    CHECK(fabsf(model[11] - z - .09f) < .001f);
    for (int i = 0; i < 32 && o->rollTail > 0; ++i) {
        guns_actor(actor);
        guns_frame(dt);
    }
    CHECK(o->rollTail <= 0 && !gun_roll_busy(NULL));
    // The draw can outlast the roll by one tick without blocking a
    // different runner from rolling.
    if (o->rootTail > 0) {
        CHECK(guns_actor(actor) == o);
        guns_frame(dt);
    }
    CHECK(o->rootTail <= 0 && !guns_actor(actor));
}

static float recovery_test(float from[3], float way[3], int foreign, int fps, int wounded, int allowRoll,
                           int otherRolling) {
    const float dt = 1.f / fps;
    float* model = (float*)(actor + kPlaceOff);
    int i, turned = 0, ran = 0, rolled = 0, initial = consumed;
    unsigned char idle[kChoiceBytes] = {0}, copies[kChoiceBytes * 2];
    struct GunOwner* o;
    rooms_identity(model);
    model[10] = kStands;
    model[0] = model[8] = -1;
    *(void**)(actor + kAnimsOff) = image + 100;
    attach_clips(image + 100, 1.f, 1.f);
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
    if (!allowRoll && !otherRolling)
        o->roll.serial = ~0u; // same trajectory, but the roll has already been used
    struct GunOwner* other = &g_gun_owner[124 % kMen];
    if (otherRolling) {
        CHECK(other != o && !other->actor);
        other->actor = image + 0x1000;
        other->number = 124;
        other->motion = kGunRoll;
        other->goal = 2;
        other->roll.serial = g_drop[0].serial + 1;
    }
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
        idle[kChoiceSpeaks] = previous == kGunRoll;
        gun_idle(image + 100, &lo, &hi, copies);
        if (previous == kGunRoll) {
            CHECK(allowRoll && o->roll.serial == g_drop[0].serial);
            for (int layer = 0; layer < 2; ++layer) {
                unsigned char* choice = copies + layer * kChoiceBytes;
                CHECK(choice[kChoiceSpeaks] == (layer && !rolled) && choice[kChoiceStarts] == !rolled);
                if (choice[kChoiceSpeaks])
                    CHECK(*(int*)(choice + kChoiceMessageNumber) == 12);
                if (!rolled)
                    CHECK(*(float*)(choice + kChoiceTime) > .3f && *(float*)(choice + kChoiceTime) <= .70f);
            }
            if (!rolled) {
                interrupt_roll_test(o, dt);
                model[11] += 3.5f;
                guns_finish_actor(o, actor);
                CHECK(fabsf(model[11] - z) < .001f);
            }
            ++rolled;
        }
        if (previous) {
            int clip = previous == kGunRoll ? kGunRoll : previous + 70 * wounded;
            CHECK(*(int*)((unsigned char*)lo + kChoiceNumber) == clip);
            CHECK(*(int*)((unsigned char*)hi + kChoiceNumber) == clip);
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
        if (otherRolling)
            other->seen = g_gun_frame;
        guns_frame(dt);
        if (o->motion == kGunRoll && previous != kGunRoll)
            CHECK(!rolled && weapon_grounded(0));
        CHECK(fabsf(model[11] - z) <= dt * (previous == kGunRoll ? 4.65f : wounded ? 2.53f : 3.f) + .001f);
        if (previous == kGunRoll)
            CHECK(model[8] > .9f && model[11] > z);
        if (wounded && (i + 1) * dt < .36f)
            CHECK(!o->motion);
        if (o->motion == 10 || o->motion == 11) {
            CHECK(fabsf(model[11] - z) < .001f);
            ++turned;
        } else if (o->motion == 2) {
            CHECK(model[8] > .9f && (previous == 2 ? model[11] > z : model[11] == z));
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
                CHECK(model[11] == current[2]);
                probe.playing[1] = 2;
                probe.speed = 3.f;
                CHECK(gun_run(0, &probe, current, threat, .20f, 0) == 2);
                CHECK(model[11] > current[2] && model[11] - current[2] <= .121f);
                memcpy(model, saved, sizeof saved);
            }
            ++ran;
        }
    }
    CHECK(turned * dt > .26f && turned * dt < .40f && ran * dt > .10f);
    CHECK(allowRoll ? rolled * dt > .20f && rolled * dt < .70f : !rolled);
    if (otherRolling) {
        CHECK(gun_roll_busy(o));
        other->motion = 0;
        other->rollTail = .10f;
        CHECK(gun_roll_busy(o));
        other->rollTail = 0;
        CHECK(!gun_roll_busy(o));
    }
    CHECK(consumed == initial + 1 && !g_gun_count && game_weapon_id(actor) == (foreign ? 3 : 7));
    CHECK(gun_clip(arsenal, 0) == (foreign ? 5 : 2));
    if (allowRoll)
        roll_exit_test(o, dt, wounded, foreign);
    else {
        void *lo = idle, *hi = idle;
        float z = model[11];
        CHECK(o->rootTail > 0 && !o->rollTail && !gun_roll_busy(other) && guns_actor(actor) == o);
        *(int*)(idle + kChoiceNumber) = 12;
        gun_idle(image + 100, &lo, &hi, copies);
        CHECK(((unsigned char*)lo)[kChoiceStarts] && *(int*)((unsigned char*)lo + kChoiceNumber) == 12);
        CHECK(!o->playing[0] && !o->playing[1] && !o->unarmedAnims);
        guns_finish_actor(o, actor);
        model[11] += 2.358f;
        guns_frame(.008f);
        CHECK(!o->ticked && fabsf(model[11] - z) < .001f);
        CHECK(guns_actor(actor) == o);
        model[11] += .09f;
        guns_frame(dt);
        CHECK(fabsf(model[11] - z - .09f) < .001f);
        for (int j = 0; j < 32 && o->rootTail > 0; ++j) {
            guns_actor(actor);
            guns_frame(dt);
        }
        CHECK(o->rootTail <= 0 && !guns_actor(actor));
    }
    guns_clear();
    *(void**)(image + 100 + 0x25) = NULL;
    g_gun_clip_clock = 0;
    return i * dt;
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
    // Test the idle pose while the enemy is still unarmed.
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

static void weapon_scene(int id) {
    float bounds[] = {-30, -2, -30, 30, 30, 30};
    setup(id);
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
    *(const char**)(skin + kSkinName) = "C7_All_KillerSuit";
    skin[kAutoAimTarget] = 1;
    *(void**)(actor + kRoomOff) = room;
    *(float*)(actor + kHealthOff) = 1.f;
    *(unsigned*)(actor + kIdOff) = 123;
    rooms_identity((float*)(actor + kPlaceOff));
    *(float*)(actor + kPlaceOff + 40) = kStands;
    *(void**)(bullet + kShotSystemOff) = system_object;
    *(void**)(bullet + kShotTypeOff) = round_type;
    *(const char**)(round_type + kTypeName) = "bullet_beretta";
    round_type[kTypeHarmsOff] = 1;
    *(void**)system_object = vtable;
    *(void**)(vtable + 0x2c) = (void*)fake_create;
    gun_load_clip(arsenal, 0, 3);
}

static int physicalCorpse, landingCalls;
static unsigned char landingMessage[0x60];
static float landingPoint[3];
int test_owns_landing(void* character) { return character == actor && physicalCorpse; }

static void __fastcall fake_landing(void* sys, void* edx, void* message, unsigned owner, void* here,
                                   const float* from, const float* at, const float* axes, void* extra) {
    CHECK(sys == system_object && here == room && owner == 123 && !extra && !g_request);
    CHECK(!memcmp(from,at,12) && !memcmp(axes+9,at,12));
    memcpy(landingMessage,message,sizeof landingMessage);
    memcpy(landingPoint,at,sizeof landingPoint);
    ++landingCalls;
}

static void landing_test(void) {
    unsigned char table[124*kCharacterStride] = {0}, *entry = table+123*kCharacterStride;
    unsigned char time[0x1c] = {0}, msg[0x60];
    const float turn[] = {0,0,-1, 0,1,0, 1,0,0, 12,3,-7};
    float p[3] = {13,3,-9}, up[3] = {0,1,0}, local[12];
    int wasReady = g_gun_fire_ready, oldBlood = g_wounds_enabled;
    struct GunRequest outer = {0};
    weapon_scene(3);
    rooms_identity(local);
    memcpy(g_rooms.frame[0],turn,sizeof turn);
    *(void**)(actor+kCharacterProjectiles) = system_object;
    *(void**)(image+kCharacterTable) = table;
    *(unsigned*)(image+kCharacterCapacity) = 124;
    *(void**)entry = actor;
    entry[kCharacterOccupied] = 1;
    *(void**)time = image+kTimeVtableRva;
    *(float*)(time+4) = 1.f/60;
    g_landing_time = time;
    g_gun_fire_ready = physicalCorpse = 1;
    g_gun_create = fake_landing;
    g_weapon_enabled = g_wounds_enabled = 0;
    g_request = &outer;
    game_corpse_landed(actor,p,up);
    CHECK(landingCalls == 1 && g_request == &outer);
    CHECK(fabsf(landingPoint[0]-2) < .001f && fabsf(landingPoint[1]-.015f) < .001f &&
          fabsf(landingPoint[2]-1) < .001f);
    CHECK(!memcmp(time,landingMessage+0x11,sizeof time) && *(int*)(landingMessage+kCreateCount)==1);
    CHECK(!_stricmp((char*)landingMessage+kCreateName,"dummy_character_land") &&
          !_stricmp((char*)landingMessage+kCreateBone,"torso"));
    memcpy(msg,landingMessage,sizeof msg);
    g_landing_time = NULL;
    // Two late animation events. Both must leave the outer request alone.
    for (int i=0; i<2; ++i)
        gun_create(system_object,NULL,msg,123,room,local+9,local+9,local,NULL);
    CHECK(landingCalls==1 && g_request==&outer);
    g_request = NULL;
    physicalCorpse = 0;
    gun_create(system_object,NULL,msg,123,room,local+9,local+9,local,NULL);
    CHECK(landingCalls==2);
    physicalCorpse = 1;
    strcpy_s((char*)msg+kCreateBone,12,"pelvis");
    gun_create(system_object,NULL,msg,123,room,local+9,local+9,local,NULL);
    CHECK(landingCalls==3);
    strcpy_s((char*)msg+kCreateBone,12,"Torso");
    strcpy_s((char*)msg+kCreateName,28,"dummy_character_roll");
    gun_create(system_object,NULL,msg,123,room,local+9,local+9,local,NULL);
    CHECK(landingCalls==4);
    entry[kCharacterOccupied] = 0;
    game_corpse_landed(actor,p,up);
    CHECK(landingCalls==4 && !physical_landing_cue(system_object,landingMessage,123));
    *(void**)(image+kCharacterTable) = NULL;
    *(unsigned*)(image+kCharacterCapacity) = 0;
    *(void**)(actor+kCharacterProjectiles) = NULL;
    physicalCorpse = 0;
    g_gun_fire_ready = wasReady;
    g_wounds_enabled = oldBlood;
    puts("Landing: contact position, native timing, duplicate torso events and live cues OK");
}

static void drop_test(void) {
    int i;
    unsigned char message[0x60] = {0};
    unsigned char camera[1024] = {0};
    float line[3] = {0, 1.2f, -1}, way[3] = {0, 0, 1}, m[12];
    weapon_scene(3);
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
    gun_placements = 0;
    CHECK(gun_move_model(&g_drop[0], m) && !gun_placements);
    *(float*)(flying + kShotAxesOff) += .01f;
    CHECK(gun_move_model(&g_drop[0], m) && gun_placements == 1);
    *(float*)(flying + kShotPosOff) += .01f;
    CHECK(gun_move_model(&g_drop[0], m) && gun_placements == 2);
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
    *(const char**)(skin + kSkinName) = "lupino_jack";
    guns_death(actor);
    gun_create(system_object, NULL, message, 123, room, m + 9, m + 9, m, NULL);
    CHECK(g_gun_count == 1 && gun_in_flight(flying) && g_drop[0].ammo == 3 && !g_drop[0].recover);
    // The engine recycles the address into a completely unrelated projectile.
    gun_init(flying, NULL, 765, skin, room, m + 9, m + 9, m);
    CHECK(!g_gun_count && !weapon_pose(0, m));
    // A sniper can report the hit synchronously with no nested flight.
    *(const char**)(skin + kSkinName) = "C7_All_KillerSuit";
    g_camera = camera;
    g_player = image;
    rooms_identity((float*)(camera + kCameraMatrix));
    *(void**)(camera + kViewRoom) = room;
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
    *(int*)(image + kWeaponOff) = 7;
    CHECK(gun_hit(actor, g_player, "Gun") && game_weapon_id(actor) == 3 && !g_gun_count);
    *(int*)(image + kWeaponOff) = 15;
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
        *(const char**)(round_type + kTypeName) = "bullet_shotgun_straight";
        gun_ray_begin(bullet, NULL, 1, start, across);
        gun_ray_end(bullet, start, end, 1);
        CHECK(!g_gun_count && game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 5);
        *(const char**)(round_type + kTypeName) = "bullet_beretta";
        *(const char**)(skin + kSkinName) = "bb";
        gun_ray_begin(bullet, NULL, 1, start, across);
        gun_ray_end(bullet, start, end, 1);
        CHECK(!g_gun_count && game_weapon_id(actor) == 3 && gun_clip(arsenal, 0) == 5);
        *(const char**)(skin + kSkinName) = "C7_All_KillerSuit";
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
        *(int*)pocket[5] = 6;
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
            for (int foreign = 0; foreign <= 1; ++foreign)
                for (int wounded = 0; wounded <= 1; ++wounded) {
                    float run = recovery_test(line, way, foreign, fps[i], wounded, 0, 0);
                    float roll = recovery_test(line, way, foreign, fps[i], wounded, 1, 0);
                    if (wounded)
                        CHECK(recovery_test(line, way, foreign, fps[i], wounded, 0, 1) == run);
                    printf("recovery %d fps foreign %d wounded %d run %.3f roll %.3f s\n",
                           fps[i], foreign, wounded, run, roll);
                    CHECK(roll < run - .08f);
                }
        }
        if (!failed)
            puts("roll exits, delayed 3.5 m displacement, native draw and concurrent runners ok");
    }
}

static int damages, invulnerable;
static int __fastcall hit_native(void* who, void* edx, float amount, int type, void* shooter, void* bone) {
    CHECK(who == actor && shooter == image);
    if (!invulnerable)
        *(float*)(actor + kHealthOff) -= amount;
    ++damages;
    return 17;
}

static void enemy_scene(int id) {
    guns_clear();
    weapon_scene(id);
    damages = invulnerable = 0;
    g_bullet = hit_native;
    g_player = image;
    *(int*)(image + kWeaponOff) = 3;
    *(float*)(actor + kHealthOff) = 100;
    if (weapon_single(id) != id)
        gun_load_clip(arsenal, 1, 7);
    *(int*)pocket[weapon_single(id)] = 22;
}

static int woundHits, woundFrames, woundDraws, woundClears, woundDrops;
static int woundDisabled, woundDisables;
static int woundPlayer, woundPart, woundWeapon, woundDead, woundDrawDead;
static void* woundTop;
static float woundRoot[12], woundHand[12], woundRange;
static float areaDir[3], areaSource[3], areaDamage = 7.5f;
static struct RagdollAreaContact nearby;
static int areaQueries, nativeFire;
int test_area_contacts(const float center[3], float radius, struct RagdollAreaContact* out, int capacity) {
    ++areaQueries;
    if (!nearby.character || nearby.distance > radius || !capacity) return 0;
    CHECK(fabsf(center[0]-12) < .001f && fabsf(center[2]-.25f) < .001f);
    out[0] = nearby;
    return 1;
}
static float bruisePoint[3], bruiseDir[3], bruiseDamage;
static int cooling;
int wounds_fire_cooling(void* who, unsigned id, void* top) {
    CHECK(who == actor && id == 6 && top == woundTop);
    return cooling;
}
void test_wound_hit(void* who, unsigned id, void* top, int part, const float point[3],
                    const float dir[3], int weapon, float damage, int dead, int player, float rangeMeters) {
    float m[12];
    CHECK(who == actor && id == 6 && top == woundTop && player == woundPlayer);
    if (weapon == WOUNDS_FATAL_FIRE) {
        CHECK(part == kHead && dead && !point && !dir && damage == 0);
        woundWeapon = weapon;
        ++woundHits;
        return;
    }
    CHECK(point && dir && !!dead == !!game_is_dead(actor));
    CHECK(game_wounds_bone(who, part, m));
    if (weapon == WOUNDS_PIPE || weapon == WOUNDS_BAT) {
        memcpy(bruisePoint, point, sizeof bruisePoint);
        memcpy(bruiseDir, dir, sizeof bruiseDir);
        bruiseDamage = damage;
    } else if (weapon == WOUNDS_FIRE || weapon == WOUNDS_BLAST) {
        CHECK(damage == areaDamage);
        if (nearby.character)
            CHECK(!memcmp(nearby.point, point, 12));
        else
            CHECK(!memcmp(m + 9, point, 12));
        CHECK(fabsf(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2] - 1) < .001f);
        for (int i = 0; i < 3; ++i)
            areaSource[i] = point[i] - dir[i] * rangeMeters;
        memcpy(areaDir, dir, sizeof areaDir);
    } else {
        CHECK(damage == 5);
        if (!player)
            CHECK(weapon == 3 && part == kTorso && !memcmp(m + 9, point, 12));
    }
    woundPart = part;
    woundWeapon = weapon;
    woundDead = dead;
    woundRange = rangeMeters;
    ++woundHits;
}
void test_wound_place(void* top, const float roomToLevel[12], const float placement[12], int player, int dead) {
    float m[12];
    CHECK(top == woundTop && game_wounds_bone(actor, kHandL, m));
    CHECK(player == woundPlayer && !!dead == !!game_is_dead(actor));
    woundDrawDead = dead;
    for (int i = 0; i < 12; ++i) {
        CHECK(roomToLevel[i] == g_draw[i]);
        CHECK(fabsf(placement[i] - woundRoot[i]) < .001f);
        CHECK(fabsf(m[i] - woundHand[i]) < .001f);
    }
    ++woundDraws;
}
void test_wound_frame(float dt) { ++woundFrames; }
void test_wound_disable(int id) { woundDisabled = id; ++woundDisables; }
void test_wound_clear(void) { ++woundClears; }
static void* expectedDrop = actor;
void test_wound_forget(void* who) { CHECK(who == expectedDrop); ++woundDrops; }

static void* shownCorpse;
int test_has_corpse_pose(void) { return shownCorpse != NULL; }
static int shadowsUpdated, shadowThrows;
int test_corpse_pose(void* character) { return character == shownCorpse; }
static void __fastcall update_shadow(void* character, void* edx) {
    CHECK(character == actor && edx == image);
    CHECK(actor[kSettledOff] == (shadowsUpdated != 0));
    ++shadowsUpdated;
    if (shadowThrows) RaiseException(0xe0011234, 0, 0, NULL);
}
static void corpse_shadow_test(void) {
    unsigned char saved = actor[kSettledOff];
    g_shadow_update = update_shadow;
    actor[kSettledOff] = 0;
    shadow_update_detour(actor, image);
    CHECK(shadowsUpdated == 1 && !actor[kSettledOff]);
    shownCorpse = actor;
    shadow_update_detour(actor, image);
    CHECK(shadowsUpdated == 2 && !actor[kSettledOff]);
    actor[kSettledOff] = 1;
    shadow_update_detour(actor, image);
    CHECK(shadowsUpdated == 3 && actor[kSettledOff] == 1);
    actor[kSettledOff] = 0;
    shadowThrows = 1;
    __try {
        shadow_update_detour(actor, image);
        CHECK(0);
    } __except (GetExceptionCode() == 0xe0011234 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        CHECK(shadowsUpdated == 4 && !actor[kSettledOff]);
    }
    shadowThrows = 0;
    actor[kSettledOff] = saved;
    g_shadow_update = NULL;
    shownCorpse = NULL;
    if (!failed) puts("Corpse shadow update, native fall and exception cleanup ok");
}

static int scenePasses, poolFrames, poolDraws, poolPass;
static unsigned char reticleRoot[kParent+4], reticleChild[kParent+4], otherMesh[kParent+4];
static int showReticle, protectedDot, drawnShadows, drawnBlood;
static int stepPass, stepQueries;
void wounds_pool_scene(void) {
    CHECK(g_scene && g_scene == g_view_scene);
    ++stepQueries;
    stepPass = scenePasses;
}
static float poolRoom[12];

static void* __fastcall pool_view(void* view, void* edx) { return view; }
static unsigned char __fastcall pool_visible(void* scene, void* edx) { return *(unsigned char*)scene; }
static void __fastcall pool_render(void* scene, void* edx, void* camera) {
    CHECK(camera == image);
    if (showReticle) {
        int before = poolDraws;
        game_wounds_before_output(NULL);
        game_wounds_before_output(otherMesh);
        CHECK(poolDraws == before);
        game_wounds_before_output(reticleChild);
        game_wounds_before_output(reticleRoot);
        CHECK(poolDraws == before); /* the floor is not ready yet */
    }
    ++scenePasses;
}
void wounds_pool_frame(float dt) {
    CHECK(dt == g_world_dt);
    ++poolFrames;
}
static int lightPasses, samplingLights;
void wounds_shadow_view(void) { CHECK(!samplingLights); }
void wounds_shadow_pass(const float room[12]) {
    CHECK((room != NULL) != samplingLights);
    if (room) {
        CHECK(!memcmp(room,g_draw,sizeof g_draw));
        ++lightPasses;
    }
    samplingLights = room != NULL;
}
int game_shadow_ray(void* top, const float center[3], float ray[3]) { return 0; }
int wounds_floor_draw(const float room_to_level[12], int reticle, int blood, int shadows) {
    CHECK(!samplingLights);
    drawnBlood = blood;
    drawnShadows = shadows;
    protectedDot = reticle;
    ++poolDraws;
    poolPass = scenePasses;
    memcpy(poolRoom, room_to_level, sizeof poolRoom);
    return 1;
}

static void pool_scene_test(void) {
    unsigned char level[16] = {0}, here[96] = {0}, *rooms[] = {here};
    unsigned char view[kViewPassIndex + 4] = {0}, scene = 1, other = 1;
    const float turn[] = {0,0,-1, 0,1,0, 1,0,0, 12,3,-7};
    *(void**)(level + kLevelRooms) = rooms;
    *(void**)(level + kLevelRooms + 4) = rooms + 1;
    *(void**)(here + kRoomLevel) = level;
    *(void**)(view + kViewRoom) = here;
    *(void**)(view + kViewScene) = &scene;
    g_view_begin = pool_view;
    g_render_scene = pool_render;
    g_does_render = pool_visible;
    g_ready.pools = g_wounds_enabled = 1;
    after_camera(NULL);
    CHECK(poolFrames == 1 && woundFrames == 1);
    /* No model_added callback. A pool can be visible without its owner. */
    CHECK(view_detour(view, NULL) == view && !g_scene);
    render_scene_detour(&other, NULL, image);
    scene = 0;
    render_scene_detour(&scene, NULL, image);
    CHECK(!poolDraws);
    scene = 1;
    render_scene_detour(&scene, NULL, image);
    CHECK(poolDraws == 1 && poolPass == 3 && !memcmp(poolRoom, g_rooms.frame[0], sizeof poolRoom));
    CHECK(stepQueries==1 && stepPass==2);
    memcpy(g_rooms.frame[0], turn, sizeof turn);
    view_detour(view, NULL);
    render_scene_detour(&scene, NULL, image);
    CHECK(poolDraws == 2 && poolPass == 4 && !memcmp(poolRoom, turn, sizeof turn) && poolFrames == 1);
    g_wounds_enabled = 0;
    after_camera(NULL);
    render_scene_detour(&scene, NULL, image);
    g_wounds_enabled = 1;
    *(void**)(view + kViewRoom) = NULL;
    view_detour(view, NULL);
    render_scene_detour(&scene, NULL, image);
    CHECK(scenePasses == 6 && poolDraws == 2 && poolFrames == 1);
    CHECK(stepQueries==2 && stepPass==3);
    {
        void* savedPlayer = g_player;
        unsigned char* savedBase = g_base;
        unsigned char player[0x800] = {0};
        g_base = image;
        g_player = player;
        *(void**)(view + kViewRoom) = here;
        view_detour(view, NULL);
        *(void**)(player + kCrosshair + kCrosshairMesh) = reticleRoot;
        *(void**)(reticleChild + kParent) = reticleRoot;
        *(void**)(otherMesh + kParent) = otherMesh;
        showReticle = 2;
        render_scene_detour(&scene, NULL, image); /* unrecognised layout */
        CHECK(poolDraws == 3 && poolPass == 7 && !protectedDot);
        *(void**)(player + kCrosshair) = image + kCrosshairVtableRva;
        render_scene_detour(&other, NULL, image);
        CHECK(poolDraws == 3 && scenePasses == 8);
        showReticle = 1;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 4 && poolPass == 9 && protectedDot);
        game_wounds_before_output(reticleChild);
        CHECK(poolDraws == 4);
        showReticle = 0;
        render_scene_detour(&scene, NULL, image); /* known but hidden */
        CHECK(poolDraws == 5 && poolPass == 10 && !protectedDot);

        /* Three room groups share the device and scene. Even a reticle
           in an early group must not use up the final floor draw. */
        *(void**)(view + kViewPassBegin) = image;
        *(void**)(view + kViewPassEnd) = image + 3*kViewPassBytes;
        *(unsigned*)(view + kViewPassIndex) = 1;
        showReticle = 2;
        render_scene_detour(&scene, NULL, image);
        showReticle = 0;
        *(unsigned*)(view + kViewPassIndex) = 2;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 5 && scenePasses == 12);
        *(unsigned*)(view + kViewPassIndex) = 3;
        showReticle = 0; /* only the first room had a reticle */
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 6 && poolPass == 13 && protectedDot);
        CHECK(stepQueries == 8); /* ground queries remain available in all groups */

        /* Starting a new view discards an unfinished view's reticle. */
        view_detour(view, NULL);
        showReticle = 1;
        *(unsigned*)(view + kViewPassIndex) = 1;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 6);
        view_detour(view, NULL);
        showReticle = 0;
        *(unsigned*)(view + kViewPassIndex) = 1;
        *(void**)(view + kViewPassEnd) = image + 2*kViewPassBytes;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 6);
        *(unsigned*)(view + kViewPassIndex) = 2;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 7 && poolPass == 16 && !protectedDot);
        showReticle = 1;
        *(unsigned*)(view + kViewPassIndex) = 1;
        *(void**)(view + kViewPassEnd) = image + kViewPassBytes;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 8 && poolPass == 17 && protectedDot);
        showReticle = 0;
        *(void**)(view + kViewPassEnd) = image + 2*kViewPassBytes + 1;
        render_scene_detour(&scene, NULL, image);
        CHECK(poolDraws == 9 && poolPass == 18 && !protectedDot);
        CHECK(drawnBlood && !drawnShadows);
        {
            unsigned char character[0x800] = {0}, props[0x80] = {0};
            int* mode = (int*)(image + kCharacterShadowsRva);
            int savedMode = *mode, queries = stepQueries;
            CHECK(!game_casts_shadow(character));
            *(void**)(character + kSkinOff) = props;
            CHECK(!game_casts_shadow(character));
            props[kSkinCastsShadow] = 1;
            CHECK(game_casts_shadow(character));
            g_ready.shadows = 1;
            g_wounds_enabled = 0;
            CHECK(game_wounds_ready());
            showReticle = 1;
            *mode = 1;
            render_scene_detour(&scene, NULL, image);
            CHECK(poolDraws == 9); /* no physics corpse yet */
            CHECK(!lightPasses);
            shownCorpse = character;
            render_scene_detour(&scene, NULL, image);
            CHECK(poolDraws == 10 && drawnShadows && !drawnBlood && protectedDot);
            CHECK(lightPasses == 1);
            *mode = 0;
            render_scene_detour(&scene, NULL, image);
            CHECK(poolDraws == 10 && stepQueries == queries);
            CHECK(lightPasses == 1);
            *mode = 2;
            g_wounds_enabled = 1;
            render_scene_detour(&scene, NULL, image);
            CHECK(poolDraws == 11 && drawnShadows && drawnBlood && stepQueries == queries+1);
            CHECK(lightPasses == 2);
            *mode = savedMode;
            shownCorpse = NULL;
            g_ready.shadows = 0;
            showReticle = 0;
        }
        g_player = savedPlayer;
        g_base = savedBase;
        *(void**)(view + kViewRoom) = NULL;
        view_detour(view, NULL);
    }
    g_ready.pools = 0;
    after_camera(NULL);
    CHECK(poolFrames == 1 && woundFrames == 2); /* ordinary wounds still run */
    g_wounds_enabled = woundFrames = 0;
    g_view_begin = NULL;
    g_render_scene = NULL;
    g_does_render = NULL;
    memset(&g_rooms, 0, sizeof g_rooms);
    if (!failed)
        puts("Wounds scene-end floor, 1-3 room groups, reticle isolation and independent simulation test ok");
}

static int __fastcall shoot_player(void* shot, void* edx, void* name) {
    if (!name) {
        /* Stop half a metre short of the target until the next update. */
        *(float*)((unsigned char*)shot + kShotPosOff + 8) = .5f;
        return 17;
    }
    void* message[2] = {NULL, name};
    int result = bullet_detour(actor, NULL, 5, 1, image, message);
    /* A repeated native report for this projectile must not duplicate
       the entry, even if health just crossed zero. */
    CHECK(!policy_on_bullet(actor, image, game_is_dead(actor), *(float*)(actor + kHealthOff), 5, 1, name));
    return result;
}

static void wound_ingram_test(void) {
    unsigned char shot[0x300] = {0}, db[0x80] = {0};
    int saved = game_weapon_id(image);
    unsigned owner = *(unsigned*)(image + kIdOff);
    CHECK(g_player == image && !g_woundFlight.type);
    CHECK(wound_weapon(15) == 15); /* synchronous sniper hit */
    db[kTypeHarmsOff] = 1;
    *(void**)(shot + kShotTypeOff) = db;
    g_woundFlight.projectile = shot;
    g_woundFlight.type = db;
    for (int effects = 0; effects < 2; ++effects) {
        *(const char**)(db + kTypeName) = effects ? "bullet_ingram" : "bullet_ingram_noeffects";
        for (int gun = 8; gun <= 9; ++gun) {
            *(int*)(image + kWeaponOff) = gun;
            gun_track_round(shot, owner);
            *(int*)(image + kWeaponOff) = 17 - gun; /* switched before impact */
            g_woundFlight.shooterWeapon = game_weapon_id(image);
            CHECK(wound_weapon(8) == gun && wound_weapon(9) == gun);
        }
    }
    *(const char**)(db + kTypeName) = "bullet_ingram_extra";
    gun_track_round(shot, owner); /* the pool reuses this projectile */
    CHECK(wound_weapon(8) == 0);
    *(const char**)(db + kTypeName) = "bullet_ingram";
    CHECK(wound_weapon(9) == 9 && wound_weapon(8) == 8);
    memset(&g_woundFlight, 0, sizeof g_woundFlight);
    *(int*)(image + kWeaponOff) = saved;
}

static void player_wound_test(void* top) {
    static unsigned char rounds[2][0x300];
    static const struct { const char *type, *bone; int shooter, appearance; float range; } cases[] = {
        {"bullet_sawedshotgun_group", "Torso", 6, 6, 0},
        {"bullet_pumpshotgun", "Head", 7, 7, .06f},
        {"bullet_shotgun_straight", "Torso", 6, 6, 2},
        {"bullet_jackhammer_group", "Torso", 11, 11, 12},
        /* Wrong launch ID and a different weapon in the shooter's hands. */
        {"bullet_beretta", "Torso", 7, 3, .03f},
        {"BULLET_BERETTADUAL", "Torso", 3, 4, .8f},
        {"bullet_deserteagle", "Torso", 15, 5, 4},
        {"bullet_mp5", "Torso", 9, 10, 12.5f},
        {"bullet_sniper", "Torso", 3, 15, 30},
        {"bullet_sniper2x", "Torso", 3, 15, 64},
        {"bullet_sniper4x", "Torso", 3, 15, 90},
        {"bullet_ingram_noeffects", "Torso", 7, 8, 8},
        {"bullet_ingram", "Torso", 7, 9, 21},
        {"bullet_sawedshotgun", "Torso", 3, 6, 2.5f},
        {"bullet_pumpshotgun_group", "Torso", 3, 7, 6},
        {"bullet_jackhammer", "Torso", 3, 11, 12},
        {"bullet_shotgun_straight", "Torso", 11, 11, 18},
        {"bullet_sniper_custom", "Torso", 15, 0, 5},
        {"bullet_beretta_extra", "Torso", 3, 0, 5},
        {"bullet_shotgun_straight", "Head", 7, 7, 25}
    };
    const int count = sizeof cases / sizeof cases[0];
    unsigned char db[0x80] = {0};
    float old[12];
    memcpy(old, g_draw, sizeof old);
    rooms_identity(g_draw);
    rooms_identity(woundRoot);
    rooms_identity(woundHand);
    woundRoot[9] = 12;
    woundHand[9] = 12.12f;
    game_write_top(top, woundRoot);
    db[kTypeHarmsOff] = 1;
    g_flight = shoot_player;
    g_player = actor;
    woundPlayer = 1;
    skin[kAutoAimTarget] = 0;
    *(float*)(actor + kHealthOff) = count * 5.f;
    int hits = woundHits, native = damages, draws = woundDraws;
    unsigned char* head = find_node(skeleton_of(actor), "Head", 1);
    CHECK(head != NULL);
    if (head) {
        *(const char**)(head + kName) = "unknown";
        body_hit(actor, kHead, NULL, NULL, 7, 5, 0, NULL);
        CHECK(woundHits == hits); /* missing Head cannot create a torso mark */
        *(const char**)(head + kName) = "Head";
    }
    for (int i = 0; i < count; ++i) {
        *(int*)(image + kWeaponOff) = cases[i].shooter;
        *(const char**)(db + kTypeName) = cases[i].type;
        /* An unknown launch owner gives the physics policy weapon 8. */
        unsigned char* shot = rounds[i % 2]; /* the pool reuses projectile addresses */
        fake_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
        if (cases[i].appearance == 9) {
            /* The dual Ingram launch was known before losing its owner. */
            g_player = image;
            *(int*)(image + kWeaponOff) = 9;
            gun_track_round(shot, *(unsigned*)(image + kIdOff));
            *(int*)(image + kWeaponOff) = cases[i].shooter;
            g_player = actor;
        } else
            gun_track_round(shot, 65001);
        *(float*)(shot + kShotWayOff + 8) = -20;
        *(float*)(shot + kShotPosOff + 8) = cases[i].range + (!strcmp(cases[i].bone, "Head") ? .10f : .16f);
        CHECK(!shooter_weapon(shot));
        if (cases[i].range > 1) {
            /* The launch room has a different origin from the impact room. */
            g_rooms.frame[0][9] = 4;
            *(float*)(shot + kShotPosOff) -= 4;
            CHECK(flight_detour(shot, NULL, NULL) == 17 && woundHits == hits + i);
            *(float*)(shot + kShotPosOff) += 4;
            g_rooms.frame[0][9] = 0;
        }
        CHECK(flight_detour(shot, NULL, (void*)cases[i].bone) == 17);
        CHECK(woundHits == hits + i + 1 && woundWeapon == cases[i].appearance && !woundDead);
        CHECK(fabsf(woundRange - cases[i].range) < .001f);
        CHECK(woundPart == (!strcmp(cases[i].bone, "Head") ? kHead : kTorso));
        CHECK(damages == native + i + 1 && *(float*)(actor + kHealthOff) == (count - i - 1) * 5.f);
        if (i == count - 1) g_player = image; /* camera left Max before the death draw */
        draw_wounds(top);
        CHECK(woundDraws == draws + i + 1 && woundDrawDead == (i == count - 1));
    }
    float way[] = {0, 0, -1};
    float origin[] = {9, 4, 0};
    body_hit(actor, kHead, NULL, way, 7, 5, 1, origin);
    CHECK(woundHits == hits + count + 1 && woundPart == kHead && woundDead && fabsf(woundRange - 5) < .001f);
    int drops = woundDrops;
    *(float*)(actor + kHealthOff) = 100;
    follow_wounds(.01f);
    CHECK(woundDrops == drops + 1 && !g_woundEnd);
    /* A save can reuse both the projectile address and its last position. */
    game_menu_loaded_save();
    g_player = actor;
    CHECK(flight_detour(rounds[(count - 1) % 2], NULL, "Head") == 17);
    CHECK(woundHits == hits + count + 2 && fabsf(woundRange - .4f) < .001f);
    /* The pool can hand out the same address at exactly that endpoint.
       Another round is already in flight and must keep its own origin. */
    unsigned char *again = rounds[(count - 1) % 2], *other = rounds[count % 2];
    float launch[12];
    memcpy(launch, woundRoot, sizeof launch);
    launch[11] = 5.1f;
    gun_init(other, NULL, 65001, db, room, NULL, NULL, launch);
    *(float*)(other + kShotWayOff + 8) = -20;
    CHECK(flight_detour(other, NULL, NULL) == 17);
    launch[11] = .5f;
    int before = woundHits;
    for (int i = 1; i <= 2; ++i) {
        gun_init(again, NULL, 65001, db, room, NULL, NULL, launch);
        *(float*)(again + kShotWayOff + 8) = -20;
        CHECK(flight_detour(again, NULL, "Head") == 17);
        CHECK(flight_detour(again, NULL, "Head") == 17);
        CHECK(woundHits == before + i && fabsf(woundRange - .4f) < .001f);
    }
    CHECK(flight_detour(other, NULL, "Head") == 17);
    CHECK(woundHits == before + 3 && fabsf(woundRange - 5) < .001f);
    /* A corpse without a Jolt slot uses the separate wounded list. */
    actor[kDeadOff] = 1;
    *(float*)(actor + kHealthOff) = 0;
    for (int i = 1; i <= 2; ++i) {
        gun_init(again, NULL, 65001, db, room, NULL, NULL, launch);
        *(float*)(again + kShotWayOff + 8) = -20;
        CHECK(!flight_detour(again, NULL, "Head"));
        CHECK(!flight_detour(again, NULL, "Head"));
        CHECK(woundHits == before + 3 + i && woundDead);
    }
    actor[kDeadOff] = 0;
    *(float*)(actor + kHealthOff) = 95;
    game_menu_loaded_save();
    g_player = image;
    g_flight = NULL;
    woundPlayer = 0;
    skin[kAutoAimTarget] = 1;
    *(int*)(image + kWeaponOff) = 3;
    memcpy(g_draw, old, sizeof old);
}

static void __fastcall area_damage(void* shot, void* edx, void* message) {
    void* name[2] = {NULL, ""};
    int type = ((unsigned char*)message)[0x40] ? 2 : 4;
    CHECK(g_woundFlight.ignore); /* explosive flight is not a bullet */
    CHECK(bullet_detour(actor, NULL, areaDamage, type, image, name) == (actor[kDeadOff] ? 0 : 17));
}

static int __fastcall area_flight(void* shot, void* edx, void* message) {
    explosion_detour(shot, NULL, message);
    return 17;
}

static void area_wound_test(unsigned char bones[][0x130]) {
    unsigned char shot[0x300] = {0}, db[0x80] = {0}, message[0x44] = {0};
    int hits = woundHits, native = damages;
    *(float*)(message + 0x34) = 5.f;
    *(const char**)(db + kTypeName) = "bullet_m79";
    db[kTypeHarmsOff] = db[kTypeExplosionsOff] = 1;
    g_explode = area_damage;
    g_flight = area_flight;
    *(float*)(actor + kHealthOff) = 100;
    *(float*)(bones[kUpArmL] + kLocal + 36) = -.3f;
    *(float*)(bones[kUpArmR] + kLocal + 36) = .3f;
    /* A blast on the right, then fire on the left. The source's room
       is shifted, so using the raw projectile position picks the wrong arm. */
    g_rooms.frame[0][9] = 4;
    for (int i = 0; i < 2; ++i) {
        int side = i ? -1 : 1;
        if (i) {
            game_menu_loaded_save();
            g_player = actor;
            woundPlayer = 1;
            skin[kAutoAimTarget] = 0;
        }
        message[0x40] = (unsigned char)i;
        message[0x41] = (unsigned char)!i;
        fake_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
        *(float*)(shot + kShotPosOff) += side * 2.3f - 4;
        CHECK(flight_detour(shot, NULL, message) == 17);
        CHECK(woundHits == hits + i + 1 && woundWeapon == (i ? WOUNDS_FIRE : WOUNDS_BLAST) && !woundDead);
        CHECK(woundPart == (i ? kUpArmL : kUpArmR) && fabsf(woundRange - 2) < .001f);
        CHECK(fabsf(areaDir[0] + side) < .001f && !g_woundCenter);
    }
    CHECK(damages == native + 2 && *(float*)(actor + kHealthOff) == 85);
    actor[kDeadOff] = 1;
    *(float*)(actor + kHealthOff) = 0;
    CHECK(flight_detour(shot, NULL, message) == 17);
    CHECK(woundHits == hits + 3 && woundWeapon == WOUNDS_FIRE && woundDead && damages == native + 2);
    message[0x40] = 0;
    message[0x41] = 1;
    CHECK(flight_detour(shot, NULL, message) == 17);
    CHECK(woundHits == hits + 4 && woundWeapon == WOUNDS_BLAST && woundDead && damages == native + 2);
    /* A scripted tick has no source. The previous blast must not leak. */
    CHECK(!policy_on_bullet(actor, actor, 1, 0, 7.5f, 2, ""));
    CHECK(woundHits == hits + 5 && woundWeapon == WOUNDS_FIRE && woundPart == kPelvis && woundRange == -1);
    cooling = 1;
    CHECK(!policy_on_bullet(actor, actor, 1, 0, 7.5f, 2, ""));
    CHECK(woundHits == hits + 5);
    cooling = 0;
    /* A fire near the forehead must be allowed to pick the head. An
       explicit head contact wins even if the fire origin is at the arm. */
    {
        float* headY = (float*)(bones[kHead] + kLocal + 40);
        float previous = *headY, m[12], incident[3] = {0,0,-1};
        *headY = .55f;
        CHECK(game_wounds_bone(actor,kHead,m));
        m[10] += .04f;
        body_hit(actor,kPelvis,NULL,incident,WOUNDS_FIRE,areaDamage,1,m+9);
        CHECK(woundHits == hits+6 && woundPart == kHead && fabsf(woundRange-.04f)<.001f);
        CHECK(game_wounds_bone(actor,kUpArmR,m));
        body_hit(actor,kHead,NULL,incident,WOUNDS_FIRE,areaDamage,1,m+9);
        CHECK(woundHits == hits+7 && woundPart == kHead && woundDead);
        cooling = 1;
        body_hit(actor,kHead,NULL,NULL,WOUNDS_FATAL_FIRE,0,1,NULL);
        CHECK(woundHits == hits+8 && woundWeapon == WOUNDS_FATAL_FIRE);
        cooling = 0;
        *headY = previous;
    }
    actor[kDeadOff] = 0;
    *(float*)(actor + kHealthOff) = 100;
    g_rooms.frame[0][9] = 0;
    g_player = image;
    woundPlayer = 0;
    skin[kAutoAimTarget] = 1;
    g_flight = NULL;
    g_explode = NULL;
    game_menu_loaded_save();
}

static int __fastcall swing_direct(void* shot, void* edx, void* bone) {
    void* name[2] = {NULL, bone};
    int result = bullet_detour(actor, NULL, 1, 0, image, name);
    *(unsigned*)((unsigned char*)shot + kShotOwnerOff) = 6;
    return result;
}

static void __fastcall swing_wave(void* shot, void* edx, void* message) {
    CHECK(bullet_detour(actor, NULL, 9, 0, image, NULL) == 17);
}

static void swing_wound_test(unsigned char bones[][0x130]) {
    unsigned char shot[0x300] = {0}, db[0x80] = {0}, message[0x44] = {0};
    int hits = woundHits, native = damages;
    *(float*)(bones[kHead] + kLocal + 40) = .55f;
    *(float*)(message + 0x34) = .8f;
    message[0x42] = db[kTypeHarmsOff] = 1;
    g_explode = swing_wave;
    g_flight = swing_direct;
    CHECK(!g_weapon_enabled);
    *(int*)(image + kWeaponOff) = 5; /* weapon switched mid-flight */
    g_rooms.frame[0][9] = 4;
    for (int i = 0; i < 2; ++i) {
        int kind = i ? WOUNDS_BAT : WOUNDS_PIPE;
        *(const char**)(db + kTypeName) = i ? "BULLET_BASEBALLBAT" : "bullet_leadpipe";
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
        *(float*)(shot + kShotPosOff) -= 4;
        *(float*)(shot + kShotPosOff + 4) = i ? .55f : .25f;
        *(float*)(shot + kShotPosOff + 8) = .2f;
        *(float*)(shot + kShotWayOff + 8) = -20;
        CHECK(flight_detour(shot, NULL, i ? "Head" : "Torso") == 17);
        CHECK(woundHits == hits + i + 1 && woundWeapon == kind && bruiseDamage == 1);
        CHECK(woundPart == (i ? kHead : kTorso) && fabsf(bruiseDir[2] + 1) < .001f);
        CHECK(fabsf(bruisePoint[0] - 12) < .001f && fabsf(bruisePoint[2] - (i ? .1f : .16f)) < .001f);
        /* A delayed wave can be centred over exposed skin even when
           the original strike was absorbed by a jacket. */
        *(float*)(shot + kShotPosOff + 4) = .6f;
        explosion_detour(shot, NULL, message);
        CHECK(woundHits == hits + i + 1 && woundPart == (i ? kHead : kTorso));
    }
    CHECK(damages == native + 4 && *(float*)(actor + kHealthOff) == 80);

    /* A fresh swing at the same address, without a direct contact. */
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
    *(float*)(shot + kShotPosOff) -= 4;
    *(float*)(shot + kShotPosOff + 4) = .6f;
    *(float*)(shot + kShotPosOff + 8) = .2f;
    explosion_detour(shot, NULL, message);
    CHECK(woundHits == hits + 3 && woundWeapon == WOUNDS_BAT && woundPart == kHead && bruiseDamage == 9);
    CHECK(damages == native + 5 && *(float*)(actor + kHealthOff) == 71);

    /* A held bat does not turn a different projectile into a bruise. */
    *(int*)(image + kWeaponOff) = kBat;
    *(const char**)(db + kTypeName) = "bullet_baseballbat_custom";
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
    explosion_detour(shot, NULL, message);
    CHECK(woundHits == hits + 3 && damages == native + 6);
    *(const char**)(db + kTypeName) = "bullet_leadpipe";
    for (int i = 0; i < 2; ++i) {
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
        CHECK(flight_detour(shot, NULL, i ? "JBack" : "Gun") == 17);
        explosion_detour(shot, NULL, message);
        CHECK(woundHits == hits + 3);
    }
    CHECK(damages == native + 10 && *(float*)(actor + kHealthOff) == 42);
    *(int*)(image + kWeaponOff) = 3;
    *(float*)(actor + kHealthOff) = 100;
    g_rooms.frame[0][9] = 0;
    g_flight = NULL;
    g_explode = NULL;
    game_menu_loaded_save();
}

static void wound_toggle(int id, int value) {
    CHECK(config_menu_set(id, (float)value));
    game_menu_changed(id);
}

static void wound_options_test(void) {
    static const struct { int option, weapon; } cases[] = {
        {MENU_WOUNDS_BULLETS, 3}, {MENU_WOUNDS_PELLETS, 7}, {MENU_WOUNDS_BURNS, WOUNDS_FIRE},
        {MENU_WOUNDS_BLASTS, WOUNDS_BLAST}, {MENU_WOUNDS_BRUISES, WOUNDS_PIPE}, {MENU_WOUNDS_BRUISES, WOUNDS_BAT},
        {MENU_WOUNDS_PIPE, WOUNDS_PIPE}, {MENU_WOUNDS_BAT, WOUNDS_BAT}, {MENU_WOUNDS_HEAD, 3}
    };
    float way[] = {0, 0, -1};
    unsigned char shot[0x300] = {0}, db[0x80] = {0};
    int hits = woundHits, native = damages, clears = woundClears, drops = woundDrops;
    void* name[2] = {NULL, "Torso"};
    g_player = actor;
    woundPlayer = 1;
    skin[kAutoAimTarget] = 0;
    *(float*)(actor + kHealthOff) = 100;
    /* Starting with the master off still allows device initialization. */
    CHECK(config_menu_set(MENU_WOUNDS_MASTER, 0));
    apply_wound_master();
    CHECK(game_wounds_ready() && !g_wounds_enabled);
    CHECK(bullet_detour(actor, NULL, 5, 0, image, name) == 17);
    CHECK(!g_woundEnd && woundHits == hits && damages == native + 1 && *(float*)(actor + kHealthOff) == 95);
    wound_toggle(MENU_WOUNDS_MASTER, 1);
    CHECK(g_wounds_enabled && woundClears == clears);

    for (int i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        wound_toggle(cases[i].option, 0);
        CHECK(woundDisabled == cases[i].option && woundDisables == i + 1);
        body_hit(actor, cases[i].option == MENU_WOUNDS_HEAD ? kHead : kTorso, NULL, way, cases[i].weapon, 5, 0, NULL);
        CHECK(!g_woundEnd && woundHits == hits);
        wound_toggle(cases[i].option, 1);
        CHECK(woundDisables == i + 1);
    }

    /* A pellet can be assigned Ingram's impulse. A pistol can outlive
       a weapon switch. Test both switches against the actual round. */
    g_woundFlight.type = db;
    *(const char**)(db + kTypeName) = "bullet_pumpshotgun";
    wound_toggle(MENU_WOUNDS_PELLETS, 0);
    body_hit(actor, kTorso, NULL, way, 8, 5, 0, NULL);
    CHECK(!g_woundEnd && woundHits == hits);
    wound_toggle(MENU_WOUNDS_PELLETS, 1);
    wound_toggle(MENU_WOUNDS_BULLETS, 0);
    body_hit(actor, kTorso, NULL, way, 8, 5, 0, NULL);
    CHECK(woundHits == hits + 1 && woundWeapon == 7);
    *(const char**)(db + kTypeName) = "bullet_beretta";
    body_hit(actor, kTorso, NULL, way, 7, 5, 0, NULL);
    CHECK(woundHits == hits + 1);
    g_woundFlight.type = NULL;
    wound_toggle(MENU_WOUNDS_BULLETS, 1);
    int disabled = woundDisables;
    wound_toggle(MENU_WOUNDS_MELEE_BLOOD, 0);
    CHECK(woundDisabled == MENU_WOUNDS_MELEE_BLOOD && woundDisables == disabled + 1);
    wound_toggle(MENU_WOUNDS_MELEE_BLOOD, 1);
    wound_toggle(MENU_WOUNDS_TRAILS, 0);
    CHECK(woundDisabled == MENU_WOUNDS_TRAILS && woundDisables == disabled + 2);
    wound_toggle(MENU_WOUNDS_TRAILS, 1);
    for (int id = MENU_WOUNDS_BULLET_BLOOD; id <= MENU_WOUNDS_FRESH_BRUISES; ++id) {
        int calls = woundDisables;
        int removes = id <= MENU_WOUNDS_CORPSE_FLOW || id == MENU_WOUNDS_SOAK;
        wound_toggle(id, 0);
        CHECK((!removes || woundDisabled == id) && woundDisables == calls + removes);
        wound_toggle(id, 1);
        CHECK(woundDisables == calls + removes);
    }
    disabled = woundDisables;
    wound_toggle(MENU_WOUNDS_CALIBER, 0);
    wound_toggle(MENU_WOUNDS_RANGE, 0);
    CHECK(woundDisables == disabled && woundClears == clears);
    wound_toggle(MENU_WOUNDS_CALIBER, 1);
    wound_toggle(MENU_WOUNDS_RANGE, 1);

    /* Disable and restore the effect between two steps of a real flight.
       Its original position must survive, unlike the old visual marks. */
    g_flight = shoot_player;
    db[kTypeHarmsOff] = 1;
    fake_init(shot, NULL, 65001, db, room, NULL, NULL, woundRoot);
    *(float*)(shot + kShotPosOff + 8) = 5.16f;
    *(float*)(shot + kShotWayOff + 8) = -20.f;
    CHECK(flight_detour(shot, NULL, NULL) == 17);
    wound_toggle(MENU_WOUNDS_MASTER, 0);
    CHECK(game_wounds_ready() && !g_wounds_enabled && woundClears == clears + 1 && !g_woundEnd);
    wound_toggle(MENU_WOUNDS_MASTER, 1);
    CHECK(flight_detour(shot, NULL, "Torso") == 17);
    CHECK(woundHits == hits + 2 && woundWeapon == 3 && fabsf(woundRange - 5) < .001f);
    CHECK(damages == native + 2 && *(float*)(actor + kHealthOff) == 90);
    wound_toggle(MENU_WOUNDS_CORPSES, 0);
    *(float*)(actor + kHealthOff) = 0;
    body_hit(actor, kTorso, NULL, way, 3, 5, 1, NULL);
    CHECK(woundHits == hits + 2 && g_woundEnd == 1 && woundDrops == drops);
    wound_toggle(MENU_WOUNDS_CORPSES, 1);
    body_hit(actor, kTorso, NULL, way, 3, 5, 1, NULL);
    CHECK(woundHits == hits + 3 && woundDead);

    /* The death camera follows another actor. Both switches must target
       the original owner, whatever the current camera is following. */
    memset(&g_woundOwner[1], 0, sizeof g_woundOwner[1]);
    g_woundOwner[1].actor = image;
    g_woundEnd = 2;
    g_player = image;
    expectedDrop = image;
    wound_toggle(MENU_WOUNDS_ENEMIES, 0);
    CHECK(woundDrops == drops + 1 && g_woundEnd == 1 && g_woundOwner[0].actor == actor);
    expectedDrop = actor;
    body_hit(actor, kHead, NULL, way, 3, 5, 1, NULL);
    CHECK(woundHits == hits + 4 && woundPart == kHead);
    wound_toggle(MENU_WOUNDS_ENEMIES, 1);
    g_woundOwner[1].actor = image;
    g_woundEnd = 2;
    wound_toggle(MENU_WOUNDS_PLAYER, 0);
    CHECK(woundDrops == drops + 2 && !g_woundOwner[0].actor && g_woundOwner[1].actor == image);
    g_player = actor;
    body_hit(actor, kHead, NULL, way, 3, 5, 1, NULL);
    CHECK(woundHits == hits + 4 && !g_woundOwner[0].actor);
    wound_toggle(MENU_WOUNDS_PLAYER, 1);
    CHECK(woundDisables == disabled && woundClears == clears + 1);
    *(float*)(actor + kHealthOff) = 100;
    g_player = image;
    woundPlayer = 0;
    skin[kAutoAimTarget] = 1;
    g_flight = NULL;
    game_menu_loaded_save();
    wound_toggle(MENU_WOUNDS_ENEMIES, 0);
    body_hit(actor, kTorso, NULL, way, 3, 5, 0, NULL);
    CHECK(!g_woundEnd && woundHits == hits + 4);
    wound_toggle(MENU_WOUNDS_ENEMIES, 1);
    wound_toggle(MENU_WOUNDS_HEAD, 0);
    body_hit(actor, kHead, NULL, way, 3, 5, 0, NULL);
    CHECK(!g_woundEnd && woundHits == hits + 4);
    body_hit(actor, kTorso, NULL, way, 3, 5, 0, NULL);
    CHECK(g_woundEnd == 1 && woundHits == hits + 5);
    wound_toggle(MENU_WOUNDS_HEAD, 1);
    game_menu_loaded_save();
    if (!failed)
        puts("Wounds live options, flight continuity and native damage test ok");
}

static void grenade_wound_test(void) {
    /* test9, 23:59:22/28. Each grenade generated two type-4 reports with
       empty bone names. The second grenade's outer wave hit a corpse.
       00:00:41 was a blast against Max without a known launch owner. */
    static const struct { float x, z, radius, hp, damage; int player; } waves[] = {
        {-30.28f, -12.29f,  5, 56, 18, 0},
        {-30.28f, -12.29f, 10, 38, 16, 0},
        {-34.09f, -12.11f,  5, 22, 50, 0},
        {-34.09f, -12.11f, 10,  0, 20, 0},
        {-11.80f,  13.84f, 10,  3, 12, 1}
    };
    unsigned char shot[0x300] = {0}, db[0x80] = {0}, message[0x44] = {0};
    float pose[12];
    rooms_identity(pose);
    pose[9] = -35.10f;
    pose[10] = -15.47f;
    pose[11] = -11.37f;
    *(const char**)(db + kTypeName) = "grenade";
    db[kTypeHarmsOff] = db[kTypeExplosionsOff+1] = message[0x41] = 1;
    g_explode = area_damage;
    g_flight = area_flight;
    *(int*)(image + kWeaponOff) = 13;
    for (int i = 0; i < sizeof waves / sizeof waves[0]; ++i) {
        unsigned owner = *(unsigned*)(image + kIdOff);
        int hits = woundHits, native = damages;
        if (waves[i].player) {
            game_menu_loaded_save();
            g_player = actor;
            woundPlayer = 1;
            skin[kAutoAimTarget] = 0;
            owner = 65001;
            *(int*)(image + kWeaponOff) = 3;
            pose[9] = waves[i].x;
            pose[11] = waves[i].z + 5.90f; /* synthetic pose at logged range */
        }
        remember_placement(woundTop, pose);
        g_rooms.frame[0][9] = 4;
        fake_init(shot, NULL, owner, db, room, NULL, NULL, pose);
        float* at = (float*)(shot + kShotPosOff);
        at[0] = waves[i].x - 4;
        at[1] = -15.94f;
        at[2] = waves[i].z;
        actor[kDeadOff] = waves[i].hp == 0;
        *(float*)(actor + kHealthOff) = waves[i].hp;
        *(float*)(message + 0x34) = waves[i].radius;
        areaDamage = waves[i].damage;
        CHECK(waves[i].player ? !shooter_weapon(shot) : game_weapon_id(game_player()) == 13);
        CHECK(flight_detour(shot, NULL, message) == 17);
        CHECK(woundHits == hits + 1 && woundWeapon == WOUNDS_BLAST && !!woundDead == !!actor[kDeadOff]);
        CHECK(woundRange > 0 && fabsf(areaSource[0] - waves[i].x) < .001f &&
              fabsf(areaSource[1] - at[1]) < .001f && fabsf(areaSource[2] - waves[i].z) < .001f);
        CHECK(damages == native + !actor[kDeadOff]);
        CHECK(*(float*)(actor + kHealthOff) == (actor[kDeadOff] ? 0 : waves[i].hp - areaDamage));
    }
    actor[kDeadOff] = 0;
    *(float*)(actor + kHealthOff) = 100;
    g_rooms.frame[0][9] = 0;
    areaDamage = 7.5f;
    remember_placement(woundTop, woundRoot);
    g_player = image;
    woundPlayer = 0;
    skin[kAutoAimTarget] = 1;
    g_flight = NULL;
    g_explode = NULL;
    game_menu_loaded_save();
    if (!failed)
        puts("Wounds grenade waves, translated origins and native damage test ok");
}

static void __fastcall corpse_wave(void* shot, void* edx, void* message) {
    if (nativeFire) {
        int hits = woundHits;
        CHECK(!bullet_detour(actor, NULL, areaDamage, 2, image, NULL));
        cooling = woundHits > hits; /* actual WOUNDS_FIRE starts the shared cooldown */
    }
}

static int swingSounds, swingPending, swingWrongActor;
static unsigned char swingMessage[32];
static const char* expectedCue;
static void* __fastcall parse_swing_sound(const char* text, void* names, const char* owner) {
    CHECK(!swingPending && names == actor + kActorNames && !strcmp(owner, "MaxDynamics"));
    CHECK(expectedCue && !strcmp(text, expectedCue));
    *(void**)(swingMessage + 8) = actor + kIdOff + 4;
    *(unsigned*)(swingMessage + 12) = *(unsigned*)(actor + kIdOff) + swingWrongActor;
    swingPending = 1;
    return swingMessage;
}

static void __fastcall send_swing_sound(void* message, const unsigned* sender, void* locals, void* context) {
    CHECK(message == swingMessage && swingPending && !swingWrongActor && !locals && !context);
    CHECK(sender && !memcmp(sender, actor + kIdOff, 2 * sizeof *sender) && game_is_dead(actor));
    ++swingSounds;
}

static void __fastcall free_swing_sound(void* message, void* edx) {
    CHECK(message == swingMessage && swingPending);
    swingPending = 0;
}

static int __fastcall swing_zero_damage(void* shot, void* edx, void* bone) {
    void* name[2] = {NULL, bone};
    return bullet_detour(actor, NULL, 0, 0, image, name);
}

static void corpse_area_test(unsigned char* entry) {
    unsigned char shot[0x300] = {0}, db[0x80] = {0}, message[0x44] = {0};
    int hits = woundHits, native = damages;
    db[kTypeHarmsOff] = db[kTypeExplosionsOff] = message[0x40] = 1;
    *(const char**)(db + kTypeName) = "molotov";
    *(float*)(message + 0x34) = .4f;
    *(float*)(message + 0x38) = *(float*)(message + 0x3c) = areaDamage;
    g_explode = corpse_wave;
    g_flight = area_flight;
    actor[kDeadOff] = 1;
    *(float*)(actor + kHealthOff) = 0;
    g_rooms.frame[0][9] = 4;
    float pose[12];
    memcpy(pose, woundRoot, sizeof pose);
    pose[9] -= 4;
    pose[11] = .25f;
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
    *(float*)(shot + kShotWayOff + 8) = -20;
    nearby.character = actor;
    nearby.top = woundTop;
    nearby.part = kHandL;
    nearby.point[0] = 12;
    nearby.point[2] = .1f;
    nearby.distance = .15f;
    CHECK(flight_detour(shot, NULL, message) == 17);
    CHECK(woundHits == hits + 1 && woundWeapon == WOUNDS_FIRE && woundDead && woundPart == kHandL);
    CHECK(fabsf(woundRange-.15f) < .001f && areaDir[2] < -.999f);
    nativeFire = 1;
    CHECK(flight_detour(shot, NULL, message) == 17);
    CHECK(woundHits == hits + 2 && cooling && woundPart == kHandL); /* same contact, no second mark */
    nativeFire = 0;
    explosion_detour(shot, NULL, message);
    CHECK(woundHits == hits + 2); /* a further tick in the cooldown */
    cooling = 0;
    int switches[] = {MENU_WOUNDS_CORPSE_BURNS, MENU_WOUNDS_BURNS, MENU_WOUNDS_CORPSES, MENU_WOUNDS_MASTER};
    for (int i = 0; i < sizeof switches / sizeof switches[0]; ++i) {
        int queries = areaQueries;
        wound_toggle(switches[i], 0);
        nativeFire = 1;
        explosion_detour(shot, NULL, message);
        nativeFire = 0;
        CHECK(woundHits == hits + 2 && areaQueries == queries && !cooling);
        wound_toggle(switches[i], 1);
    }
    entry[kCharacterOccupied] = 0;
    explosion_detour(shot, NULL, message);
    entry[kCharacterOccupied] = 1;
    nearby.top = image;
    explosion_detour(shot, NULL, message);
    nearby.top = woundTop;
    actor[kDeadOff] = 0;
    *(float*)(actor + kHealthOff) = 5;
    explosion_detour(shot, NULL, message);
    actor[kDeadOff] = 1;
    *(float*)(actor + kHealthOff) = 0;
    nearby.distance = .5f;
    explosion_detour(shot, NULL, message);
    CHECK(woundHits == hits + 2); /* removed, replaced, revived or out of reach */
    nearby.distance = .15f;
    *(float*)(message + 0x38) = *(float*)(message + 0x3c) = 0;
    areaDamage = 1;
    explosion_detour(shot, NULL, message);
    CHECK(woundHits == hits + 3 && woundWeapon == WOUNDS_FIRE && woundDead);
    areaDamage = 7.5f;
    /* No movement and no CharacterHit. A delayed or repeated wave at
       the same tip must not apply a second bruise. */
    message[0x40] = 0;
    message[0x42] = 1;
    ParseActorMessageFn parse = g_parse_actor;
    DispatchMessageFn send = g_send_pickup;
    ThisFn release = g_free_pickup;
    g_parse_actor = parse_swing_sound;
    g_send_pickup = send_swing_sound;
    g_free_pickup = free_swing_sound;
    CHECK(config_wounds(MENU_WOUNDS_MELEE_SOUND));
    for (int i = 0; i < 2; ++i) {
        nearby.part = i ? kHead : kHandR;
        expectedCue = i ? "this->A_Play3DSound( subway, bullethit_character, \"Head\" );" :
                          "this->A_Play3DSound( subway, bullethit_character, \"Hand-R\" );";
        *(float*)(message + 0x34) = i ? 1.2f : .8f;
        *(const char**)(db + kTypeName) = i ? "bullet_baseballbat" : "bullet_leadpipe";
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
        if (i) *(float*)(shot + kShotWayOff + 8) = 0; /* stopped tip, use this contact's own direction */
        CHECK(flight_detour(shot, NULL, message) == 17);
        explosion_detour(shot, NULL, message);
        CHECK(woundHits == hits + 4 + i && woundDead && woundWeapon == (i ? WOUNDS_BAT : WOUNDS_PIPE));
        CHECK(woundPart == nearby.part && !memcmp(bruisePoint, nearby.point, 12) && bruiseDir[2] < -.999f);
        CHECK(swingSounds == 2*i + 1 && !swingPending);
        wound_toggle(i ? MENU_WOUNDS_BAT : MENU_WOUNDS_PIPE, 0);
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
        explosion_detour(shot, NULL, message);
        CHECK(swingSounds == 2*i + 2 && woundHits == hits + 4 + i);
        wound_toggle(MENU_WOUNDS_MELEE_SOUND, 0);
        int queries = areaQueries;
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
        explosion_detour(shot, NULL, message);
        CHECK(areaQueries == queries && woundHits == hits + 4 + i);
        wound_toggle(i ? MENU_WOUNDS_BAT : MENU_WOUNDS_PIPE, 1);
        wound_toggle(MENU_WOUNDS_MELEE_SOUND, 1);
    }
    wound_toggle(MENU_WOUNDS_MELEE_SOUND, 0);
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
    explosion_detour(shot, NULL, message);
    CHECK(swingSounds == 4 && woundHits == hits + 6);
    wound_toggle(MENU_WOUNDS_MELEE_SOUND, 1);
    wound_toggle(MENU_WOUNDS_BRUISES, 0);
    nearby.part = kTorso; /* clothed contact, no visible mark */
    expectedCue = "this->A_Play3DSound( subway, bullethit_character, \"Torso\" );";
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
    explosion_detour(shot, NULL, message);
    explosion_detour(shot, NULL, message);
    CHECK(swingSounds == 5 && woundHits == hits + 6);
    /* A direct CharacterHit can play a floor sound. Add the blood cue
       immediately, once, even at zero damage or through a coat. */
    for (int i = 0; i < 2; ++i) {
        g_flight = i ? swing_direct : swing_zero_damage;
        *(const char**)(db + kTypeName) = i ? "bullet_baseballbat" : "bullet_leadpipe";
        expectedCue = i ? "this->A_Play3DSound( subway, bullethit_character, \"Torso\" );" :
                          "this->A_Play3DSound( subway, bullethit_character, \"UpArm-L\" );";
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
        CHECK(!flight_detour(shot, NULL, i ? "JBack" : "UpArm-L"));
        CHECK(swingSounds == 6 + i && !swingPending);
        CHECK(!flight_detour(shot, NULL, "Head"));
        explosion_detour(shot, NULL, message);
        CHECK(swingSounds == 6 + i && woundHits == hits + 6);
    }
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
    CHECK(!flight_detour(shot, NULL, "Gun") && swingSounds == 7);
    wound_toggle(MENU_WOUNDS_MELEE_SOUND, 0);
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
    CHECK(!flight_detour(shot, NULL, "JBack") && swingSounds == 7);
    wound_toggle(MENU_WOUNDS_MELEE_SOUND, 1);
    /* A wave report is not a direct projectile impact. Require a real
       tip contact before sounding it. Keep the two duplicate guards
       independent if the wave already supplied a bruise. */
    g_flight = area_flight;
    g_explode = area_damage;
    wound_toggle(MENU_WOUNDS_BRUISES, 1);
    gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
    CHECK(flight_detour(shot, NULL, message) == 17);
    CHECK(swingSounds == 8 && woundHits == hits + 7);
    CHECK(flight_detour(shot, NULL, message) == 17);
    CHECK(swingSounds == 8 && woundHits == hits + 7);
    g_explode = corpse_wave;
    wound_toggle(MENU_WOUNDS_BRUISES, 0);
    /* Ignore stale slots, changed models, living characters, bad message
       destinations, missing receivers, and swings that pass out of reach. */
    for (int i = 0; i < 8; ++i) {
        if (i == 0) entry[kCharacterOccupied] = 0;
        if (i == 1) nearby.top = image;
        if (i == 2) { actor[kDeadOff] = 0; *(float*)(actor + kHealthOff) = 10; }
        if (i == 3) swingWrongActor = 1;
        if (i == 4) g_parse_actor = NULL;
        if (i == 5) nearby.distance = .17f;
        if (i == 6) wound_toggle(MENU_WOUNDS_CORPSES, 0);
        if (i == 7) wound_toggle(MENU_WOUNDS_MASTER, 0);
        gun_init(shot, NULL, 65001, db, room, NULL, NULL, pose);
        explosion_detour(shot, NULL, message);
        CHECK(swingSounds == 8 && !swingPending && woundHits == hits + 7);
        entry[kCharacterOccupied] = actor[kDeadOff] = 1;
        *(float*)(actor + kHealthOff) = 0;
        nearby.top = woundTop;
        swingWrongActor = 0;
        g_parse_actor = parse_swing_sound;
        nearby.distance = .15f;
        if (i == 6) wound_toggle(MENU_WOUNDS_CORPSES, 1);
        if (i == 7) wound_toggle(MENU_WOUNDS_MASTER, 1);
    }
    wound_toggle(MENU_WOUNDS_BRUISES, 1);
    g_parse_actor = parse;
    g_send_pickup = send;
    g_free_pickup = release;
    CHECK(damages == native && *(float*)(actor + kHealthOff) == 0);
    memset(&nearby, 0, sizeof nearby);
    g_rooms.frame[0][9] = 0;
    actor[kDeadOff] = 0;
    *(float*)(actor + kHealthOff) = 100;
    g_explode = NULL;
    g_flight = NULL;
    game_menu_loaded_save();
    if (!failed) puts("Wounds corpse flame, melee contact, positional sound, native dedup and removal test ok");
}

static struct {
    int active, nearPool, queries, poses, native[2];
    float sole[2][3], facing[2][3], height[2];
    const char* cue;
    unsigned owner;
} steps;
int wounds_steps_active(void) { return steps.active || showReticle; }
int wounds_steps_near(void* who, unsigned number, const float root[3]) {
    ++steps.queries;
    CHECK(who == actor && number == 6 && root[0] == 12 && root[1] == 3 && root[2] == -7);
    return steps.nearPool;
}
void wounds_foot_pose(void* who, unsigned number, void* top, int left,
                      const float sole[3], const float facing[3], float height, int nativeStep) {
    CHECK(who == actor && top == woundTop && number == 6 && left == steps.poses % 2);
    ++steps.poses;
    memcpy(steps.sole[left], sole, 12);
    memcpy(steps.facing[left], facing, 12);
    steps.height[left] = height;
    steps.native[left] = nativeStep;
}

static void __fastcall step_tick(void* who, void* edx, void* time) {
    CHECK(who == actor);
    if (steps.cue) {
        unsigned char shot[0x300] = {0}, type[0x80] = {0};
        *(const char**)(type + kTypeName) = steps.cue;
        gun_init(shot, NULL, steps.owner, type, room, NULL, NULL, (float*)(actor + kPlaceOff));
        CHECK(rd_ptr(shot, kShotTypeOff) == type && rd_ptr(shot, kShotRoomOff) == room);
    }
}

static void footstep_test(unsigned char bones[][0x130], unsigned char* entry) {
    const float turn[] = {0,0,-1, 0,1,0, 1,0,0, 12,3,-7};
    unsigned char toe[0x130] = {0}, anim[0x50] = {0}, lower[0x60] = {0}, *tracks[] = {lower};
    float *r = (float*)(bones[kFootR] + kLocal), *l = (float*)(bones[kFootL] + kLocal);
    float *tip = (float*)(toe + kLocal), *place = (float*)(actor + kPlaceOff);
    int oldJump = g_jump_enabled;
    CharacterTickFn oldTick = g_character_tick;
    g_character_tick = step_tick;
    g_ready.pools = 1;
    memcpy(g_rooms.frame[0], turn, sizeof turn);
    place[10] = .975f;
    *(void**)(bones[kFootR] + kChild) = toe;
    *(void**)(toe + kParent) = bones[kFootR];
    *(const char**)(toe + kName) = "Toe-R";
    rooms_identity(tip);
    tip[9] = .09f; tip[10] = -.055f; tip[11] = .12f;
    r[9] = .11f; l[9] = -.11f; r[10] = l[10] = .095f;
    character_tick_detour(actor, NULL, NULL);
    CHECK(!steps.queries && !steps.poses);
    steps.active = 1;
    g_ready.pools = 0;
    character_tick_detour(actor, NULL, NULL);
    g_ready.pools = 1;
    g_wounds_enabled = 0;
    character_tick_detour(actor, NULL, NULL);
    g_wounds_enabled = 1;
    CHECK(!steps.queries && !steps.poses);
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.queries == 1 && !steps.poses);
    /* No wound, draw or native step required for the NPC. The right shoe
       points outwards. The left has no toe and uses the actor's heading. */
    steps.nearPool = 1;
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.poses == 2 && !steps.native[0] && !steps.native[1]);
    CHECK(fabsf(steps.sole[0][0]-12.06f) < .001f && fabsf(steps.sole[0][2]+7.155f) < .001f &&
          fabsf(steps.facing[0][0]-.8f) < .001f && fabsf(steps.facing[0][2]+.6f) < .001f);
    CHECK(fabsf(steps.sole[1][0]-12.07f) < .001f && fabsf(steps.sole[1][2]+6.89f) < .001f &&
          steps.facing[1][0] == 1 && steps.facing[1][2] == 0);
    CHECK(fabsf(steps.height[0]) < .001f && fabsf(steps.height[1]) < .001f);
    *(const char**)(entry + kCharacterName) = "::10_Containers1::truck01::enemy01";
    character_tick_detour(actor, NULL, NULL);
    *(void**)(entry + kCharacterName) = NULL;
    CHECK(steps.poses == 2);
    g_player = actor;
    g_jump_enabled = 1;
    steps.cue = "dummy_footstep_right";
    steps.owner = 6;
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.poses == 4 && steps.native[0] && !steps.native[1] && !g_step_tick);
    r[10] += .2f;
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.poses == 6 && !steps.native[0] && fabsf(steps.height[0]-.2f) < .001f);
    steps.cue = "dummy_footstep_left";
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.poses == 8 && !steps.native[0] && steps.native[1]);
    steps.owner = 7;
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.poses == 10 && !steps.native[0] && !steps.native[1]);
    steps.cue = NULL;
    actor[kDeadOff] = 1;
    character_tick_detour(actor, NULL, NULL);
    actor[kDeadOff] = 0;
    actor[kActorProperties + kAirborne] = 1;
    character_tick_detour(actor, NULL, NULL);
    actor[kActorProperties + kAirborne] = 0;
    knocked_down = 1;
    character_tick_detour(actor, NULL, NULL);
    knocked_down = 0;
    *(void**)(actor + kAnimsOff) = anim;
    *(void**)(anim + 0x25) = tracks;
    *(int*)(lower + 0x5a) = 168;
    character_tick_detour(actor, NULL, NULL);
    *(void**)(actor + kAnimsOff) = NULL;
    CHECK(steps.poses == 10);
    rooms_identity(tip); /* coincident toe on a replacement rig */
    r[10] = .095f;
    character_tick_detour(actor, NULL, NULL);
    CHECK(steps.poses == 12 && steps.facing[0][0] == 1 && fabsf(steps.height[0]) < .001f);
    steps.active = g_ready.pools = 0;
    g_jump_enabled = oldJump;
    g_player = image;
    g_character_tick = oldTick;
    place[10] = kStands;
    rooms_identity(g_rooms.frame[0]);
    rooms_identity(r);
    rooms_identity(l);
    *(void**)(bones[kFootR] + kChild) = NULL;
    memset(g_model, 0, sizeof g_model);
    if (!failed)
        puts("Wounds NPC and Max sole positions, floor height, exclusions and native cues ok");
}

static void wound_owner_test(void) {
    static unsigned char view[kViewScene + 4], top[0x130], nodes[6][0x130], bones[RAGDOLL_PARTS][0x130];
    unsigned char table[7 * kCharacterStride] = {0}, *entry = table + 6 * kCharacterStride;
    unsigned char message[8] = {0};
    float m[12], way[3] = {0, 0, -1}, oldDraw[12];
    void *oldView = g_view, *oldCamera = g_camera;
    enemy_scene(3);
    CHECK(!config_enemy_reactions());
    g_weapon_enabled = 0;
    g_camera = NULL;
    g_ready.wounds = 1;
    apply_wound_master();
    *(unsigned*)(actor + kIdOff) = 6;
    *(void**)(image + kCharacterTable) = table;
    *(unsigned*)(image + kCharacterCapacity) = 7;
    *(void**)entry = actor;
    entry[kCharacterOccupied] = 1;
    *(void**)(actor + kSkelOff) = nodes[0];
    *(void**)(nodes[0] + kListOff) = nodes[1];
    *(void**)(nodes[1] + 0x11C) = nodes[2];
    *(void**)(nodes[2] + 4) = nodes[3];
    *(void**)(nodes[3] + kListOff) = nodes[4];
    *(void**)nodes[4] = nodes[5];
    *(void**)(nodes[5] + kName) = "test skeleton";
    *(void**)(nodes[5] + kParent) = top;
    *(void**)top = image + kModelVtableRva;
    woundTop = top;
    for (int p = 0; p < RAGDOLL_PARTS; ++p) {
        unsigned char* parent = p ? bones[kBoneParent[p]] : nodes[5];
        *(void**)(bones[p] + kName) = (void*)kBoneName[p];
        *(void**)(bones[p] + kParent) = parent;
        *(void**)(bones[p] + kNext) = *(void**)(parent + kChild);
        *(void**)(parent + kChild) = bones[p];
        rooms_identity((float*)(bones[p] + kLocal));
    }
    footstep_test(bones, entry);
    *(float*)(bones[kHandL] + kLocal + 36) = .12f;
    *(const char**)(message + 4) = "Torso";
    skin[kAutoAimTarget] = 0;
    body_hit(actor, kTorso, NULL, way, 3, 5, 0, NULL);
    skin[kAutoAimTarget] = 1;
    CHECK(!woundHits && !g_woundEnd);
    CHECK(bullet_detour(actor, NULL, 5, 0, image, message) == 17);
    CHECK(woundHits == 1 && g_woundEnd == 1 && *(float*)(actor + kHealthOff) == 95);
    CHECK(woundRange == -1.f); /* no projectile or readable shooter skeleton */
    /* A physical hand is used at impact, but the drawn hand is authoritative
       inside wounds_place. Both matrices include the room transform. */
    firing_mask = 0;
    CHECK(game_wounds_bone(actor, kHandL, m) && m[9] == -.25f);
    memcpy(oldDraw, g_draw, sizeof oldDraw);
    rooms_identity(g_draw);
    g_draw[9] = 10;
    rooms_identity((float*)(top + kLocal));
    *(float*)(top + kLocal + 36) = 2;
    rooms_identity(woundRoot);
    rooms_identity(woundHand);
    woundRoot[9] = 12;
    woundHand[9] = 12.12f;
    *(void**)(view + kViewScene) = g_scene;
    g_view = view;
    model_added(top, g_scene);
    CHECK(woundDraws == 1);
    g_view = oldView;
    memcpy(g_draw, oldDraw, sizeof oldDraw);
    firing_mask = -1;
    for (int i = 0; i < 180; ++i)
        follow_wounds(1.f / 30);
    CHECK(woundFrames == 180 && !woundDrops); /* offscreen */
    *(float*)(actor + kHealthOff) = 0;
    follow_wounds(1.f / 30);
    CHECK(!woundDrops);
    body_hit(actor, kTorso, NULL, way, 3, 5, 1, NULL);
    CHECK(woundHits == 2 && g_woundEnd == 1);
    /* A corpse can move metres away from the original controller. Repeat
       the draw after Jolt rewrites the root in a different camera room. */
    const float roomTurn[12] = {0,0,1, 0,1,0, -1,0,0, 110,2,-50};
    const float corpse[12] = {0,0,-1, 0,1,0, 1,0,0, -6,-3,9};
    memcpy(g_draw, roomTurn, sizeof g_draw);
    memcpy(woundRoot, corpse, sizeof corpse);
    memcpy(woundHand, corpse, sizeof corpse);
    woundHand[11] -= .12f;
    game_write_top(top, corpse);
    draw_wounds(top); /* local-chain fallback */
    /* The final engine bone takes precedence over a stale local transform.
       Its world matrix is in the current room, not level coordinates. */
    ThisFn oldCalc = g_calc_world;
    g_calc_world = fake_refresh;
    woundHand[10] += .17f;
    CHECK(rooms_invert(g_draw, m));
    rooms_compose(m, woundHand, (float*)(bones[kHandL] + kWorld));
    draw_wounds(top);
    CHECK(woundDraws == 3 && game_placement(top, m) && m[9] == 12);
    g_calc_world = oldCalc;
    memcpy(g_draw, oldDraw, sizeof oldDraw);
    *(float*)(actor + kHealthOff) = 80;
    follow_wounds(1.f / 30);
    CHECK(woundDrops == 1 && !g_woundEnd); /* revived */
    body_hit(actor, kTorso, NULL, way, 3, 5, 0, NULL);
    entry[kCharacterOccupied] = 0;
    follow_wounds(1.f / 30);
    CHECK(woundDrops == 2 && !g_woundEnd); /* slot released, model still readable */
    entry[kCharacterOccupied] = 1;
    body_hit(actor, kTorso, NULL, way, 3, 5, 0, NULL);
    *(void**)entry = image;
    follow_wounds(1.f / 30);
    CHECK(woundDrops == 3 && !g_woundEnd); /* slot reused */
    *(void**)entry = actor;
    body_hit(actor, kTorso, NULL, way, 3, 5, 0, NULL);
    game_menu_loaded_save();
    CHECK(woundClears == 1 && !g_woundEnd && !game_wounds_bone(actor, kTorso, m));
    player_wound_test(top);
    wound_ingram_test();
    area_wound_test(bones);
    swing_wound_test(bones);
    wound_options_test();
    grenade_wound_test();
    corpse_area_test(entry);
    g_ready.wounds = 0;
    apply_wound_master();
    *(void**)(image + kCharacterTable) = NULL;
    *(unsigned*)(image + kCharacterCapacity) = 0;
    g_camera = oldCamera;
    guns_clear();
    if (!failed)
        puts("Wounds ownership, headshots, bullet IDs, fire, blasts, pipe, bat, corpse transforms and save test ok");
}

static void __fastcall cab_native_tick(void* who, void* edx, void* time) {
    CHECK(who == actor);
    *(float*)(actor + kPlaceOff + 36) -= 12;
}

static void scripted_driver_test(void) {
    static const char* const names[] = {
        "::10_Containers1::truck01::enemy01", "::11_Containers2::truck01::enemy01", "::cr::ride::enemy02"
    };
    unsigned char table[7 * 13] = {0}, *entry = table + 6 * 13, bone[8] = {0};
    int was_knock = g_knock_enabled, native = script_deaths, physical = physical_deaths;
    float at[3], radius;
    enemy_scene(7);
    g_knock_enabled = 1;
    g_die = test_native_death;
    *(const char**)(skin + kSkinName) = "C4_Out_Jamn";
    *(unsigned*)(actor + kIdOff) = 6;
    *(void**)(image + 0x4B84CD) = table;
    *(unsigned*)(image + 0x4B84D1) = 7;
    *(void**)entry = actor;
    entry[12] = 1;
    for (int i = 0; i < CAB_COUNT; ++i) {
        *(const char**)(entry + 4) = names[i];
        actor[kDeadOff] = 0;
        *(float*)(actor + kHealthOff) = 61;
        *(const char**)(bone + 4) = "Head";
        CHECK(scripted_driver(actor) == i + 1);
        CHECK(game_knock_target(actor, at, &radius) && gun_record(actor));
        CHECK(bullet_detour(actor, NULL, 25, 0, image, bone) == 17);
        /* The script keeps translating the cab between hits. */
        g_character_tick = cab_native_tick;
        knocked_down = 1;
        character_tick_detour(actor, NULL, NULL);
        knocked_down = 0;
        g_character_tick = NULL;
        CHECK(*(float*)(actor + kPlaceOff + 36) == -12 * (i + 1));
        *(const char**)(bone + 4) = "LoArm-L";
        CHECK(bullet_detour(actor, NULL, 25, 0, image, bone) == 17);
        CHECK(damages == i * 3 + 2 && *(float*)(actor + kHealthOff) == 11);
        CHECK(game_knock_target(actor, at, &radius) && game_weapon_id(actor) == 7);
        CHECK(bullet_detour(actor, NULL, 11, 4, image, NULL) == 17);
        die_detour(actor, NULL);
        CHECK(script_deaths == native + i + 1 && physical_deaths == physical + i + 1);
    }
    /* A reused slot or a guard with the same skin still gets normal physics. */
    actor[kDeadOff] = 0;
    *(float*)(actor + kHealthOff) = 61;
    entry[12] = 0;
    CHECK(!scripted_driver(actor) && game_knock_target(actor, at, &radius));
    entry[12] = 1;
    *(void**)entry = image;
    CHECK(!scripted_driver(actor) && game_knock_target(actor, at, &radius));
    *(void**)entry = actor;
    *(unsigned*)(image + kCharacterCapacity) = 6;
    CHECK(!scripted_driver(actor) && game_knock_target(actor, at, &radius));
    *(unsigned*)(image + kCharacterCapacity) = 7;
    *(const char**)(entry + 4) = "::11_Containers2::truck01::enemy010";
    CHECK(!scripted_driver(actor) && game_knock_target(actor, at, &radius));
    *(const char**)(entry + 4) = "::11_Containers2::enemy02";
    CHECK(game_knock_target(actor, at, &radius) && gun_record(actor));
    *(void**)(image + kCharacterTable) = NULL;
    *(unsigned*)(image + kCharacterCapacity) = 0;
    g_knock_enabled = was_knock;
    g_die = NULL;
    guns_clear();
    if (!failed)
        puts("container cab drivers: moving hits, blast, scripted death and slot reuse ok");
}

#include "cab_weapon_test.inl"

// DropOnDeath can issue the two projectiles in either order. The first
// has to carry the magazine belonging to the hand beside it.
static void __fastcall fake_death_drop(void* sys, void* edx, void* msg, unsigned owner, void* here,
                                      const float* from, const float* at, const float* axes, void* extra) {
    float m[12];
    memcpy(m, axes, sizeof m);
    gun_init(flying, NULL, owner, round_type, here, from, at, m);
    if (weapon_single(game_weapon_id(actor)) != game_weapon_id(actor)) {
        m[9] = -m[9];
        gun_init(bullet, NULL, owner, round_type, here, from, at, m);
    }
}

static void death_drop_test(void) {
    unsigned char message[0x60] = {0};
    float m[12], pose[12];
    int start = consumed;
    *(void**)message = image + kCreateMessageVtableRva;
    rooms_identity(m);
    m[10] = 1.2f;
    firing_mask = 1;
    for (int pair = 4; pair <= 9; pair += 5) {
        int single = weapon_single(pair);
        for (int left = 0; left < 2; ++left) {
            enemy_scene(pair);
            g_gun_create = fake_death_drop;
            memset(round_type, 0, sizeof round_type);
            strcpy_s((char*)message + kCreateName, 28, g_drop_type[pair]);
            m[9] = left ? -.25f : .25f;
            guns_death(actor);
            gun_create(system_object, NULL, message, 123, room, m + 9, m + 9, m, NULL);
            CHECK(g_gun_count == 2 && gun_in_flight(flying) && gun_in_flight(bullet));
            CHECK(g_drop[0].hand == left && g_drop[0].ammo == (left ? 7 : 3));
            CHECK(g_drop[1].hand == !left && g_drop[1].ammo == (left ? 3 : 7));
            CHECK(!g_drop[0].recover && !g_drop[1].recover);
            // Max already has the pair and a full reserve, including
            // rounds in both active magazines. No pickup or duplicate.
            *(void**)(image + kArsenal) = arsenal;
            *(int*)(image + kWeaponOff) = pair;
            *(float*)(image + kHealthOff) = 100;
            *(void**)(image + kRoomOff) = room;
            rooms_identity((float*)(image + kPlaceOff));
            *(float*)(image + kPlaceOff + 40) = kStands;
            flags[single] = 1;
            *(int*)pocket[single] = 152;
            gun_update(0, .016f);
            CHECK(consumed == start && g_gun_count == 2 && weapon_pose(0, pose) && g_drop[0].blocked);
            // Switching to just one pistol with full ammunition still
            // permits the missing second gun. No rounds may be added.
            flags[pair] = 0;
            *(int*)(image + kWeaponOff) = single;
            *(int*)pocket[single] = 159;
            gun_update(0, .016f);
            ++start;
            CHECK(consumed == start && flags[pair] && *(int*)pocket[single] == 159);
            CHECK(!weapon_pose(0, pose) && weapon_pose(1, pose) && g_gun_count == 1);
            CHECK(!gun_in_flight(flying) && gun_in_flight(bullet));
            guns_clear();
            CHECK(!g_gun_count && !weapon_pose(1, pose));
        }
    }
    // The launcher item and a live round have different lifetimes even
    // if a reused pool entry reports the same owner.
    enemy_scene(14);
    g_gun_create = fake_death_drop;
    strcpy_s((char*)message + kCreateName, 28, "enemy_m79");
    guns_death(actor);
    round_type[kTypeExplosionsOff] = 1;
    gun_create(system_object, NULL, message, 123, room, m + 9, m + 9, m, NULL);
    CHECK(!g_gun_count && !gun_in_flight(flying));
    memset(round_type, 0, sizeof round_type);
    gun_create(system_object, NULL, message, 123, room, m + 9, m + 9, m, NULL);
    CHECK(g_gun_count == 1 && g_drop[0].id == 14 && gun_in_flight(flying));
    gun_init(flying, NULL, 123, skin, room, m + 9, m + 9, m);
    CHECK(!g_gun_count && !gun_in_flight(flying) && !weapon_pose(0, pose));
    *(void**)(image + kArsenal) = NULL;
    firing_mask = -1;
    guns_clear();
    if (!failed)
        puts("death drop hand selection, magazine ownership, pickup and launcher identity ok");
}

enum { kFallbackFrames = 210 }; // 3.5 seconds at 60 fps
static unsigned char ai_message[64];
static unsigned ai_target;
static int ai_pending, ai_sent, wrong_target;

static void* __fastcall parse_actor_command(const char* text, void* names, const char* owner) {
    CHECK(names == actor + 0x1a4 && !ai_pending);
    CHECK(!strcmp(text, "this->C_SetStateMachine( MeleeCombat );"));
    ai_target = *(unsigned*)(actor + kIdOff + 4) + (wrong_target == 2);
    *(unsigned**)(ai_message + 8) = wrong_target == 3 ? NULL : &ai_target;
    *(unsigned*)(ai_message + 12) = *(unsigned*)(actor + kIdOff) + (wrong_target == 1);
    ai_pending = 1;
    return ai_message;
}

static void __fastcall send_actor_command(void* message, const unsigned* sender, void* locals, void* context) {
    CHECK(message == ai_message && ai_pending && !wrong_target);
    CHECK(sender && !memcmp(sender, actor + kIdOff, 2 * sizeof *sender));
    CHECK(game_weapon_id(actor) == 1 || game_weapon_id(actor) == 2);
    ++ai_sent;
}

static void __fastcall free_actor_command(void* message, void* edx) {
    CHECK(message == ai_message && ai_pending);
    ai_pending = 0;
}

static void fallback_play(void) {
    unsigned char action[kChoiceBytes] = {0}, legs[kChoiceBytes] = {0};
    *(int*)(action + kChoiceNumber) = 310;
    *(int*)(legs + kChoiceNumber) = 2;
    play_detour(image + 100, NULL, action, legs, 0, 0);
}

static void fallback_frames(int count, int melee) {
    for (int i = 0; i < count; ++i) {
        guns_actor(actor);
        fallback_play();
        guns_frame(1.f / 60.f);
    }
    CHECK(ai_sent == melee && !ai_pending);
}

static void fallback_scene(int id) {
    enemy_scene(id);
    ai_sent = wrong_target = 0;
    *(unsigned*)(actor + kIdOff + 4) = 29;
    *(void**)(actor + kAnimsOff) = image + 100;
    *(void**)(image + kRoomOff) = room;
    *(float*)(image + kHealthOff) = 100;
    rooms_identity((float*)(image + kPlaceOff));
    *(float*)(image + kPlaceOff + 40) = kStands;
    *(float*)(image + kPlaceOff + 44) = -5;
    if (!id) {
        gun_load_clip(arsenal, 0, 0);
        *(int*)pocket[0] = 0;
    }
    // Observe the loaded weapon before the last shot.
    fallback_frames(1, 0);
    CHECK(game_weapon_id(actor) == id);
}

static void expect_melee(void) {
    int id;
    for (int i = 0; i < kFallbackFrames && !ai_sent; ++i) {
        guns_actor(actor);
        fallback_play();
        guns_frame(1.f / 60.f);
    }
    CHECK(ai_sent == 1 && !ai_pending);
    id = game_weapon_id(actor);
    CHECK((id == 1 || id == 2) && flags[id] && pocket[id][0x0c] == 1);
    CHECK(gun_clip(arsenal, 0) == 1);
    // Inside melee range there is no need to reissue the chase order.
    *(float*)(image + kPlaceOff + 44) = *(float*)(actor + kPlaceOff + 44) + 1.f;
    fallback_frames(kFallbackFrames, 1);
    CHECK(game_weapon_id(actor) == id);
}

#include "melee_test.inl"

static void recovery_transition_test(void) {
    float line[] = {0, 1.2f, -1}, way[] = {0, 0, 1};
    float* model = (float*)(actor + kPlaceOff);
    unsigned char lower[kChoiceBytes] = {0}, upper[kChoiceBytes] = {0}, copies[kChoiceBytes * 2];
    void *lo = lower, *hi = upper;
    fallback_scene(3);
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && g_drop[0].recover);
    struct GunOwner* o = gun_lookup(123);
    // Discarding the lost Beretta may stay selected after the actual
    // event. The active event must still reach the game exactly once.
    *(int*)(lower + kChoiceNumber) = 403;
    *(int*)(upper + kChoiceNumber) = 72;
    lower[kChoiceStarts] = lower[kChoiceSpeaks] = 1;
    gun_idle(image + 100, &lo, &hi, copies);
    CHECK(o->busy && lo == lower && lower[kChoiceSpeaks]);
    lower[kChoiceStarts] = lower[kChoiceSpeaks] = 0;
    gun_idle(image + 100, &lo, &hi, copies);
    CHECK(!o->busy);
    fallback_frames(13, 0);
    CHECK(o->goal == 1 && g_drop[0].runner == o);
    // Replay the 310/5 -> 310/6 transition and the late root shift
    // recorded during a run with no roll. Change weapon mid-tick too.
    *(int*)(lower + kChoiceNumber) = 310;
    for (int clip = 5; clip <= 6; ++clip) {
        lo = lower;
        hi = upper;
        *(int*)(upper + kChoiceNumber) = clip;
        o->motion = 2;
        CHECK(guns_actor(actor) == o);
        gun_idle(image + 100, &lo, &hi, copies);
        CHECK(o->playing[0] == 2 && o->playing[1] == 2 && o->rootTail > 0 && !o->rollTail);
    }
    float z = model[11];
    o->motion = 0;
    lo = lower;
    hi = upper;
    gun_idle(image + 100, &lo, &hi, copies);
    CHECK(!o->playing[0] && !o->playing[1]);
    guns_finish_actor(o, actor);
    flags[5] = 1;
    *(int*)pocket[5] = 6;
    CHECK(gun_equip(actor, 5) && gun_record(actor) == o && o->ticked && o->startRoom == room);
    model[11] += 2.358f;
    guns_frame(.008f);
    CHECK(fabsf(model[11] - z) < .001f && game_weapon_id(actor) == 5 && !o->lostWeapon);
    guns_clear();
}

// Max takes a Desert Eagle while its owner is on the floor. The engine
// selects the old pain clip when control returns after the fall.
static void pickup_during_fall(void) {
    const int rates[] = {25, 30, 60, 144, 259};
    float line[] = {0, 1.2f, -1}, way[] = {0, 0, 1};
    for (int i = 0; i < sizeof rates / sizeof rates[0]; ++i) {
        int before = consumed, hurt = i == 4 ? 47 : 47 + 70*i + (i & 1);
        float dt = 1.f / rates[i];
        unsigned char pose[2][kChoiceBytes] = {0};
        for (int k = 0; k < 2; ++k)
            *(int*)(pose[k] + kChoiceNumber) = *(int*)(pose[k] + kChoiceMessageNumber) = hurt;
        fallback_scene(5);
        gun_load_clip(arsenal, 0, 9);
        guns_actor(actor);
        gun_ray_begin(bullet, NULL, 1, line, way);
        CHECK(gun_hit(actor, g_player, "Gun") && g_drop[0].ammo == 9);
        fallback_frames(13, 0);
        struct GunOwner* o = gun_lookup(123);
        CHECK(o->goal == 1 && g_drop[0].runner == o);
        o->motion = i == 2 ? kGunRoll : 2;
        guns_actor(actor);
        fallback_play();
        CHECK(o->playing[0] && o->playing[1]);
        knocked_down = 1;
        *(float*)(image + kPlaceOff + 44) = -3.25f;
        fallback_frames(1, 0);
        *(float*)(image + kPlaceOff + 44) = -1.5f;
        fallback_frames(1, 0);
        *(float*)(image + kPlaceOff + 44) = -.5f;
        *(void**)(image + kArsenal) = arsenal;
        ParseMessageFn parse = g_parse_pickup;
        g_parse_pickup = NULL;
        fallback_frames(1, 0);
        g_parse_pickup = parse;
        *(void**)(image + kArsenal) = NULL;
        CHECK(o->closeDisarm && !o->goal && !o->motion && !g_gun_count);
        CHECK(consumed == before + 1 && *(int*)pocket[5] == 31);

        fallback_frames(18, 0); // the old root-motion correction has expired
        CHECK(o->rootTail <= 0 && !o->reachPhase);
        guns_actor(actor);
        knocked_down = 0; // the physical rise ends before the weapon update
        guns_frame(dt);
        CHECK(o->reachPhase == kReachRequested);
        guns_actor(actor);
        play_detour(image + 100, NULL, pose[0], pose[1], 0, 0);
        CHECK(o->reachPhase == kReachRequested && !game_weapon_id(actor));
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == hurt && meleePose[0][kChoiceStarts]);
        CHECK(*(int*)(meleePose[1] + kChoiceNumber) == hurt && meleePose[1][kChoiceStarts]);
        CHECK(!meleePose[0][kChoiceSpeaks] && *(int*)(meleePose[1] + kChoiceMessageNumber) == 12);
        CHECK(!o->playing[0] && !o->playing[1]);
        float* z = (float*)(actor + kPlaceOff + 44);
        float previous = *z;
        *z += 1.6f;
        guns_finish_actor(o, actor);
        CHECK(fabsf(*z - previous) < .001f);
        // A second Play in the same frame and a pause must not start 46.
        play_detour(image + 100, NULL, pose[0], pose[1], 0, 0);
        CHECK(!meleePose[0][kChoiceStarts] && !meleePose[1][kChoiceStarts]);
        guns_frame(0);
        CHECK(o->reachPhase == kReachRequested);
        if (i == 2 || i == 3) {
            // A second fall or a stagger suspends both animation layers.
            knocked_down = i == 2;
            firing_mask = i == 3 ? 0 : -1;
            fallback_frames(10, 0);
            knocked_down = 0;
            firing_mask = -1;
        }
        int reaches = 0;
        for (int frame = 0; frame < rates[i] && !ai_sent; ++frame) {
            guns_actor(actor);
            if (i == 4 && frame * dt < .15f)
                play_detour(image + 100, NULL, pose[0], pose[1], 0, 0);
            else
                fallback_play();
            if (*(int*)(meleePose[0] + kChoiceNumber) == 46 && meleePose[0][kChoiceStarts]) {
                CHECK(frame * dt >= 2.f/30.f - .0001f);
                CHECK(!meleePose[1][kChoiceStarts] || !hurt_clip(*(int*)(meleePose[1] + kChoiceNumber)));
                ++reaches;
            }
            CHECK(!game_weapon_id(actor));
            guns_frame(dt);
        }
        CHECK(reaches == 1 && ai_sent == 1 && (game_weapon_id(actor) == kPipe || game_weapon_id(actor) == kBat));
        fallback_frames(1, 1);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == 45 && meleePose[0][kChoiceStarts]);
        CHECK(!o->reachPhase && consumed == before + 1 && !g_gun_count);
    }
    if (!failed)
        puts("player pickup during fall and delayed melee draw at 25/30/60/144/259 FPS ok");
}

static void reach_interruptions(void) {
    float line[] = {0, 1.2f, -1}, way[] = {0, 0, 1};
    for (int action = 0; action < 4; ++action) {
        fallback_scene(3);
        *(float*)(image + kPlaceOff + 44) = -2.f;
        gun_ray_begin(bullet, NULL, 1, line, way);
        CHECK(gun_hit(actor, g_player, "Gun"));
        fallback_frames(9, 0);
        struct GunOwner* o = gun_lookup(123);
        CHECK(!o->id && o->reachPhase == kReaching && o->reachElapsed > .1f && !flags[kPipe] && !flags[kBat]);
        if (action == 0) {
            knocked_down = 1;
            fallback_frames(24, 0);
            knocked_down = 0;
            fallback_frames(1, 0);
            CHECK(o->reachElapsed < .02f && meleePose[0][kChoiceStarts] && !game_weapon_id(actor));
            fallback_frames(16, 1);
        } else if (action == 1) {
            flags[5] = 1;
            *(int*)pocket[5] = 5;
            CHECK(gun_equip(actor, 5));
            fallback_frames(30, 0);
            CHECK(!o->reachPhase && !o->lostWeapon && game_weapon_id(actor) == 5 && !flags[kPipe] && !flags[kBat]);
        } else if (action == 2) {
            *(float*)(actor + kHealthOff) = 0;
            guns_death(actor);
            fallback_frames(30, 0);
            CHECK(!o->reachPhase && !game_weapon_id(actor) && !flags[kPipe] && !flags[kBat]);
        } else {
            firing_mask = 0;
            fallback_frames(2, 0);
            firing_mask = -1;
            // Bullet time advances only when game time advances.
            for (int i = 0; i < 50; ++i) {
                guns_actor(actor);
                fallback_play();
                guns_frame(.004f);
            }
            CHECK(!ai_sent && !game_weapon_id(actor) && o->reachElapsed < kReachDuration);
            fallback_frames(3, 1);
            CHECK(o->reachPhase == kDrawMelee);
            unsigned char draw[kChoiceBytes] = {0}, legs[kChoiceBytes] = {0};
            gun_start_clip(draw, 45, 0, .08f);
            gun_start_messages(draw, 45);
            *(int*)(legs + kChoiceNumber) = 2;
            play_detour(image + 100, NULL, draw, legs, 0, 0);
            CHECK(!memcmp(meleePose[0], draw, sizeof draw) && !memcmp(meleePose[1], legs, sizeof legs));
            CHECK(!o->reachPhase && !o->draw);
        }
    }
}

static void melee_fallback_test(void) {
    float line[] = {0, 1.2f, -1}, way[] = {0, 0, 1};
    PlayFn play = g_play;
    g_play = melee_capture;
    ParseActorMessageFn parse = g_parse_actor;
    DispatchMessageFn send = g_send_pickup;
    ThisFn release = g_free_pickup;
    g_parse_actor = parse_actor_command;
    g_send_pickup = send_actor_command;
    g_free_pickup = free_actor_command;
    recovery_transition_test();
    pickup_during_fall();
    reach_interruptions();

    // At arm's length the dropped gun stays available to Max. Even a
    // loaded spare must not delay the first safe melee tick.
    for (int i = 0; i < 4; ++i) {
        const int rates[] = {25, 30, 60, 144};
        fallback_scene(7);
        *(float*)(image + kPlaceOff + 44) = i ? -3.f : -1.f;
        if (i & 1) {
            flags[5] = 1;
            *(int*)pocket[5] = 6;
        }
        gun_ray_begin(bullet, NULL, 1, line, way);
        CHECK(gun_hit(actor, g_player, "Gun") && !game_weapon_id(actor));
        CHECK(g_gun_count == 1 && !g_drop[0].recover && !gun_claimed(&g_drop[0], 0) && !ai_sent);
        guns_actor(actor);
        guns_frame(1.f / rates[i]);
        CHECK(!ai_sent && !game_weapon_id(actor) && gun_lookup(123)->reachPhase == kReachRequested);
        // A tick with no playback does not start the reach timer.
        guns_actor(actor);
        guns_frame(.04f);
        CHECK(!ai_sent && !game_weapon_id(actor) && !gun_lookup(123)->reachElapsed);
        int frames = 0;
        while (!ai_sent && frames < rates[i]) {
            guns_actor(actor);
            fallback_play();
            CHECK(*(int*)(meleePose[0] + kChoiceNumber) == 46);
            CHECK(meleePose[0][kChoiceStarts] == !frames && !meleePose[0][kChoiceSpeaks]);
            CHECK(*(int*)(meleePose[1] + kChoiceNumber) == 2);
            CHECK(!game_weapon_id(actor) && !flags[kPipe] && !flags[kBat]);
            guns_frame(1.f / rates[i]);
            ++frames;
        }
        CHECK((float)(frames - 1) / rates[i] >= kReachDuration && (float)(frames - 2) / rates[i] <= kReachDuration);
        CHECK(ai_sent == 1 && !ai_pending && !gun_lookup(123)->lostWeapon && !g_drop[0].runner);
        CHECK(game_weapon_id(actor) == kPipe || game_weapon_id(actor) == kBat);
        fallback_frames(1, 1);
        CHECK(*(int*)(meleePose[0] + kChoiceNumber) == 45 && meleePose[0][kChoiceStarts]);
        CHECK(*(int*)(meleePose[0] + kChoiceMessageNumber) == 45 && meleePose[0][kChoiceSpeaks]);
        CHECK(!gun_lookup(123)->reachPhase && !gun_lookup(123)->draw);
        CHECK(g_gun_count == 1 && g_drop[0].ammo == 3 && gun_in_flight(flying));
        if (i & 1)
            CHECK(flags[5] && *(int*)pocket[5] == 6);
        fallback_frames(10, 1);
    }

    // Max may take the dropped gun before the enemy can draw the bat.
    {
        int before = consumed;
        ParseMessageFn parsePickup = g_parse_pickup;
        fallback_scene(7);
        *(float*)(image + kPlaceOff + 44) = -.5f;
        gun_ray_begin(bullet, NULL, 1, line, way);
        CHECK(gun_hit(actor, g_player, "Gun") && !game_weapon_id(actor));
        *(void**)(image + kArsenal) = arsenal;
        g_parse_pickup = NULL; // The test sender accepts AI messages only.
        guns_frame(1.f / 60.f);
        CHECK(!ai_sent && consumed == before + 1 && !g_gun_count && flags[7] && *(int*)pocket[7] == 25);
        *(void**)(image + kArsenal) = NULL;
        g_parse_pickup = parsePickup;
        fallback_frames(18, 1);
        CHECK(consumed == before + 1 && !g_gun_count);
    }

    // The enemy can be knocked away or Max can move while his wound
    // reaction is playing. Preserve the choice from the moment of loss.
    fallback_scene(7);
    *(float*)(image + kPlaceOff + 44) = -2.f;
    gun_ray_begin(bullet, NULL, 1, line, way);
    gun_arm_wound(actor, g_player, "Hand-R", 5);
    CHECK(g_gun_count == 1 && !game_weapon_id(actor) && !g_drop[0].recover);
    *(float*)(image + kPlaceOff + 44) = -6.f;
    firing_mask = 0;
    fallback_frames(10, 0);
    firing_mask = -1;
    knocked_down = 1;
    fallback_frames(10, 0);
    knocked_down = 0;
    fallback_frames(18, 1);

    // A distant disarm starts a search. Moving into close range during
    // the approach must cancel the search, even while the actor is hurt.
    fallback_scene(7);
    *(float*)(image + kPlaceOff + 44) = -3.01f;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && g_drop[0].recover && gun_claimed(&g_drop[0], 0));
    fallback_frames(13, 0);
    CHECK(gun_lookup(123)->goal == 1 && g_drop[0].runner == gun_lookup(123));
    *(float*)(image + kPlaceOff + 44) = -2.f;
    firing_mask = 0;
    fallback_frames(1, 0);
    CHECK(gun_lookup(123)->closeDisarm && !gun_lookup(123)->goal && !g_drop[0].runner && !g_drop[0].recover);
    firing_mask = -1;
    fallback_frames(18, 1);
    CHECK(game_weapon_id(actor) == kPipe || game_weapon_id(actor) == kBat);

    // The extended hand is close even though the actor's centre isn't.
    fallback_scene(7);
    *(float*)(image + kPlaceOff + 44) = -3.4f;
    struct GunOwner* owner = gun_lookup(123);
    rooms_identity(owner->mount[0]);
    owner->mount[0][10] = 1.2f;
    owner->mount[0][11] = -.55f;
    owner->attached[0] = g_gun_frame + 1;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && owner->closeDisarm && !g_drop[0].recover);
    wrong_target = 2;
    fallback_frames(17, 0);
    CHECK(owner->closeDisarm && !owner->goal && !g_drop[0].runner && !game_weapon_id(actor));
    wrong_target = 0;
    fallback_frames(38, 1);

    // Closing the distance during the initial delay also takes priority.
    fallback_scene(7);
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && g_drop[0].recover);
    *(float*)(image + kPlaceOff + 44) = -1.5f;
    fallback_frames(18, 1);
    CHECK(!g_drop[0].recover && !g_drop[0].runner);

    // Matching horizontal coordinates on another floor are not a close hit.
    fallback_scene(7);
    *(float*)(image + kPlaceOff + 44) = -1.5f;
    *(float*)(image + kPlaceOff + 40) += 3.f;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && g_drop[0].recover);
    fallback_frames(13, 0);
    CHECK(gun_lookup(123)->goal == 1 && g_drop[0].runner == gun_lookup(123));

    // A surviving second pistol, or an empty magazine without a
    // disarm, must not trigger the close-range rule.
    fallback_scene(4);
    *(float*)(image + kPlaceOff + 44) = -2.f;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && game_weapon_id(actor) == 3);
    fallback_frames(12, 0);
    CHECK(game_weapon_id(actor) == 3 && !gun_lookup(123)->lostWeapon);

    fallback_scene(7);
    *(float*)(image + kPlaceOff + 44) = -2.f;
    *(int*)pocket[7] = 0;
    gun_load_clip(arsenal, 0, 0);
    fallback_frames(36, 0);
    CHECK(gun_lookup(123)->lostWeapon && !gun_lookup(123)->closeDisarm);
    expect_melee();

    // A skin rejecting the melee command can still use its spare.
    fallback_scene(7);
    *(float*)(image + kPlaceOff + 44) = -2.f;
    wrong_target = 1;
    flags[5] = 1;
    *(int*)pocket[5] = 6;
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && !game_weapon_id(actor));
    fallback_frames(18, 0);
    CHECK(game_weapon_id(actor) == 5 && !flags[kPipe] && !flags[kBat]);
    if (!failed)
        puts("close disarm at 25/30/60/144 FPS, delayed recovery, distant search and spare fallback ok");

    fallback_scene(7);
    flags[10] = 1; // an empty spare cannot help
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && !game_weapon_id(actor) && g_gun_count == 1);
    gun_forget(0);
    expect_melee();

    fallback_scene(3);
    *(int*)pocket[3] = 0;
    gun_load_clip(arsenal, 0, 0);
    expect_melee();

    // The AI may holster a spent weapon itself. A scripted holster with
    // rounds left must not trigger the same transition.
    for (int spent = 0; spent < 2; ++spent) {
        fallback_scene(7);
        *(int*)pocket[7] = 0;
        if (spent)
            gun_load_clip(arsenal, 0, 0);
        fallback_frames(1, 0);
        CHECK(gun_equip(actor, 0));
        if (spent)
            expect_melee();
        else
            fallback_frames(kFallbackFrames, 0);
    }

    // A resupply during the search cancels the pending change.
    fallback_scene(7);
    *(int*)pocket[7] = 0;
    gun_load_clip(arsenal, 0, 0);
    fallback_frames(48, 0);
    CHECK(gun_lookup(123)->lostWeapon == 7);
    *(int*)pocket[7] = 4;
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 7 && !gun_lookup(123)->lostWeapon);

    // A loaded gun of the same type can refill the current weapon.
    fallback_scene(7);
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(gun_hit(actor, g_player, "Gun") && g_gun_count == 1);
    g_drop[0].actor = image + 0x1000;
    g_drop[0].number = *(unsigned*)(flying + kShotOwnerOff) = 124;
    g_drop[0].recover = 0;
    flags[7] = 1;
    CHECK(gun_equip(actor, 7));
    fallback_frames(1, 0);
    *(int*)pocket[7] = 0;
    gun_load_clip(arsenal, 0, 0);
    for (int i = 0; i < 300 && g_gun_count; ++i) {
        guns_actor(actor);
        fallback_play();
        ragdoll_advance(1.f / 60);
        CHECK(gun_in_flight(flying));
        guns_frame(1.f / 60);
    }
    CHECK(!g_gun_count && game_weapon_id(actor) == 7 && gun_clip(arsenal, 0) == 3);
    CHECK(!gun_lookup(123)->lostWeapon);
    fallback_frames(kFallbackFrames, 0);

    fallback_scene(0);
    fallback_frames(kFallbackFrames, 0);
    CHECK(!game_weapon_id(actor) && !flags[1] && !flags[2]);

    // Wrong number, wrong type, or a broadcast instead of a single NPC.
    for (int bad = 1; bad <= 3; ++bad) {
        fallback_scene(3);
        wrong_target = bad;
        *(int*)pocket[3] = 0;
        gun_load_clip(arsenal, 0, 0);
        fallback_frames(kFallbackFrames, 0);
        CHECK(game_weapon_id(actor) == 3 && !flags[1] && !flags[2]);
    }

    fallback_scene(3);
    gun_load_clip(arsenal, 0, 0);
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 3 && *(int*)pocket[3] == 22);

    fallback_scene(3);
    *(int*)pocket[3] = 0;
    pocket[3][0x0c] = 1;
    gun_load_clip(arsenal, 0, 0);
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 3 && !flags[1] && !flags[2]);

    fallback_scene(4);
    *(int*)pocket[3] = 0;
    gun_load_clip(arsenal, 0, 0);
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 4 && gun_clip(arsenal, 1) == 7);
    gun_load_clip(arsenal, 1, 0);
    expect_melee();

    fallback_scene(3);
    flags[5] = 1;
    *(int*)pocket[5] = 6;
    *(int*)pocket[3] = 0;
    gun_load_clip(arsenal, 0, 0);
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 5 && gun_clip(arsenal, 0) == 6 && !flags[1] && !flags[2]);

    fallback_scene(3);
    *(int*)pocket[3] = 0;
    gun_load_clip(arsenal, 0, 0);
    firing_mask = 0;
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 3);
    firing_mask = -1;
    knocked_down = 1;
    fallback_frames(kFallbackFrames, 0);
    CHECK(game_weapon_id(actor) == 3);
    knocked_down = 0;
    expect_melee();
    guns_clear();
    g_play = play;
    g_parse_actor = parse;
    g_send_pickup = send;
    g_free_pickup = release;
    if (!failed)
        puts("melee fallback after disarm or empty guns and spare weapon priority ok");
}

#include "chase_ammo_test.inl"
#include "chase_test.inl"

static void __fastcall door_place_test(void* placed, void* edx, void* r, const float* at, const float* axes) {
    CHECK(placed == actor + kPlacedOff && r == g_rooms.room[1]);
    *(void**)(actor + kRoomOff) = r;
    memcpy(actor + kPlaceOff, axes, 36);
    memcpy(actor + kPlaceOff + 36, at, 12);
}

static void door_shift_test(void) {
    unsigned char beside[96] = {0}, exit[0x94] = {0}, target[kTargetRoom + 4] = {0};
    void* links[] = {exit};
    float corner[4][3] = {{0,0,-.75f}, {0,0,.75f}, {0,3,.75f}, {0,3,-.75f}};
    float bounds[] = {0,-2,-4, 8,4,4};
    float from[] = {.06f,0,0}, to[] = {-.08f,0,0};
    float* place = (float*)(actor + kPlaceOff);
    float* transform = (float*)(exit + kExitMatrix);
    enemy_scene(3);
    g_knock_enabled = 1;
    g_set_place = door_place_test;
    g_rooms.count = 2;
    g_rooms.room[1] = beside;
    rooms_identity(g_rooms.frame[1]);
    g_rooms.frame[1][9] = -8;
    memcpy(room + kRoomBounds, bounds, sizeof bounds);
    memcpy(beside + kRoomBounds, bounds, sizeof bounds);
    *(void**)(room + kRoomExits) = links;
    *(void**)(room + kRoomExits + 4) = links + 1;
    *(void**)(exit + kExitTarget) = target;
    *(unsigned*)(target + kTargetRoom) = 1;
    *(float*)(exit + kExitNormal) = 1;
    rooms_identity(transform);
    transform[9] = 8;
    *(void**)(exit + kExitCorners) = corner;
    *(void**)(exit + kExitCorners + 4) = corner + 4;
    firing_mask = 0;
    place[9] = from[0];
    place[11] = from[2] = to[2] = 1;
    CHECK(!game_door_shift(actor, from, to)); /* wall beside the opening */
    place[11] = from[2] = to[2] = 0;
    CHECK(!game_knock_shift(actor, from, to));
    to[0] = -.45f;
    CHECK(!game_door_shift(actor, from, to));
    to[0] = -.08f;
    firing_mask = -1;
    CHECK(!game_door_shift(actor, from, to));
    knocked_down = 1;
    CHECK(!game_knock_shift(actor, from, to));
    CHECK(game_door_shift(actor, from, to));
    CHECK(rd_ptr(actor, kRoomOff) == beside && fabsf(place[9] - 7.92f) < .001f);
    knocked_down = 0;
    firing_mask = 0;
    *(void**)(actor + kRoomOff) = room;
    place[9] = from[0];
    CHECK(game_door_shift(actor, from, to));
    CHECK(rd_ptr(actor, kRoomOff) == beside && fabsf(place[9] - 7.92f) < .001f);
    firing_mask = -1;
    g_knock_enabled = 0;
    memset(room + kRoomExits, 0, 8);
    *(void**)(actor + kRoomOff) = room;
    g_rooms.room[1] = NULL;
    g_rooms.count = 1;
    g_set_place = fake_place;
    if (!failed)
        puts("door counter through a real portal, frame and step limits ok");
}

static void enemy_landing_test(void) {
    float from[] = {0, 7.5f, 0}, to[] = {0, 0, 2}, wrong[] = {0, 7, 0};
    float* place = (float*)(actor + kPlaceOff);
    enemy_scene(3);
    g_knock_enabled = 1;
    place[10] += from[1];
    CHECK(!game_knock_shift(actor, from, to));
    knocked_down = 1;
    CHECK(!game_knock_shift(actor, wrong, to));
    CHECK(game_knock_shift(actor, from, to));
    CHECK(fabsf(place[10] - kStands) < .001f && place[11] == 2);
    CHECK(!game_knock_shift(actor, to, from));
    g_knock_enabled = knocked_down = 0;
    if (!failed)
        puts("enemy controller landing and stale placement test ok");
}

static int flight_calls, blast_calls, named_impact;
static void __fastcall count_blast(void* shot, void* edx, void* message) {
    CHECK(shot == bullet);
    ++blast_calls;
}

static int __fastcall cross_barrel(void* shot, void* edx, void* time) {
    unsigned char* db = rd_ptr(shot, kShotTypeOff);
    void* gun[2] = {NULL, "Gun"};
    CHECK(shot == bullet && !stopped_shots);
    *(float*)(bullet + kShotPosOff) = ++flight_calls == 1 ? 1.f : -1.f;
    if (named_impact || flight_calls == 2)
        CHECK(!bullet_detour(actor, NULL, 1, 0, image, gun));
    /* A shell can already be exploding when the barrel test runs.
       A timed grenade must still be updated on its next native tick. */
    if ((db[kTypeExplosionsOff] && flight_calls == 1) ||
        (db[kTypeExplosionsOff + 1] && flight_calls == 2)) {
        unsigned char message[0x44] = {0};
        *(float*)(message + 0x34) = 5.f;
        message[0x41] = 1;
        explosion_detour(shot, NULL, message);
    }
    return 17;
}

static void explosive_disarm_test(void) {
    unsigned char db[0x80] = {0};
    float relative[12], at[3] = {-1, 1.26f, .18f};
    g_flight = cross_barrel;
    g_explode = count_blast;
    db[kTypeHarmsOff] = 1;
    for (int kind = 0; kind < 4; ++kind) {
        enemy_scene(3);
        guns_actor(actor);
        rooms_identity(relative);
        relative[10] = 1.2f - kStands;
        gun_mount(actor, "Gun", (float*)(actor + kPlaceOff), relative);
        /* Identify the projectile, even after Max switches weapons. */
        *(int*)(image + kWeaponOff) = kind ? 3 : 14;
        *(const char**)(db + kTypeName) = kind == 1 ? "bullet_m79" : kind == 2 ? "grenade" : "bullet_beretta";
        db[kTypeExplosionsOff] = kind == 1 || kind == 3;
        db[kTypeExplosionsOff + 1] = kind == 2;
        named_impact = kind == 3;
        fake_init(bullet, NULL, *(unsigned*)(image + kIdOff), db, room, at, at, relative);
        CHECK(near_round(bullet) == !kind);
        memcpy(bullet + kShotPosOff, at, sizeof at);
        *(float*)(bullet + kShotWayOff) = 20;
        flight_calls = blast_calls = stopped_shots = 0;
        CHECK(flight_detour(bullet, NULL, NULL) == 17);
        CHECK(game_weapon_id(actor) == (kind ? 3 : 0) && g_gun_count == !kind && !damages);
        CHECK(stopped_shots == !kind && blast_calls == db[kTypeExplosionsOff]);
        if (kind) {
            CHECK(!gun_contacted(bullet) && !gun_in_flight(bullet));
            CHECK(flight_detour(bullet, NULL, NULL) == 17);
            CHECK(flight_calls == 2 && blast_calls == 1 && !stopped_shots && !damages && !g_gun_count);
            gun_init(bullet, NULL, 765, db, room, at, at, relative);
            CHECK(!gun_contacted(bullet));
        }
    }
    g_flight = NULL;
    g_explode = NULL;
    memset(bullet, 0, sizeof bullet);
    guns_clear();
    if (!failed)
        puts("grenade and M79 keep their blast without disarming, even after a weapon switch");
}

static void hit_arm(const char* bone, float damage, int type) {
    void* label[2] = {NULL, (void*)bone};
    float line[3] = {.25f, 1.2f, -1}, way[3] = {0, 0, 1};
    int calls = damages, gun = !strcmp(bone, "Gun");
    float hp = *(float*)(actor + kHealthOff);
    gun_ray_begin(bullet, NULL, 1, line, way);
    CHECK(bullet_detour(actor, NULL, damage, type, image, label) == (gun ? 0 : 17));
    CHECK(damages == calls + !gun);
    CHECK(*(float*)(actor + kHealthOff) == hp - (gun || invulnerable ? 0 : damage));
}

static void disarm_filter_test(void) {
    static const char* const rounds[] = {
        "bullet_beretta", "BULLET_BERETTADUAL", "bullet_deserteagle", "bullet_sniper",
        "bullet_sniper2x", "bullet_sniper4x",
        "bullet_shotgun_straight", "bullet_pumpshotgun", "bullet_pumpshotgun_group",
        "bullet_sawedshotgun", "bullet_sawedshotgun_group", "bullet_jackhammer", "bullet_jackhammer_group",
        "bullet_ingram", "bullet_ingram_noeffects", "bullet_mp5", "bullet_sniper_custom", "bullet_beretta_extra",
        "bullet_m79", "grenade", "enemy_m79", "bullet_m79_alt", "molotov", NULL
    };
    // Test the two boss options independently. Knockdowns must not
    // change which projectiles can disarm a boss.
    enum { Ordinary, ProtectedBoss, FallsOnly, DisarmOnly, Both };
    for (int mode = Ordinary; mode <= Both; ++mode) {
        int boss = mode != Ordinary, disarm = mode == DisarmOnly || mode == Both;
        CHECK(config_menu_set(MENU_BOSS_DISARM, (float)disarm));
        CHECK(config_menu_set(MENU_BOSS_FALLS, (float)(mode == FallsOnly || mode == Both)));
        for (size_t i = 0; i < sizeof rounds / sizeof rounds[0]; ++i) {
            int allowed = (!boss || disarm) && i < 6;
            for (int hand = 0; hand <= 1; ++hand) {
                enemy_scene(7);
                *(const char**)(round_type + kTypeName) = rounds[i];
                CHECK(near_round(bullet) == (i < 18));
                if (boss)
                    *(const char**)(skin + kSkinName) = "gognitti_vinnie";
                hit_arm(hand ? "Hand-R" : "Gun", 10, 0);
                CHECK(g_gun_count == allowed && game_weapon_id(actor) == (allowed ? 0 : 7));
                if (!allowed)
                    CHECK(gun_clip(arsenal, 0) == 3);
            }
        }
    }
    CHECK(config_menu_set(MENU_BOSS_DISARM, 0) && config_menu_set(MENU_BOSS_FALLS, 0));

    // Shotgun damage must not prime a later pistol hit on the same arm.
    enemy_scene(3);
    *(const char**)(round_type + kTypeName) = "bullet_pumpshotgun";
    hit_arm("LoArm-R", 5, 0);
    *(const char**)(round_type + kTypeName) = "bullet_deserteagle";
    hit_arm("LoArm-R", 4, 0);
    CHECK(!g_gun_count && damages == 2 && game_weapon_id(actor) == 3);
    hit_arm("LoArm-R", 4, 0);
    CHECK(g_gun_count == 1 && !game_weapon_id(actor));

    enemy_scene(3);
    gun_ray_begin(bullet, NULL, 0, NULL, NULL);
    CHECK(!gun_disarming_round(g_player));
    memset(&g_gun_ray, 0, sizeof g_gun_ray);
    for (int id = 0; id <= 15; ++id) {
        *(int*)(image + kWeaponOff) = id;
        CHECK(gun_disarming_round(g_player) == (id == 3 || id == 4 || id == 5 || id == 15));
    }
    guns_clear();
    if (!failed)
        puts("disarm filters for gun hits, arm wounds, pellets, bosses and synchronous shots ok");
}

#include "disarm_weapons_test.inl"
#include "boss_disarm_test.inl"

static int playback;
static void __fastcall capture_play(void* anims, void* edx, void* lower, void* upper, int keep, int turn) {
    unsigned char *lo = lower, *hi = upper;
    CHECK(keep == 1 && turn == 2);
    playback = lo[kChoiceStarts] + 2 * lo[kChoiceSpeaks] + 4 * hi[kChoiceStarts] + 8 * hi[kChoiceSpeaks];
}

static void play_pair(void* anims, int lower, int upper, int event, int expected) {
    unsigned char lo[kChoiceBytes] = {0}, hi[kChoiceBytes] = {0};
    lo[kChoiceStarts] = hi[kChoiceStarts] = lo[kChoiceSpeaks] = hi[kChoiceSpeaks] = 1;
    memcpy(lo + kChoiceNumber, &lower, 4);
    memcpy(lo + kChoiceMessageNumber, &lower, 4);
    memcpy(hi + kChoiceNumber, &upper, 4);
    memcpy(hi + kChoiceMessageNumber, &event, 4);
    playback = -1;
    play_detour(anims, NULL, lo, hi, 1, 2);
    CHECK(playback == expected);
    CHECK(lo[kChoiceStarts] && hi[kChoiceStarts] && lo[kChoiceSpeaks] && hi[kChoiceSpeaks]);
}

static void hurt_animation_test(void) {
    static unsigned char nodes[6][0x130];
    void* anims = image + 100;
    g_play = capture_play;
    for (int enabled = 0; enabled < 2; ++enabled) {
        enemy_scene(enabled ? 7 : 3);
        g_weapon_enabled = enabled;
        *(void**)(actor + kAnimsOff) = anims;
        *(void**)(actor + kSkelOff) = nodes[0];
        *(void**)(nodes[0] + kListOff) = nodes[1];
        *(void**)(nodes[1] + 0x11C) = nodes[2];
        *(void**)(nodes[2] + 4) = nodes[3];
        *(void**)(nodes[3] + kListOff) = nodes[4];
        *(void**)nodes[4] = nodes[5];
        *(void**)(nodes[5] + kName) = "test skeleton";
        play_pair(anims, 47, 47, 47, 15);
        firing_mask = 0;
        hit_arm("LoArm-L", 1, 0);
        CHECK(game_weapon_id(actor) == (enabled ? 7 : 3));
        play_pair(anims, 47, 47, 47, 0);
        play_pair(anims, 48, 45, 45, 12);
        play_pair(anims, 12, 118, 45, 11); // preserve an unrelated shot message
        play_pair(anims, 12, 45, 118, 7); // late pain message during a shot
        firing_mask = -1;
        knocked_down = 1;
        for (int frame = 0; frame < 135; ++frame)
            age_physical_hits(1.f / 60);
        knocked_down = 0;
        play_pair(anims, 187, 188, 188, 0);
        age_physical_hits(.1f);
        play_pair(anims, 12, 257, 257, 3);
        play_pair(anims, 258, 12, 12, 12);
        play_pair(image + 101, 47, 47, 47, 15);
        play_pair(anims, 2, 45, 45, 15);
        age_physical_hits(.2f);
        play_pair(anims, 47, 47, 47, 15);
        /* A second hit during a boss's grace period has no active rig. */
        g_knock_enabled = 1;
        *(const char**)(skin + kSkinName) = "lupino_jack";
        remember_physical_hit(actor);
        play_pair(anims, 47, 47, 47, 0);
        age_physical_hits(.3f);
        play_pair(anims, 47, 47, 47, 15);
        *(const char**)(skin + kSkinName) = NULL;
        g_knock_enabled = 0;
        firing_mask = 1;
        remember_physical_hit(actor);
        ++*(unsigned*)(actor + kIdOff); // address reused
        play_pair(anims, 47, 47, 47, 15);
        remember_physical_hit(actor);
        *(float*)(actor + kHealthOff) = 0;
        play_pair(anims, 47, 47, 47, 15);
        firing_mask = -1;
    }
    g_play = NULL;
    guns_clear();
    if (!failed)
        puts("reaction playback across fall, recovery and staggered layers test ok");
}

static void injury_test(void) {
    int id, side;
    float line[3] = {.25f, 1.2f, -1}, way[3] = {0, 0, 1};
    enemy_scene(3);
    hit_arm("Torso", 10, 0);
    hit_arm("Hand-L", 10, 0);
    hit_arm("Hand-R", 5, 4); // explosion
    CHECK(!g_gun_count && game_weapon_id(actor) == 3);
    hit_arm("Hand-R", 1, 0);
    CHECK(g_gun_count == 1 && g_drop[0].ammo == 3 && !game_weapon_id(actor));
    enemy_scene(7);
    hit_arm("Hand-L", 60, 0); // support hand on the fore-end
    hit_arm("UpArm-R", 10, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 7);
    guns_frame(.13f);
    hit_arm("LoArm-R", 5, 1);
    CHECK(!g_gun_count);
    hit_arm("LoArm-R", 5, 1);
    CHECK(g_gun_count == 1 && !game_weapon_id(actor));
    enemy_scene(3);
    hit_arm("UpArm-R", 12, 0);
    CHECK(g_gun_count == 1);
    enemy_scene(3);
    policy_flight_begin(bullet, line, 1, 0, way);
    hit_arm("LoArm-R", 5, 0);
    hit_arm("LoArm-R", 5, 0); // repeated message from the same projectile
    policy_flight_end(NULL, NULL);
    CHECK(!g_gun_count && damages == 2);
    enemy_scene(3);
    skin[kAutoAimTarget] = 0;
    hit_arm("Hand-R", 5, 0);
    CHECK(!g_gun_count && game_weapon_id(actor) == 3);
    for (id = 4; id <= 9; id += 5)
        for (side = 0; side < 2; ++side) {
            enemy_scene(id);
            hit_arm("LoArm-L", 5, 0);
            hit_arm("LoArm-R", 5, 0);
            CHECK(!g_gun_count && game_weapon_id(actor) == id);
            hit_arm(side ? "hand-l" : "Hand-R", 3, 0);
            CHECK(g_gun_count == 1 && g_drop[0].hand == side && g_drop[0].ammo == (side ? 7 : 3));
            CHECK(game_weapon_id(actor) == id - 1 && gun_clip(arsenal, 0) == (side ? 3 : 7));
            CHECK(*(int*)pocket[id - 1] == 22);
        }
    enemy_scene(3);
    hit_arm("Gun", 10, 0);
    CHECK(g_gun_count == 1 && !game_weapon_id(actor));
    enemy_scene(3);
    invulnerable = 1;
    hit_arm("Hand-R", 10, 0);
    CHECK(!g_gun_count);
    invulnerable = 0;
    hit_arm("Hand-R", 100, 0);
    CHECK(!g_gun_count); // death owns its separate drop
    enemy_scene(3);
    g_weapon_enabled = 0;
    hit_arm("Hand-R", 10, 0);
    CHECK(!g_gun_count && gun_clip(arsenal, 0) == 3);
    g_weapon_enabled = 1;
    guns_clear();
}

/* Fake the native tick spending a round before CreateProjectile, then check
   the real detours, including the early stop before an unsupported shot. */
enum { FireBoth, FireBlocked, Reload, SwitchGun, UnknownHand, DoubleEvent, FreeShot };
static int fire_mode, fired, ticks;
static void __fastcall fire_create(void* sys, void* edx, void* msg, unsigned owner, void* here, const float* from,
                                   const float* at, const float* axes, void* extra) {
    float* v = (float*)(bullet + kShotWayOff);
    fired |= from[0] < 0 ? 2 : 1;
    v[0] = v[1] = 0;
    v[2] = 100;
    gun_init(bullet, NULL, owner, skin, here, from, at, axes);
    CHECK(firing_mask < 0 ? v[0] == 0 : (v[0] > 9.f && v[0] < 10.f));
    CHECK(fabsf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2] - 10000.f) < .02f);
}
static void __fastcall fire_tick(void* who, void* edx, void* time) {
    unsigned char msg[0x60] = {0};
    float m[12];
    int side;
    ++ticks;
    *(void**)msg = image + kCreateMessageVtableRva;
    strcpy_s((char*)msg + kCreateName, 28, "bullet_beretta");
    rooms_identity(m);
    m[10] = 1.2f;
    for (side = 0; side < 2; ++side) {
        if (fire_mode != FireBoth && side != 1)
            continue;
        m[9] = fire_mode == UnknownHand ? 0 : (side ? -.25f : .25f);
        if (fire_mode != FreeShot)
            gun_load_clip(arsenal, side, gun_clip(arsenal, side) - 1);
        gun_create(system_object, NULL, msg, 123, room, m + 9, m + 9, m, NULL);
        if (fire_mode == DoubleEvent)
            gun_create(system_object, NULL, msg, 123, room, m + 9, m + 9, m, NULL);
    }
    if (fire_mode == Reload)
        --*(int*)pocket[3];
    if (fire_mode == SwitchGun)
        *(int*)(actor + kWeaponOff) = 5;
    if (knocked_down) {
        // The native AI tried to move and gravity advanced during the shot.
        float* place = (float*)(actor + kPlaceOff);
        place[9] += .04f;
        place[10] -= .03f;
    }
}
static void fire_case(int enabled, int mask, int mode, int allowed, int right, int left) {
    int run = knocked_down ? mask > 0 : mask != 0;
    enemy_scene(4);
    g_weapon_enabled = enabled;
    g_gun_create = fire_create;
    firing_mask = mask;
    fire_mode = mode;
    fired = ticks = 0;
    character_tick_detour(actor, NULL, NULL);
    CHECK(!g_gun_turn && !g_request && fired == allowed);
    CHECK(ticks == run && (run || actor[kUpdateEquipment]));
    if (knocked_down) {
        float* place = (float*)(actor + kPlaceOff);
        CHECK(!test_reacting(actor) && place[9] == 0 && place[10] == kStands);
    }
    CHECK(gun_clip(arsenal, 0) == right && gun_clip(arsenal, 1) == left);
    CHECK(*(int*)pocket[3] == 22 - (mode == Reload));
}
static void reaction_fire_test(void) {
    struct GunOwner* aiming = NULL;
    g_gun_fire_ready = g_knock_enabled = 1;
    g_character_tick = fire_tick;
    fire_case(1, -1, FireBoth, 3, 2, 6);
    fire_case(1, 0, FireBoth, 0, 3, 7);
    fire_case(1, 1, FireBoth, 1, 2, 7);
    fire_case(1, 2, FireBoth, 2, 3, 6);
    fire_case(0, 2, FireBoth, 2, 3, 6);
    fire_case(1, 3, FireBoth, 3, 2, 6);
    fire_case(1, 1, FireBlocked, 0, 3, 7);
    fire_case(1, 1, FreeShot, 0, 3, 7);
    fire_case(1, 1, Reload, 0, 3, 6);
    fire_case(1, 1, SwitchGun, 0, 3, 6);
    fire_case(1, 1, UnknownHand, 0, 3, 6);
    fire_case(1, 1, DoubleEvent, 0, 3, 6);
    knocked_down = 1;
    fire_case(1, -1, FireBoth, 0, 3, 7);
    fire_case(1, 0, FireBoth, 0, 3, 7);
    fire_case(1, 1, FireBoth, 1, 2, 7);
    // The existing fall still protects one arm as both features turn off.
    CHECK(config_menu_set(MENU_ENEMIES, 0) && config_menu_set(MENU_WEAPONS, 0));
    fire_case(0, 2, FireBoth, 2, 3, 6);
    CHECK(config_menu_set(MENU_WEAPONS, 1) && config_menu_set(MENU_ENEMIES, 1));
    fire_case(1, 3, FireBoth, 3, 2, 6);
    fire_case(1, 1, UnknownHand, 0, 3, 6);
    enemy_scene(4);
    *(float*)(actor + kHealthOff) = 0;
    fired = ticks = 0;
    character_tick_detour(actor, NULL, NULL);
    CHECK(!ticks && !fired);
    knocked_down = 0;
    firing_mask = 1;
    enemy_scene(9);
    gun_load_clip(arsenal, 0, 0);
    CHECK(gun_pause_reaction(actor, &aiming) && !aiming);
    enemy_scene(7);
    firing_mask = 0;
    CHECK(gun_pause_reaction(actor, &aiming) && !aiming);
    firing_mask = 1;
    CHECK(!gun_pause_reaction(actor, &aiming) && aiming);
    if (aiming)
        aiming->draw = .3f;
    CHECK(gun_pause_reaction(actor, &aiming) && !aiming);
    enemy_scene(3);
    g_gun_fire_ready = 0;
    CHECK(gun_pause_reaction(actor, &aiming) && !aiming);
    firing_mask = -1;
    CHECK(!gun_pause_reaction(actor, &aiming) && !aiming);
    g_knock_enabled = 0;
    g_character_tick = NULL;
    guns_clear();
    if (!failed)
        puts("weapon wounds, single-hand fire, aim and blocked-shot accounting test ok");
}

#include "door_game_test.inl"
#include "menu_live_test.inl"
#include "jump_game_test.inl"
#include "load_probe_test.inl"

int main(void) {
    wchar_t folder[MAX_PATH], ini[MAX_PATH];
    character_guard_test();
    CHECK(!config_weapon_physics());
    room_reload_test();
    pool_scene_test();
    corpse_shadow_test();
    boss_skin_test();
    scripted_bed_test();
    door_game_test();
    scene_test();
    doorway_mesh_test();
    prone_test();
    interrupted_dodge_test();
    if (!GetTempPathW(MAX_PATH, folder) || !GetTempFileNameW(folder, L"mrw", 0, ini))
        return 1;
    jump_game_test(ini);
    CHECK(WritePrivateProfileStringW(L"WeaponPhysics", L"Enabled", L"1", ini));
    config_load(ini);
    if (!config_weapon_physics()) {
        DeleteFileW(ini);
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
            CHECK(gun_switch(&owner, left, 0, &next));
            CHECK(next == id - 1 && flags[next] && !flags[id]);
            CHECK(game_weapon_id(actor) == next && gun_clip(arsenal, 0) == (left ? 3 : 7));
            CHECK(*(int*)pocket[id - 1] == 22);
            owner.id = id - 1;
            CHECK(gun_switch(&owner, 0, 0, &next) && !next && !flags[id - 1]);
            CHECK(gun_clip(arsenal, 0) == 0);
            item.id = id - 1;
            item.ammo = left ? 7 : 3;
            CHECK(gun_receive(&item, actor));
            CHECK(game_weapon_id(actor) == id - 1 && gun_clip(arsenal, 0) == item.ammo);
            CHECK(*(int*)pocket[item.id] == 22);
        }
    setup(10);
    flags[5] = 1;
    *(int*)pocket[5] = 6;
    owner.id = 10;
    CHECK(gun_switch(&owner, 0, 0, &next) && next == 5 && !flags[10] && flags[5]);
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
    landing_test();
    drop_test();
    explosive_disarm_test();
    wound_owner_test();
    CHECK(WritePrivateProfileStringW(L"EnemyReactions", L"Enabled", L"1", ini));
    config_load(ini);
    CHECK(config_enemy_reactions());
    scripted_driver_test();
    cab_weapon_test();
    death_drop_test();
    disarm_filter_test();
    disarm_weapons_test();
    boss_disarm_test();
    melee_fallback_test();
    melee_guard_test();
    chase_ammo_test();
    chase_test();
    door_shift_test();
    enemy_landing_test();
    hurt_animation_test();
    injury_test();
    reaction_fire_test();
    CHECK(DeleteFileW(ini));
    menu_live_test(ini);
    load_probe_test(folder, ini);
    DeleteFileW(ini);
    if (!failed)
        puts("weapon inventory and recovery test ok");
    return failed;
}
