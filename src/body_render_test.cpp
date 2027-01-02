// Exercise the real Direct3D 8 device in a hidden window without any image resources.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "body_render.h"
#include "body_drag.h"
#include "body_atlas.h"
#include "body_caliber.h"
#include "body_scorch.h"
#include "body_bruise.h"
#include "body_trickle.h"
#include "body_light.h"

static void check(bool passed, const char* message, int line) {
    if (!passed) {
        std::fprintf(stderr, "body_render_test:%d FAIL %s\n", line, message);
        std::exit(1);
    }
}
#define CHECK(x) check(!!(x), #x, __LINE__)

template<typename... Args>
static HRESULT call(void* p, int slot, Args... args) {
    using Fn = HRESULT (WINAPI*)(void*, Args...);
    return reinterpret_cast<Fn>((*static_cast<void***>(p))[slot])(p, args...);
}

static void check_lights(void* device) {
    using namespace wounds::lighting;
    // Sample a disabled slot just as the renderer does between draws.
    Light key{};
    key.type = directional;
    key.direction[0] = .8f;
    key.direction[1] = -.6f;
    key.diffuse[0] = 1;
    const float room[] = {0,0,-1, 0,1,0, 1,0,0, 21,3,-7};
    const float center[] = {21,3,-7};
    for (unsigned kind : {directional,point,spot}) {
        key.type = kind;
        key.range = 10;
        key.attenuation[0] = 1;
        key.position[0] = -4;
        key.position[1] = 3;
        key.phi = 1;
        key.theta = .5f;
        key.falloff = 1;
        CHECK(SUCCEEDED(call(device,44,2,&key)));
        CHECK(SUCCEEDED(call(device,46,2,FALSE)));
        Light got{};
        float ray[3];
        CHECK(wounds::lighting::read(device,2,got) && got.type == kind);
        CHECK(to_level(got,room) && cast(got,center,ray));
        CHECK(std::abs(ray[0])<.001f && std::abs(ray[1]+.6f)<.001f && std::abs(ray[2]+.8f)<.001f);
        BOOL enabled = TRUE;
        CHECK(SUCCEEDED(call(device,47,2,&enabled)) && !enabled);
    }
    std::puts("Shadow lights: D3D8 directional, point, spot, room rotation and untouched slot OK");
}

static void release(void* object) {
    using Release = ULONG (WINAPI*)(void*);
    if (object)
        reinterpret_cast<Release>((*static_cast<void***>(object))[2])(object);
}

struct Presentation {
    DWORD width, height, format, count, samples, swap;
    HWND window;
    DWORD windowed, autoDepth, depth, flags, refresh, interval;
};
struct Locked { int pitch; BYTE* pixels; };
struct Viewport { DWORD x, y, width, height; float minZ, maxZ; };
constexpr DWORD background = 0xffe6edf2;
static wounds::StampVertex marks[12];
static BYTE trickleAlpha;

static void prepare_brush() {
    for (unsigned i = 0; i < 3; ++i) {
        const auto& a = wounds::brushRegions[i];
        const auto& b = wounds::brushRegions[wounds::berettaBrush+i];
        CHECK(a.x == b.x && a.y == b.y && a.radius == b.radius && a.along == b.along);
        CHECK(a.left == b.left && a.right == b.right && a.top == b.top && a.bottom == b.bottom);
    }
    const auto& strip = wounds::brushRegions[3];
    CHECK(strip.x == 186.75f && strip.y == 188.5f && strip.radius == 54 && strip.along == .1f);
    CHECK(strip.left == 147 && strip.right == 227 && strip.top == 185 && strip.bottom == 192);
    auto alpha = [](int x, int y) { return wounds::trickle_pixel(x,y) >> 24; };
    CHECK(alpha(186,188) == 248);
    for (int y = 185; y < 192; ++y) {
        CHECK(!alpha(146,y) && !alpha(227,y));
        for (int x = 147; x < 226; ++x) {
            int change = int(alpha(x+1,y)) - int(alpha(x,y));
            CHECK(std::abs(change) <= 10 && (x < 186 ? change >= 0 : change <= 0));
        }
    }
    CHECK(!alpha(186,184) && !alpha(186,192));
    CHECK(alpha(186,185) == alpha(186,191) && alpha(186,185) > 140 && alpha(186,185) < 200);
    // Painting this half-covered side texel twice is visibly different.
    trickleAlpha = BYTE(alpha(165,188));
    CHECK(trickleAlpha == 128);
    float u = 165.5f / wounds::brushWidth, v = 188.5f / wounds::brushHeight;
    for (int i = 0; i < 2; ++i) {
        float x = i * .5f;
        wounds::StampVertex quad[] = {
            {x,0,u,v},{x+.5f,0,u,v},{x,1,u,v},
            {x,1,u,v},{x+.5f,0,u,v},{x+.5f,1,u,v}
        };
        std::memcpy(&marks[6 * i], quad, sizeof quad);
    }
}

static DWORD stained(DWORD base) {
    auto premult = [](unsigned c) { return (c * trickleAlpha + 127) / 255; };
    unsigned ink = wounds::blood_tint((unsigned(trickleAlpha) << 24) | (premult(101) << 16) |
                                  (premult(13) << 8) | premult(18));
    DWORD result = base & 0xff000000;
    for (int c = 0; c < 3; ++c) {
        int lit = (base >> (8 * c)) & 255;
        unsigned factor = 255 - trickleAlpha + ((ink >> (8*c)) & 255);
        result |= ((lit * factor + 127) / 255) << (8 * c);
    }
    return result;
}

static void check_color(DWORD actual, DWORD expected) {
    CHECK((actual & 0xff000000) == (expected & 0xff000000));
    for (int c = 0; c < 24; c += 8)
        CHECK(std::abs(int(actual >> c & 255) - int(expected >> c & 255)) <= 3);
}

static DWORD on_grey(DWORD src) {
    DWORD expected = 0x7f000000;
    for (int shift = 0; shift < 24; shift += 8) {
        DWORD rgb = (src >> shift) & 255, alpha = src >> 24;
        CHECK(rgb <= alpha);
        expected |= ((192 * (255 - alpha + rgb) + 127) / 255) << shift;
    }
    return expected;
}

// The original page now contains only the strip and nine pellet masks.
// Check every unused pixel for stale texture data, including the guard.
static void check_trickle(const Locked& lock, bool richer) {
    const auto& strip = wounds::brushRegions[3];
    for (int y = 0; y < 256; ++y) {
        auto row = reinterpret_cast<const DWORD*>(lock.pixels + y*lock.pitch);
        for (int x = 0; x < 256; ++x) {
            bool pellet = false;
            for (unsigned i = wounds::pelletMid; i < wounds::berettaBrush; ++i) {
                const auto& b = wounds::brushRegions[i];
                if (x >= b.left-1 && x < b.right+1 && y >= b.top-1 && y < b.bottom+1) {
                    pellet = true;
                    break;
                }
            }
            if (pellet) continue;
            unsigned src = wounds::trickle_pixel(x,y);
            if (x < strip.left || x >= strip.right || y < strip.top || y >= strip.bottom)
                CHECK(!src && row[x] == 0x7fc0c0c0);
            else
                check_color(row[x], on_grey(richer ? wounds::blood_tint(src) : src));
        }
    }
}

