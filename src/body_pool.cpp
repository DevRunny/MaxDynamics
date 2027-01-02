// Static floor stains. Store completed triangles, never pointers into a
// ragdoll or per-pixel copies of the rooms. Only the wet front needs work.
#include "body_pool.h"
#include "body_drag.h"
#include "body_pigment.h"
#include "body_mesh.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace wounds {
namespace {
constexpr unsigned directions = 48, bands = 13;
constexpr unsigned poolLimit = 48, stripLimit = 210;
constexpr unsigned poolSize = directions * 15, stripSize = (bands-1) * 6;
constexpr float tau = 6.283185307f, lift = .0015f;
using Batch = std::vector<PoolVertex>;

float clamp(float x) { return std::clamp(x, 0.f, 1.f); }
V read3(const float* v) { return {v[0], v[1], v[2]}; }
V add(V a, V b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
V sub(V a, V b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
V scale(V a, float s) { return {a.x*s,a.y*s,a.z*s}; }
float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
bool valid(V v) { return std::isfinite(dot(v,v)); }
V tangent(V n, float x, float z) { return {x, -(x*n.x+z*n.z)/n.y, z}; }

unsigned hash32(unsigned x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
float noise(unsigned x) { return (hash32(x) & 65535) / 65535.f; }
float grain(unsigned seed,float distance) {
    unsigned cell=unsigned(distance);
    float t=distance-cell;
    float a=noise(seed+cell), b=noise(seed+cell+1);
    return a+(b-a)*t*t*(3-2*t);
}

// DESTCOLOR + INVSRCALPHA multiplies the light already on the ground.
PoolVertex pigment(V v, float opacity, float u, float t) {
    return {v.x, v.y, v.z, floor_blood(clamp(opacity)), u, t};
}

struct Ground { V p, n; };
struct Floor {
    BloodPools::Probe cast;
    unsigned budget;
    bool supports(void* owner, Ground g, V dst) {
        if (!budget) return false;
        --budget;
        float start[] = {dst.x, dst.y+.06f, dst.z}, origin[] = {g.p.x, g.p.y, g.p.z};
        float p[3], n[3];
        return cast(owner, start, .12f, origin, p, n) &&
               std::abs(p[1]-dst.y) < .004f && dot(read3(n),g.n) > .995f;
    }
};

// Sample a fixed floor sector per spoke. Only the wet outline animates.
// Local delays depend on both angle and distance, so one part of the rim
// may pause while its neighbours continue to spread.
struct Spoke {
    V dir, tex;
    float extent, safe, wet, absorbed, spray, edge, resistance[3];
    bool blocked;

    float front(float spread, const float* phase) const {
        float s=spread;
        for (int j=0; j<3; ++j) s+=resistance[j]*phase[j];
        return extent*s;
    }

    bool check(void* owner, Ground g, Floor& floor, float target) {
        while (!blocked && target>safe) {
            if (floor.budget<4) return false;
            float hi=std::min(target,safe+.075f);
            auto test=[&](float d) {
                return floor.supports(owner,g,add(g.p,scale(dir,d)));
            };
            if (test(hi)) {
                safe=hi;
            } else {
                for (int j=0; j<3; ++j) {
                    float mid=.5f*(safe+hi);
                    if (test(mid)) safe=mid;
                    else hi=mid;
                }
                blocked=true;
            }
        }
        return true;
    }
};

struct Patch {
    unsigned first, seed, checked;
    Ground g;
    float size, age, duration, bound, pull, sprayBound, sprayU;
    V outline[directions];
    Spoke rays[directions];
    static constexpr float sprayRange=1.28f, wetU=128.5f/dragSize, centerV=896.5f/dragSize;

    void start(Ground ground, unsigned variant, float supply, V incoming) {
        g=ground;
        seed=variant;
        size=(.43f+.11f*noise(seed))*std::sqrt(supply);
        age=bound=pull=sprayBound=0;
        checked=0;
        bool landing=dot(incoming,incoming)>.01f;
        sprayU=(128.5f+256.f*(1u+seed%3u))/dragSize;
        float rotation=tau*noise(seed+3);
        duration=2.f+7.f*supply;
        float phase=tau*noise(seed+1), skew=tau*noise(seed+2);
        for (unsigned i=0; i<directions; ++i) {
            float a=i*tau/directions;
            V d=tangent(g.n,std::cos(a),std::sin(a));
            float downhill=d.x*g.n.x+d.z*g.n.z;
            float extent=size*(.89f+.042f*std::cos(2*a+phase)+
                .034f*std::sin(3*a+skew)+.025f*std::sin(5*a-phase)+
                .017f*std::cos(8*a+skew)+.016f*(noise(seed+10+i)-.5f));
            extent*=std::clamp(1.f+downhill*1.22f,.32f,1.65f);
            if (landing) {
                float back=clamp(-dot(d,incoming));
                extent*=1.24f+.91f*back*back;
            }
            Spoke& r=rays[i];
            r={};
            r.dir=scale(d,1.f/std::sqrt(dot(d,d)));
            r.extent=extent;
            r.tex=scale({std::cos(a+rotation),0,std::sin(a+rotation)},90.f/(dragSize*extent));
            // The sum of the maximum phase derivatives is below one.
            // Thus the fluid never retreats during undisturbed growth.
            r.resistance[0]=.053f*std::sin(3*a+phase)+.032f*std::cos(6*a-skew);
            r.resistance[1]=.027f*std::sin(5*a+skew)+.015f*std::cos(8*a-phase);
            r.resistance[2]=.016f*std::cos(4*a+phase)+.011f*std::sin(9*a+skew);
            outline[i]={};
        }
    }

    void grow(float dt, void* owner, Floor& floor, Batch& batch) {
        if (age>=duration && checked==directions) return;
        float next=std::min(age+dt,duration), t=next/duration;
        float spread=.07f+.93f*std::sqrt(t*(2-t));
        float a=tau*.5f*spread;
        float phase[]={std::sin(a),std::sin(2*a),std::sin(3*a)};
        // First guarantee support for the liquid. Use spare probes to
        // locate the fixed splashes once, independent of the growth rate.
        for (auto& r:rays) {
            float target=r.front(spread,phase);
            if (target<=r.safe) continue;
            float ahead=std::min(r.extent*sprayRange,std::max(target,r.safe+.075f));
            if (!r.check(owner,g,floor,ahead)) return;
        }
        while (checked<directions) {
            // Spread the first frame of splashes around the whole circle.
            auto& r=rays[(checked*17u)%directions];
            if (!r.check(owner,g,floor,r.extent*sprayRange)) break;
            ++checked;
        }
        age=next;
        for (unsigned i=0; i<directions; ++i) {
            auto& r=rays[i];
            r.wet=std::min(r.safe,r.front(spread,phase));
            r.spray=std::min(r.safe,r.extent*sprayRange);
            outline[i]=scale(r.dir,r.wet);
        }
        paint(batch,{});
    }

    void drag(V along, float travel, void* owner, Floor& floor, Batch& batch) {
        if (bound<.035f || pull>=1.f || floor.budget<directions/2+8) return;
        float amount=clamp(travel/(.04f+.5f*size));
        if (amount<1.f && amount<pull+.12f) return;
        pull=amount;
        for (unsigned i=0; i<directions; ++i) {
            Spoke& r=rays[i];
            float toward=dot(r.dir,along);
            float flank=1.f-toward*toward;
            float stretch=.31f+1.24f*flank*(1.f-flank);
            // Move only the fluid. The outer splashes remain at impact.
            float reach=r.wet*(1.f+pull*(.10f+toward*(toward>0 ? stretch : .40f)));
            r.check(owner,g,floor,reach);
            outline[i]=scale(r.dir,std::min(reach,r.safe));
        }
        paint(batch,along);
    }

    void paint(Batch& batch, V along) {
        bound=sprayBound=0;
        V center=add(g.p,scale(g.n,lift));
        PoolVertex core=pigment(center,1.f-.06f*pull,wetU,centerV);
        PoolVertex ring[directions][4];
        for (unsigned i=0; i<directions; ++i) {
            auto& r=rays[i];
            float toward=dot(r.dir,along);
            float join=pull*clamp(toward*1.25f);
            float wash=pull*(.045f+.038f*toward)+.32f*join;
            // Each ray has fixed UVs per metre. Interpolation across a
            // sector therefore gives the same UV at every fixed floor
            // point, even when both adjoining radii change independently.
            auto at=[&](float distance, float load, bool spray) {
                float s=distance*(spray ? 1.f : .62f);
                return pigment(add(center,scale(r.dir,distance)),load,
                               (spray ? sprayU : wetU)+r.tex.x*s,centerV+r.tex.z*s);
            };
            r.edge=std::sqrt(dot(outline[i],outline[i]));
            float feather=std::min(.21f*r.edge,.014f+.019f*noise(seed+60+i)+join*.055f);
            float inner=r.edge-feather;
            r.absorbed=std::min(r.spray,std::max(r.absorbed,r.edge-.74f*feather));
            ring[i][0]=at(inner,.972f-wash,false);
            ring[i][1]=at(r.edge,0,false);
            ring[i][2]=at(r.absorbed,.95f,true);
            ring[i][3]=at(r.spray,.95f,true);
            bound=std::max(bound,r.edge);
            sprayBound=std::max(sprayBound,r.spray);
        }
        PoolVertex* out=batch.data()+first;
        for (unsigned i=0; i<directions; ++i) {
            const auto a=ring[i], b=ring[(i+1)%directions];
            *out++=core; *out++=b[0]; *out++=a[0];
            for (int j : {0,2}) {
                *out++=a[j]; *out++=b[j]; *out++=b[j+1];
                *out++=a[j]; *out++=b[j+1]; *out++=a[j+1];
            }
        }
    }

    // Work in the same pair of unit directions as the rendering pass.
    // The gaps between splashes are dry even inside the outer support.
    float coverage(V p, float planeTolerance) const {
        V d=sub(p,g.p);
        if (bound<=0 || std::abs(dot(d,g.n))>planeTolerance) return 0;
        d.y=-(d.x*g.n.x+d.z*g.n.z)/g.n.y;
        float limit=std::max(bound,sprayBound);
        if (dot(d,d)>limit*limit) return 0;
        float angle=std::atan2(d.z,d.x);
        if (angle<0) angle+=tau;
        unsigned i=unsigned(angle*(directions/tau))%directions;
        const auto& a=rays[i];
        const auto& b=rays[(i+1)%directions];
        float area=a.dir.x*b.dir.z-a.dir.z*b.dir.x;
        if (area<=1.e-9f) return 0;
        float x=std::max(0.f,(d.x*b.dir.z-d.z*b.dir.x)/area);
        float z=std::max(0.f,(a.dir.x*d.z-a.dir.z*d.x)/area);
        auto inside=[&](float ra,float rb) { return x*rb+z*ra<=ra*rb && ra>0 && rb>0; };
        V uv=add(scale(a.tex,x),scale(b.tex,z));
        float coverage=0;
        if (inside(a.edge,b.edge)) {
            float edge=clamp((1-x/a.edge-z/b.edge)*12.f);
            coverage=edge*drag_sample(wetU+.62f*uv.x,centerV+.62f*uv.z);
        }
        if (!inside(a.absorbed,b.absorbed) && inside(a.spray,b.spray))
            coverage=std::max(coverage,.95f*drag_sample(sprayU+uv.x,centerV+uv.z));
        return coverage;
    }
};

using Section = std::array<PoolVertex,bands>;
struct Segment {
    unsigned index;
    float begin, end;
    unsigned from[bands], to[bands];
};

unsigned fadeColor(unsigned color, float a) {
    if (a>=1) return color;
    unsigned f = unsigned(256.f*clamp(a));
    unsigned rb = ((color & 0x00ff00ffu)*f >> 8) & 0x00ff00ffu;
    unsigned ag = (((color >> 8) & 0x00ff00ffu)*f) & 0xff00ff00u;
    return rb | ag;
}

struct Track {
    void *owner, *top;
    unsigned id, seen, patch, source;
    int part;
    Ground ground;
    float still, supply, wet, travelled, fadeIn, span[2];
    V along;
    V lastSide;
    Section tail;
    bool joined;
    static constexpr unsigned tipLength = 24;
    Segment recent[tipLength];
    unsigned segments;

    void disconnect() {
        patch = 0;
        joined = false;
        still = 0;
    }

    // The mask follows arc length, even when the path curves. Clip UVs
    // with the floor at each side so a wall cuts the trail instead of
    // squeezing every streak and droplet into a narrower strip.
    Section section(Ground g, V side, Floor& floor) const {
        float wave = std::sin(noise(id)*tau+travelled*4.f);
        float available[2], target[2];
        for (int k=0; k<2; ++k) {
            float shrink = .84f+.16f*std::exp(-.80f*travelled);
            target[k] = std::min(.78f,1.42f*span[k]*shrink*(1.f+(k ? .064f : -.064f)*wave +
                .095f*(grain(id+53*k,travelled*2.7f)-.5f)));
            V d = scale(side,k ? 1.f : -1.f);
            auto safe = [&](float r) { return floor.supports(owner,g,add(g.p,scale(d,r))); };
            float lo=0;
            while (lo<target[k]) {
                float hi=std::min(lo+.079f,target[k]);
                if (safe(hi)) { lo=hi; continue; }
                for (int j=0; j<3; ++j) {
                    float mid=(lo+hi)*.5f;
                    if (safe(mid)) lo=mid; else hi=mid;
                }
                break;
            }
            if (joined && lo>0) {
                const auto& edge=k ? tail.back() : tail.front();
                Ground previous={{edge.x,edge.y,edge.z},ground.n};
                previous.p=sub(previous.p,scale(ground.n,lift));
                if (!floor.supports(owner,previous,add(g.p,scale(d,lo)))) lo=0;
            }
            available[k]=lo;
        }
        Section result;
        V c = add(g.p,scale(g.n,lift));
        float saturation = (.84f+.16f*wet)*clamp(wet*7.f);
        float u = (.5f+1023*clamp(travelled*.25f))/dragSize;
        float origin = 128.5f+256*(id%3);
        float lateral = (hash32(id)&1u) ? -116.f : 116.f;
        for (unsigned i=0; i<bands; ++i) {
            float f = float(i)*2/(bands-1)-1;
            float offset = f*available[f>0];
            float v = (origin+lateral*offset/target[f>0])/dragSize;
            float fade = clamp((travelled-.32f*fadeIn)/(fadeIn*(.79f+.23f*noise(id+i*73))));
            fade = fade*fade*(3-2*fade);
            float load = saturation*fade*clamp(7.f*(1.f-std::abs(f)));
            result[i] = pigment(add(c,scale(side,offset)),load,u,v);
        }
        return result;
    }
};
} // namespace

// Sample the rendered bands, so shoes can also pick up blood from the
// smeared portion. Transparent gaps and clipped edges must remain dry.
struct Smear {
    unsigned first;
    V lo, hi;

    void bounds(const Section& a, const Section& b) {
        lo = hi = {a[0].x,a[0].y,a[0].z};
        for (auto v : {a.back(),b.front(),b.back()}) {
            lo = {std::min(lo.x,v.x),std::min(lo.y,v.y),std::min(lo.z,v.z)};
            hi = {std::max(hi.x,v.x),std::max(hi.y,v.y),std::max(hi.z,v.z)};
        }
    }

    bool nearPoint(V p, float r) const {
        return p.x+r>=lo.x && p.x-r<=hi.x && p.z+r>=lo.z && p.z-r<=hi.z &&
               p.y+r>=lo.y && p.y-r<=hi.y;
    }

    float coverage(const Batch& batch, V p, float tolerance) const {
        if (p.x<lo.x || p.x>hi.x || p.z<lo.z || p.z>hi.z ||
            p.y+tolerance+lift<lo.y || p.y-tolerance+lift>hi.y) return 0;
        const auto* v = batch.data()+first;
        float stain = 0;
        for (unsigned i=0; i<stripSize; i+=3) {
            auto a=v[i], b=v[i+1], c=v[i+2];
            float bx=b.x-a.x, bz=b.z-a.z, cx=c.x-a.x, cz=c.z-a.z;
            float det=bx*cz-bz*cx;
            if (std::abs(det)<1.e-9f) continue;
            float u=((p.x-a.x)*cz-(p.z-a.z)*cx)/det;
            float w=((p.z-a.z)*bx-(p.x-a.x)*bz)/det;
            if (u<0 || w<0 || u+w>1) continue;
            float y=a.y+u*(b.y-a.y)+w*(c.y-a.y);
            if (std::abs(y-lift-p.y)>tolerance) continue;
            float alpha=((1-u-w)*(a.color>>24)+u*(b.color>>24)+w*(c.color>>24))/255.f;
            if (alpha<=stain) continue;
            float x=a.u+u*(b.u-a.u)+w*(c.u-a.u);
            float z=a.v+u*(b.v-a.v)+w*(c.v-a.v);
            stain=std::max(stain,alpha*drag_sample(x,z));
        }
        return stain>.10f ? stain : 0;
    }
};

struct BloodPools::State {
    Batch batch;
    Track tracks[48]{};
    Patch patches[poolLimit]{};
    Smear strips[stripLimit]{};
    unsigned frame = 0, patchCount = 0, stripCount = 0, nextPatch = 0;

    // Storage for both effects lives in one draw list. Reuse bounded slots
    // in place, without rebuilding settled stains as other bodies move.
    unsigned allocate(unsigned count) {
        unsigned index = unsigned(batch.size());
        batch.resize(index+count);
        return index;
    }

    unsigned newPatch() {
        ++patchCount;
        if (patchCount <= poolLimit) {
            patches[patchCount-1].first = allocate(poolSize);
            return patchCount;
        }
        // Avoid evicting a pool still under a body. There are fewer
        // simultaneous floor contacts than persistent stains.
        bool occupied[poolLimit]{};
        for (auto& t : tracks)
            if (t.patch && frame-t.seen <= 1) occupied[t.patch-1] = true;
        unsigned slot = nextPatch;
        for (unsigned i=0; i<poolLimit && occupied[slot]; ++i) slot=(slot+1)%poolLimit;
        nextPatch = (slot+1)%poolLimit;
        for (auto& t : tracks) {
            if (t.patch==slot+1) t.patch = 0;
            if (t.source==slot+1) t.source = 0;
        }
        // A busy frame may defer the first outline of the new pool.
        std::fill_n(batch.data()+patches[slot].first,poolSize,PoolVertex{});
        return slot+1;
    }

    Track& track(const RagdollPoolContact& c) {
        Track* oldest = tracks;
        for (auto& t : tracks) {
            if (t.owner==c.character && t.top==c.top && t.id==c.id) return t;
            if (t.seen < oldest->seen) oldest = &t;
        }
        Track& t = *oldest;
        t = {};
        t.owner = c.character;
        t.top = c.top;
        t.id = c.id;
        t.supply = 1.f;
        t.wet = .45f;
        return t;
    }

    void stroke(Track& t, Ground to, V delta, float length, Floor& floor) {
        if (t.wet < .02f) return;
        Ground start = t.ground;
        float horizontal = std::sqrt(delta.x*delta.x + delta.z*delta.z);
        if (horizontal < .001f) { t.joined = false; return; }
        V side = tangent(start.n,-delta.z/horizontal,delta.x/horizontal);
        side = scale(side,1.f/std::sqrt(dot(side,side)));
        if (dot(t.lastSide,side) < .45f) t.joined = false;
        if (t.joined) {
            // A broad brush cannot rotate around its centre in one sample.
            V mix = add(t.lastSide,scale(sub(side,t.lastSide),std::min(1.f,length*3.2f)));
            side = scale(mix,1.f/std::sqrt(dot(mix,mix)));
        }
        const int steps = int(std::ceil(length/.083f));
        for (int i=1; i<=steps; ++i) {
            Ground g = {add(start.p,scale(delta,float(i)/steps)),to.n};
            if (floor.budget < (t.joined ? 29u : 55u) || !floor.supports(t.owner,t.ground,g.p)) {
                t.joined = false;
                break;
            }
            if (!t.joined) {
                t.travelled = 0;
                t.segments = 0;
                t.fadeIn = .12f;
                t.source = t.patch;
                t.along = scale(delta,1.f/length);
                t.span[0] = t.span[1] = .055f+.14f*t.wet;
                if (t.source) {
                    auto& p = patches[t.source-1];
                    t.span[0] = t.span[1] = .055f;
                    for (auto v : p.outline) {
                        float across = dot(v,side);
                        t.span[across>0] = std::max(t.span[across>0],std::abs(across));
                    }
                    t.fadeIn = std::max(.09f,.93f*p.bound);
                }
                t.tail = t.section(t.ground,side,floor);
            }
            Segment& seg = t.recent[t.segments++ % Track::tipLength];
            seg.begin = t.travelled;
            t.travelled += length/steps;
            t.wet = std::max(0.f,t.wet-length/(3.8f*steps));
            t.supply *= std::exp(-.21f*length/steps);
            Section head = t.section(g,side,floor);
            seg.end = t.travelled;
            seg.index = stripCount;
            for (unsigned j=0; j<bands; ++j) {
                seg.from[j]=t.tail[j].color;
                seg.to[j]=head[j].color;
            }
            auto& strip = strips[stripCount%stripLimit];
            strip.bounds(t.tail,head);
            unsigned& first = strip.first;
            if (stripCount++ < stripLimit) first = allocate(stripSize);
            PoolVertex* dst = batch.data()+first;
            for (unsigned j=1; j<bands; ++j) {
                *dst++=t.tail[j-1]; *dst++=t.tail[j]; *dst++=head[j];
                *dst++=t.tail[j-1]; *dst++=head[j]; *dst++=head[j-1];
            }
            // Feather the moving end over the last few centimetres. Keep
            // the original colors until the advancing stroke uncovers them.
            for (unsigned k=0; k<std::min(Track::tipLength,t.segments); ++k) {
                const Segment& s = t.recent[k];
                if (stripCount-s.index>stripLimit) continue;
                auto end = [&](unsigned j,float at) {
                    // Each streak runs out independently. The widely
                    // separated outer strands break off before the centre.
                    float sidePos = float(j)*2/(bands-1)-1;
                    float split = clamp(at/1.35f);
                    float lag = (.11f*clamp(.65f+3.f*sidePos) + .12f*sidePos*sidePos +
                                 .081f*noise(t.id+j*23u))*split;
                    float u = clamp((t.travelled-at-lag)/(.052f+.095f*noise(t.id+j*71u)));
                    return u*u*(3-2*u);
                };
                PoolVertex* tri = batch.data()+strips[s.index%stripLimit].first;
                for (unsigned j=1; j<bands; ++j,tri+=6) {
                    tri[0].color=tri[3].color=fadeColor(s.from[j-1],end(j-1,s.begin));
                    tri[1].color=fadeColor(s.from[j],end(j,s.begin));
                    tri[2].color=tri[4].color=fadeColor(s.to[j],end(j,s.end));
                    tri[5].color=fadeColor(s.to[j-1],end(j-1,s.end));
                }
            }
            t.tail = head;
            t.lastSide = side;
            t.joined = true;
            t.ground = g;
            if (t.wet < .02f) { t.joined = false; break; }
        }
        if (t.source && t.joined)
            patches[t.source-1].drag(t.along,t.travelled,t.owner,floor,batch);
    }

    void update(Track& t, Ground g, int part, float dt, Floor& floor) {
        if (t.seen == frame) return;
        if (!t.seen || t.seen+1 != frame || t.part != part) {
            // A rolling body can change its supporting capsule. A jump
            // between the pelvis and chest is not a sliding motion.
            if (t.patch) {
                const Ground& old = patches[t.patch-1].g;
                V offset = sub(g.p,old.p);
                if (dot(offset,offset)>.105f*.105f || dot(g.n,old.n)<.995f ||
                    std::abs(dot(offset,old.n)) > .005f) t.patch=0;
            }
            t.part = part;
            t.still = 0;
            t.joined = false;
            t.ground = g;
        }
        t.seen = frame;
        V delta = sub(g.p,t.ground.p);
        float length = std::sqrt(dot(delta,delta));
        // No streak across a teleport, stair, missing frame or new floor.
        if (length > std::min(.82f,.10f+9.f*dt) || dot(t.ground.n,g.n) < .995f ||
            std::abs(dot(delta,t.ground.n)) > .005f) {
            t.disconnect();
            t.ground = g;
            return;
        }
        if (length > .032f) {
            stroke(t,g,delta,length,floor);
            t.still = 0;
            t.ground = g;
            if (t.patch) {
                V offset = sub(g.p,patches[t.patch-1].g.p);
                if (dot(offset,offset) > .105f*.105f) t.patch = 0;
            }
            return;
        }
        t.still += dt;
        if (t.still <= .18f) return;
        if (!t.patch) {
            if (t.supply < .02f) return;
            t.patch = newPatch();
            V incoming{};
            if (t.joined && t.travelled>.13f)
                incoming = {t.lastSide.z,0,-t.lastSide.x};
            patches[t.patch-1].start(t.ground,hash32(t.id+patchCount*131u),t.supply,incoming);
        }
        t.joined = false;
        Patch& p = patches[t.patch-1];
        float age = p.age;
        p.grow(std::min(dt,t.still-.18f),t.owner,floor,batch);
        float elapsed = p.age-age;
        t.wet = std::min(1.f,t.wet+.45f*elapsed);
        // Keep a small amount transferable even after the initial pool
        // stops spreading. Moving the body consumes this reserve as well.
        t.supply *= std::exp(-.15f*elapsed);
    }
};

BloodPools::BloodPools() = default;
BloodPools::~BloodPools() = default;

void BloodPools::advance(float dt, const RagdollPoolContact* contacts, unsigned count, Probe probe) {
    if (!std::isfinite(dt) || dt<=0 || !probe || (!contacts && count)) return;
    if (!state && !count) return;
    if (!state) state = std::make_unique<State>();
    ++state->frame;
    Floor floor{probe,80};
    count = std::min(count,24u);
    for (unsigned i=0; i<count; ++i) {
        const auto& c = contacts[(state->frame+i)%count];
        Ground g{read3(c.center),read3(c.normal)};
        if (!c.character || !c.top || !valid(g.p) || !valid(g.n) || g.n.y < .60f ||
            std::abs(dot(g.n,g.n)-1.f) > .01f) continue;
        state->update(state->track(c),g,c.part,std::min(dt,.25f),floor);
    }
}

void BloodPools::forget(void* owner) {
    if (state) for (auto& t : state->tracks) if (t.owner==owner) t = {};
}
void BloodPools::clear() { state.reset(); }
bool BloodPools::has_pools() const { return state && (state->patchCount || state->stripCount); }
bool BloodPools::nearby(V root, float reach) const {
    if (!state || !valid(root)) return false;
    for (unsigned i=0; i<std::min(state->patchCount,poolLimit); ++i) {
        const auto& p = state->patches[i];
        V d = sub(root,p.g.p);
        float r = std::max(p.bound,p.sprayBound)+reach;
        if (p.bound>0 && dot(d,d)<=r*r) return true;
    }
    for (unsigned i=0; i<std::min(state->stripCount,stripLimit); ++i)
        if (state->strips[i].nearPoint(root,reach)) return true;
    return false;
}
float BloodPools::coverage(V sole, float planeTolerance) const {
    if (!state || !valid(sole)) return 0;
    float result = 0;
    for (unsigned i=0; i<std::min(state->patchCount,poolLimit) && result<1; ++i)
        result = std::max(result,state->patches[i].coverage(sole,planeTolerance));
    for (unsigned i=0; i<std::min(state->stripCount,stripLimit) && result<1; ++i)
        result = std::max(result,state->strips[i].coverage(state->batch,sole,planeTolerance));
    return result;
}
const std::vector<PoolVertex>& BloodPools::vertices() const {
    static const Batch empty;
    return state ? state->batch : empty;
}
} // namespace wounds
