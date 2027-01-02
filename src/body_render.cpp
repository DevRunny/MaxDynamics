// Render the wound layer with Direct3D 8 fixed-function texture stages.
// As in d3d8_proxy.c, keep the old DirectX SDK out of the build.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include "body_render.h"
#include "body_drag.h"
#include "body_atlas.h"
#include "body_caliber.h"
#include "body_scorch.h"
#include "body_bruise.h"
#include "body_trickle.h"

namespace wounds {
namespace {

// IDirect3DDevice8 slots. All arguments except pointers are 32-bit.
enum DeviceMethod {
    CreateTexture = 20, SetRenderTarget = 31, GetRenderTarget = 32, GetDepthStencilSurface = 33,
    Clear = 36, SetTransform = 37, GetTransform = 38, SetViewport = 40, GetViewport = 41,
    SetRenderState = 50, GetRenderState = 51, ApplyStateBlock = 54, DeleteStateBlock = 56, CreateStateBlock = 57,
    SetTexture = 61, SetTextureStageState = 63, ValidateDevice = 64, DrawPrimitiveUP = 72, SetVertexShader = 76,
    SetStreamSource = 83, GetStreamSource = 84, SetPixelShader = 88
};
enum TextureMethod { GetSurfaceLevel = 15, LockRect = 16, UnlockRect = 17 };

template<typename... Args>
HRESULT call(void* object, int slot, Args... args) {
    using Fn = HRESULT (WINAPI*)(void*, Args...);
    auto vtable = *static_cast<void***>(object);
    return reinterpret_cast<Fn>(vtable[slot])(object, args...);
}

void release(void*& object) {
    if (object) {
        using Release = ULONG (WINAPI*)(void*);
        reinterpret_cast<Release>((*static_cast<void***>(object))[2])(object);
        object = nullptr;
    }
}

struct Viewport { DWORD x, y, width, height; float minZ, maxZ; };
struct Locked { int pitch; BYTE* pixels; };
struct ScreenVertex { float x, y, z, rhw; DWORD opacity; float u, v; };
constexpr unsigned brushSide = 256;
constexpr DWORD argb = 21, identityFvf = 0x102, screenFvf = 0x144;
constexpr float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

struct Target {
    void* texture;
    unsigned token, written, side;
    ULONGLONG used;

