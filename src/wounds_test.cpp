// Driver-shaped fixtures exercise the actual callbacks and worker pool
// without loading game code or using a graphics device.
#include "wounds.cpp"
#include <cstdio>
#include <cstdlib>

namespace {
DWORD mainThread;
int groundReads, floorDraws;
int shadowReads;
bool casts, expectShadow, expectBlood;
float shadowX;
unsigned shoeCount;
bool onFloor;
int processed, emitted, layers, resets, paletteReads;
float xOffset, roomOffset = 4;
bool lastPlayer, offscreenDead, rich, strong;
V lastLocal{};
bool spreadRig;
unsigned lastToken, lastCount;
V lastVertex{};
Bytes lastBuffer;
void check(bool pass, int line) {
    if (!pass) {
        std::fprintf(stderr, "wounds_test failed at line %d\n", line);
        std::exit(1);
    }
}
#define CHECK(c) check(!!(c), __LINE__)
#define MAIN() CHECK(mainThread == GetCurrentThreadId())

template<class T> void put(Bytes p, unsigned offset, T value) {
    std::memcpy(p + offset, &value, sizeof(value));
}

struct Model {
    unsigned char mesh[0x20]{}, vb[0x78]{}, tb[0x30]{};
    V p[3] = {{-.1f,-.2f,0}, {.1f,-.2f,0}, {0,.1f,0}};
    V n[3] = {{0,0,1},{0,0,1},{0,0,1}};
    unsigned short tris[3] = {0,1,2};
    float weights[3] = {1,1,1};
    Model() {
        put(mesh, 0x18, vb);
        put(mesh, 0x1c, tb);
        put(vb, 8, 3);
        put(vb, 12, 0x130);
        put(vb, 0x2c, p);
        put(vb, 0x30, n);
        put(vb, 0x5c, weights);
        put(tb, 8, 1);
        put(tb, 0x2c, tris);
    }
};

struct Man {
    unsigned char top[0x134]{}, object[0x134]{}, output[0x10]{};
    float bone[12], room[12];
    float* bones[1] = {bone};
    Man() {
        rooms_identity(room);
        rooms_identity(bone);
        room[9] = 4;
        put(object, 0xf4, top);
        put(object, 0x12c, bones);
        put(object, 0x130, bones + 1);
        put(output, 4, object);
    }
    void shoot(int id, bool dead = false, int part = kTorso, int weapon = 5, bool player = false,
               float rangeMeters = -1.f) {
        float contact[3] = {xOffset, .09f, 0}, dir[3] = {0,0,-1};
        wounds_hit(this, id, top, part, contact, dir, weapon, 40, dead, player, rangeMeters);
    }
    void draw(Model& m, bool player = false, bool dead = false) {
        wounds_place(top, room, room, player, dead);
        process(m.mesh, nullptr, object, 0, nullptr);
        CHECK(*reinterpret_cast<Bytes*>(m.mesh + 0x18) == m.vb);
        emit(output, nullptr, nullptr);
    }
};

void __fastcall base_process(Bytes mesh, void*, Bytes, int, void*) {
    MAIN();
    lastBuffer = *reinterpret_cast<Bytes*>(mesh + 0x18);
    ++processed;
}
void __fastcall base_emit(Bytes, void*, void*) { MAIN(); ++emitted; }
void finish(const std::shared_ptr<Job>& job) {
    CHECK(job);
    for (int i = 0; i < 2000 && !job->ready.load(std::memory_order_acquire); ++i) Sleep(1);
    CHECK(job->ready.load(std::memory_order_acquire) && !job->failed);
}
}

extern "C" void game_log(const char*, ...) { MAIN(); }
static unsigned sceneQueries;
extern "C" int ragdoll_step_floor(const float*,float,float*,float*) { MAIN(); return 0; }
extern "C" int game_cover_triangles(const float*, float, float* out, int capacity) {
    MAIN();
    ++sceneQueries;
    CHECK(capacity>=2);
    const float ground[] = {-20,0,-20,-20,0,20,20,0,20, -20,0,-20,20,0,20,20,0,-20};
    std::memcpy(out,ground,sizeof ground);
    return 2;
}
extern "C" int game_casts_shadow(const void* actor) {
    MAIN();
    return casts && actor == &shadowX;
}
static void* litRoot;
extern "C" int ragdoll_shadow_models(void** out, int capacity) {
    CHECK(capacity>=1 && out);
    *out = litRoot;
    return litRoot != nullptr;
}
extern "C" int ragdoll_shadow_contacts(RagdollShadowContact* out, int capacity) {
    MAIN();
    ++shadowReads;
    CHECK(capacity>=2);
    out[0] = {&shadowX, {shadowX,0,1},{shadowX+.3f,0,1},{0,1,0},.08f,0,.4f,kUpLegL};
    out[1] = out[0];
    out[1].character = &shadowReads; // skin with shadows disabled
    return 2;
}
extern "C" int ragdoll_pool_contacts(RagdollPoolContact* out, int capacity) {
    MAIN();
    CHECK(capacity>0);
    ++groundReads;
    if (!onFloor) return 0;
    *out = {&groundReads,&floorDraws,{2,0,1},{0,1,0},1};
    return 1;
}
extern "C" int ragdoll_pool_floor(void* actor, const float* p, float, const float*, float* hit, float* n) {
    MAIN();
    CHECK(actor==&groundReads);
    hit[0]=p[0]; hit[1]=0; hit[2]=p[2];
    n[0]=n[2]=0; n[1]=1;
    return 1;
}
extern "C" int game_is_dead(const void*) { MAIN(); return offscreenDead; }
extern "C" int game_engine_world(void*, float* out) {
    MAIN();
    ++paletteReads;
    rooms_identity(out);
    out[9] = xOffset;
    return 1;
}
extern "C" int game_model_world(void* object, float* out) {
    game_engine_world(object, out);
    out[9] -= roomOffset;
    return 1;
}
extern "C" int game_wounds_bone(void*, int part, float* out) {
    game_engine_world(nullptr, out);
    if (spreadRig) {
        if (part == kFootR) out[10] = -1.18f;
        if (part == kPelvis) out[10] = -.28f;
        if (part == kHead) out[10] = .37f;
        if (part == kUpArmL || part == kUpArmR) out[11] = part == kUpArmL ? .2f : -.4f;
    }
    return 1;
}

