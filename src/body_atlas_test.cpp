#include "body_atlas.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace wounds;

void check(bool pass, const char* message) {
    if (!pass) {
        std::fprintf(stderr, "body atlas: %s\n", message);
        std::exit(1);
    }
}

bool near(float a, float b) { return std::abs(a-b) < .001f; }

// Reconstruct the source brush sample at a point on one of the drawn faces.
V sample(const Atlas& atlas, const std::vector<LayerVertex>& layer, unsigned face, float b, float c) {
    auto p = &layer[face*3];
    float x = p[0].u + (p[1].u-p[0].u)*b + (p[2].u-p[0].u)*c;
    float y = p[0].v + (p[1].v-p[0].v)*b + (p[2].v-p[0].v)*c;
    for (size_t i = 0; i + 2 < atlas.stamps.size(); i += 3) {
        const auto* t = &atlas.stamps[i];
        float abx = t[1].x-t[0].x, aby = t[1].y-t[0].y;
        float acx = t[2].x-t[0].x, acy = t[2].y-t[0].y;
        float det = abx*acy-aby*acx;
        if (std::abs(det) < 1e-10f) continue;
        float wb = ((x-t[0].x)*acy - (y-t[0].y)*acx) / det;
        float wc = ((y-t[0].y)*abx - (x-t[0].x)*aby) / det;
        float wa = 1-wb-wc;
        if (wa >= -.0001f && wb >= -.0001f && wc >= -.0001f)
            return {512*(wa*t[0].u + wb*t[1].u + wc*t[2].u),
                    512*(wa*t[0].v + wb*t[1].v + wc*t[2].v), 1};
    }
    return {};
}

void fold() {
    // Two folded faces split at a shading seam, plus a sleeve 1 mm away.
    constexpr V front{0,0,1}, side{1,0,0};
    std::vector<Vertex> pose{
        {{0,-.2f,0},front}, {{0,.2f,0},front}, {{-.2f,-.2f,0},front},
        {{0,.2f,0},side}, {{0,-.2f,0},side}, {{0,-.2f,-.2f},side},
        {{0,-.2f,.001f},front}, {{0,.2f,.001f},front}, {{-.2f,-.2f,.001f},front}
    };
    std::vector<Tri> faces{{0,1,2},{3,4,5},{6,7,8}};
    Contact at;
    MeshState mesh;
    std::vector<Mark> marks;
    check(locate(pose, faces, {-.003f,-.05f,0}, {0,0,-1}, at) && at.tri == 0, "source face");
    check(hit(mesh, pose, faces, at, .05f, marks), "wound");
    Atlas atlas;
    stamp(atlas, mesh, pose, faces, marks.front(), 0);
    std::vector<LayerVertex> drawn;
    layer(atlas, pose, faces, drawn);
    check(drawn.size() == 6 && atlas.faces[1] == 1, "touch both faces, skip sleeve");
    check(drawn[1].u < .5f && drawn[3].u > .5f, "distinct cells");
    V centre = sample(atlas, drawn, 0, at.bary.y, at.bary.z);
    const auto& pistol = brushRegions[berettaBrush];
    check(near(centre.x,pistol.x) && near(centre.y,pistol.y), "Beretta centre at exact contact");
    V a = sample(atlas, drawn, 0, .375f, 0);
    V b = sample(atlas, drawn, 1, .625f, 0);
    check(a.z && b.z && near(a.x,b.x) && near(a.y,b.y), "continuous split edge");
    V folded = sample(atlas, drawn, 1, .565f, .06f);
    check(near(folded.x, pistol.x + pistol.radius*.015f/.05f) && near(folded.y, centre.y), "unfolded scale");
    check(!sample(atlas, drawn, 0, .1f, .65f).z, "crop before next brush");
    // Wide scorch marks can span several faces. Keep the two sides
    // of the fold continuous without projecting onto the nearby sleeve.
    for (unsigned j = burnBrush; j < pipeBrush; ++j) {
        Atlas scorch;
        stamp(scorch, mesh, pose, faces, {at,.18f,true}, j);
        std::vector<LayerVertex> layerVerts;
        layer(scorch, pose, faces, layerVerts);
        check(layerVerts.size() == 6, "scorch on connected faces only");
        V left = sample(scorch, layerVerts, 0, .375f, 0);
        V right = sample(scorch, layerVerts, 1, .625f, 0);
        check(left.z && right.z && near(left.x,right.x) && near(left.y,right.y), "continuous scorch");
    }
    size_t before = atlas.stamps.size();
    stamp(atlas, mesh, pose, faces, marks.front(), 1);
    check(atlas.stamps.size() > before && atlas.faces.size() == 2, "append marks, draw faces once");
    Atlas mixed = atlas;
    Mark spot = marks.front();
    spot.radius = .001f;
    spot.effect = Pipe;
    stamp(mixed, mesh, pose, faces, spot, pipeBrush);
    auto kept = mixed.stamps.size() - atlas.stamps.size();
    check(kept > 0, "small mark in front of the fold");
    stamp(mixed, mesh, pose, faces, marks.front(), 2);
    std::vector<unsigned char> flags(3);
    prune(mixed, {Bullet,Bullet}, flags);
    check(mixed.stamps.size() == kept && mixed.faces == std::vector<unsigned>{0} &&
          flags[0] == Pipe && !flags[1] && !flags[2], "remove overlapping marks and unused layer faces");
    Atlas tight;
    tight.prior = 1024*1024 / sizeof(StampVertex) - 15;
    stamp(tight, mesh, pose, faces, marks.front(), 1);
    check(tight.skipped && tight.stamps.empty() && tight.groups.empty() && tight.faces.empty(),
          "all parts of a clipped mark roll back together");
    auto changed = pose;
    changed[0].p.x += .4f;
    float u = drawn[0].u;
    layer(atlas, changed, faces, drawn);
    check(near(drawn[0].x,changed[0].p.x) && near(drawn[0].u,u), "track the animated pose");
    pose[3].p.x += .002f;
    Atlas open;
    stamp(open, mesh, pose, faces, marks.front(), 2);
    check(open.faces.size() == 1, "do not bridge an opened seam");
}