    void clear() {
        release(texture);
        *this = {};
    }
};

// 24 to 96 MiB for a full cache. Only injured surfaces allocate a target.
Target targets[24];
ULONGLONG clockTick;
void* activeDevice;
void* brushes;
void* dragTexture;
bool dragAttempted;
void* shadowTexture;
bool shadowAttempted;
void* reticleTexture;
bool reticleUnsupported;
bool richBlood = true, strongBurns = true;

struct FloorView {
    void* target;
    Viewport view;
};
// Keep surface identities alive until Present, including D3D8to9 wrappers.
FloorView floorViews[8]{};
unsigned repeatedFloorViews;

void clear_art() {
    for (auto& t : targets)
        t.clear();
    release(brushes);
    clockTick = 0;
}

void use_device(void* device) {
    if (device != activeDevice) {
        render_reset();
        activeDevice = device;
    }
}

// Generate the entire mip chain once per device. The L8 mask scales
// premultiplied RGB and alpha together, even across a filtered edge.
bool load_drag(void* device) {
    static_assert(dragSize >= 2 && !(dragSize & (dragSize-1)));
    const BYTE* src = drag_pixels();
    if (!src) return false;
    // Each reduced level can overwrite the start of the preceding one.
    std::unique_ptr<BYTE[]> mip(new (std::nothrow) BYTE[dragSize*dragSize/4]);
    if (!mip || FAILED(call(device, CreateTexture, dragSize, dragSize, 0, 0, argb, 1, &dragTexture)))
        return false;
    for (unsigned side=dragSize, level=0; side; side/=2, ++level) {
        Locked lock{};
        if (FAILED(call(dragTexture, LockRect, level, &lock, nullptr, 0))) {
            release(dragTexture);
            return false;
        }
        for (unsigned y=0; y<side; ++y) {
            auto row = reinterpret_cast<DWORD*>(lock.pixels+y*lock.pitch);
            for (unsigned x=0; x<side; ++x)
                row[x] = src[y*side+x] * 0x01010101u;
        }
        if (FAILED(call(dragTexture, UnlockRect, level))) {
            release(dragTexture);
            return false;
        }
        for (unsigned y=0; y<side/2; ++y) {
            for (unsigned x=0; x<side/2; ++x) {
                const BYTE* p = src + 2*(y*side+x);
                mip[y*(side/2)+x] = BYTE((p[0]+p[1]+p[side]+p[side+1]+2)/4);
            }
        }
        src = mip.get();
    }
    return true;
}


// One smooth mask for every contact, with a short flat spine along U.
// Keep a small opaque core and a shorter, smooth penumbra on the outside.
// Keep a single level so tiny contacts never sample a solid 1x1 mip.
void load_shadow(void* device) {
    constexpr unsigned side = 64;
    if (FAILED(call(device, CreateTexture, side, side, 1, 0, argb, 1, &shadowTexture))) return;
    Locked lock{};
    if (FAILED(call(shadowTexture, LockRect, 0, &lock, nullptr, 0))) {
        release(shadowTexture);
        return;
    }
    for (unsigned y=0; y<side; ++y) {
        auto row = reinterpret_cast<DWORD*>(lock.pixels+y*lock.pitch);
        const float v = (2*y+1.f-side)/(side-2);
        for (unsigned x=0; x<side; ++x) {
            float u = (std::abs((2*x+1.f-side)/(side-2))-.2f)/.8f;
            if (u < 0) u = 0;
            const float r = std::sqrt(u*u+v*v);
            const float t = (.86f-r)/.66f;
            const float alpha = t<=0 ? 0.f : t>=1 ? 1.f : t*t*(3-2*t);
            row[x] = DWORD(255*alpha+.5f) << 24;
        }
    }
    if (FAILED(call(shadowTexture, UnlockRect, 0))) release(shadowTexture);
}

// Expand the hand-painted pellet masks to 2x during texture upload.
// The gap around each mask isolates the speckles from adjacent cells.
void load_pellets(const Locked& lock) {
    // [range][row][variant][column]. Keep the middle-distance set first
    // so old shots retain their brush indices.
    static constexpr char masks[3][17][3][18] = {
        { // 4..6: separate puncture and flecks
            {".................", ".................", "................."},
            {"....o.......+....", "..............o..", ".......o........."},
            {"....o............", ".......o....o....", "..o......o......."},
            {".......o...o.....", "....+.....o+.....", "....o....o...o..."},
            {".o.....+..o......", "........o++....o.", "...o+o..++......."},
            {"....o.++oo+o.....", "......o+++o......", ".....++o++o......"},
            {".....++##++...o..", ".....o++##+......", ".....+###++..+o.."},
            {"...oo+####*+.....", "....o++###++o....", ".+...o####+oo...."},
            {"......#####++....", "....+#####*o.....", ".....+#####*+...."},
            {"....o+*###*++o...", ".oo++####*+...+..", "...o+**###*++...."},
            {"....o.+***++..o..", "...+**##*+.......", "...o..+**+*o....."},
            {".....o++++.o.....", "..o+++**+oo......", ".....o+o..+o....."},
            {"..+...o...oo.....", "..o..o.+.........", ".o...o.....+....."},
            {"..........o......", ".......o....o....", ".......o....+o..."},
            {".......o.........", ".....o...........", "....o.........o.."},
            {".................", "....o............", "................."},
            {".................", ".................", "................."},
        },
        { // 7..9: broad irregular cavity, soaked and torn edges
            {".................", ".................", "................."},
            {"....o....o....o..", ".......o...o..o..", "...o............."},
            {"..o.o..o.++......", "...oo......++o...", "..o++...o..o..o.."},
            {"..o++oo+++..oo...", "....++o..o+#+....", "...o++oo++......."},
            {"....++++##+o+o...", "....o++++###++o..", "....+#++++o..oo.."},
            {".o.++#######+++..", ".o...++#####+.o..", ".o.++#####+++o..."},
            {"..++########++o..", "..o.++######*oo..", "...o+######++..o."},
            {"..o+########++...", "....+#######*+o..", ".oo++#######+++.."},
            {"...+#######**+oo.", "...+########+++..", "..o+########*++o."},
            {"..o+*#######+++..", ".oo+######*++oo..", "...++######**+..."},
            {"..+++*#####*oo...", "...+#####**+.....", "...+*######*+...."},
            {"..oo++**##*+..o..", "..+###***++o.o...", "..o+**+**###+o..."},
            {".o..o+++++++.....", ".++#++++oo.++....", "..o++oo++*##++..."},
            {"...o..++o..oo....", ".o++o.+..o..o....", ".o..o..o.o++o.o.."},
            {"....+.o.....o..o.", "..o...o....o.....", "......o...o+o...."},
            {"........o........", "........o........", "............o...."},
            {".................", ".................", "................."},
        },
        { // 10..12: compact pinholes with a few isolated specks
            {".................", ".................", "................."},
            {".................", ".................", "................."},
            {".................", ".................", "................."},
            {".................", ".................", "................."},
            {".................", "...........o.....", "......o.........."},
            {"....o.:::o:......", ".........::......", ".....:::........."},
            {".....::++o::.....", "......o::++:.....", ".....::+::......."},
            {".....:+###+:.....", "......:+##o:.....", ".....:+##o::....."},
            {".....:+###*:.....", ".....:+###*:.....", ".....:+###*o....."},
            {".....::*##+:.....", ".....:*##+::.....", "......:*##+:....."},
            {"......:++o::.....", ".....o++:::......", ".......:+o::....."},
            {".......:::::.....", ".....::::........", ".......:::::....."},
            {"...........o.....", ".................", "......o.........."},
            {".................", ".................", "................."},
            {".................", ".................", "................."},
            {".................", ".................", "................."},
            {".................", ".................", "................."},
        }
    };
    for (unsigned i = 0; i < 9; ++i) {
        const auto& region = brushRegions[pelletMid+i];
        for (int y = 0; y < 34; ++y) {
            BYTE* row = lock.pixels + (int(region.y) - 17 + y) * lock.pitch;
            auto dst = reinterpret_cast<DWORD*>(row) + int(region.x) - 17;
            for (int x = 0; x < 34; ++x) {
                // Premultiplied AARRGGBB. Keep the smaller cores broad
                // enough to survive minification on a large face.
                auto ink = [&](int u, int v) -> DWORD {
                    switch (masks[i/3][v][i%3][u]) {
                    case '#': return 0xff110305; // centre
                    case '*': return 0xeb690f14; // inner lip
                    case '+': return 0xe64a090e; // torn edge
                    case 'o': return 0xaf37080c; // spots
                    case ':': return 0x5c1d0406; // fringe for subpixel punctures
                    default:  return 0;
                    }
                };
                int u = x/2, v = y/2;
                DWORD colour = ink(u, v);
                if (i/3 == 1 && x > 0 && y > 0 && x < 33 && y < 33) {
                    // A point-blank blast can cover several atlas cells.
                    // Filter the enlarged edge once, on brush upload only.
                    int sx = u + (x%2 ? 1 : -1), sy = v + (y%2 ? 1 : -1);
                    DWORD h = ink(sx, v), k = ink(u, sy);
                    DWORD smoothed = 0;
                    for (int c = 0; c < 32; c += 8) {
                        auto channel = [c](DWORD d) { return (d >> c) & 255; };
                        DWORD sum = 6*channel(colour) + channel(h) + channel(k);
                        smoothed |= ((sum+4)/8) << c;
                    }
                    colour = smoothed;
                }
                dst[x] = colour;
            }
        }
    }
}

bool load_brushes(void* device) {
    if (FAILED(call(device, CreateTexture, brushWidth, brushHeight, 1, 0, argb, 1, &brushes)))
        return false;
    Locked lock{};
    if (FAILED(call(brushes, LockRect, 0, &lock, nullptr, 0))) {
        release(brushes);
        return false;
    }
    // Write every texel, including empty space between strokes. All
    // generators return premultiplied colours for ONE / INVSRCALPHA.
    for (unsigned y = 0; y < brushSide; ++y) {
        auto row = reinterpret_cast<DWORD*>(lock.pixels + y * lock.pitch);
        auto right = row + brushSide;
        for (unsigned x = 0; x < brushSide; ++x) {
            row[x] = trickle_pixel(int(x), int(y));
            unsigned cell = (y/64)*4 + x/64;
            right[x] = cell == 15 ? soak_pixel(int(x%64), int(y%64))
                                  : caliber_pixel(cell, int(x%64), int(y%64));
        }
    }
    load_pellets(lock);
    // Only the upper half contains pure blood art. Blast cuts below
    // are tinted before mixing with dust, leaving soot untouched.
    if (richBlood) {
        for (unsigned y = 0; y < brushSide; ++y) {
            auto row = reinterpret_cast<DWORD*>(lock.pixels + y * lock.pitch);
            for (unsigned x = 0; x < brushWidth; ++x)
                row[x] = blood_tint(row[x]);
        }
    }
    // The last two 128-square cells start transparent. Fill their twelve
    // smaller bruise slots using the same centres as the projection.
    for (unsigned y = 0; y < brushHeight - brushSide; ++y) {
        auto row = reinterpret_cast<DWORD*>(lock.pixels + (brushSide + y) * lock.pitch);
        for (unsigned x = 0; x < brushWidth; ++x)
            row[x] = scorch_pixel((y/128)*4 + x/128, int(x%128), int(y%128), richBlood, strongBurns);
    }
    for (unsigned i = pipeBrush; i < brushCount; ++i) {
        if (i == soakBrush) continue;
        const auto& region = brushRegions[i];
        const bool fresh = i >= freshPipeBrush;
        const int size = fresh ? 32 : 64;
        const unsigned shape = fresh ? 6 + i - freshPipeBrush : i - pipeBrush;
        for (int y = 0; y < size; ++y) {
            BYTE* row = lock.pixels + (int(region.y) - size/2 + y) * lock.pitch;
            auto dst = reinterpret_cast<DWORD*>(row) + int(region.x) - size/2;
            for (int x = 0; x < size; ++x)
                dst[x] = bruise_pixel(shape, x, y);
        }
    }
    if (FAILED(call(brushes, UnlockRect, 0))) {
        release(brushes);
        return false;
    }
    return true;
}

Target* get_target(void* device, unsigned token, unsigned triangles) {
    Target* slot = targets;
    for (auto& t : targets) {
        if (t.texture && t.token == token) {
            t.used = ++clockTick;
            return &t;
        }
        if (t.used < slot->used)
            slot = &t;
    }
    // Reuse a least-recently-used surface rather than allocate it again.
    // written == 0 forces a complete clear before drawing the new owner.
    unsigned size = triangles < 512 ? 512 : 1024;
    if (slot->side != size) {
        slot->clear();
        if (FAILED(call(device, CreateTexture, size, size, 1, 1, argb, 0, &slot->texture))) {
            if (size == 512 || FAILED(call(device, CreateTexture, 512, 512, 1, 1, argb, 0, &slot->texture)))
                return nullptr;
            size = 512;
        }
        slot->side = size;
    }
    slot->token = token;
    slot->written = 0;
    slot->used = ++clockTick;
    return slot;
}

// Targets and depth buffers are outside a D3D8 state block. Explicitly
// preserve viewport, world matrix and stream 0 as well: SetRenderTarget
// resets the viewport, and DrawPrimitiveUP unbinds the caller's stream.
struct Saved {
    void* device;
    void* target = nullptr;
    void* depth = nullptr;
    void* stream = nullptr;
    UINT stride = 0;
    DWORD block = 0, zBias = 0;
    Viewport view{};
    float world[16]{};
    bool changedTarget = false;
    float projection[16]{};
    bool changedProjection = false;
    float texture1[16]{};
    bool changedTexture1 = false;

