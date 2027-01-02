// Runtime wounds for the x86 Max Payne 1.05 D3D8 renderer.
// Only callbacks on the game thread see objects, engine buffers or D3D.
// A worker owns the simulation until it publishes its whole step.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>
#include <unordered_map>
#include "MinHook.h"
#include "wounds.h"
#include "body_sim.h"
#include "body_pool.h"
#include "body_drag.h"
#include "body_steps.h"
#include "body_shadow.h"
#include "body_light.h"
#include "config.h"
#include "rooms.h"
extern "C" {
#include "game.h"
}

namespace {
using namespace wounds;
using Bytes = unsigned char*;
using Process = void (__fastcall*)(Bytes, void*, Bytes, int, void*);
using Output = void (__fastcall*)(Bytes, void*, void*);
Process originalProcess;
Output originalOutput;
void* device;
bool enabled;
BloodPools pools;
Footprints prints;
float stepTime;
unsigned stepFrames, stepReports;
unsigned frame = 1, serial, reports, active;
unsigned headReports, corpseReports, playerReports, pelletReports, bulletReports, blastReports;

// Each group of rooms reuses the device light indices. Copy lights to level
// space before leaving the group, and keep only the current view's samples.
constexpr unsigned lightLimit = 8;
using MaxLights = unsigned (WINAPI*)();
MaxLights maxLights;
const void* lightVtable;
struct ShadowLights {
    void* top;
    unsigned count;
    lighting::Light lights[lightLimit];
};
struct ShadowView {
    ShadowLights samples[shadow::models];
    int count;
    unsigned limit;
    float room[12];
    Bytes last;
} shadowView;

struct LightSlot { float priority; unsigned index; };
static_assert(sizeof(LightSlot)==8);

// P_D3DVirtualObject::prepareProcess ranks these per skin. Reading the
// completed list leaves the engine's light collision iterator untouched.
unsigned skin_slots(Bytes object, LightSlot* slots, unsigned limit, ShadowLights*& owner) {
    __try {
        Bytes node = object;
        for (int depth=0; node && depth<32 && !owner; ++depth) {
            for (int i=0; i<shadowView.count; ++i) {
                if (shadowView.samples[i].top == node) {
                    owner = &shadowView.samples[i];
                    break;
                }
            }
            if (!owner) node = *reinterpret_cast<Bytes*>(node+0xf4);
        }
        if (!owner || owner->count) return 0;
        Bytes info = *reinterpret_cast<Bytes*>(object+0x114);
        if (!info || *reinterpret_cast<void**>(info) != lightVtable ||
            *reinterpret_cast<Bytes*>(info+4) != object) return 0;
        auto begin = *reinterpret_cast<ULONG_PTR*>(info+0x24);
        auto end = *reinterpret_cast<ULONG_PTR*>(info+0x28);
        if (!begin || end<=begin || (end-begin)%sizeof(LightSlot) || end-begin>4096*sizeof(LightSlot))
            return 0;
        unsigned count = std::min(limit,unsigned((end-begin)/sizeof(LightSlot)));
        std::memcpy(slots,reinterpret_cast<const void*>(begin),count*sizeof(LightSlot));
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

void sample_lights(Bytes object) {
    if (!object || shadowView.last==object) return;
    shadowView.last = object;
    ShadowLights* owner = nullptr;
    LightSlot slots[lightLimit];
    unsigned n = skin_slots(object,slots,shadowView.limit,owner);
    for (unsigned i=0; i<n; ++i) {
        lighting::Light light{};
        if (slots[i].index < 4096 && lighting::read(device,slots[i].index,light) &&
            lighting::to_level(light,shadowView.room))
            owner->lights[owner->count++] = light;
    }
}

struct Job {
    Step step;
    bool failed = false;
    std::atomic<bool> ready{false};
};

DWORD WINAPI run(void* context) {
    std::unique_ptr<std::shared_ptr<Job>> ref(static_cast<std::shared_ptr<Job>*>(context));
    Job& job = **ref;
    try {
        solve(job.step);
    } catch (...) {
        job.failed = true;
    }
    job.ready.store(true, std::memory_order_release);
    return 0;
}

struct Impact {
    int part;
    Shot shot;
    V local, direction;
    bool anchored;
    unsigned posed;
};

struct Section {
    Bytes mesh, object;
    int index;
    unsigned firstFace;
    Sample sample;
    Matrix model{}, level{}; // local mesh to camera room / simulation level
    // Cache the overlay until either the pose or covered triangles change.
    // The engine always draws its original skin and owns all mesh buffers.
    std::vector<LayerVertex> layerBuffer;
    bool draw = false, painted = false, bruised = false;
    unsigned seen = 0;
};

struct Actor {
    void *owner = nullptr, *top = nullptr;
    unsigned id = 0, token = 0, placed = 0, sampled = 0, faces = 0, sequence = 0, since = 0;
    unsigned incomplete = 0;
    float room[12]{}, elapsed = 0;
    float fireWait = 0, blastWait = 0;
    enum FireDeath { None, Waiting, Submitted, Painted } fireDeath = None;
    float retryHead = 0;
    V lastBlast{};
    bool blastKnown = false;
    unsigned char burns[RAGDOLL_PARTS]{};
    bool sealed = false, reported = false, waiting = false, shown = false;
    bool player = false, dead = false, hasHead = false, checkMaterial = false, checkCloth = false;
    V headJoint{};
    std::vector<Impact> pending;
    std::vector<Impact> afterDeath;
    std::vector<Section> sections;
    std::shared_ptr<Job> job;
    Removal discard{}; // applied again when the running worker publishes
    Sim sim;
    Atlas atlas;
};
Actor actors[128];
std::unordered_map<Bytes, Actor*> draws;

void retire(Actor& a) {
    render_forget(a.token);
    for (auto& s : a.sections) draws.erase(s.object);
    // The pool still owns its reference, but has no handle back to this slot.
    a = {};
    --active;
}

Actor* find_top(void* top) {
    if (!top || !active) return nullptr;
    unsigned remaining = active;
    for (auto& a : actors) {
        if (a.top == top) return &a;
        if (a.owner && !--remaining) break;
    }
    return nullptr;
}

Actor* find_owner(Bytes object) {
    __try {
        for (unsigned i = 0; object && i < 32; ++i) {
            if (auto* a = find_top(object)) return a;
            object = *reinterpret_cast<Bytes*>(object + 0xf4);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}

static void refresh_sections(Actor& a, const std::vector<unsigned char>& tags) {
    for (auto& s : a.sections) {
        s.bruised = s.painted = s.draw = false;
        for (size_t i = 0; i < s.sample.skin->tris.size(); ++i) {
            auto effect = tags[s.firstFace+i];
            s.painted |= effect != 0;
            s.bruised |= (effect & Bruise) != 0;
        }
        s.layerBuffer.clear();
    }
}

// Rebuild the affected texture from retained triangles, without reading
// back the GPU or touching a worker.
void remove_effects(Actor& a, Removal remove) {
    if (!a.job) {
        auto& streams = a.sim.mesh.streams;
        streams.erase(std::remove_if(streams.begin(), streams.end(),
                      [&](const Trickle& t) { return remove.matches(t.effect); }), streams.end());
        auto& stains = a.sim.stains;
        stains.erase(std::remove_if(stains.begin(), stains.end(),
                     [&](const Stain& s) { return remove.matches(s.source.effect, true); }), stains.end());
        auto& tints = a.sim.tints;
        tints.erase(std::remove_if(tints.begin(), tints.end(),
                    [&](const BruiseTint& b) { return remove.matches(b.groups.front().effect); }), tints.end());
    }
    auto before = a.atlas.stamps.size();
    std::vector<unsigned char> tags(a.faces);
    prune(a.atlas, remove, tags);
    if (before != a.atlas.stamps.size()) {
        render_forget(a.token);
        a.shown = false;
    }
    refresh_sections(a,tags);
    if (!a.job) {
        if (!a.sim.tris.empty()) a.sim.painted.swap(tags);
        a.sim.written = a.atlas.stamps.size();
    }
}

void publish(Actor& a) {
    if (!a.job || !a.job->ready.load(std::memory_order_acquire)) return;
    auto completed = std::move(a.job);
    Step& result = completed->step;
    if (!result.shots.empty() && result.shots.front().fatalFire && a.fireDeath == Actor::Submitted) {
        bool applied = result.fatalApplied && !completed->failed && result.samples.size()==a.sections.size();
        a.fireDeath = applied ? Actor::Painted : Actor::Waiting;
        // A cropped or hidden head can be missing from the first draw.
        // Retry only on later posed frames without piling up extra layers.
        a.retryHead = applied ? 0.f : .25f;
        if (applied) game_log("Wounds: actor %u fire death, head painted",a.id);
    }
    Removal discard = a.discard;
    a.discard = {};
    if (completed->failed || result.samples.size() != a.sections.size()) {
        game_log("Wounds: discarded incomplete step for %u", a.id);
        // Keep the last complete visible snapshot, including its replay.
        a.sim = {};
        a.sim.written = a.atlas.stamps.size();
        return;
    }
    a.sim = std::move(result.sim);
    Atlas& delta = result.added;
    const size_t prior = a.atlas.stamps.size();
    if (make_room(a.atlas, delta.stamps.size(), a.sim.painted)) {
        // The worker filtered delta.faces against the pre-eviction mask.
        // Recreate it from all new groups, including previously hit faces.
        delta.faces.clear();
        for (const auto& g : delta.groups) {
            auto& tags = a.sim.painted[g.face];
            if (!tags) delta.faces.push_back(g.face);
            tags |= g.effect;
        }
        refresh_sections(a, a.sim.painted);
        render_forget(a.token);
        a.shown = false;
        game_log("Wounds: actor %u replay freed %u vertices, incoming %u", a.id,
                 unsigned(prior - a.atlas.stamps.size()), unsigned(delta.stamps.size()));
    }
    append_stamps(a.atlas, delta);
    a.sim.written = a.atlas.stamps.size();
    for (unsigned i = 0; i < a.sections.size(); ++i) {
        auto& s = a.sections[i];
        s.bruised |= result.samples[i].bruised;
        for (auto face : delta.faces) {
            if (face - s.firstFace < s.sample.skin->tris.size()) {
                s.painted = true;
                s.layerBuffer.clear();
                break;
            }
        }
    }
    if (discard.wounds || discard.trails || discard.soaking) remove_effects(a, discard);
    if (delta.skipped && !a.atlas.skipped)
        game_log("Wounds: actor %u replay budget, skipped %u projections, retained %u vertices",
                 a.id, delta.skipped, unsigned(a.sim.written));
    a.atlas.skipped += delta.skipped;
    if (!result.shots.empty()) {
        unsigned heads = 0, corpses = 0, pellets = 0, burns = 0, blasts = 0, bruises = 0;
        for (const auto& shot : result.shots) {
            heads += shot.head;
            corpses += shot.corpse;
            pellets += shot.effect() == Pellet;
            burns += shot.effect() == Burn;
            blasts += shot.effect() == Blast;
            bruises += shot.bruise();
        }
        bool log = (blasts && blastReports++ < 100) ||
                   (a.player && playerReports++ < 80) || (heads && headReports++ < 80) ||
                   (corpses && corpseReports++ < 100) || reports++ < 120;
        if (log) {
            if (blasts) game_log("Wounds: actor %u blast marks projected %u/%u",
                                 a.id, result.blastMarks, blasts);
            game_log("Wounds: actor %u located %u/%u shots, head %u/%u corpse %u/%u, "
                     "player %d pellets %u burns %u blasts %u bruises %u sections %u faces %u painted %u streams %u new stamps %u",
                a.id, result.resolved, unsigned(result.shots.size()), result.headHits, heads,
                result.corpseHits, corpses, int(a.player), pellets, burns, blasts, bruises, unsigned(a.sections.size()), a.faces,
                unsigned(a.atlas.faces.size()), unsigned(a.sim.mesh.streams.size()), unsigned(delta.stamps.size()/3));
            if (result.resolved) a.shown = false;
        }
    }
}

void update(Actor& a, float dt) {
    advance_fades(a.atlas, dt);
    publish(a);
    if (dt > 0 && std::isfinite(dt)) {
        a.fireWait = std::max(0.f, a.fireWait - dt);
        a.retryHead = std::max(0.f, a.retryHead - dt);
        a.blastWait = std::max(0.f, a.blastWait - dt);
        a.elapsed = std::min(8.f, a.elapsed + dt);
    }
    if (a.job) return;
    // A character may die offscreen before wounds_place sees the new pose.
    // follow_wounds has already validated each owner on the game thread.
    const bool stopFlow = !config_wounds(MENU_WOUNDS_CORPSE_FLOW) &&
                          (a.dead || (has_flow(a.sim.mesh) && game_is_dead(a.owner)));
    if (stopFlow) a.sim.mesh.streams.clear();
    // A hit can arrive between two draws. Use the complete palette of
    // the frame to which its bone-local anchor was transformed.
    unsigned count = 0;
    if (a.sampled == frame && a.incomplete != frame)
        for (const auto& hit : a.pending) {
            if (hit.posed != frame) break;
            ++count;
        }
    bool flowing = has_flow(a.sim.mesh);
    bool aging = a.sim.aging();
    if (!count && !flowing && !aging) {
        a.elapsed = 0;
        if (!a.pending.empty() && !a.waiting && frame - a.since > 8) {
            a.waiting = true;
            game_log("Wounds: actor %u waiting for skin, placed %d sections %u",
                a.id, int(a.placed == frame), unsigned(a.sections.size()));
        }
        return;
    }
    // When only stains remain, sleep until the next visible change.
    if (!count && a.elapsed < (flowing ? .025f : a.sim.nextChange)) return;
    auto job = std::make_shared<Job>();
    Step& step = job->step;
    step.added.rolling = true;
    step.maskHead = (a.player && !a.dead) || !config_wounds(MENU_WOUNDS_HEAD);
    step.hasHead = a.hasHead;
    step.headJoint = a.headJoint;
    step.samples.reserve(a.sections.size());
    step.shots.reserve(count);
    for (const Section& s : a.sections) {
        step.samples.push_back(s.sample);
        // Keep the original local palette intact for the visible layer.
        // Only the worker snapshot needs the level-space transform.
        for (auto& bone : step.samples.back().bones)
            rooms_compose(s.level.m, bone.m, bone.m);
        step.samples.back().current = s.seen == frame;
        // A visible primitive may have switched maps since the hit. Only
        // look it up at a scheduled change, never for every trickle step.
        if (s.seen == frame && !a.checkCloth && s.sample.cloth &&
            !a.sim.stains.empty() && a.elapsed >= a.sim.nextChange)
            step.samples.back().cloth = cloth_material(s.mesh, s.object, s.index);
    }
    for (unsigned i = 0; i < count; ++i) {
        step.shots.push_back(a.pending[i].shot);
        if (stopFlow) step.shots.back().bleedScale = 0;
    }
    step.dt = flowing ? std::min(.25f, a.elapsed) : 0;
    step.ageDt = aging ? a.elapsed : 0;
    auto* ref = new std::shared_ptr<Job>(job);
    step.sim = std::move(a.sim);
    if (!QueueUserWorkItem(run, ref, WT_EXECUTEDEFAULT)) {
        delete ref;
        a.sim = std::move(step.sim);
        return;
    }
    a.sealed = true;
    a.elapsed = 0;
    a.job = std::move(job);
    a.pending.erase(a.pending.begin(), a.pending.begin() + count);
}

Section* capture(Actor& a, Bytes mesh, Bytes object, int index) {
    Section* section = nullptr;
    for (auto& s : a.sections)
        if (s.object == object && s.mesh == mesh && s.index == index) {
            section = &s;
            break;
        }
    if (!section && (a.sealed || a.sections.size() == 32)) return nullptr;
    const bool newSection = !section;
    if (section) {
        section->draw = false;
        // Once the last trickle dries there is no need to read unmarked
        // sections again until a fresh shot needs a full pose.
        if (!section->painted && a.pending.empty() && !a.job && !has_flow(a.sim.mesh))
            return nullptr;
    }
    // A bad palette must not enter the snapshot or replace the last valid
    // sample used to continue an off-screen trickle.
    float world[12];
    static std::vector<Matrix> bones;
    if (!game_model_world(object, world) || !local_palette(object, bones)) {
        a.incomplete = frame;
        if (!a.reported) game_log("Wounds: actor %u missing palette slot %d", a.id, index);
        a.reported = true;
        return nullptr;
    }
    if (!section) {
        auto skin = std::make_shared<Skin>();
        if (!decode(mesh, object, *skin) || a.faces + skin->tris.size() > 65536) {
            if (!a.reported) game_log("Wounds: actor %u unsupported mesh slot %d", a.id, index);
            a.reported = true;
            return nullptr;
        }
        a.sections.push_back({mesh, object, index, a.faces, {skin, {}}});
        section = &a.sections.back();
        a.faces += unsigned(skin->tris.size());
    }
    // Keep material lookup on the draw thread. Recheck a bruised section
    // if the renderer rebinds its maps without replacing the mesh.
    if (a.checkMaterial || section->bruised)
        section->sample.exposed = skin_material(mesh, object, index);
    if (newSection || a.checkCloth) {
        section->sample.cloth = cloth_material(mesh, object, index);
        if (section->sample.cloth) section->sample.exposed = false;
    }
    if (newSection || (a.player && (a.checkMaterial || a.checkCloth || !a.pending.empty()))) {
        HeadMap kind = section->sample.cloth ? HeadMap::Unknown : player_map(mesh, object, index);
        if (kind != section->sample.playerMap) {
            section->sample.playerMap = kind;
            a.sim.bodyOnly.clear();
        }
    }
    std::memcpy(section->model.m, world, sizeof world);
    rooms_compose(a.room, world, section->level.m);
    auto& previous = section->sample.bones;
    if (previous.size() != bones.size() ||
        std::memcmp(previous.data(), bones.data(), bones.size() * sizeof(Matrix))) {
        previous.swap(bones);
        section->layerBuffer.clear();
    }
    section->seen = a.sampled = frame;
    return section;
}

void __fastcall process(Bytes mesh, void* edx, Bytes object, int index, void* sort) {
    if (shadowView.limit && index>=0) sample_lights(object);
    if (enabled && active && index >= 0) {
        try {
            Actor* a = find_owner(object);
            if (a && a->placed == frame) {
                Section* s = capture(*a, mesh, object, index);
                if (s && s->painted && (!s->bruised || s->sample.exposed)) {
                    draws[object] = a;
                    s->draw = true;
                }
            }
        } catch (...) {}
    }
    originalProcess(mesh, edx, object, index, sort);
}

void paint(Bytes output) {
    auto object = *reinterpret_cast<Bytes*>(output + 4);
    auto it = draws.find(object);
    if (it == draws.end()) return;
    Actor& a = *it->second;
    int index = *reinterpret_cast<int*>(output + 8);
    for (auto& s : a.sections) {
        if (s.object != object || s.index != index || s.seen != frame || !s.draw) continue;
        s.draw = false;
        const Skin& skin = *s.sample.skin;
        auto& overlay = s.layerBuffer;
        if (overlay.empty())
            layer(a.atlas, skin, s.sample.bones, overlay, s.firstFace, a.faces);
        if (overlay.empty()) return;
        // Skin locally and apply the room translation exactly once.
        // Packed bone weights need not sum to 1. Translating every
        // weighted bone can bury marks in the coat in distant rooms.
        float world[16]{};
        for (int i = 0; i < 4; ++i)
            std::memcpy(world + i*4, s.model.m + i*3, 3 * sizeof(float));
        world[15] = 1;
        set_wound_colors(config_wounds(MENU_WOUNDS_RICHER_BLOOD) != 0,
                         config_wounds(MENU_WOUNDS_STRONG_BURNS) != 0);
        bool ok = render(device, a.token, overlay.data(), unsigned(overlay.size()),
                         a.atlas.stamps.data(), unsigned(a.atlas.stamps.size()), world, a.faces, a.player,
                         &a.atlas);
        if (!a.shown && (ok || reports++ < 120))
            game_log("Wounds: actor %u render %d, section %d, layer faces %u, stamps %u", a.id,
                     int(ok), index, unsigned(overlay.size()/3), unsigned(a.atlas.stamps.size()/3));
        a.shown = true;
        return;
    }
}

void __fastcall emit(Bytes output, void* edx, void* arg) {
    if (output && enabled && device)
        game_wounds_before_output(*reinterpret_cast<Bytes*>(output + 4));
    originalOutput(output, edx, arg);
    if (enabled && !draws.empty()) {
        try { paint(output); } catch (...) {}
    }
}

// The exports in the retail renderer are jumps. The engine's vtables
// point directly at the destinations. Decline other driver layouts.
Bytes entry(HMODULE driver, const char* name, unsigned rva, const char* prefix) {
    Bytes fn = reinterpret_cast<Bytes>(GetProcAddress(driver, name));
    if (!fn) return nullptr;
    if (*fn == 0xe9) fn += 5 + *reinterpret_cast<int*>(fn + 1);
    if (fn != reinterpret_cast<Bytes>(driver) + rva || std::memcmp(fn, prefix, 6)) return nullptr;
    return fn;
}

bool install(HMODULE driver) {
    auto proc = entry(driver, "?process@P_D3DSkinMesh@@UAEXPBVP_VirtualObject@@HPAVP_SortBuffer@@@Z",
                      0x1b290, "\x83\xec\x3c\x53\x8b\x1d");
    auto draw = entry(driver, "?render@P_D3DOutputPrimitive@@UAEXPBV?$rv@H@std@@@Z",
                      0x16b30, "\x83\xec\x08\x56\x8b\xf1");
    if (!proc || !draw) return false;
    lightVtable = reinterpret_cast<Bytes>(driver)+0x63a54;
    maxLights = reinterpret_cast<MaxLights>(GetProcAddress(GetModuleHandleW(L"e2mfc.dll"),
        "?getMaximumLightsPerObject@P_VirtualLight@@SIIXZ"));
    if (MH_CreateHook(proc, reinterpret_cast<void*>(process), reinterpret_cast<void**>(&originalProcess)) != MH_OK)
        return false;
    if (MH_CreateHook(draw, reinterpret_cast<void*>(emit), reinterpret_cast<void**>(&originalOutput)) != MH_OK) {
        MH_RemoveHook(proc);
        return false;
    }
    if (MH_EnableHook(draw) == MH_OK && MH_EnableHook(proc) == MH_OK) return true;
    MH_RemoveHook(draw);
    MH_RemoveHook(proc);
    return false;
}

} // namespace

void wounds_device(void* d3d) {
    if (!d3d) {
        if (device) wounds_reset();
        device = nullptr;
        return;
    }
    if (device && device != d3d) wounds_reset();
    device = d3d;
    if (enabled) return;
    HMODULE driver = GetModuleHandleW(L"e2_d3d8_driver_mfc.dll");
    enabled = driver && install(driver);
    if (enabled) drag_pixels(); // Prepare the shared mask before the first kill.
    game_log("Wounds: D3D8 skin driver %s", enabled ? "ready" : "unsupported");
}

void wounds_present() {
    wounds_shadow_view();
    static bool reported = false;
    const unsigned skipped = render_present();
    if (skipped && !reported) {
        reported = true;
        game_log("Wounds: skipped %u repeated floor pass(es) in one frame", skipped);
    }
}

void wounds_reset() {
    wounds_shadow_view();
    stepTime = 0;
    draws.clear();
    render_reset();
    for (auto& a : actors) a.shown = false;
}

void wounds_clear() {
    stepTime = 0;
    stepFrames = stepReports = 0;
    prints.clear();
    pools.clear();
    for (auto& a : actors)
        if (a.owner) retire(a);
    draws.clear();
    reports = headReports = corpseReports = playerReports = pelletReports = 0;
    bulletReports = blastReports = 0;
}

void wounds_forget(void* owner) {
    if (!owner) return;
    pools.forget(owner);
    prints.forget(owner);
    for (auto& a : actors)
        if (a.owner == owner) retire(a);
}

void wounds_disable(int id) {
    Removal remove;
    switch (id) {
    case MENU_WOUNDS_BULLETS: remove.wounds = Bullet; break;
    case MENU_WOUNDS_PELLETS: remove.wounds = Pellet; break;
    case MENU_WOUNDS_BURNS: remove.wounds = Burn; break;
    case MENU_WOUNDS_BLASTS: remove.wounds = Blast; break;
    case MENU_WOUNDS_BRUISES: remove.wounds = Bruise; break;
    case MENU_WOUNDS_PIPE: remove.wounds = Pipe; break;
    case MENU_WOUNDS_BAT: remove.wounds = Bat; break;
    case MENU_WOUNDS_HEAD: remove.wounds = Head; break;
    case MENU_WOUNDS_SOAK: remove.soaking = true; break;
    case MENU_WOUNDS_TRAILS: remove.trails = Trail; break;
    case MENU_WOUNDS_MELEE_BLOOD: remove.trails = Bruise; break;
    case MENU_WOUNDS_BULLET_BLOOD: remove.trails = Bullet; break;
    case MENU_WOUNDS_PELLET_BLOOD: remove.trails = Pellet; break;
    case MENU_WOUNDS_BLAST_BLOOD: remove.trails = Blast; break;
    case MENU_WOUNDS_CORPSE_FLOW:
        // Keep dried trails. update() also stops any in-flight simulation
        // once its snapshot is published and handles newly dead owners.
        for (auto& a : actors)
            if (a.owner && a.dead && !a.job) a.sim.mesh.streams.clear();
        return;
    default: return;
    }
    remove.trails |= remove.wounds;
    for (auto& a : actors) {
        if (!a.owner) continue;
        for (auto* queue : {&a.pending, &a.afterDeath}) {
            queue->erase(std::remove_if(queue->begin(), queue->end(), [&](const Impact& hit) {
                return remove.matches(hit.shot.tags());
            }), queue->end());
            for (auto& hit : *queue) {
                if (remove.soaking) hit.shot.soak = false;
                if (remove.matches(hit.shot.tags() | Trail)) hit.shot.bleedScale = 0;
            }
        }
        if (remove.wounds & Burn) {
            a.fireWait = 0;
            std::memset(a.burns, 0, sizeof a.burns);
        }
        if (remove.wounds & (Burn | Head)) {
            a.fireDeath = Actor::None;
            a.retryHead = 0;
        }
        if (remove.wounds & Blast) a.blastWait = 0;
        if (a.job) {
            // A fast off/on pair must not resurrect stale results.
            a.discard.wounds |= remove.wounds;
            a.discard.trails |= remove.trails;
            a.discard.soaking |= remove.soaking;
        }
        try { remove_effects(a, remove); }
        catch (...) { retire(a); }
    }
}

int wounds_steps_active() {
    return device && enabled && pools.has_pools();
}

int wounds_steps_near(void* actor, unsigned number, const float root[3]) {
    return actor && root && wounds_steps_active() &&
        (prints.wet(actor,number) || pools.nearby({root[0],root[1],root[2]}));
}

void wounds_foot_pose(void* actor, unsigned number, void* top, int left,
                      const float sole[3], const float facing[3], float height, int nativeStep) {
    if (wounds_steps_active() && sole && facing)
        prints.pose(actor,number,top,left!=0,{sole[0],sole[1],sole[2]},
                    {facing[0],facing[1],facing[2]},height,nativeStep!=0);
}

void wounds_pool_frame(float dt) {
    stepTime = 0;
    if (!device || !enabled || !std::isfinite(dt) || dt<=0) {
        if (pools.has_pools()) prints.advance(0,pools);
        return;
    }
    RagdollPoolContact contacts[24];
    int count = ragdoll_pool_contacts(contacts,24);
    try {
        pools.advance(dt,contacts,unsigned(std::clamp(count,0,24)),ragdoll_pool_floor);
    } catch (...) {
        pools.clear();
        prints.clear();
        return;
    }
    if (pools.has_pools()) stepTime = dt;
}

void wounds_pool_scene() {
    if (!(stepTime>0) || !wounds_steps_active()) return;
    const float dt = stepTime;
    stepTime = 0;
    const auto old = prints.stats();
    try { prints.advance(dt,pools); }
    catch (...) { prints.clear(); return; }
    const auto s = prints.stats();
    if ((++stepFrames%300==1 || (!old.pickups && s.pickups) || (!old.marks && s.marks)) &&
        stepReports<40) {
        ++stepReports;
        game_log("Wounds: steps poses %u contacts %u pickups %u missed floor %u prints %u",
                 s.poses,s.contacts,s.pickups,s.missedFloor,s.marks);
    }
}

void wounds_shadow_view() {
    shadowView.count = 0;
    shadowView.limit = 0;
    shadowView.last = nullptr;
}

void wounds_shadow_pass(const float room[12]) {
    shadowView.limit = 0;
    shadowView.last = nullptr;
    if (!room || !device || !enabled || !lightVtable || !maxLights) return;
    void* roots[shadow::models];
    const int count = ragdoll_shadow_models(roots,shadow::models);
    for (int i=0; i<count && shadowView.count<shadow::models; ++i) {
        int j = 0;
        while (j<shadowView.count && shadowView.samples[j].top!=roots[i]) ++j;
        if (j==shadowView.count) {
            shadowView.samples[j].top = roots[i];
            shadowView.samples[j].count = 0;
            ++shadowView.count;
        }
    }
    std::memcpy(shadowView.room,room,sizeof shadowView.room);
    if (count) shadowView.limit = std::min(lightLimit,maxLights());
}

int game_shadow_ray(void* top, const float center[3], float ray[3]) {
    if (!top || !center || !ray) return 0;
    for (int i=0; i<shadowView.count; ++i) {
        const auto& sample = shadowView.samples[i];
        if (sample.top != top) continue;
        for (unsigned j=0; j<sample.count; ++j) {
            const auto& light = sample.lights[j];
            if (!lighting::cast(light,center,ray)) continue;
            static unsigned reported = 0;
            if (!(reported & (1u<<light.type))) {
                reported |= 1u<<light.type;
                game_log("character: shadow light %u, level ray %.3f %.3f %.3f",
                         light.type,ray[0],ray[1],ray[2]);
            }
            return 1;
        }
        break;
    }
    return 0;
}

namespace {
// Device thread scratch storage. Never accumulate old contacts when a
// corpse moves, leaves the level, or is removed by a script.
PoolVertex shadowVertices[shadow::capacity*6];
unsigned project_shadows() {
    static RagdollShadowContact contacts[shadow::capacity];
    const int count = ragdoll_shadow_contacts(contacts,shadow::capacity);
    void* owner = nullptr;
    bool casts = false;
    unsigned size = 0;
    for (int i=0; i<count && i<shadow::capacity; ++i) {
        const auto& c = contacts[i];
        if (owner != c.character) {
            owner = c.character;
            casts = owner && game_casts_shadow(owner);
        }
        if (casts && shadow::quad(c,shadowVertices+size)) size += 6;
    }
    return size;
}
}

int wounds_floor_draw(const float room_to_level[12], int reticle, int blood, int shadows) {
    if (!device || !enabled || !room_to_level) return 0;
    const auto& vertices = pools.vertices();
    const auto& soles = prints.vertices();
    const unsigned stains = blood ? unsigned(vertices.size()) : 0;
    const unsigned steps = blood ? unsigned(soles.size()) : 0;
    const unsigned shade = shadows ? project_shadows() : 0;
    if (!stains && !steps && !shade) return 0;
    float back[12], world[16]{};
    if (!rooms_invert(room_to_level,back)) return 0;
    for (float v : back) if (!std::isfinite(v)) return 0;
    for (int i=0; i<4; ++i)
        std::memcpy(world+i*4,back+i*3,3*sizeof(float));
    world[15] = 1;
    const bool drawn = render_floor_once(device, vertices.data(), stains, world,
        soles.data(), steps, reticle != 0, shadowVertices, shade);
    static bool reported = false;
    if (drawn && shade && !reported) {
        game_log("character: submitted %u corpse shadow contacts", shade/6);
        reported = true;
    }
    return drawn;
}

void wounds_frame(float dt) {
    if (!enabled) return;
    draws.clear();
    if (active) {
        for (auto& a : actors) {
            if (!a.owner) continue;
            try { update(a, dt); }
            catch (...) { retire(a); }
        }
    }
    if (!++frame) ++frame;
}

void wounds_place(void* top, const float roomToLevel[12], const float[12], int player, int dead) {
    if (!enabled || !active) return;
    Actor* a = find_top(top);
    if (!a) return;
    a->player |= player != 0;
    if (a->player && a->dead && !dead) {
        // A restart can draw the player's model before the next game tick.
        retire(*a);
        return;
    }
    a->dead = dead != 0;
    if (a->dead && !a->afterDeath.empty()) {
        // An impact is reported before the game applies damage. Waiting for
        // the actual death also handles the shot that killed the player.
        try {
            a->pending.insert(a->pending.end(), a->afterDeath.begin(), a->afterDeath.end());
        } catch (...) { return; }
        game_log("Wounds: actor %u released %u player head shots", a->id, unsigned(a->afterDeath.size()));
        a->afterDeath.clear();
    }
    if (a->dead && a->fireDeath == Actor::Waiting && a->retryHead <= 0) {
        // One priority entry in addition to the bounded normal hit queue.
        // This bypasses both the fire cooldown and the per-site layer cap.
        Impact fatal{};
        fatal.part = kHead;
        fatal.shot.head = fatal.shot.corpse = fatal.shot.fatalFire = true;
        fatal.shot.set_area_brush(true,40.f,a->id,false,true);
        try { a->pending.insert(a->pending.begin(),fatal); } catch (...) { return; }
        a->fireDeath = Actor::Submitted;
    }
    if (a->pending.empty() && a->sections.empty()) return;
    a->hasHead = false;
    if (((a->player && !a->dead) || !config_wounds(MENU_WOUNDS_HEAD)) &&
        (!a->pending.empty() || has_flow(a->sim.mesh)) && a->sim.bodyOnly.empty()) {
        float head[12];
        if (game_wounds_bone(a->owner, kHead, head)) {
            a->headJoint = {head[9],head[10],head[11]};
            a->hasHead = true;
        }
    }
    a->placed = frame;
    a->checkMaterial = false;
    a->checkCloth = false;
    std::memcpy(a->room, roomToLevel, sizeof(a->room));
    for (auto& hit : a->pending) {
        a->checkMaterial |= hit.shot.bruise();
        a->checkCloth |= hit.shot.soak;
        if (hit.anchored || hit.shot.head || hit.shot.corpse) {
            float bone[12];
            hit.shot.anchored = game_wounds_bone(a->owner, hit.part, bone) != 0;
            if (hit.shot.anchored) {
                hit.shot.joint = {bone[9], bone[10], bone[11]};
                if (hit.shot.fatalFire) hit.shot.point = hit.shot.joint;
            }
            if (hit.anchored && hit.shot.anchored) {
                rooms_point(bone, &hit.local.x, &hit.shot.point.x);
                rooms_direction(bone, &hit.direction.x, &hit.shot.dir.x);
            }
        }
        hit.posed = frame;
    }
}

namespace {

bool queue_impact(Actor& a, int part, const float point[3], const float dir[3],
                  int weapon, float damage, int dead, float rangeMeters, bool secondary) {
    // An area event can add a head wound even when the primary hit was
    // somewhere else. Filter each site before it can enter the death queue.
    if (part == kHead && !config_wounds(MENU_WOUNDS_HEAD)) return false;
    const bool hold = a.player && part == kHead;
    // Keep room for body shots even through a long series of nonfatal head hits.
    if (hold && a.afterDeath.size() == 32) a.afterDeath.erase(a.afterDeath.begin());
    if (a.pending.size() + a.afterDeath.size() >= 128) return false;
    Impact hit{};
    hit.part = part;
    Shot& shot = hit.shot;
    shot.head = part == kHead;
    shot.corpse = dead != 0;
    std::memcpy(&shot.point, point, sizeof(V));
    if (dir) std::memcpy(&shot.dir, dir, sizeof(V));
    // Cosmetic sizes in metres. Shotgun pellets are individual impacts.
    const bool pellet = wounds_hit_option(weapon) == MENU_WOUNDS_PELLETS;
    const unsigned seed = a.sequence++ + a.id;
    if (weapon == WOUNDS_PIPE || weapon == WOUNDS_BAT) {
        shot.set_bruise(weapon == WOUNDS_BAT, damage, seed);
        shot.freshBruise = config_wounds(MENU_WOUNDS_FRESH_BRUISES) != 0;
    } else if (weapon == WOUNDS_FIRE || weapon == WOUNDS_BLAST) {
        shot.set_area_brush(weapon == WOUNDS_FIRE, damage, seed, secondary,
                            weapon == WOUNDS_FIRE && config_wounds(MENU_WOUNDS_STRONG_BURNS));
    } else if (pellet) {
        shot.set_pellet_brush(config_wounds(MENU_WOUNDS_RANGE) ? rangeMeters : -1.f, seed, weapon);
        if (pelletReports++ < 80)
            game_log("Wounds: actor %u pellet range %.2f m brush %u radius %.1f mm", a.id,
                     std::isfinite(rangeMeters) && rangeMeters >= 0 ? rangeMeters : -1.f,
                     shot.variant, shot.radius * 1000.f);
    } else {
        shot.set_bullet_brush(config_wounds(MENU_WOUNDS_CALIBER) ? weapon : 0, damage, seed,
                              config_wounds(MENU_WOUNDS_BULLET_RANGE) ? rangeMeters : -1.f);
        if (bulletReports++ < 80)
            game_log("Wounds: actor %u bullet %d range %.2f m brush %u radius %.1f mm", a.id, weapon,
                     std::isfinite(rangeMeters) && rangeMeters >= 0 ? rangeMeters : -1.f,
                     shot.variant, shot.radius * 1000.f);
    }
    shot.soak = (shot.effect() == Bullet || pellet) && !shot.head &&
                part != kHandL && part != kHandR && part != kFootL && part != kFootR &&
                config_wounds(MENU_WOUNDS_SOAK);
    shot.heavyBleeding = config_wounds(MENU_WOUNDS_HEAVY_BLEED) != 0;
    if (shot.bleedScale > 0) {
        int option = shot.bruise() ? MENU_WOUNDS_MELEE_BLOOD : pellet ? MENU_WOUNDS_PELLET_BLOOD :
                     weapon == WOUNDS_BLAST ? MENU_WOUNDS_BLAST_BLOOD : MENU_WOUNDS_BULLET_BLOOD;
        if (!config_wounds(option) || (dead && !config_wounds(MENU_WOUNDS_CORPSE_FLOW)))
            shot.bleedScale = 0;
    }
    float bone[12], inv[12];
    if (game_wounds_bone(a.owner, part, bone) && rooms_invert(bone, inv)) {
        rooms_point(inv, point, &hit.local.x);
        rooms_direction(inv, &shot.dir.x, &hit.direction.x);
        hit.anchored = true;
    }
    if (reports++ < 80)
        game_log("Wounds: actor %u part %d weapon %d dead %d bone %d", a.id, part, weapon, dead,
                 int(hit.anchored));
    try { (hold ? a.afterDeath : a.pending).push_back(hit); } catch (...) { return false; }
    return true;
}

float separation(V a, V b) {
    float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return x*x + y*y + z*z;
}

// Work only with bone origins here. Surface projection and spreading
// over connected triangles stay on the worker, just like bullet wounds.
void area_impact(Actor& a, int part, const float point[3], const float dir[3],
                 int weapon, float damage, int dead, float range) {
    const bool fire = weapon == WOUNDS_FIRE;
    const V at{point[0],point[1],point[2]};
    bool known = dir && range >= 0 && std::isfinite(range);
    V source = at;
    if (known) source = {at.x-dir[0]*range, at.y-dir[1]*range, at.z-dir[2]*range};
    if (fire) {
        if (a.fireWait > 0) return;
        a.fireWait = .38f;
    } else {
        // A grenade's inner and outer wave can both report the same
        // character. Distinct origins still count even on the same frame.
        if (a.blastWait > 0 && (!known || !a.blastKnown || separation(source, a.lastBlast) < .04f))
            return;
        a.blastWait = .12f;
        a.lastBlast = source;
        a.blastKnown = known;
    }

    unsigned wanted = fire ? (damage >= 30 ? 2 : 1) : (damage >= 18 ? 3 : 2);
    unsigned placed = 0;
    if (!fire || a.burns[part] < 2) {
        if (!queue_impact(a, part, point, dir, weapon, damage, dead, range, false)) return;
        if (fire) ++a.burns[part];
        if (++placed == wanted) return;
    }
    // Long fires can spread from a saturated patch to nearby clothing.
    // Prefer unburnt, source-facing parts. Do not stack stamps on aliases
    // of the same bone, as can happen with simplified custom rigs.
    struct Site { V p; float score; int part; };
    Site sites[RAGDOLL_PARTS];
    unsigned count = 0;
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        if (i == part || (fire && a.burns[i] >= 2) ||
            (i == kHead && !config_wounds(MENU_WOUNDS_HEAD))) continue;
        float m[12];
        if (!game_wounds_bone(a.owner, i, m)) continue;
        V p{m[9],m[10],m[11]};
        float d2 = separation(at,p);
        // A ground blast frequently starts at a foot. Leave the primary
        // cut there and project a second, dry impact onto the facing coat.
        bool core = !fire && (i == kTorso || i == kPelvis);
        if (!(d2 > .11f*.11f && d2 < (core ? 1.65f*1.65f : .68f*.68f))) continue;
        float score = d2 + (fire ? a.burns[i]*.16f : 0);
        if (known) {
            float depth = (p.x-at.x)*dir[0] + (p.y-at.y)*dir[1] + (p.z-at.z)*dir[2];
            if (!core && depth > .28f) continue;
            score += depth*.36f;
        }
        if (core) score = i == kTorso ? -2.f : -1.f;
        sites[count++] = {p,score,i};
    }
    std::sort(sites, sites+count, [](const Site& x, const Site& y){return x.score < y.score;});
    V last = at;
    for (unsigned j = 0; j < count && placed < wanted; ++j) {
        const auto& site = sites[j];
        if (separation(site.p,last) < .11f*.11f) continue;
        V way{};
        const float* incoming = dir;
        if (known) {
            float d = std::sqrt(separation(source,site.p));
            if (d > .001f) {
                way = {(site.p.x-source.x)/d,(site.p.y-source.y)/d,(site.p.z-source.z)/d};
                incoming = &way.x;
            }
        }
        if (!queue_impact(a, site.part, &site.p.x, incoming, weapon, damage, dead, range, placed != 0)) break;
        if (fire) ++a.burns[site.part];
        last = site.p;
        ++placed;
    }
}

} // namespace

int wounds_fire_cooling(void* owner, unsigned number, void* top) {
    const auto* a = find_top(top);
    return a && a->owner == owner && a->id == number && a->fireWait > 0;
}

void wounds_hit(void* owner, unsigned number, void* top, int part, const float point[3],
            const float dir[3], int weapon, float damage, int dead, int player, float rangeMeters) {
    const bool fatal = weapon == WOUNDS_FATAL_FIRE;
    if (!enabled || !owner || !top || (!fatal && !point) || part < 0 || part >= RAGDOLL_PARTS) return;
    if (fatal && (!dead || part != kHead || !config_wounds(MENU_WOUNDS_HEAD) ||
                  !config_wounds(MENU_WOUNDS_BURNS))) return;
    const bool area = weapon == WOUNDS_FIRE || weapon == WOUNDS_BLAST;
    if ((area || weapon == WOUNDS_PIPE || weapon == WOUNDS_BAT) && (!(damage > 0) || !std::isfinite(damage))) return;
    Actor* a = find_top(top);
    if (a && (a->owner != owner || a->id != number)) {
        retire(*a);
        a = nullptr;
    }
    if (!a) {
        wounds_forget(owner);
        for (auto& slot : actors) {
            if (slot.owner) continue;
            a = &slot;
            a->owner = owner;
            a->id = number;
            a->top = top;
            a->since = frame;
            if (!++serial) ++serial;
            a->token = serial;
            ++active;
            break;
        }
    }
    if (!a) return;
    a->player |= player != 0;
    if (fatal) {
        if (a->fireDeath == Actor::None) a->fireDeath = Actor::Waiting;
    } else if (area)
        area_impact(*a, part, point, dir, weapon, damage, dead, rangeMeters);
    else
        queue_impact(*a, part, point, dir, weapon, damage, dead, rangeMeters, false);
}
