#include "body_sim.h"

#include <algorithm>
#include <climits>
#include <cmath>

namespace wounds {

void Shot::set_bruise(bool bat, float damage, unsigned seed) {
    // Both colour stages use the wider imprint. The small cut feeding
    // the trickle keeps its original size (radius * bleedScale).
    constexpr float spread = 2.f;
    float force = std::isfinite(damage) ? std::clamp(damage / 50.f, 0.f, 1.f) : 0;
    variant = (bat ? batBrush : pipeBrush) + seed % 3;
    radius = spread * ((bat ? .046f : .039f) + .019f * force);
    if (head) radius *= .76f;
    bleedScale = .26f / spread;
}

void Shot::set_area_brush(bool fire, float damage, unsigned seed, bool secondary, bool stronger) {
    float strength = std::isfinite(damage) ? std::clamp(damage / (fire ? 40.f : 75.f), 0.f, 1.f) : 0;
    faceBurn = fire && stronger;
    variant = (fire ? burnBrush : blastBrush) + seed % 3;
    radius = fire ? .085f + .080f * strength : .105f + .105f * strength;
    if (fire && stronger) radius *= 1.32f;
    if (secondary) radius *= fire ? .69f : .83f;
    if (head) radius = std::min(radius*.72f, fire && stronger ? .098f : .082f);
    // One small cut can bleed even where a large blast covers several
    // body parts. Scorch marks never start blood flow.
    bleedScale = !fire && !secondary ? .24f : 0;
}

// A continuous size curve for each weapon. Unknown origins retain the
// nominal stamp. Use double for the square of extreme finite distances.
static float radius_at(float range, float base, double nearRadius, double farRadius, double half) {
    if (!(range >= 0) || !std::isfinite(range)) return base;
    const double d = range / half;
    return float(farRadius + (nearRadius - farRadius) / (1 + d*d));
}

void Shot::set_bullet_brush(int weapon, float damage, unsigned seed, float range) {
    bleedScale = 1;
    // Paired guns share artwork but have their own visual size profiles.
    switch (weapon) {
    case 3:  variant = berettaBrush; radius = radius_at(range,.021f,.031,.013,4.7); break;
    case 4:  variant = berettaBrush; radius = radius_at(range,.022f,.032,.014,4.8); break;
    case 8:  variant = ingramBrush;  radius = radius_at(range,.024f,.035,.015,4.9); break;
    case 9:  variant = ingramBrush;  radius = radius_at(range,.025f,.036,.016,5.0); break;
    case 10: variant = coltBrush;    radius = radius_at(range,.030f,.044,.020,6.0); break;
    case 5:  variant = eagleBrush;   radius = radius_at(range,.040f,.058,.026,6.4); break;
    case 15: variant = sniperBrush;  radius = radius_at(range,.050f,.072,.034,8.0); break;
    default:
        // Scripted rounds share Beretta artwork. Keep their damage and
        // distance scaling even when the shooter has no known weapon.
        variant = berettaBrush;
        radius = .035f + .020f * (std::isfinite(damage) ? std::clamp(damage / 50.f, 0.f, 1.f) : 0.f);
        radius *= radius_at(range, 1.f, 1.4, .68, 5.5);
        break;
    }
    variant += seed % 3;
    if (head) radius *= .78f;
}

void Shot::set_pellet_brush(float rangeMeters, unsigned seed, int weapon) {
    bleedScale = 1;
    // Preserve the previous mid-range artwork for scripted hits without an
    // origin. A valid zero distance is a contact shot.
    if (!(rangeMeters >= 0) || !std::isfinite(rangeMeters)) {
        variant = pelletMid + seed % 3;
        radius = .011f + .001f * ((seed * 5u) % 7);
        return;
    }
    // Only the silhouette switches at 3 and 9 metres.
    const unsigned first = rangeMeters < 3 ? pelletNear : rangeMeters < 9 ? pelletMid : pelletFar;
    variant = first + seed % 3;
    if (weapon == 6) radius = radius_at(rangeMeters,0,.046,.007,2.5);
    else if (weapon == 11) radius = radius_at(rangeMeters,0,.034,.0075,3.3);
    else radius = radius_at(rangeMeters,0,.038,.008,3.0);
}

namespace {

using Vertices = std::vector<Vertex>;

// Keep the same numbering as the layer drawn by the game. A missing section
// invalidates the whole sample: compacting it would shift every later stamp.
bool assemble(Step& step, unsigned& vertices) {
    unsigned faces = 0;
    vertices = 0;
    for (const Sample& piece : step.samples) {
        if (!piece.skin || piece.skin->bind.empty() || piece.skin->tris.empty() ||
            piece.skin->bind.size() > UINT_MAX - vertices || piece.skin->tris.size() > UINT_MAX - faces)
            return false;
        vertices += unsigned(piece.skin->bind.size());
        faces += unsigned(piece.skin->tris.size());
    }
    Sim& sim = step.sim;
    if (!faces || (sim.mesh.vertices && sim.mesh.vertices != vertices)) return false;
    if (!sim.tris.empty()) return sim.tris.size() == faces && sim.painted.size() == faces;
    sim.tris.reserve(faces);
    unsigned base = 0;
    for (const Sample& piece : step.samples) {
        const Skin& skin = *piece.skin;
        for (Tri tri : skin.tris) {
            if (tri.a >= skin.bind.size() || tri.b >= skin.bind.size() || tri.c >= skin.bind.size()) {
                sim.tris.clear();
                return false;
            }
            sim.tris.push_back({base + tri.a, base + tri.b, base + tri.c});
        }
        base += unsigned(skin.bind.size());
    }
    sim.painted.resize(faces);
    return true;
}

bool sample_pose(Step& step, unsigned count) {
    auto& world = step.sim.world;
    if (step.samples.size() == 1) {
        const auto& sample = step.samples.front();
        pose(*sample.skin, sample.bones, world);
        return world.size() == count;
    }
    auto& part = step.sim.section;
    world.clear();
    world.reserve(count);
    for (const Sample& sample : step.samples) {
        pose(*sample.skin, sample.bones, part);
        if (part.size() != sample.skin->bind.size()) return false;
        world.insert(world.end(), part.begin(), part.end());
    }
    return true;
}

float distance2(V a, V b) {
    float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return x*x + y*y + z*z;
}

// Stock skins can put both hands in the Face material. Select the dense
// patch carried by the bone near the actual Head joint. Keep stable face
// indices both for a head shot and for the living player's exclusion mask.
constexpr float reach2 = .255f * .255f;
bool select_head(const Step& step, const Vertices& world, const std::vector<Tri>& tris,
                 V joint, bool keepHead, std::vector<Tri>& selected, V& middle,
                 const float* centreX = nullptr) {
    // Max has a dedicated face section. A joint-distance vote on his
    // dense coat can otherwise choose Shoulders and cut a zigzag along
    // the upper back. Include the whole face, even neck-weighted corners.
    if (std::any_of(step.samples.begin(),step.samples.end(),
                    [](const Sample& s) { return s.playerMap == HeadMap::Face; })) {
        selected = tris;
        size_t first = 0, vertex = 0;
        unsigned count = 0;
        middle = {};
        for (const Sample& part : step.samples) {
            size_t end = first + part.skin->tris.size();
            bool face = part.playerMap == HeadMap::Face;
            if (face != keepHead || (keepHead && !part.current))
                std::fill(selected.begin()+first, selected.begin()+end, Tri{});
            if (keepHead && face && part.current) {
                for (size_t j=0; j<part.skin->bind.size(); ++j) {
                    V p = world[vertex+j].p;
                    middle.x += p.x; middle.y += p.y; middle.z += p.z;
                    ++count;
                }
            }
            first = end;
            vertex += part.skin->bind.size();
        }
        if (count) middle = {middle.x/count,middle.y/count,middle.z/count};
        return !keepHead || count != 0;
    }
    struct Group { float nearWeight = 0, total = 0; };
    Group groups[256]{};
    unsigned base = 0;
    for (const Sample& part : step.samples) {
        const Skin& skin = *part.skin;
        if (part.current && !part.cloth && part.playerMap != HeadMap::Hand) {
            for (unsigned i = 0; i < skin.bind.size(); ++i) {
                if (centreX && std::abs(skin.bind[i].p.x - *centreX) > .16f) continue;
                float d2 = distance2(world[base+i].p, joint);
                for (unsigned k = 0; k < skin.count; ++k) {
                    Influence f = skin.influences[i][k];
                    if (f.index >= 256) continue;
                    auto& g = groups[f.index];
                    g.total += f.weight;
                    if (d2 < reach2) g.nearWeight += f.weight * (1 - d2 / reach2);
                }
            }
        }
        base += unsigned(skin.bind.size());
    }
    float best = 0;
    unsigned target = 256;
    for (unsigned i = 0; i < 256; ++i) {
        const auto& g = groups[i];
        float score = g.nearWeight * g.nearWeight / (g.total + 1);
        if (score > best) { best = score; target = i; }
    }
    if (target == 256) return false;
    std::vector<unsigned char> nearHead(world.size());
    middle = {};
    unsigned n = 0;
    base = 0;
    for (const Sample& part : step.samples) {
        const Skin& skin = *part.skin;
        if (part.current && !part.cloth && part.playerMap != HeadMap::Hand) {
            for (unsigned i = 0; i < skin.bind.size(); ++i) {
                if (centreX && std::abs(skin.bind[i].p.x - *centreX) > .16f) continue;
                V p = world[base+i].p;
                if (distance2(p,joint) > reach2) continue;
                for (unsigned k = 0; k < skin.count; ++k) {
                    Influence f = skin.influences[i][k];
                    if (f.index != target || f.weight < .45f) continue;
                    nearHead[base+i] = 1;
                    middle.x += p.x; middle.y += p.y; middle.z += p.z;
                    ++n;
                    break;
                }
            }
        }
        base += unsigned(skin.bind.size());
    }
    if (n < 2) return false;
    middle = {middle.x/n, middle.y/n, middle.z/n};
    selected = tris;
    for (Tri& t : selected) {
        bool onHead = nearHead[t.a] + nearHead[t.b] + nearHead[t.c] >= 2;
        if (onHead != keepHead) t = {};
    }
    return true;
}

float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
V cross(V a, V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
V unit(V a) {
    float length = std::sqrt(dot(a,a));
    if (!(length > 1e-6f) || !std::isfinite(length)) return {};
    return {a.x/length,a.y/length,a.z/length};
}

// Use a genuine surface report in preference to a bone estimate. If the
// report is only the pivot, aim through the present skull, not its neck.
bool heat_contact(const Vertices& world, const std::vector<Tri>& head, const Shot& shot,
                  V joint, V centre, Contact& at) {
    if (distance2(shot.point,joint) > .015f*.015f &&
        locate(world,head,shot.point,{},at,.032f)) return true;
    V ray = unit(shot.dir);
    if (!dot(ray,ray)) return false;
    if (locate(world,head,centre,ray,at,.23f,true)) {
        V delta{at.p.x-centre.x,at.p.y-centre.y,at.p.z-centre.z};
        // locate also returns a nearest point when the ray passes
        // through a gap. Reject an off-axis fallback near the ears.
        float along = dot(delta,ray);
        if (along < -.025f && along*along >= .95f*dot(delta,delta)) return true;
    }
    // At an opening or reversed winding, take the nearest surface
    // on the incoming side. Still search only the selected head.
    V source{centre.x-.175f*ray.x,centre.y-.175f*ray.y,centre.z-.175f*ray.z};
    return locate(world,head,source,{},at,.169f);
}

// Project a lobe along the skull rather than through it. Stereographic
// coordinates expand away from the contact and preserve a smooth edge
// around an ear, jaw or crown. The opposite hemisphere stays untouched.
void scorch_lobe(Atlas& atlas, const std::vector<Tri>& selected, const std::vector<V>& skull,
                 const Shot& shot, V axis, float size, unsigned char opacity) {
    V up = std::abs(axis.y) < .92f ? V{0,1,0} : V{0,0,1};
    V right = unit(cross(up,axis)), vertical = cross(axis,right);
    std::vector<V> projected;
    projected.reserve(skull.size());
    for (V p : skull) {
        V n = unit({p.x,1-2*p.y,p.z});
        float facing = dot(n,axis);
        float scale = 2/(size*std::max(.35f,1+facing));
        projected.push_back({dot(right,n)*scale,-dot(vertical,n)*scale,facing});
    }
    auto lobe = selected;
    for (Tri& t : lobe) {
        if (t.a == t.b) continue;
        if (projected[t.a].z + projected[t.b].z + projected[t.c].z <= 0) t = {};
    }
    stamp_projection(atlas,lobe,projected,shot.variant,shot.tags(),opacity);
}

// Identify the source side in the animated pose, then fit the print
// in bind space. Falling over must not rotate a burn across the face.
void scorch_head(Step& step, const std::vector<Tri>& targets, const Shot& shot) {
    struct Bounds {
        V lo{1e9f,1e9f,1e9f}, hi{-1e9f,-1e9f,-1e9f};
        void add(V p) {
            lo = {std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi = {std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
    } body, head, live;
    std::vector<V> uv;
    uv.reserve(step.sim.world.size());
    for (const Sample& part : step.samples) {
        for (const Vertex& v : part.skin->bind) {
            body.add(v.p);
            uv.push_back(v.p);
        }
    }
    // NPC hands can use the same material and can physically touch the
    // face. Their rest positions still sit well outside the centre line.
    const float centreX = (body.lo.x + body.hi.x)*.5f;
    std::vector<Tri> selected;
    V middle{};
    V joint = shot.anchored ? shot.joint : step.hasHead ? step.headJoint : shot.point;
    if (!select_head(step,step.sim.world,targets,joint,true,selected,middle,
                     body.hi.x - body.lo.x > .65f ? &centreX : nullptr)) return;
    for (Tri t : selected) {
        if (t.a == t.b) continue;
        head.add(uv[t.a]); head.add(uv[t.b]); head.add(uv[t.c]);
        for (unsigned i : {t.a,t.b,t.c}) live.add(step.sim.world[i].p);
    }
    // Stock KFS vertices are either in object space (-Z up, facing
    // +/-Y) or already transformed into character space (+Y up).
    const Bounds& axes = std::max(body.hi.z-body.lo.z,body.hi.y-body.lo.y) > .65f ? body : head;
    if (axes.hi.z-axes.lo.z > axes.hi.y-axes.lo.y) {
        for (V& p : uv) p = {p.x,-p.z,p.y};
        const auto box = head;
        head.lo = {box.lo.x,-box.hi.z,box.lo.y};
        head.hi = {box.hi.x,-box.lo.z,box.hi.y};
    }
    float width = head.hi.x-head.lo.x, height = head.hi.y-head.lo.y, depth = head.hi.z-head.lo.z;
    if (!(width > .001f && height > .001f)) return;
    // The full face material can extend well below the jaw. Keep that
    // neck extension outside the fitted oval on the stock adult rigs.
    height = std::min(height,.267f);
    for (V& p : uv) {
        p.x = 2*(p.x-head.lo.x)/width - 1;
        p.y = (head.hi.y-p.y)/height;
        p.z = depth > .03f ? 2*(p.z-head.lo.z)/depth - 1 : 1;
    }
    // The eyes, nose and lips have many more corners than the smooth
    // rear of the skull. Ignore the hairline, neck and ears in this vote.
    float vote = 0, count = 0;
    for (Tri t : selected) {
        if (t.a == t.b) continue;
        for (unsigned i : {t.a,t.b,t.c}) {
            V p = uv[i];
            if (std::abs(p.x) < .72f && p.y > .22f && p.y < .84f) {
                vote += p.z;
                ++count;
            }
        }
    }
    const float forward = vote < -.06f*count ? -1.f : 1.f;
    for (V& p : uv) p.z *= forward;
    const V centre{(live.lo.x+live.hi.x)*.5f,(live.lo.y+live.hi.y)*.5f,(live.lo.z+live.hi.z)*.5f};
    Contact at;
    V pivot = shot.anchored || step.hasHead ? joint : centre;
    if (!shot.fatalFire && heat_contact(step.sim.world,selected,shot,pivot,centre,at)) {
        const Tri t = selected[at.tri];
        const V a = uv[t.a], b = uv[t.b], c = uv[t.c], w = at.bary;
        V hit{w.x*a.x + w.y*b.x + w.z*c.x,
              w.x*a.y + w.y*b.y + w.z*c.y,
              w.x*a.z + w.y*b.z + w.z*c.z};
        V axis = unit({hit.x,1-2*hit.y,hit.z});
        if (dot(axis,axis) && (axis.z < .56f || hit.y > .81f || hit.y < .13f)) {
            float size = std::clamp(shot.radius*11.f,.75f,1.14f);
            scorch_lobe(step.added,selected,uv,shot,axis,size,195);
            return;
        }
    }
    // A fatal exposure always keeps the full facial impression. Retain
    // the uncut skull only in that case, for a lighter wrap at the sides.
    std::vector<Tri> wrap;
    std::vector<V> skull;
    if (shot.fatalFire) { wrap = selected; skull = uv; }
    for (Tri& t : selected) {
        if (t.a == t.b) continue;
        if (uv[t.a].z + uv[t.b].z + uv[t.c].z <= 0 ||
            uv[t.a].y + uv[t.b].y + uv[t.c].y >= 3*.92f) t = {};
    }
    for (V& p : uv) {
        // Stretch the irregular perimeter around the cheeks and draw
        // the temples and underside of the jaw into the brush's fade.
        float u = p.x*(.795f+.12f*std::abs(p.x)) + (float(shot.variant-burnBrush)-1)*.055f;
        float v = (p.y-.525f)*1.77f + 2.45f*std::max(0.f,p.y-.83f) - std::max(0.f,.17f-p.y);
        float side = std::clamp((.55f-p.z)/.55f,0.f,1.f);
        float radius = std::max(.01f,std::sqrt(u*u + v*v));
        float scale = 1 + side*side*(3-2*side)*std::max(0.f,1.22f/radius - 1);
        p.x = u*scale;
        p.y = v*scale;
    }
    // Limit the whole impression uniformly. Scaling each triangle
    // separately would outline the low-poly facial features.
    const auto before = step.added.stamps.size();
    stamp_projection(step.added,selected,uv,shot.variant,shot.tags(),188);
    if (shot.fatalFire && before != step.added.stamps.size()) {
        for (float side : {-1.f,1.f})
            scorch_lobe(step.added,wrap,skull,shot,unit({side,.30f,-.89f}),1.47f,101);
    }
}

bool head_contact(const Step& step, const Vertices& world, const std::vector<Tri>& tris,
                  const Shot& shot, Contact& at) {
    const V joint = shot.anchored ? shot.joint : shot.point;
    std::vector<Tri> head;
    V middle{};
    if (!select_head(step, world, tris, joint, true, head, middle)) return false;
    // A native hit can give only a bone origin at the base of the skull.
    // Cast through the head in that case, keeping the incoming direction.
    float delta = distance2(shot.point, joint);
    V point = delta < .000004f || delta > reach2 ? middle : shot.point;
    return locate(world, head, point, shot.dir, at, .265f) ||
           locate(world, head, middle, shot.dir, at, .20f);
}

bool contact(const Step& step, const Vertices& world, const std::vector<Tri>& tris,
             const Shot& shot, Contact& at) {
    if (shot.head) {
        if (head_contact(step, world, tris, shot, at)) return true;
        if (step.sim.faceSections) return false;
    }
    const bool outside = shot.effect() == Blast || shot.effect() == Burn;
    if (locate(world, tris, shot.point, shot.dir, at, .30f, outside)) return true;
    // A physical contact may refer to a capsule outside the drawn mesh.
    // Bound the second search to the same part in the current pose.
    return shot.corpse && shot.anchored &&
           locate(world, tris, shot.joint, shot.dir, at, shot.head ? .19f : .23f, outside);
}

// Grow only the surrounding fabric stain. Keep the original puncture
// untouched and use the exact same triangle and barycentric coordinates.
void soak_cloth(Step& step, const std::vector<Tri>& surface) {
    constexpr float times[] = {.06f, .55f, 1.50f, 2.95f};
    constexpr float ends[] = {1.6f, 2.65f, 4.35f, 6.f};
    constexpr float sizes[] = {1.15f, 1.42f, 1.68f, 1.90f};
    Sim& sim = step.sim;
    auto done = [&](Stain& stain) {
        if (stain.section >= step.samples.size() || !step.samples[stain.section].cloth)
            return true;
        if (stain.age >= times[stain.stage]) {
            Mark halo = stain.source;
            if (!follow_contact(sim.world, surface, halo.at)) return true;
            do {
                unsigned stage = stain.stage++;
                halo.radius = stain.source.radius * sizes[stage];
                auto before = step.added.stamps.size();
                auto groups = step.added.groups.size();
                stamp(step.added, sim.mesh, sim.world, surface, halo, soakBrush);
                fade_in(step.added, groups, stain.age-times[stage], ends[stage]-times[stage]);
                if (before == step.added.stamps.size() || stain.stage == 4) return true;
            } while (stain.age >= times[stain.stage]);
        }
        sim.nextChange = std::min(sim.nextChange, times[stain.stage] - stain.age);
        return false;
    };
    sim.stains.erase(std::remove_if(sim.stains.begin(), sim.stains.end(), done), sim.stains.end());
}

// Keep the *clipped* projection. A swinging arm or rolling head must not
// rotate the bruise relative to the graze when it changes colour.
void remember_bruise(Step& step, unsigned section, unsigned fresh, unsigned aged,
                     std::size_t begin, std::size_t groups) {
    auto& tints = step.sim.tints;
    if (tints.size() == 24) tints.erase(tints.begin());
    auto& tint = tints.emplace_back();
    tint.section = section;
    tint.groups.assign(step.added.groups.begin()+groups, step.added.groups.end());
    tint.stamps.assign(step.added.stamps.begin()+begin, step.added.stamps.end());
    const auto& from = brushRegions[fresh];
    const auto& to = brushRegions[aged];
    const float scale = to.radius/from.radius;
    for (auto& vertex : tint.stamps) {
        vertex.u = (vertex.u - from.x/brushWidth) * scale + to.x/brushWidth;
        vertex.v = (vertex.v - from.y/brushHeight) * scale + to.y/brushHeight;
    }
}

void age_bruises(Step& step) {
    constexpr float times[] = {.45f, 2.75f};
    constexpr float ends[] = {5.45f, 8.f};
    auto& sim = step.sim;
    auto& delta = step.added;
    auto done = [&](BruiseTint& tint) {
        if (tint.section >= step.samples.size() || !step.samples[tint.section].exposed) return true;
        while (tint.age >= times[tint.stage]) {
            if (delta.prior + delta.stamps.size() + tint.stamps.size() > Atlas::secondaryBudget) {
                ++delta.skipped;
                return true;
            }
            // Same faces and source tags. No new stream, hit or layer geometry.
            delta.stamps.insert(delta.stamps.end(), tint.stamps.begin(), tint.stamps.end());
            size_t groups = delta.groups.size();
            delta.groups.insert(delta.groups.end(), tint.groups.begin(), tint.groups.end());
            fade_in(delta,groups,tint.age-times[tint.stage],ends[tint.stage]-times[tint.stage]);
            if (++tint.stage == 2) return true;
        }
        sim.nextChange = std::min(sim.nextChange, times[tint.stage] - tint.age);
        return false;
    };
    sim.tints.erase(std::remove_if(sim.tints.begin(), sim.tints.end(), done), sim.tints.end());
}

} // namespace

void solve(Step& step) {
    Sim& sim = step.sim;
    step.fatalApplied = false;
    step.added.stamps.clear();
    step.added.groups.clear();
    step.added.fades.clear();
    step.added.fixedOpacity = false;
    step.added.clean();
    step.added.faces.clear();
    step.added.skipped = 0;
    step.added.prior = sim.written;
    step.resolved = step.headHits = step.corpseHits = step.blastMarks = 0;
    const float ageDt = step.ageDt >= 0 ? step.ageDt : step.dt;
    if (step.shots.empty() && !(has_flow(sim.mesh) && step.dt > 0) &&
        !(ageDt > 0 && sim.aging())) return;
    sim.nextChange = 8.f;
    if (ageDt > 0 && std::isfinite(ageDt)) {
        for (auto& stain : sim.stains) stain.age += ageDt;
        for (auto& tint : sim.tints) tint.age += ageDt;
    }
    if (step.shots.empty() && !has_flow(sim.mesh) && sim.stains.empty()) {
        age_bruises(step);
        sim.written += step.added.stamps.size();
        return;
    }
    unsigned count;
    if (!assemble(step, count) || !sample_pose(step, count)) return;
    const auto& world = sim.world;
    unsigned faceSections = 0;
    for (size_t i = 0; i < step.samples.size() && i < 32; ++i)
        if (step.samples[i].playerMap == HeadMap::Face) faceSections |= 1u << i;
    if (sim.faceSections != faceSections) {
        sim.faceSections = faceSections;
        sim.bodyOnly.clear();
    }
    if (step.maskHead && sim.bodyOnly.empty() && (faceSections || step.hasHead)) {
        V middle{};
        select_head(step, world, sim.tris, step.headJoint, false, sim.bodyOnly, middle);
    }
    const auto& surface = step.maskHead && !sim.bodyOnly.empty() ? sim.bodyOnly : sim.tris;
    auto& marks = sim.marks;
    marks.clear();
    Vertices bind;
    // Hidden sections can keep drying with their last known pose. A stale
    // arm must never intercept a new bullet in front of the current coat.
    std::vector<Tri> visible;
    if (!step.shots.empty()) {
        unsigned begin = 0;
        for (const Sample& part : step.samples) {
            unsigned end = begin + unsigned(part.skin->tris.size());
            if (!part.current) {
                if (visible.empty()) visible = surface;
                std::fill(visible.begin() + begin, visible.begin() + end, Tri{});
            }
            begin = end;
        }
    }
    // Keep all surfaces in the contact query. Removing clothing before
    // locating the hit would move a strike on a collar onto the jaw.
    // Restrict only the projection, using the struck primitive's range.
    const auto& targets = visible.empty() ? surface : visible;
    for (const Shot& shot : step.shots) {
        Contact at;
        if (step.maskHead && shot.head) continue;
        if (shot.head && (shot.faceBurn || shot.fatalFire) && shot.effect() == Burn) {
            const auto before = step.added.stamps.size();
            scorch_head(step,targets,shot);
            if (step.added.stamps.size() != before) {
                if (shot.fatalFire) step.fatalApplied = true;
                ++step.resolved;
                ++step.headHits;
                step.corpseHits += shot.corpse;
            }
            continue;
        }
        if (!contact(step, world, targets, shot, at)) continue;
        Sample* struck = nullptr;
        unsigned first = 0, end = ~0u;
        const bool soak = shot.soak && !shot.head && (shot.effect() == Bullet || shot.effect() == Pellet);
        if (shot.bruise() || soak) {
            for (auto& part : step.samples) {
                end = first + unsigned(part.skin->tris.size());
                if (at.tri < end) { struck = &part; break; }
                first = end;
            }
            if (shot.bruise() && (!struck || !struck->exposed)) continue;
        }
        // Discover seam neighbors once in the bind pose. Two limbs touching
        // in this animation frame must not become one connected surface.
        if (!sim.mesh.vertices && bind.empty()) {
            bind.reserve(count);
            for (const Sample& part : step.samples)
                bind.insert(bind.end(), part.skin->bind.begin(), part.skin->bind.end());
        }
        const auto& reference = sim.mesh.vertices ? world : bind;
        // Tag the mark and wait for a successful projection before
        // starting a drop. The drop inherits its source and face range.
        if (!hit(sim.mesh, reference, sim.tris, at, shot.radius, marks, 0.f)) continue;
        if (shot.bruise()) marks.back().faces = {first, end};
        marks.back().effect = shot.tags();
        auto before = step.added.stamps.size();
        const auto groups = step.added.groups.size();
        const bool fresh = shot.freshBruise && shot.variant >= pipeBrush && shot.variant < soakBrush;
        const unsigned brush = fresh ? freshPipeBrush + shot.variant - pipeBrush : shot.variant;
        stamp(step.added, sim.mesh, world, surface, marks.back(), brush);
        if (step.added.stamps.size() != before) {
            if (shot.bruise()) struck->bruised = true;
            if (fresh) remember_bruise(step,unsigned(struck-step.samples.data()),brush,shot.variant,before,groups);
            if (shot.effect() == Blast) ++step.blastMarks;
            start_flow(sim.mesh, marks.back(), shot.bleedScale, shot.heavyBleeding);
            if (soak && struck && struck->cloth && !struck->exposed) {
                // Never let a seam carry a wet edge onto a hand or neck.
                Mark source = marks.back();
                source.faces = {first, end};
                if (sim.stains.size() == 32) sim.stains.erase(sim.stains.begin());
                sim.stains.push_back({source, unsigned(struck - step.samples.data())});
            }
        }
        marks.clear();
        if (step.added.stamps.size() == before) continue;
        ++step.resolved;
        step.headHits += shot.head;
        step.corpseHits += shot.corpse;
    }
    if (!sim.stains.empty()) soak_cloth(step, surface);
    if (!sim.tints.empty()) age_bruises(step);
    if (has_flow(sim.mesh) && step.dt > 0) {
        flow(sim.mesh, world, surface, step.dt, marks);
        for (const auto& mark : marks)
            stamp(step.added, sim.mesh, world, surface, mark, 0);
    }

    sim.written += step.added.stamps.size();
    auto& faces = step.added.faces;
    faces.erase(std::remove_if(faces.begin(), faces.end(), [&](unsigned i) {
        if (sim.painted[i]) return true;
        sim.painted[i] = 1;
        return false;
    }), faces.end());
}

} // namespace wounds