static const void* beforeOutput;
extern "C" void game_wounds_before_output(const void* object) { MAIN(); beforeOutput = object; }
static void __fastcall reticle_emit(Bytes output, void*, void*) {
    CHECK(beforeOutput && beforeOutput == *reinterpret_cast<Bytes*>(output + 4));
}

namespace wounds {
unsigned render_present() { MAIN(); return 0; }
bool render_floor_once(void* d, const PoolVertex* v, unsigned count, const float* world,
                  const PoolVertex* shoes, unsigned n, bool protectReticle,
                  const PoolVertex* shadow, unsigned size) {
    MAIN();
    CHECK(protectReticle == (floorDraws == 0 || !expectBlood));
    CHECK(d==&floorDraws);
    if (expectBlood) CHECK(count && !(count%3) && v->x==2 && v->z==1);
    else CHECK(!count && !n);
    if (expectShadow) {
        CHECK(size==6 && shadow && shadow[0].x < shadowX && shadow[1].x > shadowX+.3f);
        CHECK(shadow[0].y==.002f && shadow[0].color > shadow[1].color && shadow[1].color>0);
    } else CHECK(!size);
    CHECK(world[12]==-7 && world[13]==1 && world[14]==0 && world[15]==1);
    CHECK(!n || (shoes && n%3==0 && shoes[0].x>2.8f));
    shoeCount = n;
    ++floorDraws;
    return true;
}
bool render(void*, unsigned token, const LayerVertex* layer, unsigned vertices,
            const StampVertex*, unsigned stampVertices, const float* world, unsigned triangles, bool player, Atlas*) {
    MAIN();
    CHECK(vertices == 3 && triangles == 1 && stampVertices > 0 && world[12] == xOffset - roomOffset);
    ++layers;
    lastPlayer = player;
    lastLocal = {layer[2].x, layer[2].y, layer[2].z};
    lastVertex = {layer[2].x + world[12] + roomOffset, layer[2].y, layer[2].z};
    lastCount = stampVertices;
    lastToken = token;
    return true;
}
void set_wound_colors(bool blood, bool burns) { MAIN(); rich = blood; strong = burns; }
void render_reset() { MAIN(); ++resets; }
void render_forget(unsigned) { MAIN(); }
}

static void coat_alignment() {
    Man max;
    Model coat;
    float* bones[38];
    for (auto& bone : bones) bone = max.bone;
    put(max.object, 0x12c, bones);
    put(max.object, 0x130, bones+38);
    // The low byte selects bone 37. The resulting weight is slightly
    // greater than one, just as on an actual packed skin.
    unsigned char index = 37;
    for (auto& weight : coat.weights) std::memcpy(&weight, &index, 1);
    CHECK(coat.weights[2] > 1.f);
    max.bone[10] = -.9f;
    float point[] = {xOffset,-.81f,0}, dir[] = {0,0,-1};
    wounds_hit(&max, 10, max.top, kTorso, point, dir, 5, 10, 0, 1, 0);
    max.draw(coat, true);
    wounds_frame(.01f);
    auto* a = find_top(max.top);
    finish(a->job);
    wounds_frame(0);
    const auto count = a->atlas.stamps.size();
    CHECK(count);
    for (float offset : {0.f, 132.f, -210.f, 433.f}) {
        xOffset = offset + 2;
        roomOffset = max.room[9] = offset;
        max.bone[11] += .004f;
        int before = layers;
        max.draw(coat,true);
        CHECK(layers == before+1 && lastPlayer && lastLocal.x == 0 &&
              lastLocal.z == max.bone[11]*coat.weights[2] && lastVertex.x == xOffset &&
              lastCount == count);
    }
    wounds_clear();
    xOffset = 1;
    roomOffset = 4;
    std::puts("Wounds: player coat, packed bone weights and camera-room translations OK");
}

static void automatic_fire() {
    Man target;
    Model model;
    spreadRig = true; // keep the head joint above this one-triangle torso
    target.shoot(55,false,kTorso,8,true);
    target.draw(model,true);
    wounds_frame(0);
    Actor* a = find_top(target.top);
    finish(a->job);
    wounds_frame(0);
    CHECK(a->atlas.faces == std::vector<unsigned>{0});
    for (int weapon : {8,9,10}) {
        // The game log showed 21842 triangles. Ten spare vertices were
        // insufficient to begin another clipped projection in test11.
        auto& replay = a->atlas;
        replay.stamps.resize(21842 * 3);
        replay.groups.assign(21842, StampGroup{0,3,0,Bullet,255,1});
        a->sim.written = replay.stamps.size();
        a->sim.mesh.streams.clear();
        for (int i=0; i<32; ++i) target.shoot(55,false,kTorso,weapon,true);
        target.draw(model,true);
        wounds_frame(0);
        finish(a->job);
        auto& step = a->job->step;
        CHECK(step.resolved==32 && !step.added.skipped && !step.added.stamps.empty());
        const auto count = step.added.groups.size();
        wounds_frame(0);
        CHECK(!a->job && a->sim.written==replay.stamps.size() && a->sim.written<=Atlas::budget &&
              replay.groups.size()>=count && replay.groups.size()<21842 &&
              replay.faces==std::vector<unsigned>{0} && a->sim.painted[0]);
        unsigned impacts = 0;
        for (size_t j=replay.groups.size()-count; j<replay.groups.size(); ++j)
            impacts += replay.groups[j].first;
        CHECK(impacts==32);
        int before = layers;
        target.draw(model,true);
        CHECK(layers==before+1 && lastCount==a->sim.written);
    }
    wounds_clear();
    spreadRig = false;
    std::puts("Wounds: 96/96 Ingram, dual Ingram and Colt impacts at 65526 retained vertices OK");
}

