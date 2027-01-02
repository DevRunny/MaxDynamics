#include "step_floor.h"
#include "ragdoll.h"
extern "C" {
#include "game.h"
}
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace wounds;
void check(bool pass, int line) {
    if (!pass) {
        std::fprintf(stderr,"step_floor_test failed at line %d\n",line);
        std::exit(1);
    }
}
#define CHECK(c) check(!!(c),__LINE__)

int calls;
float overflow;
enum { NoMesh, Floor, Lift, Ledge, Stair, Seam, Ramp } physics;
std::vector<V> scene;
void floor_rect(float y, float x0 = -100, float x1 = 100, float z0 = -100, float z1 = 100) {
    scene.insert(scene.end(),{{x0,y,z0},{x0,y,z1},{x1,y,z1},{x0,y,z0},{x1,y,z1},{x1,y,z0}});
}
float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
bool close(float a, float b) { return std::abs(a-b) < .0001f; }

StepFloor floorCache;
V p, n, r, f;
bool step(V at = {}, V facing = {0,0,1}) {
    return floorCache.project(at,facing,p,n,r,f);
}
void reset() {
    floorCache.clear();
    scene.clear();
    calls = 0;
    overflow = 0;
    physics = NoMesh;
}

void orientation() {
    reset();
    floor_rect(-3.985f);
    CHECK(!step({0,NAN,0}) && !step({},{0,1,0}) && !step({},{INFINITY,0,1}) && !calls);
    CHECK(step({-1,-3.835f,2}));
    CHECK(close(p.x,-1) && close(p.y,-3.985f) && close(p.z,2));
    CHECK(close(n.y,1) && close(f.z,1) && close(r.x,1));
    CHECK(step({-1,-4.135f,2},{2,.1f,0}) && close(r.z,-1) && close(f.x,1));
    CHECK(!step({-1,-3.7f,2}));
    reset();
    floor_rect(0);
    for (auto& v : scene) v.y = v.z*.25f - v.x*.1f;
    CHECK(step({.25f,.19f,.5f},{1,0,2}) && close(p.y,.1f));
    CHECK(n.x>0 && n.y>.95f && n.z<0 && close(f.z,2*f.x));
    CHECK(close(dot(n,n),1) && close(dot(f,f),1) && close(dot(r,r),1));
    CHECK(close(dot(n,f),0) && close(dot(n,r),0) && close(dot(f,r),0));
}

void edges() {
    reset();
    floor_rect(0,-2,2,-2,0);
    CHECK(step({0,0,-.146f}) && !step({0,0,-.14f}));
    CHECK(step({0,0,-.059f},{1,0,0}) && !step({0,0,-.055f},{1,0,0}));
    CHECK(!step({0,0,-.13f},{1,0,1})); // corner beyond the ledge
    reset();
    floor_rect(0);
    floor_rect(.16f,-2,2,0,2);
    CHECK(!step({0,0,-.1f}) && !step({0,.16f,.1f}));
    CHECK(step({0,0,-.16f}) && step({0,.16f,.16f}) && close(p.y,.16f));
    reset();
    floor_rect(0,-2,2,-2,.05f);
    floor_rect(0,-2,2,.09f,2);
    CHECK(!step()); // center and toe alone would bridge the gap
    reset();
    floor_rect(0,-2,2,-2,.05f);
    floor_rect(.012f,-2,2,.05f,2);
    CHECK(step()); // shallow seam between adjacent room triangles
    reset();
    floor_rect(0,1,-1); // ceiling winding
    scene.insert(scene.end(),{{0,0,0},{0,0,0},{1,0,0},{0,0,0},{0,1,0},{0,1,1}});
    CHECK(!step());
    reset();
    floor_rect(0);
    for (auto& v : scene) v.y = v.x*2.f;
    CHECK(!step());
}

void physics_first() {
    reset();
    // Recorded controller (-3.01 m) and the model floor in the subway.
    V at{-6.77f,-3.01f-.975f,8.99f};
    physics = Floor;
    CHECK(step(at) && close(p.y,-3.985f) && !calls);
    physics = Ramp;
    CHECK(step({.5f,-3.985f,0},{1,0,0}) && close(p.y,-3.935f) &&
          n.x<-.09f && f.y>.09f && close(dot(n,f),0) && !calls);
    // A previous render tile covering the whole area must not be used
    // to bridge an obstruction found by the physical support checks.
    floor_rect(-3.90f);
    physics = NoMesh;
    CHECK(step({0,-3.985f,0}) && close(p.y,-3.90f) && calls==1);
    physics = Floor;
    CHECK(step({0,-3.985f,0}) && close(p.y,-3.985f));
    physics = Lift;
    CHECK(!step({0,-3.985f,0}));
    physics = Ledge;
    CHECK(!step({0,-3.985f,0}));
    physics = Stair;
    CHECK(!step({0,-3.985f,0}) && step({0,-3.825f,.3f}) && close(p.y,-3.825f));
    physics = Seam;
    CHECK(step({0,-3.985f,0}) && calls==1);
}

void cache() {
    reset();
    floor_rect(0);
    CHECK(step() && step({1,0,0}) && calls==1);
    CHECK(step({6,0,0}) && !step({12,0,0}) && calls==2);
    CHECK(step() && calls==2);
    for (int i=0; i<600; ++i) floorCache.begin_frame();
    CHECK(step({12,0,0}) && step() && calls==3);
    // A neighbouring room was not yet attached on the first scan.
    reset();
    floor_rect(0,-2,.5f);
    CHECK(step() && !step({1,0,0}) && calls==1);
    floor_rect(0,.5f,2);
    floorCache.begin_frame();
    CHECK(step({1,0,0}) && calls==2);
    reset();
    CHECK(!step()); // no stale floor after a level change
    floor_rect(0);
    floorCache.begin_frame();
    overflow = 1;
    CHECK(step() && calls==3); // narrow retry
    reset();
    overflow = .01f;
    CHECK(!step() && calls==2);
}
}

extern "C" int ragdoll_step_floor(const float* from, float depth, float* out, float* normal) {
    if (physics == NoMesh || (physics == Ledge && from[2]>.1f)) return 0;
    if (physics == Lift) return -1;
    float slope = physics == Ramp ? .1f : 0.f;
    float y = -3.985f + slope*from[0];
    if (from[2]>.1f) y += physics == Stair ? .16f : physics == Seam ? .012f : 0.f;
    if (y>from[1] || y<from[1]-depth) return 0;
    out[0] = from[0]; out[1] = y; out[2] = from[2];
    normal[1] = 1.f/std::sqrt(1.f+slope*slope);
    normal[0] = -slope*normal[1];
    normal[2] = 0;
    return 1;
}

extern "C" int game_cover_triangles(const float*, float radius, float* out, int capacity) {
    ++calls;
    if (overflow && radius >= overflow) return capacity;
    CHECK(scene.size() < size_t(3*capacity));
    for (auto v : scene) {
        *out++ = v.x;
        *out++ = v.y;
        *out++ = v.z;
    }
    return int(scene.size()/3);
}

int main() {
    orientation();
    edges();
    physics_first();
    cache();
    std::puts("step_floor_test ok");
}
