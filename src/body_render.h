#ifndef MAXDYNAMICS_BODY_RENDER_H
#define MAXDYNAMICS_BODY_RENDER_H

namespace wounds {

struct LayerVertex { float x, y, z, u, v; };
struct StampVertex { float x, y, u, v; };
// The white texel at (0,0) leaves unmasked pools and soles unchanged.
struct PoolVertex { float x, y, z; unsigned color; float u = 0, v = 0; };
struct Atlas;

// Coordinates in the shared brush texture. Keep projection and lighting
// centred on each puncture, even for an asymmetric splash.
struct BrushRegion {
    float x, y, radius;
    float left, right, top, bottom;
    float along = 1;
};
inline constexpr unsigned pelletMid = 4, pelletNear = 7, pelletFar = 10;
inline constexpr unsigned berettaBrush = 13, ingramBrush = 16, coltBrush = 19,
                          eagleBrush = 22, sniperBrush = 25;
inline constexpr unsigned burnBrush = 28, blastBrush = 31;
inline constexpr unsigned pipeBrush = 34, batBrush = 37, soakBrush = 40;
inline constexpr unsigned freshPipeBrush = 41, freshBatBrush = 44, brushCount = 47;
inline constexpr unsigned brushWidth = 512, brushHeight = 512;

constexpr BrushRegion caliber_region(unsigned cell) {
    float x = 288.f + 64 * (cell % 4), y = 32.f + 64 * (cell / 4);
    return {x, y, 26, x-31, x+31, y-31, y+31};
}

constexpr BrushRegion scorch_region(unsigned cell) {
    float x = 64.f + 128 * (cell % 4), y = 320.f + 128 * (cell / 4);
    return {x, y, 52, x-63, x+63, y-63, y+63};
}

// Each 2x2 block has three 64-square bruises. The fourth quadrant holds
// their matching 32-square fresh impressions at half the UV scale.
constexpr BrushRegion bruise_region(unsigned cell) {
    unsigned slot = cell % 3;
    if (cell >= 6) {
        float x = 336.f + 128*((cell-6)/3) + 32*(slot%2), y = 464.f + 32*(slot/2);
        return {x, y, 13, x-15.5f, x+15.5f, y-15.5f, y+15.5f};
    }
    float x = 288.f + 128*(cell/3) + 64*(slot%2), y = 416.f + 64*(slot/2);
    return {x, y, 26, x-31, x+31, y-31, y+31};
}

inline constexpr BrushRegion brushRegions[] = {
    // Generic marks reuse the three Beretta cells without a second copy.
    caliber_region(0), caliber_region(1), caliber_region(2),
    // Narrow strip. Overlap strokes along the flow.
    {186.75f,188.5f, 54, 147,227,185,192, .1f},
    // 34 x 34 pellet masks with a one-texel guard for linear filtering.
    // Mid-range, below the strip.
    {152,224, 13, 136,168,208,240},
    {194,224, 13, 178,210,208,240},
    {236,224, 13, 220,252,208,240},
    // Close range.
    {152,22, 13, 136,168,6,38},
    {194,22, 13, 178,210,6,38},
    {236,22, 13, 220,252,6,38},
    // Long range, above the strip. A shorter source radius keeps a
    // compact mark readable in a small destination cell.
    {152,150, 9, 136,168,134,166},
    {194,150, 9, 178,210,134,166},
    {236,150, 9, 220,252,134,166},
    // Upper right, row-major. Reserve the last cell for a spreading stain.
    caliber_region(0), caliber_region(1), caliber_region(2), caliber_region(3),
    caliber_region(4), caliber_region(5), caliber_region(6), caliber_region(7),
    caliber_region(8), caliber_region(9), caliber_region(10), caliber_region(11),
    caliber_region(12), caliber_region(13), caliber_region(14),
    // Bottom half. A one-texel inset keeps each mark isolated.
    scorch_region(0), scorch_region(1), scorch_region(2),
    scorch_region(3), scorch_region(4), scorch_region(5),
    bruise_region(0), bruise_region(1), bruise_region(2),
    bruise_region(3), bruise_region(4), bruise_region(5),
    caliber_region(15),
    bruise_region(6), bruise_region(7), bruise_region(8),
    bruise_region(9), bruise_region(10), bruise_region(11)
};
static_assert(sizeof(brushRegions) / sizeof(brushRegions[0]) == brushCount);

// Draw between BeginScene and EndScene with the character's view/projection.
// Both inputs are triangle lists, counts in vertices. The layer uses world
// coordinates unless a D3DMATRIX is supplied. Stamp XY are normalized atlas
// positions. Submit the full, append-only history for this surface on every
// call so an evicted or reset target can be rebuilt without a readback.
// If drawing just the affected faces, pass the full triangle count too.
bool render(void* device, unsigned token,
            const LayerVertex* layer, unsigned vertices,
            const StampVertex* stamps, unsigned stampVertices,
            const float* world = nullptr, unsigned triangles = 0, bool player = false,
            Atlas* animation = nullptr);

// Level-space triangle list with premultiplied AARRGGBB reflectance.
// World maps the level into the current camera room. Draw only when the
// opaque geometry has supplied a depth buffer for this view. Only protect
// the centre of views in which the game actually drew its aiming dot.
// Shadows use their own soft mask with U along the limb, UVs in [0,1],
// black RGB and vertex alpha for contact strength. Submit all lists together.
bool render_pools(void* device, const PoolVertex* vertices, unsigned count, const float* world,
                  const PoolVertex* prints = nullptr, unsigned printCount = 0, bool protectReticle = false,
                  const PoolVertex* shadows = nullptr, unsigned shadowCount = 0);

// P_Scene can submit the main view more than once between two Presents.
bool render_floor_once(void* device, const PoolVertex* vertices, unsigned count, const float* world,
                       const PoolVertex* prints = nullptr, unsigned printCount = 0, bool protectReticle = false,
                       const PoolVertex* shadows = nullptr, unsigned shadowCount = 0);
unsigned render_present(); // number of repeated floor passes skipped this frame

// Device thread only. Both default to true. A change replays existing
// stamp histories on their next draw without touching the simulation.
void set_wound_colors(bool richerBlood, bool strongerBurns);

// Only call on the device thread. Forget a token when retiring its owner
// or replacing its history. Reset before device Reset or destruction.
void render_forget(unsigned token);
void render_reset();

} // namespace wounds

#endif