// Check every source pixel after both D3D passes. Detect page swaps,
// bleed between cells, extra premultiplication or repeated variants.
template<typename Pixel>
static void check_cells(const Locked& lock, unsigned x0, unsigned y0, unsigned size,
                        unsigned slots, unsigned used, Pixel pixel,
                        unsigned* puncture = nullptr, const unsigned* layout = nullptr) {
    auto row = [&](unsigned cell, unsigned y) {
        if (layout) cell = layout[cell];
        auto data = lock.pixels + (y0 + (cell/4)*size + y)*lock.pitch;
        return reinterpret_cast<const DWORD*>(data) + x0 + (cell%4)*size;
    };
    for (unsigned cell = 0; cell < slots; ++cell) {
        unsigned ink = 0;
        for (unsigned y = 0; y < size; ++y) {
            const auto* actual = row(cell, y);
            for (unsigned x = 0; x < size; ++x) {
                DWORD expected = on_grey(pixel(cell,int(x),int(y)));
                check_color(actual[x], expected);
                if (puncture && cell < used && ((actual[x] >> 16) & 255) < 30) ++puncture[cell];
                if (actual[x] != 0x7fc0c0c0) ++ink;
            }
        }
        CHECK(cell >= used ? !ink : ink > 0);
        if (cell >= used) continue;
        for (unsigned prev = 0; prev < cell; ++prev) {
            unsigned y = 0;
            while (y < size && !std::memcmp(row(cell,y), row(prev,y), size*sizeof(DWORD))) ++y;
            CHECK(y < size);
        }
    }
}

static void check_calibers(const Locked& lock, bool richer) {
    unsigned puncture[15]{};
    check_cells(lock, 256, 0, 64, 15, 15, [=](unsigned cell, int x, int y) {
        unsigned c = wounds::caliber_pixel(cell,x,y);
        return richer ? wounds::blood_tint(c) : c;
    }, puncture);
    check_cells(lock, 448, 192, 64, 1, 1, [=](unsigned, int x, int y) {
        unsigned c = wounds::soak_pixel(x,y);
        CHECK((c >> 24) <= 94);
        if (x < 2 || y < 2 || x >= 62 || y >= 62 ||
            (x >= 29 && x <= 34 && y >= 29 && y <= 34)) CHECK(c == 0);
        return richer ? wounds::blood_tint(c) : c;
    });
    // Measure the dark opening itself, excluding the differently shaped
    // stains. Eagle and sniper holes must be bigger even before scaling.
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(puncture[i] && puncture[3+i]);
        CHECK(puncture[9+i] > puncture[i] && puncture[9+i] > puncture[3+i]);
        CHECK(puncture[12+i] > puncture[9+i]);
    }
}

struct Sheet {
    std::vector<DWORD> lit;
    unsigned charOnDark = 0;
};

// Exercise the real append-only blend. Apply a matching older bruise
// twice without clearing the first red mark or changing its position.
static void check_bruise_age(void* device, void* rt, void* back,
                             const wounds::LayerVertex* layer, const wounds::StampVertex (&quad)[6]) {
    std::vector<wounds::StampVertex> stamps;
    int hue[3][6]{}, area[6]{};
    for (unsigned stage = 0; stage < 3; ++stage) {
        for (unsigned i = 0; i < 6; ++i) {
            const auto& brush = wounds::brushRegions[(stage ? wounds::pipeBrush : wounds::freshPipeBrush) + i];
            const auto& old = wounds::brushRegions[wounds::pipeBrush + i];
            CHECK(brush.radius * (stage ? 1 : 2) == old.radius);
            for (auto v : quad) {
                float u = brush.left + v.u*(brush.right - brush.left);
                float w = brush.top + v.v*(brush.bottom - brush.top);
                CHECK((u-brush.x)*(stage ? 1 : 2) == (v.u-.5f)*62);
                CHECK((w-brush.y)*(stage ? 1 : 2) == (v.v-.5f)*62);
                stamps.push_back({(64+i*76 + (v.x-.5f)*62)/512, (64+(v.y-.5f)*62)/512, u/512,w/512});
            }
        }
        CHECK(SUCCEEDED(call(device,31,rt,nullptr)));
        CHECK(SUCCEEDED(call(device,36,0,nullptr,1,0x7fc0c0c0,1.f,0)));
        CHECK(SUCCEEDED(call(device,34)));
        CHECK(wounds::render(device,6,layer,6,stamps.data(),unsigned(stamps.size())));
        CHECK(SUCCEEDED(call(device,35)));
        CHECK(SUCCEEDED(call(device,31,back,nullptr)));
        Locked lock{};
        CHECK(SUCCEEDED(call(rt,9,&lock,nullptr,0x10)));
        for (unsigned i = 0; i < 6; ++i) {
            int along = 0, across = 0, outer = 0, inner = 0;
            auto& shape = wounds::bruise_art::shapes[i];
            for (int y = -31; y < 31; ++y) for (int x = -31; x < 31; ++x) {
                auto p = lock.pixels + (64+y)*lock.pitch + (64+76*i+x)*4;
                CHECK(p[3] == 127 && p[0] <= 192 && p[1] <= 192 && p[2] <= 192);
                hue[stage][i] += p[2] - p[0];
                if (!stage) {
                    if (p[2] - p[1] > 28) ++area[i];
                    float u = shape.c*(x+.5f) + shape.s*(y+.5f);
                    float v = shape.c*(y+.5f) - shape.s*(x+.5f);
                    along += int(u*u*(192-p[1]));
                    across += int(v*v*(192-p[1]));
                    if (x == 0 && y == 0) inner = p[2];
                    if (p[2]-p[1] > 28 && p[2] > outer) outer = p[2];
                }
            }
            if (!stage) {
                CHECK(area[i] > 220 && hue[stage][i] > 15000);
                CHECK(outer > inner + 25 && inner > 50);
                CHECK(along > across && (i >= 3 || along > 3*across));
                if (i >= 3) CHECK(area[i] * 4 > 5 * area[i-3]);
            } else CHECK(hue[stage][i] < hue[stage-1][i]);
        }
        CHECK(SUCCEEDED(call(rt,10)));
    }
    wounds::render_forget(6);
}

