#pragma once
#include "body_caliber.h"
#include "body_trickle.h"

namespace wounds {
// Tune the density once before feathering. Tinting each faded edge
// independently would change hue along a smear or as a footprint dries.
inline unsigned floor_blood(float load) {
    // Pooling adds a darker portion of the wound edge to the fresh flow.
    static const unsigned wet = [] {
        constexpr unsigned flow=blood_pixel(224);
        const unsigned rim=caliber_art::ink(224,65,10,15);
        auto blend=[=](unsigned shift) {
            unsigned c=(3*((flow>>shift)&255)+((rim>>shift)&255)+2)/4;
            return c<<shift;
        };
        return blood_tint((flow & 0xff000000u) | blend(16) | blend(8) | blend(0));
    }();
    auto channel = [load](unsigned shift) {
        return unsigned(((wet >> shift) & 255)*load+.5f) << shift;
    };
    return channel(24) | channel(16) | channel(8) | channel(0);
}
} // namespace wounds
