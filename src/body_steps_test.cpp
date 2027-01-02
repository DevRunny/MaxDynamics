#include "body_steps.h"
#include "body_sole.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace wounds;
void check(bool pass, int line) {
    if (!pass) {
        std::fprintf(stderr,"body_steps_test failed at line %d\n",line);
        std::exit(1);
    }
}
#define CHECK(c) check(!!(c),__LINE__)

int player, npc, top, calls;
float limit = 100, slope = 0;
V along{1,0,0};
int floor_cast(void*, const float* from, float, const float*, float* p, float* n) {
    if (from[0]>limit) return 0;
    p[0]=from[0]; p[1]=slope*p[0]; p[2]=from[2];
    n[1]=1.f/std::sqrt(1+slope*slope); n[0]=-slope*n[1]; n[2]=0;
    return 1;
}
void pool(BloodPools& pools, int frames = 300) {
    float ny = 1.f/std::sqrt(1+slope*slope);
    RagdollPoolContact c={&calls,&top,{0,0,0},{-slope*ny,ny,0},1,0};
    for (int i=0; i<frames; ++i) pools.advance(1.f/30,&c,1,floor_cast);
}
unsigned opacity(const Footprints& prints, unsigned index) {
    const auto& batch=prints.vertices();
    CHECK(batch.size()>=(index+1)*soleVertices);
    unsigned sum=0;
    for (unsigned i=0;i<soleVertices;++i) {
        auto v=batch[index*soleVertices+i];
        unsigned a=v.color>>24;
        CHECK(((v.color>>16)&255)<=a && ((v.color>>8)&255)<=a && (v.color&255)<=a);
        sum+=a;
    }
    return sum;
}

void gait(int fps) {
    BloodPools pools;
    pool(pools);
    Footprints prints;
    float x[2]={.21f,-.21f}, dt=1.f/fps;
    unsigned previous=~0u;
    auto tick=[&](int side, float t) {
        for(int left=0;left<2;++left) {
            float u = left==side ? t : 0;
            float y = .14f*std::sin(u*3.14159265f);
            V pos{x[left]+.84f*u*u*(3-2*u),y,left ? .10f:-.10f};
            prints.pose(&player,1,&top,left!=0,pos,along,y);
        }
        prints.advance(dt,pools);
    };
    for(int i=0;i<fps;++i) tick(-1,0);
    CHECK(prints.wet(&player,1) && prints.vertices().empty());
    for(unsigned stride=0;stride<12;++stride) {
        int side=(stride+1)%2;
        for(int i=1;i<=int(.30f*fps);++i) tick(side,std::min(i*dt/.24f,1.f));
        x[side]+=.84f;
        CHECK(prints.vertices().size()==std::min(stride+1,8u)*soleVertices);
        if(stride>=8) continue;
        unsigned a=opacity(prints,stride);
        CHECK(a>0 && a<previous);
        previous=a;
        for(unsigned j=0;j<soleVertices;++j) {
            auto v=prints.vertices()[stride*soleVertices+j];
            CHECK(std::abs(v.x-.63f-.42f*stride)<.22f && std::abs(v.y-.0015f)<.0001f);
            CHECK(std::abs(v.z-(side?.1f:-.1f))<.06f);
        }
    }
    CHECK(!prints.wet(&player,1));
    std::printf("Footprints: alternating walk at %d FPS, 8 progressively fainter prints OK\n",fps);
}

void separate_shoes() {
    BloodPools pools;
    pool(pools);
    Footprints prints;
    auto step=[&](void* who, unsigned id, bool left, float x, bool cue=false) {
        for(float h : {.14f,0.f}) {
            prints.pose(who,id,&top,left,{x,h,0},along,h,cue);
            prints.advance(.16f,pools);
        }
    };
    step(&player,1,true,0);
    step(&npc,2,false,1);
    step(&player,1,false,1);
    CHECK(prints.vertices().empty() && prints.wet(&player,1) && !prints.wet(&npc,2));
    step(&player,1,true,1);
    CHECK(prints.vertices().size()==soleVertices);
    for(int i=0;i<150;++i) {
        prints.pose(&player,1,&top,true,{1,0,0},along,.01f,true);
        prints.advance(.01f,pools);
    }
    CHECK(prints.vertices().size()==soleVertices);
    step(&player,1,true,1.7f,true);
    CHECK(opacity(prints,1)<opacity(prints,0));
    step(&player,1,true,0);
    step(&player,1,true,-.8f);
    CHECK(opacity(prints,2)>opacity(prints,1));
    step(&npc,2,false,0);
    step(&npc,2,false,.95f);
    CHECK(prints.vertices().size()==4*soleVertices);
    prints.forget(&npc);
    CHECK(!prints.wet(&npc,2) && prints.wet(&player,1));
    step(&player,3,true,-1.45f);
    CHECK(!prints.wet(&player,3) && prints.vertices().size()==4*soleVertices);
    step(&player,3,false,0);
    prints.pose(&player,3,&top,false,{1,0,0},along,0,true);
    prints.advance(0,pools);
    prints.advance(.1f,pools);
    CHECK(prints.vertices().size()==4*soleVertices);
    step(&player,3,false,9);
    CHECK(!prints.wet(&player,3) && prints.vertices().size()==4*soleVertices);
    prints.clear();
    CHECK(prints.vertices().empty());
}

