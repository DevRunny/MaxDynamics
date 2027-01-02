/* Runs the ragdoll and the push rules against a fake skeleton, without the
   game. Bone positions were measured in game (model space, origin between the
   feet: right is +x, up +y, forward +z); the bones are turned within themselves
   as the game's skeleton has them. */

#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <initializer_list>
#include <algorithm>
#include <vector>
#include "active.h"
#include "level_index.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "rise_file.h"

extern "C" {
#include "bones.h"
#include "wounds.h"
#include "door.h"
#include "cab_shape.h"
#include "config.h"
#include "dive.h"
#include "jump.h"
#include "knockdown.h"
#include "game.h"
#include "policy.h"
#include "portal.h"
#include "ragdoll.h"
#include "park.h"
#include "rooms.h"
#include "weapon.h"
}

namespace {

struct Node {
    const char* name;
    int parent;
    float pos[3];
    float local[12];
};

/* Parents come before children; node 0 is the skeleton object. */
Node g_template[] = {
    { "skeleton", -1, { 0, 0, 0 }, {} },
    { "Pelvis", 0, { 0.000f, 0.900f, 0.000f }, {} },
    { "UpLeg-L", 1, { -0.125f, 0.860f, -0.043f }, {} },
    { "LoLeg-L", 2, { -0.098f, 0.473f, 0.052f }, {} },
    { "Foot-L", 3, { -0.043f, 0.095f, -0.144f }, {} },
    { "Toe-L", 4, { -0.040f, 0.040f, 0.000f }, {} },
    { "UpLeg-R", 1, { 0.109f, 0.844f, -0.046f }, {} },
    { "LoLeg-R", 6, { 0.094f, 0.479f, 0.097f }, {} },
    { "Foot-R", 7, { 0.101f, 0.362f, -0.261f }, {} },
    { "Toe-R", 8, { 0.101f, 0.250f, -0.180f }, {} },
    { "Torso", 1, { -0.004f, 1.021f, -0.055f }, {} },
    { "UpArm-L", 10, { -0.248f, 1.402f, -0.027f }, {} },
    { "LoArm-L", 11, { -0.304f, 1.144f, -0.197f }, {} },
    { "Hand-L", 12, { -0.237f, 1.012f, 0.076f }, {} },
    { "UpArm-R", 10, { 0.215f, 1.408f, 0.011f }, {} },
    { "LoArm-R", 14, { 0.297f, 1.121f, -0.071f }, {} },
    { "Hand-R", 15, { 0.192f, 0.997f, 0.180f }, {} },
    { "Gun", 16, { 0.190f, 0.980f, 0.260f }, {} },
    { "Neck", 10, { -0.016f, 1.531f, 0.015f }, {} },
    { "Head", 18, { -0.019f, 1.573f, 0.041f }, {} },
};
const int kNodes = (int)(sizeof g_template / sizeof g_template[0]);

struct Actor {
    Node node[64];
    float top[12];
    bool alive_dead = true;   /* false once the game freed or revived it */
    bool target = true;
};

Actor g_actor[24];
struct TestCab {
    Actor* driver;
    CabSample sample;
    int scans, shifts, follows, reads;
};
TestCab g_cab;
/* The frame rate the scenes are played at; the first argument changes it. */
float g_fps = 60.0f;

int frames(float seconds) {
    return (int)(seconds * g_fps + 0.5f);
}
const float kFloor = -3.985f;
/* The fake level: a floor and, when set, a wall in front of the shot. The floor
   ends at g_edge_z, where the game shows nothing more. */
bool g_level_on;
float g_underside;    /* a surface facing down this far above the floor */
float g_sill;         /* the floor is missing from here on for 0.25 m, but for its underside */
float g_wall_z;
int (*g_profile_triangles)(void*, float*, int);
bool g_desk;
bool g_door_edge;
bool g_ledge;
bool g_platform;
float g_platformHeight = 1.55f;
float g_vanDoor;
float g_fallHP = 100, g_fallLoss;
int g_fallHits;
bool g_invincible;
bool g_bumper;
bool g_roofLip, g_holdLanding, g_heldLanding;
bool g_porch;
int g_handScans;
float g_scanHand[3];
// Contact triangles recorded during an oblique dive past a low object.
const float kLedge[][9] = {
    { -1.144f,-3.433f,-14.004f, -1.166f,-3.120f,-13.755f, -1.149f,-3.620f,-13.942f },
    { -1.242f,-3.683f,-12.884f, -1.149f,-3.620f,-13.942f, -1.166f,-3.120f,-13.755f },
    { -1.242f,-3.683f,-12.884f, -1.166f,-3.120f,-13.755f, -1.189f,-3.104f,-13.491f }
};
float g_edge_z = 60.0f;
float g_shelter_z;   /* a wall between a grenade and a corpse */
float g_followed[3]; /* where the game was told the body is */
int g_follows;
float g_body_lo, g_body_hi;  /* heights of the points sent with a new corpse */
int g_body_points;

void note_body(const float* body, int points) {
    g_body_points = points;
    g_body_lo = g_body_hi = body[1];
    for (int i = 1; i < points; i++) {
        g_body_lo = body[i * 3 + 1] < g_body_lo ? body[i * 3 + 1] : g_body_lo;
        g_body_hi = body[i * 3 + 1] > g_body_hi ? body[i * 3 + 1] : g_body_hi;
    }
}
float g_far_wall;    /* a wall behind the man, facing him */
int g_failures;
bool g_quiet;    /* the mod's own log is left out */
/* What the fake game tells the push rules. */
char g_player_object;
void* g_test_player = &g_player_object;
void* g_boss;
int g_weapon;
float g_eye[3], g_dir[3] = { 0, 0, -1 };
int g_blood, g_sprays, g_boneOnly;
float g_bloodAt[3];

void mul(const float a[12], const float b[12], float out[12]) {
    float r[12];
    for (int c = 0; c < 4; c++) {
        float w = c == 3 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; k++)
            r[c * 3 + k] = a[k] * b[c * 3] + a[3 + k] * b[c * 3 + 1] + a[6 + k] * b[c * 3 + 2] + a[9 + k] * w;
    }
    memcpy(out, r, sizeof r);
}

/* Inverse of a rotation (with mild scale) plus translation. */
void inverse(const float m[12], float out[12]) {
    float det = m[0] * (m[4] * m[8] - m[7] * m[5]) - m[3] * (m[1] * m[8] - m[7] * m[2])
        + m[6] * (m[1] * m[5] - m[4] * m[2]);
    float r[12];
    r[0] = (m[4] * m[8] - m[7] * m[5]) / det;
    r[1] = -(m[1] * m[8] - m[7] * m[2]) / det;
    r[2] = (m[1] * m[5] - m[4] * m[2]) / det;
    r[3] = -(m[3] * m[8] - m[6] * m[5]) / det;
    r[4] = (m[0] * m[8] - m[6] * m[2]) / det;
    r[5] = -(m[0] * m[5] - m[3] * m[2]) / det;
    r[6] = (m[3] * m[7] - m[6] * m[4]) / det;
    r[7] = -(m[0] * m[7] - m[6] * m[1]) / det;
    r[8] = (m[0] * m[4] - m[3] * m[1]) / det;
    for (int k = 0; k < 3; k++)
        r[9 + k] = -(r[k] * m[9] + r[3 + k] * m[10] + r[6 + k] * m[11]);
    memcpy(out, r, sizeof r);
}

/* Rotation from a quaternion built out of a counter, with a slight scale. */
void some_rotation(int seed, float m[12]) {
    float x = (float)sin(seed * 1.7 + 0.3), y = (float)sin(seed * 2.9 + 1.1);
    float z = (float)sin(seed * 4.3 + 2.0), w = (float)cos(seed * 0.9);
    float n = (float)sqrt(x * x + y * y + z * z + w * w);
    x /= n; y /= n; z /= n; w /= n;
    float r[9] = {
        1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
        2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
        2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)
    };
    for (int i = 0; i < 9; i++)
        m[i] = r[i] * (i < 3 ? 0.98f : 1.0f);
}