static void options(Man& first, Model& shared) {
    wchar_t folder[MAX_PATH], file[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH,folder) && GetTempFileNameW(folder,L"bd9",0,file));
    config_load(file);
    auto set = [](int id, int value) {
        CHECK(config_menu_set(id,float(value)));
        if (!value) wounds_disable(id);
    };
    auto shoot = [&](int weapon) { first.shoot(1,false,kTorso,weapon,false,0); };
    set(MENU_WOUNDS_BULLET_RANGE,0);
    set(MENU_WOUNDS_HEAVY_BLEED,0);
    set(MENU_WOUNDS_SOAK,0);
    shoot(15);
    auto& oldShot = find_top(first.top)->pending.front().shot;
    CHECK(oldShot.radius == .050f && !oldShot.heavyBleeding && !oldShot.soak);
    set(MENU_WOUNDS_BULLET_RANGE,1);
    set(MENU_WOUNDS_HEAVY_BLEED,1);
    set(MENU_WOUNDS_SOAK,1);
    shoot(15);
    const auto& closeShot = find_top(first.top)->pending.back().shot;
    CHECK(closeShot.radius == .072f && closeShot.heavyBleeding && closeShot.soak);
    for (int limb : {kHead, kHandL, kHandR, kFootL, kFootR}) {
        first.shoot(1,false,limb,3);
        CHECK(!find_top(first.top)->pending.back().shot.soak);
    }
    wounds_clear();
    set(MENU_WOUNDS_CALIBER,0);
    set(MENU_WOUNDS_RANGE,0);
    shoot(15);
    shoot(7);
    auto* a = find_top(first.top);
    CHECK(a && a->pending[0].shot.variant >= berettaBrush && a->pending[0].shot.variant < ingramBrush &&
          a->pending[1].shot.variant >= pelletMid &&
          a->pending[1].shot.variant < pelletNear);
    set(MENU_WOUNDS_CALIBER,1);
    set(MENU_WOUNDS_RANGE,1);
    shoot(15);
    shoot(7);
    CHECK(a->pending[2].shot.variant >= sniperBrush && a->pending[3].shot.variant >= pelletNear &&
          a->pending[3].shot.variant < pelletFar);
    set(MENU_WOUNDS_PELLET_BLOOD,0);
    CHECK(!a->pending[1].shot.bleedScale && !a->pending[3].shot.bleedScale &&
          a->pending[0].shot.bleedScale > 0);
    set(MENU_WOUNDS_PELLET_BLOOD,1);
    wounds_clear();

    // Overlapping impacts on one triangle. Remove the pipe during the
    // worker step, switch it back on and publish the old step afterwards.
    for (int weapon : {5, 7, int(WOUNDS_PIPE), int(WOUNDS_BAT), int(WOUNDS_FIRE), int(WOUNDS_BLAST)}) shoot(weapon);
    first.draw(shared);
    wounds_frame(.016f);
    a = find_top(first.top);
    CHECK(a && a->job);
    set(MENU_WOUNDS_PIPE,0);
    set(MENU_WOUNDS_PIPE,1);
    finish(a->job);
    wounds_frame(0);
    auto has = [&](unsigned effect) {
        size_t count = 0;
        bool found = false;
        for (auto& group : a->atlas.groups) {
            CHECK(group.face == 0);
            count += group.vertices;
            found |= group.effect == effect;
        }
        CHECK(count == a->atlas.stamps.size() && count == a->sim.written);
        return found;
    };
    CHECK(!has(Pipe) && has(Bat) && has(Burn) && has(Blast) && has(Bullet) && has(Pellet));
    CHECK(a->sim.mesh.streams.size() == 4 && a->sections.front().bruised);
    CHECK(a->sim.tints.size() == 1 && a->sim.tints.front().groups.front().effect == Bat);
    wounds_frame(.23f);
    finish(a->job);
    wounds_frame(0);
    CHECK(has(Bat | Trail) && has(Bullet | Trail) && has(Pellet | Trail) && has(Blast | Trail));
    set(MENU_WOUNDS_MELEE_BLOOD,0);
    CHECK(!has(Bat | Trail) && has(Bat) && has(Bullet | Trail) && a->sim.mesh.streams.size() == 3);
    set(MENU_WOUNDS_BLAST_BLOOD,0);
    set(MENU_WOUNDS_BULLET_BLOOD,0);
    CHECK(has(Blast) && has(Bullet) && !has(Blast | Trail) && !has(Bullet | Trail) &&
          has(Pellet | Trail) && a->sim.mesh.streams.size() == 1);
    set(MENU_WOUNDS_TRAILS,0);
    CHECK(!has(Pellet | Trail) && has(Pellet) && !has_flow(a->sim.mesh));
    set(MENU_WOUNDS_BAT,0);
    CHECK(!has(Bat) && a->sim.tints.empty() && !a->sections.front().bruised && a->sections.front().painted);
    int before = layers;
    first.draw(shared);
    CHECK(layers == before+1 && lastCount == a->atlas.stamps.size());
    CHECK(rich && strong);
    set(MENU_WOUNDS_RICHER_BLOOD,0);
    first.draw(shared);
    CHECK(!rich && strong);
    set(MENU_WOUNDS_STRONG_BURNS,0);
    first.draw(shared);
    CHECK(!rich && !strong);
    set(MENU_WOUNDS_RICHER_BLOOD,1);
    set(MENU_WOUNDS_STRONG_BURNS,1);
    set(MENU_WOUNDS_BURNS,0);
    CHECK(!has(Burn) && !a->burns[kTorso] && !a->fireWait);
    set(MENU_WOUNDS_BLASTS,0);
    set(MENU_WOUNDS_BULLETS,0);
    set(MENU_WOUNDS_PELLETS,0);
    CHECK(a->atlas.stamps.empty() && a->atlas.faces.empty() && !a->sim.painted[0] &&
          !a->sections.front().painted && a->sections.front().layerBuffer.empty());
    wounds_clear();
    for (int id = MENU_WOUNDS_BULLETS; id <= MENU_WOUNDS_CORPSE_FLOW; ++id) set(id,1);
    set(MENU_WOUNDS_MELEE_BLOOD,0);
    set(MENU_WOUNDS_FRESH_BRUISES,0);
    shoot(WOUNDS_PIPE);
    set(MENU_WOUNDS_FRESH_BRUISES,1);
    shoot(WOUNDS_BAT);
    shoot(5);
    a = find_top(first.top);
    CHECK(!a->pending[0].shot.bleedScale && !a->pending[1].shot.bleedScale &&
          a->pending[2].shot.bleedScale > 0);
    CHECK(!a->pending[0].shot.freshBruise && a->pending[1].shot.freshBruise);
    set(MENU_WOUNDS_BRUISES,0);
    CHECK(a->pending.size() == 1 && a->pending.front().shot.effect() == Bullet);
    first.draw(shared);
    wounds_frame(.02f);
    finish(a->job);
    wounds_frame(0);
    CHECK(has_flow(a->sim.mesh));
    set(MENU_WOUNDS_CORPSE_FLOW,0);
    CHECK(has_flow(a->sim.mesh));
    offscreenDead = true;
    wounds_frame(.10f);
    CHECK(!a->job && !has_flow(a->sim.mesh) && has(Bullet));
    offscreenDead = false;
    first.draw(shared,false,true);
    wounds_frame(.10f);
    CHECK(!a->job && !has_flow(a->sim.mesh) && has(Bullet));
    first.shoot(1,true);
    CHECK(!a->pending.front().shot.bleedScale);
    wounds_clear();
    first.shoot(1,false,kHead,5,true);
    a = find_top(first.top);
    CHECK(a->afterDeath.size() == 1);
    set(MENU_WOUNDS_HEAD,0);
    CHECK(a->afterDeath.empty());
    first.shoot(1,false,kHead,5,true);
    CHECK(a->afterDeath.empty());
    wounds_clear();
    CHECK(DeleteFileW(file));
    std::puts("Wounds: live options, overlapping marks, delayed shots, in-flight jobs and selective replay OK");
}

