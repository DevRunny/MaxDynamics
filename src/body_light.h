// Read the lights assigned to a skin while its room is being rendered.
// The driver temporarily disables all slots after each output primitive.
#ifndef MAXDYNAMICS_BODY_LIGHT_H
#define MAXDYNAMICS_BODY_LIGHT_H

#include "rooms.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace wounds::lighting {

// D3DLIGHT8 layout. Keep the game build independent of the legacy SDK.
struct Light {
    unsigned type;
    float diffuse[4], specular[4], ambient[4], position[3], direction[3];
    float range, falloff, attenuation[3], theta, phi;
};
static_assert(sizeof(Light) == 104);
enum : unsigned { point = 1, spot = 2, directional = 3 };

inline bool read(void* device, unsigned slot, Light& light) {
    using GetLight = HRESULT (WINAPI*)(void*, DWORD, Light*);
    auto fn = reinterpret_cast<GetLight>((*static_cast<void***>(device))[45]);
    return SUCCEEDED(fn(device,slot,&light));
}

inline float dot(const float a[3], const float b[3]) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}

inline bool normalize(float v[3]) {
    float sq = dot(v,v);
    if (!(sq > 1e-8f && std::isfinite(sq))) return false;
    const float inv = 1.f/std::sqrt(sq);
    for (int i=0; i<3; ++i) v[i] *= inv;
    return true;
}

inline bool to_level(Light& light, const float room[12]) {
    if (light.type < point || light.type > directional) return false;
    const float brightness = light.diffuse[0]+light.diffuse[1]+light.diffuse[2];
    if (!(brightness > .001f && std::isfinite(brightness))) return false;
    if (light.type != directional)
        rooms_point(room,light.position,light.position);
    if (light.type != point) {
        rooms_direction(room,light.direction,light.direction);
        if (!normalize(light.direction)) return false;
    }
    return true;
}

// D3D directions already point away from the light. Local lamps need the
// current torso position, even if the body is resting on a moving lift.
inline bool cast(const Light& light, const float center[3], float ray[3]) {
    if (light.type == directional) {
        std::memcpy(ray,light.direction,sizeof light.direction);
    } else {
        for (int i=0; i<3; ++i) ray[i] = center[i]-light.position[i];
        if (!(light.range > 0 && dot(ray,ray) <= light.range*light.range) || !normalize(ray))
            return false;
        if (light.type == spot && (!(light.phi > 0 && light.phi <= 3.142f) ||
            dot(ray,light.direction) < std::cos(.5f*light.phi))) return false;
    }
    if (!(ray[1] < -.015f)) return false;
    // Limit nearly horizontal rays near the floor. Keep the azimuth.
    const float lateral = std::sqrt(ray[0]*ray[0]+ray[2]*ray[2]);
    if (lateral > -2.5f*ray[1]) {
        ray[1] = -.4f*lateral;
        return normalize(ray);
    }
    return true;
}
} // namespace wounds::lighting
#endif
