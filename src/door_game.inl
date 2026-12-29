/* X_LevelRuntimeDynamicObject in Steam 1.05. Its constructor inserts
   {database mesh, instance} into the tree at 006F3381. The render path at
   006F37E0 rejects hidden instances, then composes the two matrices below
   into the render root. Read the same pair directly, so an offscreen leaf
   still moves. The engine owns all of this memory. */
#include "door.h"
#include "cab_shape.h"

enum {
    kDoorMap = 0x4B5BA0, kDoorNil = 0x4B5BDC,
    kDoorTable = 0x3D7B54, kDoorPlacedTable = 0x3D7AD4, kDoorDraw = 0x2F37E0,
    kDoorAcceptedLocal = 0x1C5, kDoorAcceptedFrame = 0x1F5,
    kDoorLocal = 0x289, kDoorFrame = 0x2B9, kDoorDescription = 0x46F,
    kDoorName = 0x477, kDoorHidden = 0x4A8, kDoorCollisions = 0x4AE,
    kDoorRender = 0x4B0, kDoorAnimations = 0x4C4,
    kDoorInitial = 0x18, kDoorMesh = 0x94, kDoorFirst = 0x0C, kDoorEnd = 0x10,
    kDoorCandidates = 128, kDoorVertices = 4096
};

struct DoorLeaf {
    unsigned char *entry, *object, *description, *render;
    float center[3], half[3], across[3];
    int up, room;
    const PlatformMesh* platform;
    DoorBlock blocked;
    unsigned actorId;
    int pending;
};

static struct {
    unsigned char *root, *head;
    int size, leaves, sampled, platforms, reported;
    struct DoorLeaf leaf[kDoorCandidates];
    struct DoorLeaf cab[CAB_COUNT];
    const void* published[MAX_DOORS + MAX_PLATFORMS];
    /* Reject almost all static scene nodes with one table lookup. */
    unsigned char bucket[256];
} g_doors;

/* Keep mesh storage out of door_reset. Only the occupied slots are read. */
static PlatformMesh g_platformMesh[MAX_PLATFORMS];

/* The loader releases the DB vertex and face arrays after constructing
   the runtime objects. Keep dimensions and local geometry across room
   changes and reloads. Never reuse the old room, render or tree links. */
static struct {
    int count;
    struct {
        const void* description;
        const void* mesh;
        char name[128];
        float center[3], half[3], across[3];
        int up;
        const PlatformMesh* platform;
    } shape[kDoorCandidates];
} g_doorLoad;

static int character_place(const void* character, float out[12]);

static void door_reset(void) {
    memset(&g_doors, 0, sizeof g_doors);
}

static int door_identity(const struct DoorLeaf* d) {
    return rd_ptr(d->entry, 0x10) == d->object &&
        rd_ptr(d->entry, 0x0C) == d->description &&
        rd_ptr(d->object, 0) == g_base + kDoorTable &&
        rd_ptr(d->object, kPlacedOff) == g_base + kDoorPlacedTable &&
        rd_ptr(d->object, kDoorDescription) == d->description &&
        rd_ptr(d->object, kDoorRender) == d->render;
}

#include "platform_mesh.inl"

/* Elevators have walls, thresholds and sometimes an opening in the floor.
   Never substitute the volume of a car for its actual floor. The small
   invisible lifts used by mercenaries are solid boxes with eight corners. */