void animated_history() {
    Atlas history;
    for (unsigned pass=0; pass<3; ++pass) {
        Atlas src;
        const auto effect = static_cast<unsigned char>(pass == 1 ? Pipe : Bullet);
        for (unsigned short face : {1,2}) {
            src.stamps.resize(src.stamps.size()+3);
            src.groups.push_back({face,3,pass == 0,effect});
        }
        fade_in(src,0,0,2);
        append_stamps(history,src);
    }
    check(history.fades.size()==3 && history.fades[2].begin==4,"preserve offsets across worker jobs");
    advance_fades(history,0);
    check(history.dirty.empty() && !history.groups[1].opacity,"pause holds the colour");
    advance_fades(history,.5f);
    check(history.dirty.size()==2 && history.groups.back().opacity==40,"one refresh per changed face");
    history.clean();
    std::vector<unsigned char> flags(3);
    prune(history,{0,0,true},flags);
    check(history.fades.size()==2 && history.fades[0].begin==0 && history.fades[1].end==4 &&
          history.groups.front().effect==Pipe, "disabling absorption preserves the bruise curve");
    prune(history,{Pipe,Pipe},flags);
    check(history.fades.size()==1 && history.fades[0].end==2 &&
          history.groups.size()==2 && history.stamps.size()==6, "compact fade spans after a live edit");
    advance_fades(history,.5f);
    check(history.groups[0].opacity==128 && history.dirty.size()==2,"midpoint after removal");
    advance_fades(history,8.f);
    check(history.groups[1].opacity==255 && history.fades.empty(),"long frame finishes curves");
    history.clean();
    advance_fades(history,1.f);
    check(history.dirty.empty(),"settled stains never trigger redundant repaints");
}

