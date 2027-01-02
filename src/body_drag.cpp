// A shared coverage texture, generated once. Distances along a swath are
// independent of frame rate. Knots shape the long wet ridges and dry gaps,
// while the edges and detached drops vary on a much smaller scale.
#include "body_drag.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace wounds {
namespace {
float unit(float a) { return std::clamp(a,0.f,1.f); }
float mix(float a,float b,float t) { return a+(b-a)*t; }
float smooth(float t) { return t*t*(3-2*t); }
float random01(unsigned seed) {
    seed ^= seed>>16;
    seed *= 0x7feb352du;
    seed ^= seed>>15;
    seed *= 0x846ca68bu;
    return (seed>>8)*(1.f/16777216);
}
float ripple(unsigned seed,float x) {
    unsigned i=unsigned(x);
    return mix(random01(seed+i),random01(seed+i+1),smooth(x-i))-.5f;
}

struct Knot { int x; float y, width, load; }; // half-width in texels
struct Atlas {
    unsigned char mask[dragSize*dragSize]{};
    unsigned serial = 75433;
    int row = 0;
    float rand() { return random01(++serial); }

    void mark(int x,int y,float value) {
        auto& dst=mask[y*dragSize+x];
        dst=std::max(dst,static_cast<unsigned char>(unit(value)*255+.5f));
    }

    void drop(float x,float y,float a,float b,float angle,float ink) {
        float c=std::cos(angle),s=std::sin(angle);
        int r=int(std::max(a,b)+2);
        for (int j=int(y)-r; j<=int(y)+r; ++j) {
            if (j<row+10 || j>=row+246) continue;
            for (int i=int(x)-r; i<=int(x)+r; ++i) {
                if (i<0 || i>=int(dragSize)) continue;
                float u=((i-x)*c+(j-y)*s)/a, v=((j-y)*c-(i-x)*s)/b;
                float d=1-u*u-v*v;
                if (d>-.7f) mark(i,j,ink*unit(.55f+d*(.56f+.19f*b)));
            }
        }
    }

    void stroke(std::initializer_list<Knot> path) {
        unsigned key=serial+=7817;
        for (auto k=path.begin(); k+1!=path.end(); ++k) {
            for (int x=k->x; x<k[1].x; ++x) {
                float t=float(x-k->x)/(k[1].x-k->x);
                t=mix(t,smooth(t),.45f);
                float r=mix(k->width,k[1].width,t);
                if (r<.04f) continue;
                float y=mix(k->y,k[1].y,t)+row+128;
                float w=std::min(1.f,.23f+r*.18f);
                y+=w*(5*ripple(key,x*.028f)+2*ripple(key+514,x*.081f)+.91f*ripple(key+720,x*.26f));
                float a=mix(k->load,k[1].load,t)*(.98f+.15f*ripple(key+54,x*.046f));
                float rough=w*std::min(6.f,.5f+r*.3f);
                float lo=y-r+rough*(ripple(key+107,x*.062f)+.6f*ripple(key+371,x*.18f));
                float hi=y+r+rough*(ripple(key+937,x*.052f)+.7f*ripple(key+151,x*.22f));
                float feather=1.2f+std::min(6.f,r*.33f);
                int start=std::max(row+10,int(lo-feather));
                int end=std::min(row+245,int(hi+feather));
                for (int j=start; j<=end; ++j) {
                    float d=std::min(j-lo,hi-j);
                    float ink=smooth(unit(.54f+(d+(.92f*rand()-.46f)*w)/feather));
                    // Cloth dragging through liquid leaves long fine striae.
                    float grain=ripple(key+unsigned(j)*367,x*.046f);
                    mark(x,j,ink*a*(.97f+.11f*grain+.077f*(rand()-.5f)));
                }
            }
        }
    }