static void floor_stains() {
    CHECK(!active);
    float room[12], bad[12]{};
    rooms_identity(room);
    room[9]=7;
    room[10]=-1;
    device = &floorDraws;
    expectBlood = true;
    onFloor = true;
    wounds_pool_frame(.22f);
    wounds_pool_frame(0);
    CHECK(groundReads==1);
    CHECK(!wounds_floor_draw(bad,1,1,0));
    CHECK(!wounds_floor_draw(nullptr,1,1,0));
    CHECK(!floorDraws);
    CHECK(wounds_floor_draw(room,1,1,0));
    CHECK(!shadowReads);
    CHECK(floorDraws==1 && !shoeCount && wounds_steps_active());
    Man reticle;
    originalOutput = reticle_emit;
    emit(reticle.output, nullptr, nullptr);
    CHECK(beforeOutput == reticle.object);
    beforeOutput = nullptr;
    originalOutput = base_emit;
    float sole[3]={2,0,1}, forward[3]={0,0,1}, farAway[3]={10,0,1};
    CHECK(wounds_steps_near(&onFloor,17,sole) && !wounds_steps_near(&onFloor,17,farAway));
    wounds_foot_pose(&onFloor,17,&floorDraws,1,sole,forward,0,0);
    wounds_pool_frame(.15f);
    CHECK(!wounds_steps_near(&onFloor,17,farAway));
    wounds_pool_scene();
    CHECK(wounds_steps_near(&onFloor,17,farAway));
    wounds_foot_pose(&onFloor,17,&floorDraws,1,sole,forward,.14f,0);
    wounds_pool_frame(.15f);
    wounds_pool_scene();
    sole[0]=3;
    wounds_foot_pose(&onFloor,17,&floorDraws,1,sole,forward,0,0);
    wounds_pool_frame(.15f);
    CHECK(!sceneQueries && prints.vertices().empty());
    wounds_pool_scene();
    wounds_pool_scene();
    CHECK(sceneQueries==1 && prints.stats().marks==1);
    wounds_forget(&onFloor);
    CHECK(!wounds_steps_near(&onFloor,17,farAway));
    wounds_forget(&groundReads);
    onFloor = false;
    wounds_pool_frame(.04f);
    wounds_device(nullptr);
    CHECK(!wounds_floor_draw(room,0,1,1));
    CHECK(floorDraws==1);
    wounds_device(&floorDraws);
    casts = expectShadow = true;
    CHECK(wounds_floor_draw(room,0,1,1));
    CHECK(floorDraws==2 && groundReads==5 && shoeCount>0);
    wounds_clear();
    CHECK(!wounds_steps_active() && prints.vertices().empty());
    CHECK(!wounds_floor_draw(room,0,1,0));
    CHECK(floorDraws==2 && shadowReads==1);
    expectBlood = false;
    shadowX = 7;
    CHECK(wounds_floor_draw(room,1,0,1));
    shadowX = -2; // shadow follows, no old triangles are retained
    CHECK(wounds_floor_draw(room,1,0,1));
    casts = false;
    CHECK(!wounds_floor_draw(room,1,0,1));
    CHECK(!wounds_floor_draw(room,1,0,0));
    CHECK(floorDraws==4 && shadowReads==4 && groundReads==5);
    std::puts("Corpse contacts follow the pose, respect skin flags and work with Wounds off OK");
    device = nullptr;
    resets = 0;
}