void burst_history() {
    std::vector<unsigned char> flags(4);
    Atlas atlas;
    auto add = [&](unsigned short face, unsigned char effect, bool soaked, size_t count) {
        while (count--) {
            atlas.groups.push_back({face, 12, soaked, effect, 255, 1});
            atlas.groups.push_back({face, 3, soaked, effect});
            atlas.stamps.resize(atlas.stamps.size()+15);
        }
    };
    add(0,Bullet,false,1000);
    add(1,Bullet | Trail,false,2230);
    auto start = atlas.groups.size();
    add(2,Bullet,true,1);
    fade_in(atlas,start,.5f,2);
    advance_fades(atlas,.25f);
    check(make_room(atlas,300,flags),"free a batch of old runoff");
    check(atlas.stamps.size()+300 <= Atlas::budget*5/8 &&
          atlas.groups.size()%2==0 && atlas.groups[2000].first && atlas.groups[2000].effect & Trail &&
          atlas.groups[1999].effect == Bullet && atlas.dirty.empty(),"keep all holes and whole projections");
    check(atlas.fades.size()==1 && atlas.fades[0].end==atlas.groups.size() &&
          atlas.fades[0].begin+2==atlas.fades[0].end,"rebase animated stain");
    advance_fades(atlas,.25f);
    check(atlas.groups.back().opacity==128 && atlas.dirty.size()==1,"preserve the colour curve");
    check(!make_room(atlas,300,flags),"avoid immediate repeated eviction");
    atlas = {};
    add(0,Bullet,false,3750);
    add(1,Pellet,true,618);
    check(make_room(atlas,300,flags) && atlas.groups[7499].effect==Bullet &&
          atlas.stamps.size()+300<=Atlas::budget && atlas.groups[7500].soaked,
          "remove absorption before punctures");
    atlas = {};
    add(0,Bullet,false,120);
    add(3,Pellet,false,4248);
    check(make_room(atlas,300,flags) && !flags[0] && flags[3]==Pellet &&
          atlas.faces==std::vector<unsigned>{3} && atlas.groups[0].first &&
          atlas.groups.size()%2==0 && atlas.stamps.size()+300<=Atlas::budget,
          "oldest complete impacts leave only when holes fill the buffer");
    atlas = {};
    add(1,Burn | Head,false,45);
    add(3,Bullet,false,4323);
    check(make_room(atlas,300,flags) && flags[1]==(Burn | Head) && flags[3]==Bullet &&
          atlas.groups[89].effect==(Burn | Head) && atlas.stamps.size()+300<=Atlas::budget,
          "continued fire into the body preserves the burn on the head");
}

