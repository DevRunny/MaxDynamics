#ifndef MAXDYNAMICS_BODY_CALIBER_H
#define MAXDYNAMICS_BODY_CALIBER_H

#include <cmath>

namespace wounds {
namespace caliber_art {

// Original 64 px stencils. Radii start at the right and run clockwise.
// Draw the stain and the puncture separately so the tears can point away
// from the centre without making the hole itself a starburst.
struct Fleck { int x, y, size; };
struct Stencil {
    unsigned char stain[16], hole[8];
    Fleck spray[5];
};

inline constexpr Stencil art[] = {
    // Beretta: pinched round punctures, short creases and sparse dots.
    {{15,13,16,12,19,14,13,14, 17,12,14,21,14,14,16,12}, {5,5,4,5,6,5,5,4},
     {{-11,-21,1},{-6,-23,2},{16,7,1},{-18,5,2},{3,21,1}}},
    {{12,16,15,14,13,16,19,12, 14,17,14,12,15,16,13,22}, {5,4,5,5,4,5,6,5},
     {{22,-9,2},{18,-12,1},{-13,16,1},{-15,-10,2},{2,-20,1}}},
    {{17,12,19,13,15,12,16,14, 12,20,16,14,15,11,17,14}, {6,5,5,4,5,6,4,4},
     {{-21,-9,1},{13,16,2},{17,14,1},{-8,16,1},{-16,-12,2}}},
    // Ingram: same scale, diagonal scars with a fine trailing spray.
    {{14,13,12,14,17,21,15,12, 10,13,15,12,16,24,17,13}, {4,4,6,6,5,4,5,6},
     {{11,-25,2},{15,-23,1},{7,-22,1},{-10,23,2},{-12,16,1}}},
    {{13,18,24,15,12,12,11,14, 13,16,21,14,12,11,13,10}, {5,7,5,4,5,6,4,4},
     {{18,20,2},{21,17,1},{14,21,1},{-17,-17,2},{-21,-16,1}}},
    {{17,13,11,14,13,14,20,23, 16,13,12,10,14,12,15,21}, {5,4,4,6,6,4,5,6},
     {{-25,10,2},{-19,15,1},{-24,6,1},{23,-8,2},{19,-13,1}}},
    // Colt Commando: sharp splits at the ends of a narrow, angular cut.
    {{22,14,13,19,14,15,26,13, 16,11,15,17,12,16,24,13}, {6,5,6,9,5,4,5,8},
     {{17,-20,2},{-20,21,1},{-13,17,2},{23,4,1},{-9,-18,1}}},
    {{16,12,20,13,16,24,14,17, 15,21,13,15,16,27,13,10}, {5,5,7,8,6,5,6,8},
     {{13,-24,1},{6,-25,2},{-20,-12,1},{-12,24,2},{16,13,1}}},
    {{15,26,15,11,19,13,17,12, 18,24,15,12,14,16,11,20}, {7,8,5,5,8,7,5,6},
     {{25,13,2},{21,12,1},{-23,-13,2},{-26,-8,1},{3,21,2}}},
    // Desert Eagle: broad crumpled rims, rounded pools and heavier beads.
    {{20,17,26,16,19,23,15,19, 16,24,23,15,19,16,25,20}, {9,7,10,8,8,11,8,7},
     {{21,-19,2},{13,-19,1},{-21,-16,3},{-10,25,2},{22,11,2}}},
    {{14,24,20,21,17,15,25,16, 20,26,17,22,15,24,16,18}, {7,10,8,9,11,7,8,10},
     {{-26,-9,2},{-24,-15,1},{19,16,3},{22,-12,2},{-15,21,2}}},
    {{25,16,18,15,25,23,16,17, 23,16,18,25,20,14,22,17}, {11,8,10,7,9,8,10,7},
     {{-3,27,2},{3,26,1},{24,-4,2},{-13,-23,3},{-19,13,2}}},
    // Sniper: deep oblique rifts with long feathered tips.
    {{21,14,18,20,16,22,28,18, 22,16,19,13,20,26,24,15}, {10,7,10,14,9,8,10,13},
     {{15,-24,2},{18,-21,1},{-22,22,2},{-24,18,1},{-22,6,2}}},
    {{18,23,27,17,23,14,18,16, 23,18,28,22,15,18,14,22}, {10,14,10,7,10,13,10,8},
     {{23,20,2},{18,22,2},{25,16,1},{-17,-24,2},{-24,-18,2}}},
    {{26,17,20,14,21,16,18,28, 23,18,13,22,16,20,23,25}, {13,8,9,11,13,8,9,12},
     {{-25,15,2},{-21,16,1},{24,-14,2},{20,-19,2},{-13,-21,1}}}
};

template<unsigned N>
inline float contour(const unsigned char (&r)[N], float angle) {
    const unsigned i = unsigned(angle) % N;
    return r[i] + (r[(i+1)%N] - r[i]) * (angle - std::floor(angle));
}

inline float unit(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline unsigned ink(float alpha, float r, float g, float b) {
    const unsigned a = unsigned(alpha + .5f);
    return (a << 24) | (unsigned(r*a/255 + .5f) << 16) |
           (unsigned(g*a/255 + .5f) << 8) | unsigned(b*a/255 + .5f);
}
} // namespace caliber_art

// The final red multiplier on a lit surface is (255 - alpha + red)/255.
// Lift it by 11.5% on dense blood. Cap the lift at translucent edges,
// keep the dark opening and coverage intact, and warm the wet rim.
inline unsigned blood_tint(unsigned argb) {
    unsigned alpha = argb >> 24, red = (argb >> 16) & 255;
    unsigned core = (alpha*38 + 127) / 255;
    if (red <= core || red >= alpha) return argb;
    unsigned lift = ((255 - alpha + red)*23 + 100) / 200;
    unsigned limit = (red*3 + 5) / 10;
    if (lift > limit) lift = limit;
    if (lift > red - core) lift = red - core;
    if (lift > alpha - red) lift = alpha - red;
    unsigned warmth = (lift + 6) / 12;
    if (((argb >> 8) & 255) + warmth > alpha) warmth = 0;
    return argb + (lift << 16) + (warmth << 8);
}

// Rasterized once when uploading the source texture. Store premultiplied
// reflectance so even the wet rim follows the scene lighting.
inline unsigned caliber_pixel(unsigned cell, int x, int y) {
    using namespace caliber_art;
    if (cell >= sizeof art / sizeof *art || x < 2 || y < 2 || x >= 62 || y >= 62) return 0;
    const auto& s = art[cell];
    float u = x - 31.5f, v = y - 31.5f;
    float d = std::sqrt(u*u + v*v);
    float angle = 16.f + std::atan2(v,u) * 2.54647909f;
    // Break the outer stain into ragged folds. Offset the fine strokes
    // relative to the large tears on each stencil.
    constexpr unsigned char folds[] = {
        3,5,1,2,0,9,2,1, 4,3,7,0,2,3,4,0, 3,1,7,2,4,3,1,2,
        5,0,2,8,1,4,3,1, 2,3,1,6,0,2,5,3, 0,7,2,3,1,4,9,1
    };
    float ridge = contour(folds, angle*3 + cell*13) - 3;
    // Fine, fixed speckling breaks up the boundary where the wash thins.
    // Index in stencil space so the grain also stays put on device reset.
    unsigned grain = unsigned(x + 64*y + 4096*cell) * 2654435761u;
    grain ^= grain >> 16;
    grain *= 2246822519u;
    float fibre = float(grain >> 24) / 255.f;
    float core = contour(s.hole, angle*.5f) * .88f + .22f*ridge + fibre - .5f;
    float edge = contour(s.stain, angle) + .57f*ridge + 3.f*(fibre - .5f);
    float lip = d - core;
    float light = (.53f*u + .85f*v) / d;
    if (lip <= -.7f) {
        float inner = unit(1 + lip / (core*.65f)) * (1 + light);
        return ink(255,15 + 13*inner,3 + 2*inner,5 + 3*inner);
    }
    float wash = unit((edge + .6f - d) / (edge - core));
    float spray = 0;
    if (d > 12) {
        for (auto dot : s.spray) {
            float dx = u-dot.x, dy = v-dot.y;
            float a = unit((dot.size*dot.size + .7f - dx*dx - dy*dy) / dot.size);
            if (a > spray) spray = a;
        }
    }
    if (wash <= 0 && spray <= 0) return 0;
    float cut = unit((.7f - lip) / 1.4f);
    float wall = unit(1 - std::abs(lip - 1.5f) / 2.3f);
    float fold = unit(1 - std::abs(lip - 4.5f) / 2.5f);
    float pigment = 65 + wall * (17 + 32*light) - fold * (9 + 12*light) + ridge * 2;
    float alpha = (48 + 91*fibre) * unit(wash * 7) * (1-wash)
                + 238 * wash + 14 * wall;
    if (spray * 174 > alpha) alpha = spray * 174;
    return ink(alpha + cut * (255-alpha), pigment + cut * (16-pigment),
               10 + wall*6 - cut*7, 15 + wall*6 - cut*10);
}

} // namespace wounds
#endif