static unsigned reads;
static lighting::Light lamps[4];
static unsigned WINAPI max_lamps() { return 3; }
static HRESULT WINAPI get_lamp(void*, DWORD index, lighting::Light* light) {
    ++reads;
    if (index >= 4) return E_FAIL;
    *light = lamps[index];
    return S_OK;
}
static void shadow_lights() {
    CHECK(!active && !device);
    Model model;
    Man man, other;
    void* methods[46]{};
    methods[45] = reinterpret_cast<void*>(get_lamp);
    void** table = methods;
    device = &table;
    lightVtable = methods;
    maxLights = max_lamps;
    unsigned char info[0x34]{};
    LightSlot slots[] = {{10,1},{5,2},{2,3},{1,0}};
    put(man.object,0x114,info);
    put(info,0,methods);
    put(info,4,man.object);
    put(info,0x24,slots);
    put(info,0x28,slots+4);
    litRoot = man.top;
    float center[] = {5,0,0}, ray[3]{};
    auto sample = [&] {
        wounds_shadow_pass(man.room);
        process(model.mesh,nullptr,man.object,0,nullptr);
        process(model.mesh,nullptr,man.object,1,nullptr);
        emit(man.output,nullptr,nullptr);
        emit(man.output,nullptr,nullptr);
        wounds_shadow_pass(nullptr);
        return game_shadow_ray(man.top,center,ray);
    };
    for (auto& lamp:lamps) {
        lamp.type = lighting::point;
        lamp.diffuse[0] = 1;
        lamp.position[1] = 1;
        lamp.range = 10;
    }
    lamps[1].position[1] = -1; // below
    lamps[2].range = .1f; // out of reach
    lamps[3].position[0] = 2;
    CHECK(sample() && ray[0]<-.70f && ray[1]<-.70f && reads==3);
    CHECK(!game_shadow_ray(other.top,center,ray));
    lamps[3].position[0] = 0;
    CHECK(sample() && ray[0]<-.70f && reads==3); // same view, new room group
    wounds_shadow_view();
    CHECK(!game_shadow_ray(man.top,center,ray));
    CHECK(sample() && ray[0]>.70f && reads==6); // moved light
    wounds_shadow_view();
    lamps[3].type = lighting::spot;
    lamps[3].direction[1] = -1;
    lamps[3].phi = .32f;
    CHECK(!sample()); // outside cone, fourth light excluded by driver
    wounds_shadow_view();
    lamps[3].direction[0] = 1;
    CHECK(sample() && ray[0]>.70f);
    wounds_shadow_view();
    lamps[3].type = lighting::directional;
    lamps[3].direction[0] = -10;
    CHECK(sample() && std::abs(ray[0]/ray[1]-2.5f)<.001f);
    wounds_shadow_view();
    lamps[3].direction[1] = NAN;
    CHECK(!sample());
    wounds_shadow_view();
    slots[2].index = 14;
    CHECK(!sample());
    wounds_shadow_view();
    put(info,4,other.object);
    CHECK(!sample());
    wounds_shadow_view();
    put(info,4,man.object);
    put(info,0x28,reinterpret_cast<Bytes>(slots)+7);
    CHECK(!sample());
    wounds_shadow_view();
    device = nullptr;
    litRoot = nullptr;
    beforeOutput = nullptr;
    lightVtable = nullptr;
    maxLights = nullptr;
    std::puts("Shadow lights: model selection with Wounds off, range, cone, cap, stale slot and fallback OK");
}

static void shadow_geometry() {
    PoolVertex q[6];
    RagdollShadowContact c{&shadowX, {0,0,0},{.4f,.3f,0},{-.6f,.8f,0},.06f,0,.35f,kLoLegR};
    CHECK(shadow::quad(c,q));
    for (auto v : q) {
        CHECK(std::abs(-.6f*v.x+.8f*v.y-.002f)<.00001f);
        CHECK(!(v.color&0xffffff) && v.color>0 && v.u>=0 && v.u<=1 && v.v>=0 && v.v<=1);
    }
    CHECK(q[0].color > q[1].color && std::abs(q[0].z)<std::abs(q[1].z));
    const unsigned original = q[0].color;
    CHECK((original>>24)==90); // sharper limb contact, previously 81
    c.cast = -1;
    CHECK(shadow::quad(c,q) && q[0].color<original);
    const unsigned base = q[0].color;
    c.cast = 1;
    CHECK(shadow::quad(c,q) && q[0].color<original && q[0].color>base);
    c.gapA=c.gapB=.7f;
    CHECK(!shadow::quad(c,q));
    c.part=kHead;
    c.gapA=c.gapB=0;
    std::memcpy(c.b,c.a,sizeof c.b);
    CHECK(shadow::quad(c,q) && q[0].x!=q[1].x && q[0].z!=q[2].z);
    c.normal[1]=0;
    CHECK(!shadow::quad(c,q));
}

