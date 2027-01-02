#include "body_pool.h"
#include "body_pigment.h"
#include "body_drag.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace wounds;
using Batch = std::vector<PoolVertex>;
void check(bool pass, int line) {
    if (!pass) {
        std::fprintf(stderr,"body_pool_test failed at line %d\n",line);
        std::exit(1);
    }
}
#define CHECK(c) check(!!(c),__LINE__)

int calls;
bool gap;
float slope, edge = 1000, wall = 1000;
RagdollPoolContact contact(unsigned id = 1) {
    float ny = 1.f/std::sqrt(1+slope*slope);
    return {&calls,&edge,{0,0,0},{slope*ny,ny,0},id};
}

int support(void* owner, const float* p, float depth, const float* center, float* hit, float* n) {
    CHECK(owner && center && ++calls<=80);
    if (gap && p[0]>.46f && p[0]<.55f) return 0;
    if (p[0] > edge || (center[2] <= wall && p[2] > wall)) return 0;
    float height = -slope*p[0];
    if (p[1] < height || p[1]-depth > height) return 0;
    hit[0]=p[0]; hit[1]=height; hit[2]=p[2];
    auto c=contact();
    std::memcpy(n,c.normal,sizeof c.normal);
    return 1;
}

void tick(BloodPools& b, const RagdollPoolContact& c, int frames = 1, int fps = 60) {
    for (int i=0; i<frames; ++i) {
        calls=0;
        b.advance(1.f/fps,&c,1,support);
    }
}
float radius(const Batch& batch, size_t start = 0, float x = 0) {
    float r=0;
    for (size_t i=start; i<batch.size(); ++i) {
        auto& v=batch[i];
        if (v.u<.25f) r=std::max(r,std::hypot(v.x-x,v.z)); // exclude the fixed splash ring
    }
    return r;
}
bool prefix(const Batch& a, const Batch& b) {
    return a.size()<=b.size() && !std::memcmp(a.data(),b.data(),a.size()*sizeof(a[0]));
}
void growth() {
    float half=0;
    auto c=contact();
    for (int fps : {25,30,60,144}) {
        BloodPools b;
        tick(b,c,fps/10,fps);
        CHECK(b.vertices().empty());
        tick(b,c,fps-fps/10,fps);
        Batch young=b.vertices();
        CHECK(!young.empty() && young.size()%3==0);
        auto r=radius(young);
        CHECK(r>.13f && r<.34f);
        b.advance(0,&c,1,support);
        b.advance(NAN,&c,1,support);
        CHECK(prefix(young,b.vertices()));
        tick(b,c,3*fps,fps);
        float mid=radius(b.vertices());
        CHECK(mid>r && (!half || std::abs(mid-half)<.01f));
        half=mid;
        tick(b,c,6*fps,fps);
        auto mature=b.vertices();
        CHECK(radius(mature)>mid && mature.size()==young.size());
        float inner=100;
        for (auto v : mature) {
            unsigned a=v.color>>24;
            CHECK(std::abs(v.y-.0015f)<1.e-6f && ((v.color>>16)&255)<=a);
            if (!a) inner=std::min(inner,std::hypot(v.x,v.z));
        }
        CHECK(inner>.79f*radius(mature));
        c.center[0]=.015f;
        tick(b,c,2*fps,fps);
        c.center[0]=0;
        CHECK(!calls && b.vertices().size()==mature.size() && prefix(mature,b.vertices()));
        b.clear();
        CHECK(b.vertices().empty());
    }
}

void spreading() {
    BloodPools b;
    auto c=contact();
    tick(b,c,600);
    auto old=b.vertices();
    for(int i=1; i<=60; ++i) {
        c.center[0]=i/50.f;
        tick(b,c);
    }
    size_t trail=b.vertices().size();
    CHECK(trail>old.size() && !prefix(old,b.vertices()));
    float back=0,front=0;
    for (size_t i=0; i<old.size(); ++i) {
        if (b.vertices()[i].u>=.25f) continue;
        back=std::min(back,b.vertices()[i].x);
        front=std::max(front,b.vertices()[i].x);
    }
    // Both halves of the original pool move, even before a second pool
    // has formed. The pulled front and the remaining core are still wet.
    CHECK(front > radius(old)*1.12f && -back < radius(old)*.90f);
    CHECK(b.coverage({0,0,0})>.8f && b.coverage({front*.60f,0,0})>.6f);
    unsigned visible=0, faint=0;
    float left=0, right=0;
    for (size_t i=old.size(); i<trail; ++i) {
        auto v=b.vertices()[i];
        if (v.x<.6f || v.x>1.f) continue;
        left=std::min(left,v.z);
        right=std::max(right,v.z);
        float opacity=(v.color>>24)*drag_sample(v.u,v.v);
        if (opacity>95) ++visible;
        if (opacity>0 && opacity<40) ++faint;
    }
    CHECK(visible && faint && left<-.20f && right>.20f);
    // The two tracks of the smear are wet away from the pool centre.
    bool upper=false,lower=false;
    for (int i=-32; i<=32; ++i) {
        float z=i*.01f;
        if (b.coverage({.83f,0,z})>.25f) {
            upper|=z>.035f;
            lower|=z<-.035f;
        }
    }
    CHECK(upper && lower && b.nearby({.83f,0,0},.05f));
    CHECK(!b.coverage({.83f,0,1}) && !b.coverage({.83f,.31f,-.1f}));
    auto afterDrag=b.vertices();
    tick(b,c,300);
    CHECK(b.vertices().size()==trail+old.size() && prefix(afterDrag,b.vertices()));
    float r=radius(b.vertices(),trail,c.center[0]);
    CHECK(r>.1f && r<radius(old));
    b.forget(c.character);
    size_t total=b.vertices().size();
    c.center[0]+=.09f;
    tick(b,c);
    CHECK(b.vertices().size()==total);
}