static int platform_shape(struct DoorLeaf* d, const float point[][3], int count,
                          const float lo[3], const float hi[3], const float size[3]) {
    PlatformMesh* shape;
    int i, j, corners = 0;
    if (g_doors.platforms >= MAX_PLATFORMS ||
        (size[0] >= .40f) + (size[1] >= .40f) + (size[2] >= .40f) < 2 ||
        size[0] > 24 || size[2] > 24 || size[1] > 24)
        return 0;
    shape = g_platformMesh + g_doors.platforms;
    shape->count = 0;
    for (i = 0; i < count; ++i) {
        int corner = 0;
        for (j = 0; j < 3; ++j) {
            if (fabsf(point[i][j] - hi[j]) < .001f)
                corner |= 1 << j;
            else if (fabsf(point[i][j] - lo[j]) > .001f)
                break;
        }
        if (j != 3)
            break;
        corners |= 1 << corner;
    }
    if (i != count || corners != 255 || size[1] < .025f) {
        if (!platform_triangles(d, point, count, shape))
            return 0;
        for (i = 0; i < shape->count; ++i)
            for (j = 0; j < 9; ++j)
                shape->triangle[i][j] -= d->center[j % 3];
    }
    for (j = 0; j < 3; ++j)
        d->half[j] = fmaxf(.0125f, size[j] * .5f);
    d->platform = shape;
    ++shape->revision;
    d->room = -1;
    ++g_doors.platforms;
    return 1;
}

/* Doors and platforms share the live object registry, never the rule
   that a door can interrupt an approaching enemy. Match the final name
   so a lift's switches, ropes and animation helpers stay out of the pool. */
static int platform_candidate(const char* name, const char* part) {
    static const char* const types[] = {
        "lift", "d_lift", "scenic_lift_", "elevator", "ramp", "floor_hatch", "floor_grill",
        "d_steel", "steel", "cart", "moving_box", "platform"
    };
    int i;
    for (i = 0; i < sizeof types / sizeof types[0]; ++i) {
        size_t n = strlen(types[i]);
        const char* after;
        if (strncmp(part, types[i], n))
            continue;
        after = part + n;
        while (*after >= '0' && *after <= '9')
            ++after;
        if (!*after || !strcmp(after, ".do"))
            return 1;
    }
    return (!_strnicmp(name, "::towerstairs::", 15) && !strncmp(part, "hatch", 5)) ||
        (!_strnicmp(name, "::16_bridge::", 13) && !strncmp(part, "bridge0", 7)) ||
        (!_strnicmp(name, "::16_trap::", 11) && !strncmp(part, "trolley", 7)) ||
        (!_strnicmp(name, "::bomb_room::", 13) && !strncmp(part, "door0", 5)) ||
        (!_strnicmp(name, "::hall01::", 10) &&
            (!strncmp(part, "d_block01", 9) || !strncmp(part, "d_block02", 9)));
}

/* The DB mesh has a vector of local positions (005F2BA0, 005F2BC0).
   Many leaves are authored away from the origin. Keep their local center
   so the box sweeps the same arc as the leaf instead of spinning in place. */