/* A small vector for building poses. */
struct V {
    float x, y, z;
};
V operator+(V a, V b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V operator-(V a, V b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V operator*(V a, float k) { return { a.x * k, a.y * k, a.z * k }; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
V unit(V a) {
    float n = (float)sqrt(dot(a, a));
    return n > 1.0e-6f ? a * (1.0f / n) : V{ 0, 1, 0 };
}
/* `b` without its part along the unit vector `a`, as a unit vector. */
V across(V a, V b) {
    V c = b - a * dot(a, b);
    if (dot(c, c) < 1.0e-6f)
        c = std::fabs(a.x) < 0.9f ? V{ 1, 0, 0 } - a * a.x : V{ 0, 0, 1 } - a * a.z;
    return unit(c);
}

/* The rotation which takes the bone's `local_a` to `a` and, as near as it can
   with that, `local_b` to `b`. */
void aim_bone(V local_a, V local_b, V a, V b, float m[12]) {
    V la = unit(local_a), lb = across(la, local_b), lc = cross(la, lb);
    V wa = unit(a), wb = across(wa, b), wc = cross(wa, wb);
    const V from[3] = { la, lb, lc }, to[3] = { wa, wb, wc };
    for (int column = 0; column < 3; column++) {
        V v = { 0, 0, 0 };
        for (int k = 0; k < 3; k++) {
            float share = column == 0 ? from[k].x : column == 1 ? from[k].y : from[k].z;
            v = v + to[k] * share;
        }
        m[column * 3] = v.x;
        m[column * 3 + 1] = v.y;
        m[column * 3 + 2] = v.z;
    }
}

V at_node(const float pos[][3], const char* name) {
    for (int i = 0; i < kNodes; i++)
        if (!strcmp(g_template[i].name, name))
            return { pos[i][0], pos[i][1], pos[i][2] };
    return { 0, 0, 0 };
}

/* Bone world matrices for joints at `pos`: the pose of the game's skeleton
   whose elbows and knees lie that way. */
void skeleton_world(const float pos[][3], float world[][12]) {
    auto p = [&](const char* name) { return at_node(pos, name); };
    V hips = (p("UpLeg-R") + p("UpLeg-L")) * 0.5f;
    V hips_up = unit(p("Torso") - hips);
    V hips_fwd = cross(across(hips_up, p("UpLeg-R") - p("UpLeg-L")), hips_up);
    V chest_up = unit(p("Head") - p("Torso"));
    V chest_fwd = cross(across(chest_up, p("UpArm-R") - p("UpArm-L")), chest_up);
    const V along_z = { 0, 0, 1 };
    for (int i = 0; i < kNodes; i++) {
        const char* name = g_template[i].name;
        float* m = world[i];
        some_rotation(i + 1, m);
        bool right = strstr(name, "-R") != nullptr;
        char side = right ? 'R' : 'L';
        char up[16], low[16], end[16];
        snprintf(up, sizeof up, "UpArm-%c", side);
        snprintf(low, sizeof low, "LoArm-%c", side);
        snprintf(end, sizeof end, "Hand-%c", side);
        V arm = p(low) - p(up), fore = p(end) - p(low);
        /* An elbow bends the forearm forward and in, a knee the shin back. */
        V elbow = cross(unit(arm), unit(fore));
        if (dot(elbow, elbow) < 0.01f)
            elbow = cross(unit(arm), chest_fwd + chest_up * 0.3f);
        snprintf(up, sizeof up, "UpLeg-%c", side);
        snprintf(low, sizeof low, "LoLeg-%c", side);
        snprintf(end, sizeof end, "Foot-%c", side);
        V thigh = p(low) - p(up), shin = p(end) - p(low);
        V knee = cross(unit(thigh), unit(shin));
        if (dot(knee, knee) < 0.01f)
            knee = cross(unit(thigh), hips_fwd * -1.0f);
        if (!strcmp(name, "Pelvis"))
            aim_bone({ 0, 0, -1 }, { 0, -1, 0 }, hips_up, hips_fwd, m);
        else if (!strcmp(name, "Torso") || !strcmp(name, "Head") || !strcmp(name, "Neck"))
            aim_bone({ 0, 0, -1 }, { 0, -1, 0 }, chest_up, chest_fwd, m);
        else if (!strncmp(name, "UpArm", 5))
            aim_bone(along_z, right ? V{ 0.91f, 0.392f, 0.135f } : V{ 0.919f, -0.379f, -0.11f }, arm, elbow, m);
        else if (!strncmp(name, "LoArm", 5))
            aim_bone(along_z, right ? V{ 0.976f, 0.212f, 0.043f } : V{ 0.958f, -0.284f, -0.039f }, fore, elbow, m);
        else if (!strncmp(name, "Hand", 4)) {
            snprintf(low, sizeof low, "LoArm-%c", side);
            snprintf(up, sizeof up, "UpArm-%c", side);
            V f = p(name) - p(low);
            aim_bone(along_z, right ? V{ 0.976f, 0.212f, 0.043f } : V{ -0.958f, 0.284f, 0.039f }, f, elbow, m);
        } else if (!strncmp(name, "UpLeg", 5))
            aim_bone(along_z, { -1, 0, 0 }, thigh, knee, m);
        else if (!strncmp(name, "LoLeg", 5))
            aim_bone(along_z, { -1, 0, 0 }, shin, knee, m);
        else if (!strncmp(name, "Foot", 4)) {
            char toe[16];
            snprintf(toe, sizeof toe, "Toe-%c", side);
            aim_bone({ 0, -0.857f, 0.515f }, { -1, 0, 0 }, p(toe) - p(name), knee, m);
        }
        for (int k = 0; k < 3; k++)
            m[k] *= 0.98f;
        memcpy(m + 9, pos[i], 12);
    }
}

void set_pose(Actor& a, const float world[][12]) {
    for (int i = 0; i < kNodes; i++) {
        a.node[i] = g_template[i];
        if (g_template[i].parent < 0) {
            memcpy(a.node[i].local, world[i], 48);
        } else {
            float inv[12];
            inverse(world[g_template[i].parent], inv);
            mul(inv, world[i], a.node[i].local);
        }
    }
    a.alive_dead = true;
}

void make_actor(Actor& a) {
    float pos[64][3], world[64][12];
    for (int i = 0; i < kNodes; i++)
        memcpy(pos[i], g_template[i].pos, 12);
    skeleton_world(pos, world);
    set_pose(a, world);
}

void world_of(Actor& a, int node, float out[12]) {
    memcpy(out, a.node[node].local, 48);
    for (int p = a.node[node].parent; p >= 0; p = a.node[p].parent)
        mul(a.node[p].local, out, out);
    mul(a.top, out, out);
}

int node_index(const char* name) {
    for (int i = 0; i < kNodes; i++)
        if (!strcmp(g_template[i].name, name))
            return i;
    return -1;
}

float dist(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return (float)sqrt(x * x + y * y + z * z);
}

void placement_at(float yaw, float x, float y, float z, float m[12]) {
    float c = (float)cos(yaw), s = (float)sin(yaw);
    float r[12] = { c, 0, -s, 0, 1, 0, s, 0, c, x, y, z };
    memcpy(m, r, sizeof r);
}

void check(bool ok, const char* what) {
    if (!ok) {
        printf("  FAIL: %s\n", what);
        g_failures++;
    }
}

} // namespace

extern "C" {

void game_log(const char* fmt, ...) {
    if (g_quiet)
        return;
    va_list ap;
    va_start(ap, fmt);
    printf("  ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

int game_skeleton(void* character, struct GameSkeleton* out) {
    Actor& a = *(Actor*)character;
    memset(out, 0, sizeof *out);
    out->top = a.top;
    out->count = kNodes;
    for (int i = 0; i < RAGDOLL_PARTS; i++)
        out->part[i] = node_index(kBoneName[i]);
    out->neck = node_index("Neck");
    out->toe[0] = node_index("Toe-R");
    out->toe[1] = node_index("Toe-L");
    for (int i = 0; i < kNodes; i++) {
        out->node[i] = &a.node[i];
        out->parent[i] = a.node[i].parent;
    }
    return 1;
}

int game_skeleton_alive(void* character, const struct GameSkeleton*) {
    return ((Actor*)character)->alive_dead;
}

int game_skeleton_matches(void* character, const struct GameSkeleton* skel) {
    return ((Actor*)character)->top == skel->top;
}

int game_is_dead(const void* character) {
    return ((const Actor*)character)->alive_dead;
}

static const void* hiddenBehindDoor;
static int dustHits;
static DWORD dustThread;
static void* dustOwner;
static float dustAt[3], dustUp[3];
void game_corpse_landed(void* character, const float at[3], const float normal[3]) {
    ++dustHits;
    dustThread = GetCurrentThreadId();
    dustOwner = character;
    memcpy(dustAt, at, sizeof dustAt);
    memcpy(dustUp, normal, sizeof dustUp);
}
static float g_shadowRay[3]{}, g_shadowCenter[3]{};
static void* g_shadowTop;
static int g_shadowCalls;
int game_shadow_ray(void* top, const float center[3], float ray[3]) {
    g_shadowTop = top;
    ++g_shadowCalls;
    memcpy(g_shadowCenter, center, sizeof g_shadowCenter);
    memcpy(ray, g_shadowRay, sizeof g_shadowRay);
    return ray[0] != 0 || ray[1] != 0 || ray[2] != 0;
}

int game_placement(const void* top, float out[12]) {
    if (top == hiddenBehindDoor)
        return 0;
    memcpy(out, top, 48);
    return 1;
}

int game_door_placement(const void* actor, float out[12]) {
    memcpy(out, static_cast<const Actor*>(actor)->top, 48);
    return 1;
}

void game_node_name(const void* node, char* out, int cap) {
    for (Actor& a : g_actor)
        for (int i = 0; i < kNodes; i++)
            if (node == &a.node[i]) {
                snprintf(out, cap, "%s", g_template[i].name);
                return;
            }
    out[0] = 0;
}

void game_read_local(const void* node, float m[12]) {
    memcpy(m, ((const Node*)node)->local, 48);
}

void game_write_local(void* node, const float m[12]) {
    for (Actor& a : g_actor) {
        if (node == a.top) {
            memcpy(a.top, m, 48);
            return;
        }
    }
    memcpy(((Node*)node)->local, m, 48);
}

void game_write_top(void* node, const float m[12]) {
    game_write_local(node, m);
}

void game_invalidate(void*) {}

int game_cab(void* actor, CabSample* out) {
    if (!actor || actor != g_cab.driver)
        return 0;
    ++g_cab.reads;
    if (!g_cab.sample.key)
        return -1;
    if (out)
        *out = g_cab.sample;
    return 1;
}

static DoorSample testDoor;
static int backgroundDoors;
int game_doors(DoorSample* out, int capacity) {
    if (backgroundDoors) {
        static int keys[MAX_DOORS];
        int n = (std::min)(capacity, backgroundDoors);
        for (int i = 0; i < n; ++i) {
            out[i].key = &keys[i];
            out[i].platform = nullptr;
            out[i].blocked = nullptr;
            out[i].playerPush = 0;
            out[i].half[0] = .58f;
            out[i].half[1] = 1.05f;
            out[i].half[2] = .04f;
            placement_at(0, 2.0f * (i % 12) - 12, kFloor + 1.05f, 12.0f + 3 * (i / 12), out[i].world);
        }
        return n;
    }
    if (!testDoor.key || capacity < 1)
        return 0;
    *out = testDoor;
    return 1;
}

/* Wound as the game does it: counter-clockwise when seen from inside. */
static int coverScans;
int game_cover_triangles(const float center[3], float reach, float* out, int capacity) {
    ++coverScans;
    return game_level_triangles(nullptr, nullptr, 0, center, reach, out, capacity);
}

int game_shot_owner(void* actor, unsigned owner) {
    return owner < std::size(g_actor) && actor == &g_actor[owner];
}

int game_level_triangles(void* character, const float* body, int points, const float*, float, float* out, int capacity) {
    if (character && character == g_cab.driver)
        ++g_cab.scans;
    if (g_profile_triangles)
        return g_profile_triangles(character, out, capacity);
    const float y = kFloor, w = g_wall_z ? g_wall_z : g_shelter_z, r = 60.0f, e = g_edge_z;
    const float tris[] = {
        -r, y, -r,  -r, y, e,  r, y, e,
        -r, y, -r,  r, y, e,  r, y, -r,
        /* the ceiling of the storey below */
        -r, y - 0.2f, -r,  r, y - 0.2f, r,  -r, y - 0.2f, r,
        -r, y - 0.2f, -r,  r, y - 0.2f, -r,  r, y - 0.2f, r,
        -r, y, w,  r, y, w,  r, y + 5, w,
        -r, y, w,  r, y + 5, w,  -r, y + 5, w,
    };
    if (!g_level_on)
        return 0;
    if (points == 5 && body) {
        ++g_handScans;
        memcpy(g_scanHand, body + 9, sizeof g_scanHand);
    }
    if (g_ledge) {
        memcpy(out, kLedge, sizeof kLedge);
        return 3;
    }
    if (points)
        note_body(body, points);
    memcpy(out, tris, sizeof tris);
    int count = w ? 6 : 4;
    if (g_porch) {
        float h = y + 1.0f;
        const float side[] = {
            -r,y,1.22f, r,y,1.22f, r,h,1.22f,
            -r,y,1.22f, r,h,1.22f, -r,h,1.22f,
            -r,h,-r, -r,h,1.22f, r,h,1.22f,
            -r,h,-r, r,h,1.22f, r,h,-r
        };
        memcpy(out + count * 9, side, sizeof side);
        count += 4;
    }
    if (g_platform) {
        float h = y + g_platformHeight;
        const float ledge[] = {
            -r,h,-r, -r,h,2.7f, r,h,2.7f,
            -r,h,-r, r,h,2.7f, r,h,-r,
            -r,y,2.7f, r,y,2.7f, r,h,2.7f,
            -r,y,2.7f, r,h,2.7f, -r,h,2.7f
        };
        memcpy(out + count * 9, ledge, sizeof ledge);
        count += 4;
        if (g_roofLip) {
            // A raised seam on the roof. The body clears it in flight,
            // but a standing player sliding flat across the roof cannot.
            const float edge = 2.64f, height = h + 0.16f;
            const float lip[] = {
                -r,h,edge, r,h,edge, r,height,edge,
                -r,h,edge, r,height,edge, -r,height,edge
            };
            memcpy(out + count * 9, lip, sizeof lip);
            count += 2;
        }
        if (g_bumper) {
            // A low obstacle alongside the landing. The pelvis can lie
            // next to it, but a full standing capsule needs more space.
            const float x = -0.30f, top = y + 0.62f;
            const float side[] = {
                x,y,3.2f, x,top,3.2f, x,top,8.0f,
                x,y,3.2f, x,top,8.0f, x,y,8.0f
            };
            memcpy(out + count * 9, side, sizeof side);
            count += 2;
        }
        if (g_vanDoor) {
            // The open rear door can catch a leg, but its edge is too
            // narrow to support a standing player.
            float z = g_vanDoor, rear = z + 0.10f, top = y + 2.6f, base = y + 0.45f;
            const float door[] = {
                -0.65f,base,z, 0.65f,top,z, 0.65f,base,z,
                -0.65f,base,z, -0.65f,top,z, 0.65f,top,z,
                -0.65f,top,z, -0.65f,top,rear, 0.65f,top,rear,
                -0.65f,top,z, 0.65f,top,rear, 0.65f,top,z,
                -0.65f,base,rear, 0.65f,base,rear, 0.65f,top,rear,
                -0.65f,base,rear, 0.65f,top,rear, -0.65f,top,rear
            };
            memcpy(out + count * 9, door, sizeof door);
            count += 6;
        }
    }
    if (g_desk) {
        const float desk[] = {
            -0.5f,y,w, 0.5f,y,w, 0.5f,y + 0.8f,w,
            -0.5f,y,w, 0.5f,y + 0.8f,w, -0.5f,y + 0.8f,w
        };
        memcpy(out + 36, desk, sizeof desk);
    }
    if (g_door_edge) {
        const float x = 0.33f;
        const float panel[] = {
            x,y,w,  x+1,y,w,  x+1,y+2,w,
            x,y,w,  x+1,y+2,w,  x,y+2,w
        };
        memcpy(out + 36, panel, sizeof panel);
    }
    if (g_far_wall) {
        const float f = g_far_wall;
        const float back[] = {
            -r, y, f,  r, y + 5, f,  r, y, f,
            -r, y, f,  -r, y + 5, f,  r, y + 5, f,
        };
        memcpy(out + count * 9, back, sizeof back);
        count += 2;
    }
    if (g_sill) {
        const float a = g_sill, b = g_sill + 0.25f;
        const float parts[] = {
            -r, y, -r,  -r, y, a,  r, y, a,
            -r, y, -r,  r, y, a,  r, y, -r,
            -r, y, b,  -r, y, e,  r, y, e,
            -r, y, b,  r, y, e,  r, y, b,
            -r, y, a,  r, y, b,  -r, y, b,
            -r, y, a,  r, y, a,  r, y, b,
        };
        memcpy(out, out + 2 * 9, (count - 2) * 9 * sizeof(float));
        count -= 2;
        memcpy(out + count * 9, parts, sizeof parts);
        count += 6;
    }
    if (g_underside) {
        const float u = y + g_underside;
        const float under[] = {
            -r, u, -r,  r, u, r,  -r, u, r,
            -r, u, -r,  r, u, -r,  r, u, r,
        };
        memcpy(out + count * 9, under, sizeof under);
        count += 2;
    }
    return count;
}

void game_follow(void* actor, const float at[3], float) {
    if (actor && actor == g_cab.driver)
        ++g_cab.follows;
    memcpy(g_followed, at, sizeof g_followed);
    g_follows++;
}

int game_knock_shift(void* actor, const float from[3], const float to[3]) {
    if (actor && actor == g_cab.driver)
        ++g_cab.shifts;
    Actor& a = *(Actor*)actor;
    if (g_holdLanding && to[1] < from[1]) {
        g_heldLanding = true;
        return 0;
    }
    // As in game.c only a verified lower landing changes the height.
    if (a.alive_dead || fabsf(a.top[9] - from[0]) > 0.02f || fabsf(a.top[11] - from[2]) > 0.02f)
        return 0;
    a.top[9] += to[0] - from[0];
    a.top[10] += to[1] - from[1];
    a.top[11] += to[2] - from[2];
    return 1;
}

int game_door_shift(void* actor, const float from[3], const float to[3]) {
    check(from[1] == to[1] && hypotf(to[0] - from[0], to[2] - from[2]) <= .25f,
          "the door shifts a controller in small level steps");
    return game_knock_shift(actor, from, to);
}

void game_fall_damage(void* actor, float fraction) {
    check(actor == game_player() && ragdoll_downed(actor), "fall damage only on a live player under physics");
    check(fabsf(((Actor*)actor)->top[10] - kFloor) < 0.05f, "land before applying fall damage");
    ++g_fallHits;
    g_fallLoss = fraction * 100;
    if (!g_invincible && (g_fallHP -= g_fallLoss) <= 0) {
        ragdoll_spawn(actor, 0);
        ((Actor*)actor)->alive_dead = true;
    }
}

int game_reactions_ready(void) { return config_enemy_reactions(); }

static float testEnemyRadius = .31f;
int game_knock_target(void* actor, float at[3], float* radius) {
    Actor& a = *(Actor*)actor;
    if (a.alive_dead || (!a.target && actor != game_player()))
        return 0;
    memcpy(at, a.top + 9, 12);
    at[1] += 0.975f;
    *radius = testEnemyRadius;
    return 1;
}

int game_engine_world(void* node, float m[12]) {
    for (Actor& a : g_actor) {
        if (node == a.top) {
            memcpy(m, a.top, sizeof a.top);
            return 1;
        }
        if (node >= (void*)a.node && node < (void*)(a.node + kNodes)) {
            world_of(a, (int)((Node*)node - a.node), m);
            return 1;
        }
    }
    return 0;
}

int game_cached_world(void* node, float m[12]) {
    return game_engine_world(node, m);
}

void* game_player(void) {
    return g_test_player;
}

int game_boss(void* actor) {
    return actor && actor == g_boss;
}

int game_weapon_id(const void*) {
    return g_weapon;
}

void game_corpse_blood(void* projectile, void* character, int part, const float hit[3], const float dir[3], int decal) {
    check(projectile && character && ragdoll_has(character), "blood belongs to a hit on an existing body");
    check(part < RAGDOLL_PARTS && dir, "a spray has an incoming direction and a valid part or fallback");
    ++g_sprays;
    if (!hit)
        ++g_boneOnly;
    if (decal)
        ++g_blood;
    if (hit)
        memcpy(g_bloodAt, hit, sizeof g_bloodAt);
}

static int g_barrel;
int game_blast_center(const void* source, float at[3]) {
    if (source != &g_barrel)
        return 0;
    at[0] = at[2] = 0;
    at[1] = kFloor + 0.06f;
    return 1;
}

int game_aim_ray(float eye[3], float dir[3]) {
    memcpy(eye, g_eye, 12);
    memcpy(dir, g_dir, 12);
    return 1;
}

int game_bone_point(void* character, const char* name, float out[3]) {
    int node = node_index(name);
    if (character == &g_barrel) {
        check(false, "an exploding object is never treated as a character");
        return 0;
    }
    if (character == &g_player_object || node < 0)
        return 0;
    float m[12];
    world_of(*(Actor*)character, node, m);
    memcpy(out, m + 9, 12);
    return 1;
}

} // extern "C"

namespace {

// Optional A/B check. Sample after timing each step so recording the
// displayed transforms and fire decisions does not enter the solver cost.
static bool profiling;
static unsigned poseChecksum;
static void record_frame(int count) {
    if (!profiling)
        return;
    auto add = [](const float* matrix) {
        for (int i = 0; i < 12; ++i) {
            unsigned bits;
            memcpy(&bits, matrix + i, sizeof bits);
            poseChecksum = (poseChecksum ^ bits) * 16777619u;
        }
    };
    for (int i = 0; i < count; ++i) {
        const Actor& actor = g_actor[i];
        add(actor.top);
        for (int n = 0; n < kNodes; ++n)
            add(actor.node[n].local);
        int fire = ragdoll_reaction_aim(&g_actor[i], nullptr);
        poseChecksum = (poseChecksum ^ unsigned(fire)) * 16777619u;
    }
}

void draw(int k, const float home[12]) {
    /* The renderer places the model again before every draw. */
    memcpy(g_actor[k].top, home, 48);
    ragdoll_place(g_actor[k].top, home);
}

/* Things the game hangs on a corpse ask for bones: they must get the drawn ones. */
void items(Actor& a) {
    const char* names[] = { "torso", "Head", "UpLeg-R", "LoLeg-L", "Gun", "Hand-L", "Hand-R" };
    float worst = 0.0f;
    for (const char* name : names) {
        float told[12], drawn[12], relative[12], back[12];
        float place[12];
        placement_at(1.1f, 3.0f, -2.0f, 7.0f, place);
        int node = -1;
        for (int i = 0; i < kNodes; i++)
            if (!_stricmp(g_template[i].name, name))
                node = i;
        check(node >= 0 && ragdoll_bone(&a, name, nullptr, told) == 1
            && ragdoll_bone(&a, name, place, relative) == 1, "a corpse answers for its bones");
        if (node < 0)
            continue;
        world_of(a, node, drawn);
        mul(place, relative, back);
        for (int j = 0; j < 12; j++) {
            float off = std::fabs(told[j] - drawn[j]);
            worst = off > worst ? off : worst;
            off = std::fabs(back[j] - drawn[j]);
            worst = off > worst ? off : worst;
        }
    }
    check(worst < 0.002f, "the bone answered is the bone drawn");
    float m[12];
    check(ragdoll_bone(&a, "NoSuchBone", nullptr, m) == 0, "no answer for an unknown bone");
    check(ragdoll_bone(&g_player_object, "Torso", nullptr, m) == 0, "no answer for the living");
}

void run(const char* title, float yaw, float origin_x, int part, const float velocity[3], bool second) {
    printf("%s\n", title);
    ragdoll_drop_all();
    float home[2][12];
    int actors = second ? 2 : 1;
    for (int k = 0; k < actors; k++) {
        make_actor(g_actor[k]);
        placement_at(yaw, origin_x + 0.35f * k, -3.985f, -23.905f, home[k]);
        memcpy(g_actor[k].top, home[k], 48);
    }
    float bone_length[64];
    for (int i = 1; i < kNodes; i++) {
        float a[12], b[12];
        world_of(g_actor[0], i, a);
        world_of(g_actor[0], g_actor[0].node[i].parent, b);
        bone_length[i] = dist(a + 9, b + 9);
    }
    float before[64][12];
    for (int i = 0; i < kNodes; i++)
        world_of(g_actor[0], i, before[i]);

    for (int k = 0; k < actors; k++)
        check(ragdoll_spawn(&g_actor[k], 0.0f) == 1, "spawn");

    float top_after_spawn = dist(g_actor[0].top + 9, home[0] + 9);
    check(top_after_spawn == 0.0f, "spawning writes nothing outside a draw");
    /* First draw, before any physics step: the pose must not change. */
    for (int k = 0; k < actors; k++)
        ragdoll_place(g_actor[k].top, home[k]);

    float moved = 0.0f;
    for (int i = 1; i < kNodes; i++) {
        float now[12];
        world_of(g_actor[0], i, now);
        for (int j = 0; j < 12; j++)
            moved = moved > std::fabs(now[j] - before[i][j]) ? moved : std::fabs(now[j] - before[i][j]);
    }
    check(moved < 0.001f, "the untouched ragdoll changes no bone");

    ragdoll_hit(&g_actor[0], part, velocity, 7.0f);

    float worst_gap = 0.0f, worst_back = 0.0f, worst_bend = 0.0f, worst_speed = 0.0f;
    float worst_length = 0.0f, worst_sink = 0.0f, settled_at = -1.0f;
    RagdollState s = {};
    for (int frame = 0; frame < frames(10.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        for (int k = 0; k < actors; k++) {
            draw(k, home[k]);
            ragdoll_state(&g_actor[k], &s);
            worst_gap = s.max_gap > worst_gap ? s.max_gap : worst_gap;
            worst_back = s.min_flex < worst_back ? s.min_flex : worst_back;
            worst_bend = s.max_flex > worst_bend ? s.max_flex : worst_bend;
            worst_speed = s.max_speed > worst_speed ? s.max_speed : worst_speed;
            worst_sink = s.lowest < worst_sink ? s.lowest : worst_sink;
        }
        if (frame % 15 == 0) {
            for (int i = 2; i < kNodes; i++) {
                float a[12], b[12];
                world_of(g_actor[0], i, a);
                world_of(g_actor[0], g_actor[0].node[i].parent, b);
                float error = std::fabs(dist(a + 9, b + 9) - bone_length[i]);
                worst_length = error > worst_length ? error : worst_length;
            }
        }
        ragdoll_state(&g_actor[0], &s);
        if (!s.awake && settled_at < 0.0f)
            settled_at = (frame + 1) / g_fps;
    }

    float pelvis[12], head[12];
    world_of(g_actor[0], node_index("Pelvis"), pelvis);
    world_of(g_actor[0], node_index("Head"), head);
    ragdoll_state(&g_actor[0], &s);
    float travel[3] = { pelvis[9] - home[0][9], 0.0f, pelvis[11] - home[0][11] };
    float zero[3] = { 0, 0, 0 };
    printf("  gap %.3f flex %.1f..%.1f speed %.1f sink %.3f length %.4f asleep at %.1f\n",
        worst_gap, worst_back, worst_bend, worst_speed, worst_sink, worst_length, settled_at);
    printf("  end: pelvis height %.2f head height %.2f travel %.2f\n",
        pelvis[10] - home[0][10], head[10] - home[0][10], dist(travel, zero));

    /* A limb shot into the shoulders pulls at its joint for a step. */
    check(worst_gap < 0.035f, "joints stay together");
    check(worst_back > -6.0f, "knees and elbows do not bend backwards");
    check(worst_bend < 152.0f, "knees and elbows stay inside the flex limit");
    check(worst_speed <= 22.6f, "no explosion");
    check(worst_sink > -0.05f, "nothing falls through the floor");
    check(worst_length < 0.01f, "bone lengths are unchanged");
    check(settled_at > 0.0f, "the corpse comes to rest");
    /* Against a wall it may stay sitting propped up, but it must not stand. */
    float head_limit = g_wall_z ? 1.15f : 0.55f;
    check(pelvis[10] - home[0][10] < 0.45f && head[10] - home[0][10] < head_limit, "the corpse ends up lying down");
    check(dist(travel, zero) < 4.0f, "the corpse stays near where it died");
    if (g_wall_z)
        check(pelvis[11] > g_wall_z && head[11] > g_wall_z - 0.02f, "the wall stops the body");
    check(std::fabs(pelvis[9] - s.pelvis[0]) < 0.01f && std::fabs(pelvis[10] - s.pelvis[1]) < 0.01f
        && std::fabs(pelvis[11] - s.pelvis[2]) < 0.01f, "drawn pelvis follows the body");
    items(g_actor[0]);

    /* Shoot it from above. */
    float eye[3] = { pelvis[9], pelvis[10] + 2.0f, pelvis[11] };
    float down[3] = { 0, -1, 0 };
    int hit_part = -1;
    float along = 0.0f;
    float low[3] = { eye[0], eye[1] + 10.0f * down[1], eye[2] };
    check(ragdoll_segment(&g_actor[0], eye, low, 0.04f, &hit_part, &along) == 1, "a path finds the corpse");
    float push[3] = { 7.9f, 3.1f, 0.0f };
    ragdoll_hit(&g_actor[0], hit_part < 0 ? 1 : hit_part, push, 4.0f);
    for (int frame = 0; frame < frames(0.5f); frame++)
        ragdoll_advance(1.0f / g_fps);
    ragdoll_state(&g_actor[0], &s);
    check(s.max_gap < 0.03f && s.max_speed < 22.6f, "a corpse hit keeps the body together");

    /* Two seconds of Ingram fire into the corpse. */
    float burst[3] = { 5.6f, 2.2f, 0.0f };
    ragdoll_state(&g_actor[0], &s);
    float start_x = s.pelvis[0], start_z = s.pelvis[2], quickest = 0.0f, gap = 0.0f;
    for (int frame = 0; frame < frames(2.0f); frame++) {
        if (frame % frames(1.0f / 12.0f) == 0)
            ragdoll_hit(&g_actor[0], 1, burst, 2.0f); /* what an automatic weapon is allowed */
        ragdoll_advance(1.0f / g_fps);
        ragdoll_state(&g_actor[0], &s);
        quickest = s.max_speed > quickest ? s.max_speed : quickest;
        gap = s.max_gap > gap ? s.max_gap : gap;
    }
    float dragged = (float)sqrt((double)((s.pelvis[0] - start_x) * (s.pelvis[0] - start_x)
        + (s.pelvis[2] - start_z) * (s.pelvis[2] - start_z)));
    printf("  burst: dragged %.2f speed %.1f gap %.3f\n", dragged, quickest, gap);
    check(quickest < 22.6f && dragged < 5.0f && gap < 0.05f, "a burst does not throw the corpse across the room");

    /* Waves on the settled corpse, watched in slow motion: a melee swing and a
       Molotov barely move it, a grenade throws it. */
    struct Case { const char* name; float inner, outer, peak, rim, lift, away; };
    const Case cases[] = {
        { "melee", 0.5f, 1.0f, 0.5f, 0.49f, 0.0f, 0.4f },
        { "molotov", 1.0f, 1.5f, 2.0f, 1.0f, 0.6f, 0.5f },
        { "grenade", 2.0f, 5.0f, 7.0f, 3.0f, 0.75f, 1.0f },
    };
    for (const Case& c : cases) {
        for (int frame = 0; frame < frames(3.0f); frame++) {
            ragdoll_advance(1.0f / g_fps);
            draw(0, home[0]);
        }
        ragdoll_state(&g_actor[0], &s);
        float rest[3] = { s.pelvis[0], s.pelvis[1], s.pelvis[2] };
        float source[3] = { rest[0] + c.away, rest[1], rest[2] };
        ragdoll_wave(source, 0.0f, c.inner, c.outer, c.peak, c.rim, c.lift, 1);
        float highest = rest[1], fastest = 0.0f, gap2 = 0.0f, sink = 0.0f;
        for (int frame = 0; frame < frames(16.0f); frame++) {
            ragdoll_advance(0.25f / g_fps);
            draw(0, home[0]);
            ragdoll_state(&g_actor[0], &s);
            highest = s.pelvis[1] > highest ? s.pelvis[1] : highest;
            fastest = s.max_speed > fastest ? s.max_speed : fastest;
            gap2 = s.max_gap > gap2 ? s.max_gap : gap2;
            sink = s.lowest < sink ? s.lowest : sink;
        }
        float flown = (float)sqrt((double)((s.pelvis[0] - rest[0]) * (s.pelvis[0] - rest[0])
            + (s.pelvis[2] - rest[2]) * (s.pelvis[2] - rest[2])));
        printf("  %s: rose %.2f flew %.2f speed %.1f gap %.3f\n", c.name, highest - rest[1], flown, fastest, gap2);
        check(gap2 < 0.08f && fastest < 22.6f && sink > -0.1f, "the pushed corpse stays in one piece");
        if (c.peak < 1.0f)
            check(highest - rest[1] < 0.1f && flown < 0.3f, "a melee swing hardly moves it");
        else if (c.peak < 5.0f)
            check(highest - rest[1] < 0.6f && flown < 1.5f, "a Molotov does not toss it");
        else
            check(highest - rest[1] > 0.8f && highest - rest[1] < 1.8f && flown < 4.0f,
                "a grenade tosses a lying body up");
    }

    for (int k = 0; k < actors; k++)
        g_actor[k].alive_dead = false;
    ragdoll_advance(1.1f);
    check(!ragdoll_has(&g_actor[0]), "a freed character is released");
}

/* One death through the push rules: `bullets` hits of one weapon into one bone
   of a living man facing the shooter, then the game takes his health. */
struct Flight {
    float travel;     /* the pelvis along the shot, metres */
    float lead;       /* how far the struck bone ran ahead of the pelvis early on */
    float side;       /* sideways pelvis travel */
    float gap;
};

void spine(float out[3]);
float turned(const float a[3]);

Flight kill(const char* title, int weapon, const char* bone, int bullets, bool wall = false) {
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    float home[12];
    placement_at(0.0f, 0.0f, -3.985f, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    g_wall_z = wall ? -23.905f - 0.7f : 0.0f;
    g_weapon = weapon;
    g_eye[0] = 0.0f;
    g_eye[1] = -3.985f + 1.3f;
    g_eye[2] = -20.0f;

    float struck_before[3], pelvis_before[3], struck[3], pelvis[3];
    game_bone_point(&g_actor[0], bone, struck_before);
    game_bone_point(&g_actor[0], "Pelvis", pelvis_before);
    for (int i = 0; i < bullets; i++)
        policy_on_bullet(&g_actor[0], game_player(), 0, 100.0f, 5.0f, 0, bone);
    policy_on_death(&g_actor[0]);
    check(ragdoll_has(&g_actor[0]) != 0, "the killed man gets a ragdoll");
    check(!ragdoll_restore_corpse_pose(&g_actor[0]), "keep native pose until the first physical draw");

    Flight f = { 0, 0, 0, 0 };
    float sink = 0.0f, fastest = 0.0f, deepest = 1.0e6f;
    RagdollState s = {};
    float upright[3], tumbled = 0.0f;
    spine(upright);
    for (int frame = 0; frame < frames(6.0f); frame++) {
        if (frame) tumbled = tumbled > turned(upright) ? tumbled : turned(upright);
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        if (frame == 2 && s.built) {
            Actor& a = g_actor[0];
            float shown[12], root[12];
            memcpy(shown, a.node[1].local, sizeof shown);
            memcpy(root, a.top, sizeof root);
            a.node[1].local[10] += 2.f; // native fall wrote over the pelvis
            check(ragdoll_restore_corpse_pose(&a) && !memcmp(shown, a.node[1].local, sizeof shown) &&
                !memcmp(root, a.top, sizeof root), "restore the physical bones without moving the draw root");
            a.alive_dead = false;
            a.node[1].local[10] += 1.f;
            check(!ragdoll_restore_corpse_pose(&a) && a.node[1].local[10] == shown[10]+1.f,
                  "do not restore the dead pose on a revived actor");
            a.alive_dead = true;
            memcpy(a.node[1].local, shown, sizeof shown);
        }
        f.gap = s.max_gap > f.gap ? s.max_gap : f.gap;
        sink = s.lowest < sink ? s.lowest : sink;
        fastest = s.max_speed > fastest ? s.max_speed : fastest;
        float head[3];
        game_bone_point(&g_actor[0], "Head", head);
        deepest = head[2] < deepest ? head[2] : deepest;
        if (frame == frames(5.0f / 60.0f)) {
            game_bone_point(&g_actor[0], bone, struck);
            game_bone_point(&g_actor[0], "Pelvis", pelvis);
            f.lead = (struck_before[2] - struck[2]) - (pelvis_before[2] - pelvis[2]);
        }
    }
    game_bone_point(&g_actor[0], "Pelvis", pelvis);
    f.travel = pelvis_before[2] - pelvis[2];
    f.side = pelvis[0] - pelvis_before[0];
    printf("%s: travel %.2f side %.2f lead %.2f speed %.1f gap %.3f sink %.3f\n",
        title, f.travel, f.side, f.lead, fastest, f.gap, sink);
    printf("  turned %.0f\n", tumbled);
    check(tumbled < 140.0f, "the body does not somersault");
    check(f.gap < 0.05f && sink > -0.1f && fastest < 22.6f, "the hit body stays in one piece");
    check(!s.awake || s.max_speed < 0.3f, "the hit body comes to rest");
    if (wall)
        check(pelvis[2] > g_wall_z && deepest > g_wall_z - 0.1f, "a thrown body does not pass the wall");
    g_wall_z = 0.0f;
    return f;
}

void sniper_camera();

void bullets() {
    Flight still = kill("no bullet", 3, "Torso", 0);
    Flight beretta = kill("Beretta, chest", 3, "Torso", 1);
    Flight eagle = kill("Desert Eagle, chest", 5, "Torso", 1);
    Flight pump = kill("pump shotgun, one pellet in the chest", 7, "Torso", 1);
    Flight volley = kill("pump shotgun, five pellets", 7, "Torso", 5);
    Flight ingram1 = kill("Ingram, one bullet", 8, "Torso", 1);
    Flight ingram3 = kill("Ingram, three bullets", 8, "Torso", 3);
    Flight head = kill("Beretta, head", 3, "Head", 1);
    Flight arm = kill("Beretta, right upper arm", 3, "UpArm-R", 1);
    Flight shin = kill("Beretta, left shin", 3, "LoLeg-L", 1);
    Flight sniper = kill("sniper, head", 15, "Head", 1);
    Flight hand = kill("Desert Eagle, hand", 5, "Hand-L", 1);
    kill("sniper into a man before a wall", 15, "Torso", 1, true);
    kill("shotgun into a man before a wall", 7, "Pelvis", 5, true);

    check(beretta.travel > still.travel + 0.25f, "a Beretta throws the body back");
    check(eagle.travel > beretta.travel + 0.2f, "a Desert Eagle throws it further");
    check(beretta.travel < 0.8f, "a Beretta does not send the body flying");
    check(volley.travel > beretta.travel, "a shotgun throws it further");
    check(ingram3.travel > ingram1.travel + 0.1f, "bullets of a burst add up");
    check(eagle.travel < 5.0f && volley.travel < 5.0f && ingram3.travel < 5.0f, "nobody flies across the room");
    check(head.lead > 0.05f && arm.lead > 0.05f && shin.lead > 0.05f, "the struck bone leads");
    check(sniper.lead > 0.1f && hand.lead > 0.1f, "a heavy bullet snaps the struck bone");
    check(std::fabs(arm.side - head.side) + std::fabs(shin.side - head.side) > 0.05f,
        "where it is hit changes how it falls");
}

/* Moves a bullet one step, as the game would, with whatever it reports on the way. */
void fly(void* projectile, const float from[3], const float to[3], void* reported = nullptr,
    const char* bone = "") {
    policy_flight_begin(projectile, from, 1, 0, nullptr);
    if (reported)
        policy_on_bullet(reported, game_player(), 1, 0.0f, 10.0f, 0, bone);
    policy_flight_end(from, to);
}

float moved_in(float seconds, const float home[12]) {
    RagdollState a = {}, b = {};
    ragdoll_state(&g_actor[0], &a);
    for (int frame = 0; frame < frames(seconds); frame++) {
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
    }
    ragdoll_state(&g_actor[0], &b);
    return dist(a.pelvis, b.pelvis);
}

/* A man killed by a sniper bullet in the shin, the camera looking `aim` while
   the bullet goes along -z, or with no bullet in the air at all. Returns where
   the pelvis ends up from where it was. */
void shin_kill(float aim_x, float aim_z, bool flying, float moved[3]) {
    static char bullet[2][8];
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    float home[12], before[3], pelvis[3];
    placement_at(0.0f, 0.0f, -3.985f, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    g_weapon = 15;
    g_eye[0] = 0.0f; g_eye[1] = -3.985f + 1.3f; g_eye[2] = -20.0f;
    g_dir[0] = aim_x; g_dir[1] = 0.0f; g_dir[2] = aim_z;
    game_bone_point(&g_actor[0], "Pelvis", before);
    const float from[3] = { before[0], before[1] - 0.4f, -20.0f }, way[3] = { 0.0f, 0.0f, -1.0f };
    if (flying)
        policy_flight_begin(bullet[aim_x != 0.0f], from, 1, 0, way);
    policy_on_bullet(&g_actor[0], game_player(), 0, 12.0f, 70.0f, 0, "LoLeg-L");
    policy_on_death(&g_actor[0]);
    if (flying)
        policy_flight_end(nullptr, nullptr);
    moved_in(4.0f, home);
    game_bone_point(&g_actor[0], "Pelvis", pelvis);
    for (int i = 0; i < 3; i++)
        moved[i] = pelvis[i] - before[i];
}

/* The camera leaves the aim to watch a sniper bullet. */
void sniper_camera() {
    float aligned[3], across[3], blind[3];
    shin_kill(0.0f, -1.0f, true, aligned);
    shin_kill(1.0f, 0.0f, true, across);
    shin_kill(1.0f, 0.0f, false, blind);
    printf("  sniper in the shin: camera on the shot %.2f aside %.2f, camera across %.2f aside %.2f, "
        "without the bullet's way aside %.2f\n", -aligned[2], aligned[0], -across[2], across[0], blind[0]);
    check(std::fabs(across[0] - aligned[0]) < 0.05f && std::fabs(across[2] - aligned[2]) < 0.05f,
        "the bullet's way pushes, not the camera's");
    check(blind[0] - aligned[0] > 0.3f, "the camera alone would push sideways");
    check(-aligned[2] < 1.5f, "a sniper shot in the shin does not send the body flying");
    g_dir[0] = 0.0f; g_dir[1] = 0.0f; g_dir[2] = -1.0f;
}

/* A man shot dead by `count` projectiles in the air at once; the game reports
   only the first. Returns how far the body goes. */
float shot_dead(char (*projectile)[8], int weapon, int count) {
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    float home[12];
    placement_at(0.0f, 0.0f, -3.985f, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    g_weapon = weapon;
    g_eye[0] = 0.0f; g_eye[1] = -3.985f + 1.3f; g_eye[2] = -20.0f;
    g_dir[0] = 0.0f; g_dir[1] = 0.0f; g_dir[2] = -1.0f;
    float torso[3], before[3], pelvis[3];
    game_bone_point(&g_actor[0], "Torso", torso);
    game_bone_point(&g_actor[0], "Pelvis", before);
    for (int i = 0; i < count; i++) {
        float x = torso[0] + 0.02f * (float)((i + 1) / 2) * (i % 2 ? 1.0f : -1.0f);
        float y = torso[1] + 0.15f;     /* the bone is at the belly */
        float from[3] = { x, y, torso[2] + 2.0f }, to[3] = { x, y, torso[2] - 1.0f };
        policy_flight_begin(&projectile[i + 1], from, 1, 0, nullptr);
        if (i == 0) {
            policy_on_bullet(&g_actor[0], game_player(), 0, 100.0f, 5.0f, 0, "Torso");
            policy_on_death(&g_actor[0]);
        }
        policy_flight_end(from, to);
    }
    for (int frame = 0; frame < frames(6.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
    }
    game_bone_point(&g_actor[0], "Pelvis", pelvis);
    return before[2] - pelvis[2];
}

constexpr int kShadowSlots = 2 * (RAGDOLL_PARTS + 1);
void pool_surfaces() {
    printf("blood pool contacts\n");
    RagdollPoolContact contact = {};
    RagdollShadowContact shadows[kShadowSlots]{};
    auto shadowCount = [&]() { return ragdoll_shadow_contacts(shadows, kShadowSlots); };
    Actor& actor = g_actor[0];
    float home[12], point[3], normal[3];
    placement_at(0, 0, kFloor, 0, home);
    auto spawn = [&]() {
        ragdoll_drop_all();
        make_actor(actor);
        memcpy(actor.top, home, sizeof home);
        dustHits = 0;
        check(ragdoll_spawn(&actor, 0) == 1, "spawn pool source");
        check(!ragdoll_has_corpse_pose() && !shadowCount(), "leave the original shadow until the first physical draw");
        draw(0, home);
        check(!ragdoll_pool_contacts(&contact, 1), "no floor contact while the torso is airborne");
        const float shove[] = {0, 0, -2};
        ragdoll_hit(&actor, kTorso, shove, 7);
        moved_in(6.f, home);
    };
    g_wall_z = -4;
    g_edge_z = 1;
    spawn();
    check(dustHits == 1 && dustOwner == &actor && fabsf(dustAt[1] - kFloor) < .002f && dustUp[1] > .99f,
          "a normal fatal shot produces one floor impact through the entire fall and settling");
    g_wall_z = 0;
    g_edge_z = 60;
    RagdollState state = {};
    ragdoll_state(&actor, &state);
    check(!state.awake && ragdoll_pool_contacts(&contact, 1) == 1 && contact.character == &actor &&
        contact.top == actor.top && contact.id && (contact.part == kTorso || contact.part == kPelvis) &&
        fabsf(contact.center[1] - kFloor) < .001f &&
        contact.normal[1] > .999f, "a sleeping corpse gives one real floor contact");
    auto tracks = [&](const RagdollPoolContact& c) {
        int n = shadowCount();
        bool matches = false;
        for (int i = 0; i < n; ++i) {
            const auto& s = shadows[i];
            check(s.character == &actor && s.radius > 0 && s.gapA >= 0 && s.gapB >= 0 &&
                  (s.gapA < .7f || s.gapB < .7f) && dist(c.normal, s.normal) < .001f,
                  "shadow follows this corpse on the actual support");
            float mid[3];
            for (int j = 0; j < 3; ++j) mid[j] = .5f * (s.a[j] + s.b[j]);
            if (s.part == c.part && dist(mid, c.center) < .003f) matches = true;
        }
        return matches;
    };
    check(ragdoll_has_corpse_pose() && tracks(contact) && shadowCount() > 5,
          "a resting body casts separate limb and torso shadows");
    RagdollShadowContact cached[RAGDOLL_PARTS + 1]{};
    int total = ragdoll_shadow_contacts(cached, RAGDOLL_PARTS + 1);
    check(total == shadowCount() && !memcmp(cached, shadows, total * sizeof(*cached)) &&
          !ragdoll_shadow_contacts(nullptr, 1) && !ragdoll_shadow_contacts(shadows, 0) &&
          ragdoll_shadow_contacts(shadows, 1) == 1 &&
          !memcmp(&cached[1], &shadows[1], sizeof(*cached)), "stationary shadow and bounded output");
    void* models[2] = {};
    check(ragdoll_shadow_models(nullptr, 0) && !ragdoll_shadow_models(nullptr, 1) &&
          !ragdoll_shadow_models(models, 0) && ragdoll_shadow_models(models, 1) == 1 &&
          models[0] == actor.top && !models[1], "the light collector sees the displayed corpse model");
    auto projection = [&](float side) {
        g_shadowRay[0] = side * .8f;
        g_shadowRay[1] = -.6f;
        const int before = g_shadowCalls;
        int n = shadowCount();
        check(g_shadowCalls == before + 1 && g_shadowTop == actor.top &&
              g_shadowCenter[1] > kFloor && g_shadowCenter[1] < kFloor + .6f,
              "one light sample per model at its displayed torso, even when asleep");
        check(n == 2 * total, "side light adds one projection per contact on a flat floor");
        for (int i = 0; i + 1 < n; i += 2) {
            const auto& base = shadows[i];
            const auto& cast = shadows[i+1];
            check(base.cast == -1 && cast.cast == 1 && base.part == cast.part &&
                  dist(base.a, cached[i/2].a) < .001f && dist(base.b, cached[i/2].b) < .001f,
                  "directional shadow keeps a reduced contact directly under the same limb");
            check((cast.a[0] - base.a[0]) * side > 0 && (cast.b[0] - base.b[0]) * side > 0 &&
                  fabsf(cast.a[2] - base.a[2]) < .001f && fabsf(cast.b[2] - base.b[2]) < .001f &&
                  fabsf(cast.a[1] - kFloor) < .001f && fabsf(cast.b[1] - kFloor) < .001f,
                  "projection travels along the light ray and ends on the floor");
            if (base.gapA > .001f)
                check(fabsf((cast.a[0] - base.a[0]) * side - (base.radius + base.gapA) * 4.f/3) < .002f,
                      "displacement is proportional to the height of the capsule axis");
        }
    };
    projection(1);
    projection(-1);
    g_shadowRay[0] = 0;
    for (float vertical : {-1.f, 1.f, 0.f}) {
        g_shadowRay[1] = vertical;
        check(shadowCount() == total && !memcmp(cached, shadows, total * sizeof(*cached)),
              "overhead or absent light restores the unattenuated contact without stale casts");
    }
    float across[] = {0, kFloor + .1f, -4.1f}, off[] = {0, kFloor + .1f, 1.1f};
    float shoe[] = {7.8f, kFloor + .17f, 0}, farShoe[] = {10, kFloor + .17f, 0};
    g_level_on = false; // no triangles available from the active render list
    check(ragdoll_step_floor(shoe, .34f, point, normal) == 1 && normal[1] > .999f &&
          fabsf(point[1] - kFloor) < .001f && point[0] == shoe[0] && point[2] == shoe[2],
          "living feet can query the static physics floor away from a sleeping body");
    check(!ragdoll_step_floor(farShoe, .34f, point, normal) && !ragdoll_step_floor(off, .5f, point, normal) &&
          !ragdoll_step_floor(shoe, .05f, point, normal) && !ragdoll_step_floor(nullptr, .34f, point, normal),
          "footprints reject stale distant meshes, undersides and out-of-range floors");
    g_level_on = true;
    check(ragdoll_pool_floor(&actor, across, .5f, nullptr, point, normal) &&
          !ragdoll_pool_floor(&actor, across, .5f, contact.center, point, normal),
          "the same floor beyond a wall is unreachable");
    check(!ragdoll_pool_floor(&actor, off, .5f, nullptr, point, normal),
          "the underside beyond a ledge cannot receive blood");
    check(!ragdoll_pool_contacts(&contact, 0) && !ragdoll_pool_contacts(nullptr, 1) &&
          !ragdoll_pool_floor(&actor, across, 0, nullptr, point, normal) &&
          !ragdoll_pool_floor(&actor, across, .05f, nullptr, point, normal),
          "pool capacity and probe depth are bounded");
    ragdoll_state(&actor, &state);
    check(!state.awake, "looking for the floor leaves a sleeping body alone");
    const float slide[] = {10, 0, 0};
    ragdoll_hit(&actor, kTorso, slide, 7);
    moved_in(1.5f, home);
    RagdollPoolContact moved = {};
    check(ragdoll_pool_contacts(&moved, 1) == 1 && moved.id == contact.id &&
          moved.center[0] > contact.center[0] + .1f && fabsf(moved.center[1] - kFloor) < .001f,
          "the source follows the displaced body on the same floor");
    check(tracks(moved), "moving a sleeping body replaces its old shadow");
    check(dustHits == 1, "a sideways slide does not replay the landing");
    ragdoll_wave(moved.center, 0, 1, 2, 6, 2, 1, 1);
    moved_in(.15f, home);
    ragdoll_state(&actor, &state);
    check(state.bounds_min[1] > kFloor + .1f && !ragdoll_pool_contacts(&moved, 1),
          "the trail breaks when an explosion lifts the corpse off the ground");
    actor.alive_dead = false;
    check(!ragdoll_owns_landing(&actor), "a revived actor regains its own effects");
    check(!ragdoll_pool_contacts(&contact, 1), "a reused living actor never feeds an old pool");
    check(!shadowCount(), "a revived actor sheds the corpse shadow immediately");
    unsigned previous = contact.id;
    g_profile_triangles = [](void*, float* out, int) {
        float l = kFloor - 1, h = kFloor + 1;
        const float ramp[] = {-10,l,-10, -10,l,10, 10,h,10, -10,l,-10, 10,h,10, 10,h,-10};
        memcpy(out, ramp, sizeof ramp);
        return 2;
    };
    spawn();
    g_profile_triangles = nullptr;
    float uphill[] = {.5f, kFloor + .2f, 0};
    check(ragdoll_pool_contacts(&contact, 1) == 1 && contact.id != previous &&
          ragdoll_pool_floor(&actor, uphill, .4f, contact.center, point, normal) &&
          fabsf(point[1] - kFloor - .05f) < .001f && normal[0] < -.09f && normal[1] > .99f &&
          dist(contact.normal, normal) < .001f, "a new corpse on a ramp follows the surface slope");
    check(ragdoll_step_floor(uphill,.4f,point,normal) == 1 && dist(contact.normal,normal) < .001f &&
          fabsf(point[1] - kFloor - .05f) < .001f, "step and pool normals agree on the ramp");
    check(tracks(contact), "shadows follow the ramp normal after actor reuse");
    g_shadowRay[0] = .8f;
    g_shadowRay[1] = -.6f;
    bool onSlope = false;
    for (int i = 0, n = shadowCount(); i < n; ++i)
        onSlope |= shadows[i].cast > 0 && dist(contact.normal, shadows[i].normal) < .001f;
    check(onSlope, "side light projects onto the sloped receiver");
    for (int i = 0, n = shadowCount(); i < n; ++i)
        for (const float* p : {shadows[i].a, shadows[i].b})
            check(fabsf(p[1] - kFloor - .1f*p[0]) < .002f, "shadow endpoints lie on the ramp without bias");
    g_level_on = false;
    spawn();
    check(!ragdoll_pool_contacts(&contact, 1) && !ragdoll_pool_floor(&actor, uphill, .4f, nullptr, point, normal),
          "no pool on the safety slab without level triangles");
    check(!ragdoll_step_floor(uphill,.4f,point,normal), "a private safety slab cannot receive a footprint");
    check(!shadowCount(), "no shadow on a private catch slab");
    check(!dustHits, "the private catch slab cannot emit dust");
    memset(g_shadowRay, 0, sizeof g_shadowRay);
    ragdoll_drop_all();
    g_level_on = true;
    make_actor(actor);
    memcpy(actor.top, home, sizeof home);
    actor.alive_dead = false;
    float knock = config_menu_get(MENU_KNOCK);
    check(config_menu_set(MENU_KNOCK, 1) && ragdoll_knock(&actor, slide, 7, 0), "knock a living actor down");
    moved_in(1.f, home);
    check(ragdoll_downed(&actor) && !ragdoll_pool_contacts(&contact, 1),
          "a temporary knockdown leaves no pool");
    check(!shadowCount(), "a living actor keeps the game's shadow");
    check(!dustHits && !ragdoll_owns_landing(&actor), "a live knockdown keeps its native effects");
    ragdoll_drop_all();
    config_menu_set(MENU_KNOCK, knock);
    kill("pool under a folded body against a wall", 7, "Pelvis", 5, true);
    check(ragdoll_pool_contacts(&contact, 1) == 1 && contact.part == kTorso &&
          fabsf(contact.center[1] - kFloor) < .001f, "a chest resting on the arms still feeds a floor pool");
    ragdoll_drop_all();
    check(!ragdoll_has_corpse_pose() && !shadowCount(), "dropping the level clears all shadows");
}

void dust_landings() {
    Actor& actor = g_actor[0];
    float home[12];
    placement_at(0, 0, kFloor, 0, home);
    for (float height : {1.65f, 2.5f}) {
        ragdoll_drop_all();
        make_actor(actor);
        memcpy(actor.top, home, sizeof home);
        // Start with every shape clear of the floor. The skeleton root is
        // offset from the lowest collider, so time the actual contact.
        const float pose[] = {1,0,0, 0,0,-1, 0,1,0, 0,height,0};
        memcpy(actor.node[0].local, pose, sizeof pose);
        const float lead = height > 2 ? .25f : 0;
        dustHits = 0;
        check(ragdoll_spawn(&actor, lead), "spawn a falling corpse");
        draw(0, home);
        check(!dustHits && bool(ragdoll_owns_landing(&actor)) == !lead,
              "landing ownership starts only when ragdoll physics takes over");
        int impactFrame = -1, dustFrame = -1;
        bool airborne = false;
        RagdollState state{};
        for (int i=0; i<frames(2.5f); ++i) {
            ragdoll_advance(1.f / g_fps);
            draw(0, home);
            if (impactFrame < 0 && ragdoll_state(&actor, &state) && state.built) {
                const float gap = state.bounds_min[1] - kFloor;
                if (gap > .2f && state.vertical_speed < -.3f) airborne = true;
                if (airborne && gap <= .005f) impactFrame = i;
            }
            if (!dustHits || dustFrame >= 0) continue;
            dustFrame = i;
            ragdoll_state(&actor, &state);
            check(dustThread == GetCurrentThreadId() && dustOwner == &actor &&
                  ragdoll_owns_landing(&actor) && state.awake &&
                  fabsf(dustAt[1] - kFloor) < .002f && dustUp[1] > .99f,
                  "dispatch a live impact on the game thread before the body sleeps");
        }
        printf("landing dust: floor frame %d, cue frame %d, animation %.2f s, %d puff(s) at %.0f fps\n",
               impactFrame, dustFrame, lead, dustHits, g_fps);
        check(impactFrame >= 0 && dustHits == 1 && dustFrame == impactFrame,
              "landing cue on the contact frame with no delayed duplicate");
    }
    ragdoll_drop_all();
}

void shadow_surfaces() {
    printf("corpse shadows on a ledge and a moving lift\n");
    Actor& actor = g_actor[0];
    float home[12];
    RagdollShadowContact shadows[kShadowSlots]{};
    auto spawn = [&](float y) {
        ragdoll_drop_all();
        make_actor(actor);
        placement_at(0, 0, y, 0, home);
        memcpy(actor.top, home, sizeof home);
        check(ragdoll_spawn(&actor, 0), "spawn a shadow caster");
        draw(0, home);
    };
    // Both knees extend past the edge. The ceiling 20 cm below faces down.
    g_edge_z = .025f;
    g_shadowRay[2] = .8f;
    g_shadowRay[1] = -.6f;
    spawn(kFloor);
    int count = ragdoll_shadow_contacts(shadows, kShadowSlots);
    bool foot = false;
    for (int i = 0; i < count; ++i) {
        const auto& s = shadows[i];
        foot |= s.part == kFootL;
        check(s.part != kHead && s.part != kTorso && s.part != kPelvis,
              "high body parts are outside the contact shadow range");
        for (const float* p : {s.a, s.b})
            check(p[2] <= g_edge_z + .001f && fabsf(p[1] - kFloor) < .001f,
                  "no shadow spans the ledge or projects onto a ceiling");
    }
    check(foot, "a low foot casts a shadow even without torso contact");
    g_edge_z = 60;

    g_shadowRay[2] = -.8f;
    g_wall_z = -.34f;
    spawn(kFloor);
    count = ragdoll_shadow_contacts(shadows, kShadowSlots);
    bool blocked = false;
    for (int i = 0; i < count; ++i) {
        const auto& s = shadows[i];
        blocked |= s.cast == 0;
        for (const float* p : {s.a, s.b})
            check(p[2] >= g_wall_z - .001f && fabsf(p[1] - kFloor) < .001f,
                  "a side ray cannot cross a wall to reach the next floor");
    }
    check(blocked, "a wall blocks a cast but leaves its full contact");
    g_wall_z = 0;

    static PlatformMesh lift;
    testDoor = {};
    testDoor.key = &lift;
    testDoor.platform = &lift;
    testDoor.half[0] = testDoor.half[2] = 3.f;
    testDoor.half[1] = .11f;
    placement_at(0, 0, kFloor + 1.f - .11f, 0, testDoor.world);
    spawn(kFloor + 1.f);
    moved_in(1.f, home);
    for (int step = 0; step < 2; ++step) {
        int n = ragdoll_shadow_contacts(shadows, kShadowSlots);
        check(n > 0, "a body on a lift casts a shadow without leaving a permanent stain");
        bool onLift = false;
        for (int i = 0; i < n; ++i) onLift |= shadows[i].cast > 0;
        check(onLift, "the moving lift receives a cast from side light");
        for (int i = 0; i < n; ++i)
            check(fabsf(shadows[i].a[1] - home[10]) < .01f && fabsf(shadows[i].b[1] - home[10]) < .01f,
                  "shadow follows the actual deck height");
        if (!step) {
            for (int frame = 0; frame < frames(.5f); ++frame) {
                testDoor.world[10] += .5f / g_fps;
                home[10] = testDoor.world[10] + .11f;
                ragdoll_advance(1.f / g_fps);
                draw(0, home);
            }
            moved_in(.15f, home);
        }
    }
    testDoor = {};
    memset(g_shadowRay, 0, sizeof g_shadowRay);
    ragdoll_drop_all();
}

/* Bullets into a lying corpse: only their real path moves it. */
void corpse() {
    printf("bullets into a corpse\n");
    kill("corpse to shoot", 3, "Torso", 1);
    Sleep(200);                 /* past the volley that killed him */
    static int living, dead, site, fired, playerHits, areaHits;
    static bool located, hasOrigin;
    static float shotOrigin[3], bruiseAt[3], bruiseDir[3];
    living = dead = playerHits = areaHits = 0;
    policy_set_wound_handler([](void* actor, int part, const float* point, const float* dir,
                                int weapon, float damage, int corpseHit, const float* origin) {
        check(actor && part >= 0 && part < RAGDOLL_PARTS && dir,
            "a wound identifies a target, a bone and a shot direction");
        if (weapon == WOUNDS_FIRE || weapon == WOUNDS_BLAST) {
            check(damage == 5 && dir && (dir[0] || dir[1] || dir[2]), "area damage keeps its strength and direction");
            ++areaHits;
        }
        if (weapon == WOUNDS_PIPE || weapon == WOUNDS_BAT) {
            check(damage > 0 && point && dir, "a bruise has positive damage and a contact");
            memcpy(bruiseAt, point, sizeof bruiseAt);
            memcpy(bruiseDir, dir, sizeof bruiseDir);
        }
        if (actor == game_player()) ++playerHits;
        if (corpseHit) ++dead;
        else ++living;
        site = part;
        fired = weapon;
        located = point != nullptr;
        hasOrigin = origin != nullptr;
        if (origin) memcpy(shotOrigin, origin, sizeof shotOrigin);
    });
    g_weapon = 5;
    static char bullet[8][8];
    float home[12];
    placement_at(0.0f, 0.0f, -3.985f, -23.905f, home);
    RagdollState s = {};
    ragdoll_state(&g_actor[0], &s);
    float x = s.pelvis[0], y = s.pelvis[1], z = s.pelvis[2];
    g_blood = g_sprays = g_boneOnly = 0;
    RagdollAreaContact touched[2] = {};
    float flame[3] = {x, kFloor + .02f, z}, distant[3] = {x, y + 3.f, z};
    check(ragdoll_area_contacts(flame, .4f, touched, 2) == 1 &&
          touched[0].character == &g_actor[0] && touched[0].top == g_actor[0].top &&
          touched[0].distance <= .4f && dist(touched[0].point, flame) <= .4f,
          "a small flame reaches a single part on the resting corpse");
    check(!ragdoll_area_contacts(distant, .4f, touched, 2) && !ragdoll_area_contacts(flame, 0, touched, 2) &&
          !ragdoll_area_contacts(flame, .4f, touched, 0), "out of range and empty area queries");
    RagdollState after = {};
    ragdoll_state(&g_actor[0], &after);
    check(after.awake == s.awake && after.max_speed == s.max_speed && !dist(after.pelvis, s.pelvis),
          "a visual contact does not wake or move a corpse");

    float over[3] = { x - 3.0f, y + 1.0f, z }, past[3] = { x + 3.0f, y + 1.0f, z };
    fly(&bullet[0], over, past);
    check(moved_in(0.3f, home) < 0.01f, "a bullet that passes over the body does not move it");

    float muzzle[3] = { x - 3.0f, y, z }, near_it[3] = { x - 1.5f, y, z }, beyond[3] = { x + 1.5f, y, z };
    fly(&bullet[1], muzzle, near_it);
    check(moved_in(0.3f, home) < 0.01f, "a bullet on its way does not move the body yet");
    check(!g_blood && !g_sprays, "a miss or a bullet still in flight makes no blood");
    check(!living && !dead, "a miss does not enqueue a wound");
    fly(&bullet[1], near_it, beyond);
    check(dead == 1 && located && fired == 5, "a capsule-only wound includes the entry point");
    check(hasOrigin && dist(shotOrigin, muzzle) < .001f && dist(shotOrigin, g_bloodAt) > 2.f,
        "a corpse hit retains the original launch point across flight segments");
    check(g_blood == 1 && g_bloodAt[0] > near_it[0] && g_bloodAt[0] < x &&
        fabsf(g_bloodAt[1] - y) < 0.001f && fabsf(g_bloodAt[2] - z) < 0.001f,
        "a physics hit emits blood at the entry side of the body");
    float first = moved_in(1.5f, home);
    printf("  corpse: moved %.2f\n", first);
    check(first > 0.2f, "a bullet moves the corpse when it gets there");
    check(dist(g_actor[0].top + 9, home + 9) > .1f, "the corpse draw root has left the controller");
    items(g_actor[0]); /* Impact queries must agree with the relocated, drawn bones. */
    float skull[3], chest[3];
    game_bone_point(&g_actor[0], "Head", skull);
    game_bone_point(&g_actor[0], "Torso", chest);
    float height = dist(skull, chest);
    for (int i = 0; i < 3; ++i) skull[i] += .1f*(skull[i]-chest[i])/height;
    check(ragdoll_area_contacts(skull, .11f, touched, 2) == 1 &&
          touched[0].part == kHead, "a head contact follows the displaced body");

    /* The same bullet, still inside the body on the next frame. */
    ragdoll_state(&g_actor[0], &s);
    float a[3] = { s.pelvis[0] - 1.0f, s.pelvis[1], s.pelvis[2] };
    float b[3] = { s.pelvis[0], s.pelvis[1], s.pelvis[2] };
    float c[3] = { s.pelvis[0] + 1.0f, s.pelvis[1], s.pelvis[2] };
    fly(&bullet[2], a, b);
    moved_in(1.5f, home);
    fly(&bullet[2], b, c);
    check(g_blood == 2 && g_sprays == 2, "one spray and decal per shot even when crossing in two frames");
    check(dead == 2, "two consecutive frames of the same crossing add one wound");
    check(moved_in(0.5f, home) < 0.03f, "one bullet pushes a body once");
    /* Reuse the projectile for a chest hit. A long ray across the hips can
       catch a thigh first, which should no longer move the whole body. */
    float d[3], e[3];
    game_bone_point(&g_actor[0], "Torso", d);
    game_bone_point(&g_actor[0], "Head", e);
    for (int i = 0; i < 3; ++i)
        d[i] = e[i] = (d[i] + e[i]) * 0.5f;
    d[0] -= 0.1f;
    e[0] += 1.0f;
    fly(&bullet[2], d, e);
    check(g_blood == 3 && g_sprays == 3 && !g_boneOnly, "a reused projectile can produce blood again");
    check(hasOrigin && dist(shotOrigin, d) < .001f, "a reused projectile has a new launch position");
    float next = moved_in(1.0f, home);
    printf("  corpse: the next shot moved it %.2f\n", next);
    check(next > 0.05f, "the next shot from the same projectile counts");

    /* A thrown grenade stays a grenade when the player draws a gun. */
    ragdoll_state(&g_actor[0], &s);
    float h[3] = { s.pelvis[0] - 3.0f, s.pelvis[1], s.pelvis[2] };
    float m[3] = { s.pelvis[0] - 1.5f, s.pelvis[1], s.pelvis[2] };
    float n[3] = { s.pelvis[0] + 1.0f, s.pelvis[1], s.pelvis[2] };
    g_weapon = 13;
    fly(&bullet[6], h, m);
    g_weapon = 5;
    fly(&bullet[6], m, n);
    check(g_sprays == 3 && g_blood == 3, "a grenade has no bullet spray or decal");
    check(dead == 3, "a reused bullet creates another wound, a grenade does not");
    check(moved_in(0.5f, home) < 0.03f, "a thrown grenade does not hit like a bullet");

    /* The game reports a hit the capsules miss. */
    float f[3] = { 50.0f, 50.0f, 50.0f }, g[3] = { 50.0f, 50.0f, 49.0f };
    fly(&bullet[3], f, g, &g_actor[0], "Torso");
    check(g_blood == 3 && g_sprays == 4 && g_boneOnly == 1, "an engine-only hit sprays from the reported bone");
    check(dead == 4 && !located && site == kTorso, "a reported bone suffices without a capsule crossing");
    check(moved_in(1.0f, home) > 0.2f, "the game's own hit still counts");

    /* Two seconds of Ingram fire that follows the body. */
    g_weapon = 8;
    ragdoll_state(&g_actor[0], &s);
    float start[3] = { s.pelvis[0], s.pelvis[1], s.pelvis[2] };
    for (int frame = 0; frame < frames(2.0f); frame++) {
        if (frame % frames(1.0f / 12.0f) == 0) {
            float from[3] = { s.pelvis[0] - 1.5f, s.pelvis[1] + 2.0f, s.pelvis[2] };
            float to[3] = { s.pelvis[0] + 0.3f, s.pelvis[1] - 0.4f, s.pelvis[2] };
            fly(&bullet[4], from, to);
        }
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
    }
    printf("  corpse under fire: dragged %.2f\n", dist(s.pelvis, start));
    check(dist(s.pelvis, start) > 0.3f && dist(s.pelvis, start) < 5.0f, "a burst drags the corpse, not across the room");
    int effects = g_blood, sprays = g_sprays;
    int wounds = dead;
    float above[3] = { s.pelvis[0], s.pelvis[1] + 1.0f, s.pelvis[2] };
    fly(&bullet[5], above, s.pelvis, &g_actor[0], "Pelvis");
    check(g_blood == effects && g_sprays == sprays + 1 && g_boneOnly == 1,
        "a matching native report and capsule hit give one spray without a second decal");
    check(dead == wounds + 1 && located, "native and capsule hits merge at the actual contact");

    /* The bullet that kills must not push the corpse it has just made; the other
       pellets of that shot must, as their paths reach it. */
    float lone = kill("killed by a flying bullet", 3, "Torso", 1).travel;
    int aliveBefore = living;
    float single = shot_dead(&bullet[0], 3, 1);
    check(g_blood == effects && g_sprays == sprays + 1, "the native killing shot does not get a second effect");
    check(living == aliveBefore + 1 && dead == wounds + 1,
        "a lethal bullet leaves only the live entry before death");
    printf("  killed in flight: travel %.2f, by report alone %.2f\n", single, lone);
    check(std::fabs(single - lone) < 0.25f, "the killing bullet pushes once");
    float pellet = shot_dead(&bullet[0], 7, 1);
    float shot = shot_dead(&bullet[0], 7, 5);
    printf("  pellets in flight: one %.2f, five %.2f\n", pellet, shot);
    check(shot > pellet + 0.5f && shot > lone && shot < 5.0f, "every pellet of the killing shot counts");
    check(living == aliveBefore + 3 && dead == wounds + 5 && fired == 7,
        "different pellets of a killing shot retain independent wounds");
    /* A bat or pipe may leave only a geometric corpse hit and no game
       damage. The sweep and a later wave must still produce one mark. */
    for (int kind : {WOUNDS_PIPE, WOUNDS_BAT}) {
        float target[3];
        check(game_bone_point(&g_actor[0], "Head", target), "find the fallen head");
        check(game_bone_point(&g_actor[0], "Torso", chest), "find the fallen torso");
        float high[3], down[3], length = dist(target, chest);
        for (int i = 0; i < 3; ++i) {
            down[i] = (chest[i] - target[i])/length;
            high[i] = target[i] - .35f*down[i];
        }
        g_weapon = kind == WOUNDS_PIPE ? 1 : 2;
        int before = dead;
        policy_forget_swing(&bullet[6]);
        policy_flight_begin(&bullet[6], high, 1, 0, down);
        check(policy_flight_end_swing(high, target, kind) && dead == before + 1 &&
              located && site == kHead && fired == kind && dist(bruiseDir,down) < .001f,
              "a melee sweep on a physical head needs no damage event");
        policy_swing_contact(&g_actor[0], &bullet[6], kind, kHandR, target, down);
        check(dead == before + 1 && site == kHead, "a second area contact cannot repaint a stroke");
    }
    ragdoll_drop_all();

    Actor& enemy = g_actor[23];
    make_actor(enemy);
    memcpy(enemy.top, home, sizeof home);
    enemy.alive_dead = false;
    const float way[] = {0, 0, -1};
    g_weapon = 3;
    aliveBefore = living;
    policy_flight_begin(&bullet[7], g_eye, 1, 0, way);
    for (int i = 0; i < 2; ++i)
        check(!policy_on_bullet(&enemy, game_player(), 0, 12, 5, 0, "JBack"),
            "a wound does not opt a character in to physical reactions");
    policy_flight_end(g_eye, nullptr);
    check(living == aliveBefore + 1 && site == kTorso && fired == 3 && located,
        "one bullet through a jacket adds one located wound with hit reactions off");
    policy_on_bullet(&enemy, game_player(), 0, 12, 5, 0, "Gun");
    policy_on_bullet(&enemy, game_player(), 0, 12, 5, 2, "Torso");
    check(areaHits == 1 && fired == WOUNDS_FIRE && site == kTorso && !hasOrigin,
        "a positive fire tick creates a burn even when a pistol is equipped");
    policy_on_bullet(&enemy, game_player(), 0, 12, 0, 0, "Torso");
    g_weapon = 1;
    policy_on_bullet(&enemy, game_player(), 0, 12, 5, 0, "Torso");
    check(living == aliveBefore + 2, "a held pipe alone does not identify a melee projectile");
    for (int type : {2, 4}) {
        for (float blocked : {0.f, -1.f, NAN, INFINITY})
            policy_on_bullet(&enemy, nullptr, 0, 12, blocked, type, "");
        policy_on_bullet(&enemy, nullptr, 1, 0, 0, type, "");
    }
    float center[3];
    check(game_blast_center(&g_barrel, center), "fixture has a placed barrel");
    int melee = policy_before_explosion(BLAST_MELEE, nullptr);
    policy_on_bullet(&enemy, game_player(), 0, 12, 5, 4, "");
    policy_after_explosion(BLAST_MELEE, melee, center, 1);
    check(areaHits == 1 && living == aliveBefore + 2, "blocked damage and melee waves cause no area marks");
    check(!policy_on_bullet(&enemy, &g_barrel, 0, 12, 5, 4, "") &&
          areaHits == 2 && fired == WOUNDS_BLAST && site == kTorso && hasOrigin && dist(shotOrigin, center) < .001f,
          "a scripted blast reports the prop origin without a projectile or a weapon");
    check(!policy_on_bullet(&enemy, &g_barrel, 1, 0, 5, 2, "") && areaHits == 3 &&
          fired == WOUNDS_FIRE && site == kPelvis && hasOrigin && dist(shotOrigin, center) < .001f,
          "a placed fire can burn an unrigged corpse");
    g_weapon = 3;
    wounds = dead;
    policy_flight_begin(&bullet[7], near_it, 1, 0, nullptr);
    for (int i = 0; i < 2; ++i)
        policy_on_bullet(&enemy, nullptr, 1, 0, 5, 0, "Head");
    policy_flight_end(near_it, nullptr);
    check(dead == wounds + 1 && site == kHead && !located,
        "an unrigged corpse receives one bone-only wound even without a ray");
    check(hasOrigin && dist(shotOrigin, near_it) < .001f, "a directionless hit retains its flight origin");
    Actor& shooter = g_actor[21];
    make_actor(shooter);
    placement_at(.8f, 3.f, -3.985f, -5.f, shooter.top);
    float gun[3];
    check(game_bone_point(&shooter, "Gun", gun), "synchronous shot has a weapon mount");
    policy_on_bullet(&enemy, &shooter, 1, 0, 5, 1, "Head");
    check(hasOrigin && dist(shotOrigin, gun) < .001f, "a synchronous shot starts at the shooter's weapon");
    policy_on_bullet(&enemy, nullptr, 1, 0, 5, 1, "Head");
    check(!hasOrigin, "missing shooter and trajectory leave the range unknown");

    Actor& player = g_actor[22];
    make_actor(player);
    memcpy(player.top, home, sizeof home);
    player.alive_dead = false;
    void* previousPlayer = g_test_player;
    g_test_player = &player;
    float head[3];
    game_bone_point(&player, "Head", head);
    float from[] = {head[0], head[1], head[2] + 1}, to[] = {head[0], head[1], head[2] - 1};
    aliveBefore = living;
    wounds = dead;
    policy_flight_begin(&bullet[0], from, 0, 7, way);
    check(!policy_on_bullet(&player, &enemy, 0, 5, 5, 1, "Head") && !ragdoll_reacting(&player),
        "Max's headshot does not start enemy physics");
    player.alive_dead = true;
    policy_on_death(&player);
    policy_flight_end(from, to);
    check(playerHits == 1 && living == aliveBefore + 1 && dead == wounds && site == kHead && located,
        "the lethal player headshot is reported once before health falls");
    check(hasOrigin && dist(shotOrigin, from) < .001f, "the player's lethal wound carries the pellet origin");
    draw(22, home);
    policy_flight_begin(&bullet[1], from, 0, 7, way);
    policy_on_bullet(&player, &enemy, 1, 0, 5, 1, "Head");
    policy_flight_end(from, to);
    check(playerHits == 2 && dead == wounds + 1 && site == kHead && fired == 7 && ragdoll_has(&player),
        "another pellet on the player's physical body gives one additional wound");
    check(!policy_on_bullet(&player, nullptr, 1, 0, 5, 4, "") && playerHits == 3 &&
          areaHits == 4 && fired == WOUNDS_BLAST && !hasOrigin && dead == wounds + 2,
          "a player corpse receives a blast mark with no recorded source");
    /* A delayed melee wave uses the same projectile as direct contact,
       even after the engine changes ownership. */
    const void* swing = &bullet[2];
    policy_forget_swing(swing);
    for (float blocked : {0.f, -1.f, NAN, INFINITY})
        policy_wound_swing(&player, &enemy, 1, blocked, 0, "Head", swing, WOUNDS_PIPE, head, way);
    for (int type : {2, 3, 4})
        policy_wound_swing(&player, &enemy, 1, 5, type, "Head", swing, WOUNDS_PIPE, head, way);
    policy_wound_swing(&player, &enemy, 1, 5, 0, "Head", swing, 5, head, way);
    check(playerHits == 3, "blocked damage, fire, falls, blasts and other weapons never count as a swing");
    game_bone_point(&player, "Head", head);
    policy_wound_swing(&player, &enemy, 1, 1, 0, "Head", swing, WOUNDS_PIPE, head, way);
    check(playerHits == 4 && dead == wounds + 3 && site == kHead && fired == WOUNDS_PIPE &&
          std::fabs(dist(head, bruiseAt) - .1f) < .001f && dist(bruiseDir, way) < .001f,
          "direct pipe contact keeps the named bone, incoming direction and contact side");
    aliveBefore = living;
    melee = policy_before_explosion(BLAST_MELEE, swing);
    policy_wound_swing(&player, &player, 1, 9, 0, "", swing, WOUNDS_PIPE, center, way);
    policy_wound_swing(&enemy, &shooter, 0, 9, 0, "Hand-L", swing, WOUNDS_PIPE, nullptr, nullptr);
    policy_after_explosion(BLAST_MELEE, melee, center, 1);
    float hand[3];
    game_bone_point(&shooter, "Hand-R", hand);
    check(playerHits == 4 && living == aliveBefore + 1 && site == kHandL && fired == WOUNDS_PIPE &&
          hasOrigin && dist(hand, shotOrigin) < .001f, "a second victim is distinct and a stationary swing uses the hand");
    policy_forget_swing(swing);
    policy_wound_swing(&enemy, &shooter, 0, 5, 0, "JBack", swing, WOUNDS_BAT, head, way);
    policy_wound_swing(&enemy, &shooter, 0, 5, 0, "Head", swing, WOUNDS_BAT, head, way);
    check(living == aliveBefore + 1, "a duplicate cannot move a jacket contact to the face");
    policy_forget_swing(swing);
    policy_wound_swing(&enemy, &shooter, 0, 5, 0, "Hand-L", swing, WOUNDS_BAT, nullptr, nullptr);
    check(living == aliveBefore + 2 && site == kHandL && fired == WOUNDS_BAT,
          "a reused projectile can hit the hand even on a skin that shares material with the face");
    policy_clear_flights();
    policy_wound_swing(&enemy, &shooter, 0, 5, 0, "Hand-R", swing, WOUNDS_BAT, nullptr, nullptr);
    check(living == aliveBefore + 3 && site == kHandR, "a loaded game cannot inherit a previous swing");
    ragdoll_drop_all();
    g_test_player = previousPlayer;
    policy_set_wound_handler(nullptr);
}

/* The angle between the spine now and the spine as it was, in degrees. */
void spine(float out[3]) {
    float pelvis[3], head[3];
    game_bone_point(&g_actor[0], "Pelvis", pelvis);
    game_bone_point(&g_actor[0], "Head", head);
    for (int i = 0; i < 3; i++)
        out[i] = head[i] - pelvis[i];
}

float turned(const float a[3]) {
    float b[3];
    spine(b);
    double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    double la = sqrt((double)(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]));
    double lb = sqrt((double)(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]));
    double c = dot / (la * lb);
    return (float)(acos(c > 1 ? 1 : c < -1 ? -1 : c) * 57.2958);
}

/* Hard bullets into one end of a lying body must not turn it over. */
void somersaults() {
    // Measure the far end of each segment so a joint can pivot without sliding.
    static const struct { int part, tip; } kShots[] = {
        { kHead, kHead }, { kTorso, kTorso }, { kPelvis, kPelvis }, { kHandL, kHandL },
        { kLoArmR, kHandR }, { kLoLegL, kFootL }, { kFootR, kFootR },
        { kUpArmL, kLoArmL }, { kUpLegR, kLoLegR }
    };
    static const float kSpeed[] = { 20.5f, 35.0f };
    float worst_corpse = 0.0f;
    for (float speed : kSpeed) {
        for (auto [part, tip] : kShots) {
            kill("lying body", 3, "Torso", 1);
            float before[3], home[12];
            placement_at(0.0f, 0.0f, -3.985f, -23.905f, home);
            spine(before);
            float hips[3], end[3], shift = 0, swing = 0;
            game_bone_point(&g_actor[0], "Pelvis", hips);
            game_bone_point(&g_actor[0], kBoneName[tip], end);
            float push[3] = { 0.0f, speed * 0.37f, -speed * 0.93f }, worst = 0.0f;
            ragdoll_corpse_hit(&g_actor[0], part, push, 4.0f);
            for (int frame = 0; frame < frames(3.0f); frame++) {
                ragdoll_advance(1.0f / g_fps);
                draw(0, home);
                float now = turned(before);
                worst = now > worst ? now : worst;
                float p[3];
                game_bone_point(&g_actor[0], "Pelvis", p);
                shift = fmaxf(shift, dist(hips, p));
                game_bone_point(&g_actor[0], kBoneName[tip], p);
                swing = fmaxf(swing, dist(end, p));
            }
            printf("  corpse %s at %.1f: turned %.0f pelvis %.3f tip %.3f\n",
                kBoneName[part], speed, worst, shift, swing);
            if (part != kTorso && part != kPelvis)
                check(shift < 0.06f && worst < 10, "a shot to the head or a limb does not drag or spin a prone body");
            if (part == kLoArmR || part == kHandL)
                check(swing > 0.025f && swing > 3 * shift, "a struck arm moves independently of the pelvis");
            worst_corpse = worst > worst_corpse ? worst : worst_corpse;
        }
    }
    check(worst_corpse < 100.0f, "a bullet does not turn a lying body over");
}

/* The direction of a limb as the trunk bone `frame` sees it. */
void in_trunk(const char* frame, const char* from, const char* to, float out[3]) {
    float a[3], b[3], m[12];
    game_bone_point(&g_actor[0], from, a);
    game_bone_point(&g_actor[0], to, b);
    world_of(g_actor[0], node_index(frame), m);
    float length = dist(a, b);
    for (int j = 0; j < 3; j++) {
        const float* axis = m + j * 3;
        double size = sqrt((double)(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]));
        out[j] = (float)(((b[0] - a[0]) * axis[0] + (b[1] - a[1]) * axis[1] + (b[2] - a[2]) * axis[2])
            / (size * length));
    }
}

float degrees_between(const float a[3], const float b[3]) {
    double c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    return (float)(acos(c > 1 ? 1 : c < -1 ? -1 : c) * 57.2958);
}

/* A man killed by a grenade `away` metres to his side: the game's animation
   carries him first, then the bodies take over and he flies on from the blast. */
enum Beyond { kOpen, kWall, kEdge };

float blown(float away, Beyond beyond = kOpen, float throw_speed = 2.0f) {
    ragdoll_drop_all();
    const float limit = -23.905f + 0.8f;
    make_actor(g_actor[0]);
    float home[12], pelvis[3], start[3], before[3] = { 0, 0, 0 };
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    game_bone_point(&g_actor[0], "Pelvis", start);
    float center[3] = { 0.0f, kFloor + 0.1f, -23.905f - away };
    policy_before_explosion(BLAST_EXPLOSION, nullptr);
    policy_on_death(&g_actor[0]);
    policy_after_explosion(BLAST_EXPLOSION, 13, center, 5.0f);
    policy_before_explosion(BLAST_EXPLOSION, nullptr);
    policy_after_explosion(BLAST_EXPLOSION, 13, center, 10.0f);
    check(ragdoll_has(&g_actor[0]) != 0, "the man blown up is taken over");

    if (beyond == kEdge)
        g_edge_z = limit;
    g_far_wall = beyond == kWall ? limit : 0.0f;
    float furthest = -1.0e6f;
    RagdollState s = {};
    float highest = 0.0f, gap = 0.0f, sink = 0.0f, fastest = 0.0f, handover = -1.0f, jump = 0.0f, bent = 0.0f;
    float upright[3];
    spine(upright);
    for (int frame = 0; frame < frames(7.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        ragdoll_state(&g_actor[0], &s);
        if (!s.built) {
            check(!ragdoll_restore_corpse_pose(&g_actor[0]), "blast animation keeps its native shadows before handover");
            home[11] += throw_speed / g_fps;   /* thrown by the animation */
            home[10] += 1.0f / g_fps;
        }
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        if (s.built && handover < 0.0f) {
            handover = (float)(frame + 1) / g_fps;
            jump = dist(pelvis, before);
        }
        memcpy(before, pelvis, sizeof before);
        furthest = pelvis[2] > furthest ? pelvis[2] : furthest;
        if (!s.built)
            continue;
        highest = pelvis[1] - start[1] > highest ? pelvis[1] - start[1] : highest;
        gap = s.max_gap > gap ? s.max_gap : gap;
        sink = s.lowest < sink ? s.lowest : sink;
        fastest = s.max_speed > fastest ? s.max_speed : fastest;
        bent = turned(upright) > bent ? turned(upright) : bent;
    }
    float travel = pelvis[2] - start[2];
    printf("blown up %.1f m away: follows %.2f s, jump %.3f, travel %.2f rose %.2f speed %.1f gap %.3f sink %.3f turned %.0f\n",
        away, handover, jump, travel, highest, fastest, gap, sink, bent);
    if (beyond != kOpen) {
        printf("  furthest %.2f past the limit, end %.2f above the floor\n", furthest - limit, pelvis[1] - kFloor);
        check(furthest < limit + (beyond == kWall ? 0.0f : 0.35f), "an explosion does not carry him out of the level");
        check(pelvis[1] > kFloor && pelvis[1] < kFloor + 0.9f, "he ends up on the floor");
        /* At an edge the limbs may hang over it, and catching the body there
           stretches it for a moment. */
        check(gap < (beyond == kEdge ? 0.2f : 0.08f) && sink > (beyond == kEdge ? -1.2f : -0.1f),
            "the stopped body stays in one piece");
        g_edge_z = 60.0f;
        g_far_wall = 0.0f;
        return pelvis[2] - start[2];
    }
    check(handover > 0.08f && handover < 0.2f, "the animation only pushes, then the bodies take over");
    check(dist(g_followed, pelvis) < 0.05f, "the game is told where the body lies");
    check(g_body_points >= 9 && g_body_lo > kFloor + 0.3f && g_body_hi < kFloor + 3.0f,
        "the level is asked for with the upper body");
    check(jump < 0.1f, "nothing jumps when they do");
    check(gap < 0.08f && sink > -0.1f && fastest < 22.6f, "the blown body stays in one piece");
    check(!s.awake || s.max_speed < 0.3f, "the blown body comes to rest");

    /* A second grenade, on the lying body. */
    float again[3] = { pelvis[0], kFloor + 0.1f, pelvis[2] - 1.5f };
    /* A close grenade gives the whole body 7 m/s with a lift of 0.9.
       Test the launch itself, before gravity or the landing pose can hide it. */
    float limit_up = fmaxf(s.vertical_speed, 7.0f * 0.9f);
    policy_before_explosion(BLAST_EXPLOSION, nullptr);
    policy_after_explosion(BLAST_EXPLOSION, 13, again, 5.0f);
    ragdoll_state(&g_actor[0], &s);
    check(s.vertical_speed <= limit_up + 0.001f, "flailing limbs do not boost the grenade's lift");
    float low = pelvis[1], top = pelvis[1], lain[3] = { pelvis[0], pelvis[1], pelvis[2] };
    /* How far the arms and legs leave the way they lay, against the trunk. */
    static const char* const kLimbs[4][3] = {
        { "Torso", "UpArm-R", "LoArm-R" }, { "Torso", "UpArm-L", "LoArm-L" },
        { "Pelvis", "UpLeg-R", "LoLeg-R" }, { "Pelvis", "UpLeg-L", "LoLeg-L" }
    };
    float was[4][3], swung[4] = { 0, 0, 0, 0 }, apart = 0.0f, blown_gap = 0.0f;
    for (int k = 0; k < 4; k++)
        in_trunk(kLimbs[k][0], kLimbs[k][1], kLimbs[k][2], was[k]);
    for (int frame = 0; frame < frames(3.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        top = pelvis[1] > top ? pelvis[1] : top;
        for (int k = 0; k < 4; k++) {
            float now[3];
            in_trunk(kLimbs[k][0], kLimbs[k][1], kLimbs[k][2], now);
            float change = degrees_between(now, was[k]);
            swung[k] = change > swung[k] ? change : swung[k];
        }
        float right[3], left[3];
        game_bone_point(&g_actor[0], "Hand-R", right);
        game_bone_point(&g_actor[0], "Hand-L", left);
        apart = dist(right, left) > apart ? dist(right, left) : apart;
        ragdoll_state(&g_actor[0], &s);
        blown_gap = s.max_gap > blown_gap ? s.max_gap : blown_gap;
        sink = s.lowest < sink ? s.lowest : sink;
    }
    printf("  lying: arms swung %.0f %.0f, legs %.0f %.0f, hands %.2f apart, gap %.3f sink %.3f\n",
        swung[0], swung[1], swung[2], swung[3], apart, blown_gap, sink);
    /* An arm caught under the body or between the legs swings less than a free one. */
    check(fminf(swung[0], swung[1]) > 30.0f, "a tossed body flings its arms");
    check(blown_gap < 0.08f && sink > -0.1f, "and stays in one piece");
    float aside = (float)sqrt((double)((pelvis[0] - lain[0]) * (pelvis[0] - lain[0])
        + (pelvis[2] - lain[2]) * (pelvis[2] - lain[2])));
    printf("  lying: tossed %.2f up, landed %.2f aside\n", top - low, aside);
    check(top - low > 1.4f && top - low < 2.8f, "a lying body is tossed up");
    check(aside < 3.0f, "and lands near where it lay");
    return travel;
}

/* A doorway 1 m wide and 2 m high at z = 5; its room is at smaller z. */
void doorway() {
    const float normal[3] = { 0, 0, -1 };
    const float corner[4][3] = { { 0, 0, 5 }, { 1, 0, 5 }, { 1, 2, 5 }, { 0, 2, 5 } };
    const float back[4][3] = { { 0, 2, 5 }, { 1, 2, 5 }, { 1, 0, 5 }, { 0, 0, 5 } };
    const float in[3] = { 0.5f, 1, 4 }, out[3] = { 0.5f, 1, 7 }, beside[3] = { 3, 1, 7 }, near_it[3] = { 0.5f, 1, 4.9f };
    const float over[3] = { 0.5f, 9, 7 };
    float along = -1.0f;
    check(portal_crossed(normal, corner, 4, in, out, &along) && fabsf(along - 1.0f / 3.0f) < 0.001f, "through a doorway");
    check(portal_crossed(normal, back, 4, in, out, &along) != 0, "whichever way its corners go");
    check(!portal_crossed(normal, corner, 4, out, in, &along), "it belongs to one room only");
    check(!portal_crossed(normal, corner, 4, in, beside, &along), "past the frame is not through");
    check(!portal_crossed(normal, corner, 4, in, over, &along), "over the frame is not through");
    check(!portal_crossed(normal, corner, 4, in, near_it, &along), "short of it is not through");
}

bool same(const float* a, const float* b, int count) {
    for (int i = 0; i < count; i++)
        if (!(std::fabs(a[i] - b[i]) < 0.001f))
            return false;
    return true;
}

/* Three rooms with coordinates of their own: the second is shifted, the third
   shifted and turned. The exits carry a point into the next room, as the
   game's do. */
void rooms() {
    float truth[3][12];
    rooms_identity(truth[0]);
    placement_at(0.0f, 10.0f, -4.0f, 3.0f, truth[1]);
    placement_at(1.57f, -7.0f, 2.0f, 15.0f, truth[2]);
    RoomLink link[6];
    const int pair[6][2] = { { 0, 1 }, { 1, 0 }, { 1, 2 }, { 2, 1 }, { 2, 0 }, { 0, 2 } };
    for (int i = 0; i < 6; i++) {
        float back[12];
        link[i].from = pair[i][0];
        link[i].to = pair[i][1];
        rooms_invert(truth[link[i].to], back);
        rooms_compose(back, truth[link[i].from], link[i].m);
    }
    float frame[4][12];
    unsigned char known[4];
    check(rooms_solve(4, link, 6, 0, frame, known) == 0, "rooms reached two ways agree");
    check(same(frame[0], truth[0], 12) && same(frame[1], truth[1], 12) && same(frame[2], truth[2], 12),
        "every room gets its place");
    float identity[12];
    rooms_identity(identity);
    check(same(frame[3], identity, 12), "a room without exits stays as it is");
    link[5].m[9] += 1.0f;
    check(rooms_solve(3, link, 6, 0, frame, known) > 0, "rooms that do not meet are reported");

    /* A man in the third room, drawn while the camera is in one room, then in
       another: in the common system he stands in one place. */
    float place[12], seen[2][12], want[12];
    placement_at(0.4f, 1.0f, 0.0f, 2.0f, place);
    rooms_compose(truth[2], place, want);
    for (int camera = 0; camera < 2; camera++) {
        float back[12], drawn[12];
        rooms_invert(truth[camera], back);
        rooms_compose(back, want, drawn);
        rooms_compose(truth[camera], drawn, seen[camera]);
    }
    check(same(seen[0], want, 12) && same(seen[1], want, 12), "the camera changing rooms moves nothing");

    /* What hangs on him is told relative to his place in his own room. */
    float hip[12], relative[12], back[12], hung[12], shown[12];
    placement_at(0.2f, 0.1f, 1.0f, -0.2f, hip);
    rooms_compose(want, hip, hung);
    rooms_invert(want, back);
    rooms_compose(back, hung, relative);
    rooms_compose(place, relative, shown);
    rooms_compose(truth[2], shown, shown);
    check(same(shown, hung, 12), "the backpack sits on the body");

    /* A blast or a bullet in another room lands where it looks. */
    const float there[3] = { 1.0f, 0.5f, 2.0f };
    float common[3], across[3];
    rooms_point(truth[2], there, common);
    rooms_point(link[3].m, there, across);
    rooms_point(truth[1], across, across);
    check(same(common, across, 3), "one point is one point from either side of a doorway");
}

/* The player's settings: a file that is not there, rubbish, the bounds, and
   what multipliers of 0 and 2 do. */
/* A settings file with exactly this in it. */
void write_file(const wchar_t* path, const char* text) {
    FILE* file = nullptr;
    _wfopen_s(&file, path, L"wb");
    check(file != nullptr, "the test can write a settings file");
    if (file) {
        fputs(text, file);
        fclose(file);
    }
    /* Windows keeps the last .ini file it read in memory. */
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path);
}

/* The scenes are measured with weapons at their own strength and a short blast
   animation, whatever the player starts with: a file for a test says so for
   anything it leaves out. */
void write_ini(const wchar_t* path, const char* text) {
    static const wchar_t* const kBase[][3] = {
        { L"Impulse", L"All", L"1.0" }, { L"Explosion", L"AnimationTime", L"0.1" }
    };
    write_file(path, text);
    for (int i = 0; i < 2; i++) {
        wchar_t set[16];
        if (!GetPrivateProfileStringW(kBase[i][0], kBase[i][1], L"", set, 16, path))
            WritePrivateProfileStringW(kBase[i][0], kBase[i][1], kBase[i][2], path);
    }
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path);
}

/* What a player starts with. */
void defaults(const char* what) {
    check(!config_weapon_physics(), "weapon physics defaults to off");
    check(!config_prone_fire(), "prone fire defaults to off");
    bool push = true;
    for (int i = 0; i < 16; i++)
        push = push && config_push(i) == 2.5f;
    bool rest = !config_log() && config_high_fps_fix() && !config_shoot_dodge() && !config_active_ragdoll()
        && config_jump_height(0) == 1.0f && config_jump_height(1) == 2.0f
        && !config_knockdown() && !config_grenade_impact() && !config_any_blast(0) && !config_any_blast(1)
        && config_weight() == 1.0f && config_gravity() == 1.0f
        && config_blast_time() == 0.2f && config_burn_time() == 2.5f;
    if (!push || !rest)
        printf("  defaults from %s\n", what);
    check(push, "every weapon starts at 2.5");
    check(rest, "defaults enable high FPS correction, keep ordinary height and double shoot dodge height");
}

void jump_heights(const wchar_t* path) {
    for (int set : {0, 70, 140, 210}) {
        for (int id = 26; id <= 33; ++id)
            check(jump_kind(set + id) == JumpShootDodge, "all shoot dodge directions use the same height");
        for (int id = 38; id <= 41; ++id)
            check(jump_kind(set + id) == JumpNormal, "standing and moving jumps use ordinary height");
        for (int id : {18, 20, 25, 34, 37, 42, 43})
            check(jump_kind(set + id) == JumpNone, "rolls, recovery, falls and landings keep native motion");
    }
    check(jump_kind(-1) == JumpNone && jump_kind(308) == JumpNone, "ignore unknown animation sets");
    write_ini(path, "[PhysicsFixes]\r\nHighFPSFix=0\r\nJumpHeight=1.0\r\nShootDodgeHeight=1.3\r\n");
    config_load(path);
    check(!config_high_fps_fix() && !config_shoot_dodge() && config_jump_height(1) == 1.3f,
        "jump heights work without the FPS fix or wall reactions");
    check(jump_velocity(0.f, 7.5f, config_jump_height(0)) == 7.5f, "a regular jump stays unchanged");
    float v = jump_velocity(0.f, 4.5f, config_jump_height(1));
    check(fabsf(v*v / (4.5f*4.5f) - 1.3f) < 1.e-6f, "a shoot dodge gains 30 percent in free height");
    check(fabsf(jump_velocity(-1.f, 3.5f, 1.3f) - (v - 1.f)) < 1.e-6f &&
        jump_velocity(2.f, -1.f, 1.3f) == -1.f, "only new upward motion is scaled");
    write_ini(path, "[PhysicsFixes]\r\nHighFPSFix=1\r\nJumpHeight=0,64\r\nShootDodgeHeight=bad\r\n");
    config_load(path);
    check(config_high_fps_fix() && fabsf(jump_velocity(0.f, 7.5f, config_jump_height(0)) - 6.f) < 1.e-5f &&
        config_jump_height(1) == 2.f, "an invalid shoot dodge height falls back to double height");
    write_ini(path, "[PhysicsFixes]\r\nShootDodgeHeight=1.0\r\n");
    config_load(path);
    check(config_jump_height(1) == 1.f, "explicit original shoot dodge height overrides the default");
    write_ini(path, "[PhysicsFixes]\r\nJumpHeight=99\r\nShootDodgeHeight=-1\r\n");
    config_load(path);
    check(config_jump_height(0) == 2.f && config_jump_height(1) == 0.25f, "jump height settings stay in range");
    printf("jump heights checked, shoot dodge x1.3 launch speed %.4f m/s\n", v);
}

void jump_timing() {
    JumpRise rise = {};
    for (float fps : {25.f, 30.f, 60.f, 90.f, 120.f, 144.f, 165.f, 240.f, 360.f}) {
        for (float scale : {1.f, 0.446f, 0.2f}) {
            for (float velocity : {3.f, 4.5f, 6.f, 7.5f, jump_velocity(0, 4.5f, 2.f), jump_velocity(0, 7.5f, 2.f)}) {
                for (float gravity : {0.f, -0.006f, -4.f, -6.154f, -20.f}) {
                    // Launch during a split or whole frame, then alternate short and long steps.
                    const float frame = scale / fps, dt = frame * (fps == 144 || fps == 360 ? 1.f : 0.5f);
                    const float dy = dt * (velocity + 0.5f * gravity * dt);
                    float y = jump_takeoff(&rise, frame, 1.f / fps, dt, velocity, gravity, dy);
                    if (fps <= 60.f) {
                        check(y == dy && rise.remaining == 0.f, "short animation slices at low FPS are untouched");
                        continue;
                    }
                    const float ref = scale / 60.f;
                    check(fabsf(y - ref * (velocity + 0.5f * gravity * ref)) < 1.e-6f,
                        "the first upward sweep has 60 Hz clearance");
                    float v = velocity + gravity * dt;
                    for (int i = 0; v > 0.f; i++) {
                        float h = fminf(i % 2 ? 1.f / 75.f : 0.4f / 240.f, v / 20.f);
                        float native = h * (v - 10.f * h);
                        float adjusted = jump_continue(&rise, h, native);
                        check(adjusted >= 0.f && adjusted <= native, "no second kick on a change of FPS or slow motion");
                        y += adjusted;
                        if (h >= v / 20.f)
                            break;
                        v -= 20.f * h;
                    }
                    // Compare with a game running at 60 FPS on the same
                    // slope. Only the launch slice uses projected gravity.
                    float slice = ref * (dt / frame);
                    float next = velocity + gravity * slice;
                    float expected = slice * (velocity + 0.5f * gravity * slice) + next * next / 40.f;
                    check(fabsf(y - expected) < 0.0001f, "a free jump reaches the reference apex");
                }
            }
        }
    }
    check(jump_takeoff(&rise, 0.003f, 0.003f, 0.003f, 7.5f, 0.314f, 0.0225014f) > 0.125f,
        "a slight positive projection at takeoff retains floor clearance");
    check(jump_takeoff(&rise, 0.003f, 0.003f, 0.003f, 7.5f, 2.f, 0.022509f) == 0.022509f,
        "an upward external force keeps its native step");
    jump_takeoff(&rise, 0.005f, 0.005f, 0.005f, 4.5f, -20.f, 0.02225f);
    check(rise.advance > 0 && jump_continue(&rise, 0.005f, -0.01f) == -0.01f &&
        jump_continue(&rise, 0.005f, 0.02f) == 0.02f, "a ceiling stops the adjustment");
    check(jump_takeoff(&rise, 0.f, 0.f, 0.f, 4.5f, -20.f, 0.f) == 0.f,
        "pause leaves the player in place");
    printf("high fps jump timing checked at 25 to 360 fps\n");
}

void physics_timing() {
    ragdoll_drop_all();
    RagdollWorldState state{};
    for (float dt : {1.f / 179, 1.f / 239, 0.446f / 240, 0.00008f}) {
        ragdoll_advance(0.25f); // catch-up limit discards a long stall
        check(ragdoll_world_state(&state) && state.ahead == 0, "a stall leaves no catch-up backlog");
        for (int i = 0; i < 600; ++i)
            ragdoll_advance(dt);
        ragdoll_advance(0);
        check(ragdoll_world_state(&state) && state.ahead >= -0.0001f && state.ahead < 1.f / 60 &&
            fabsf(remainderf(600 * dt + state.ahead, 1.f / 60)) < 0.00001f,
            "small frame remainders accumulate across high FPS and slow motion");
    }
}

/* How high a grenade tosses a lying body with the given settings. */
float tossed(const wchar_t* path, const char* text) {
    write_ini(path, text);
    config_load(path);
    kill("corpse for a grenade", 3, "Torso", 1);
    float home[12], pelvis[3];
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    game_bone_point(&g_actor[0], "Pelvis", pelvis);
    float center[3] = { pelvis[0], kFloor + 0.1f, pelvis[2] - 1.5f };
    policy_before_explosion(BLAST_EXPLOSION, nullptr);
    policy_after_explosion(BLAST_EXPLOSION, 13, center, 5.0f);
    float low = pelvis[1], top = pelvis[1];
    for (int frame = 0; frame < frames(3.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        top = pelvis[1] > top ? pelvis[1] : top;
    }
    return top - low;
}

/* A man killed by a grenade, with the game's animation carrying him at 2 m/s:
   when the bodies take over, and how fast the pelvis goes just after. */
void takeover(const wchar_t* path, const char* text, float& when, float& speed) {
    write_ini(path, text);
    config_load(path);
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    float home[12], pelvis[3], before[3] = { 0, 0, 0 };
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    float center[3] = { 0.0f, kFloor + 0.1f, -23.905f - 1.5f };
    policy_before_explosion(BLAST_EXPLOSION, nullptr);
    policy_on_death(&g_actor[0]);
    policy_after_explosion(BLAST_EXPLOSION, 13, center, 5.0f);
    RagdollState s = {};
    ragdoll_state(&g_actor[0], &s);
    when = s.built ? 0.0f : -1.0f;
    speed = 0.0f;
    int after = 0;
    for (int frame = 0; frame < frames(4.0f) && after < frames(0.1f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        ragdoll_state(&g_actor[0], &s);
        if (!s.built)
            home[11] += 2.0f / g_fps;
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        if (s.built) {
            if (when < 0.0f)
                when = (float)(frame + 1) / g_fps;
            if (after)
                speed = dist(pelvis, before) * g_fps;
            after++;
        }
        memcpy(before, pelvis, sizeof before);
    }
}

/* What happens to a man while he burns, or how he came to die. */
enum Burn { kLeft, kShot, kGrenade, kMoreFire, kFlamesAfter, kBurnedOut, kShotInFire };

/* A man killed by fire: when the bodies take over, and in `rose` how high the
   pelvis goes above where it stood. */
float burnt(const wchar_t* path, const char* text, Burn what, float& rose) {
    write_ini(path, text);
    config_load(path);
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    float home[12], pelvis[3], start[3];
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    game_bone_point(&g_actor[0], "Pelvis", start);
    float center[3] = { 0.0f, kFloor + 0.1f, -23.905f - 1.5f };
    static int fatal;
    fatal = 0;
    policy_set_wound_handler([](void* actor,int part,const float*,const float*,int weapon,
                                float damage,int dead,const float*) {
        if (weapon != WOUNDS_FATAL_FIRE) return;
        check(actor==&g_actor[0] && part==kHead && dead && damage==0,
              "only the fire death requests a cosmetic head burn");
        ++fatal;
    });
    if (what == kBurnedOut || what == kShotInFire) {
        /* A tick of his own burning, then the death outside any blast. */
        policy_on_bullet(&g_actor[0], &g_actor[0], 0, 10.0f, 5.0f, 2, "");
        if (what == kShotInFire)
            policy_on_bullet(&g_actor[0], game_player(), 0, 5.0f, 40.0f, 0, "Torso");
        policy_on_death(&g_actor[0]);
    } else {
        policy_before_explosion(BLAST_FIRE, nullptr);
        policy_on_death(&g_actor[0]);
        policy_after_explosion(BLAST_FIRE, 12, center, 5.0f);
    }
    policy_set_wound_handler(nullptr);
    check(fatal==(what!=kShotInFire), "fire death marks the head, gunshot while burning does not");
    RagdollState s = {};
    ragdoll_state(&g_actor[0], &s);
    float when = s.built ? 0.0f : -1.0f;
    rose = 0.0f;
    for (int frame = 0; frame < frames(5.0f); frame++) {
        if (frame == frames(0.5f)) {
            if (what == kShot)
                policy_on_bullet(&g_actor[0], game_player(), 1, 0.0f, 10.0f, 0, "Torso");
            if (what == kGrenade) {
                policy_before_explosion(BLAST_EXPLOSION, nullptr);
                policy_after_explosion(BLAST_EXPLOSION, 13, center, 5.0f);
            }
            if (what == kMoreFire) {
                policy_before_explosion(BLAST_FIRE, nullptr);
                policy_after_explosion(BLAST_FIRE, 12, center, 5.0f);
            }
            if (what == kFlamesAfter)
                policy_on_bullet(&g_actor[0], &g_actor[0], 1, 0.0f, 5.0f, 2, "");
        }
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        if (s.built && when < 0.0f)
            when = (float)(frame + 1) / g_fps;
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        rose = pelvis[1] - start[1] > rose ? pelvis[1] - start[1] : rose;
    }
    return when;
}

/* The burning animation plays first, as long as the player has set. */
void burning(const wchar_t* path) {
    static const char* const kUsual = "[Molotov]\r\n";
    float rose[9], when[9];
    when[0] = burnt(path, kUsual, kLeft, rose[0]);
    when[1] = burnt(path, "[Molotov]\r\nAnimationTime=0\r\n", kLeft, rose[1]);
    when[2] = burnt(path, "[Molotov]\r\nAnimationTime=4\r\n", kLeft, rose[2]);
    when[3] = burnt(path, kUsual, kShot, rose[3]);
    when[4] = burnt(path, kUsual, kGrenade, rose[4]);
    when[5] = burnt(path, kUsual, kMoreFire, rose[5]);
    when[6] = burnt(path, kUsual, kFlamesAfter, rose[6]);
    when[7] = burnt(path, kUsual, kBurnedOut, rose[7]);
    when[8] = burnt(path, kUsual, kShotInFire, rose[8]);
    printf("  burning: ragdoll after %.2f, set 0 %.2f, set 4 %.2f, shot %.2f, grenade %.2f, more fire %.2f, "
        "flames %.2f, burned out %.2f, shot in the fire %.2f s\n",
        when[0], when[1], when[2], when[3], when[4], when[5], when[6], when[7], when[8]);
    check(when[0] > 2.4f && when[0] < 2.7f, "he burns before he drops");
    check(rose[0] < 0.1f, "and the Molotov's burst is long over by then");
    check(when[1] >= 0.0f && when[1] < 0.05f, "with no time set he drops at once");
    check(when[2] > 3.9f && when[2] < 4.2f, "the set time is kept");
    check(when[3] > 0.45f && when[3] < 0.65f, "a bullet drops a burning man");
    check(when[4] > 0.45f && when[4] < 0.65f && rose[4] > 0.3f, "a grenade throws him out of the flames");
    check(when[5] > 2.4f && when[5] < 2.7f, "another Molotov does not");
    check(when[6] > 2.4f && when[6] < 2.7f, "nor do the flames on him");
    check(when[7] > 2.4f && when[7] < 2.7f, "who dies of his burns burns too");
    check(when[8] >= 0.0f && when[8] < 0.05f, "who is shot while burning just falls");
}

/* Weight, gravity and the animation time change what the bodies do. */
void body_settings(const wchar_t* path) {
    float usual = tossed(path, "[Impulse]\r\n");
    float heavy = tossed(path, "[Body]\r\nWeight=2\r\n");
    float hard = tossed(path, "[Body]\r\nGravity=2\r\n");
    float light = tossed(path, "[Body]\r\nGravity=0.5\r\n");
    printf("  toss: usual %.2f, weight 2 %.2f, gravity 2 %.2f, gravity 0.5 %.2f\n", usual, heavy, hard, light);
    check(heavy < usual * 0.6f, "a heavy body is tossed less");
    check(hard < usual * 0.75f, "strong gravity keeps it lower");
    check(light > usual * 1.3f, "weak gravity lets it float higher");

    float when[3], speed[3];
    takeover(path, "[Explosion]\r\nAnimationTime=0\r\n", when[0], speed[0]);
    takeover(path, "[Explosion]\r\nAnimationTime=0.1\r\n", when[1], speed[1]);
    takeover(path, "[Explosion]\r\nAnimationTime=1\r\n", when[2], speed[2]);
    printf("  takeover after %.2f, %.2f, %.2f s at %.1f, %.1f, %.1f m/s\n", when[0], when[1], when[2],
        speed[0], speed[1], speed[2]);
    check(when[0] == 0.0f && speed[0] > 3.0f, "with no animation the blast throws the body at once");
    check(when[1] > 0.08f && when[1] < 0.2f, "the usual animation is a short one");
    check(when[2] > 0.95f && when[2] < 1.1f, "a long animation plays for its time");
    check(speed[2] < 3.0f && speed[2] < speed[1] - 1.0f, "and the blast does not throw him a second time");
    burning(path);
}

/* Twist both thighs in opposite directions without moving the lower legs.
   A tuck around each thigh's own X axis can now cross the legs. */
void twist_thighs(Actor& a) {
    for (int i : { 2, 6 }) {
        float s = i == 2 ? -1.0f : 1.0f;
        float turn[] = { 0,s,0, -s,0,0, 0,0,1, 0,0,0 }, back[12];
        rooms_invert(turn, back);
        mul(a.node[i].local, turn, a.node[i].local);
        mul(back, a.node[i + 1].local, a.node[i + 1].local);
    }
}

float leg_spacing(const Node* nodes, int joint) {
    auto axis = [](const float* m) { return V{ m[9], m[10], m[11] }; };
    auto position = [&](int hip) {
        float m[12];
        memcpy(m, nodes[hip].local, sizeof m);
        for (int i = 1; i <= joint; ++i)
            mul(m, nodes[hip + i].local, m);
        return axis(m);
    };
    V right = unit(axis(nodes[6].local) - axis(nodes[2].local));
    return dot(position(6) - position(2), right);
}

// A leading hand reaches the desk or wall at the controller's stop.
// In the narrow pose both shoes cross before the mod tucks the legs.
void dive_stance(Actor& a, bool narrow) {
    float pos[kNodes][3], world[kNodes][12];
    for (int i = 0; i < kNodes; ++i)
        memcpy(pos[i], g_template[i].pos, 12);
    const float arm[][3] = { {-0.14f,0.98f,0.106f}, {-0.09f,0.76f,0.33f} };
    memcpy(pos[node_index("LoArm-L")], arm, sizeof arm);
    if (narrow) {
        for (int hip : { 2, 6 }) {
            float side = hip == 6 ? 1.0f : -1.0f;
            pos[hip + 1][0] = 0.045f * side;
            pos[hip + 2][0] = -0.02f * side;
            pos[hip + 3][0] = -0.035f * side;
        }
    }
    skeleton_world(pos, world);
    set_pose(a, world);
    if (narrow)
        twist_thighs(a);
}

// Weapons are separate models. The engine requests their mount transforms
// in player space before drawing the animated body.
void held_item(Actor& a, const char* node, const char* mount, float drawn[12]) {
    float back[12], relative[12];
    world_of(a, node_index(node), drawn);
    rooms_invert(a.top, back);
    mul(back, drawn, relative);
    check(!dive_attachment(&g_actor[1], mount, a.top, relative), "another character's weapon stays put");
    check(!dive_attachment(&a, "Head", a.top, relative), "only the grip is corrected");
    dive_attachment(&a, mount, a.top, relative);
    mul(a.top, relative, drawn);
}

// Rotate a real-length skeleton into a horizontal dive. With an outstretched
// arm the fingers lead the head. Both reach the wall well before the stock
// standing capsule does. Measure actual world travel on the animated hand.
float horizontal_impact(Actor& a, float speed, float slide, bool reaching, float dt) {
    float pos[kNodes][3], world[kNodes][12];
    for (int i = 0; i < kNodes; ++i)
        memcpy(pos[i], g_template[i].pos, 12);
    if (reaching) {
        pos[15][1] = 1.67f;
        pos[16][1] = 1.92f;
        pos[17][1] = 2.00f;
    }
    skeleton_world(pos, world);
    set_pose(a, world);
    a.alive_dead = false;
    float prone[] = { 1,0,0, 0,0,1, 0,-1,0, 0,0.975f,-0.90f };
    mul(prone, a.node[0].local, a.node[0].local);
    g_wall_z = 2.0f;
    g_far_wall = 0;
    g_desk = false;
    float at[] = { 0, kFloor + 0.975f, 0 }, shift[3];
    int impact = -1;
    float origin = 0, travel = 0, gap = 1, twist = 0, grip = 0;
    Node original[kNodes];
    memcpy(original, a.node, sizeof original);
    bool simulated = false;
    float scanOffset = 0;
    dive_animation(&a, 28, 28);
    for (int frame = 0; dt * frame < 1.45f; ++frame) {
        at[2] = fminf(1.52f, at[2] + speed * dt);
        at[0] += slide * dt;
        if (dive_frame(&a, at, dt, 1, shift)) {
            if (impact < 0) {
                impact = frame;
                check(at[2] < 1.18f, "a horizontal dive contacts the wall before the upright capsule");
            }
            check(std::abs(shift[0]) < 0.0001f && shift[1] == 0, "body contact preserves the tangential velocity");
            at[2] += shift[2];
        }
        placement_at(0, at[0], kFloor, at[2], a.top);
        float mount[12], left[12], drawn[12], hips[12];
        held_item(a, "Gun", "gun", mount);
        held_item(a, "Hand-L", "hand-l", left);
        world_of(a, 1, hips);
        float wrist[12];
        world_of(a, 16, wrist);
        int scans = g_handScans;
        dive_draw(a.top, a.top);
        simulated |= active::running();
        check(!ragdoll_has(&a), "active ragdoll leaves the living player out of corpse physics");
        check(!ragdoll_restore_corpse_pose(&a), "living knockdowns keep their native shadows");
        world_of(a, 13, drawn);
        for (int k = 0; k < 12; ++k)
            grip = fmaxf(grip, std::abs(drawn[k] - left[k]));
        world_of(a, 1, drawn);
        for (int k = 0; k < 9; ++k)
            twist = fmaxf(twist, std::abs(drawn[k] - hips[k]));
        world_of(a, 17, drawn);
        for (int k = 0; k < 9; ++k)
            grip = fmaxf(grip, std::abs(drawn[k] - mount[k]));
        grip = fmaxf(grip, dist(drawn + 9, mount + 9));
        if (impact == frame) {
            origin = drawn[11];
            // The hand can already have rebounded 10 cm by the first
            // rendered frame after impact at 30 Hz. Start at the exact
            // fingertip contact on the plane in this fixed test pose.
            if (reaching) {
                float finger = 0.08f * (pos[16][1] - pos[15][1]) / dist(pos[16], pos[15]);
                origin = g_wall_z - 0.110f - finger + (pos[17][1] - pos[16][1]);
            }
        }
        if (impact >= 0)
            travel = origin - drawn[11];
        world_of(a, 19, drawn);
        gap = fminf(gap, g_wall_z - drawn[11] - 0.22f);
        world_of(a, 16, drawn);
        if (g_handScans != scans) {
            check(dist(g_scanHand, drawn + 9) < 0.0002f, "equipment filtering tracks the actual rendered wrist");
            scanOffset = fmaxf(scanOffset, dist(wrist + 9, drawn + 9));
        }
        gap = fminf(gap, g_wall_z - drawn[11] - 0.15f);
        dive_remove(a.top);
        check(!memcmp(original, a.node, sizeof original), "every simulated joint returns to animation after drawing");
        if (impact >= 0 && dt * (frame - impact) >= 0.5f)
            break;
    }
    check(simulated == !!config_active_ragdoll(), "only opted-in hits start the live Jolt rig");
    if (simulated) {
        if (reaching && speed == 6 && dt < 0.01f)
            check(scanOffset > 0.22f, "a strong recoil carries the grip outside the stock equipment filter radius");
        check(active::running(), "solver remains stable throughout the reaction");
        if (reaching) {
            dive_animation(&a, 34, -1);
            for (int frame = 0; frame < 40 && dive_active(); ++frame)
                check(!dive_frame(&a, at, 0.01f, 1, shift), "getting up cannot push the controller");
        } else {
            a.alive_dead = true;
            dive_frame(&a, at, dt, 1, shift);
            a.alive_dead = false;
        }
        check(!dive_active() && !active::running(), "getting up or dying releases all live bodies");
    }
    dive_reset();
    printf("  horizontal impact %.1f + %.1f: dt %.4f gap %.4f travel %.4f turn %.4f grip %.6f\n",
        speed, slide, dt, gap, travel, twist, grip);
    check(impact >= 0 && gap >= 0.0f && gap < 0.09f, "head and hands make contact without entering the wall");
    check(grip < 0.0001f, "the impulse keeps the weapon attached on a horizontal dive");
    if (reaching)
        check(twist > 0.01f, "off-centre contact turns the hips");
    return travel;
}

// Verify the rendered segment independently of the sweep and its log.
bool crosses_ledge(V elbow, V wrist) {
    for (const auto& t : kLedge) {
        V a{ t[0], t[1], t[2] }, b{ t[3], t[4], t[5] }, c{ t[6], t[7], t[8] };
        V n = cross(b - a, c - a);
        float s = dot(elbow - a, n), e = dot(wrist - a, n);
        if (s * e >= 0)
            continue;
        V p = elbow + (wrist - elbow) * (s / (s - e));
        if (dot(cross(b - a, p - a), n) >= 0 && dot(cross(c - b, p - b), n) >= 0 &&
            dot(cross(a - c, p - c), n) >= 0)
            return true;
    }
    return false;
}

void arm_at_edge(Actor& a) {
    float pos[kNodes][3], world[kNodes][12];
    for (int i = 0; i < kNodes; ++i)
        memcpy(pos[i], g_template[i].pos, 12);
    // Approximate the logged arm trajectory. The hand is already beyond
    // the plane when the elbow reaches the edge, so retracting must remain possible.
    float arm[][3] = { {0.21f,0.55f,0.45f}, {0.393f,0.321f,0.607f}, {0.68f,0.27f,0.55f} };
    memcpy(pos[11], arm, sizeof arm);
    skeleton_world(pos, world);
    set_pose(a, world);
    a.alive_dead = false;
    g_ledge = true;
    dive_animation(&a, 168, 168);
    float at[] = { -1.72f, -2.44f, -14.75f }, shift[3];
    int clipped = 0, uncorrected = 0;
    float grip = 0, largest = 0;
    for (int i = 0; i < 145; ++i) {
        at[0] += 0.002f;
        at[1] -= 0.001f;
        at[2] += 0.005f;
        V base = { -1.72f + 0.002f*(i+1), at[1]-0.975f, -14.75f + 0.005f*(i+1) };
        uncorrected += crosses_ledge(base + V{0.393f,0.321f,0.607f}, base + V{0.68f,0.27f,0.55f});
        if (dive_frame(&a, at, 0.001f, 1, shift)) {
            largest = fmaxf(largest, std::sqrt(shift[0]*shift[0] + shift[2]*shift[2]));
            at[0] += shift[0];
            at[2] += shift[2];
        }
        placement_at(0, at[0], at[1] - 0.975f, at[2], a.top);
        float left[12], elbow[12], hand[12];
        held_item(a, "Hand-L", "hand-l", left);
        dive_draw(a.top, a.top);
        world_of(a, 12, elbow);
        world_of(a, 13, hand);
        clipped += crosses_ledge({elbow[9],elbow[10],elbow[11]}, {hand[9],hand[10],hand[11]});
        grip = fmaxf(grip, dist(left + 9, hand + 9));
        dive_remove(a.top);
    }
    printf("  ledge: arm through geometry %d frames raw, %d corrected, grip %.6f, largest step %.5f\n",
        uncorrected, clipped, grip, largest);
    check(uncorrected > 0 && clipped == 0 && grip < 0.0001f, "the forearm clears an edge without losing the grip");
    check(largest < 0.025f, "the edge does not jerk the player sideways");
    dive_reset();
    g_ledge = false;
}

// The controller passes the edge of a doorway, with the toe on the other
// side of its plane. The entire leg clears the edge. Projecting the toe
// onto the panel used to report 0.7366 + 0.08 = 0.8166 m of penetration.
void clear_doorway(Actor& a, float dt) {
    make_actor(a);
    a.alive_dead = false;
    float prone[] = { 1,0,0, 0,0,-1, 0,1,0, 0,0.975f,0.9f };
    mul(prone, a.node[0].local, a.node[0].local);
    g_wall_z = 2.0f;
    g_door_edge = true;
    float at[] = { 0, kFloor + 0.975f, 0 }, shift[3], toe[12];
    placement_at(0.51f, 0, kFloor, 0, a.top);
    world_of(a, node_index("Toe-L"), toe);
    at[2] = g_wall_z + 0.7366f - toe[11];
    check(at[2] < g_wall_z && toe[9] > 0.33f, "the toe projects onto the opposite side of the door frame");
    dive_animation(&a, 26, 26);
    dive_frame(&a, at, dt, 1, shift);
    placement_at(0.51f, 0, kFloor, at[2], a.top);
    Node original[kNodes];
    memcpy(original, a.node, sizeof original);
    dive_draw(a.top, a.top);
    check(!memcmp(original, a.node, sizeof original), "passing a door frame does not fold the leg");
    dive_remove(a.top);
    int moved = dive_frame(&a, at, dt, 1, shift);
    printf("  doorway: projected depth %.4f, unwanted displacement %.4f\n",
        toe[11] + at[2] - g_wall_z + 0.08f, moved ? shift[2] : 0);
    check(!moved, "a toe beyond a doorway does not push the player through it");
    dive_reset();
    g_door_edge = false;
}

// Sliding past a wall feet first may require a positional correction even
// though the centre is moving parallel to it. Do not bounce or bend the gun.
void feet_clearance(Actor& a, float dt) {
    make_actor(a);
    a.alive_dead = false;
    float prone[] = { 1,0,0, 0,0,-1, 0,1,0, 0,0.975f,0.9f };
    mul(prone, a.node[0].local, a.node[0].local);
    float at[] = { 0, kFloor + 0.975f, 1.09f }, shift[3];
    Node original[kNodes];
    memcpy(original, a.node, sizeof original);
    int corrections = 0;
    dive_animation(&a, 26, 26);
    for (int i = 0; i < 12; ++i) {
        at[0] += 4 * dt;
        if (dive_frame(&a, at, dt, 1, shift)) {
            ++corrections;
            check(shift[2] < 0 && shift[0] == 0 && shift[1] == 0, "only correct penetration");
            at[2] += shift[2];
        }
        placement_at(0, at[0], kFloor, at[2], a.top);
        dive_draw(a.top, a.top);
        float toe[12];
        world_of(a, node_index("Toe-L"), toe);
        check(toe[11] + 0.08f <= g_wall_z, "the foot clears the wall on the first draw and stays clear");
        dive_remove(a.top);
        check(!memcmp(original, a.node, sizeof original), "the toe correction leaves the next animation intact");
    }
    check(corrections == 0, "a sliding foot can fold clear without moving the controller");
    dive_reset();
}

// Move just the skeleton across the plane, fast enough that the toe no
// longer overlaps the thin wall at the end of the step.
void foot_swing(Actor& a, float dt, bool firstDraw) {
    make_actor(a);
    a.alive_dead = false;
    float original[12];
    memcpy(original, a.node[0].local, 48);
    float at[] = { 0, kFloor + 0.975f, 1.26f }, shift[3];
    placement_at(0, at[0], kFloor, at[2], a.top);
    dive_animation(&a, 26, 26);
    float closest = 0;
    for (int i = firstDraw ? 1 : 0; i < 4; ++i) {
        float c = i == 0 ? 0.8f : 0, s = i == 0 ? 0.6f : 1;
        float turn[] = { 1,0,0, 0,c,-s, 0,s,c, 0,0.975f-0.9f*c,0.9f*s };
        mul(turn, original, a.node[0].local);
        if (dive_frame(&a, at, dt, 1, shift)) {
            at[0] += shift[0];
            at[2] += shift[2];
            placement_at(0, at[0], kFloor, at[2], a.top);
        }
        float raw[12], drawn[12];
        world_of(a, node_index("Toe-L"), raw);
        if (i == 1)
            check(raw[11] > g_wall_z + 0.105f, "the animated foot crosses the entire contact shell");
        dive_draw(a.top, a.top);
        world_of(a, node_index("Toe-L"), drawn);
        closest = fmaxf(closest, drawn[11] + 0.08f);
        dive_remove(a.top);
    }
    printf("  swing: first draw %d, foot clearance %.4f\n", firstDraw, g_wall_z - closest);
    check(closest <= g_wall_z, "a fast animated toe cannot change sides across a thin wall");
    dive_reset();
}

/* Keep driving Max into the wall as the stock animation does. Motion is
   sampled at the game's slow-motion rate even on a fast renderer. */
void dive_off_porch(Actor& a, float dt) {
    g_porch = true;
    for (bool wall : {false, true}) {
        g_wall_z = wall ? 3.60f : 0;
        make_actor(a);
        a.alive_dead = false;
        dive_animation(&a, 28, 28);
        float at[] = {0, kFloor + 1.975f, 0}, shift[3];
        float first = 0;
        for (int i = 0; i * dt < 0.66f; ++i) {
            float t = (i + 1) * dt;
            at[2] += dt * 5.0f;
            at[1] = kFloor + 1.975f - fminf(1, fmaxf(0, t - 0.19f) * 2.5f);
            if (dive_frame(&a, at, dt, t >= 0.22f, shift)) {
                if (!first)
                    first = at[2];
                at[2] += shift[2];
            }
            placement_at(0, 0, at[1] - 0.975f, at[2], a.top);
            dive_draw(a.top, a.top);
            dive_remove(a.top);
        }
        printf("  porch wall %d: first correction %.3f end %.3f\n", wall, first, at[2]);
        check(wall ? first > 2.55f && first < 3.25f : first == 0 && at[2] > 3.29f,
            "dive clears takeoff edge but still collides with the wall ahead");
        dive_reset();
    }
    g_porch = false;
    g_wall_z = 0;
}

// Sideways dodge along a crate. Slow motion starts just before or after
// the hips pass the corner, with the trailing wrist still inside the box.
template<int Side>
void dive_past_crate(Actor& a, float dt, float startX) {
    g_profile_triangles = [](void*, float* out, int capacity) {
        const float box[][9] = {
            {0,2,0, 2,0,0, 0,0,0}, {0,2,0, 2,2,0, 2,0,0},
            {0,0,0, 0,2,2, 0,2,0}, {0,0,0, 0,0,2, 0,2,2},
            {-2,0,-3, -2,3,-3, -2,3,2}, {-2,0,-3, -2,3,2, -2,0,2}
        };
        int count = std::min(capacity, int(sizeof box / sizeof box[0]));
        memcpy(out, box, count * sizeof box[0]);
        for (int i = 0; i < count * 9; i += 3)
            out[i] *= Side;
        return count;
    };
    float pos[kNodes][3], world[kNodes][12];
    for (int i = 0; i < kNodes; ++i)
        memcpy(pos[i], g_template[i].pos, 12);
    const float arm[][3] = {
        {Side * 0.19f, 1.20f, 0.12f}, {Side * 0.28f, 0.92f, 0.31f}, {Side * 0.24f, 0.75f, 0.63f}
    };
    memcpy(pos[node_index(Side > 0 ? "UpArm-R" : "UpArm-L")], arm, sizeof arm);
    skeleton_world(pos, world);
    set_pose(a, world);
    a.alive_dead = false;
    dive_animation(&a, 28, 28);
    float at[] = {0, 0.99f, -0.495f}, shift[3];
    int start = int(0.21f / dt);
    float first = 0;
    for (int i = -start; i * dt < 0.45f; ++i) {
        at[0] = Side * (startX - 5.0f * i * dt);
        if (dive_frame(&a, at, dt, i >= 0, shift)) {
            at[2] += shift[2];
            if (Side * shift[0] > 0.0001f) {
                first = -Side * at[0];
                break;
            }
        }
        if (Side * at[0] > -1.40f)
            check(!active::running(), "passing a corner does not trigger active ragdoll");
        placement_at(0, at[0], at[1] - 0.975f, at[2], a.top);
        dive_draw(a.top, a.top);
        dive_remove(a.top);
    }
    printf("  crate side %d dt %.4f: first brake %.3f, clearance %.3f\n", Side, dt, first, -at[2]);
    check(first >= 1.55f && first < 1.65f + 5.0f * dt,
        "a trailing wrist clears the crate and the leading arm stops at the wall within one frame");
    check(at[2] < -0.60f, "the front of the crate still pushes the hand clear");
    dive_reset();

    // Keep only the side panel. Approach its exposed edge with the same
    // wrist while the hips drift slightly away from the plane.
    g_profile_triangles = [](void*, float* out, int capacity) {
        const float side[] = {0,0,0, 0,0,2, 0,2,0};
        if (!capacity)
            return 0;
        memcpy(out, side, sizeof side);
        return 1;
    };
    dive_animation(&a, 28, 28);
    float brake = 0;
    for (int i = 0; i * dt < 0.11f; ++i) {
        at[0] = -Side * (0.20f + 0.01f * i * dt);
        at[2] = -1.0f + 5.0f * i * dt;
        if (dive_frame(&a, at, dt, 1, shift) && shift[2] < -0.0001f) {
            brake = -at[2];
            break;
        }
        placement_at(0, at[0], at[1] - 0.975f, at[2], a.top);
        dive_draw(a.top, a.top);
        dive_remove(a.top);
    }
    check(brake > 0.60f, "a hand approaching an exposed edge still stops the dive");
    dive_reset();
    g_profile_triangles = nullptr;
}

// The engine stops the upright controller just short of the wall.
// The tucked pose still has space. The next animation can reach it.
void delayed_dive_contact(Actor& a, float dt) {
    g_wall_z = 2.0f;
    for (bool reach : { false, true }) {
        make_actor(a);
        a.alive_dead = false;
        dive_animation(&a, 28, 28);
        float at[] = {0, kFloor + 0.975f, 0}, shift[3];
        bool extended = false, premature = false, impact = false;
        for (int i = 0; i * dt < 0.35f; ++i) {
            at[2] = fminf(1.505f, 8.2f * i * dt);
            if (dive_frame(&a, at, dt, 1, shift) || active::running()) {
                premature = !extended;
                impact = true;
                check(!config_active_ragdoll() || active::running(), "a delayed strike engages the motors");
                break;
            }
            if (reach && !extended && i * dt >= 0.21f) {
                extended = true;
                float prone[] = { 1,0,0, 0,0,1, 0,-1,0, 0,0.975f,-0.90f };
                mul(prone, a.node[0].local, a.node[0].local);
            }
            placement_at(0, 0, kFloor, at[2], a.top);
            dive_draw(a.top, a.top);
            dive_remove(a.top);
        }
        check(!premature, "the standing capsule alone cannot cause a rebound");
        check(reach == impact, "a real contact after the controller stops can start a rebound");
        dive_reset();
    }
    g_wall_z = 0;
}

void dive_scenes(Actor& a, float dt) {
    delayed_dive_contact(a, dt);
    dive_past_crate<1>(a, dt, -0.08f);
    dive_past_crate<-1>(a, 0.446f / g_fps, 0.28f);
    dive_past_crate<-1>(a, 1.0f / 30.0f, -0.08f);
    dive_off_porch(a, dt);
    enum Scene { Wall, Desk, AboveDesk, Floor, Along, NormalTime, Tight, Narrow, Last };
    for (int scene = Wall; scene < Last; ++scene) {
        if (scene == Wall || scene == Desk || scene == Narrow || scene == Tight)
            dive_stance(a, scene == Narrow);
        else
            make_actor(a);
        a.alive_dead = false;
        if (scene == Wall)
            twist_thighs(a);
        g_wall_z = scene == Floor ? 0.0f : 2.0f;
        g_far_wall = scene == Tight ? 0.94f : 0;
        g_desk = scene == Desk || scene == AboveDesk;
        float at[] = { 0, kFloor + (scene == AboveDesk ? 2.0f : 0.975f), scene == Tight ? 1.45f : 0 };
        if (scene == Along)
            at[2] = 1.52f;
        bool braced = false, before = false, touched = false, restored = true, sliding = true, driven = false;
        float back = 0, aim = 0, grip = 0, knee = 0, shift[3], recoil = 0, spacingLoss = 0, clearance = 1;
        float shoulderMotion = 0;
        if (scene == Narrow)
            check(leg_spacing(a.node, 2) < 0 && leg_spacing(a.node, 3) < 0, "shoes start crossed");
        dive_animation(&a, 28, -1);
        for (int frame = 0; frame * dt < 0.85f; ++frame) {
            if (frame == 2)
                dive_animation(&a, -1, 8); // only the upper track changed
            /* Sample the starting position before integrating movement.
               In the tight corridor the whole approach is only 7 cm. */
            if (frame > 0) {
                at[0] += (scene == Along ? 5.0f : scene == Wall ? 1.5f : 0.0f) * dt;
                if (scene != Along)
                    at[2] = fminf(1.52f, at[2] + dt * 5);
            }
            if (dive_frame(&a, at, dt, scene != NormalTime && frame * dt < 0.70f, shift)) {
                sliding &= std::abs(shift[0]) < 0.0001f && shift[1] == 0 && shift[2] < 0;
                touched = true;
                at[2] += shift[2];
            }
            if (touched)
                back = fmaxf(back, 1.52f - at[2]);
            placement_at(frame * dt, at[0], at[1] - 0.975f, at[2], a.top);
            float gun[12], weapon[12], left[12], drawn[12], leg[12], pelvis[12];
            world_of(a, node_index("Gun"), gun);
            held_item(a, "Gun", "gun", weapon);
            held_item(a, "Hand-L", "hand-l", left);
            world_of(a, node_index("LoLeg-R"), leg);
            world_of(a, node_index("Pelvis"), pelvis);
            Node saved[kNodes];
            memcpy(saved, a.node, sizeof saved);
            dive_draw(a.top, a.top);
            driven |= active::running();
            world_of(a, node_index("Gun"), drawn);
            check(!dive_attachment(&a, "gun", a.top, drawn), "do not apply recoil twice during a posed draw");
            grip = fmaxf(grip, dist(weapon + 9, drawn + 9));
            float lateral = std::hypot(gun[9] - drawn[9], gun[10] - drawn[10]);
            shoulderMotion = fmaxf(shoulderMotion, lateral);
            check(lateral < (active::running() ? 0.22f : 0.0001f),
                "weapon travel beyond the wall normal stays inside the shoulder arc");
            for (int k = 0; k < 9; ++k)
                aim = fmaxf(aim, std::abs(gun[k] - drawn[k]));
            world_of(a, node_index("Hand-L"), drawn);
            grip = fmaxf(grip, dist(left + 9, drawn + 9));
            for (int k = 0; k < 9; ++k)
                aim = fmaxf(aim, std::abs(left[k] - drawn[k]));
            if (memcmp(saved, a.node, sizeof saved)) {
                braced = true;
                if (!touched && at[2] < 1.40f)
                    before = true;
                world_of(a, node_index("LoLeg-R"), drawn);
                knee = fmaxf(knee, dist(leg + 9, drawn + 9));
                world_of(a, node_index("Pelvis"), drawn);
                recoil = fmaxf(recoil, pelvis[11] - drawn[11]);
                check(std::abs(pelvis[9] - drawn[9]) < 0.025f, "rotation around the waist stays limited");
                for (int joint : { 1, 2, 3 }) {
                    float gap = leg_spacing(a.node, joint);
                    spacingLoss = fmaxf(spacingLoss, leg_spacing(saved, joint) - gap);
                    if (touched && back < 0.05f)
                        clearance = fminf(clearance, gap);
                }
                if (!touched || back < 0.05f)
                    for (int k : { 2, 3, 6, 7, 10, 19 })
                        check(memcmp(saved[k].local, a.node[k].local, 36) != 0, "legs, chest and head all tuck");
            }
            dive_remove(a.top);
            restored &= !memcmp(saved, a.node, sizeof saved);
        }
        printf("  shoot dodge scene %d: brace %d, rebound %.3f m, recoil %.3f m, leg loss %.6f, gap %.3f, aim %.6f, grip %.6f\n",
            scene, braced, back, recoil, spacingLoss, clearance, aim, grip);
        check(grip < 0.0001f, "both weapon mounts follow their animated hands during recoil");
        check(driven == (touched && config_active_ragdoll()), "only an impact activates the motors");
        if (!driven)
            check(spacingLoss < 0.0001f, "the brace never brings knees, ankles or toes closer together");
        check(restored && aim < 0.0001f, "the gun stays aimed and the animated pose is restored after every draw");
        check(sliding, "the wall never changes the slide or the vertical motion");
        if (scene == Wall || scene == Desk || scene == Narrow) {
            check(clearance > 0.12f && clearance < 0.40f, "both legs stay apart at impact");
            if (driven) {
                printf("  physical shoulder motion %.4f m\n", shoulderMotion);
                check(shoulderMotion > 0.025f, "the physical torso can carry the weapon while aiming");
                check(before && knee > 0.20f && back > 0.44f && back < 0.61f, "a driven impact has distinct travel");
                check(recoil > 0.16f && recoil < 0.24f, "the moving pelvis leads the camera during the Jolt impulse");
            } else {
                check(before && knee > 0.20f && back > 0.25f && back < 0.32f, "visible tuck and limited rebound");
                check(recoil > 0.10f && recoil < 0.14f, "the body leads the camera target during separation");
            }
            check(at[2] < 1.31f, "the dive keeps clear even as slow motion ends");
            dive_animation(&a, 36, 36);
            for (int i = 0; i * dt < 0.14f && dive_active(); ++i) {
                check(!dive_frame(&a, at, dt, 0, shift), "getting up releases the controller immediately");
                dive_draw(a.top, a.top);
                dive_remove(a.top);
            }
            check(!dive_active() && !active::running(), "the remaining pose fades during get-up");
        } else if (scene == Tight) {
            check(touched && back <= 0.081f, "the wall behind limits the rebound");
        } else {
            check(!braced && !touched, "no impact in clear flight, along a wall or outside slow motion");
        }
        dive_reset();
    }
}

void shoot_dodge(const wchar_t* path) {
    Actor& a = g_actor[0];
    ragdoll_drop_all();
    make_actor(a);
    a.alive_dead = false;
    dive_animation(&a, 28, -1);
    check(!dive_active(), "a legacy INI leaves shoot dodge collisions off");
    write_ini(path, "[ShootDodge]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_shoot_dodge() && !config_active_ragdoll(), "old shoot dodge settings keep the standard rebound");
    for (int id : { 25, 34, 95, 104, 165, 174, 235, 244 }) {
        dive_animation(&a, id, -1);
        check(!dive_active(), "regular rolls and getting up do not start a dive");
    }
    for (int base : { 26, 96, 166, 236 })
        for (int i = 0; i < 8; ++i) {
            dive_animation(&a, base + i, -1);
            check(dive_active(), "all shoot dodge directions and weapon sets are recognized");
            dive_reset();
        }

    const float dt = 0.2f / g_fps;
    bool level = g_level_on;
    g_level_on = true;
    dive_scenes(a, dt);
    float slow = horizontal_impact(a, 2, 0, true, dt);
    float fast = horizontal_impact(a, 6, 0, true, dt);
    float glancing = horizontal_impact(a, 2, 5, true, dt);
    float coarse = horizontal_impact(a, 6, 0, true, 1.0f / 30.0f);
    horizontal_impact(a, 5, 0, false, dt);
    feet_clearance(a, dt);
    clear_doorway(a, dt);
    foot_swing(a, dt, false);
    foot_swing(a, dt, true);
    write_ini(path, "[ShootDodge]\r\nEnabled=1\r\n[Log]\r\nEnabled=1\r\n");
    config_load(path);
    arm_at_edge(a);
    write_ini(path, "[ShootDodge]\r\nEnabled=1\r\nActiveRagdoll=1\r\n[Log]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_active_ragdoll(), "active ragdoll can be enabled independently");
    arm_at_edge(a);
    write_ini(path, "[ShootDodge]\r\nEnabled=1\r\nActiveRagdoll=1\r\n");
    config_load(path);
    dive_scenes(a, dt);
    float drivenSlow = horizontal_impact(a, 2, 0, true, dt);
    float drivenFast = horizontal_impact(a, 6, 0, true, dt);
    float drivenGlancing = horizontal_impact(a, 2, 5, true, dt);
    float drivenCoarse = horizontal_impact(a, 6, 0, true, 1.0f / 30.0f);
    horizontal_impact(a, 5, 0, false, dt);
    check(drivenSlow > 1.5f * slow && drivenFast > 1.5f * fast && drivenFast > 2.0f * drivenSlow,
        "Jolt rebound increases with impact speed and is distinct from standard mode");
    check(std::abs(drivenGlancing - drivenSlow) < 0.01f, "Jolt preserves sliding speed");
    check(std::abs(drivenCoarse - drivenFast) < 0.025f, "Jolt response is stable at low frame rates");
    feet_clearance(a, dt);
    clear_doorway(a, dt);
    foot_swing(a, dt, false);
    foot_swing(a, dt, true);
    write_ini(path, "[ShootDodge]\r\nEnabled=1\r\n");
    config_load(path);
    check(slow > 0.10f && fast > 2.8f * slow && fast < 3.2f * slow, "bounce follows impact speed");
    check(std::abs(glancing - slow) < 0.01f, "sliding along the surface adds no bounce energy");
    check(std::abs(coarse - fast) < 0.075f, "large steps still resolve the impact");
    make_actor(a);
    a.alive_dead = false;
    g_wall_z = 2.0f;
    g_far_wall = 0.0f;
    float at[] = { 0, kFloor + 0.975f, 0.8f }, shift[3];
    dive_animation(&a, 28, -1);
    for (int i = 0; i < 10; ++i) {
        at[2] += 0.05f;
        dive_frame(&a, at, 0.01f, 1, shift);
        placement_at(0, at[0], kFloor, at[2], a.top);
        dive_draw(a.top, a.top);
        dive_remove(a.top);
    }
    Node original[kNodes];
    memcpy(original, a.node, sizeof original);
    dive_draw(a.top, a.top);
    check(memcmp(original, a.node, sizeof original) != 0, "approach starts the brace");
    check(!dive_frame(&a, at, 0, 1, shift) && !memcmp(original, a.node, sizeof original),
        "pause leaves no movement or overlay from an interrupted draw");
    dive_draw(a.top, a.top);
    a.node[19].local[9] += 0.01f;
    dive_remove(a.top);
    check(a.node[19].local[9] == original[19].local[9] + 0.01f, "a newer animation wins over the overlay");
    at[2] += 8.0f;
    check(!dive_frame(&a, at, dt, 1, shift) && !dive_active(), "a teleport cancels a pending impact");
    g_wall_z = 0;
    g_level_on = level;
    g_desk = false;
    dive_animation(&a, 26, -1);
    dive_animation(&a, 34, -1);
    dive_frame(&a, at, dt, 1, shift);
    check(!dive_active(), "getting up ends the dive");
    dive_animation(&a, 28, -1);
    a.alive_dead = true;
    check(!dive_frame(&a, at, dt, 1, shift) && !dive_active(), "death releases the player to the ragdoll");
    write_ini(path, "[ShootDodge]\r\nEnabled=0\r\nActiveRagdoll=1\r\n");
    config_load(path);
    check(!config_shoot_dodge() && !config_active_ragdoll(), "disabling shoot dodge also disables the motors");
}

void enemy_knockdown(const wchar_t* path) {
    Actor& player = g_actor[0];
    Actor& enemy = g_actor[1];
    make_actor(player);
    player.alive_dead = false;
    placement_at(0, 0, kFloor, 0, player.top);
    knock_animation(&player, 28);
    check(!knock_tracking(), "an old INI never enables enemy knockdown");
    write_ini(path, "[Knockdown]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_knockdown() && !config_shoot_dodge(), "enemy contact can run without wall reactions");
    for (int base : {0, 70, 140, 210}) {
        for (int id = 0; id <= 60; ++id) {
            knock_reset();
            knock_animation(&player, base + id);
            check(!!knock_tracking() == ((id >= 18 && id <= 33) || (id >= 38 && id <= 41)),
                "roll, dive and jump IDs exclude normal movement, get-up, damage and death");
        }
    }
    bool level = g_level_on;
    g_level_on = true;
    const float dt = 1.0f / g_fps;
    enum Case { Run, Miss, Away, Wall, High, Dead, Roll, Dive, Jump, Land, Back, Front, Fatal, Interrupted, Last };
    for (int scene = Run; scene < Last; ++scene) {
        ragdoll_drop_all();
        knock_reset();
        make_actor(enemy);
        enemy.alive_dead = scene == Dead;
        float target[] = { scene == Miss ? 1.4f : 0.0f, kFloor + 0.975f, 1.8f };
        float home[12];
        placement_at(scene == Back ? 3.14f : scene == Front ? 0.0f : 2.9f, target[0], kFloor, target[2], home);
        memcpy(enemy.top, home, sizeof home);
        Node original[kNodes];
        memcpy(original, enemy.node, sizeof original);
        g_wall_z = scene == Wall ? 1.48f : 0.0f;
        float at[] = { 0, kFloor + 0.975f, scene == Away ? 0.97f : 0 };
        if (scene == High || scene == Land)
            at[1] += 2.4f;
        if (scene == Land)
            at[2] = 1.52f;
        knock_frame(&player, at, dt);
        int id = scene == Run ? 2 : scene == Roll ? 160 : scene == Jump || scene == Land ? 39 : 28;
        knock_animation(&player, id);
        if (scene == Land)
            knock_animation(&player, 42);
        int follow = g_follows;
        for (int frame = 0; frame * dt < 0.65f; ++frame) {
            if (scene == Land)
                at[1] -= 3 * dt;
            else
                at[2] += (scene == Away ? -5 : 5) * dt;
            knock_candidate(&player, at, 0.48f);
            knock_candidate(&enemy, target, 0.31f);
            knock_frame(&player, at, dt);
            knock_draw(enemy.top, home);
            if (ragdoll_downed(&enemy))
                break;
        }
        bool hit = ragdoll_downed(&enemy) != 0;
        check(hit == (scene >= Roll), "only a valid close impact knocks a living enemy down");
        if (!hit)
            continue;
        check(!ragdoll_has(&enemy) && knock_tracking(), "a nonlethal contact leaves the move active");
        knock_animation(&player, id);
        check(knock_tracking(), "a repeated animation message keeps tracking other opponents");
        float fallen = 2, recovery = 0, lowHead = 2, finalHeight = 0;
        float bent = 1, braced = 1, lean = 1, halfway = 0;
        float palmMin = 2, palmMax = -2, kneeError = 0, handDrift = 0;
        float gripMin = 2, gripMax = -2;
        float upright = 0, highHead = 0, freeHand = 0;
        V anchor = {}, toe = {};
        float skid = 0, hipShift = 0;
        V kneeling = {};
        int samples = 0;
        auto point = [&](int n) {
            float m[12];
            world_of(enemy, n, m);
            return V{ m[9], m[10], m[11] };
        };
        auto knee = [&](int n) {
            return dot(unit(point(n + 1) - point(n)), unit(point(n + 2) - point(n + 1)));
        };
        bool onBack = false, prop = false;
        float earlyHip = 0, tightest = 1;
        for (int i = 0; i * dt < 3.20f; ++i) {
            if (i == frames(0.35f)) {
                if (scene == Fatal) {
                    enemy.alive_dead = true;
                    check(ragdoll_spawn(&enemy, 0), "death takes over the running fall");
                } else if (scene == Interrupted)
                    ragdoll_release_down();
            }
            ragdoll_advance(dt);
            float placed[12];
            memcpy(placed, enemy.top, sizeof placed);
            draw(1, placed);
            float hips[12], head[12];
            world_of(enemy, 1, hips);
            world_of(enemy, 19, head);
            finalHeight = hips[10] - kFloor;
            fallen = fminf(fallen, finalHeight);
            lowHead = fminf(lowHead, head[10] - kFloor);
            if (ragdoll_downed(&enemy)) {
                recovery = (i + 1) * dt;
                if (recovery > 0.26f && recovery < 0.39f)
                    bent = fminf(bent, fminf(knee(2), knee(6)));
                if (recovery <= 0.7501f) {
                    V spine = unit(point(19) - point(10));
                    onBack = unit(cross(point(14) - point(11), spine)).y > 0.38f && spine.y < 0.68f;
                }
                if (onBack && recovery > 0.76f && recovery < 1.32f) {
                    earlyHip = fmaxf(earlyHip, finalHeight);
                    if (recovery > 1.23f && head[10] > hips[10] + 0.28f && point(12).y < kFloor + 0.115f &&
                        point(14).y > point(11).y + 0.12f)
                        prop = true;
                }
                float contactTime = recovery - (onBack ? 0.64f : 0.0f);
                if (onBack && recovery > 1.15f && contactTime < 1.76f)
                    tightest = fminf(tightest, fminf(knee(2), knee(6)));
                if (contactTime > 1.50f && contactTime < 1.56f) {
                    braced = fminf(braced, fmaxf(knee(2), knee(6)));
                    lean = fminf(lean, unit(point(19) - point(10)).y);
                    halfway = finalHeight;
                    V hand = point(13);
                    if (!samples++) {
                        anchor = hand;
                        toe = point(5);
                        kneeling = point(1);
                    }
                    V diff = hand - anchor;
                    handDrift = fmaxf(handDrift, sqrtf(dot(diff, diff)));
                    palmMin = fminf(palmMin, hand.y - kFloor);
                    palmMax = fmaxf(palmMax, hand.y - kFloor);
                    gripMin = fminf(gripMin, point(16).y - kFloor);
                    gripMax = fmaxf(gripMax, point(16).y - kFloor);
                    kneeError = fmaxf(kneeError, fabsf(point(7).y - kFloor - 0.06f));
                    check(point(4).y - kFloor > 0.045f && point(4).y - kFloor < 0.135f,
                        "left ankle clears the floor while the opposite knee is down");
                }
                if (contactTime > 1.78f && contactTime < 1.86f) {
                    upright = fmaxf(upright, unit(point(19) - point(10)).y);
                    highHead = fmaxf(highHead, head[10] - kFloor);
                    freeHand = fmaxf(freeHand, point(13).y - kFloor);
                    kneeError = fmaxf(kneeError, fabsf(point(7).y - kFloor - 0.06f));
                }
                if (samples && contactTime < 2.30f) {
                    V slip = point(5) - toe, load = point(1) - kneeling;
                    slip.y = load.y = 0;
                    skid = fmaxf(skid, sqrtf(dot(slip, slip)));
                    hipShift = fmaxf(hipShift, sqrtf(dot(load, load)));
                }
                if (!(i % 5))
                    items(enemy);
                check(!memcmp(home, enemy.top, 9 * sizeof(float)) && home[10] == enemy.top[10] &&
                    dist(home + 9, enemy.top + 9) < 0.96f, "a shove preserves facing, floor height and limited travel");
            }
        }
        printf("  knock test %d: pelvis %.3f head %.3f recovered %.3f final %.3f, bend %.2f kneel %.2f pitch %.2f hips %.2f\n",
            scene, fallen, lowHead, recovery, finalHeight, bent, braced, lean, halfway);
        check(!ragdoll_downed(&enemy), "no stuck temporary physics");
        if (scene == Fatal) {
            check(ragdoll_has(&enemy) && finalHeight < 0.45f, "a killed enemy stays down");
            continue;
        }
        if (scene != Interrupted) {
            check(enemy.top[11] - home[11] > 0.12f, "opponent gets up farther along the impact direction");
            check(fallen < 0.40f && lowHead < 0.70f, "the knockdown reaches the floor");
            check(bent < 0.50f, "one knee folds during the impact");
            check(braced < 0.45f && lean > 0.45f && lean < 0.90f && halfway > 0.35f && halfway < 0.73f,
                "brief hand support without folding the torso flat over the thigh");
            printf("  support: knee error %.3f palm %.3f..%.3f drift %.3f upright %.3f head %.3f hand %.3f\n",
                kneeError, palmMin, palmMax, handDrift, upright, highHead, freeHand);
            check(upright > 0.92f && highHead > 1.0f && freeHand > 0.30f,
                "hand releases and trunk rises before the supporting knee lifts");
            check(samples && kneeError < 0.025f && palmMin > 0.005f && palmMax < 0.075f &&
                handDrift < 0.04f, "left palm briefly braces while right knee stays on the floor");
            printf("  weapon hand: %.3f..%.3f\n", gripMin, gripMax);
            check(gripMin > 0.015f && gripMax < 0.105f, "weapon hand braces alongside the free hand");
            printf("  planted foot: skid %.3f, hip travel %.3f\n", skid, hipShift);
            check(skid < 0.04f && hipShift > 0.05f,
                "the hips move over the supporting boot and the sole stays planted");
            if (scene == Back || scene == Front)
                check(onBack == (scene == Back), "fall direction selects the appropriate recovery");
            if (onBack) {
                printf("  supine: early pelvis peak %.3f, forearm support %d\n", earlyHip, prop);
                check(prop && earlyHip < 0.37f, "shoulders rise onto the left forearm before the hips leave the floor");
                check(tightest > -0.74f, "neither knee folds past its stop during the transfer");
            }
            float duration = onBack ? 2.94f : 2.30f;
            check(fabsf(recovery - duration) < 0.08f, "get-up uses game time");
        }
        check(g_follows == follow && !enemy.alive_dead && !ragdoll_has(&enemy) &&
            !memcmp(original, enemy.node, sizeof original), "the living actor gets his exact original animation back");
    }
    // Two opponents abreast, a third farther along, a fourth screened
    // by a door jamb. Reverse draw order and submit duplicate events.
    for (int id : {20, 28, 39}) {
        ragdoll_drop_all();
        knock_reset();
        float at[] = {0, kFloor + 0.975f, 0};
        const float coords[][2] = {{0, 0}, {-0.34f, 0.64f}, {0.34f, 0.64f}, {0, 1.65f}, {0.59f, 0.56f}};
        for (int j = 1; j <= 4; ++j) {
            make_actor(g_actor[j]);
            g_actor[j].alive_dead = false;
            placement_at(3.1f, coords[j][0], kFloor, coords[j][1], g_actor[j].top);
        }
        g_wall_z = 0.46f;
        g_door_edge = true;
        knock_frame(&player, at, dt);
        knock_animation(&player, id);
        auto advance = [&]() {
            for (int j = 1; j <= 4; ++j) {
                float target[] = {coords[j][0], kFloor + 0.975f, coords[j][1]};
                knock_candidate(&g_actor[j], target, 0.31f);
                knock_candidate(&g_actor[j], target, 0.31f);
            }
            at[2] += dt * 6;
            knock_frame(&player, at, dt);
            for (int j = 4; j > 0; --j) {
                knock_draw(g_actor[j].top, g_actor[j].top);
                knock_draw(g_actor[j].top, g_actor[j].top);
            }
        };
        while (at[2] < 0.20f && !ragdoll_downed(&g_actor[1]))
            advance();
        check(ragdoll_downed(&g_actor[1]) && ragdoll_downed(&g_actor[2]),
            "same frame can knock down both opponents in either draw order");
        check(!ragdoll_downed(&g_actor[3]) && !ragdoll_downed(&g_actor[4]),
            "no early hit or contact through a jamb");
        knock_animation(&player, id);
        g_door_edge = false;
        g_wall_z = 0;
        while (at[2] < 1.05f)
            advance();
        check(ragdoll_downed(&g_actor[3]) && !ragdoll_downed(&g_actor[4]),
            "same move hits a later opponent and remembers the shielded one");
        for (int i = 0; i < frames(3.2f); ++i) {
            ragdoll_advance(dt);
            for (int j = 1; j <= 3; ++j) {
                float current[12];
                memcpy(current, g_actor[j].top, sizeof current);
                draw(j, current);
            }
        }
        for (int j = 1; j <= 3; ++j)
            check(!ragdoll_downed(&g_actor[j]) && !g_actor[j].alive_dead, "each opponent recovers independently");
    }
    for (bool wall : {false, true}) {
        ragdoll_drop_all();
        make_actor(enemy);
        enemy.alive_dead = false;
        placement_at(3.1f, 0, kFloor, 0, enemy.top);
        if (wall)
            g_wall_z = 0.53f;
        else
            g_edge_z = 0.53f;
        float direction[] = {0, 0, 1};
        check(ragdoll_knock(&enemy, direction, 7, 0), "can fall close to a wall or edge");
        for (int i = 0; i < frames(3.2f); ++i) {
            ragdoll_advance(dt);
            float current[12];
            memcpy(current, enemy.top, sizeof current);
            draw(1, current);
        }
        check(!ragdoll_downed(&enemy) && enemy.top[11] < (wall ? 0.23f : 0.36f),
            "the controller stops before a wall or drop");
        g_wall_z = 0;
        g_edge_z = 60;
    }
    for (float when : {1.25f, 2.383f, 2.70f}) {
        ragdoll_drop_all();
        make_actor(enemy);
        enemy.alive_dead = false;
        placement_at(3.14f, 0, kFloor, 0, enemy.top);
        float direction[] = {0, 0, 1};
        check(ragdoll_knock(&enemy, direction, 7, 0), "enemy starts falling before a lethal shot");
        float home[12], before[kNodes][12];
        for (int i = 0; i < frames(when); ++i) {
            ragdoll_advance(dt);
            memcpy(home, enemy.top, sizeof home);
            draw(1, home);
        }
        check(ragdoll_downed(&enemy), "still getting up at the shot");
        for (int n = 1; n < kNodes; ++n)
            world_of(enemy, n, before[n]);
        // The game can refresh the animation before the death notification.
        make_actor(enemy);
        enemy.alive_dead = true;
        check(ragdoll_spawn(&enemy, 0), "death takes over a get-up");
        draw(1, home);
        float jump = 0, turn = 0;
        for (int n = 1; n < kNodes; ++n) {
            float after[12];
            world_of(enemy, n, after);
            jump = fmaxf(jump, dist(before[n] + 9, after + 9));
            for (int i = 0; i < 9; ++i)
                turn = fmaxf(turn, fabsf(before[n][i] - after[i]));
        }
        printf("  death during rise %.3f: jump %.6f m, rotation error %.6f\n", when, jump, turn);
        check(jump < 0.001f && turn < 0.001f, "a kill continues from the exact visible get-up pose");
        float shot[] = {0, 0.05f, 0.8f};
        ragdoll_hit(&enemy, kTorso, shot, 3.0f);
        for (int i = 0; i < frames(2.5f); ++i) {
            ragdoll_advance(dt);
            draw(1, home);
        }
        float end[12];
        world_of(enemy, 1, end);
        check(end[10] < kFloor + 0.5f && ragdoll_has(&enemy), "a lethal shot interrupts the recovery permanently");
    }
    g_level_on = level;
    g_wall_z = 0;
    ragdoll_drop_all();
    knock_reset();
}

// The game reports the physical impact during flight, then two waves
// at detonation. The player can change weapons between any of these.
void grenade_impact(const wchar_t* path) {
    enum Scene { Off, Zero, Miss, Gun, Launcher, Other, Civilian, Wave, Fatal, Hidden, Chest, Boot, Blast, Count };
    static char shots[Count][8];
    Actor& player = g_actor[0];
    Actor& enemy = g_actor[1];
    const float dt = 1.0f / g_fps;
    const float start[] = {0, kFloor + 1.4f, 0}, approach[] = {0, kFloor + 1.25f, 3.8f};
    const float contact[] = {0, kFloor + 1.2f, 4}, incoming[] = {0, -0.28f, 0.96f};
    const char* enabled = "[Knockdown]\r\nEnabled=1\r\nGrenadeImpact=1\r\n[Impulse]\r\nAll=2.5\r\n";
    bool level = g_level_on;
    g_level_on = true;
    write_ini(path, "[Knockdown]\r\nGrenadeImpact=1\r\n");
    config_load(path);
    check(!config_grenade_impact(), "grenade impact respects the knockdown master switch");
    make_actor(player);
    player.alive_dead = false;
    placement_at(0, 0, kFloor, 0, player.top);
    for (int scene = Off; scene < Count; ++scene) {
        ragdoll_drop_all();
        knock_reset();
        make_actor(enemy);
        enemy.target = scene != Civilian;
        enemy.alive_dead = false;
        placement_at(3.14f, 0, kFloor, 4, enemy.top);
        if (scene <= Miss) {
            write_ini(path, scene == Off ? "[Knockdown]\r\nEnabled=1\r\n" : scene == Zero ?
                "[Knockdown]\r\nEnabled=1\r\nGrenadeImpact=1\r\n[Impulse]\r\nGrenade=0\r\n" : enabled);
            config_load(path);
        }
        knock_frame(&player, player.top + 9, dt);
        void* shot = shots[scene];
        g_weapon = scene == Gun ? 3 : scene == Launcher ? 14 : 13;
        policy_flight_begin(shot, start, scene != Other, 13, incoming);
        policy_flight_end(start, approach);
        g_weapon = scene == Gun ? 13 : 3;
        policy_flight_begin(shot, approach, scene != Other, 13, incoming);
        if (scene == Wave) {
            policy_before_explosion(BLAST_EXPLOSION, shot);
            policy_on_bullet(&enemy, game_player(), 0, 12, 50, 4, "");
            policy_after_explosion(BLAST_EXPLOSION, 13, contact, 5);
        } else if (scene != Miss) {
            policy_on_bullet(&enemy, scene == Other ? &player : game_player(), 0, 12, 1, 0,
                scene == Boot ? "Toe-R" : scene == Blast ? "JfUR" : "Torso");
        }
        policy_flight_end(approach, contact);
        if (scene == Fatal)
            enemy.alive_dead = true;
        for (int i = 0; i < (scene == Hidden ? frames(0.25f) : 1); ++i)
            knock_frame(&player, player.top + 9, dt);
        knock_draw(enemy.top, enemy.top);
        check(!!ragdoll_downed(&enemy) == (scene >= Chest), "only a direct grenade hit on a surviving enemy counts");
        if (scene < Chest)
            continue;
        float low = 2, recovered = 0;
        for (int i = 0; i < frames(3.2f); ++i) {
            if (scene == Blast && i == frames(1.5f)) {
                check(ragdoll_downed(&enemy), "grenade victim is still getting up at detonation");
                policy_before_explosion(BLAST_EXPLOSION, shot);
                policy_on_bullet(&enemy, game_player(), 0, 11, 50, 4, "");
                policy_on_death(&enemy);
                enemy.alive_dead = true;
                policy_after_explosion(BLAST_EXPLOSION, 13, contact, 5);
                check(ragdoll_has(&enemy) && !ragdoll_downed(&enemy), "a lethal blast takes over the same rig");
            }
            ragdoll_advance(dt);
            float home[12], pelvis[12];
            memcpy(home, enemy.top, sizeof home);
            draw(1, home);
            world_of(enemy, 1, pelvis);
            low = fminf(low, pelvis[10] - kFloor);
            if (ragdoll_downed(&enemy)) {
                recovered = (i + 1) * dt;
                if (i % 7 == 0)
                    items(enemy);
            }
        }
        check(low < 0.4f && !ragdoll_downed(&enemy), "grenade knockdown reaches the floor and ends");
        if (scene == Blast) {
            check(ragdoll_has(&enemy), "a fatal explosion cancels recovery");
            continue;
        }
        printf("  grenade impact %s: low %.3f travel %.3f recovery %.3f\n",
            scene == Boot ? "boot" : "torso", low, enemy.top[11] - 4, recovered);
        check(enemy.top[11] > 4.12f && recovered > 2.2f && recovered < 3.1f && !ragdoll_has(&enemy),
            "survivor falls along the incoming path and gets up normally");
        policy_flight_begin(shot, contact, 1, 0, incoming);
        policy_on_bullet(&enemy, game_player(), 0, 11, 1, 0, "Torso");
        policy_flight_end(contact, approach);
        knock_draw(enemy.top, enemy.top);
        check(!ragdoll_downed(&enemy), "repeated contact with the same grenade cannot restart the fall");
    }
    knock_reset();
    ragdoll_drop_all();
    g_level_on = level;
}

void camera_handoff() {
    // Landing on the road after a blast on a car. The controller has
    // moved, but the stock camera still frames the roof until an actor
    // tick after release. Also test a gradual catch-up and a moving Max.
    for (float scale : {1.0f, 0.2f}) for (float wait : {0.0f, 0.08f, 0.65f}) {
        ParkLanding state = {};
        float dt = scale / g_fps, last = 1, worst = 0;
        float focus[] = {-3.23f, -3.02f, -14.75f}, velocity[3] = {};
        float prev[3] = {};
        for (int i = 0; i * dt < wait + 1.15f; ++i) {
            float t = i * dt - 0.50f;
            float pivot[] = {-3.23f + 1.4f * fmaxf(t, 0), -3.02f, -14.75f};
            float land = t < wait ? 0 : (wait > 0.5f ? fminf(1, (t - wait) / 0.16f) : 1);
            float native[] = {-2.77f, -1.44f, -11.15f};
            for (int k = 0; k < 3; ++k)
                native[k] += land * (pivot[k] - native[k]);
            // Different aiming height and distance after standing up.
            native[1] += 0.16f * land;
            native[2] += 0.09f * land;
            float eye[] = {native[0] - 0.24f, native[1] + 2.26f, native[2] - 3.20f};
            float share = park_camera_follow(&state, focus, velocity, pivot, native, t < 0 ? pivot : nullptr, dt);
            float shown[3], offset[3];
            for (int k = 0; k < 3; ++k)
                shown[k] = eye[k] + (focus[k] - native[k]);
            park_blend_eye(eye, shown, share);
            for (int k = 0; k < 3; ++k)
                offset[k] = shown[k] - pivot[k];
            if (t < wait)
                check(share == 1 && dist(focus, pivot) < 0.001f, "a stale camera cannot return to the car");
            if (i)
                worst = fmaxf(worst, dist(prev, offset));
            check(share <= last && share >= 0, "smooth handoff once the camera catches up");
            memcpy(prev, offset, sizeof prev);
            last = share;
        }
        printf("  camera landing delay %.2f speed %.1f worst relative step %.5f final %.2f\n", wait, scale, worst, last);
        check(worst < 1.3f * dt && last == 0, "camera stays with Max across release and recovers native framing");
    }
    // At point-blank range the camera can start close to a wall. Even
    // after Max gets up its normal framing can differ by more than 1 m.
    for (float scale : {1.0f, 0.2f}) for (bool turning : {false, true}) {
        ParkLanding state = {};
        float dt = scale / g_fps, last = 1, released = 0, worst = 0;
        float focus[3] = {}, velocity[3] = {}, pivot[3] = {}, native[3] = {};
        bool monotone = true;
        for (int i = 0; i * dt < 2.0f; ++i) {
            float t = i * dt;
            pivot[0] = 2.0f * t;
            native[0] = pivot[0];
            native[2] = turning ? 1.0f + 0.025f * sinf(35.0f * t) : 1.716f;
            float share = park_camera_follow(&state, focus, velocity, pivot, native, nullptr, dt);
            monotone &= share <= last && share >= 0;
            worst = fmaxf(worst, fabsf(share - last) * native[2]);
            last = share;
            if (share == 0) {
                released = t + dt;
                break;
            }
        }
        printf("  camera close blast turning %d speed %.1f release %.3f step %.4f\n", turning, scale, released, worst);
        check(monotone && worst < 4.0f * dt, "turning near the threshold never restarts or snaps the handoff");
        check(released > 0 && released < (turning ? 0.95f : 1.60f),
            "a persistent framing difference cannot keep the camera after control returns");
        // A second explosion can interrupt a partially completed blend.
        state.blend = 0.6f;
        float local[] = {0, 0, 1.4f}, current[] = {0, 0, 3.1f};
        float shown[] = {0, 0, -local[2]}, eye[] = {0, 0, -current[2]};
        park_blend_eye(eye, shown, park_camera_share(state.blend));
        park_blend_eye(current, local, park_camera_share(state.blend));
        check(fabsf(shown[2] + local[2]) < 0.0001f &&
            park_camera_follow(&state, focus, velocity, pivot, native, pivot, dt) == 1 &&
            park_camera_follow(&state, focus, velocity, pivot, native, nullptr, dt) == 1,
            "a second blast starts from the blended view with a fresh landing timer");
    }
}

void surviving_blast(const wchar_t* path) {
    enum Scene { Off, MaxOnly, Enemies, Group, Repeat, Wall, Edge, Killed, Release, Jump, Platform, Bumper, Roof, Retry,
        Launcher, LauncherZero, Unknown, Zero, Scenery, Script, NoOrigin, Fire, ObjectOnly, Count };
    static int shots[Count][2];
    bool prevLevel = g_level_on;
    g_level_on = true;
    g_test_player = &g_actor[0];
    const float dt = 1.0f / g_fps;
    const float start[] = {0, kFloor + 1, -2};
    for (int scene = Off; scene < Count; ++scene) {
        ragdoll_drop_all();
        knock_reset();
        bool maxOn = scene != Off && scene != Enemies && scene < Scenery;
        bool enemies = scene == Group || scene == Enemies || (scene >= Launcher && scene < Scenery);
        bool objectsMax = scene >= Scenery && scene != NoOrigin;
        bool objectsNPC = scene >= Scenery && scene != Script;
        char settings[240];
        snprintf(settings, sizeof settings, "[Knockdown]\r\nGrenadeBlastEnemies=%d\r\nGrenadeBlastPlayer=%d\r\n"
            "ObjectBlastEnemies=%d\r\nObjectBlastPlayer=%d\r\n[Impulse]\r\nAll=2.5\r\nGrenade=%d\r\nM79=%d\r\n",
            enemies, maxOn, objectsNPC, objectsMax, scene != Zero && scene != Launcher && scene != Scenery, scene != LauncherZero);
        write_ini(path, settings);
        config_load(path);
        check(!config_knockdown() && !config_grenade_impact() &&
            !!config_grenade_blast(0) == enemies && !!config_grenade_blast(1) == maxOn &&
            !!config_object_blast(0) == objectsNPC && !!config_object_blast(1) == objectsMax,
            "blast switches work independently of rolls, grenade impacts and wall reactions");
        g_wall_z = scene == Wall ? 1.0f : 0;
        g_edge_z = scene == Edge ? 2.66f : 60;
        g_bumper = scene == Bumper;
        g_roofLip = scene == Roof;
        g_holdLanding = scene == Retry;
        g_heldLanding = false;
        g_platform = scene == Platform || g_bumper || g_roofLip || g_holdLanding;
        const float source[] = {0, kFloor + (g_platform ? 1.61f : 0.06f), 0};
        const float z[] = {2, -4, 7, -7, 6};
        for (int i = 0; i < 5; ++i) {
            make_actor(g_actor[i]);
            g_actor[i].alive_dead = false;
            g_actor[i].target = i != 0 && i != 3;
            placement_at(z[i] > 0 ? 3.14f : 0, 0, kFloor, z[i], g_actor[i].top);
        }
        if (scene == Jump)
            g_actor[0].top[10] += 3.05f;
        if (g_platform)
            g_actor[0].top[10] += 1.55f;
        auto explode = [&](int index) {
            void* grenade = &shots[scene][index];
            g_weapon = scene == Launcher || scene == LauncherZero ? 14 : 13;
            bool flight = (scene < Scenery && scene != Unknown) || scene == ObjectOnly;
            bool scripted = scene == Script || scene == NoOrigin;
            int kind = scene == Fire ? BLAST_FIRE : BLAST_EXPLOSION;
            if (flight)
                policy_flight_begin(grenade, start, 1, 0, nullptr);
            g_weapon = 3;
            for (float radius : {5.0f, 10.0f}) {
                if ((scripted || scene == Fire) && radius == 5)
                    continue;
                int id = scripted ? 0 : policy_before_explosion(kind, grenade);
                for (int i = 0; i < 5; ++i) {
                    if (fabsf(z[i]) >= radius)
                        continue;
                    void* cause = !scripted ? game_player() : scene == Script ? &g_barrel : nullptr;
                    policy_on_bullet(&g_actor[i], cause, 0, 80, i == 4 ? 0.0f : 8.0f, scene == Fire ? 2 : 4, "");
                    if (i == 0 && scene == Killed && radius == 10) {
                        policy_on_death(&g_actor[0]);
                        g_actor[0].alive_dead = true;
                    }
                }
                if (!scripted)
                    policy_after_explosion(kind, id, source, radius);
                if (radius == 5 && index == 0) {
                    // Recorded in game: 33 ms and several draws between waves.
                    knock_blast_finish(&shots[scene][1]);
                    for (int f = 0; f < frames(0.033f); ++f) {
                        knock_frame(game_player(), g_actor[0].top + 9, dt);
                        for (int i : {0, 1}) {
                            knock_draw(g_actor[i].top, g_actor[i].top);
                            check(!ragdoll_downed(&g_actor[i]), "first wave waits for its own second damage pass");
                        }
                    }
                }
            }
            if (flight)
                policy_flight_end(start, source);
            for (int i = 0; i < 5; ++i) {
                knock_draw(g_actor[i].top, g_actor[i].top);
                float home[12];
                memcpy(home, g_actor[i].top, sizeof home);
                draw(i, home);
                memcpy(g_actor[i].top, home, sizeof home);
            }
        };
        knock_frame(game_player(), g_actor[0].top + 9, dt);
        explode(0);
        bool fall = (maxOn && scene <= Launcher && scene != Killed && scene != Wall) || scene == Scenery || scene == Script;
        bool npcFall = (enemies && scene <= Launcher) || scene == Scenery || scene == NoOrigin;
        check(!!ragdoll_downed(game_player()) == fall, "only an exposed, surviving player can be knocked down");
        for (int i = 1; i < 5; ++i)
            check(!!ragdoll_downed(&g_actor[i]) == (npcFall && i < 3),
                "multiple victims, both radii, no civilians or zero damage");
        if (scene == Killed)
            check(ragdoll_has(game_player()), "a lethal second wave leaves the death rig in control");
        if (!fall && !npcFall)
            continue;
        float low[3] = {2, 2, 2}, biggestStep = 0;
        bool second = false, landing = false;
        float minFocus = 10, lastFocus = 0, cameraTravel = 0;
        for (int frame = 0; frame < frames(scene == Repeat ? 6.4f : 4.6f); ++frame) {
            if (frame == frames(1.7f) && scene == Repeat) {
                check(ragdoll_downed(game_player()), "still recovering before the next blast");
                explode(1);
                second = true;
            }
            if (scene == Release && frame == frames(0.35f)) {
                ragdoll_release_down();
                check(!ragdoll_downed(game_player()), "interruption releases player actions immediately");
                break;
            }
            float previous = g_actor[0].top[11], prevY = g_actor[0].top[10];
            float before[3];
            bool tracking = ragdoll_camera_target(game_player(), before) != 0;
            if (scene == Jump) {
                float at[3], radius;
                game_knock_target(game_player(), at, &radius);
                if (ragdoll_landing(game_player(), at)) {
                    landing = true;
                    float elapsed = (frame + 1) * dt;
                    g_actor[0].top[10] = kFloor + fmaxf(0, 3.05f - 4.905f * elapsed * elapsed);
                }
            }
            knock_frame(game_player(), g_actor[0].top + 9, dt);
            policy_frame(dt);
            ragdoll_advance(dt);
            if (g_heldLanding)
                g_holdLanding = false;
            biggestStep = fmaxf(biggestStep, fabsf(g_actor[0].top[11] - previous));
            for (int i = 0; i < 3; ++i) {
                float home[12], pelvis[12];
                memcpy(home, g_actor[i].top, sizeof home);
                draw(i, home);
                world_of(g_actor[i], 1, pelvis);
                low[i] = fminf(low[i], pelvis[10] - kFloor);
                if (ragdoll_downed(&g_actor[i]) && frame % 12 == 0)
                    items(g_actor[i]);
                memcpy(g_actor[i].top, home, sizeof home);
            }
            if (second && frame == frames(3.35f))
                check(ragdoll_downed(game_player()), "a second grenade interrupts recovery and starts a fresh fall");
            float focus[3];
            if (ragdoll_camera_target(game_player(), focus)) {
                if (tracking && prevY - g_actor[0].top[10] > 0.5f)
                    check(fabsf(focus[1] - before[1]) < 0.25f && fabsf(focus[2] - before[2]) < 0.25f,
                        "moving the player to the landing must not move the camera a second time");
                minFocus = fminf(minFocus, focus[1] - kFloor);
                lastFocus = focus[1] - kFloor;
                cameraTravel = fmaxf(cameraTravel, focus[2] - z[0]);
                if (frame == 1) {
                    float floorY = kFloor + (g_platform ? 1.55f : 0.0f);
                    float eye[] = {0, floorY + 1.8f, 0}, below[] = {0, floorY - 0.5f, 0};
                    float clear[] = {0, floorY + 1.4f, 1};
                    check(ragdoll_camera_clear(game_player(), eye, below) && below[1] > floorY + 0.09f &&
                        below[1] < floorY + 0.2f, "a falling camera stops above the floor");
                    check(ragdoll_camera_clear(game_player(), eye, clear) && fabsf(clear[2] - 1.0f) < 0.001f,
                        "the lens can follow the body in open space");
                }
            }
        }
        for (int i = 0; i < 3; ++i) {
            check(!ragdoll_downed(&g_actor[i]) && !ragdoll_has(&g_actor[i]), "all survivors regain control");
            if ((i ? npcFall : fall) && scene != Release)
                check(low[i] < 0.4f, "a blast survivor reaches the floor");
        }
        float travel = g_actor[0].top[11] - z[0];
        printf("  blast test %d player %.3f step %.3f enemies %.3f %.3f\n", scene,
            travel, biggestStep, z[1] - g_actor[1].top[11], g_actor[2].top[11] - z[2]);
        if (g_platform)
            check(fabsf(g_actor[0].top[10] - kFloor) < 0.01f && travel > 1.5f,
                "a player thrown off a platform gets up on the lower floor");
        else
            check(biggestStep <= dt * 4.51f, "player capsule follows the fall without a camera jump");
        if (scene == Edge)
            check(travel < 0.48f, "player stops before the drop");
        if (g_bumper)
            check(g_actor[0].top[9] > 0.175f, "get up clear of the bumper beside the landing");
        if (scene == Retry)
            check(g_heldLanding, "one full frame of unavailable landing positions was simulated");
        if (scene == Group || scene == Launcher || scene == Scenery) {
            check(travel > 1.65f && travel < 4.01f, "surviving player moves away from the blast");
            check(g_actor[1].top[11] < z[1] - 0.3f && g_actor[2].top[11] > z[2] + 0.2f,
                "opponents on opposite sides are thrown in opposite directions");
        }
        if (scene == Jump || scene == Group || g_platform) {
            printf("  blast camera: low %.3f end %.3f travel %.3f\n", minFocus, lastFocus, cameraTravel);
            check(minFocus < 0.63f && fabsf(lastFocus - 0.975f) < 0.04f && cameraTravel > 1.0f,
                "camera follows the fallen body and returns to the standing pivot");
            check(fabsf(cameraTravel - travel) < 0.6f, "no long slide back from a clear landing");
            float unused[3];
            check(!ragdoll_camera_target(game_player(), unused) && ragdoll_camera_landed(game_player()),
                "camera can finish catching up after the player regains control");
            float eye[] = {0, kFloor + 1.8f, 0}, below[] = {0, kFloor - 0.5f, 0};
            check(ragdoll_camera_clear(game_player(), eye, below) && below[1] > kFloor + 0.09f,
                "the lens still checks geometry after releasing the player");
            ragdoll_camera_done();
            check(!ragdoll_camera_clear(game_player(), eye, below), "camera releases its landing mesh");
        }
        if (scene == Jump)
            check(landing && fabsf(g_actor[0].top[10] - kFloor) < 0.06f && travel > 1.0f,
                "a survivor in mid-jump lands at the blast destination before getting up");
    }
    ragdoll_drop_all();
    knock_reset();
    g_test_player = &g_player_object;
    g_platform = false;
    g_actor[0].target = g_actor[3].target = true;
    g_edge_z = 60;
    g_wall_z = 0;
    g_level_on = prevLevel;
}

// Only Max receives the wave. The opponents have to be hit by his
// simulated body, even when his controller hasn't left the launch spot.
void thrown_player(const wchar_t* path) {
    enum Scene { Direct, Pair, Miss, Wall, Civilian, Disabled, Fatal, Ordinary, Distant, Count };
    const float dt = 1.0f / g_fps;
    bool level = g_level_on;
    g_level_on = true;
    g_test_player = &g_actor[0];
    for (int scene = 0; scene < Count; ++scene) {
        ragdoll_drop_all();
        knock_reset();
        write_ini(path, scene == Disabled ? "[Knockdown]\r\nGrenadeBlastPlayer=1\r\n" :
            "[Knockdown]\r\nEnabled=1\r\nGrenadeBlastPlayer=1\r\n");
        config_load(path);
        g_wall_z = scene == Wall ? -0.85f : 0;
        int enemies = scene == Pair ? 2 : 1;
        for (int i = 0; i <= enemies; ++i) {
            Actor& a = g_actor[i];
            make_actor(a);
            a.alive_dead = !i && (scene == Fatal || scene == Ordinary);
            a.target = i && scene != Civilian;
            float x = scene == Pair ? (i == 1 ? -0.24f : 0.24f) : scene == Miss ? 1.4f : 0;
            placement_at(i ? 0 : 3.14f, i ? x : 0, kFloor, i ? -1.65f : 0, a.top);
        }
        float source[] = {0, kFloor + 1, scene == Distant ? 7.0f : 2.5f};
        if (scene == Fatal || scene == Ordinary) {
            check(ragdoll_spawn(game_player(), 0), "dead player is simulated");
            ragdoll_wave(source, 0, 3, 5, 6, 3, 0, scene == Fatal);
        } else
            check(ragdoll_blast_knock(game_player(), source, 2.5f), "player thrown towards standing enemies");
        int hits = 0;
        for (int f = 0; f < frames(4.5f); ++f) {
            for (int i = 1; i <= enemies; ++i) {
                Actor& a = g_actor[i];
                float at[3], r;
                if (knock_tracking() && game_knock_target(&a, at, &r))
                    knock_candidate(&a, at, r);
            }
            knock_frame(game_player(), g_actor[0].top + 9, dt);
            ragdoll_advance(dt);
            for (int i = 0; i <= enemies; ++i) {
                Actor& a = g_actor[i];
                float home[12];
                memcpy(home, a.top, sizeof home);
                bool down = ragdoll_downed(&a) != 0;
                knock_draw(a.top, home);
                draw(i, home);
                memcpy(a.top, home, sizeof home);
                if (!i)
                    continue;
                if (!down && ragdoll_downed(&a))
                    ++hits;
                float x = home[9], z = home[11];
                float knees[] = {x, kFloor + 0.5f, z}, hips[] = {x, kFloor + 1, z}, head[] = {x, kFloor + 1.65f, z};
                ragdoll_man(a.top, home + 9, knees, hips, head);
            }
        }
        printf("  thrown player scene %d hits %d\n", scene, hits);
        bool contact = scene == Pair || scene == Direct || scene == Fatal || scene == Distant;
        check(hits == (contact ? enemies : 0),
            "only a blast-thrown player knocks down each contacted opponent once");
        for (int i = 1; i <= enemies; ++i)
            check(!game_is_dead(&g_actor[i]) && !ragdoll_downed(&g_actor[i]), "opponents recover without damage");
        check(!ragdoll_player_thrown() && !knock_tracking(), "standing up or settling ends player impacts");
    }
    ragdoll_drop_all();
    knock_reset();
    g_test_player = &g_player_object;
    g_actor[0].target = g_actor[1].target = true;
    g_wall_z = 0;
    g_level_on = level;
}

void enemy_lower_landing(const wchar_t* path) {
    bool level = g_level_on;
    const int fallHits = g_fallHits;
    g_level_on = g_platform = true;
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[Knockdown]\r\nEnabled=1\r\nGrenadeBlastEnemies=1\r\n");
    config_load(path);
    Actor& enemy = g_actor[1];
    enum Cause { Push, Bullet, Blast };
    struct Drop { float height; Cause cause; bool retry; };
    for (Drop scene : {Drop{1.55f, Push, true}, Drop{4, Bullet, false}, Drop{7.5f, Blast, true}, Drop{18, Blast, false}}) {
        ragdoll_drop_all();
        knock_reset();
        g_platformHeight = scene.height;
        g_holdLanding = scene.retry;
        g_heldLanding = false;
        make_actor(enemy);
        enemy.alive_dead = false;
        enemy.target = true;
        placement_at(3.14f, 0, kFloor + scene.height, 2.45f, enemy.top);
        const float center[] = {0, kFloor + scene.height + 0.1f, 1};
        const float shove[] = {0, 0, 1};
        check(scene.cause == Blast ? ragdoll_blast_knock(&enemy, center, 2.5f) :
              scene.cause == Bullet ? ragdoll_react(&enemy, kTorso, nullptr, shove, 87.5f, 9, 15) :
              ragdoll_knock(&enemy, shove, 7, 0),
            "a living enemy is knocked off the platform");

        float low = scene.height, highAfterLanding = 0, maxRootGap = 0;
        int blocked = 0, airborneDraws = 0;
        for (int i = 0; i < frames(8.0f); ++i) {
            ragdoll_advance(1.0f / g_fps);
            float home[12], pelvis[12];
            memcpy(home, enemy.top, sizeof home);
            draw(1, home);
            world_of(enemy, 1, pelvis);
            if (home[10] - pelvis[10] > 1.0f) {
                ++airborneDraws;
                maxRootGap = fmaxf(maxRootGap, dist(enemy.top + 9, pelvis + 9));
            }
            // Restore the controller after sampling the temporary draw root.
            memcpy(enemy.top, home, sizeof home);
            float height = pelvis[10] - kFloor;
            low = fminf(low, height);
            if (low < 0.5f)
                highAfterLanding = fmaxf(highAfterLanding, height);
            if (g_holdLanding && g_heldLanding) {
                check(ragdoll_downed(&enemy) && fabsf(home[10] - kFloor - scene.height) < 0.05f,
                    "a rejected landing keeps the enemy in physics and the controller on the ledge");
                if (++blocked >= frames(0.35f))
                    g_holdLanding = false;
            }
            if (!ragdoll_downed(&enemy) && !ragdoll_reacting(&enemy))
                break;
        }
        printf("  enemy drop %.2f cause %d low %.3f rise %.3f feet %.3f z %.3f root gap %.3f blocked %d\n",
            scene.height, scene.cause, low, highAfterLanding, enemy.top[10] - kFloor, enemy.top[11], maxRootGap, blocked);
        if (scene.retry)
            check(blocked >= frames(0.35f), "enemy retries a temporarily unavailable landing");
        check((scene.height <= 2 || airborneDraws > 0) && maxRootGap < 0.6f,
            "the enemy model root follows the hips during a fall");
        check(low < 0.5f && highAfterLanding > 0.75f && highAfterLanding < 1.5f,
            "the visible enemy reaches the lower floor and rises without climbing back to the ledge");
        check(fabsf(enemy.top[10] - kFloor) < 0.05f && enemy.top[11] > 3.0f,
            "the enemy controller stays on the lower floor beyond the platform edge");
        check(!ragdoll_downed(&enemy) && !ragdoll_has(&enemy) && !enemy.alive_dead && g_fallHits == fallHits,
            "the enemy resumes combat without player fall damage");
    }
    ragdoll_drop_all();
    knock_reset();
    g_holdLanding = g_heldLanding = g_platform = false;
    g_platformHeight = 1.55f;
    g_level_on = level;
}

void high_blast(const wchar_t* path) {
    bool level = g_level_on;
    g_level_on = g_platform = true;
    Actor& a = g_actor[0];
    g_test_player = &a;
    write_ini(path, "[Knockdown]\r\nGrenadeBlastPlayer=1\r\n");
    config_load(path);
    check(!g_fallHits, "a car, a normal jump and a level blast cause no fall damage");
    struct Drop { float height, rail, hp; bool god; float door = 0; bool retry = false; };
    for (Drop scene : {Drop{4,0,100,false}, Drop{7.5f,0,100,false}, Drop{7.5f,0,25,false},
                       Drop{14,0.87f,100,false}, Drop{14,0.87f,0.1f,true}, Drop{32,0,100,true},
                       Drop{12.64f,0.835f,0.1f,true,8.15f}, Drop{12.64f,0.835f,0.1f,true,8.35f},
                       Drop{12.64f,0.835f,0.1f,true,8.5f}, Drop{12.64f,0.835f,0.1f,true,8.75f},
                       Drop{12.64f,0.835f,0.1f,true,0,true}}) {
        ragdoll_drop_all();
        knock_reset();
        g_invincible = scene.god;
        g_fallHits = 0;
        g_fallLoss = 0;
        g_fallHP = scene.hp;
        g_platformHeight = scene.height - scene.rail;
        g_vanDoor = scene.door;
        g_holdLanding = scene.retry;
        g_heldLanding = false;
        int blocked = 0;
        make_actor(a);
        a.alive_dead = false;
        placement_at(3.14f, 0, kFloor + scene.height, 2, a.top);
        float center[] = {0, kFloor + g_platformHeight, 0.8f};
        check(ragdoll_blast_knock(&a, center, 2.5f), "player thrown off a high ledge");
        float lowest = scene.height, biggestRise = 0, previous = scene.height + 1, controller = scene.height;
        float maxRootGap = 0, maxFocusGap = 0;
        int airborneDraws = 0;
        for (int i = 0; i < frames(8.0f); ++i) {
            float at[3], radius;
            if (game_knock_target(&a, at, &radius))
                ragdoll_landing(&a, at); // controller stays on the narrow rail
            // Withhold the first safe spots for longer than the old
            // get-up timer allowed. A rejected move must not charge HP.
            if (g_holdLanding && g_heldLanding) {
                check(!g_fallHits && ragdoll_downed(&a), "keep simulating until the lower landing is accepted");
                if (++blocked >= frames(0.45f))
                    g_holdLanding = false;
            }
            ragdoll_advance(1.0f / g_fps);
            float home[12], pelvis[12];
            memcpy(home, a.top, sizeof home);
            controller = home[10] - kFloor;
            draw(0, home);
            world_of(a, 1, pelvis);
            if (home[10] - pelvis[10] > 1.0f) {
                // Visibility is tested against the model root, even though
                // the controller still has to wait on the ledge.
                ++airborneDraws;
                maxRootGap = fmaxf(maxRootGap, dist(a.top + 9, pelvis + 9));
                float focus[3];
                if (ragdoll_camera_target(&a, focus))
                    maxFocusGap = fmaxf(maxFocusGap, dist(focus, pelvis + 9));
                else
                    check(false, "camera tracks Max throughout a high fall");
                if (airborneDraws % 5 == 1)
                    items(a);
            }
            // Removing the model after a draw leaves the game controller intact.
            memcpy(a.top, home, sizeof home);
            float height = pelvis[10] - kFloor;
            lowest = fminf(lowest, height);
            biggestRise = fmaxf(biggestRise, height - previous);
            previous = height;
            if (!ragdoll_downed(&a))
                break;
        }
        bool lethal = !scene.god && (scene.height >= 10 || scene.hp == 25);
        if (scene.retry)
            check(blocked >= frames(0.45f), "delayed lower landing was exercised");
        printf("  high blast %.2f god %d floor %.3f low %.3f step %.3f damage %.1f hits %d dead %d\n",
            scene.height, scene.god, controller, lowest, biggestRise, g_fallLoss, g_fallHits, a.alive_dead);
        printf("  airborne draws %d root gap %.3f focus gap %.3f\n", airborneDraws, maxRootGap, maxFocusGap);
        check(airborneDraws > 0 && maxRootGap < 0.6f && maxFocusGap < 0.8f,
            "the visibility origin and camera stay with the falling body until landing");
        check(lowest < 0.5f && fabsf(controller) < 0.05f && biggestRise < 0.55f,
            "fall all the way to the street without returning to the ledge");
        check(g_fallHits == (scene.height > 5) && fabsf(g_fallLoss - (scene.height < 5 ? 0 : scene.height < 10 ? 50 : 100)) < 0.1f,
            "fall damage scales with height and a bounce cannot charge twice");
        check(!ragdoll_downed(&a) && a.alive_dead == lethal && !!ragdoll_has(&a) == lethal,
            "fall damage transfers the rig to death or lets a survivor stand");
    }
    ragdoll_drop_all();
    g_platform = g_invincible = false;
    g_vanDoor = 0;
    g_holdLanding = g_heldLanding = false;
    g_platformHeight = 1.55f;
    g_test_player = &g_player_object;
    g_level_on = level;
}

void getup_track() {
    // Synthetic variable-length track with a gap between transform keys.
    unsigned char data[42 + 1 + 2 * 51] = {12,18,0,1,0,5};
    data[9] = sizeof data;
    data[13] = 12; data[14] = 19; data[16] = 1; data[22] = 21;
    const unsigned char header[] = {13,20,1,'X',20,30,14,0,13,20,0,14,0,17,5,17,2};
    memcpy(data + 26, header, sizeof header);
    data[43] = data[94] = 17;
    data[45] = data[96] = 26;
    data[95] = 4;
    float m[12];
    placement_at(0, 0, 0.53f, 0, m);
    memcpy(data + 97, m, sizeof m);
    rise_file::Track t;
    auto decode = [&](unsigned len) {
        const unsigned char* p = data;
        return t.parse(p, len) && !len && p == data + sizeof data;
    };
    bool valid = decode(sizeof data);
    check(valid && t.frames == 5 && t.keys == 2 && t.index(1) == 4, "read sparse KF2 track");
    if (valid) {
        t.matrix(1, m);
        check(m[10] == 0.53f, "read unaligned matrix from KF2 track");
    }
    for (unsigned len = 0; len < sizeof data; ++len)
        check(!decode(len), "a truncated KF2 track is rejected");
    data[95] = 0;
    check(!decode(sizeof data), "reject duplicate key times");
    data[95] = 5;
    check(!decode(sizeof data), "reject keys outside the clip");
    data[95] = 4;
    data[28] = 255;
    check(!decode(sizeof data), "reject oversized bone names");
}

void shared_rise(const wchar_t* path) {
    bool level = g_level_on;
    g_level_on = true;
    g_test_player = &g_actor[0];
    write_ini(path, "[Knockdown]\r\nEnabled=1\r\nGrenadeBlastPlayer=1\r\n");
    config_load(path);
    Actor& player = g_actor[0];
    float dt = 1.0f / g_fps;
    make_actor(player);
    player.alive_dead = false;
    placement_at(0.5f, 20, kFloor, 3, player.top);
    // Substitute four known lower tracks. Motion is on the anonymous
    // skeleton node, so copying named local rotations alone won't work.
    for (int id : {34, 105, 176, 247}) {
        ragdoll_rise_animation(&player, id);
        for (int i = 0; i <= 20; ++i) {
            make_actor(player);
            player.alive_dead = false;
            float angle = (id % 70 % 2 ? -1 : 1) * (1 - i / 20.0f) * 1.5707963f;
            float c = cosf(angle), s = sinf(angle);
            // Measured last keys before the game switches to movement.
            float end = id == 105 ? 0.532f : id == 247 ? 0.670f : 0.90f;
            float tail = (end - 0.90f) * fmaxf(0, (i - 12) / 8.0f);
            float pitch[] = {1,0,0, 0,c,s, 0,-s,c, 0,0.17f*(1-c)+tail,0};
            float roll[] = {c,s,0, -s,c,0, 0,0,1, 0,0.23f*(1-c)+tail,0};
            mul(id % 70 < 36 ? pitch : roll, player.node[0].local, player.node[0].local);
            ragdoll_record_rise(player.top);
            ragdoll_record_rise(player.top); // mirror pass
            ragdoll_advance(1.0f / 40);
            ragdoll_rise_animation(&player, -1); // upper track only
        }
        ragdoll_rise_animation(&player, 2);
    }
    float blast[] = {0, kFloor + 1, -3}, shove[] = {0, 0, 1};
    for (int j = 0; j < 3; ++j) {
        Actor& a = g_actor[j];
        make_actor(a);
        a.alive_dead = false;
        placement_at(j == 1 ? 3.14f : 0, j * 3.0f, kFloor, 0, a.top);
        check(j ? ragdoll_knock(&a, shove, 7, 0) : ragdoll_blast_knock(&a, blast, 2.5f),
            "start simultaneous falls after learning a get-up");
    }
    float ended[3] = {}, closest[3] = {2,2,2};
    for (int i = 0; i < frames(4); ++i) {
        ragdoll_advance(dt);
        for (int j = 0; j < 3; ++j) {
            Actor& a = g_actor[j];
            if (!ragdoll_downed(&a))
                continue;
            ended[j] = dt * (i + 1);
            float home[12], hip[12], left[12], right[12];
            memcpy(home, a.top, sizeof home);
            draw(j, home);
            if (j == 0) {
                float focus[3];
                check(ragdoll_camera_target(&a, focus), "tracking through the shared get-up");
            }
            world_of(a, 1, hip);
            check(fabsf(hip[9] - j * 3.0f) < 1.55f, "a get-up never inherits the source actor's place");
            if (ended[j] > 0.96f) {
                world_of(a, 13, left);
                world_of(a, 16, right);
                if (left[10] > kFloor + 0.015f && right[10] > kFloor + 0.025f)
                    closest[j] = fminf(closest[j], fmaxf(left[10], right[10]) - kFloor);
                if (!(i % 5))
                    items(a);
            }
            memcpy(a.top, home, sizeof home);
        }
    }
    for (int j = 0; j < 3; ++j) {
        printf("  shared rise %d duration %.3f hands %.3f\n", j, ended[j], closest[j]);
        check(!ragdoll_downed(&g_actor[j]) && ended[j] > (j ? 1.82f : 1.70f) &&
            ended[j] < (j ? 1.90f : 2.36f), "player and enemies play the learned recovery to completion");
        if (j)
            check(closest[j] < 0.12f, "both hands reach the floor during the shared motion");
    }
    check(ragdoll_camera_landed(game_player()), "native get-up leaves the landing mesh for the lens");
    ragdoll_camera_done();
    Actor& enemy = g_actor[1];
    check(ragdoll_knock(&enemy, shove, 7, 0), "reuse a doll for another learned recovery");
    float home[12], before[kNodes][12];
    for (int i = 0; i < frames(1.24f); ++i) {
        ragdoll_advance(dt);
        memcpy(home, enemy.top, sizeof home);
        draw(1, home);
    }
    for (int n = 1; n < kNodes; ++n)
        world_of(enemy, n, before[n]);
    enemy.alive_dead = true;
    check(ragdoll_spawn(&enemy, 0), "a lethal hit interrupts a shared get-up");
    draw(1, home);
    for (int n = 1; n < kNodes; ++n) {
        float current[12];
        world_of(enemy, n, current);
        check(dist(before[n] + 9, current + 9) < 0.001f, "a shared get-up transfers every bone to physics");
    }
    ragdoll_drop_all();
    g_test_player = &g_player_object;
    g_level_on = level;
}

void dodge_blast(const wchar_t* path) {
    bool level = g_level_on;
    g_level_on = true;
    Actor& player = g_actor[0];
    g_test_player = &player;
    write_ini(path, "[Knockdown]\r\nGrenadeBlastPlayer=1\r\n");
    config_load(path);
    const float dt = 1.0f / g_fps;
    const float distant[] = {0, kFloor, -15}, source[] = {0, kFloor + 0.06f, -1};
    enum Scene { Air, Rising, Jump, Load };
    for (Scene scene : {Air, Rising, Jump, Load}) {
        ragdoll_drop_all();
        make_actor(player);
        player.alive_dead = false;
        placement_at(0, 0, kFloor, 0, player.top);
        ragdoll_rise_animation(&player, scene == Air ? 28 : 168);
        if (scene == Jump || scene == Load) {
            if (scene == Jump)
                ragdoll_rise_animation(&player, 39);
            else
                ragdoll_release_down();
            player.node[0].local[10] += 0.1f;
        }
        float target[12];
        memcpy(target, player.node[0].local, sizeof target);
        if (scene == Air || scene == Rising) {
            const float prone[] = {1,0,0, 0,0,1, 0,-1,0, 0,0.38f,-0.90f};
            mul(prone, target, player.node[0].local);
            ragdoll_rise_animation(&player, -1);
            ragdoll_rise_animation(&player, 168); // reselected in the air
            if (scene == Air)
                player.top[10] += 0.3f;
            else
                ragdoll_rise_animation(&player, 177); // native get-up has started
            check(!ragdoll_blast_knock(&player, distant, 2.5f), "a rejected blast leaves the dive alone");
        }
        float home[12], before[12], head[12];
        world_of(player, node_index("Head"), before);
        check(ragdoll_blast_knock(&player, source, 2.5f), "a close blast interrupts the player");
        check(!!ragdoll_dodge_pending(&player) == (scene == Air || scene == Rising),
            "only an interrupted shoot dodge needs native animation updates");
        memcpy(home, player.top, sizeof home);
        draw(0, home);
        world_of(player, node_index("Head"), head);
        check(dist(before + 9, head + 9) < 0.005f, "physics starts from the actual pose at impact");
        memcpy(player.top, home, sizeof home);
        if (scene == Jump || scene == Load) {
            ragdoll_release_down();
        } else {
            if (scene == Air) {
                player.top[10] = kFloor;
                const float at[] = {0, kFloor + 0.975f, 0};
                ragdoll_landing(&player, at);
            }
            for (int i = 0; i < frames(6) && ragdoll_downed(&player); ++i) {
                if (scene == Air && i < frames(1.6f))
                    ragdoll_dodge_progress(&player, 28);
                else if (i < frames(scene == Air ? 2.3f : 0.7f))
                    ragdoll_dodge_progress(&player, 37);
                else if (ragdoll_dodge_pending(&player))
                    ragdoll_dodge_progress(&player, 0);
                if (scene == Rising && i == frames(1.5f)) {
                    check(ragdoll_blast_knock(&player, source, 2.5f), "a second blast interrupts recovery");
                    check(!ragdoll_dodge_pending(&player), "a second blast cannot restart the finished dive");
                }
                ragdoll_advance(dt);
                if (scene == Air && i < frames(2.3f))
                    check(ragdoll_dodge_pending(&player), "a long dive finishes before handoff");
                if (!ragdoll_downed(&player))
                    break;
                memcpy(home, player.top, sizeof home);
                draw(0, home);
                world_of(player, node_index("Head"), head);
                memcpy(player.top, home, sizeof home);
            }
            check(!ragdoll_downed(&player) && head[10] > kFloor + 1.3f,
                "the last physical get-up frame is upright before control returns");
        }
        check(!memcmp(target, player.node[0].local, sizeof target),
            "release restores the pre-dive stance only for an interrupted shoot dodge");
        check(!ragdoll_dodge_pending(&player), "no interrupted dive survives a release");
    }
    ragdoll_drop_all();
    g_test_player = &g_player_object;
    g_level_on = level;
}

void settings() {
    printf("settings\n");
    wchar_t path[MAX_PATH], folder[MAX_PATH];
    GetTempPathW(MAX_PATH, folder);
    swprintf_s(path, L"%smaxdynamics-test.ini", folder);
    DeleteFileW(path);
    config_load(path);
    check(GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES, "a missing file is written");
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path);
    config_load(path);
    defaults("the new file");
    check(GetPrivateProfileIntW(L"PhysicsFixes", L"HighFPSFix", -1, path) == 1,
        "new INI enables the high FPS jump fix");
    check(GetPrivateProfileIntW(L"PhysicsFixes", L"JumpHeight", -1, path) == 1 &&
        GetPrivateProfileIntW(L"PhysicsFixes", L"ShootDodgeHeight", -1, path) == 2, "new file documents both heights");
    check(GetPrivateProfileIntW(L"WeaponPhysics", L"Enabled", -1, path) == 0, "new INI leaves weapon physics off");
    check(GetPrivateProfileIntW(L"WeaponPhysics", L"HoldWeaponOnDeath", -1, path) == 1 &&
        GetPrivateProfileIntW(L"EnemyReactions", L"NearMissReactions", -1, path) == 1 &&
        GetPrivateProfileIntW(L"EnemyReactions", L"FatalReactions", -1, path) == 1 &&
        !config_hold_weapon_on_death() && !config_near_miss_reactions() && !config_fatal_reactions(),
        "reaction options are documented and respect disabled parent sections");
    for (auto key : {L"Enabled", L"ActiveRagdoll", L"ProneFire"})
        check(GetPrivateProfileIntW(L"ShootDodge", key, -1, path) == 0, "new INI leaves shoot dodge options off");
    for (auto key : {L"Enabled", L"GrenadeImpact", L"GrenadeBlastEnemies", L"GrenadeBlastPlayer",
                     L"ObjectBlastEnemies", L"ObjectBlastPlayer"})
        check(GetPrivateProfileIntW(L"Knockdown", key, -1, path) == 0, "new INI leaves knockdown reactions off");
    for (int mask = 0; mask < 32; ++mask) {
        char settings[256];
        sprintf_s(settings, "[EnemyReactions]\r\nEnabled=%d\r\nNearMissReactions=%d\r\nFatalReactions=%d\r\n"
            "[WeaponPhysics]\r\nEnabled=%d\r\nHoldWeaponOnDeath=%d\r\n",
            mask & 1, !!(mask & 2), !!(mask & 4), !!(mask & 8), !!(mask & 16));
        write_ini(path, settings);
        config_load(path);
        check(config_near_miss_reactions() == ((mask & 3) == 3) &&
            config_fatal_reactions() == ((mask & 5) == 5) && config_hold_weapon_on_death() == ((mask & 25) == 25),
            "independent reaction switches and parent gates");
    }
    write_ini(path, "[EnemyReactions]\r\nEnabled=1\r\n[WeaponPhysics]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_near_miss_reactions() && config_fatal_reactions() && config_hold_weapon_on_death() &&
        GetPrivateProfileIntW(L"WeaponPhysics", L"HoldWeaponOnDeath", -1, path) == -1,
        "an unchanged 1.7 INI inherits all three reactions");
    write_file(path, "[WeaponPhysics]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_weapon_physics(), "explicit opt-in enables weapon physics");
    write_file(path, "[ShootDodge]\r\nEnabled=0\r\nProneFire=1\r\n"
        "[PhysicsFixes]\r\nHighFPSFix=0\r\nJumpHeight=1.0\r\nShootDodgeHeight=1.0\r\n");
    config_load(path);
    check(config_prone_fire() && !config_shoot_dodge() && !config_active_ragdoll() && !config_knockdown() &&
        !config_weapon_physics() && !config_high_fps_fix(), "prone fire works independently of physics options");
    write_file(path, "[ShootDodge]\r\nEnabled=1\r\nActiveRagdoll=1\r\n[Knockdown]\r\nEnabled=1\r\n"
        "GrenadeImpact=1\r\nGrenadeBlastEnemies=1\r\nGrenadeBlastPlayer=1\r\nObjectBlastEnemies=1\r\nObjectBlastPlayer=1\r\n");
    config_load(path);
    check(config_shoot_dodge() && config_active_ragdoll() && config_knockdown() && config_grenade_impact() &&
        config_grenade_blast(0) && config_grenade_blast(1) && config_object_blast(0) && config_object_blast(1),
        "explicit ones in existing files keep every reaction on");
    check(!config_weapon_physics(), "older INI without WeaponPhysics keeps original weapon handling");
    check(!config_prone_fire(), "older INI with shoot dodge collisions keeps the original get-up");
    write_file(path, "[ShootDodge]\r\nEnabled=1\r\nActiveRagdoll=1\r\nProneFire=1\r\n");
    config_load(path);
    check(config_prone_fire() && config_active_ragdoll(), "prone fire can run alongside shoot dodge collisions");
    write_file(path, "[ShootDodge]\r\nProneFire=2\r\n");
    config_load(path);
    check(!config_prone_fire(), "only 1 enables prone fire");
    write_file(path, "[Impulse]\r\n");
    config_load(path);
    defaults("an empty file");
    shoot_dodge(path);
    enemy_knockdown(path);
    grenade_impact(path);
    camera_handoff();
    surviving_blast(path);
    getup_track();
    shared_rise(path);
    dodge_blast(path);
    jump_heights(path);
    jump_timing();
    write_ini(path, "[PhysicsFixes]\r\nJumpHeight=1.0\r\nShootDodgeHeight=1.0\r\n");
    config_load(path);
    check(config_high_fps_fix() && config_jump_height(1) == 1.f,
        "a missing high FPS switch defaults to on with custom heights");
    write_ini(path, "[PhysicsFixes]\r\nHighFPSFix=1\r\n");
    config_load(path);
    check(config_high_fps_fix() && !config_shoot_dodge() && !config_knockdown(),
        "high FPS jumps work independently of collisions and knockdowns");
    write_ini(path, "[PhysicsFixes]\r\nHighFPSFix=2\r\n");
    config_load(path);
    check(!config_high_fps_fix(), "only 1 enables the jump fix");
    write_ini(path, "[Body]\r\nWeight=0\r\nGravity=50\r\n[Explosion]\r\nAnimationTime=-1\r\n"
        "[Molotov]\r\nAnimationTime=60\r\n");
    config_load(path);
    check(config_weight() == 0.2f && config_gravity() == 3.0f && config_blast_time() == 0.0f
        && config_burn_time() == 6.0f, "weight, gravity and the animation times stay within bounds");

    write_ini(path, "[Log]\r\nEnabled=1\r\n[Impulse]\r\nBeretta=abc\r\nIngram=-3\r\nColtCommando=40\r\n"
        "Sniper=1,5\r\nGrenade=\r\n");
    config_load(path);
    check(config_log() != 0, "the log can be turned on");
    check(config_push(3) == 1.0f && config_push(13) == 1.0f && config_push(5) == 1.0f,
        "rubbish and missing lines keep the default");
    check(config_push(8) == 0.0f && config_push(10) == 5.0f && config_push(15) == 1.5f, "numbers stay within 0..5");
    write_ini(path, "[Impulse]\r\nAll=3\r\nBeretta=3\r\nIngram=0.5\r\n");
    config_load(path);
    check(config_push(3) == 5.0f && config_push(8) == 1.5f && config_push(0) == 3.0f, "All multiplies each weapon");

    float travel[3], risen[2];
    const char* const kTimes[] = { "0", "1", "2" };
    for (int i = 0; i < 3; i++) {
        char text[128];
        snprintf(text, sizeof text, "[Impulse]\r\nAll=%s\r\n", kTimes[i]);
        write_ini(path, text);
        config_load(path);
        travel[i] = kill("Beretta, chest, set", 3, "Torso", 1).travel;
    }
    check(travel[0] < travel[1] - 0.25f && travel[2] > travel[1] + 0.25f, "0 stops the push and 2 doubles it");
    for (int i = 0; i < 2; i++) {
        write_ini(path, i ? "[Impulse]\r\nGrenade=2\r\n" : "[Impulse]\r\nGrenade=0\r\n");
        config_load(path);
        kill("corpse for a grenade", 3, "Torso", 1);
        float home[12], pelvis[3];
        placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        float center[3] = { pelvis[0], kFloor + 0.1f, pelvis[2] - 1.5f };
        policy_before_explosion(BLAST_EXPLOSION, nullptr);
        policy_after_explosion(BLAST_EXPLOSION, 13, center, 5.0f);
        float low = pelvis[1], top = pelvis[1];
        for (int frame = 0; frame < frames(3.0f); frame++) {
            ragdoll_advance(1.0f / g_fps);
            draw(0, home);
            game_bone_point(&g_actor[0], "Pelvis", pelvis);
            top = pelvis[1] > top ? pelvis[1] : top;
        }
        risen[i] = top - low;
    }
    /* Explosions are told apart by what fired the projectile. */
    static char shell[3][8];
    const float from[3] = { 40.0f, 0.0f, 0.0f }, to[3] = { 41.0f, 0.0f, 0.0f };
    g_weapon = 14;
    policy_flight_begin(shell[0], from, 1, 0, nullptr);
    policy_flight_end(from, to);
    g_weapon = 3;
    policy_flight_begin(shell[1], from, 0, 14, nullptr);
    policy_flight_end(from, to);
    check(policy_before_explosion(BLAST_EXPLOSION, shell[0]) == 14, "the player's M79 shell is known");
    check(policy_before_explosion(BLAST_EXPLOSION, shell[1]) == 14, "an enemy's M79 shell is known");
    check(policy_before_explosion(BLAST_EXPLOSION, shell[2]) == 13, "any other explosion counts as a grenade");
    check(policy_before_explosion(BLAST_FIRE, shell[2]) == 12, "fire is the Molotov's");
    policy_after_explosion(BLAST_OTHER, 0, from, 1.0f);
    printf("  grenade set to 0 and 2: rose %.2f and %.2f\n", risen[0], risen[1]);
    check(risen[0] < 0.05f && risen[1] > 2.0f, "the grenade follows its setting");
    body_settings(path);
    DeleteFileW(path);
    write_ini(path, "[Impulse]\r\n");
    config_load(path);
    DeleteFileW(path);
}

/* A grenade on the other side of a wall. */
void sheltered_corpse() {
    g_shelter_z = -23.905f - 2.2f;
    kill("corpse behind a wall", 3, "Torso", 1);
    float pelvis[3], home[12];
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    game_bone_point(&g_actor[0], "Pelvis", pelvis);
    float center[3] = { pelvis[0], kFloor + 0.1f, g_shelter_z - 0.5f };
    RagdollAreaContact contact;
    check(!ragdoll_area_contacts(center, 5.f, &contact, 1), "a wall also shelters a corpse from fire");
    policy_before_explosion(BLAST_EXPLOSION, nullptr);
    policy_after_explosion(BLAST_EXPLOSION, 13, center, 5.0f);
    check(moved_in(2.0f, home) < 0.05f, "a wall shelters the lying body");
    g_shelter_z = 0.0f;
}

void blasts() {
    float close = blown(1.0f), middle = blown(3.5f), far_off = blown(7.0f);
    sheltered_corpse();
    doorway();
    const float speeds[] = { 2.0f, 8.0f };
    for (float speed : speeds) {
        blown(1.0f, kWall, speed);
        blown(3.5f, kWall, speed);
        blown(1.0f, kEdge, speed);
    }
    check(close > 2.5f && close < 12.0f, "a close grenade throws him far");
    check(middle > 1.2f && middle < close, "one further off throws him less");
    check(far_off > 0.6f && far_off < middle + 0.3f, "even the edge of the blast throws him");
}

/* Driven into the floor as hard as anything can. */
void driven_down() {
    kill("driven into the floor", 3, "Torso", 1);
    RagdollState s = {};
    float sink = 0.0f, home[12];
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    for (int frame = 0; frame < frames(4.0f); frame++) {
        const float down[3] = { 0.0f, -60.0f, 0.0f };
        if (frame < frames(1.0f))
            ragdoll_hit(&g_actor[0], frame % 3, down, 30.0f);
        ragdoll_advance(frame % 2 ? 1.0f / 15.0f : 1.0f / g_fps);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        sink = s.lowest < sink ? s.lowest : sink;
    }
    printf("  driven: sink %.3f end %.3f\n", sink, s.lowest);
    check(s.lowest > -0.05f && sink > -0.3f, "nothing drives a body through the floor");
}

/* More frames than physics steps: every one of them still shows the body a
   little further on. */
void smooth() {
    kill("shot off the floor at 240 frames a second", 3, "Torso", 1);
    float home[12], at[3], before[3];
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    draw(0, home);
    game_bone_point(&g_actor[0], "Pelvis", before);
    const float push[3] = { 0.0f, 6.0f, -3.0f };
    ragdoll_hit(&g_actor[0], 0, push, 7.0f);
    int still = 0;
    float longest = 0.0f, travel = 0.0f;
    for (int frame = 0; frame < 48; frame++) {
        ragdoll_advance(1.0f / 240.0f);
        draw(0, home);
        game_bone_point(&g_actor[0], "Pelvis", at);
        float moved = dist(at, before);
        still += moved < 1.0e-5f;
        longest = moved > longest ? moved : longest;
        travel += moved;
        memcpy(before, at, sizeof before);
    }
    printf("  smooth: %d frames of 48 stood still, longest move %.3f of %.3f\n", still, longest, travel);
    check(still <= 4 && travel > 0.05f && longest < travel / 48.0f * 3.0f, "the pose moves evenly between physics steps");
}

/* One of the living, standing at (x, z), as his draw reports him. */
char g_standing;

void stand(float x, float z, float head_height = 1.65f) {
    const float feet[3] = { x, kFloor, z }, knees[3] = { x, kFloor + 0.5f * head_height / 1.65f, z };
    const float pelvis[3] = { x, kFloor + head_height * 0.6f, z }, head[3] = { x, kFloor + head_height, z };
    ragdoll_man(&g_standing, feet, knees, pelvis, head);
}

/* A man just dead at the usual spot, his bodies built. */
void dead_man(float home[12], float follow = 0.0f) {
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    check(ragdoll_spawn(&g_actor[0], follow) == 1, "spawn");
    draw(0, home);
}

/* He is thrown backwards off his feet. With `behind` not 0 another man stands
   that far behind him. Returns how far back the pelvis ever gets. */
float thrown(float behind, float head_height, float& rest, bool seen = true) {
    float home[12], pelvis[3], start[3];
    dead_man(home);
    game_bone_point(&g_actor[0], "Pelvis", start);
    if (behind && !seen)
        stand(start[0], start[2] - behind, head_height);
    if (!seen)
        ragdoll_advance(0.5f);
    const float push[3] = { 0.0f, 2.5f, -6.0f };
    for (int i = 0; i < RAGDOLL_PARTS; i++)
        ragdoll_hit(&g_actor[0], i, push, 7.0f);
    float furthest = 0.0f;
    RagdollState s = {};
    float gap = 0.0f, fastest = 0.0f;
    for (int frame = 0; frame < frames(4.0f); frame++) {
        if (behind && seen)
            stand(start[0], start[2] - behind, head_height);
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        game_bone_point(&g_actor[0], "Pelvis", pelvis);
        furthest = start[2] - pelvis[2] > furthest ? start[2] - pelvis[2] : furthest;
        ragdoll_state(&g_actor[0], &s);
        gap = s.max_gap > gap ? s.max_gap : gap;
        fastest = s.max_speed > fastest ? s.max_speed : fastest;
    }
    rest = start[2] - pelvis[2];
    check(gap < 0.08f && fastest < 22.6f && s.lowest > -0.05f, "a body bouncing off a man stays in one piece");
    return furthest;
}

/* Where a collapsing body ends up: with a man who appears inside it (`inside`),
   or who walks into it from the side (`walks`). */
void collapse(bool inside, bool walks, bool before_build, float end[3], float& fastest) {
    float home[12];
    ragdoll_drop_all();
    make_actor(g_actor[0]);
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    if (inside && before_build)
        stand(0.0f, -23.905f);
    ragdoll_spawn(&g_actor[0], 0.0f);
    draw(0, home);
    fastest = 0.0f;
    RagdollState s = {};
    for (int frame = 0; frame < frames(4.0f); frame++) {
        float t = frame / g_fps;
        if (inside)
            stand(0.0f, -23.905f);
        if (walks && t < 0.6f)
            stand(-0.8f + 3.0f * t, -23.905f);
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        fastest = s.max_speed > fastest ? s.max_speed : fastest;
    }
    game_bone_point(&g_actor[0], "Pelvis", end);
}

/* When the bodies take over from an animation that carries the man back at
   2 m/s, with or without another man in the way. */
float carried_into(bool man) {
    float home[12];
    dead_man(home, 1.5f);
    RagdollState s = {};
    for (int frame = 0; frame < frames(3.0f); frame++) {
        if (man)
            stand(0.0f, -23.905f - 1.2f);
        ragdoll_advance(1.0f / g_fps);
        ragdoll_state(&g_actor[0], &s);
        if (s.built)
            return frame / g_fps;
        home[11] -= 2.0f / g_fps;
        draw(0, home);
    }
    return 3.0f;
}

/* The living and the dead. */
void living() {
    printf("the living\n");
    float free_rest, rest, lying_rest, gone_rest;
    float free_far = thrown(0.0f, 1.65f, free_rest);
    float stopped = thrown(1.2f, 1.65f, rest);
    float past_lying = thrown(1.2f, 0.5f, lying_rest);
    float past_gone = thrown(1.2f, 1.65f, gone_rest, false);
    printf("  thrown %.2f (rests %.2f), into a man 1.2 off %.2f (rests %.2f), past one lying %.2f, past one gone %.2f\n",
        free_far, free_rest, stopped, rest, past_lying, past_gone);
    check(free_far > 1.6f, "the throw would carry him past the man");
    check(stopped < 1.0f && rest < 0.9f, "a flying body bounces off a man and does not pass him");
    check(past_lying > 1.6f, "a man lying down is not in the way");
    check(past_gone > 1.6f, "a man no longer drawn is not in the way");

    float alone[3], inside[3], early[3], walked[3], v0, v1, v2, v3;
    collapse(false, false, false, alone, v0);
    collapse(true, false, false, inside, v1);
    collapse(true, false, true, early, v2);
    collapse(false, true, false, walked, v3);
    printf("  man appearing inside moves it %.2f / %.2f (speed %.1f, %.1f, alone %.1f), walking in %.2f\n",
        dist(inside, alone), dist(early, alone), v1, v2, v0, walked[0] - alone[0]);
    check(dist(inside, alone) < 0.15f && dist(early, alone) < 0.15f && v1 < v0 + 1.0f && v2 < v0 + 1.0f,
        "a man appearing inside a corpse does not throw it");
    check(walked[0] - alone[0] > 0.2f, "a man walking into a falling body pushes it");

    float home[12], before[3], after[3];
    dead_man(home);
    for (int frame = 0; frame < frames(6.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
    }
    game_bone_point(&g_actor[0], "Pelvis", before);
    for (int frame = 0; frame < frames(2.0f); frame++) {
        stand(before[0], before[2]);
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
    }
    game_bone_point(&g_actor[0], "Pelvis", after);
    check(dist(before, after) < 0.01f, "a man standing over a lying body leaves it be");

    float met = carried_into(true), ran = carried_into(false);
    printf("  animation: bodies after %.2f s, meeting a man %.2f s\n", ran, met);
    check(ran > 1.4f && met < 0.7f, "a death animation running into a man gives way to the bodies");

    /* The game brings the man back: the corpse goes at once. */
    g_actor[0].alive_dead = false;
    ragdoll_advance(1.0f / g_fps);
    check(!ragdoll_has(&g_actor[0]), "a revived man loses his corpse in the same frame");
    ragdoll_drop_all();

    const float left[3] = { 10.0f, -2.0f, 5.0f };
    const float near_by[3] = { 10.2f, -2.9f, 5.1f }, aside[3] = { 10.5f, -2.0f, 5.0f };
    const float service[3] = { -0.12f, -3.01f, 3.25f }, below[3] = { 10.0f, -4.0f, 5.0f };
    check(park_left_behind(near_by, left) && !park_left_behind(aside, left) && !park_left_behind(below, left),
        "a revived man still where the mod left him is told apart from one placed anew");
    check(park_far(service, left) && !park_far(aside, left), "a body taken away by the game is noticed");
}

/* A camera on a body that is thrown, hits a wall and drops. */
void watching() {
    const float dt = 1.0f / g_fps;
    float eye[3] = {}, speed[3] = {}, body[3] = {};
    float jerk = 0.0f, behind = 0.0f, over = 0.0f;
    for (int frame = 0; frame < frames(4.0f); frame++) {
        float before[3] = { speed[0], speed[1], speed[2] };
        float t = frame * dt;
        body[0] = fminf(6.0f * t, 3.0f);
        body[1] = t < 0.5f ? 0.0f : fmaxf(-1.0f, -5.0f * (t - 0.5f) * (t - 0.5f));
        park_ease(eye, speed, body, 0.2f, dt);
        for (int k = 0; k < 3; k++)
            jerk = fmaxf(jerk, std::abs(speed[k] - before[k]) / dt);
        behind = fmaxf(behind, dist(eye, body));
        over = fmaxf(over, eye[0] - 3.0f);
    }
    printf("  a camera on a flying body: %.2f behind, %.0f m/s2 at most\n", behind, jerk);
    check(behind < 1.4f && over < 0.05f && dist(eye, body) < 0.01f, "a camera keeps up with a body and stops with it");
    check(jerk < 100.0f, "and does not jerk");
}

/* The player dies in the middle of a dive. */
void diving() {
    float home[12], after[3], still[3];
    const float dive[3] = { 5.0f, 1.0f, 0.0f };
    for (int moving = 0; moving < 2; moving++) {
        dead_man(home);
        if (moving)
            ragdoll_moving(&g_actor[0], dive);
        RagdollState s = {};
        float gap = 0.0f;
        for (int frame = 0; frame < frames(6.0f); frame++) {
            ragdoll_advance(1.0f / g_fps);
            draw(0, home);
            ragdoll_state(&g_actor[0], &s);
            gap = fmaxf(gap, s.max_gap);
        }
        game_bone_point(&g_actor[0], "Pelvis", moving ? after : still);
        check(gap < 0.05f && !s.awake, "a man who died moving stays whole and comes to rest");
    }
    printf("  dead in a dive: %.2f further than one who stood\n", after[0] - still[0]);
    check(after[0] - still[0] > 1.0f && after[0] - still[0] < 6.0f, "a man who died in a dive flies on");
}

/* The floor of a room may have the underside of something level with it. It is
   still a floor: a body thrown there flies as far as anywhere else. */
void undersides() {
    float rest, plain = thrown(0.0f, 0.0f, rest);
    const float heights[] = { 0.001f, 0.02f };
    for (float above : heights) {
        g_underside = above;
        float there = thrown(0.0f, 0.0f, rest);
        printf("  thrown %.2f, with an underside %.3f over the floor %.2f\n", plain, above, there);
        check(there > plain * 0.8f, "an underside over the floor does not stop a thrown body");
    }
    g_underside = 0.0f;
    g_sill = -23.905f - 1.6f;
    float over = thrown(0.0f, 0.0f, rest);
    g_sill = 0.0f;
    printf("  over a sill without a floor %.2f\n", over);
    check(over > plain * 0.8f, "a sill without a floor does not stop a thrown body");
}

/* Somebody goes over a lying body at `speed` and on: how far that moves it. */
float walked_over(float speed, bool player, float& fastest) {
    float home[12], before[3], after[3];
    dead_man(home);
    for (int frame = 0; frame < frames(6.0f); frame++) {
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
    }
    game_bone_point(&g_actor[0], "Pelvis", before);
    fastest = 0.0f;
    float gap = 0.0f;
    RagdollState s = {};
    for (int frame = 0; frame < frames(6.0f); frame++) {
        float x = before[0] - 2.0f + speed * frame / g_fps;
        const float feet[3] = { x, kFloor, before[2] };
        if (x < before[0] + 3.0f) {
            if (player)
                ragdoll_player(feet);
            else
                stand(x, before[2]);
        }
        ragdoll_advance(1.0f / g_fps);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        fastest = s.max_speed > fastest ? s.max_speed : fastest;
        gap = s.max_gap > gap ? s.max_gap : gap;
    }
    ragdoll_player(nullptr);
    game_bone_point(&g_actor[0], "Pelvis", after);
    check(gap < 0.05f && s.lowest > -0.05f && !s.awake, "a body walked over stays whole and comes to rest");
    return after[0] - before[0];
}

void walking() {
    float v[3];
    float run = walked_over(5.0f, false, v[0]), walk = walked_over(1.6f, false, v[1]);
    float player = walked_over(5.0f, true, v[2]);
    printf("  a man running over a body moves it %.2f (%.1f m/s), walking %.2f (%.1f), the player running %.2f (%.1f)\n",
        run, v[0], walk, v[1], player, v[2]);
    check(run > 0.1f && run < 0.9f && player > 0.1f && player < 0.9f, "running over a body brushes it aside");
    check(walk > 0.03f && walk < 0.9f, "walking over a body nudges it");
    check(v[0] < 6.0f && v[1] < 4.0f && v[2] < 6.0f, "and does not send it flying");
}

/* A roomful of dead men: what a frame costs. */
void crowd() {
    ragdoll_drop_all();
    const int men = 24;
    static float home[men][12];
    LARGE_INTEGER a, b, hz;
    QueryPerformanceFrequency(&hz);
    for (int k = 0; k < men; k++) {
        make_actor(g_actor[k]);
        placement_at(0.7f * k, 1.2f * (k % 6), kFloor, -20.0f + 1.2f * (k / 6), home[k]);
        memcpy(g_actor[k].top, home[k], 48);
        const float push[3] = { 3.0f, 2.0f, 5.0f };
        ragdoll_spawn(&g_actor[k], 0.0f);
        ragdoll_hit(&g_actor[k], 1, push, 7.0f);
    }
    double first = 0.0, last = 0.0, worst = 0.0;
    for (int frame = 0; frame < frames(10.0f); frame++) {
        QueryPerformanceCounter(&a);
        ragdoll_advance(1.0f / g_fps);
        QueryPerformanceCounter(&b);
        double ms = 1000.0 * (double)(b.QuadPart - a.QuadPart) / (double)hz.QuadPart;
        if (frame < frames(1.0f))
            first += ms / frames(1.0f);
        if (frame >= frames(9.0f))
            last += ms / frames(1.0f);
        worst = ms > worst ? ms : worst;
        for (int k = 0; k < men; k++)
            draw(k, home[k]);
        record_frame(men);
    }
    printf("%d men falling at once: %.2f ms a frame, worst %.2f; at rest %.3f\n", men, first, worst, last);
    ragdoll_drop_all();
}

/* A death pose by its joint angles. Directions are right, up, forward of the
   body part above; an arm's direction is given for the right one and mirrored. */
struct Stance {
    const char* name;
    float height;               /* of the hips */
    float lean, yaw;            /* of the trunk on the hips, degrees forward and to the right */
    float head;                 /* turn of the head, degrees */
    V arm[2], fore[2];          /* upper arm and forearm, right then left */
    float hip[2], out[2], knee[2];  /* degrees: thigh forward, out, knee bent */
};

V turned(V v, float yaw, float pitch) {
    float c = (float)cos(pitch), s = (float)sin(pitch);
    V a = { v.x, v.y * c - v.z * s, v.y * s + v.z * c };
    float cy = (float)cos(yaw), sy = (float)sin(yaw);
    return { a.x * cy + a.z * sy, a.y, -a.x * sy + a.z * cy };
}

void stance_positions(const Stance& t, float pos[][3]) {
    const float deg = 3.14159265f / 180.0f;
    auto put = [&](const char* name, V v) {
        int i = node_index(name);
        pos[i][0] = v.x;
        pos[i][1] = v.y;
        pos[i][2] = v.z;
    };
    V hips = { 0, t.height, 0 };
    put("skeleton", { 0, 0, 0 });
    put("Pelvis", hips + V{ 0, 0.048f, 0.012f });
    float lean = t.lean * deg, yaw = t.yaw * deg;
    V torso = hips + V{ 0, 0.169f, 0.01f };
    put("Torso", torso);
    auto chest = [&](V v) { return turned(v, yaw, lean); };
    put("Neck", torso + chest({ 0, 0.47f, 0.01f }));
    put("Head", torso + chest({ 0, 0.56f, 0.016f }));
    for (int k = 0; k < 2; k++) {
        float side = k == 0 ? 1.0f : -1.0f;
        const char* s = k == 0 ? "R" : "L";
        char name[16];
        auto with = [&](const char* part) {
            snprintf(name, sizeof name, "%s-%s", part, s);
            return name;
        };
        V shoulder = torso + chest({ 0.233f * side, 0.386f, 0 });
        V arm = unit({ t.arm[k].x * side, t.arm[k].y, t.arm[k].z });
        V fore = unit({ t.fore[k].x * side, t.fore[k].y, t.fore[k].z });
        V elbow = shoulder + chest(arm) * 0.30f, wrist = elbow + chest(fore) * 0.28f;
        put(with("UpArm"), shoulder);
        put(with("LoArm"), elbow);
        put(with("Hand"), wrist);
        if (k == 0)
            put("Gun", wrist + chest(fore) * 0.08f);
        float flex = t.hip[k] * deg, out = t.out[k] * deg, bent = t.knee[k] * deg;
        V hip = hips + V{ 0.117f * side, 0, 0 };
        V thigh = { side * (float)sin(out), -(float)(cos(out) * cos(flex)), (float)(cos(out) * sin(flex)) };
        V shin = { thigh.x, -(float)(cos(out) * cos(flex - bent)), (float)(cos(out) * sin(flex - bent)) };
        V knee = hip + thigh * 0.392f, ankle = knee + unit(shin) * 0.427f;
        put(with("UpLeg"), hip);
        put(with("LoLeg"), knee);
        put(with("Foot"), ankle);
        V toe = across(unit(shin), { 0, 0, 1 });
        put(with("Toe"), ankle + toe * 0.127f + unit(shin) * 0.081f);
    }
}

const Stance kStances[] = {
    { "aiming, arms straight", 0.87f, 5, 0, 0, { { -0.3f, 0, 1 }, { -0.3f, 0, 1 } }, { { -0.3f, 0, 1 }, { -0.3f, 0, 1 } },
        { 5, -5 }, { 5, 5 }, { 0, 0 } },
    { "gun at the chest", 0.87f, 10, 0, 0, { { 0.1f, -1, 0.35f }, { 0.1f, -1, 0.35f } },
        { { -0.75f, 0.65f, 0.15f }, { -0.75f, 0.65f, 0.15f } }, { 10, 0 }, { 5, 5 }, { 10, 5 } },
    { "arms overhead", 0.87f, -10, 0, 0, { { 0.25f, 1, 0 }, { 0.25f, 1, 0 } }, { { -0.1f, 1, -0.1f }, { -0.1f, 1, -0.1f } },
        { 0, 0 }, { 8, 8 }, { 5, 5 } },
    { "crouched", 0.45f, 40, 0, 0, { { 0.2f, -0.7f, 0.7f }, { 0.2f, -0.7f, 0.7f } },
        { { -0.4f, 0.1f, 1 }, { -0.4f, 0.1f, 1 } }, { 105, 95 }, { 12, 12 }, { 130, 125 } },
    { "crossed legs", 0.86f, 0, 0, 0, { { 0.2f, -1, 0 }, { 0.2f, -1, 0 } }, { { 0.1f, -1, 0.3f }, { 0.1f, -1, 0.3f } },
        { 20, -5 }, { -18, -18 }, { 15, 10 } },
    { "twisted", 0.80f, 25, 70, 80, { { 0.3f, -0.3f, -1 }, { -0.9f, -0.1f, 0.4f } },
        { { -1, 0.1f, -0.2f }, { -0.5f, 0.6f, -0.6f } }, { 125, -35 }, { 55, -30 }, { 150, 0 } },
    { "hands crossed in the chest", 0.87f, 0, 0, 0, { { -0.2f, -1, 0.25f }, { -0.2f, -1, 0.25f } },
        { { -1, 0.35f, -0.35f }, { -1, 0.15f, -0.35f } }, { 0, 0 }, { 4, 4 }, { 0, 0 } },
};
const int kStanceCount = (int)(sizeof kStances / sizeof kStances[0]);

enum Effect { kDieFall, kDieShot, kDieBurst, kDieBlast, kDieWall, kDieDrop, kDieEffects };
const char* const kEffectName[kDieEffects] = { "fall", "shot", "burst", "blast", "wall", "drop" };

struct Outcome {
    float over, depth;          /* at rest */
    float early;                /* fastest part in the first half second */
    float flex, back, gap;
    int over_part, deep[2];
};

Outcome die(const float pos[][3], int effect) {
    float home[12], world[64][12];
    ragdoll_drop_all();
    skeleton_world(pos, world);
    set_pose(g_actor[0], world);
    placement_at(0.0f, 0.0f, kFloor, -23.905f, home);
    memcpy(g_actor[0].top, home, 48);
    g_level_on = true;
    g_wall_z = effect == kDieWall ? -23.905f - 0.7f : 0.0f;
    check(ragdoll_spawn(&g_actor[0], 0.0f) == 1, "spawn");
    draw(0, home);
    const float shot[3] = { 0, 3.2f, -7.9f };
    const float burst[3] = { 0, 2.2f, -5.6f };
    if (effect == kDieShot || effect == kDieWall)
        ragdoll_hit(&g_actor[0], 1, shot, 7.0f);
    if (effect == kDieBlast) {
        const float source[3] = { home[9] + 0.8f, kFloor, home[11] + 0.6f };
        ragdoll_wave(source, 0.0f, 2.0f, 5.0f, 7.0f, 3.0f, 0.75f, 1);
    }
    if (effect == kDieDrop) {
        const float up[3] = { 1.0f, 5.0f, 1.0f };
        ragdoll_moving(&g_actor[0], up);
    }
    Outcome o = {};
    RagdollState s = {};
    for (int frame = 0; frame < frames(9.0f); frame++) {
        if (effect == kDieBurst && frame < frames(1.0f) && frame % frames(1.0f / 12.0f) == 0)
            ragdoll_hit(&g_actor[0], 1, burst, 2.0f);
        /* A frame may straddle the half-second mark. Sample at the
           boundary, then advance the rest of that frame before drawing. */
        const float cutoff = 0.5f * g_fps;
        float dt = 1.0f / g_fps;
        if (effect == kDieFall && frame < cutoff && frame + 1 > cutoff) {
            float before = (cutoff - frame) / g_fps;
            ragdoll_advance(before);
            ragdoll_state(&g_actor[0], &s);
            o.early = fmaxf(o.early, s.max_speed);
            dt -= before;
        }
        ragdoll_advance(dt);
        draw(0, home);
        ragdoll_state(&g_actor[0], &s);
        if (frame + 1 <= cutoff)
            o.early = fmaxf(o.early, s.max_speed);
        o.flex = fmaxf(o.flex, s.max_flex);
        o.back = fminf(o.back, s.min_flex);
        o.gap = fmaxf(o.gap, s.max_gap);
    }
    o.over = s.over_limit;
    o.over_part = s.over_part;
    o.depth = s.depth;
    o.deep[0] = s.deep[0];
    o.deep[1] = s.deep[1];
    g_level_on = false;
    g_wall_z = 0.0f;
    return o;
}

/* Whatever he died doing and whatever happens to him then, he comes to lie in a
   pose a body can take, with no part of him inside another. */
void death_poses() {
    printf("death poses: degrees past a limit / cm inside, at rest\n");
    g_quiet = true;
    float worst_over = 0.0f, worst_depth = 0.0f;
    for (int p = 0; p < kStanceCount; p++) {
        float pos[64][3];
        stance_positions(kStances[p], pos);
        char row[1024];
        int n = snprintf(row, sizeof row, "  %-28s", kStances[p].name);
        Outcome all[kDieEffects];
        for (int effect = 0; effect < kDieEffects; effect++) {
            Outcome o = all[effect] = die(pos, effect);
            n += snprintf(row + n, sizeof row - n, " %s %.0f/%.1f", kEffectName[effect], o.over, o.depth * 100.0f);
            if (o.over > 5.0f)
                n += snprintf(row + n, sizeof row - n, " %s", kBoneName[o.over_part]);
            if (o.depth > 0.02f)
                n += snprintf(row + n, sizeof row - n, " %s>%s", kBoneName[o.deep[1]], kBoneName[o.deep[0]]);
            worst_over = fmaxf(worst_over, o.over);
            worst_depth = fmaxf(worst_depth, o.depth);
        }
        printf("%s  fall peak in first 0.5 s %.3f m/s\n", row, all[kDieFall].early);
        for (int effect = 0; effect < kDieEffects; effect++) {
            const Outcome& o = all[effect];
            check(o.over <= 5.0f, "a lying body is inside the joint limits");
            /* Jolt leaves 2 cm of overlap alone. */
            check(o.depth < 0.021f, "no part of a lying body is inside another");
            check(o.gap < 0.08f && o.back > -40.0f, "the pose it died in does not tear it apart");
            if (effect == kDieFall)
                check(o.early < 4.5f, "a pose past the limits is eased, not snapped, back");
        }
    }
    printf("  worst at rest: %.0f degrees past a limit, %.1f cm inside\n", worst_over, worst_depth * 100.0f);
    g_quiet = false;
    ragdoll_drop_all();
}

} // namespace

static void check_weapons(const wchar_t* path) {
    float player[3] = {0,kFloor,0}, other[3] = {0,kFloor,-3};
    float pose[12] = {1,0,0,0,1,0,0,0,1,0,kFloor+1.25f,0}, out[12];
    float speed[3] = {0,0,5}, dir[3] = {0,0,1};
    float a[3] = {0,kFloor+1.25f,-2}, b[3] = {0,kFloor+1.25f,2};
    check(weapon_single(4)==3 && weapon_pair(8)==9 && !weapon_pair(5), "dual inventory mapping");
    check(weapon_hand(a,dir,b,pose+9)==1 && weapon_hand(a,dir,pose+9,b)==0, "nearer hand wins overlap");
    check(weapon_held(3, pose, a, dir, 2.f) >= 0 && weapon_held(3, pose, a, dir, 1.8f) < 0,
        "held grip only blocks a bullet that reaches it");
    float cross[3] = {1, pose[10]+.06f, .52f}, across[3] = {-1,0,0};
    check(weapon_held(7, pose, cross, across, 2.f) > 0 && weapon_held(3, pose, cross, across, 2.f) < 0,
        "side shot can strike an extended barrel");
    cross[2] = -.16f;
    check(weapon_held(3, pose, cross, across, 2.f) < 0, "forearm outside the grip is not protected");
    write_ini(path, "[WeaponPhysics]\r\nEnabled=0\r\n");
    config_load(path);
    g_level_on=true;
    check(!config_weapon_physics() && !weapon_spawn(0,3,pose,speed,nullptr), "disabled weapon physics leaves game in control");
    write_ini(path, "[WeaponPhysics]\r\nEnabled=1\r\n");
    config_load(path);
    check(config_weapon_physics(), "weapon scenarios explicitly enable weapon physics");
    g_wall_z=-1;
    g_level_on=false;
    check(weapon_spawn(0,3,pose,speed,nullptr) && !weapon_spawn(0,3,pose,speed,nullptr), "first drop creates Jolt before any corpses");
    ragdoll_advance(1/g_fps);
    check(weapon_pose(0,out) && fabsf(out[10]-pose[10])<.001f && fabsf(out[11])<.001f,
        "hold the drop when the game's draw list is empty");
    g_level_on=true;
    g_edge_z=-1;
    weapon_collect_level();
    check(!weapon_supported(0), "geometry in another room cannot start a drop without its floor");
    g_edge_z=60;
    weapon_collect_level();
    check(weapon_supported(0), "the complete view supplies the missing floor");
    check(weapon_reach(0,1,player,player)>1 && weapon_reach(0,0,player,player)<=1,
        "Max can catch in flight without immediate owner pickup");
    check(weapon_strike(a,b,1.0f)<0, "no impulse through wall");
    check(weapon_route(0,other,player,0,dir)==1, "can approach a reachable point");
    for (int i=0; i<frames(.27f); ++i) ragdoll_advance(1/g_fps);
    check(weapon_pose(0,out) && out[11]>.85f && out[10]>kFloor+.5f,"weapon moves in air");
    check(!weapon_grounded(0), "other enemies cannot intercept an airborne gun");
    check(weapon_reach(0,1,player,player)>1, "weapon left owner's reach");
    float l[3]={out[9]-1,out[10],out[11]},r[3]={out[9]+1,out[10],out[11]};
    check(weapon_strike(l,r,1.25f)==0, "second bullet redirects airborne gun");
    for (int i=0; i<frames(2.5f); ++i) ragdoll_advance(1/g_fps);
    check(weapon_pose(0,out) && out[10]>kFloor-.01f && out[10]<kFloor+.19f && out[9]>.25f,
        "shot redirects weapon and floor supports it");
    float feet[3]={out[9],kFloor,out[11]};
    check(weapon_grounded(0) && weapon_accessible(0,player) && !weapon_accessible(0,other),
        "only a path with clear ground and no wall can lead to another enemy's gun");
    {
        const float safe[] = {4,kFloor,0}, end[] = {2,kFloor,0}, step[] = {.01f,kFloor,0};
        const float byWall[] = {0,kFloor,-.75f}, pastWall[] = {2,kFloor,-.75f};
        const float inWay[] = {1,kFloor,.5f};
        check(weapon_roll_clear(0,pose,player,end,safe,1) && weapon_roll_clear(0,pose,player,step,safe,0),
            "a level corridor permits a roll and a short slow-motion step");
        check(!weapon_roll_clear(0,pose,player,other,safe,1) && !weapon_roll_clear(0,pose,other,player,safe,1),
            "either face of a thin wall blocks a roll");
        check(!weapon_roll_clear(0,pose,byWall,pastWall,safe,1), "the shoulder cannot cross the wall");
        check(!weapon_roll_clear(0,pose,player,end,inWay,1), "Max blocks the middle of the roll");
    }
    check(weapon_reach(0,1,feet,feet)<=1, "former owner can recover at the new location");
    {
        float close[] = {feet[0], kFloor, feet[2]+.68f};
        check(weapon_reach(0,1,close,close)<=1, "a gun within arm's reach");
        testDoor.key=&testDoor;
        testDoor.half[0]=1.f;
        testDoor.half[1]=1.f;
        testDoor.half[2]=.04f;
        placement_at(0,feet[0],kFloor+1,feet[2]+.34f,testDoor.world);
        ragdoll_advance(1/g_fps);
        check(weapon_reach(0,1,close,close)>1 && weapon_reach(0,0,close,close)>1,
            "neither runner nor player can reach through a closing door");
        check(!weapon_melee_clear(close, feet), "a door also blocks an enemy swing");
        check(!weapon_route(0,close,player,0,dir) || dir[2]>-.90f,
            "the runner cannot continue straight through the door after a cancelled roll");
        testDoor={};
        ragdoll_advance(1/g_fps);
        check(weapon_reach(0,1,close,close)<=1, "removing the door restores reach");
        check(weapon_melee_clear(close, feet), "moving the door restores melee reach");
    }
    float above[3] = {out[9]-.35f,out[10]+1,out[11]};
    check(weapon_strike(above,out+9,4.7f)==0, "downward shot wakes a resting weapon");
    for (int i=0; i<frames(.22f); ++i) ragdoll_advance(1/g_fps);
    check(weapon_pose(0,out) && out[9]-feet[0]>.35f, "floor impact sends the gun across the floor");
    for(int k=0;k<3;++k) l[k]=r[k]=out[9+k];
    l[0]-=1; r[0]+=1;
    check(weapon_strike(l,r,2.0f)==0, "shooting a resting gun wakes it");
    weapon_retire(0);
    check(!weapon_pose(0,out) && weapon_strike(l,r,1)<0, "pickup removes weapon exactly once");
    weapon_remove(0);
    // At full extension the gun starts beyond the catch radius. A shot
    // towards the owner can cross back into it on the very first step.
    pose[9]=.77f;
    float inward[3]={-4,0,0};
    check(weapon_spawn(0,3,pose,inward,nullptr), "weapon initially at arm's length");
    for (int i=0; i<frames(.08f); ++i) {
        ragdoll_advance(1/g_fps);
        check(weapon_reach(0,1,player,player)>1, "extended arm cannot recatch inward launch");
    }
    check(weapon_reach(0,0,player,player)<=1, "Max can still intercept the same launch");
    weapon_remove(0);
    pose[9]=0;
    pose[10]=kFloor+.14f;
    check(weapon_spawn(0,7,pose,speed,nullptr), "low disarm during a crouch");
    check(weapon_reach(0,1,player,player)>1, "zero substeps do not count as a landed weapon");
    weapon_remove(0);
    pose[10]=kFloor+1.25f;
    check(weapon_spawn(0,8,pose,speed,nullptr), "new drop can reuse a slot");
    ragdoll_drop_all();
    check(!weapon_pose(0,out), "level reset releases dropped guns");
    {
        const float safe[] = {4,kFloor,0}, end[] = {2,kFloor,0}, acrossGap[] = {0,kFloor,2};
        const float nearGap[] = {0,kFloor,1}, alongGap[] = {2,kFloor,1};
        const float stepFrom[] = {.52f,kFloor,0}, stepTo[] = {.71f,kFloor,0};
        check(!weapon_roll_clear(0,pose,player,end,safe,1), "a roll cannot use an unloaded room");
        g_wall_z=0;
        g_sill=1.15f;
        check(weapon_spawn(0,3,pose,speed,nullptr), "roll path with a narrow floor gap");
        g_sill=0;
        check(!weapon_roll_clear(0,pose,player,acrossGap,safe,1),
            "downward facing triangles cannot bridge a gap");
        check(!weapon_roll_clear(0,pose,nearGap,alongGap,safe,1),
            "a roll needs support on both sides");
        check(weapon_roll_clear(0,pose,player,end,safe,1), "straight path away from the ledge");
        testDoor.key=&testDoor;
        testDoor.half[0]=.36f;
        testDoor.half[1]=1.f;
        testDoor.half[2]=.04f;
        placement_at(0,1.30f,kFloor+1,.62f,testDoor.world);
        ragdoll_advance(1/g_fps);
        check(weapon_roll_clear(0,pose,stepFrom,stepTo,safe,0), "the open door leaves room for a step");
        placement_at(0,1.30f,kFloor+1,.14f,testDoor.world);
        ragdoll_advance(1/g_fps);
        check(!weapon_roll_clear(0,pose,stepFrom,stepTo,safe,0),
            "the closing door stops the next step before the actor reaches its edge");
        testDoor={};
        ragdoll_advance(1/g_fps);
        stand(1,0);
        check(!weapon_roll_clear(0,pose,player,end,safe,1) && weapon_roll_clear(0,&g_standing,player,end,safe,1),
            "a standing enemy blocks the roll, the runner's own model does not");
        ragdoll_drop_all();
        g_underside=1.55f;
        check(weapon_spawn(0,3,pose,speed,nullptr) && !weapon_roll_clear(0,pose,player,end,safe,1),
            "the runner needs space to stand up");
        g_underside=0;
        ragdoll_drop_all();
    }
    // DropOnDeath can fire between views, after the body saw the full room.
    float home[12], still[3] = {0,0,0};
    make_actor(g_actor[0]);
    placement_at(0,0,kFloor,-23.905f,home);
    memcpy(g_actor[0].top,home,48);
    g_wall_z=0;
    check(ragdoll_spawn(&g_actor[0],0)==1,"spawn drop owner");
    draw(0,home);
    g_level_on=false;
    pose[9]=.5f; pose[11]=home[11];
    check(weapon_spawn(0,3,pose,still,&g_actor[0]),"death weapon has an existing floor");
    {
        const float left[] = {-1.5f,kFloor,home[11]}, right[] = {1.5f,kFloor,home[11]};
        check(!weapon_roll_clear(0,pose,left,right,player,1) &&
            weapon_roll_clear(0,g_actor[0].top,left,right,player,1),
            "a fallen actor occupies the path even when the gun shares its floor");
    }
    for (int i=0; i<frames(1.3f); ++i) ragdoll_advance(1/g_fps);
    check(weapon_pose(0,out) && out[10]>kFloor-.01f && out[10]<kFloor+.19f,
        "death weapon lands even if no more geometry is delivered");
    ragdoll_drop_all();
    g_level_on=false; g_wall_z=0;
    printf("weapon physics checked at %.0f FPS\n",g_fps);
}

#include "reaction_policy_test.inl"
#include "reaction_test.inl"
#include "contact_test.inl"
#include "corpse_contact_test.inl"
#include "cab_test.inl"
#include "blast_profile.inl"
#include "near_pose_test.inl"
#include "near_miss_test.inl"
#include "grip_test.inl"
#include "mixed_profile.inl"
#include "live_settings_test.inl"
#include "dive_knock_test.inl"

int main(int argc, char** argv) {
    if (argc > 1 && atof(argv[1]) >= 20.0)
        g_fps = (float)atof(argv[1]);
    printf("ragdoll test at %.0f frames a second\n", g_fps);
    wchar_t base[MAX_PATH], temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    swprintf_s(base, L"%smaxdynamics-test-base.ini", temp);
    bool serial = argc > 3 && !strcmp(argv[3], "serial");
    write_ini(base, serial ? "[PhysicsFixes]\r\nWorkerThreads=0\r\n" : "");
    config_load(base);
    if (argc > 2 && !strcmp(argv[2], "wounds")) {
        g_level_on = true;
        corpse();
        sheltered_corpse();
        pool_surfaces();
        shadow_surfaces();
        dust_landings();
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "corpse-contact")) {
        check_corpse_contacts();
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "cabs")) {
        check_cabs(base, true);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "live-settings")) {
        live_settings(base);
        dive_knock_settings(base);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "mixed-profile")) {
        mixed_profile(base, argc > 3 ? atoi(argv[3]) & 7 : 7);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && (!strcmp(argv[2], "blast-profile") || !strcmp(argv[2], "blast-doors"))) {
        backgroundDoors = !strcmp(argv[2], "blast-doors") ? MAX_DOORS : 0;
        blast_profile();
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "profile")) {
        g_quiet = g_level_on = profiling = true;
        g_weapon = 3;
        write_ini(base, serial ? "[EnemyReactions]\r\nEnabled=1\r\n[PhysicsFixes]\r\nWorkerThreads=0\r\n"
                               : "[EnemyReactions]\r\nEnabled=1\r\n");
        config_load(base);
        for (int count : {1, 2, 6, 24}) {
            poseChecksum = 2166136261u;
            reaction_cost(count, 1.0f / g_fps);
            printf("pose check %d %08x\n", count, poseChecksum);
        }
        poseChecksum = 2166136261u;
        g_level_on = false;
        crowd();
        printf("pose check crowd %08x\n", poseChecksum);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "misses")) {
        check_near_pose(base);
        check_near_misses(base);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "contacts")) {
        check_contacts(base);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "reactions")) {
        check_reaction_policy(base);
        check_reactions(base);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    if (argc > 2 && !strcmp(argv[2], "weapons")) {
        check_weapons(base);
        check_reaction_policy(base);
        check_reactions(base);
        check_contacts(base);
        check_near_pose(base);
        check_near_misses(base);
        check_grip(base);
        DeleteFileW(base);
        return g_failures ? 1 : 0;
    }
    DeleteFileW(base);
    const float back_hit[3] = { 0, 3.2f, -7.9f };
    const float front_hit[3] = { 0, 3.2f, 7.9f };
    const float side_hit[3] = { 7.9f, 3.2f, 0 };
    const float blast[3] = { 1.0f, 8.0f, -1.0f };
    const float soft[3] = { 0, 0.2f, 0 };

    run("shot in the chest from the front", 0.0f, -10.029f, 1, back_hit, false);
    check_level_indices();
    run("shot in the head from behind", 1.9f, 12.02f, 2, front_hit, false);
    run("shot in the knee from the side", -2.4f, 0.0f, 10, side_hit, false);
    run("blast", 0.7f, 30.0f, 0, blast, false);
    run("plain collapse", 3.1f, -40.0f, 0, soft, false);
    run("two bodies in one place", 0.4f, 5.0f, 1, back_hit, true);
    g_level_on = true;
    g_wall_z = -23.905f - 0.7f;
    run("against a wall of level triangles", 0.0f, -10.029f, 1, back_hit, false);
    g_wall_z = 0.0f;
    run("on the floor of the level", 0.0f, -10.029f, 1, back_hit, true);

    rooms();
    bullets();
    sniper_camera();
    corpse();
    somersaults();
    blasts();
    driven_down();
    smooth();
    living();
    undersides();
    walking();
    watching();
    diving();
    death_poses();
    settings();
    crowd();
    thrown_player(base);
    enemy_lower_landing(base);
    high_blast(base);
    check_cabs(base, false);
    physics_timing();
    DeleteFileW(base);

    if (g_failures) {
        printf("ragdoll test: %d failures\n", g_failures);
        return 1;
    }
    printf("ragdoll test ok\n");
    return 0;
}