void contact() {
    BloodPools pools;
    Footprints prints;
    limit=.08f;
    pool(pools);
    CHECK(pools.coverage({0,0,0})>.95f && !pools.coverage({.09f,0,0}));
    CHECK(!pools.coverage({0,.12f,0}) && !pools.nearby({10,0,0}));
    limit=100;
    prints.pose(&player,5,&top,false,{0,.17f,0},along,.17f,true);
    prints.advance(.02f,pools);
    CHECK(!prints.wet(&player,5));
    prints.pose(&player,5,&top,false,{.23f,0,0},along,0);
    prints.advance(.02f,pools);
    CHECK(!prints.wet(&player,5));
    prints.clear();
    pools.clear();
    pool(pools,8);
    CHECK(!pools.coverage({.25f,0,0}));
    for (int frame=0;frame<300;++frame) {
        pool(pools,1);
        prints.pose(&player,5,&top,false,{.24f,0,0},along,0);
        prints.advance(1.f/30,pools);
    }
    CHECK(prints.wet(&player,5) && prints.vertices().empty());
    prints.advance(.2f,pools);
    prints.pose(&player,5,&top,false,{.9f,0,0},along,.05f,true);
    prints.advance(.04f,pools);
    CHECK(prints.vertices().size()==soleVertices);
}

void bounds() {
    Footprints prints;
    BloodPools pools;
    slope=.18f;
    pool(pools);
    for (unsigned id=1; id<128; ++id) {
        prints.pose(&player,id,&top,false,{0,0,0},along,0);
        prints.advance(.16f,pools);
        prints.pose(&player,id,&top,false,{1,slope,0},along,0,true);
        prints.advance(.16f,pools);
        CHECK(prints.vertices().size()==std::min(96u,id)*soleVertices);
    }
    for (auto v:prints.vertices())
        CHECK(std::abs(v.y-slope*v.x-.0015f*std::sqrt(1.f+slope*slope))<.0001f);
    slope=0;
}

void low_stride() {
    // A boot landing on a dry edge can slide into blood before it lifts.
    // No collision mesh is required until the next dry impression.
    Footprints prints;
    BloodPools pools;
    pool(pools);
    calls=0;
    auto tick=[&](float x,float h,bool hint=false) {
        prints.pose(&npc,19,&top,false,{x,h,0},along,h,hint);
        prints.advance(.02f,pools);
    };
    tick(-.625f,0);
    CHECK(!prints.wet(&npc,19));
    for (int i=0;i<18;++i) tick(-.60f+i*.022f,0);
    CHECK(!calls && prints.wet(&npc,19));
    for (int i=0;i<35;++i) tick(-.21f+i*.033f,.051f*std::sin(i*3.14159265f/34));
    CHECK(prints.stats().marks==1 && prints.vertices().size()==soleVertices);
    for(int i=0;i<18;++i) tick(.912f,0);
    CHECK(prints.stats().marks==1);
    tick(1.11f,.108f,true);
    CHECK(prints.stats().marks==1);
    tick(1.19f,.06f);
    CHECK(prints.stats().marks==2);
}
}

extern "C" int ragdoll_step_floor(const float*,float,float*,float*) { return 0; }
extern "C" int game_cover_triangles(const float*,float,float* out,int capacity) {
    CHECK(capacity>=2);
    ++calls;
    const float ground[] = {-40,0,-40,-40,0,40,40,0,40, -40,0,-40,40,0,40,40,0,-40};
    std::memcpy(out,ground,sizeof ground);
    for(int i=0;i<18;i+=3) out[i+1]=slope*out[i];
    return 2;
}

int main() {
    for(int fps : {25,30,60,144,170}) gait(fps);
    low_stride();
    separate_shoes();
    contact();
    bounds();
    std::puts("Footprints: independent shoes, rewetting, stationary blood, native cue, pause, slope and limits OK");
}