void projection() {
    constexpr V front{0,0,1};
    std::vector<Vertex> pose{{{0,0,0},front},{{.4f,0,0},front},{{0,.4f,0},front}};
    std::vector<Tri> faces(1024, {0,1,2});
    Contact at{1023, {.5f,.25f,.25f}, {.1f,.1f,0}, front};
    MeshState mesh;
    std::vector<LayerVertex> drawn;
    constexpr float radii[] = {.045f,.045f,.045f,.005f, .011f,.017f,.023f,
                               .023f,.031f,.038f, .008f,.0095f,.011f};
    static_assert(berettaBrush == 13 && ingramBrush == 16 && coltBrush == 19 &&
                  eagleBrush == 22 && sniperBrush == 25 && burnBrush == 28 &&
                  blastBrush == 31 && pipeBrush == 34 && batBrush == 37 && soakBrush == 40 &&
                  freshPipeBrush == 41 && freshBatBrush == 44 && brushCount == 47 &&
                  brushWidth == 512 && brushHeight == 512);
    for (unsigned j = 0; j < brushCount; ++j) {
        Atlas atlas;
        float radius = j < berettaBrush ? radii[j] : .027f + .004f * (j - berettaBrush);
        Mark mark{at, radius, j != 3};
        stamp(atlas, mesh, pose, faces, mark, j == 3 ? 5 : j);
        layer(atlas, pose, faces, drawn);
        check(drawn.size() == 3 && !atlas.stamps.empty() && atlas.stamps.size() % 3 == 0, "one clipped face");
        const auto& region = brushRegions[j];
        if (j >= freshPipeBrush) {
            unsigned cell = (j-freshPipeBrush)%3;
            float x = (j >= freshBatBrush ? 464.f : 336.f) + (cell%2)*32;
            float y = 464.f + (cell/2)*32;
            check(region.x == x && region.y == y && region.radius == 13 &&
                  region.left == x-15.5f && region.right == x+15.5f &&
                  region.top == y-15.5f && region.bottom == y+15.5f, "fresh bruise and gutter");
        } else if (j == soakBrush) {
            check(region.x == 480 && region.y == 224 && region.radius == 26, "cloth stain slot");
        } else if (j >= pipeBrush) {
            constexpr unsigned slots[] = {0, 1, 4, 2, 3, 6};
            unsigned cell = slots[j - pipeBrush];
            float x = 288.f + (cell%4)*64, y = 416.f + (cell/4)*64;
            check(region.x == x && region.y == y && region.radius == 26 &&
                  region.left == x-31 && region.right == x+31 &&
                  region.top == y-31 && region.bottom == y+31, "bruise cell and padding");
        } else if (j >= burnBrush) {
            unsigned cell = j - burnBrush;
            float x = 64.f + (cell%4)*128, y = 320.f + (cell/4)*128;
            check(region.x == x && region.y == y && region.radius == 52 &&
                  region.left == x-63 && region.right == x+63 &&
                  region.top == y-63 && region.bottom == y+63, "scorch cell and padding");
        } else if (j >= berettaBrush || j < 3) {
            unsigned cell = j < 3 ? j : j - berettaBrush;
            float x = 288.f + (cell%4)*64, y = 32.f + (cell/4)*64;
            check(region.x == x && region.y == y && region.radius == 26 &&
                  region.left == x-31 && region.right == x+31 &&
                  region.top == y-31 && region.bottom == y+31, "caliber cell and padding");
        }
        for (const auto& s : atlas.stamps) {
            check(s.x > 31.f/32 && s.y > 31.f/32 && s.x < 1 && s.y < 1, "inside atlas");
            check(s.u*512 >= region.left-.001f && s.u*512 <= region.right+.001f &&
                  s.v*512 >= region.top-.001f && s.v*512 <= region.bottom+.001f, "inside brush");
        }
        V p = sample(atlas, drawn, 0, .25f, .25f);
        check(p.z && std::abs(p.x-region.x) < .005f && std::abs(p.y-region.y) < .005f,
              "brush centre at the contact");
        if (j >= pelletMid) {
            V edge = sample(atlas, drawn, 0, .25f + radius/.4f, .25f);
            check(edge.z && near(edge.x,region.x + region.radius), "projected brush scale");
        }
        std::vector<LayerVertex> section;
        layer(atlas, pose, {{0,1,2}}, section, 1022, 1024);
        check(section.empty(), "skip untouched section");
        layer(atlas, pose, {{0,1,2}}, section, 1023, 1024);
        check(section.size() == 3 && section[0].u == drawn[0].u && section[1].v == drawn[1].v,
              "section keeps the whole model's UVs");
    }
    Atlas full;
    full.stamps.resize(49152);
    stamp(full, mesh, pose, faces, {at,.006f,false}, 0);
    check(full.skipped == 1 && full.faces.empty(), "reserve space for new bullet holes");
    stamp(full, mesh, pose, faces, {at,.05f,true}, 0);
    check(full.stamps.size() > 49152 && full.faces.size() == 1, "use reserve");
    layer(full, {}, faces, drawn);
    check(drawn.empty(), "invalid vertex indices");
    Atlas delta;
    delta.prior = 65532;
    stamp(delta, mesh, pose, faces, {at,.05f,true}, 0);
    check(delta.skipped == 1 && delta.stamps.empty() && delta.faces.empty(), "count retained stamps");
}
} // namespace

int main() {
    fold();
    animated_history();
    burst_history();
    projection();
    std::puts("Wounds atlas: pose, seam, folded edge, isolation, Beretta fallback, UV bounds and budget OK");
}