// Draw a one-to-one contact sheet on a lit grey surface.
static Sheet check_punctures(void* device, bool richer = true, bool stronger = true, bool aging = false) {
    Sheet sheet;
    constexpr float l = -1.f - 1.f/512, r = 1.f - 1.f/512;
    constexpr float t = 1.f + 1.f/512, b = -1.f + 1.f/512;
    constexpr wounds::LayerVertex layer[] = {
        {l,t,.5f,0,0},{r,t,.5f,1,0},{l,b,.5f,0,1},
        {l,b,.5f,0,1},{r,t,.5f,1,0},{r,b,.5f,1,1}
    };
    constexpr wounds::StampVertex atlas[] = {
        {0,0,0,0},{1,0,1,0},{0,1,0,1},
        {0,1,0,1},{1,0,1,0},{1,1,1,1}
    };
    void *back = nullptr, *rt = nullptr;
    CHECK(SUCCEEDED(call(device, 32, &back)));
    CHECK(SUCCEEDED(call(device, 25, 512, 512, 21, 0, TRUE, &rt)));
    CHECK(SUCCEEDED(call(device, 31, rt, nullptr)));
    CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 1, 0x7fc0c0c0, 1.f, 0)));
    CHECK(SUCCEEDED(call(device, 34)));
    CHECK(wounds::render(device, 5, layer, 6, atlas, 6));
    CHECK(SUCCEEDED(call(device, 35)));
    void* held = nullptr;
    UINT stride = 0;
    CHECK(SUCCEEDED(call(device, 84, 0, &held, &stride)) && !held);
    CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
    Locked lock{};
    CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
    sheet.lit.resize(512 * 512);
    for (unsigned y = 0; y < 512; ++y)
        std::memcpy(&sheet.lit[y*512], lock.pixels + y*lock.pitch, 512*sizeof(DWORD));
    check_trickle(lock, richer);
    check_calibers(lock, richer);
    check_cells(lock, 0, 256, 128, 6, 6, [=](unsigned cell, int x, int y) {
        return wounds::scorch_pixel(cell,x,y,richer,stronger);
    });
    // The fourth 64-square cell in each weapon block contains three
    // fresh impressions. Only their two 32-square padding cells are empty.
    constexpr unsigned bruises[] = {0, 1, 4, 2, 3, 6};
    check_cells(lock, 256, 384, 64, 6, 6, wounds::bruise_pixel, nullptr, bruises);
    constexpr unsigned fresh[] = {0, 1, 4, 5};
    for (unsigned weapon = 0; weapon < 2; ++weapon)
        check_cells(lock, 320 + weapon*128, 448, 32, 4, 3, [=](unsigned i, int x, int y) {
            return i < 3 ? wounds::bruise_pixel(i+6+weapon*3,x,y) : 0u;
        }, nullptr, fresh);
    auto pixel = [&](float x, float y) { return lock.pixels + int(y)*lock.pitch + int(x)*4; };
    // Sample all nine silhouettes on the actual device. The irregular
    // close-range tears cover more texels than the long-range pinholes.
    BYTE shape[9][32*32]{};
    int coverage[9]{};
    for (int i = 0; i < 9; ++i) {
        const auto& brush = wounds::brushRegions[wounds::pelletMid+i];
        auto centre = pixel(brush.x, brush.y);
        CHECK(centre[3] == 127 && centre[2] < 25 && centre[1] < 9);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                BYTE visible = pixel(brush.left+x, brush.top+y)[1] < 120;
                shape[i][y*32+x] = visible;
                coverage[i] += visible;
            }
        for (int j = 0; j < i; ++j)
            CHECK(std::memcmp(shape[i], shape[j], sizeof shape[i]) != 0);
    }
    // At 20 texels per 20 cm edge, the centre of an 8 mm mark can
    // lie halfway between texels on both axes. At least one surrounding
    // sample (about 5.6 brush pixels from either axis) must retain ink.
    for (unsigned i = wounds::pelletFar; i < wounds::pelletFar + 3; ++i) {
        const auto& brush = wounds::brushRegions[i];
        bool visible = false;
        for (float dx : {-6.f,5.f})
            for (float dy : {-6.f,5.f})
                visible |= pixel(brush.x + dx, brush.y + dy)[1] < 152;
        CHECK(visible);
    }
    // Each mid-range pellet has its own isolated fleck. Inspect
    // all three locations to catch a repeated mask or bleed from the drop.
    constexpr int flecks[] = {-8,12,-2};
    for (int i = 0; i < 3; ++i) {
        CHECK(coverage[i+3] > coverage[i] && coverage[i] > coverage[i+6]);
        const auto& brush = wounds::brushRegions[wounds::pelletMid+i];
        for (int j = 0; j < 3; ++j) {
            auto p = pixel(brush.x + flecks[j], brush.y - 15);
            if (i == j) CHECK(p[2] > p[1] + 10 && p[1] < 110);
            else CHECK(p[2] == 192 && p[1] == 192 && p[0] == 192);
        }
    }
    CHECK(SUCCEEDED(call(rt, 10)));
    // Replay the same fully painted atlas on dark cloth. Neither the lip
    // nor the heavily overlapping trickles may emit red in a shadow.
    for (DWORD bg : {0x5a141313u, 0x7f000000u}) {
        CHECK(SUCCEEDED(call(device, 31, rt, nullptr)));
        CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 1, bg, 1.f, 0)));
        CHECK(SUCCEEDED(call(device, 34)));
        CHECK(wounds::render(device, 5, layer, 6, atlas, 6));
        CHECK(SUCCEEDED(call(device, 35)));
        CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
        CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
        for (int y = 0; y < 512; ++y) {
            for (int x = 0; x < 512; ++x) {
                auto p = lock.pixels + y*lock.pitch + x*4;
                CHECK(p[3] == (bg >> 24));
                for (int c = 0; c < 3; ++c)
                    CHECK(p[c] <= ((bg >> (c*8)) & 255));
                if ((bg & 255) && y >= 256 && y < 384 && x < 384)
                    sheet.charOnDark += 58 - p[0] - p[1] - p[2];
            }
        }
        auto flow = pixel(wounds::brushRegions[3].x, wounds::brushRegions[3].y);
        if (bg & 255) {
            CHECK(flow[2] >= 6 && flow[2] <= 10 && flow[1] <= 3 && flow[0] <= 4);
            for (unsigned i = wounds::pelletMid; i < wounds::burnBrush; ++i) {
                const auto& brush = wounds::brushRegions[i];
                auto centre = pixel(brush.x, brush.y);
                CHECK(centre[2] < 4 && centre[1] < 2);
            }
            // Partially transparent burns and bruises must reflect the
            // underlying surface without acquiring a bullet hole.
            for (unsigned i = wounds::burnBrush; i < wounds::brushCount; ++i) {
                if (i == wounds::soakBrush) continue;
                const auto& brush = wounds::brushRegions[i];
                auto centre = pixel(brush.x, brush.y);
                DWORD src = i < wounds::pipeBrush ? wounds::scorch_pixel(i - wounds::burnBrush, 64, 64, richer, stronger)
                          : i < wounds::freshPipeBrush ? wounds::bruise_pixel(i - wounds::pipeBrush, 32, 32)
                                                   : wounds::bruise_pixel(6 + i - wounds::freshPipeBrush, 16, 16);
                for (int c = 0; c < 3; ++c) {
                    int lit = (bg >> (c*8)) & 255;
                    int factor = 255 - (src >> 24) + ((src >> (c*8)) & 255);
                    CHECK(std::abs(centre[c] - (lit*factor + 127)/255) <= 1);
                }
            }
        }
        CHECK(SUCCEEDED(call(rt, 10)));
    }
    if (aging) check_bruise_age(device,rt,back,layer,atlas);
    release(rt);
    release(back);
    return sheet;
}

