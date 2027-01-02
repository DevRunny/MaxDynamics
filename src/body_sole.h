#ifndef MAXDYNAMICS_BODY_SOLE_H
#define MAXDYNAMICS_BODY_SOLE_H

#include "body_mesh.h"
#include "body_render.h"
#include "body_pigment.h"
#include <initializer_list>

namespace wounds {

inline constexpr unsigned soleVertices = 282;

// Each raised rubber pad leaves its own impression. Coordinates are in
// millimetres on a right sole, viewed from above with the toe forward.
inline unsigned sole_print(PoolVertex* out, V center, V right, V forward,
                           bool left, float wet, unsigned seed) {
    if (!out || !(wet > 0)) return 0;
    if (wet > 1) wet = 1;
    struct Point { short x, z; };
    struct Pad {
        unsigned count;
        Point p[8];
        constexpr Pad(std::initializer_list<Point> points) : count(0), p{} {
            for (Point v : points) p[count++] = v;
        }
    };
    static constexpr Pad tread[] = {
        // Split toe cap, rounded toward the inside.
        {{-48,123},{-40,134},{-27,141},{-14,144},{-12,126},{-29,120},{-44,116}},
        {{-9,144},{6,142},{19,135},{32,123},{29,116},{13,119},{-8,127}},
        // Inner shoulder curves sharply into the arch.
        {{-54,100},{-51,116},{-35,113},{-37,97},{-47,95}},
        {{-56,77},{-55,94},{-38,91},{-37,77},{-49,73}},
        {{-54,54},{-56,71},{-36,71},{-34,57},{-45,51}},
        {{-48,33},{-53,49},{-34,51},{-29,37},{-38,30}},
        {{-38,13},{-46,28},{-28,30},{-22,18},{-29,10}},
        // Longer outer shoulder.
        {{27,110},{35,117},{45,102},{45,94},{30,97}},
        {{33,91},{47,90},{54,74},{37,71},{32,78}},
        {{37,66},{55,69},{56,51},{39,48},{35,54}},
        {{39,43},{56,46},{54,28},{40,25},{36,31}},
        {{38,20},{53,23},{49,5},{34,2},{33,10}},
        {{34,-3},{48,0},{45,-17},{33,-21},{30,-14}},
        {{31,-26},{44,-22},{42,-37},{23,-41},{20,-34}},
        // The chevrons shift sideways as the foot rolls forward.
        {{-31,112},{-11,121},{-9,106},{-32,99}},
        {{-6,121},{22,111},{25,99},{-4,106}},
        {{-32,93},{-8,101},{-6,86},{-32,78}},
        {{-3,101},{27,93},{28,79},{-1,86}},
        {{-31,72},{-5,81},{-2,65},{-28,58}},
        {{0,81},{31,73},{31,59},{3,65}},
        {{-27,52},{-1,60},{3,45},{-22,38}},
        {{4,60},{31,53},{31,39},{8,45}},
        {{-21,32},{4,40},{10,25},{-14,17}},
        {{9,40},{31,33},{29,19},{15,25}},
        {{-21,13},{11,20},{16,7},{-5,-2}},
        {{15,20},{28,14},{27,-2},{20,6}},
        {{2,-5},{25,0},{25,-16},{12,-21}},
        // Separate heel. A pair of wide bars brackets the central lugs.
        {{-34,-78},{-29,-63},{-6,-60},{-4,-75}},
        {{0,-60},{37,-58},{42,-74},{1,-75}},
        {{-35,-83},{-18,-81},{-16,-96},{-35,-101}},
        {{-35,-106},{-16,-101},{-17,-118},{-30,-123}},
        {{-12,-81},{21,-80},{14,-94},{-11,-96}},
        {{-11,-101},{14,-99},{22,-113},{-10,-117}},
        {{26,-79},{43,-79},{44,-99},{20,-94}},
        {{20,-99},{44,-104},{38,-121},{28,-116}},
        {{-27,-127},{-6,-121},{-4,-143},{-16,-138}},
        {{-1,-121},{23,-119},{35,-126},{23,-139},{8,-144},{1,-144}},
    };
    static_assert([] {
        unsigned n = 0;
        for (auto& pad : tread) n += (pad.count-2)*3;
        return n == soleVertices;
    }());

    // Vary the pressure across the sole and let individual pads miss or
    // print only along one edge. The same seed gives mirrored impressions.
    auto noise = [&] {
        seed = 1664525u*seed + 1013904223u;
        return float(seed >> 16) / 65535.f;
    };
    const float roll = noise()-.5f;
    unsigned n = 0;
    for (auto& pad : tread) {
        float load = (.8f+.2f*noise()) * wet;
        if (noise() > .79f+.18f*wet) load *= .13f;
        PoolVertex corners[8];
        for (unsigned i=0; i<pad.count; ++i) {
            float x = pad.p[i].x, z = pad.p[i].z;
            float amount = load * (.92f+.13f*noise()+roll*x*.004f);
            if (noise() > .68f+.19f*wet) amount *= .09f;
            unsigned color = floor_blood(amount > 1 ? 1 : amount);
            x *= left ? -.001f : .001f;
            z *= .001f;
            corners[i] = {center.x+right.x*x+forward.x*z, center.y+right.y*x+forward.y*z,
                          center.z+right.z*x+forward.z*z, color};
        }
        for (unsigned i=2; i<pad.count; ++i) {
            out[n++] = corners[0];
            out[n++] = corners[left ? i : i-1];
            out[n++] = corners[left ? i-1 : i];
        }
    }
    return n;
}

} // namespace wounds
#endif
