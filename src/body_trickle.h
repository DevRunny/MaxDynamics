#ifndef MAXDYNAMICS_BODY_TRICKLE_H
#define MAXDYNAMICS_BODY_TRICKLE_H

namespace wounds {

// The same pigment feeds the streak on the skin and the transferred blood.
inline constexpr unsigned blood_pixel(unsigned a) {
    auto channel = [a](unsigned c) { return (c*a + 127) / 255; };
    return (a << 24) | (channel(101) << 16) | (channel(13) << 8) | channel(18);
}

// Coordinates in the top-left 256-square page. Keep one clear texel
// outside the strip so bilinear sampling never picks up another brush.
inline unsigned trickle_pixel(int x, int y) {
    if (x < 147 || x >= 227 || y < 185 || y >= 192) return 0;
    float u = (x + .5f - 186.75f) / 40.f;
    float v = (y - 188) / 4.f;
    // Feather the sides to zero. The end rows stay translucent enough
    // to join strokes spaced 1.05 radii apart on a moving surface.
    float side = 1 - u*u;
    unsigned a = unsigned(248 * side*side * (1 - v*v*v*v) + .5f);
    return blood_pixel(a);
}

} // namespace wounds

#endif