static void check_wound_colors(void* device) {
    // Same token, same history. Every mode change must repaint the
    // existing target with the new brushes. Neither affects bruises.
    auto both = check_punctures(device,true,true,true);
    wounds::set_wound_colors(false, false);
    auto original = check_punctures(device, false, false);
    wounds::set_wound_colors(true, false);
    auto blood = check_punctures(device, true, false);
    wounds::set_wound_colors(false, true);
    auto burns = check_punctures(device, false, true);
    wounds::set_wound_colors(true, true);
    CHECK(both.lit == check_punctures(device).lit);
    unsigned red[2]{}, lifted[2]{}, charOnLight = 0, moreChar = 0;
    unsigned crust[3]{}, rim[3]{};
    for (unsigned i = 0; i < 512*512; ++i) {
        unsigned x = i%512, y = i/512;
        DWORD a = original.lit[i], b = both.lit[i];
        if (y >= 256 && y < 384 && x < 384) {
            CHECK(a == blood.lit[i] && b == burns.lit[i]);
            unsigned r = (b >> 16) & 255, g = (b >> 8) & 255, blue = b & 255;
            crust[x/128] += r < 22 && g < 22 && blue < 22;
            rim[x/128] += r > g + 40 && g > blue + 8 && g < 103;
            for (unsigned shift : {0,8,16}) {
                charOnLight += 192 - ((a >> shift) & 255);
                moreChar += 192 - ((b >> shift) & 255);
            }
            continue;
        }
        CHECK(a == burns.lit[i] && b == blood.lit[i]);
        if (y >= 384 && x >= 256) CHECK(a == b);
        CHECK((a & 0xff0000ff) == (b & 0xff0000ff));
        unsigned r = (a >> 16) & 255, g = (a >> 8) & 255, br = (b >> 16) & 255;
        CHECK(br >= r && br*100 <= r*114 + 200);
        if (r < 25 || (y >= 256 && r <= g)) CHECK(a == b);
        if (r >= 40 && r < 110 && g < 40 && r > g + 25) {
            red[y >= 256] += r;
            lifted[y >= 256] += br;
        }
    }
    std::printf("Wounds: dense blood +%.1f%% red, cuts +%.1f%% red, burn contrast +%.1f%% light / +%.1f%% dark\n",
                100.*lifted[0]/red[0]-100, 100.*lifted[1]/red[1]-100,
                100.*moreChar/charOnLight-100, 100.*both.charOnDark/original.charOnDark-100);
    for (unsigned i = 0; i < 2; ++i)
        CHECK(red[i] && 100*lifted[i] >= 110*red[i] && 100*lifted[i] <= 113*red[i]);
    CHECK(100*moreChar > 110*charOnLight);
    CHECK(100*both.charOnDark > 110*original.charOnDark);
    // Both black crust and a distinct amber border on each lit sample.
    for (unsigned i = 0; i < 3; ++i) CHECK(crust[i] > 2800 && rim[i] > 800);
}

enum class Scene { normal, occluded, clipped, shifted };

static void draw(void* device, unsigned token, int first, int n, bool left, bool right, Scene scene = Scene::normal) {
    static const wounds::LayerVertex layer[] = {
        {-1,1,.5f,0,0},{1,1,.5f,1,0},{-1,-1,.5f,0,1},
        {-1,-1,.5f,0,1},{1,1,.5f,1,0},{1,-1,.5f,1,1}
    };
    void *rt = nullptr, *depth = nullptr, *back = nullptr, *stream = nullptr;
    CHECK(SUCCEEDED(call(device, 32, &back)));
    CHECK(SUCCEEDED(call(device, 25, 96, 96, 21, 0, TRUE, &rt)));
    CHECK(SUCCEEDED(call(device, 26, 96, 96, 80, 0, &depth))); // D16
    CHECK(SUCCEEDED(call(device, 31, rt, depth)));
    CHECK(SUCCEEDED(call(device, 23, 128, 0, 0x102, 1, &stream)));
    DWORD initial = 0;
    CHECK(SUCCEEDED(call(device, 57, 1, &initial)));
    CHECK(SUCCEEDED(call(device, 83, 0, stream, 20)));
    Viewport view{8,8,80,80,0,1}, actual{};
    float world[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 4,0,0,1}, current[16]{};
    CHECK(SUCCEEDED(call(device, 37, 256, world)));
    CHECK(SUCCEEDED(call(device, 40, &view)));
    CHECK(SUCCEEDED(call(device, 50, 19, 5))); // SRCALPHA
    CHECK(SUCCEEDED(call(device, 50, 168, 15)));
    CHECK(SUCCEEDED(call(device, 50, 22, 3))); // CULL_CCW
    DWORD originalBias = 0;
    CHECK(SUCCEEDED(call(device, 50, 47, (token & 1) ? 0u : 2u)));
    CHECK(SUCCEEDED(call(device, 51, 47, &originalBias)));
    float plane[] = {1, 0, 0, 0};
    DWORD planes = scene == Scene::clipped ? 1 : 0;
    if (planes) CHECK(SUCCEEDED(call(device, 48, 0, plane)));
    CHECK(SUCCEEDED(call(device, 50, 152, planes)));
    CHECK(SUCCEEDED(call(device, 63, 0, 13, 1))); // ADDRESSU = WRAP
    CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 3, background, scene == Scene::occluded ? .1f : 1.f, 0)));
    CHECK(SUCCEEDED(call(device, 34)));
    float shifted[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 1,0,0,1};
    CHECK(wounds::render(device, token, layer, 6, marks + first, n,
                     scene == Scene::shifted ? shifted : nullptr, token == 2 ? 1100 : 2));
    CHECK(SUCCEEDED(call(device, 35)));

    void* held = nullptr;
    DWORD value = 0;
    CHECK(SUCCEEDED(call(device, 32, &held)) && held == rt);
    release(held);
    CHECK(SUCCEEDED(call(device, 33, &held)) && held == depth);
    release(held);
    CHECK(SUCCEEDED(call(device, 84, 0, &held, &value)) && held == stream && value == 20);
    release(held);
    CHECK(SUCCEEDED(call(device, 41, &actual)) && !std::memcmp(&actual, &view, sizeof view));
    CHECK(SUCCEEDED(call(device, 38, 256, current)) && !std::memcmp(current, world, sizeof world));
    CHECK(SUCCEEDED(call(device, 51, 19, &value)) && value == 5);
    CHECK(SUCCEEDED(call(device, 51, 168, &value)) && value == 15);
    CHECK(SUCCEEDED(call(device, 51, 22, &value)) && value == 3);
    CHECK(SUCCEEDED(call(device, 51, 47, &value)) && value == originalBias);
    CHECK(SUCCEEDED(call(device, 51, 152, &value)) && value == planes);
    CHECK(SUCCEEDED(call(device, 62, 0, 13, &value)) && value == 1);
    CHECK(SUCCEEDED(call(device, 60, 0, &held)) && !held);
    // Restore the initially empty stream without calling SetStreamSource
    // with a null buffer (unsupported by D3D8to9 1.13).
    CHECK(SUCCEEDED(call(device, 54, initial)));
    CHECK(SUCCEEDED(call(device, 56, initial)));
    CHECK(SUCCEEDED(call(device, 84, 0, &held, &value)) && !held);
    CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
    Locked lock{};
    CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
    auto row = reinterpret_cast<const DWORD*>(lock.pixels + 48 * lock.pitch);
    check_color(row[28], left ? stained(background) : background);
    check_color(row[68], right ? stained(background) : background);
    CHECK(SUCCEEDED(call(rt, 10)));
    release(stream);
    release(rt);
    release(depth);
    release(back);
}