    void swath(int variant) {
        row=variant*256;
        if (variant==0) {
            // A broad translucent wash broken up by darker, uneven borders.
            stroke({{0,0,60,.93f},{95,-6,57,.86f},{192,1,46,.70f},{308,6,40,.44f},
                    {419,9,38,.68f},{494,7,30,.63f},{604,-2,31,.33f},{672,-6,28,.15f},
                    {730,-3,26,.42f},{803,6,16,.21f},{882,9,0,0}});
            stroke({{0,-29,32,.90f},{131,-36,24,.92f},{216,-40,14,.89f},{310,-31,9,.96f},
                    {376,-30,13,.83f},{429,-27,4,.78f},{512,-24,8,.95f},{554,-26,3,.8f},
                    {591,-38,3,.77f},{630,-42,1,.76f},{681,-48,0,0}});
            stroke({{117,-54,3,.81f},{181,-53,7,.90f},{236,-49,2,.74f},{325,-55,1,.78f},
                    {352,-57,2,.87f},{395,-62,1,.61f},{464,-70,0,0}});
            stroke({{0,28,34,.86f},{129,35,19,.93f},{196,39,11,.96f},{302,42,5,.85f},
                    {365,38,10,.89f},{450,32,8,.96f},{541,33,12,.87f},{603,32,7,.91f},
                    {672,27,5,.88f},{729,31,2,.77f},{777,26,1,.70f},{818,27,0,0}});
            stroke({{126,42,7,.73f},{178,53,4,.76f},{261,56,1,.93f},{345,58,2,.83f},
                    {382,61,1,.75f},{425,57,0,0}});
            stroke({{208,18,0,0},{247,20,2,.64f},{359,14,4,.8f},{410,8,2,.85f},
                    {440,3,1,.79f},{553,-3,5,.68f},{636,-9,4,.87f},{670,-17,8,.93f},
                    {700,-18,6,.87f},{775,-8,3,.82f},{857,-13,1,.64f},{957,-21,0,0}});
            stroke({{297,-36,2,.87f},{345,-42,1,.8f},{389,-46,3,.92f},{438,-43,3,.87f},
                    {471,-36,2,.82f},{524,-23,1,.92f},{626,-16,0,0}});
        } else if (variant==1) {
            // The centre comes off the floor. Opposite shoulders stay wet
            // for different distances, then press back together.
            stroke({{0,-3,62,.93f},{78,0,54,.92f},{134,-7,43,.74f},{165,-9,23,.32f},{185,-8,0,0}});
            stroke({{0,-32,37,.9f},{96,-37,28,.90f},{177,-42,17,.88f},{298,-42,11,.84f},
                    {364,-43,12,.92f},{423,-34,6,.84f},{453,-26,2,.75f},{487,-21,1,.88f},
                    {551,-21,0,0}});
            stroke({{0,30,31,.93f},{107,29,30,.95f},{186,34,29,.83f},{252,40,22,.86f},
                    {308,43,15,.89f},{366,41,9,.78f},{397,37,12,.90f},{433,40,3,.86f},
                    {507,44,2,.80f},{586,41,0,0}});
            stroke({{66,-54,7,.88f},{124,-68,4,.83f},{181,-75,2,.8f},{235,-78,2,.68f},
                    {293,-74,1,.64f},{345,-76,1,.71f},{407,-69,0,0}});
            stroke({{182,-3,0,0},{211,0,2,.56f},{260,1,1,.67f},{301,8,1,.84f},{323,11,0,0}});
            stroke({{314,-24,0,0},{329,-24,3,.82f},{348,-21,1,.83f},{383,-25,4,.76f},
                    {428,-30,3,.84f},{442,-29,0,0}});
            stroke({{314,15,0,0},{333,12,4,.89f},{367,10,5,.83f},{406,14,2,.9f},
                    {479,18,4,.89f},{563,24,7,.90f},{635,19,10,.81f},{681,14,6,.9f},
                    {750,21,4,.86f},{835,16,2,.86f},{939,26,0,0}});
            stroke({{361,11,1,.73f},{400,6,2,.78f},{463,9,1,.88f},{553,17,1,.74f},{594,23,3,.86f}});
            stroke({{434,-27,0,0},{504,-21,2,.38f},{590,-18,5,.69f},{638,-25,7,.88f},
                    {690,-23,4,.87f},{774,-30,2,.76f},{908,-29,3,.68f},{994,-36,0,0}});
            stroke({{511,1,0,0},{548,-6,9,.47f},{603,-3,23,.61f},{654,-4,30,.82f},
                    {688,-8,25,.82f},{741,-10,11,.60f},{812,-6,7,.40f},{919,3,0,0}});
        } else {
            stroke({{0,2,63,.95f},{116,4,50,.87f},{217,5,39,.63f},{313,6,30,.33f},
                    {360,20,23,.21f},{481,19,0,0}});
            stroke({{0,7,27,.91f},{95,11,33,.93f},{181,19,28,.8f},{235,31,16,.88f},
                    {315,32,10,.89f},{403,34,20,.82f},{461,33,16,.84f},{509,36,9,.91f},
                    {548,31,3,.87f},{617,20,1,.74f},{698,13,0,0}});
            stroke({{57,-40,17,.93f},{151,-40,11,.83f},{220,-36,5,.95f},{287,-26,5,.80f},
                    {321,-24,1,.84f},{397,-17,6,.89f},{430,-21,8,.93f},{496,-21,5,.9f},
                    {551,-19,7,.85f},{615,-8,10,.89f},{694,-4,5,.92f},{837,-9,2,.76f},{903,-6,0,0}});
            stroke({{175,-38,3,.83f},{241,-52,3,.87f},{326,-55,1,.75f},{413,-55,2,.82f},
                    {460,-60,1,.64f},{505,-57,0,0}});
            stroke({{99,39,9,.89f},{171,58,4,.88f},{263,63,2,.81f},{286,62,1,.65f},
                    {358,51,2,.8f},{448,47,3,.85f},{528,44,1,.75f},{565,49,0,0}});
            stroke({{204,1,0,0},{254,5,3,.85f},{330,4,5,.89f},{374,11,3,.84f},
                    {426,21,1,.77f},{474,15,4,.79f},{548,10,2,.93f},{636,-1,1,.75f}});
            stroke({{434,10,0,0},{506,5,15,.33f},{576,-2,19,.56f},{612,4,25,.64f},
                    {656,5,20,.68f},{768,13,5,.49f},{836,13,0,0}});
        }
        // Detached whiskers and clusters of splashes instead of a uniform spray.
        for (int i=0; i<14; ++i) {
            int x=int(113+584*rand());
            float y=(i%2 ? -1.f : 1.f)*(35+rand()*39);
            float h=y+(rand()-.5f)*22;
            float w=.6f+2.6f*rand();
            stroke({{x,y,0,0},{x+9,y,w,.78f},{x+33,(y+h)*.5f,.5f*w,.69f},
                    {x+int(49+rand()*87),h,0,0}});
        }
        for (int i=0; i<50; ++i) {
            float x=47+rand()*802, y=(i%2 ? 1.f : -1.f)*(24+rand()*68);
            for (int k=0; k<5; ++k) {
                float r=.63f+rand()*rand()*(k ? 2.4f : 4.2f);
                drop(x+53*(rand()-.5f),row+128+y+25*(rand()-.5f),
                     r*(1.07f+rand()*.95f),r,(rand()-.5f)*.96f,.42f+rand()*.53f);
            }
        }
    }