int main() {
    mainThread = GetCurrentThreadId();
    originalProcess = base_process;
    originalOutput = base_emit;
    Model shared;
    auto untouched = shared;
    Man first, second;
    first.shoot(1);
    CHECK(!active);
    enabled = true;
    shadow_lights();
    shadow_geometry();
    floor_stains();
    first.shoot(1);
    // Moved far enough that a raw world-space hit would miss the model.
    xOffset = 2;
    first.draw(shared);
    CHECK(lastBuffer == shared.vb && !layers);
    wounds_frame(.016f);
    Actor* a = find_top(first.top);
    CHECK(a && a->job);
    finish(a->job);
    CHECK(a->job->step.resolved == 1 && !a->atlas.stamps.size());
    first.shoot(1, true);
    first.draw(shared);
    wounds_frame(.016f);
    CHECK(a->job);
    finish(a->job);
    CHECK(a->job->step.resolved == 1 && a->job->step.corpseHits == 1);
    wounds_frame(0);
    CHECK(a->sim.mesh.streams.size() == 2);
    first.draw(shared);
    CHECK(layers == 1 && lastBuffer == shared.vb);
    CHECK(lastVertex.z == 0 && lastVertex.x == 2 && lastVertex.y == shared.p[2].y);
    CHECK(!std::memcmp(&shared, &untouched, sizeof(Model)));
    // Identical palettes reuse the previous positions. Additional stamps
    // on the same triangles only affect the render target.
    CHECK(a->sections[0].layerBuffer.size() == 3);
    first.draw(shared);
    CHECK(!a->sections[0].layerBuffer.empty() && lastVertex.x == 2);
    auto previous = lastCount;
    auto token = lastToken;
    second.draw(shared);
    CHECK(layers == 2 && lastBuffer == shared.vb && emitted == processed);
    // Simulate out of sight, move again, then lose the device.
    wounds_frame(.1f);
    finish(a->job);
    wounds_frame(0);
    xOffset = 10;
    wounds_reset();
    CHECK(resets == 1);
    first.draw(shared);
    CHECK(lastVertex.x == 10 && token == lastToken && lastCount > previous && lastBuffer == shared.vb);
    first.shoot(1, true);
    first.draw(shared);
    wounds_frame(.05f);
    auto orphan = a->job;
    wounds_forget(&first);
    CHECK(!active);
    first.shoot(20);
    CHECK(find_top(first.top)->token != token);
    finish(orphan);
    CHECK(orphan->step.resolved == 1);
    wounds_frame(.05f);
    CHECK(find_top(first.top)->atlas.stamps.empty());
    first.draw(shared);
    wounds_frame(.03f);
    auto stale = find_top(first.top)->job;
    wounds_clear();
    finish(stale);
    CHECK(!active && draws.empty() && processed == emitted);
    // A bad initial palette must not permanently poison later shots.
    second.shoot(2);
    second.bone[0] = 0;
    second.draw(shared);
    wounds_frame(.02f);
    a = find_top(second.top);
    CHECK(a && a->sections.empty() && a->pending.size() == 1 && !a->job);
    second.bone[0] = 1;
    second.draw(shared);
    wounds_frame(.02f);
    finish(a->job);
    wounds_frame(0);
    second.draw(shared);
    CHECK(lastBuffer == shared.vb);
    CHECK(second.bone[0] == 1 && lastVertex.x == 10);
    // A changed pose must invalidate a cached layer even when no new
    // triangles were marked. No original buffer or normal is writable.
    second.bone[11] = .125f;
    second.draw(shared);
    CHECK(lastVertex.z == .125f);
    second.bone[11] = 0;
    second.shoot(2);
    second.draw(shared);
    wounds_frame(.02f);
    finish(a->job);
    wounds_frame(0);
    second.draw(shared);
    CHECK(lastBuffer == shared.vb && lastVertex.z == 0);
    CHECK(!std::memcmp(&shared, &untouched, sizeof(Model)));
    wounds_clear();
    CHECK(emitted == processed);

    // An entirely unpainted section of a dry actor requires no palette.
    first.shoot(3);
    first.draw(shared);
    process(shared.mesh, nullptr, first.object, 1, nullptr);
    wounds_frame(0);
    a = find_top(first.top);
    finish(a->job);
    wounds_frame(0);
    CHECK(a->sections.size() == 2 && a->sections[0].painted != a->sections[1].painted);
    a->sim.mesh.streams.clear();
    int skipped = a->sections[0].painted ? 1 : 0;
    wounds_place(first.top, first.room, first.room, 0, 0);
    int reads = paletteReads;
    process(shared.mesh, nullptr, first.object, skipped, nullptr);
    CHECK(reads == paletteReads);
    first.shoot(3);
    wounds_place(first.top, first.room, first.room, 0, 0);
    reads = paletteReads;
    process(shared.mesh, nullptr, first.object, skipped, nullptr);
    CHECK(paletteReads == reads + 1);
    wounds_clear();

    // The player can survive several pellets. They must not block a body
    // hit, produce a trickle or consume any skin work before death.
    xOffset = 1;
    first.shoot(1, false, kHead, 6, true, 0.f);
    first.shoot(1, false, kHead, 7, true, 6.f);
    first.shoot(1, false, kHead, 11, true, 15.f);
    a = find_top(first.top);
    CHECK(a && a->player && a->afterDeath.size() == 3 && a->pending.empty());
    CHECK(a->afterDeath[0].shot.variant == pelletNear + 1 && a->afterDeath[0].shot.radius == .046f);
    CHECK(a->afterDeath[1].shot.variant == pelletMid + 2 && a->afterDeath[1].shot.radius == .014f);
    CHECK(a->afterDeath[2].shot.variant == pelletFar && a->afterDeath[2].shot.radius < .010f);
    int before = layers;
    first.draw(shared, true, false);
    wounds_frame(.02f);
    CHECK(!a->job && a->sections.empty() && a->atlas.stamps.empty() && layers == before);

    // In this fixture, move the body panel below the head to give the live
    // player a separate torso surface.
    first.bone[10] = -.9f;
    float torso[] = {xOffset, -.81f, 0}, dir[] = {0,0,-1};
    wounds_hit(&first, 1, first.top, kTorso, torso, dir, 5, 10, 0, 1, 0);
    CHECK(a->pending.size() == 1 && a->pending.front().shot.variant == eagleBrush + 1 &&
          a->pending.front().shot.radius == .058f);
    first.draw(shared, true, false);
    wounds_frame(.02f);
    finish(a->job);
    CHECK(a->job->step.maskHead && a->job->step.resolved == 1 && !a->job->step.headHits);
    wounds_frame(0);
    first.draw(shared, true, false);
    CHECK(layers == before + 1 && a->afterDeath.size() == 3 && a->sim.mesh.streams.size() == 1);
    first.shoot(1, false, kHead, 5, true); // fatal shot before health drops
    xOffset = 4;
    first.bone[10] = 0;
    first.draw(shared, true, true);
    CHECK(a->afterDeath.empty() && a->pending.size() == 4);
    wounds_frame(.016f);
    finish(a->job);
    CHECK(!a->job->step.maskHead && a->job->step.headHits == 4);
    CHECK(a->job->step.shots[0].variant == pelletNear + 1 && a->job->step.shots[0].radius == .046f);
    CHECK(a->job->step.shots[1].variant == pelletMid + 2 && a->job->step.shots[1].radius == .014f);
    CHECK(a->job->step.shots[2].variant == pelletFar && a->job->step.shots[2].radius < .010f);
    CHECK(a->job->step.shots[3].variant == eagleBrush + 2 &&
          a->job->step.shots[3].radius == .040f * .78f);
    wounds_frame(0);
    first.draw(shared, true, true);
    CHECK(a->pending.empty() && a->afterDeath.empty() && lastVertex.x == 4);
    first.shoot(1, true, kHead, 7, true, 1.f);
    first.draw(shared, true, true);
    wounds_frame(.016f);
    finish(a->job);
    CHECK(a->job->step.corpseHits == 1 && a->job->step.headHits == 1);
    CHECK(a->job->step.shots.front().radius > .034f);
    wounds_frame(0);
    before = layers;
    first.draw(shared, true, false); // revived before the next tick
    CHECK(!active && layers == before);

    for (int i = 0; i < 50; ++i) first.shoot(1, false, kHead, 6, true);
    CHECK(find_top(first.top)->afterDeath.size() == 32);
    wounds_clear();
    second.shoot(1, false, kHead, 7);
    CHECK(find_top(second.top)->pending.size() == 1 && find_top(second.top)->afterDeath.empty());
    wounds_clear();
    float center[] = {xOffset,0,0};
    auto area = [&](int type, float damage, float distance = 2.f) {
        wounds_hit(&first, 1, first.top, kTorso, center, dir, type, damage, 0, 0, distance);
    };
    area(WOUNDS_FIRE, 0);
    area(WOUNDS_BLAST, -5);
    CHECK(!active);
    for (int i = 0; i < 80; ++i) area(WOUNDS_FIRE, 4);
    a = find_top(first.top);
    CHECK(a && a->pending.size() == 1 && a->pending.front().shot.variant == burnBrush + 1);
    CHECK(wounds_fire_cooling(&first,1,first.top) && !wounds_fire_cooling(&first,2,first.top) &&
          !wounds_fire_cooling(&second,1,first.top));
    first.draw(shared);
    wounds_frame(.25f);
    finish(a->job);
    CHECK(a->job->step.resolved == 1 && !has_flow(a->job->step.sim.mesh));
    wounds_frame(0);
    area(WOUNDS_FIRE, 4);
    CHECK(a->pending.empty() && !a->atlas.stamps.empty());
    wounds_frame(.15f);
    CHECK(!wounds_fire_cooling(&first,1,first.top));
    area(WOUNDS_FIRE, 4);
    CHECK(a->pending.size() == 1 && a->burns[kTorso] == 2);
    spreadRig = true;
    wounds_frame(.4f);
    area(WOUNDS_FIRE, 4);
    CHECK(a->pending.size() == 2 && a->pending.back().part == kUpArmL);
    area(WOUNDS_BLAST, 60);
    area(WOUNDS_BLAST, 30);
    CHECK(a->pending.size() == 5 && a->pending[2].shot.variant >= blastBrush);
    CHECK(a->pending[2].shot.bleedScale > 0 && !a->pending[3].shot.bleedScale &&
          !a->pending[4].shot.bleedScale && a->pending[3].part != kUpArmR);
    area(WOUNDS_BLAST, 5, 6);
    CHECK(a->pending.size() == 7); // different origin in the same frame
    wounds_clear();
    float boot[] = {xOffset,-1.18f,0}, up[] = {0,.8f,-.6f};
    for (bool max : {false,true}) {
        wounds_hit(&first,1,first.top,kFootR,boot,up,WOUNDS_FIRE,8,0,max,1.2f);
        a = find_top(first.top);
        CHECK(a && !a->burns[kHead] && a->fireWait > 0);
        for (int i=0; i<2; ++i)
            wounds_hit(&first,1,first.top,kHead,nullptr,nullptr,WOUNDS_FATAL_FIRE,0,1,max,-1);
        CHECK(a->fireDeath==Actor::Waiting && a->pending.size()==1);
        first.draw(shared,max,false);
        CHECK(a->fireDeath==Actor::Waiting && !a->pending[0].shot.head);
        first.draw(shared,max,true);
        CHECK(a->pending.size()==2 && a->pending[0].shot.fatalFire && a->pending[0].shot.corpse);
        wounds_frame(.01f);
        finish(a->job);
        CHECK(!a->job->step.fatalApplied); // torso fixture has no visible head at y=.37
        wounds_frame(.30f);
        CHECK(a->fireDeath==Actor::Waiting);
        spreadRig = false;
        first.draw(shared,max,true);
        wounds_frame(.01f);
        finish(a->job);
        CHECK(a->job->step.fatalApplied && a->job->step.headHits==1);
        wounds_frame(0);
        CHECK(a->fireDeath==Actor::Painted && a->atlas.fixedOpacity && !a->atlas.groups.empty());
        wounds_hit(&first,1,first.top,kHead,nullptr,nullptr,WOUNDS_FATAL_FIRE,0,1,max,-1);
        first.draw(shared,max,true);
        CHECK(a->pending.empty());
        wounds_clear();
        spreadRig = true;
    }
    std::puts("Wounds: fatal fire bypasses cooldown, waits for death and retries hidden heads OK");
    wounds_hit(&first,1,first.top,kFootR,boot,up,WOUNDS_BLAST,5,0,0,1.2f);
    a = find_top(first.top);
    CHECK(a && a->pending.size() == 2 && a->pending.front().part == kFootR &&
          a->pending.back().part == kTorso && !a->pending.back().shot.bleedScale);
    first.draw(shared);
    wounds_frame(.02f);
    finish(a->job);
    CHECK(a->job->step.blastMarks == 1); // foot outside the test mesh, coat still reached
    wounds_clear();
    spreadRig = false;
    first.shoot(1,true,kTorso,WOUNDS_FIRE);
    first.draw(shared,false,true);
    a = find_top(first.top);
    wounds_frame(.02f);
    finish(a->job);
    CHECK(a->job->step.corpseHits == 1 && !a->job->step.added.stamps.empty() &&
          a->job->step.added.groups.front().effect == Burn && !has_flow(a->job->step.sim.mesh));
    wounds_clear();
    first.shoot(1,false,kHead,WOUNDS_FIRE,true);
    first.shoot(1,false,kHead,WOUNDS_BLAST,true);
    a = find_top(first.top);
    CHECK(a && a->pending.empty() && a->afterDeath.size() == 2);
    first.draw(shared,true,true);
    wounds_frame(.02f);
    finish(a->job);
    CHECK(a->job->step.headHits == 2 && a->job->step.sim.mesh.streams.size() == 1);
    wounds_clear();
    // One instance can change its texture while a worker is running.
    unsigned char slot[0x42]{}, material[0x18]{}, map[0xa8]{};
    void* maps[] = {map};
    put(first.object,0x11c,slot);
    put(first.object,0x120,slot+sizeof slot);
    put(slot,4,shared.mesh);
    put(slot,12,material);
    put(material,12,maps);
    put(material,16,maps+1);
    auto texture = [&](const char* path) {
        put(map,0x9c,path);
        put(map,0xa0,unsigned(std::strlen(path)));
    };
    texture("Body_MaxPayne.jpg");
    first.shoot(1,false,kTorso,5);
    first.draw(shared);
    a = find_top(first.top);
    wounds_frame(.01f);
    finish(a->job);
    wounds_frame(0);
    CHECK(a->sim.stains.size() == 1);
    const auto original = a->atlas.stamps.size();
    a->sim.mesh.streams.clear();
    wounds_frame(.03f);
    CHECK(!a->job);
    wounds_frame(.12f);
    finish(a->job);
    wounds_frame(0);
    CHECK(a->atlas.stamps.size() > original && a->atlas.groups.back().soaked &&
          a->atlas.fades.size() == 1 && a->atlas.groups.back().opacity < 10);
    wounds_frame(.20f);
    CHECK(!a->job && !a->atlas.dirty.empty() && a->atlas.groups.back().opacity > 10);
    wounds_frame(1.f);
    CHECK(a->job);
    wounds_disable(MENU_WOUNDS_SOAK); // stop both the existing and the in-flight layer
    finish(a->job);
    wounds_frame(0);
    CHECK(a->atlas.stamps.size() == original && !a->atlas.groups.back().soaked &&
          a->sim.stains.empty() && a->atlas.fades.empty() && a->sections.front().painted);
    wounds_clear();
    first.shoot(1,false,kTorso,7);
    first.draw(shared);
    a = find_top(first.top);
    wounds_frame(.01f);
    finish(a->job);
    wounds_frame(0);
    CHECK(a->sim.stains.size() == 1);
    a->sim.mesh.streams.clear();
    texture("face_male07_default.jpg");
    first.draw(shared);
    wounds_frame(.7f);
    finish(a->job);
    wounds_frame(0);
    CHECK(!a->sim.aging() && !a->atlas.groups.back().soaked);
    wounds_clear();
    texture("Body_MaxPayne.jpg");
    first.shoot(1,false,kTorso,WOUNDS_PIPE);
    first.draw(shared);
    a = find_top(first.top);
    wounds_frame(.02f);
    finish(a->job);
    CHECK(!a->job->step.resolved && a->job->step.added.stamps.empty());
    wounds_frame(0);
    texture("face_male07_default.jpg");
    first.shoot(1,false,kHandR,WOUNDS_BAT);
    first.draw(shared);
    wounds_frame(.02f);
    texture("legs_100.jpg");
    finish(a->job);
    CHECK(a->job->step.resolved == 1 && a->job->step.sim.mesh.streams.size() == 1);
    wounds_frame(0);
    before = layers;
    first.draw(shared);
    CHECK(layers == before);
    texture("face_male07_grin.jpg");
    first.draw(shared);
    CHECK(layers == before+1);
    wounds_clear();
    texture("face_maxpayne_default.jpg");
    first.shoot(1,false,kHead,WOUNDS_PIPE,true);
    first.draw(shared,true,false);
    a = find_top(first.top);
    wounds_frame(.02f);
    CHECK(!a->job && a->afterDeath.size() == 1 && a->pending.empty());
    texture("face_maxpayne_death.jpg");
    first.draw(shared,true,true);
    wounds_frame(.02f);
    finish(a->job);
    CHECK(a->job->step.headHits == 1 && a->job->step.sim.mesh.streams.size() == 1);
    wounds_clear();
    std::puts("Wounds: melee runoff, live texture swaps and delayed player bruise OK");
    coat_alignment();
    automatic_fire();
    options(first,shared);
    device = &first;
    int oldResets = resets;
    wounds_device(nullptr);
    CHECK(!device && resets == oldResets+1);
    std::puts("Wounds: fire intervals, spread, blast origins and delayed face OK");
    std::puts("Wounds: player body, delayed face, fatal hit, pellets and revival OK");
    std::puts("Wounds callbacks: async hits, animation, postmortem flow, original mesh, cached overlay, reset and reuse OK");
}