// Draw a moving tilted coat into Z, then a second surface 2 mm in front
// of its left half. The overlay moves by +/-0.45 mm around the true skin.
static void coat_depth(void* device, bool high) {
    void *back = nullptr, *rt = nullptr, *depth = nullptr;
    CHECK(SUCCEEDED(call(device, 32, &back)));
    CHECK(SUCCEEDED(call(device, 25, 96, 96, 21, 0, TRUE, &rt)));
    // D24S8 is optional. D16 is exercised separately on every device.
    if (high && FAILED(call(device, 26, 96, 96, 75, 0, &depth))) {
        release(rt);
        release(back);
        return;
    }
    if (!high) CHECK(SUCCEEDED(call(device, 26, 96, 96, 80, 0, &depth)));
    DWORD initial = 0;
    CHECK(SUCCEEDED(call(device, 57, 1, &initial)));
    constexpr float scale = 150.f / (150.f - .25f);
    float projection[] = {1,0,0,0, 0,1,0,0, 0,0,scale,1, 0,0,-.25f*scale,0};
    float camera[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-4,1};
    CHECK(SUCCEEDED(call(device, 37, 3, projection)));
    CHECK(SUCCEEDED(call(device, 37, 2, camera)));
    CHECK(SUCCEEDED(call(device, 76, 0x102)));
    CHECK(SUCCEEDED(call(device, 50, 137, 0))); // lighting
    CHECK(SUCCEEDED(call(device, 50, 22, 1)));  // no culling
    CHECK(SUCCEEDED(call(device, 50, 7, 1)));   // Z test and writes for both surfaces
    CHECK(SUCCEEDED(call(device, 50, 14, 1)));
    CHECK(SUCCEEDED(call(device, 50, 23, 4)));
    CHECK(SUCCEEDED(call(device, 50, 47, 0)));
    CHECK(SUCCEEDED(call(device, 50, 168, 0))); // depth only
    CHECK(SUCCEEDED(call(device, 63, 0, 1, 1)));
    for (float distance : {.55f, .8f, 1.4f, 2.2f, 4.f, 12.f, 24.f}) {
        if (!high && distance > 2.2f) break;
        float model[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,distance+4,1};
        auto quad = [&](wounds::LayerVertex* v, float right, float shift) {
            float w = .6f * distance;
            auto vertex = [&](float x, float y) {
                return wounds::LayerVertex{x, y, x/6.f + shift, .25f, .5f};
            };
            v[0] = vertex(-w, w);
            v[1] = v[4] = vertex(right*w, w);
            v[2] = v[3] = vertex(-w, -w);
            v[5] = vertex(right*w, -w);
        };
        CHECK(SUCCEEDED(call(device, 37, 256, model)));
        for (float jitter : {-.00045f, .00045f, 0.f}) {
            CHECK(SUCCEEDED(call(device, 31, rt, depth)));
            CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 3, background, 1.f, 0)));
            CHECK(SUCCEEDED(call(device, 34)));
            wounds::LayerVertex layer[6];
            quad(layer, 1, 0);
            CHECK(SUCCEEDED(call(device, 72, 4, 2, layer, UINT(sizeof layer[0]))));
            quad(layer, 0, -.002f);
            CHECK(SUCCEEDED(call(device, 72, 4, 2, layer, UINT(sizeof layer[0]))));
            quad(layer, 1, jitter);
            CHECK(wounds::render(device, 7, layer, 6, marks, 12, model, 2, true));
            CHECK(SUCCEEDED(call(device, 35)));
            float current[16];
            CHECK(SUCCEEDED(call(device, 38, 3, current)) && !std::memcmp(current, projection, sizeof current));
            CHECK(SUCCEEDED(call(device, 38, 2, current)) && !std::memcmp(current, camera, sizeof current));
            CHECK(SUCCEEDED(call(device, 38, 256, current)) && !std::memcmp(current, model, sizeof current));
            DWORD state = 0;
            CHECK(SUCCEEDED(call(device, 51, 47, &state)) && !state);
            CHECK(SUCCEEDED(call(device, 51, 168, &state)) && !state);
            CHECK(SUCCEEDED(call(device, 51, 7, &state)) && state == 1);
            CHECK(SUCCEEDED(call(device, 51, 14, &state)) && state == 1);
            // Repeat the exact original coat with ZFUNC=EQUAL and alpha
            // writes only. A changed Z buffer would reject the probe.
            DWORD probe = 0;
            CHECK(SUCCEEDED(call(device, 57, 1, &probe)));
            CHECK(SUCCEEDED(call(device, 50, 23, 3)));
            CHECK(SUCCEEDED(call(device, 50, 14, 0)));
            CHECK(SUCCEEDED(call(device, 50, 168, 8)));
            CHECK(SUCCEEDED(call(device, 50, 60, 0x55000000u))); // TFACTOR
            CHECK(SUCCEEDED(call(device, 63, 0, 1, 2)));
            CHECK(SUCCEEDED(call(device, 63, 0, 2, 3)));
            CHECK(SUCCEEDED(call(device, 63, 0, 4, 2)));
            CHECK(SUCCEEDED(call(device, 63, 0, 5, 3)));
            quad(layer, 1, 0);
            CHECK(SUCCEEDED(call(device, 34)));
            CHECK(SUCCEEDED(call(device, 72, 4, 2, layer, UINT(sizeof layer[0]))));
            CHECK(SUCCEEDED(call(device, 35)));
            CHECK(SUCCEEDED(call(device, 54, probe)));
            CHECK(SUCCEEDED(call(device, 56, probe)));
            CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
            Locked lock{};
            CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
            for (int y : {32,48,64}) {
                auto row = reinterpret_cast<const DWORD*>(lock.pixels + y*lock.pitch);
                for (int x : {26,34,42}) check_color(row[x], background);
                for (int x : {54,61,68}) check_color(row[x], stained(background) & 0x55ffffffu);
                for (int x : {10,86}) check_color(row[x], background);
            }
            CHECK(SUCCEEDED(call(rt, 10)));
        }
    }
    CHECK(SUCCEEDED(call(device, 54, initial)));
    CHECK(SUCCEEDED(call(device, 56, initial)));
    release(depth);
    release(rt);
    release(back);
    std::printf("Wounds: player coat jitter, 2 mm occlusion and state OK (%s)\n", high ? "D24S8" : "D16");
}