    bool capture(bool repaint) {
        // A settled wound never changes the render target or viewport.
        if (repaint && (FAILED(call(device, GetRenderTarget, &target)) ||
                        FAILED(call(device, GetViewport, &view)))) return false;
        if (FAILED(call(device, GetTransform, 256, world)) ||
            FAILED(call(device, GetRenderState, 47, &zBias)) ||
            FAILED(call(device, GetStreamSource, 0, &stream, &stride)))
            return false;
        HRESULT hr = call(device, GetDepthStencilSurface, &depth);
        if (FAILED(hr) && hr != HRESULT(0x88760866)) // D3DERR_NOTFOUND
            return false;
        return SUCCEEDED(call(device, CreateStateBlock, 1, &block));
    }

    bool restore_target() {
        if (!changedTarget)
            return true;
        if (FAILED(call(device, SetRenderTarget, target, depth)) || FAILED(call(device, SetViewport, &view)))
            return false;
        changedTarget = false;
        return true;
    }

    // Skinning the coat twice can leave the overlay slightly behind it.
    // For ordinary perspective Z = A + B / distance, changing B alone
    // keeps clip X, Y and W identical. Scale by the farthest visible layer
    // vertex so the shift never exceeds 0.8 mm, even at long range.
    void offset_player(const LayerVertex* layer, unsigned vertices, const float* model) {
        float camera[16];
        if (!depth || FAILED(call(device, GetTransform, 3, projection)) ||
            projection[3] || projection[7] || projection[15] || std::abs(projection[11]) != 1.f ||
            !(projection[14] < 0.f) || FAILED(call(device, GetTransform, 2, camera))) return;
        float z[4];
        for (unsigned i = 0; i < 4; ++i) {
            const float* row = model + 4*i;
            z[i] = projection[11] * (row[0]*camera[2] + row[1]*camera[6] +
                                      row[2]*camera[10] + row[3]*camera[14]);
        }
        float farthest = .25f;
        for (unsigned i = 0; i < vertices; ++i) {
            const auto& p = layer[i];
            float distance = p.x*z[0] + p.y*z[1] + p.z*z[2] + z[3];
            if (distance > farthest) farthest = distance;
        }
        float shifted[16];
        std::memcpy(shifted, projection, sizeof shifted);
        shifted[14] *= 1.f + .0008f / farthest;
        changedProjection = SUCCEEDED(call(device, SetTransform, 3, shifted));
    }