static int door_shape(struct DoorLeaf* d) {
    static float point[kDoorVertices][3];
    unsigned char* mesh = rd_ptr(d->description, kDoorMesh);
    unsigned char *first = rd_ptr(mesh, kDoorFirst), *end = rd_ptr(mesh, kDoorEnd);
    size_t bytes = (size_t)end - (size_t)first;
    float lo[3] = {1e5f,1e5f,1e5f}, hi[3] = {-1e5f,-1e5f,-1e5f}, size[3];
    float place[12];
    char name[128], *part;
    int i, j, x, y, z, count, named, tall, platform, animations = 0;
    if (!first || !end || bytes < 4 * sizeof *point || bytes > sizeof point || bytes % sizeof *point)
        return 0;
    read_text((const char*)rd_ptr(d->object, kDoorName), name, sizeof name);
    part = strrchr(name, ':');
    part = part ? part + 1 : name;
    for (i = 0; part[i]; ++i)
        if (part[i] >= 'A' && part[i] <= 'Z')
            part[i] += 'a' - 'A';
    /* A script volume can share a doorway's name and dimensions. */
    if (strstr(part, "trigger") || strstr(part, "detect_") || strstr(part, "painting"))
        return 0;
    named = strstr(part, "door") || strstr(part, "gate") || strstr(part, "hatch") || strstr(part, "ovi");
    platform = platform_candidate(name, part);
    /* Some levels name a sliding leaf after its room. Only admit an
       unlabelled panel if it actually has animations and door proportions. */
    if (!named && !platform && (!rd(d->object + kDoorAnimations, &animations, 4) || animations < 1 ||
        animations > 256 || strstr(part, "window") || strstr(part, "glass")))
        return 0;
    if (!rd(first, point, bytes))
        return 0;
    count = (int)(bytes / sizeof *point);
    for (i = 0; i < count; ++i)
        for (j = 0; j < 3; ++j) {
            float v = point[i][j];
            if (!(v > -1e5f && v < 1e5f))
                return 0;
            if (v < lo[j]) lo[j] = v;
            if (v > hi[j]) hi[j] = v;
        }
    for (j = 0; j < 3; ++j) {
        size[j] = hi[j] - lo[j];
        d->center[j] = 0.5f * (hi[j] + lo[j]);
    }
    if (platform && platform_shape(d, point, count, lo, hi, size))
        return 1;
    /* Port doors use Z for height. Read the original placement (005E81DD)
       before the first animation update, while the live transforms can
       still be identity. Only the axis is cached, never the pose. */
    if (!rd(d->description + kDoorInitial, place, sizeof place) || !matrix_ok(place)) {
        float local[12], frame[12];
        if (!rd(d->object + kDoorLocal, local, 48) || !rd(d->object + kDoorFrame, frame, 48) ||
            !matrix_ok(local) || !matrix_ok(frame))
            return 0;
        rooms_compose(frame, local, place);
    }
    y = fabsf(place[1]) > fabsf(place[4]) ? 0 : 1;
    if (fabsf(place[7]) > fabsf(place[3*y+1])) y = 2;
    if (fabsf(place[3*y+1]) < 0.95f || size[y] < (named ? 1.35f : 1.8f) ||
        size[y] > (named ? 5.5f : 3.2f))
        return 0;
    d->up = y;
    x = (y + 1) % 3;
    z = (y + 2) % 3;
    if (size[x] < size[z]) {
        int t = x;
        x = z;
        z = t;
    }
    memset(d->across, 0, sizeof d->across);
    d->across[x] = 1;
    tall = named && size[y] >= 2.4f;
    if (named && (size[z] > .30f || (tall && size[x] < .495f && size[z] > .20f))) {
        /* A few meshes bake the yaw into the vertices. Use the dominant
           horizontal direction only if it yields a thinner box. */
        float xx = 0, xz = 0, zz = 0, angle, c, s;
        float w0 = 1e5f, w1 = -1e5f, t0 = 1e5f, t1 = -1e5f;
        for (i = 0; i < count; ++i) {
            float a = point[i][x] - d->center[x], b = point[i][z] - d->center[z];
            xx += a*a;
            xz += a*b;
            zz += b*b;
        }
        angle = 0.5f * atan2f(2*xz, xx - zz);
        c = cosf(angle);
        s = sinf(angle);
        for (i = 0; i < count; ++i) {
            float w = c*point[i][x] + s*point[i][z], t = c*point[i][z] - s*point[i][x];
            w0 = fminf(w0, w);
            w1 = fmaxf(w1, w);
            t0 = fminf(t0, t);
            t1 = fmaxf(t1, t);
        }
        if (t1 - t0 < size[z]) {
            size[x] = w1 - w0;
            size[z] = t1 - t0;
            d->center[x] = 0.5f * (c*(w1 + w0) - s*(t1 + t0));
            d->center[z] = 0.5f * (s*(w1 + w0) + c*(t1 + t0));
            d->across[x] = c;
            d->across[z] = s;
        }
    }
    /* Tall double doors have individual 0.5 m leaves. The foundry gates
       span 6 m. Keep the tighter bounds for short or unnamed panels. */
    if (size[x] < (tall ? .495f : .55f) || size[x] > (tall ? 6.05f : named ? 5.5f : 1.65f) ||
        size[z] > (named ? 0.55f : 0.23f) || (!named && size[z] < 0.02f))
        return 0;
    d->half[0] = 0.5f * size[x];
    d->half[1] = 0.5f * size[y];
    d->half[2] = fmaxf(0.035f, 0.5f * size[z]);
    d->room = -1;
    return 1;
}