static void check_pools(void* device) {
    // The room transform places this patch between columns 24 and 72.
    // A solid foreground surface masks the first eight columns. The
    // lower half receives a second smear a little behind the first one.
    using wounds::PoolVertex;
    constexpr unsigned ink = 0xc0601008;
    const PoolVertex puddle[] = {
        {-1,.75f,.5f,0}, {0,.75f,.5f,ink}, {-1,-.75f,.5f,0},
        {-1,-.75f,.5f,0}, {0,.75f,.5f,ink}, {0,-.75f,.5f,ink}
    };
    const PoolVertex smear[] = {
        {-1,0,.55f,ink}, {0,0,.55f,ink}, {-1,-.75f,.55f,ink},
        {-1,-.75f,.55f,ink}, {0,0,.55f,ink}, {0,-.75f,.55f,ink}
    };
    // Sample the three 8x8 control tiles along the top of the mask.
    // The narrow quad covers eight texels per pixel, selecting mip 3.
    auto sample = [=](float x,float y,float u) -> PoolVertex {
        return {x/48.f-1.5f,1-y/48.f,.5f,ink,u/wounds::dragSize,4.f/wounds::dragSize};
    };
    const PoolVertex mask[] = {
        sample(36,2,0),sample(84,2,24),sample(36,10,0),
        sample(36,10,0),sample(84,2,24),sample(84,10,24),
        sample(86,2,-2),sample(89,2,22),sample(86,10,-2),
        sample(86,10,-2),sample(89,2,22),sample(89,10,22)
    };
    float room[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, .5f,0,0,1};
    float prior[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 8,0,0,1};
    void *back{}, *rt{}, *depth{}, *stream{}, *texture{};
    DWORD initial = 0;
    CHECK(SUCCEEDED(call(device, 57, 1, &initial)));
    CHECK(SUCCEEDED(call(device, 32, &back)));
    CHECK(SUCCEEDED(call(device, 25, 96, 96, 21, 0, TRUE, &rt)));
    CHECK(SUCCEEDED(call(device, 26, 96, 96, 80, 0, &depth)));
    CHECK(SUCCEEDED(call(device, 31, rt, nullptr)));
    CHECK(SUCCEEDED(call(device, 34)));
    CHECK(!wounds::render_pools(device, puddle, 6, room)); // no scene depth
    CHECK(!wounds::render_floor_once(device, puddle, 6, room)); // failed pass must not consume this view
    CHECK(SUCCEEDED(call(device, 35)));
    CHECK(SUCCEEDED(call(device, 31, rt, depth)));
    constexpr DWORD grey = 0x7fc0c0c0;

    // Opaque 3x3 HUD dots in screen space, without depth writes.
    auto reticle = [device](float x,float y) {
        struct HudVertex { float x,y,z,rhw; DWORD diffuse; };
        CHECK(SUCCEEDED(call(device, 76, 0x44))); // XYZRHW | DIFFUSE
        CHECK(SUCCEEDED(call(device, 61, 0, nullptr)));
        constexpr DWORD hudStates[][2] = {
            {7,0},{14,0},{15,0},{22,1},{27,0},{28,0},{137,0},{168,15}
        };
        for (auto& s : hudStates) CHECK(SUCCEEDED(call(device, 50, s[0], s[1])));
        for (int op : {1,4}) {
            CHECK(SUCCEEDED(call(device, 63, 0, op, 2)));    // SELECTARG1
            CHECK(SUCCEEDED(call(device, 63, 0, op+1, 0)));  // DIFFUSE
            CHECK(SUCCEEDED(call(device, 63, 1, op, 1)));    // DISABLE
        }
        const HudVertex dot[] = {
            {x-1.5f,y-1.5f,0,1,0xffffffff}, {x+1.5f,y-1.5f,0,1,0xffffffff},
            {x-1.5f,y+1.5f,0,1,0xffffffff}, {x+1.5f,y+1.5f,0,1,0xffffffff}
        };
        CHECK(SUCCEEDED(call(device, 72, 5, 2, dot, UINT(sizeof(HudVertex)))));
    };

    // The first pass after Reset has no blood at all. The second mixes
    // one contact with both blood batches and an already visible reticle.
    // Project the contact onto [12,84] x [24,72] with 50% peak opacity.
    constexpr DWORD shade = 0x80000000;
    const PoolVertex contact[] = {
        {-1.25f,.5f,.45f,shade,0,0}, {.25f,.5f,.45f,shade,1,0}, {-1.25f,-.5f,.45f,shade,0,1},
        {-1.25f,-.5f,.45f,shade,0,1}, {.25f,.5f,.45f,shade,1,0}, {.25f,-.5f,.45f,shade,1,1}
    };
    Locked lock{};
    auto pixel = [&](int x, int y) { return reinterpret_cast<const DWORD*>(lock.pixels+y*lock.pitch)[x]; };
    RECT tint{43,47,47,50}, black{50,47,54,50}, occluder{24,44,32,52};
    for (bool mixed : {false,true}) {
        CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 3, grey, .6f, 0)));
        CHECK(SUCCEEDED(call(device, 36, 1, &tint, 1, 0x7f60c030, 1.f, 0)));
        CHECK(SUCCEEDED(call(device, 36, 1, &black, 1, 0x7f000000, 1.f, 0)));
        CHECK(SUCCEEDED(call(device, 36, 1, &occluder, 2, 0, .4f, 0)));
        CHECK(SUCCEEDED(call(device, 34)));
        if (mixed) reticle(48,48);
        CHECK(!wounds::render_pools(device,nullptr,0,room,nullptr,0,false,nullptr,6));
        CHECK(!wounds::render_pools(device,nullptr,0,room,nullptr,0,false,contact,5));
        for (int pass=0; pass<2; ++pass)
            CHECK(wounds::render_floor_once(device,mixed?puddle:nullptr,mixed?6:0,room,
                                            mixed?smear:nullptr,mixed?6:0,mixed,contact,6));
        CHECK(SUCCEEDED(call(device, 35)));
        CHECK(wounds::render_present() == 1);
        CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
        CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
        CHECK(pixel(28,48)==grey && pixel(51,48)==0x7f000000);
        for (int x : {12,83,20,76})
            CHECK(pixel(x,30)==grey && pixel(x,66)==grey); // no carrier corners
        if (!mixed) {
            check_color(pixel(48,48),on_grey(shade));
            check_color(pixel(45,48),0x7f306018); // halve all channels of the lit floor
            CHECK(pixel(12,48)==grey && pixel(83,48)==grey);
            CHECK(pixel(48,24)==grey && pixel(48,71)==grey);
            // Same normalized distance along U and V. The spine is longer along U.
            CHECK((pixel(66,48)&255)+12 < (pixel(48,60)&255));
            // A compact core, less haze one radius out, and a continuous
            // transition. The steeper edge changes by about 10 levels/pixel.
            check_color(pixel(48,51),on_grey(shade));
            CHECK((pixel(48,66)&255) >= 184 && pixel(48,69)==grey);
            int steepest = 0;
            for (int y=48; y<71; ++y) {
                int step = int(pixel(48,y+1)&255)-int(pixel(48,y)&255);
                CHECK(step>=0 && step<=11);
                if (step>steepest) steepest = step;
            }
            CHECK(steepest>=9);
        } else {
            for (int x=47; x<=49; ++x)
                for (int y=47; y<=49; ++y) CHECK(pixel(x,y)==0xffffffff);
            check_color(pixel(48,24),on_grey(ink/2)); // untouched by transparent edge
            check_color(pixel(48,46),0x7f4e3f3d);     // contact and puddle
            check_color(pixel(48,50),0x7f311411);     // also a footprint behind both
        }
        CHECK(SUCCEEDED(call(rt, 10)));
        CHECK(SUCCEEDED(call(device, 31, rt, depth)));
    }

    RECT wall{0,0,32,96}, shadow{0,72,96,96};
    CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 3, grey, .6f, 0)));
    CHECK(SUCCEEDED(call(device, 36, 1, &wall, 2, 0, .49f, 0)));
    CHECK(SUCCEEDED(call(device, 36, 1, &shadow, 1, 0x7f000000, 1.f, 0)));
    CHECK(SUCCEEDED(call(device, 34)));
    reticle(48,48); // The real aiming position intersects the pool and the footprint batch.
    reticle(60,24); // Two white controls outside the protected centre must turn red.
    reticle(60,54);
    CHECK(SUCCEEDED(call(device, 23, 128, 0, 0x102, 1, &stream)));
    CHECK(SUCCEEDED(call(device, 83, 0, stream, 20)));
    CHECK(SUCCEEDED(call(device, 20, 8, 8, 1, 0, 21, 1, &texture)));
    CHECK(SUCCEEDED(call(device, 61, 0, texture)));
    constexpr DWORD stages[][2] = {
        {1,2},{2,2},{3,3},{4,2},{5,2},{6,3},{13,1},{14,1},{16,1},{17,1},
        {18,1},{19,0x3f800000},{20,4}
    };
    for (auto& s : stages) CHECK(SUCCEEDED(call(device, 63, 0, s[0], s[1])));
    CHECK(SUCCEEDED(call(device, 61, 1, texture)));
    CHECK(SUCCEEDED(call(device, 37, 17, prior)));
    constexpr DWORD secondStage[][2] = {
        {1,1},{2,0},{3,3},{4,1},{5,0},{6,3},{11,1},{13,1},{14,1},{16,2},{17,2},{18,1},{20,3},{24,2}
    };
    for (auto& s : secondStage) CHECK(SUCCEEDED(call(device, 63, 1, s[0], s[1])));
    CHECK(SUCCEEDED(call(device, 76, 0x102)));
    CHECK(SUCCEEDED(call(device, 37, 256, prior)));
    // The preceding model left a clip plane that rejects every floor
    // vertex (x < 2). The floor pass must ignore it and leave it intact.
    float plane[] = {1,0,0,-2}, restored[4]{};
    CHECK(SUCCEEDED(call(device, 48, 0, plane)));
    constexpr DWORD states[][2] = {
        {7,0},{9,1},{14,1},{19,5},{20,2},{22,3},{23,2},{27,0},{28,1},{47,2},{129,3},{137,1},{152,1},{168,15}
    };
    for (auto& s : states) CHECK(SUCCEEDED(call(device, 50, s[0], s[1])));
    CHECK(!wounds::render_pools(device, puddle, 5, room));
    CHECK(!wounds::render_pools(device, puddle, 6, room, nullptr, 6));
    CHECK(!wounds::render_pools(device, puddle, 6, room, smear, 5));
    CHECK(wounds::render_floor_once(device, puddle, 6, room, smear, 6, true));
    CHECK(wounds::render_pools(device, mask, 12, room));
    DWORD value = 0;
    float current[16];
    CHECK(SUCCEEDED(call(device, 38, 256, current)) && !std::memcmp(current, prior, sizeof prior));
    CHECK(SUCCEEDED(call(device, 38, 17, current)) && !std::memcmp(current, prior, sizeof prior));
    for (auto& s : states) CHECK(SUCCEEDED(call(device, 51, s[0], &value)) && value == s[1]);
    CHECK(SUCCEEDED(call(device, 49, 0, restored)) && !std::memcmp(restored, plane, sizeof plane));
    CHECK(SUCCEEDED(call(device, 77, &value)) && value == 0x102);
    for (auto& s : stages) CHECK(SUCCEEDED(call(device, 62, 0, s[0], &value)) && value == s[1]);
    for (auto& s : secondStage) CHECK(SUCCEEDED(call(device, 62, 1, s[0], &value)) && value == s[1]);
    void* held{};
    CHECK(SUCCEEDED(call(device, 60, 1, &held)) && held == texture);
    release(held);
    CHECK(SUCCEEDED(call(device, 60, 0, &held)) && held == texture);
    release(held);
    CHECK(SUCCEEDED(call(device, 84, 0, &held, &value)) && held == stream && value == 20);
    release(held);
    CHECK(SUCCEEDED(call(device, 50, 152, 0)));
    reticle(60,28); // The immediately adjacent rows 30 and 60 stay stained.
    reticle(60,58);
    // A second visit to this view must not stain the HUD or darken the floor.
    CHECK(wounds::render_floor_once(device, puddle, 6, room, smear, 6));
    CHECK(SUCCEEDED(call(device, 35)));
    CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
    CHECK(SUCCEEDED(call(device, 54, initial)));
    CHECK(SUCCEEDED(call(device, 56, initial)));
    CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
    check_color(pixel(44,6), on_grey(ink));        // opaque mask
    check_color(pixel(60,6), grey);                // no visible carrier quad
    check_color(pixel(76,6), on_grey(ink/2));      // 128 scales both RGB and A
    check_color(pixel(52,6), on_grey(ink/2));      // filtered boundary
    check_color(pixel(87,6), on_grey((ink/4)*3));  // mip 3: 75% white, 25% clear
    for (int y=47; y<=49; ++y)
        for (int x=47; x<=49; ++x)
            CHECK(pixel(x,y)==0xffffffff);
    check_color(pixel(48,46), on_grey(ink/2));
    check_color(pixel(48,50), pixel(48,60));
    for (int y : {28,58}) {
        DWORD early = pixel(60,y-4);
        CHECK((early>>24)==255 && ((early>>16)&255)>((early>>8)&255)+40);
        CHECK(pixel(60,y)==0xffffffff);
    }
    for (int x : {12,29,78}) {
        check_color(pixel(x,30), grey);
        check_color(pixel(x,60), grey);
    }
    for (int x : {36,48,60}) {
        DWORD once = on_grey((ink/4)*((x-24)/12));
        check_color(pixel(x,30), once);
        DWORD twice = grey & 0xff000000;
        for (int shift = 0; shift < 24; shift += 8) {
            unsigned factor = 255 - (ink >> 24) + ((ink >> shift) & 255);
            twice |= ((((once >> shift) & 255)*factor + 127) / 255) << shift;
        }
        check_color(pixel(x,60), twice); // the pool did not write Z
        CHECK(pixel(x,78) == 0x7f000000); // no glow in shadow
    }
    CHECK(SUCCEEDED(call(rt, 10)));

    // A different target with an identical viewport still needs its own
    // pass. An inset on that target must not consume the full view again.
    void* other{};
    CHECK(SUCCEEDED(call(device, 25, 96, 96, 21, 0, TRUE, &other)));
    Viewport full{0,0,96,96,0,1}, inset{0,0,48,96,0,1};
    for (int frame=0; frame<2; ++frame) {
        if (frame) CHECK(wounds::render_present() == 3); // one original, two on other
        CHECK(SUCCEEDED(call(device, 31, other, depth)));
        CHECK(SUCCEEDED(call(device, 40, &full)));
        CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 3, grey, .6f, 0)));
        CHECK(SUCCEEDED(call(device, 34)));
        for (auto view : {full,inset,full,inset}) {
            CHECK(SUCCEEDED(call(device, 40, &view)));
            CHECK(wounds::render_floor_once(device, puddle, 6, room));
        }
        CHECK(SUCCEEDED(call(device, 35)));
        CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
        CHECK(SUCCEEDED(call(other, 9, &lock, nullptr, 0x10)));
        check_color(pixel(60,30),on_grey(ink/4*3)); // full only
        check_color(pixel(18,30),on_grey(ink/4));   // inset only
        check_color(pixel(48,48),on_grey(ink/2));   // hidden reticle
        CHECK(SUCCEEDED(call(other, 10)));
    }
    release(other);

    // The projected mask must stay on the same nine pixels when the camera
    // has an off-axis lens, the viewport is offset, or the floor is distant.
    const Viewport cropped{6,10,80,64,0,1};
    const float lens[] = {1.25f,0,0,0, 0,.9f,0,0, .125f,-.1f,1,1, 0,0,-1,0};
    float oldLens[16]{};
    CHECK(SUCCEEDED(call(device, 57, 1, &initial)));
    CHECK(SUCCEEDED(call(device, 38, 3, oldLens)));
    CHECK(SUCCEEDED(call(device, 37, 3, lens)));
    for (float z : {2.f,20.f}) {
        float s=.6f*z;
        const PoolVertex panel[] = {
            {-s,s,z,ink},{s,s,z,ink},{-s,-s,z,ink},
            {-s,-s,z,ink},{s,s,z,ink},{s,-s,z,ink}
        };
        CHECK(SUCCEEDED(call(device, 31, rt, depth)));
        CHECK(SUCCEEDED(call(device, 40, &cropped)));
        CHECK(SUCCEEDED(call(device, 36, 0, nullptr, 3, grey, 1.f, 0)));
        CHECK(SUCCEEDED(call(device, 34)));
        reticle(46,42);
        CHECK(wounds::render_pools(device,panel,6,nullptr,nullptr,0,true));
        CHECK(SUCCEEDED(call(device, 35)));
        CHECK(SUCCEEDED(call(device, 31, back, nullptr)));
        CHECK(SUCCEEDED(call(rt, 9, &lock, nullptr, 0x10)));
        for (int dy=-2; dy<=2; ++dy)
            for (int dx=-2; dx<=2; ++dx)
                check_color(pixel(46+dx,42+dy),
                            std::abs(dx)<=1 && std::abs(dy)<=1 ? 0xffffffffu : on_grey(ink));
        CHECK(SUCCEEDED(call(rt, 10)));
    }
    CHECK(SUCCEEDED(call(device, 54, initial)));
    CHECK(SUCCEEDED(call(device, 56, initial)));
    CHECK(SUCCEEDED(call(device, 37, 3, oldLens)));
    release(texture); release(stream); release(rt); release(depth); release(back);
    std::puts("Floor: contact shadows alone and with blood, soft edges, lighting, occlusion, reticle and duplicate suppression OK");
    std::puts("Wounds: pools once per target and viewport, Present, projected reticle at 2 m and 20 m, clip plane isolation, drag mask, mip filtering, room transform, soft rim, occlusion, overlap, shadow and device state OK");
}