void maskAndPalette() {
    CHECK(drag_sample(0,0)==1);
    CHECK(!drag_sample(10.5f/dragSize,2.5f/dragSize));
    const auto* pixels=drag_pixels();
    for (unsigned k=0; k<3; ++k) {
        unsigned ink=0, clear=0, fine=0;
        for (int x=160; x<710; ++x) {
            for (int y=14; y<243; ++y) {
                unsigned value=pixels[(k*256+y)*dragSize+x];
                ink+=value>150;
                clear+=value==0;
                fine+=value>100 && std::abs(y-128)>75;
            }
        }
        CHECK(ink>6000 && clear>50000 && fine>80);
    }
    // Pixel at the dense part of a pool on the same neutrally lit
    // surface as the puncture. Dark corners should stay dark.
    auto pigment=floor_blood(1);
    auto lit=[&](unsigned channel) {
        return (192*(255-(pigment>>24)+((pigment>>channel)&255))+127)/255;
    };
    CHECK(lit(16)>=86 && lit(16)<=103 && lit(8)>=28 && lit(8)<=38 && lit(0)>=32 && lit(0)<=42);
    CHECK(floor_blood(0)==0);
    for (unsigned shift : {0,8,16,24})
        CHECK(std::abs(int(floor_blood(.5f)>>shift&255)*2-int(pigment>>shift&255))<=1);

    // Check the *drawn* opacity at the interior of many triangles.
    // The alpha on the carrier alone would incorrectly wet a shoe in a gap.
    for (unsigned id : {3,4,5}) {
        BloodPools b;
        auto c=contact(id);
        tick(b,c,600);
        auto pool=b.vertices().size();
        for (int i=1; i<=80; ++i) {
            c.center[0]=i*.04f;
            tick(b,c);
        }
        const auto& v=b.vertices();
        int wet=0, dry=0;
        for (size_t j=pool; j<v.size(); j+=3) {
            auto a=v[j], d=v[j+1], e=v[j+2];
            V p={(a.x+d.x+e.x)/3,0,(a.z+d.z+e.z)/3};
            if (p.x<.96f || p.x>2.65f || std::abs(p.z)>.33f) continue;
            float alpha=((a.color>>24)+(d.color>>24)+(e.color>>24))/765.f;
            float sample=drag_sample((a.u+d.u+e.u)/3,(a.v+d.v+e.v)/3);
            float contactInk=b.coverage(p);
            if (alpha>.5f && sample==0) {
                CHECK(!contactInk);
                ++dry;
            }
            if (alpha*sample>.35f) {
                CHECK(std::abs(contactInk-alpha*sample)<.002f);
                ++wet;
            }
        }
        CHECK(wet>50 && dry>25);
        auto before=v.size();
        tick(b,c,240);
        CHECK(v.size()==before+pool && b.coverage({3.20f,0,0})>.9f);
    }
}

// The last pair of triangles in each 5-triangle sector carries the
// splashes. A changing inner cutout must never rescale the UV field.
void anchoredSplashes() {
    for (int fps : {25,60,144}) {
        slope=fps==60 ? .43f : 0;
        BloodPools b;
        auto c=contact(unsigned(fps));
        tick(b,c,fps,fps);
        Batch first=b.vertices();
        CHECK(!first.empty() && first.size()%15==0);
        auto verify=[&] {
            auto& now=b.vertices();
            for (size_t j=0; j<first.size(); j+=15) {
                for (int index : {11,13,14}) {
                    auto a=first[j+index], d=now[j+index];
                    CHECK(!std::memcmp(&a,&d,sizeof(a)));
                }
                for (int index : {9,10}) {
                    auto outer=first[j+(index==9 ? 14 : 11)];
                    auto v=now[j+index];
                    auto core=first[j];
                    float wx=outer.x-core.x, wz=outer.z-core.z;
                    float g=(wx*(v.x-core.x)+wz*(v.z-core.z))/(wx*wx+wz*wz);
                    float u=std::floor(outer.u*4)*.25f+128.5f/dragSize;
                    float z=896.5f/dragSize;
                    CHECK(g>=0 && g<=1.00001f);
                    CHECK(std::abs(v.u-(u+g*(outer.u-u)))<.000002f);
                    CHECK(std::abs(v.v-(z+g*(outer.v-z)))<.000002f);
                }
            }
        };
        // Keep a grid of floor samples outside the final wet front, and
        // samples in the band that the pool has yet to reach.
        std::vector<V> drops;
        for (int i=-75; i<=75; ++i) {
            for (int j=-75; j<=75; ++j) {
                V p={i*.01f,-i*.01f*slope,j*.01f};
                float ink=b.coverage(p);
                if (ink>.32f && ink<.83f && p.x*p.x+p.z*p.z>.24f*.24f) drops.push_back(p);
            }
        }
        CHECK(drops.size()>20);
        for (int j=0; j<9; ++j) {
            tick(b,c,fps,fps);
            verify();
        }
        int absorbed=0, exposed=0;
        for (auto p:drops) {
            float ink=b.coverage(p);
            absorbed+=ink>.90f;
            exposed+=ink>.30f && ink<.85f;
        }
        CHECK(absorbed>5 && exposed>5);
        for (int i=1; i<=12; ++i) {
            c.center[0]=i*.04f;
            c.center[1]=-c.center[0]*slope;
            tick(b,c,1,fps);
            verify();
        }
    }
    slope=0;
}

