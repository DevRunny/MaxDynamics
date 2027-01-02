// A soft contact and optional cast shadow per capsule. All positions are
// level-relative. Neither the decals nor the floor keep any shadow history.
#ifndef MAXDYNAMICS_BODY_SHADOW_H
#define MAXDYNAMICS_BODY_SHADOW_H

#include "body_render.h"
#include "body_mesh.h"
#include "ragdoll.h"
#include <algorithm>
#include <cmath>

namespace wounds::shadow {

constexpr int models = 24;
constexpr int capacity = 2 * models * (RAGDOLL_PARTS + 1);

inline V add(V a, V b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline V scale(V v, float s) { return {v.x*s,v.y*s,v.z*s}; }
inline float dot(V a, V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline V cross(V a, V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }

inline unsigned opacity(float strength, float gap) {
    // Narrow, dark contacts become diffuse as a limb rises. Both ends
    // have independent clearance so a planted elbow can support a raised hand.
    const float h = std::clamp(gap / .70f, 0.f, 1.f);
    const float falloff = (1.f-h*h*(3.f-2.f*h)) / (1.f+3.5f*h);
    return unsigned(strength*falloff+.5f) << 24;
}

inline bool quad(const RagdollShadowContact& c, PoolVertex* out) {
    const V n{c.normal[0],c.normal[1],c.normal[2]};
    const V a{c.a[0],c.a[1],c.a[2]}, b{c.b[0],c.b[1],c.b[2]};
    if (!(n.y > .45f && std::abs(dot(n,n)-1.f) < .02f && c.radius > 0 && c.radius < .5f) ||
        !std::isfinite(dot(a,a)+dot(b,b)) || !std::isfinite(c.gapA) || !std::isfinite(c.gapB))
        return false;
    // Split the original density between the base and the displaced lobe.
    // Straight overhead they overlap almost exactly.
    const float density = c.part == kTorso || c.part == kPelvis ? 104.f : c.part == kHead ? 110.f : 90.f;
    const float strength = density * (c.cast < 0 ? .46f : c.cast > 0 ? .68f : 1.f);
    const unsigned left = opacity(strength,c.gapA), right = opacity(strength,c.gapB);
    if (!(left | right)) return false;

    // Use a stable tangent for point contacts, including head and upright limbs.
    V axis = add(b,scale(a,-1.f));
    axis = add(axis,scale(n,-dot(n,axis)));
    if (dot(axis,axis)<.000001f) axis = {n.y,-n.x,0.f};
    axis = scale(axis,1.f/std::sqrt(dot(axis,axis)));
    const V side = cross(n,axis);
    const V lift = scale(n,.002f);
    const float base = 1.65f*c.radius + .036f;
    const float wa = base + .23f*std::clamp(c.gapA,0.f,.70f);
    const float wb = base + .23f*std::clamp(c.gapB,0.f,.70f);
    const V first = add(add(a,lift),scale(axis,-wa*.93f));
    const V last = add(add(b,lift),scale(axis,wb*.93f));
    auto corner = [](V p, unsigned alpha, float u, float v) {
        return PoolVertex{p.x,p.y,p.z,alpha,u,v};
    };
    out[0] = corner(add(first,scale(side,-wa)),left,0,0);
    out[1] = corner(add(last, scale(side,-wb)),right,1,0);
    out[2] = corner(add(first,scale(side,wa)),left,0,1);
    out[3] = out[2];
    out[4] = out[1];
    out[5] = corner(add(last,scale(side,wb)),right,1,1);
    return true;
}
} // namespace wounds::shadow
#endif