static void check_fading_cells(void* device) {
    wounds::Atlas a;
    for (unsigned group : {0,1,0}) {
        a.groups.push_back({static_cast<unsigned short>(group),6,0,wounds::Bullet});
        for (int v = 0; v < 6; ++v) {
            auto vertex = marks[group*6+v];
            vertex.y *= .5f;
            a.stamps.push_back(vertex);
        }
    }
    a.fades.push_back({2,3,0,1});
    a.changed.resize(4);
    static const wounds::LayerVertex panel[] = {
        {-1,1,.5f,0,0},{1,1,.5f,1,0},{-1,-1,.5f,0,1},
        {-1,-1,.5f,0,1},{1,1,.5f,1,0},{1,-1,.5f,1,1}
    };
    void *back{}, *rt{};
    CHECK(SUCCEEDED(call(device,32,&back)));
    CHECK(SUCCEEDED(call(device,25,64,64,21,0,TRUE,&rt)));
    auto sample = [&]() {
        CHECK(SUCCEEDED(call(device,31,rt,nullptr)));
        Viewport view{0,0,64,64,0,1};
        CHECK(SUCCEEDED(call(device,40,&view)));
        CHECK(SUCCEEDED(call(device,36,0,nullptr,1,background,1.f,0)));
        CHECK(SUCCEEDED(call(device,34)));
        CHECK(wounds::render(device,987,panel,6,a.stamps.data(),
                         unsigned(a.stamps.size()),nullptr,4,false,&a));
        CHECK(a.dirty.empty());
        CHECK(SUCCEEDED(call(device,35)));
        CHECK(SUCCEEDED(call(device,31,back,nullptr)));
        Locked lock{};
        CHECK(SUCCEEDED(call(rt,9,&lock,nullptr,0x10)));
        auto row = reinterpret_cast<const DWORD*>(lock.pixels+16*lock.pitch);
        DWORD left = row[16];
        check_color(row[48], stained(background)); // stable neighbour
        CHECK(SUCCEEDED(call(rt,10)));
        return left;
    };
    int previous = 256;
    DWORD half = 0;
    for (int i = 0; i <= 16; ++i) {
        a.groups.back().opacity = static_cast<unsigned char>(i*255/16);
        a.changed[0] = 1;
        a.dirty.push_back(0);
        if (i == 16) a.fades.clear();
        DWORD pixel = sample();
        if (i==8) half = pixel;
        // The extra impression blends into the premultiplied atlas. The
        // lit background is multiplied only once after the two passes.
        DWORD expected = background & 0xff000000;
        const float strength = 1.f + (1.f - trickleAlpha/255.f)*a.groups.back().opacity/255.f;
        for (int c=0; c<24; c+=8) {
            int base = (background >> c)&255, once = (stained(background) >> c)&255;
            expected |= DWORD(base - (base-once)*strength + .5f) << c;
        }
        check_color(pixel,expected);
        int green = (pixel>>8)&255;
        CHECK(green < previous && (!i || previous-green <= 7));
        previous = green;
        CHECK(sample() == pixel);
        wounds::render_forget(987);
        CHECK(sample() == pixel); // loss and replay at fractional opacity
    }
    // The projected face burn keeps its prescribed strength indefinitely,
    // even when there are no animated cells left and the target was lost.
    a.fixedOpacity = true;
    a.groups.back().opacity = 127;
    wounds::render_forget(987);
    CHECK(a.fades.empty() && a.dirty.empty() && sample() == half);
    wounds::render_forget(987);
    release(rt); release(back);
    std::puts("Wounds: 17 distinct opacity levels, clean neighbour, stable replay OK");
}

