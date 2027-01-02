#ifndef MAXDYNAMICS_BODY_SCORCH_H
#define MAXDYNAMICS_BODY_SCORCH_H

#include <cmath>

namespace wounds {
namespace scorch_art {

// Original stencils in a 128-square cell. All shading is reflectance, so
// the warm edge of burnt cloth never adds light to a dark room.
inline float sat(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline float mix(float a, float b, float t) { return a + (b-a)*t; }
inline unsigned pack(float a, float r, float g, float b) {
    unsigned alpha = unsigned(255 * sat(a) + .5f);
    auto channel = [alpha](float v) { return unsigned(alpha * sat(v/255) + .5f); };
    return (alpha<<24) | (channel(r)<<16) | (channel(g)<<8) | channel(b);
}

// Coarse patches of soot plus finer flakes, fixed to the stencil rather
// than the screen. Only sampled during device texture creation.
inline float grain(int x, int y, unsigned cell) {
    unsigned n = unsigned(x)*2246822519u + unsigned(y)*3266489917u + (cell+1)*2654435761u;
    n = (n ^ (n >> 15)) * 0x7feb352du;
    n ^= n >> 16;
    return float(n >> 24) / 255.f;
}
inline float cloud(int x, int y, int grid, unsigned cell) {
    int i = x / grid, j = y / grid;
    float u = float(x % grid) / grid, v = float(y % grid) / grid;
    return mix(mix(grain(i,j,cell), grain(i+1,j,cell), u),
               mix(grain(i,j+1,cell), grain(i+1,j+1,cell), u), v) - .5f;
}

// A tapered brush stroke from the base to the tip. Use broad strokes
// for the upward tongues of heat and narrow ones for the fragment cuts.
struct Stroke { float x, y, dx, dy, radius; };
inline float stroke(const Stroke& s, float u, float v) {
    float x = u - s.x, y = v - s.y;
    float t = sat((x*s.dx + y*s.dy) / (s.dx*s.dx + s.dy*s.dy));
    x -= t*s.dx;
    y -= t*s.dy;
    return 1 - std::sqrt(x*x+y*y) / (s.radius * (1 - .78f*t));
}
inline constexpr Stroke heat[][5] = {
    {{-17,12, -9,-31,17}, { 0, 6, 12,-49,21}, {20,12,  1,-18,12},
     { -8,28, 16, -3,12}, {-4,-24,-2,-23, 7}},
    {{-20, 1,  6,-39,14}, {-8,13, 30,-31,22}, {19, 7, 17,-31,10},
     {-23,19,-12, -5, 9}, { 8,25, 16,  8,13}},
    {{ 12,16,  8,-45,20}, { 1,-2,-21,-32,19}, {-19,8,-14,-13,15},
     { -7,24, -4, 17,10}, {21,-21, 13,-12, 7}}
};
inline constexpr Stroke cuts[][7] = {
    {{ -3, 2, 10,-12,5}, {  6,-8, 10, -5,2}, {-13,15, -3,  8,3},
     {-21,-9, -8, -2,2}, { 20,11,  3,  2,2}, {  1,26, -2,  5,1.5f}, { 22,-26, 2,-3,2}},
    {{  2,-1, 13,  3,4}, { -9,-6,-10, -6,3}, { -3, 9, -2, 10,2},
     { 17,15,  4,  7,3}, {  9,-17, 1, -3,2}, {-24, 9,-11,  5,1}, {-13,-24,-4,-2,2}},
    {{ -6,-7, -1,-11,3}, {  1, 4, -4,-10,5}, {  6,13,  1, 10,2},
     { 18,-4,  4, -5,2}, {-14, 8, -3,  6,3}, { 11,-24, 6, -6,1.5f}, {-26, -5,-3,-5,2}}
};

} // namespace scorch_art

// A soft stain for successive, expanding impressions. Keep the centre
// transparent so the original hole survives all four layers. The outer
// fibres are fixed to the stencil rather than sampled anew each step.
inline unsigned soak_pixel(int x, int y) {
    using namespace scorch_art;
    if (x < 2 || x >= 62 || y < 2 || y >= 62) return 0;
    float u = x - 31.5f, v = y - 31.5f;
    float d = std::sqrt(u*u + v*v);
    if (d <= 5 || d >= 30) return 0;
    float folds = cloud(x,y,8,32), fibres = cloud(x,y,3,33);
    float spread = 25 + folds*8 + fibres*4;
    float inner = sat((d - 5) / 7);
    float outer = sat((spread - d) / 12) * sat((30 - d) / 3);
    float wash = inner*inner*(3 - 2*inner) * outer*outer*(3 - 2*outer);
    float strength = .27f + .11f*folds + .065f*fibres;
    return pack(wash*strength, 72 + folds*16, 10, 15);
}

inline unsigned scorch_pixel(unsigned cell, int x, int y, bool richer = false, bool stronger = false) {
    using namespace scorch_art;
    if (cell >= 6 || x < 2 || x >= 126 || y < 2 || y >= 126) return 0;
    float u = x - 63.5f, v = y - 63.5f;
    float d = std::sqrt(u*u + v*v);
    if (d >= 61) return 0;
    float coarse = cloud(x,y,13,cell), fine = cloud(x,y,4,cell+7);
    float folds = cloud(x,y,8,cell+19);
    float speck = grain(x,y,cell+13) - .5f;
    float texture = coarse*.58f + fine*.42f + speck*.25f;
    float fade = sat((61-d) / 10);
    if (cell < 3) {
        float field = stronger ? .94f - d/39 + folds*.54f : .91f - d/33 + folds*.64f;
        for (auto& tongue : heat[cell]) {
            float t = stroke(tongue, u + 12*coarse + 7*fine, v + 10*folds + 5*speck);
            if (t > field) field = t;
        }
        float halo = sat(.94f - d/62 + texture*.95f);
        if (stronger) {
            // A broad black crust, split by short seams of grey ash.
            // The hotter edge follows the irregular heat front instead
            // of outlining the stamp. Fade to zero before the UV guard.
            float front = field + .54f*coarse + .32f*fine + .20f*speck;
            float crust = sat((front+.035f)*5.8f);
            float rim = sat(1 - std::abs(front+.075f)*5.1f);
            float seam = sat(1 - std::abs(fine+.57f*folds+.12f*speck)*11);
            float ash = 10 + 9*fine + 8*speck + 88*seam*sat(.55f+1.3f*coarse+.5f*speck);
            float opacity = sat(.76f*halo + .93f*sat((front+.46f)*2.1f));
            float edge = fade*fade*(3-2*fade);
            return pack(edge*opacity*.995f, mix(54 + 104*rim,ash,crust),
                        mix(34 + 35*rim,ash*.94f,crust),mix(22 + 4*rim,ash*.88f,crust));
        }
        float hot = field + texture*1.35f;
        float charred = sat((hot-.12f)*2.1f);
        float flakes = sat((fine + speck*.5f - .17f)*4) * charred;
        float band = sat(1 - std::abs(hot-.12f)*3.2f);
        float ash = 29 + 55*flakes + 22*speck;
        float alpha = halo*.62f + sat((hot+.22f)*1.35f)*.60f;
        return pack(fade*sat(alpha)*.95f, mix(95 + 40*band,ash,charred),
                    mix(58 - 20*band,ash*.81f,charred),mix(34,ash*.72f,charred));
    }

    // Blast dust fades towards the perimeter. The dark burgundy cuts
    // have a thin shadow and a ragged rim inside the same stamp.
    float cut = -3;
    for (auto& scar : cuts[cell-3]) {
        float t = stroke(scar, u + fine*3.8f, v + folds*4.6f);
        if (t > cut) cut = t;
    }
    cut += speck*.92f + coarse*.38f;
    float soot = sat(1.05f - d/54 + texture*.98f);
    float fleck = sat((speck + fine*.45f - .45f)*14) * sat(1-d/61);
    float rim = sat((cut+1.5f)*.73f);
    float hole = sat((cut-.06f)*2.5f);
    float dust = 50 + 25*fine + 22*speck;
    float opacity = sat(.79f*soot + .55f*fleck);
    float lift = richer ? sat(1 - 1.24f*hole) : 0;
    float blood = 91-75*hole + 13*lift;
    float warm = 18-14*hole + lift;
    return pack(fade*mix(opacity,.98f,rim), mix(dust,blood,rim),
                mix(dust*.85f,warm,rim),mix(dust*.79f,20-14*hole,rim));
}
} // namespace wounds
#endif
