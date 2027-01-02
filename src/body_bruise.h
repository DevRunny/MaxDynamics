#ifndef MAXDYNAMICS_BODY_BRUISE_H
#define MAXDYNAMICS_BODY_BRUISE_H

#include "body_scorch.h"

namespace wounds {
namespace bruise_art {

// Each patch combines a diffuse halo with two uneven pools under the
// surface. The narrow pipe leaves parallel pressure lines and a paler
// centre. The barrel of the bat leaves a wider, asymmetric contusion.
struct Shape {
    float c, s, length, width, bend;
    float first, second;
};
inline constexpr Shape shapes[] = {
    {.942f, .336f,24, 8,  .28f, -.30f, .47f},
    {.627f,-.779f,22, 9, -.31f, -.47f, .15f},
    {.180f, .984f,25, 7,  .08f, -.12f, .54f},
    {.745f, .667f,23,15, -.25f, -.41f, .29f},
    {.906f,-.423f,25,13,  .39f, -.20f, .55f},
    {.398f,-.917f,21,17, -.16f, -.38f, .12f}
};

inline float patch(float x, float y) {
    float t = scorch_art::sat(1 - x*x - y*y);
    return t*t*(3 - 2*t);
}
// The atlas stores premultiplied channel multipliers. Keep the texture
// and highlights of the skin visible even at the darkest point.
inline unsigned sample(unsigned cell, int x, int y, bool fresh) {
    using namespace scorch_art;
    if (cell >= 6 || x < 2 || x >= 62 || y < 2 || y >= 62) return 0;
    const auto& p = shapes[cell];
    float dx = x - 31.5f, dy = y - 31.5f;
    float edge = sat((30 - std::sqrt(dx*dx+dy*dy))*.25f);
    if (!edge) return 0;
    float tissue = cloud(x,y,7,cell+25), mottling = cloud(x,y,3,cell+39);
    float u = (p.c*dx + p.s*dy + 3*tissue)/p.length;
    float v = (p.c*dy - p.s*dx + 2*mottling)/p.width + p.bend*u*u;
    float stain = patch(u*.91f,v*.77f);
    float firstPool = patch((u-p.first)*1.6f, (v-.22f)*1.3f);
    float secondPool = patch((u-p.second)*1.8f, (v+.26f)*1.5f);
    float pools = firstPool*.7f + secondPool*.55f;
    float bands = cell < 3 ? patch(u, (std::abs(v)-.37f)*2.1f) : patch(u,v);
    float broken = sat(.46f + tissue + .74f*mottling);
    float dark = sat((.42f*bands + pools) * (.78f + broken*.53f));
    float opacity = sat(.29f*stain + .31f*bands + .28f*pools + .24f*stain*(broken-.5f));
    // Break the surface just at the origin of the simulated drop. The
    // short irregular scrape follows the impact, independent of gravity.
    float along = p.c*dx + p.s*dy;
    float across = p.c*dy - p.s*dx + .7f*mottling;
    float graze = patch((along-p.first)*.19f, (across-.08f*along)*.72f);
    graze *= sat(.84f + .33f*grain(x,y,cell+48));
    if (fresh) {
        // Early redness follows the pressure bands. A dark scrape and
        // soft red halo share the older contusion's axis and silhouette.
        float inner = patch(u*1.22f,v*1.19f);
        float pressure = sat(.52f*inner + .25f*bands + .46f*pools + .12f*(broken-.5f));
        float coverage = sat(.48f*stain + .26f*bands + .19f*pools +
                             .23f*inner + .16f*stain*(broken-.5f));
        return pack(edge*mix(.82f*coverage,.88f,graze),
                    mix(mix(229,161,pressure),119,graze),
                    mix(mix(50,16,pressure),10,graze),
                    mix(mix(49,27,pressure),19,graze));
    }
    return pack(edge*mix(opacity,.91f,graze), mix(mix(178,69,dark),96,graze),
                mix(mix(71,35,dark),12,graze), mix(mix(96,118,dark),25,graze));
}
} // namespace bruise_art

inline unsigned bruise_pixel(unsigned cell, int x, int y) {
    if (cell < 6) return bruise_art::sample(cell,x,y,false);
    if (cell >= 12 || x < 1 || x >= 31 || y < 1 || y >= 31) return 0;
    // Average premultiplied samples, keeping the pressure bands and
    // graze in the same place at both sizes. One blank texel per edge.
    unsigned samples[4];
    for (int i = 0; i < 4; ++i)
        samples[i] = bruise_art::sample(cell-6,x*2+i%2,y*2+i/2,true);
    unsigned pixel = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        unsigned sum = 0;
        for (auto s : samples) sum += (s >> shift) & 255;
        pixel |= ((sum+2)/4) << shift;
    }
    return pixel;
}
} // namespace wounds
#endif