int main(int argc, char** argv) {
    prepare_brush();
    // Bare invocation always uses the system DLL. A test build can also
    // exercise an explicitly supplied local D3D8to9 wrapper.
    char path[MAX_PATH]{};
    if (argc == 2) {
        DWORD length = GetFullPathNameA(argv[1], MAX_PATH, path, nullptr);
        CHECK(length && length < MAX_PATH);
    } else {
        CHECK(argc == 1 && GetSystemDirectoryA(path, MAX_PATH) && !strcat_s(path, "\\d3d8.dll"));
    }
    auto lib = LoadLibraryA(path);
    using Create = void* (WINAPI*)(UINT);
    auto create = lib ? reinterpret_cast<Create>(GetProcAddress(lib, "Direct3DCreate8")) : nullptr;
    auto api = create ? create(220) : nullptr;
    HWND window = CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Presentation pp{128,128,22,1,0,1,window,TRUE};
    void* device = nullptr;
    if (api && window && FAILED(call(api, 15, 0, 1, window, 0x20, &pp, &device)))
        call(api, 15, 0, 2, window, 0x20, &pp, &device);
    if (device) {
        check_lights(device);
        check_wound_colors(device);
        check_fading_cells(device);
        draw(device, 1, 0, 6, true, false);
        draw(device, 2, 6, 6, false, true);
        draw(device, 1, 0, 6, true, false);
        draw(device, 1, 0, 12, true, true);
        draw(device, 1, 0, 12, false, false, Scene::occluded);
        draw(device, 3, 0, 12, false, true, Scene::clipped);
        draw(device, 3, 0, 12, true, true);
        draw(device, 4, 0, 6, false, true, Scene::shifted);
        wounds::render_forget(2);
        draw(device, 2, 0, 6, true, false);
        coat_depth(device, false);
        coat_depth(device, true);
        check_pools(device);
        wounds::render_reset();
        CHECK(SUCCEEDED(call(device, 14, &pp)));
        check_pools(device);
        check_punctures(device);
        draw(device, 1, 0, 12, true, true);
        wounds::render_reset();
        std::puts("Wounds D3D8: procedural trickle, 15 caliber brushes, 6 scorch marks, 6 fresh and 6 aged bruises, pellets, shadows, surface tint, isolation, append, depth, clip, world, state and Reset OK");
    } else {
        CHECK(argc == 1);
        std::puts("Wounds D3D8: procedural trickle OK, SKIP drawing (no device)");
    }
    release(device);
    release(api);
    if (window) DestroyWindow(window);
    if (lib) FreeLibrary(lib);
    return 0;
}