    ~Saved() {
        restore_target();
        if (block) {
            call(device, ApplyStateBlock, block);
            call(device, DeleteStateBlock, block);
            // D3D8to9 1.16 tracks integer ZBIAS outside its D3D9 state
            // block. Keep its cached value and the device in sync.
            call(device, SetRenderState, 47, zBias);
            call(device, SetTransform, 256, world);
            if (changedProjection) call(device, SetTransform, 3, projection);
            if (changedTexture1) call(device, SetTransform, 17, texture1);
            // DrawPrimitiveUP already clears stream zero. D3D8to9 1.13
            // rejects a null buffer, so rebind only an actual stream.
            if (stream) call(device, SetStreamSource, 0, stream, stride);
        }
        release(stream);
        release(depth);
        release(target);
    }
};

// White border passes both premultiplied RGB and alpha. The four clear
// texels in the middle preserve exactly what the game drew at the centre.
bool load_reticle(void* device) {
    if (FAILED(call(device, CreateTexture, 4, 4, 1, 0, argb, 1, &reticleTexture))) return false;
    Locked lock{};
    if (FAILED(call(reticleTexture, LockRect, 0, &lock, nullptr, 0))) return false;
    for (unsigned y=0; y<4; ++y) {
        auto row = reinterpret_cast<DWORD*>(lock.pixels+y*lock.pitch);
        for (unsigned x=0; x<4; ++x)
            row[x] = (x==0 || x==3 || y==0 || y==3) ? 0xffffffffu : 0;
    }
    return SUCCEEDED(call(reticleTexture, UnlockRect, 0));
}

void disable_reticle(void* device) {
    // Keep the normal, single-stage floor path on unsupported hardware.
    call(device, SetTextureStageState, 1, 1, 1);
    call(device, SetTextureStageState, 1, 4, 1);
    call(device, SetTextureStageState, 1, 24, 0);
    call(device, SetTextureStageState, 1, 11, 1);
    call(device, SetTexture, 1, nullptr);
    release(reticleTexture);
    reticleUnsupported = true;
}

bool mask_reticle(Saved& saved) {
    void* device = saved.device;
    Viewport view{};
    float p[16], t[16]{};
    if (FAILED(call(device, GetViewport, &view)) || !view.width || !view.height ||
        FAILED(call(device, GetTransform, 3, p)) ||
        FAILED(call(device, GetTransform, 17, saved.texture1))) return false;
    const bool first = !reticleTexture;
    if (first && !load_reticle(device)) return false;
    // Transform camera-space positions to (u*w, v*w, w). The central half
    // of the texture covers about three screen pixels at 1080p, even if
    // the floor recedes in perspective. Clamping keeps the rest white.
    float width = view.height * (3.25f/1080.f);
    if (width < 3.25f) width = 3.25f;
    const float sx = view.width/(4*width), sy = view.height/(4*width);
    for (unsigned i=0; i<16; i+=4) {
        t[i]   = .5f*p[i+3] + sx*p[i];
        t[i+1] = .5f*p[i+3] - sy*p[i+1];
        t[i+2] = p[i+3];
    }
    if (FAILED(call(device, SetTransform, 17, t))) return false; // TEXTURE1
    saved.changedTexture1 = true;
    if (FAILED(call(device, SetRenderState, 129, 0)) || // WRAP1
        FAILED(call(device, SetTexture, 1, reticleTexture)) ||
        FAILED(call(device, SetTextureStageState, 2, 1, 1)) ||
        FAILED(call(device, SetTextureStageState, 2, 4, 1))) return false;
    static constexpr DWORD states[][2] = {
        {11,0x20000}, {24,0x103}, // CAMERASPACEPOSITION, COUNT3 | PROJECTED
        {13,3}, {14,3}, {16,1}, {17,1}, {18,0}, {20,0}, // clamp, point, no mipmaps
        {2,2}, {3,1}, {5,2}, {6,1}, {28,1}, {4,4}, {1,4} // TEXTURE * CURRENT
    };
    for (auto& s : states)
        if (FAILED(call(device, SetTextureStageState, 1, s[0], s[1]))) return false;
    DWORD passes = 0;
    return !first || (SUCCEEDED(call(device, ValidateDevice, &passes)) && passes==1);
}

bool prepare(void* device) {
    struct State { DWORD id, value; };
    static constexpr State renderStates[] = {
        {8, 3}, {14, 0}, {15, 0},        // Solid, no Z writes or alpha test
        {19, 2}, {20, 6}, {22, 1},       // ONE, INVSRCALPHA, no culling
        {23, 4}, {27, 1}, {28, 0},       // LEQUAL, blending, no fog
        {29, 0}, {52, 0}, {128, 0},      // No specular, stencil, UV wrap
        {136, 1}, {137, 0}, {151, 0},    // Clip, no lighting or vertex blending
        {167, 0}, {168, 15}, {171, 1}    // No indexed blend, RGBA, ADD
    };
    static constexpr State textureStates[] = {
        {1, 2}, {2, 2}, {4, 2}, {5, 2}, // SELECTARG1 (texture) for color and alpha
        {11, 0}, {13, 3}, {14, 3},      // TEXCOORD0, clamp both axes
        {16, 2}, {17, 2}, {18, 0},      // Linear sampling without mips
        {24, 0}, {28, 1}                // No transform, result in CURRENT
    };
    for (auto state : renderStates)
        if (FAILED(call(device, SetRenderState, state.id, state.value)))
            return false;
    for (auto state : textureStates)
        if (FAILED(call(device, SetTextureStageState, 0, state.id, state.value)))
            return false;
    return SUCCEEDED(call(device, SetPixelShader, 0)) &&
           SUCCEEDED(call(device, SetTextureStageState, 1, 1, 1)) &&
           SUCCEEDED(call(device, SetTextureStageState, 1, 4, 1));
}

// Recompose just the changed face cells in original paint order. Clearing
// a growing layer before repaint avoids accumulation at high frame rates.
bool clear_cells(void* device, unsigned side, unsigned faces, const Atlas& atlas) {
    const unsigned cols = unsigned(std::ceil(std::sqrt(double(faces))));
    if (!cols) return false;
    RECT rects[96];
    unsigned n = 0;
    auto edge = [=](unsigned i) { return LONG((i*side + cols/2) / cols); };
    for (auto face : atlas.dirty) {
        if (face >= faces) return false;
        unsigned x = face % cols, y = face / cols;
        rects[n++] = {edge(x),edge(y),edge(x+1),edge(y+1)};
        if (n == 96) {
            if (FAILED(call(device, Clear, n, rects, 1, 0, 1.f, 0))) return false;
            n = 0;
        }
    }
    return !n || SUCCEEDED(call(device, Clear, n, rects, 1, 0, 1.f, 0));
}

bool paint(Saved& saved, Target& t, const StampVertex* stamps, unsigned count,
           unsigned faces, const Atlas* animation) {
    void* device = saved.device;
    void* surface = nullptr;
    if (FAILED(call(t.texture, GetSurfaceLevel, 0, &surface)))
        return false;
    saved.changedTarget = SUCCEEDED(call(device, SetRenderTarget, surface, nullptr));
    release(surface);
    unsigned side = t.side;
    Viewport viewport{0, 0, side, side, 0, 1};
    // Clip planes belong to the current room. Ignore them for the brush
    // pass, and restore them before drawing over the animated mesh.
    DWORD planes = 0;
    if (!saved.changedTarget || FAILED(call(device, SetViewport, &viewport)) ||
        FAILED(call(device, GetRenderState, 152, &planes)) ||
        (planes && FAILED(call(device, SetRenderState, 152, 0))) ||
        FAILED(call(device, SetRenderState, 7, 0)) || FAILED(call(device, SetRenderState, 47, 0)) ||
        FAILED(call(device, SetVertexShader, screenFvf)) || FAILED(call(device, SetTexture, 0, brushes)))
        return false;
    if (!t.written) {
        if (FAILED(call(device, Clear, 0, nullptr, 1, 0, 1.f, 0))) return false;
    } else if (animation && !animation->dirty.empty() && !clear_cells(device, side, faces, *animation)) {
        return false;
    }
    // Both RGB and alpha of a premultiplied stamp need the same weight.
    if (FAILED(call(device, SetTextureStageState, 0, 3, 0)) ||
        FAILED(call(device, SetTextureStageState, 0, 6, 0)) ||
        FAILED(call(device, SetTextureStageState, 0, 1, 4)) ||
        FAILED(call(device, SetTextureStageState, 0, 4, 4))) return false;
    // Work in bounded batches even after a lost device. D3D8 addresses
    // pixel centres at integer coordinates, hence the half-texel offset.
    constexpr unsigned batch = 3 * 128;
    ScreenVertex tmp[batch];
    unsigned n = 0;
    auto flush = [&]() {
        if (n && FAILED(call(device, DrawPrimitiveUP, 4, n / 3, tmp, UINT(sizeof(ScreenVertex))))) return false;
        n = 0;
        return true;
    };
    auto emit = [&](unsigned first, unsigned end, unsigned opacity) {
        if (!opacity) return true;
        const DWORD weight = 0x01010101u * opacity;
        for (unsigned i = first; i < end; ++i) {
            const auto& s = stamps[i];
            tmp[n++] = {s.x * side - .5f, s.y * side - .5f, .5f, 1.f, weight, s.u, s.v};
            if (n == batch && !flush()) return false;
        }
        return true;
    };
    if (animation && (animation->fixedOpacity || !animation->fades.empty() || !animation->dirty.empty())) {
        unsigned start = 0;
        for (const auto& g : animation->groups) {
            unsigned end = start + g.vertices;
            if (end > count || g.vertices % 3) return false;
            if (start >= t.written || (g.face < animation->changed.size() && animation->changed[g.face]))
                if (!emit(start,end,g.opacity)) return false;
            start = end;
        }
        if (start != count) return false;
    } else if (!emit(t.written,count,255)) return false;
    if (!flush() || FAILED(call(device, SetTextureStageState, 0, 1, 2)) ||
        FAILED(call(device, SetTextureStageState, 0, 4, 2))) return false;
    t.written = count;
    return saved.restore_target() && (!planes || SUCCEEDED(call(device, SetRenderState, 152, planes)));
}

} // namespace

bool render_pools(void* device, const PoolVertex* vertices, unsigned count, const float* world,
                  const PoolVertex* prints, unsigned printCount, bool protectReticle,
                  const PoolVertex* shadows, unsigned shadowCount) {
    const bool blood = count || printCount;
    if (!device || (!blood && !shadowCount) || count%3 || printCount%3 || shadowCount%3 ||
        (count && !vertices) || (printCount && !prints) || (shadowCount && !shadows)) return false;
    use_device(device);
    Saved saved{device};
    if (!saved.capture(false) || !saved.depth) return false;
    // Never draw the carrier triangles unmasked. Retry a failed upload
    // after device Reset instead of allocating again on each camera draw.
    if (blood && !dragAttempted) {
        dragAttempted = true;
        load_drag(device);
    }
    if (shadowCount && !shadowAttempted) {
        shadowAttempted = true;
        load_shadow(device);
    }
    if (!(blood && dragTexture) && !(shadowCount && shadowTexture)) return false;
    if (!prepare(device)) return false;

    // At scene end the previous room object can still have
    // its local clip planes enabled. The completed scene's depth buffer
    // already occludes the level-space floor. Saved restores these planes.
    DWORD planes = 0;
    if (SUCCEEDED(call(device, GetRenderState, 152, &planes)) && planes &&
        FAILED(call(device, SetRenderState, 152, 0))) return false;

    // Interpolate the feathered rim and the darker interior directly.
    // DESTCOLOR keeps the floor lighting under the blood, including in
    // full shadow. The mesh already sits slightly above its support.
    // Keep ZBIAS at zero so it cannot jump in front of nearby thin props.
    constexpr DWORD xyzDiffuseUv = 0x142;
    if (FAILED(call(device, SetRenderState, 7, 1)) ||     // Z enabled, LEQUAL from prepare
        FAILED(call(device, SetRenderState, 9, 2)) ||     // Gouraud
        FAILED(call(device, SetRenderState, 19, 9)) ||    // DESTCOLOR, INVSRCALPHA
        FAILED(call(device, SetRenderState, 47, 0)) ||
        FAILED(call(device, SetRenderState, 168, 7)) ||   // RGB only
        FAILED(call(device, SetVertexShader, xyzDiffuseUv)) ||
        FAILED(call(device, SetTransform, 256, world ? world : identity)) ||
        FAILED(call(device, SetTextureStageState, 0, 1, 4)) ||   // MODULATE texture * diffuse
        FAILED(call(device, SetTextureStageState, 0, 3, 0)) ||   // COLORARG2 = DIFFUSE
        FAILED(call(device, SetTextureStageState, 0, 4, 4)) ||
        FAILED(call(device, SetTextureStageState, 0, 6, 0)) ||   // ALPHAARG2 = DIFFUSE
        FAILED(call(device, SetTextureStageState, 0, 19, 0)) ||  // no inherited LOD bias
        FAILED(call(device, SetTextureStageState, 0, 20, 0)))    // start at full resolution
        return false;
    // Validate the projected stage once, after the first successful bind.
    // A missing texture must only suppress its own geometry.
    bool masked = false, drawn = false;
    auto bind = [&](void* texture) {
        if (!texture || FAILED(call(device, SetTexture, 0, texture))) return false;
        if (protectReticle && !masked && !reticleUnsupported) {
            masked = mask_reticle(saved);
            if (!masked) disable_reticle(device);
        }
        return true;
    };
    auto draw = [device,&masked,&drawn](const PoolVertex* v, unsigned size) {
        constexpr unsigned batch = 3 * 1024;
        while (size) {
            unsigned n = size < batch ? size : batch;
            if (FAILED(call(device, DrawPrimitiveUP, 4, n / 3, v, UINT(sizeof(PoolVertex))))) {
                if (!masked) return;
                disable_reticle(device);
                masked = false;
                continue; // retry just this batch without the optional mask
            }
            drawn = true; // never multiply a submitted batch twice on a partial failure
            v += n;
            size -= n;
        }
    };
    // Both shadow layers need just one draw with the linear
    // sampler from prepare(). Only the drag atlas uses trilinear filtering.
    if (shadowCount && bind(shadowTexture)) draw(shadows,shadowCount);
    if (blood && SUCCEEDED(call(device, SetTextureStageState, 0, 18, 2)) && bind(dragTexture)) {
        draw(vertices,count);
        draw(prints,printCount);
    }
    return drawn;
}

bool render_floor_once(void* device, const PoolVertex* vertices, unsigned count, const float* world,
                       const PoolVertex* prints, unsigned printCount, bool protectReticle,
                       const PoolVertex* shadows, unsigned shadowCount) {
    if (!device) return false;
    use_device(device);
    Viewport view{};
    void* target = nullptr;
    if (FAILED(call(device, GetViewport, &view)) ||
        FAILED(call(device, GetRenderTarget, &target)) || !target) return false;

    // Multiplicative stains darken again on every draw. Do not key by
    // camera, room, projection or simulation time (which stops on pause).
    FloorView* slot = nullptr;
    for (auto& f : floorViews) {
        if (!f.target) {
            slot = &f;
            break;
        }
        if (f.target == target && f.view.x == view.x && f.view.y == view.y &&
            f.view.width == view.width && f.view.height == view.height) {
            release(target);
            ++repeatedFloorViews;
            return true;
        }
    }
    const bool drawn = render_pools(device,vertices,count,world,prints,printCount,protectReticle,
                                    shadows,shadowCount);
    if (drawn && slot) *slot = {target,view};
    else release(target);
    return drawn;
}

unsigned render_present() {
    const unsigned skipped = repeatedFloorViews;
    repeatedFloorViews = 0;
    for (auto& f : floorViews) {
        if (!f.target) break;
        release(f.target);
    }
    return skipped;
}

bool render(void* device, unsigned token,
            const LayerVertex* layer, unsigned vertices,
            const StampVertex* stamps, unsigned stampVertices, const float* world, unsigned triangles,
            bool player, Atlas* animation) {
    if (!device || !layer || !vertices || vertices % 3 || !stamps || !stampVertices || stampVertices % 3)
        return false;
    use_device(device);
    if (!brushes && !load_brushes(device))
        return false;
    Target* t = get_target(device, token, triangles ? triangles : vertices / 3);
    if (!t)
        return false;
    if (stampVertices < t->written)
        t->written = 0;
    Saved saved{device};
    const bool repaint = stampVertices > t->written || (animation && !animation->dirty.empty());
    if (!saved.capture(repaint) || !prepare(device))
        return false;
    if (repaint) {
        if (!paint(saved, *t, stamps, stampVertices, triangles ? triangles : vertices/3, animation)) {
            t->written = 0;
            return false;
        }
        if (animation) animation->clean();
    }
    if (player) saved.offset_player(layer, vertices, world ? world : identity);
    // Only the composite uses DESTCOLOR / INVSRCALPHA. The premultiplied
    // target modulates the already lit surface by (1 - alpha + rgb).
    // No glow in shadows, no extra pass, no change to scene alpha or Z.
    return SUCCEEDED(call(device, SetRenderState, 19, 9)) &&
           SUCCEEDED(call(device, SetRenderState, 168, 7)) &&
           SUCCEEDED(call(device, SetRenderState, 7, saved.depth ? 1 : 0)) &&
           SUCCEEDED(call(device, SetRenderState, 47, saved.changedProjection ? 0 : 1)) &&
           SUCCEEDED(call(device, SetVertexShader, identityFvf)) &&
           SUCCEEDED(call(device, SetTransform, 256, world ? world : identity)) &&
           SUCCEEDED(call(device, SetTexture, 0, t->texture)) &&
           SUCCEEDED(call(device, DrawPrimitiveUP, 4, vertices / 3, layer, UINT(sizeof(LayerVertex))));
}

void render_forget(unsigned token) {
    for (auto& t : targets)
        if (t.token == token)
            t.clear();
}

void set_wound_colors(bool richerBlood, bool strongerBurns) {
    if (richBlood == richerBlood && strongBurns == strongerBurns) return;
    richBlood = richerBlood;
    strongBurns = strongerBurns;
    clear_art();
}

void render_reset() {
    render_present();
    clear_art();
    release(dragTexture);
    release(shadowTexture);
    release(reticleTexture);
    reticleUnsupported = false;
    dragAttempted = false;
    shadowAttempted = false;
    activeDevice = nullptr;
}

} // namespace wounds