/* Match the carrier itself. Its lift, stop triggers and moving load have
   the same prefix but their local poses are relative to the carrier. */
static int cab_carrier(const struct DoorLeaf* d) {
    const char* name = (const char*)rd_ptr(d->object, kDoorName);
    __try {
        if (name && name[0] == ':' && name[1] == ':') {
            if (!_stricmp(name, "::10_Containers1::truck01.DO") || !_stricmp(name, "::10_Containers1::truck01"))
                return 1;
            if (!_stricmp(name, "::11_Containers2::truck01.DO") || !_stricmp(name, "::11_Containers2::truck01"))
                return 2;
            if (!_stricmp(name, "::cr::ride.DO") || !_stricmp(name, "::cr::ride"))
                return CAB_RIDE;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

static int door_bind(struct DoorLeaf* d) {
    int i;
    if (!g_doorLoad.count)
        return door_shape(d);
    for (i = 0; i < g_doorLoad.count; ++i) {
        char name[128];
        if (d->description != g_doorLoad.shape[i].description ||
            rd_ptr(d->description, kDoorMesh) != g_doorLoad.shape[i].mesh)
            continue;
        read_text((const char*)rd_ptr(d->object, kDoorName), name, sizeof name);
        if (!name[0] || strcmp(name, g_doorLoad.shape[i].name))
            continue;
        memcpy(d->half, g_doorLoad.shape[i].half, sizeof d->half);
        memcpy(d->center, g_doorLoad.shape[i].center, sizeof d->center);
        memcpy(d->across, g_doorLoad.shape[i].across, sizeof d->across);
        d->up = g_doorLoad.shape[i].up;
        d->platform = g_doorLoad.shape[i].platform;
        if (d->platform)
            ++g_doors.platforms;
        d->room = -1;
        return 1;
    }
    return 0;
}

/* Walk the bounded tree once on level load or when its membership changes.
   Never decode a mesh per actor, per solver step or per draw call. */
static void door_index(unsigned char* head, unsigned char* root, int count) {
    unsigned char* nil = rd_ptr(g_base, kDoorNil);
    unsigned char* stack[32];
    int top = 0, visited = 0;
    g_doors.root = root;
    g_doors.head = head;
    g_doors.size = count;
    g_doors.reported = 0;
    g_doors.leaves = 0;
    g_doors.platforms = 0;
    memset(g_doors.cab, 0, sizeof g_doors.cab);
    if (!nil || root == head || root == nil)
        return;
    stack[top++] = root;
    while (top && visited < count) {
        struct DoorLeaf candidate = {0};
        unsigned char* node = stack[--top];
        int i, driver;
        ++visited;
        for (i = 0; i <= 8; i += 8) {
            unsigned char* child = rd_ptr(node, i);
            if (child && child != nil && child != node && child != head && top < 32 &&
                rd_ptr(child, 4) == node)
                stack[top++] = child;
        }
        candidate.entry = node;
        candidate.object = rd_ptr(node, 0x10);
        candidate.description = rd_ptr(node, 0x0C);
        candidate.render = rd_ptr(candidate.object, kDoorRender);
        if (!candidate.object || !candidate.description || !candidate.render || !door_identity(&candidate))
            continue;
        driver = cab_carrier(&candidate);
        if (driver)
            g_doors.cab[driver - 1] = candidate;
        else if (g_doors.leaves < kDoorCandidates && door_bind(&candidate))
            g_doors.leaf[g_doors.leaves++] = candidate;
    }
    if (top || visited != count) {
        /* Incomplete registry. Leave the original level geometry in place. */
        g_doors.leaves = 0;
        memset(g_doors.cab, 0, sizeof g_doors.cab);
        return;
    }
    game_log("door index %d panels from %d dynamic objects, limit %d, platforms %d",
        g_doors.leaves, visited, MAX_DOORS, g_doors.platforms);
    if (g_doors.cab[0].object || g_doors.cab[1].object || g_doors.cab[CAB_RIDE - 1].object)
        game_log("cab carriers %p %p deck %p", g_doors.cab[0].object, g_doors.cab[1].object,
            g_doors.cab[CAB_RIDE - 1].object);
}

static int door_transform(struct DoorLeaf* d, int localOff, int frameOff, float m[12]) {
    unsigned char *room, hidden;
    float local[12], frame[12], place[12];
    int i;
    if (!door_identity(d) || !rd(d->object + kDoorHidden, &hidden, 1) || hidden)
        return 0;
    room = rd_ptr(d->object, kRoomOff);
    if (!room)
        return 0;
    if (d->room < 0 || d->room >= g_rooms.count || g_rooms.room[d->room] != room) {
        for (i = 0; i < g_rooms.count && g_rooms.room[i] != room; ++i) {}
        if (i == g_rooms.count)
            return 0;
        d->room = i;
    }
    if (!rd(d->object + localOff, local, 48) || !rd(d->object + frameOff, frame, 48) ||
        !matrix_ok(local) || !matrix_ok(frame))
        return 0;
    rooms_compose(frame, local, place);
    rooms_compose(g_rooms.frame[d->room], place, m);
    return 1;
}

static int door_pose(struct DoorLeaf* d, float m[12]) {
    return door_transform(d, kDoorLocal, kDoorFrame, m);
}

static int door_upright(float m[12]) {
    /* Keep a proper orthonormal rotation, even when the game interpolates
       two keyframes. Do not feed a skewed basis to Jolt. */
    float l = m[0] * m[0] + m[2] * m[2];
    if (!(l > 0.90f && l < 1.10f))
        return 0;
    l = 1.0f / sqrtf(l);
    m[0] *= l;
    m[2] *= l;
    m[4] = 1;
    m[1] = m[3] = m[5] = m[7] = 0;
    m[6] = -m[2];
    m[8] = m[0];
    return 1;
}

static int door_panel(const struct DoorLeaf* d, float m[12]) {
    if (fabsf(m[3*d->up+1]) < 0.95f)
        return 0;
    rooms_point(m, d->center, m + 9);
    rooms_direction(m, d->across, m);
    return matrix_ok(m) && door_upright(m);
}

static int door_sample(struct DoorLeaf* d, DoorSample* sample) {
    float* m = sample->world;
    if (!door_pose(d, m))
        return 0;
    if (d->platform) {
        rooms_point(m, d->center, m + 9);
        /* DO_EnableCollisions writes this flag at 006F43F0. A lift can
           stop mid-descent and cease to be solid when its rider dies. */
        unsigned char enabled;
        if (!rd(d->object + kDoorCollisions, &enabled, 1) || enabled != 1 || !matrix_ok(m))
            return 0;
    } else if (!door_panel(d, m))
        return 0;
    sample->key = d->object;
    sample->platform = d->platform;
    sample->blocked = NULL;
    memcpy(sample->half, d->half, sizeof sample->half);
    return 1;
}

static int door_registry(void) {
    unsigned char *head, *root;
    int size;
    if (!g_base || rd_ptr(g_base, kDoorPlacedTable + 12) != g_base + kDoorDraw) {
        g_doors.root = NULL;
        return 0;
    }
    head = rd_ptr(g_base, kDoorMap + 4);
    root = rd_ptr(head, 4);
    if (!head || !root || !rd(g_base + kDoorMap + 12, &size, 4) || size < 1 || size > 4096) {
        g_doors.root = NULL;
        return 0;
    }
    if (root != g_doors.root || head != g_doors.head || size != g_doors.size)
        door_index(head, root, size);
    return 1;
}

/* At 00494E8B the entire runtime tree exists, including parent transforms.
   The room graph is built independently on the first camera update. */
static void door_capture(void) {
    int i;
    door_reset();
    g_doorLoad.count = 0;
    if (!door_registry())
        return;
    for (i = 0; i < g_doors.leaves; ++i) {
        const struct DoorLeaf* d = g_doors.leaf + i;
        g_doorLoad.shape[i].description = d->description;
        g_doorLoad.shape[i].mesh = rd_ptr(d->description, kDoorMesh);
        read_text((const char*)rd_ptr(d->object, kDoorName), g_doorLoad.shape[i].name,
                  sizeof g_doorLoad.shape[i].name);
        memcpy(g_doorLoad.shape[i].center, d->center, sizeof d->center);
        memcpy(g_doorLoad.shape[i].half, d->half, sizeof d->half);
        memcpy(g_doorLoad.shape[i].across, d->across, sizeof d->across);
        g_doorLoad.shape[i].up = d->up;
        g_doorLoad.shape[i].platform = d->platform;
    }
    g_doorLoad.count = g_doors.leaves;
    game_log("level geometry saved: doors %d platforms %d", g_doors.leaves - g_doors.platforms, g_doors.platforms);
}

static ThisFn g_release_geometry;
static void __fastcall release_geometry_detour(void* level, void* edx) {
    /* The destructor calls this routine too. Only the successful load
       owns a new set of shapes. Always let the game release its buffers. */
    if (_ReturnAddress() == g_base + 0x94E90)
        door_capture();
    g_release_geometry(level, edx);
}

static int install_door_capture(void) {
    static const unsigned char load[] = {0x8B,0x45,0xEC,0x8B,0x48,0x10,0xE8,0xB0,0x28,0x12,0x00,0x8D,0x4D,0xE0};
    static const unsigned char release[] = {0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0x50,0x82,0x7A,0,0x50};
    return find_sig(0x94E85, load, sizeof load) &&
        install_hook(find_sig(0x1B7740, release, sizeof release),
                     (void*)release_geometry_detour, (void**)&g_release_geometry);
}

/* 006F4500 returns the character that prevented the attempted step.
   The normal event handler can invert the animation, then 006E2680
   restores both matrices before the next camera tick. Copy just this
   pair here. Character and physics updates stay outside script dispatch. */
static void door_rejected(void* object, void* actor) {
    int i;
    if (!actor || actor == g_player)
        return;
    for (i = 0; i < g_doors.leaves; ++i) {
        struct DoorLeaf* d = g_doors.leaf + i;
        DoorBlock hit;
        unsigned id;
        if (object != d->object || d->platform || d->pending)
            continue;
        if (!rd((unsigned char*)actor + kIdOff, &id, sizeof id) ||
            !door_transform(d, kDoorAcceptedLocal, kDoorAcceptedFrame, hit.accepted) ||
            !door_pose(d, hit.attempted) ||
            !door_panel(d, hit.accepted) || !door_panel(d, hit.attempted))
            return;
        hit.actor = actor;
        d->blocked = hit;
        d->actorId = id;
        d->pending = 1;
        return;
    }
}

typedef void (__fastcall *DoorRejectFn)(void*, void*, void*);
static DoorRejectFn g_door_reject;
static void __fastcall door_reject_detour(void* object, void* edx, void* actor) {
    door_rejected(object, actor);
    g_door_reject(object, edx, actor);
}

static int install_door_reject(void) {
    static const unsigned char sig[] = {
        0x8B,0x44,0x24,0x04,0x56,0x50,0x8B,0xF1,0x6A,0x00,0xE8,0x41,0xCE,0xFE,0xFF,0x50,0x68,0x38,0x5C,0x8B,0x00,0x8B,0xCE
    };
    return install_hook(find_sig(0x2F4820, sig, sizeof sig), (void*)door_reject_detour, (void**)&g_door_reject);
}

int game_cab(void* actor, CabSample* out) {
    /* From the second truck's mesh axes into the first one's Z-up mesh.
       Both campaign animations only translate the vehicle in its room. */
    static const float zUp[12] = {0,1,0, 0,0,1, 1,0,0, -2.50897455f,0,1.25f};
    int driver = scripted_driver(actor);
    struct DoorLeaf* cab;
    float* m;
    if (!driver)
        return 0;
    if (!out || driver < 1 || driver > CAB_COUNT || !g_rooms.count || !door_registry())
        return -1;
    cab = &g_doors.cab[driver - 1];
    m = out->world;
    if (!cab->object || !door_pose(cab, m) || cab_carrier(cab) != driver)
        return -1;
    if (driver == 1)
        rooms_compose(m, zUp, m);
    rooms_point(m, kCabFeet[driver - 1], m + 9);
    if (!matrix_ok(m) || fabsf(m[4] - 1) > .05f || fabsf(m[1]) > .05f || fabsf(m[7]) > .05f ||
        fabsf(m[6] + m[2]) > .05f || fabsf(m[8] - m[0]) > .05f || !door_upright(m))
        return -1;
    out->key = cab->object;
    cab_shape(driver, out);
    return 1;
}

static int door_samples(DoorSample* out, int capacity, int physics) {
    int n = 0, i, nearPlayer = 0, disabled = 0;
    float player[12], distance[MAX_DOORS];
    g_doors.sampled = 1;
    memset(g_doors.bucket, 0, sizeof g_doors.bucket);
    if (!out || capacity < 1 || !g_rooms.count || !door_registry())
        return 0;
    if (capacity > MAX_DOORS)
        capacity = MAX_DOORS;
    if (g_doors.leaves > capacity)
        nearPlayer = g_player && character_place(g_player, player);
    for (i = 0; i < g_doors.leaves; ++i) {
        struct DoorLeaf* leaf = g_doors.leaf + i;
        DoorSample sample;
        int blocked = physics && leaf->pending;
        int slot = n;
        float d = 0;
        if (physics)
            leaf->pending = 0;
        if (!door_sample(leaf, &sample)) {
            /* A visible platform with collision disabled by script must
               not reappear as static triangles in the next level scan. */
            if (leaf->platform && door_identity(leaf))
                g_doors.published[MAX_DOORS + disabled++] = leaf->render;
            continue;
        }
        if (blocked) {
            unsigned id;
            if (leaf->blocked.actor != g_player &&
                rd((unsigned char*)leaf->blocked.actor + kIdOff, &id, sizeof id) && id == leaf->actorId)
                sample.blocked = &leaf->blocked;
        }
        if (nearPlayer) {
            float dx = sample.world[9] - player[9], dy = sample.world[10] - player[10];
            float dz = sample.world[11] - player[11];
            d = dx*dx + dy*dy + dz*dz;
        }
        if (n == capacity) {
            int j;
            if (!nearPlayer)
                break;
            slot = 0;
            for (j = 1; j < n; ++j)
                if (distance[j] > distance[slot])
                    slot = j;
            if (d >= distance[slot])
                continue;
        } else
            ++n;
        distance[slot] = d;
        out[slot] = sample;
        g_doors.published[slot] = leaf->render;
    }
    for (i = 0; i < n + disabled; ++i) {
        int index = i < n ? i : MAX_DOORS + i - n;
        size_t h = ((size_t)g_doors.published[index] >> 4) & 255;
        while (g_doors.bucket[h])
            h = (h + 1) & 255;
        g_doors.bucket[h] = (unsigned char)(index + 1);
    }
    if (!g_doors.reported && g_doors.leaves) {
        game_log("door poses %d of %d panels, %d rooms", n, g_doors.leaves, g_rooms.count);
        g_doors.reported = 1;
    }
    return n;
}

int game_doors(DoorSample* out, int capacity) {
    return door_samples(out, capacity, 1);
}

/* Keep the static mesh for every object the moving-body pool did not
   receive. A spawn can request triangles before the first physics tick. */
static int door_dynamic(const void* object) {
    size_t h = ((size_t)object >> 4) & 255;
    if (!g_doors.sampled) {
        static DoorSample first[MAX_DOORS];
        door_samples(first, MAX_DOORS, 0);
    }
    while (g_doors.bucket[h]) {
        if (g_doors.published[g_doors.bucket[h] - 1] == object)
            return 1;
        h = (h + 1) & 255;
    }
    return 0;
}
