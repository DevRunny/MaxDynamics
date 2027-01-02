#pragma once

namespace wounds {
// Three horizontal swaths, followed by the wet surface and three splash patterns.
// UVs address texel centres, including the neutral corner at (0,0).
inline constexpr unsigned dragSize = 1024;
const unsigned char* drag_pixels();
float drag_sample(float u, float v);
} // namespace wounds