void boundaries() {
    BloodPools b;
    slope=.45f;
    auto c=contact();
    tick(b,c,660);
    float minX=0,maxX=0;
    for (auto v : b.vertices()) {
        CHECK(std::abs(v.y+slope*v.x-.0015f/c.normal[1])<.0001f);
        minX=std::min(minX,v.x); maxX=std::max(maxX,v.x);
    }
    CHECK(maxX > -1.3f*minX);
    slope=0;
    edge=.105f; wall=.16f;
    b.clear(); c=contact();
    tick(b,c,610);
    for (auto v : b.vertices()) CHECK(v.x<=edge+.0001f && v.z<=wall+.0001f);
    CHECK(radius(b.vertices())>.28f);
    c.center[2]=.34f;
    tick(b,c,1,25);
    for (auto v : b.vertices()) CHECK(v.x<=edge+.0001f && v.z<=wall+.0001f);
    wall=edge=1000;
    // The pulled edge must stop at a narrow missing section even if
    // the ground resumes behind it.
    gap=true;
    b.clear(); c=contact();
    tick(b,c,600);
    for (int i=0; i<8; ++i) {
        c.center[0]+=.04f;
        tick(b,c);
    }
    CHECK(!b.coverage({.50f,0,0}));
    gap=false;
}

void breaks() {
    BloodPools b;
    auto c=contact();
    tick(b,c,30);
    auto n=b.vertices().size();
    b.advance(.02f,nullptr,0,support);
    tick(b,c,30);
    CHECK(b.vertices().size()==n);
    ++c.part;
    c.center[0]=.25f;
    tick(b,c,1,25);
    CHECK(b.vertices().size()==n);
    b.advance(.02f,nullptr,0,support);
    c.center[0]+=.1f;
    tick(b,c);
    c.center[0]+=2.f;
    tick(b,c);
    c.center[1]+=.06f;
    c.center[0]+=.1f;
    tick(b,c);
    ++c.id;
    c.center[0]+=.1f;
    tick(b,c);
    c.normal[1]=0;
    tick(b,c,50);
    CHECK(b.vertices().size()==n);
    b.clear();
    auto invalid=contact();
    invalid.center[2]=NAN;
    tick(b,invalid,100);
    CHECK(b.vertices().empty());
}

void limits() {
    BloodPools b;
    RagdollPoolContact many[24];
    for (unsigned i=0; i<24; ++i) {
        many[i]=contact(100+i);
        many[i].center[2]=2.f*i;
    }
    for (int i=0; i<150; ++i) {
        calls=0;
        b.advance(1.f/60,many,24,support);
    }
    for (auto c : many) {
        bool seen=false;
        for (auto v : b.vertices())
            if ((v.color>>24)>128 && std::abs(v.z-c.center[2])<.01f) seen=true;
        CHECK(seen);
    }
    size_t max=0;
    for (unsigned i=1; i<180; ++i) {
        auto c=contact(i+200);
        tick(b,c,30);
        for (int j=0; j<16; ++j) {
            c.center[0]+=.06f;
            tick(b,c);
        }
        if (i==90) max=b.vertices().size();
        if (i>90) CHECK(max==b.vertices().size());
    }
    CHECK(max && max<=49680);
    for (int fps : {25,60,144}) {
        b.clear();
        for (int j=0; j<fps*3; ++j) {
            calls=0;
            for (auto& c:many) c.center[0]=1.05f*j/fps;
            b.advance(1.f/fps,many,24,support);
            CHECK(b.vertices().size()<=49680);
        }
        CHECK(!b.vertices().empty());
        for (int j=0; j<fps*14; ++j) {
            calls=0;
            b.advance(1.f/fps,many,24,support);
        }
        CHECK(!calls);
    }
}
}
int main() {
    maskAndPalette();
    growth();
    anchoredSplashes();
    spreading();
    boundaries();
    breaks();
    limits();
    std::puts("Wounds: fixed splashes, absorption, shared blood tone, masked drag, dry gaps, floor pools, slopes, boundaries and 24-body load OK");
}
