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
    kDoorLocal = 0x289, kDoorFrame = 0x2B9, kDoorDescription = 0x46F,
    kDoorName = 0x477, kDoorHidden = 0x4A8, kDoorRender = 0x4B0, kDoorAnimations = 0x4C4,
    kDoorMesh = 0x94, kDoorFirst = 0x0C, kDoorEnd = 0x10,
    kDoorCandidates = 128, kDoorVertices = 4096
};

struct DoorLeaf {
    unsigned char *entry, *object, *description, *render;
    float center[3], half[3], across[3];
    int up, room;
};

static struct {
    unsigned char *root, *head;
    int size, leaves, sampled;
    struct DoorLeaf leaf[kDoorCandidates];
    struct DoorLeaf cab[2];
    const void* published[MAX_DOORS];
    /* Reject almost all static scene nodes with one table lookup. */
    unsigned char bucket[256];
} g_doors;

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

/* The DB mesh has a vector of local positions (005F2BA0, 005F2BC0).
   Many leaves are authored away from the origin. Keep their local center
   so the box sweeps the same arc as the leaf instead of spinning in place. */
static int door_shape(struct DoorLeaf* d) {
    static float point[kDoorVertices][3];
    unsigned char* mesh = rd_ptr(d->description, kDoorMesh);
    unsigned char *first = rd_ptr(mesh, kDoorFirst), *end = rd_ptr(mesh, kDoorEnd);
    size_t bytes = (size_t)end - (size_t)first;
    float lo[3] = {1e5f,1e5f,1e5f}, hi[3] = {-1e5f,-1e5f,-1e5f}, size[3];
    float local[12], frame[12], place[12];
    char name[128], *part;
    int i, j, x, y, z, count, named, animations = 0;
    if (!first || !end || bytes < 4 * sizeof *point || bytes > sizeof point || bytes % sizeof *point)
        return 0;
    read_text((const char*)rd_ptr(d->object, kDoorName), name, sizeof name);
    part = strrchr(name, ':');
    part = part ? part + 1 : name;
    for (i = 0; part[i]; ++i)
        if (part[i] >= 'A' && part[i] <= 'Z')
            part[i] += 'a' - 'A';
    named = strstr(part, "door") || strstr(part, "gate") || strstr(part, "hatch") || strstr(part, "ovi");
    /* Some levels name a sliding leaf after its room. Only admit an
       unlabelled panel if it actually has animations and door proportions. */
    if (!named && (!rd(d->object + kDoorAnimations, &animations, 4) || animations < 1 ||
        animations > 256 || strstr(part, "window") || strstr(part, "glass")))
        return 0;
    if (!rd(d->object + kDoorLocal, local, 48) || !rd(d->object + kDoorFrame, frame, 48) ||
        !matrix_ok(local) || !matrix_ok(frame) || !rd(first, point, bytes))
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
    /* Prologue doors use Z for height. Some subway doors use negative Y.
       Identify the vertical axis after the game's placement, then fit the
       leaf in the remaining plane. */
    rooms_compose(frame, local, place);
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
    if (named && size[z] > 0.30f) {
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
    if (size[x] < 0.55f || size[x] > (named ? 5.5f : 1.65f) ||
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
        if (name && name[0] == ':' && name[1] == ':' && name[2] == '1') {
            if (!_stricmp(name, "::10_Containers1::truck01.DO") || !_stricmp(name, "::10_Containers1::truck01"))
                return 1;
            if (!_stricmp(name, "::11_Containers2::truck01.DO") || !_stricmp(name, "::11_Containers2::truck01"))
                return 2;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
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
    g_doors.leaves = 0;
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
        else if (g_doors.leaves < kDoorCandidates && door_shape(&candidate))
            g_doors.leaf[g_doors.leaves++] = candidate;
    }
    if (top || visited != count) {
        /* Incomplete registry. Leave the original level geometry in place. */
        g_doors.leaves = 0;
        memset(g_doors.cab, 0, sizeof g_doors.cab);
        return;
    }
    game_log("door index %d panels from %d dynamic objects, limit %d",
        g_doors.leaves, visited, MAX_DOORS);
    if (g_doors.cab[0].object || g_doors.cab[1].object)
        game_log("cab carriers %p %p", g_doors.cab[0].object, g_doors.cab[1].object);
}

static int door_pose(struct DoorLeaf* d, float m[12]) {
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
    if (!rd(d->object + kDoorLocal, local, 48) || !rd(d->object + kDoorFrame, frame, 48) ||
        !matrix_ok(local) || !matrix_ok(frame))
        return 0;
    rooms_compose(frame, local, place);
    rooms_compose(g_rooms.frame[d->room], place, m);
    return 1;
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

static int door_sample(struct DoorLeaf* d, DoorSample* sample) {
    float* m = sample->world;
    if (!door_pose(d, m) || fabsf(m[3*d->up+1]) < 0.95f)
        return 0;
    rooms_point(m, d->center, m + 9);
    rooms_direction(m, d->across, m);
    if (!matrix_ok(m) || !door_upright(m))
        return 0;
    sample->key = d->object;
    memcpy(sample->half, d->half, sizeof sample->half);
    return 1;
}

static int door_registry(void) {
    unsigned char *head, *root;
    int size;
    if (!g_base || !g_rooms.count || rd_ptr(g_base, kDoorPlacedTable + 12) != g_base + kDoorDraw) {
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

int game_cab(void* actor, CabSample* out) {
    /* From the second truck's mesh axes into the first one's Z-up mesh.
       Both campaign animations only translate the vehicle in its room. */
    static const float zUp[12] = {0,1,0, 0,0,1, 1,0,0, -2.50897455f,0,1.25f};
    int driver = scripted_driver(actor);
    struct DoorLeaf* cab;
    float* m;
    if (!driver)
        return 0;
    if (!out || driver < 1 || driver > 2 || !door_registry())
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

int game_doors(DoorSample* out, int capacity) {
    int n = 0, i, nearPlayer = 0;
    float player[12], distance[MAX_DOORS];
    g_doors.sampled = 1;
    memset(g_doors.bucket, 0, sizeof g_doors.bucket);
    if (!out || capacity < 1 || !door_registry())
        return 0;
    if (capacity > MAX_DOORS)
        capacity = MAX_DOORS;
    if (g_doors.leaves > capacity)
        nearPlayer = g_player && character_place(g_player, player);
    for (i = 0; i < g_doors.leaves; ++i) {
        struct DoorLeaf* leaf = g_doors.leaf + i;
        DoorSample sample;
        int slot = n;
        float d = 0;
        if (!door_sample(leaf, &sample))
            continue;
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
    for (i = 0; i < n; ++i) {
        size_t h = ((size_t)g_doors.published[i] >> 4) & 255;
        while (g_doors.bucket[h])
            h = (h + 1) & 255;
        g_doors.bucket[h] = (unsigned char)(i + 1);
    }
    return n;
}

/* Keep the static mesh for every object the moving-body pool did not
   receive. A spawn can request triangles before the first physics tick. */
static int door_dynamic(const void* object) {
    size_t h = ((size_t)object >> 4) & 255;
    if (!g_doors.sampled) {
        static DoorSample first[MAX_DOORS];
        game_doors(first, MAX_DOORS);
    }
    while (g_doors.bucket[h]) {
        if (g_doors.published[g_doors.bucket[h] - 1] == object)
            return 1;
        h = (h + 1) & 255;
    }
    return 0;
}