    // The bottom row is projected onto the floor. Cell zero contains
    // only the wet surface, so it cannot carry any specks outwards.
    void patch(int cell) {
        row=768;
        int cx=cell*256+128,cy=row+128;
        unsigned seed=serial+=14753;
        if (!cell) {
            for (int y=0; y<256; ++y) {
                for (int x=0; x<256; ++x) {
                    float grain=ripple(seed+130,x*.047f)+ripple(seed+426,y*.058f)
                        +.57f*ripple(seed+293,(x+y)*.103f)+.22f*(rand()-.5f);
                    mark(x,row+y,.992f+.032f*grain+.022f*(rand()-.5f));
                }
            }
            return;
        }
        // Some splashes land inside the future pool. The wet front will
        // cover them in place. Leave other clusters beyond its final rim.
        for (int i=0; i<26; ++i) {
            float angle=6.2831853f*rand();
            float radius=i<18 ? 37+51*rand() : 92+14*rand();
            float size=1.2f+2.7f*rand();
            for (int k=0; k<5; ++k) {
                float a=angle+.19f*(rand()-.5f);
                float d=radius+14*(rand()-.5f);
                float r=k ? .64f+rand()*rand()*1.85f : size;
                drop(cx+d*std::cos(a),cy+d*std::sin(a),1.25f*r,r,a,.61f+.37f*rand());
            }
        }
    }

    Atlas() {
        for (int i=0; i<3; ++i) swath(i);
        for (int i=0; i<4; ++i) patch(i);
        // Keep the neutral corner isolated from the first swath, including
        // the adjacent transparent and half-coverage calibration squares.
        for (int y=0; y<8; ++y)
            for (int x=0; x<24; ++x)
                mask[y*dragSize+x]=x<8 ? 255 : (x<16 ? 0 : 128);
    }
};
} // namespace

const unsigned char* drag_pixels() {
    static const Atlas atlas;
    return atlas.mask;
}

float drag_sample(float u,float v) {
    float x=std::clamp(u*dragSize-.5f,0.f,float(dragSize-1));
    float y=std::clamp(v*dragSize-.5f,0.f,float(dragSize-1));
    unsigned i=std::min(unsigned(x),dragSize-2),j=std::min(unsigned(y),dragSize-2);
    const auto* p=drag_pixels()+j*dragSize+i;
    return mix(mix(p[0],p[1],x-i),mix(p[dragSize],p[dragSize+1],x-i),y-j)/255.f;
}
} // namespace wounds
