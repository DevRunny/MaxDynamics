#ifndef MAXDYNAMICS_CAB_SHAPE_H
#define MAXDYNAMICS_CAB_SHAPE_H

#include "door.h"
#include <string.h>

/* The first two handlers share a cab, expressed in the second mesh's
   axes. The third carries an open deck with its own local origin. */
static const float kCabFeet[CAB_COUNT][3] = {
    {-.125f, 4.0625f, 3.15625f},
    {-.19415283f, 4.0625f, 3.33477402f},
    {1.84375f, 2.625f, .46875f}
};

static __inline void cab_shape(int driver, CabSample* out) {
    /* Boxes fitted to the inside faces of the campaign meshes, with Y
       relative to the floor. Keep the windshield opening and the exit
       to the left step clear. No mesh extraction during a hit. */
    static const CabPanel shell[] = {
        {{-.15625f, -.03125f, 3.125f},   {.59375f, .03125f, .5f}, 0},       /* floor */
        {{-.125f, 2.15625f, 3.0f},       {.625f, .03125f, .75f}, 0},        /* roof */
        {{-.125f, 1.1875f, 2.28125f},    {.625f, .9375f, .03125f}, 0},      /* back */
        {{-.125f, .134153f, 2.446653f},  {.625f, .220971f, .03125f}, -.785398f},
        {{.46875f, 1.0625f, 3.0f},       {.03125f, 1.125f, .75f}, 0},       /* right side */
        {{-1.25f, -.0625f, 3.09375f},    {.5f, .03125f, .46875f}, 0},       /* left step */
        {{-.71875f, 1.0625f, 3.6875f},   {.03125f, 1.0625f, .0625f}, 0},    /* posts */
        {{-.71875f, .893436f, 3.7924f},  {.03125f, .8113f, .1f}, -.174533f},
        {{.46875f, .893436f, 3.7924f},   {.03125f, .8113f, .1f}, -.174533f},
        {{-.125f, 1.910126f, 3.691165f}, {.5625f, .220452f, .03125f}, -.124355f} /* visor */
    };
    /* The footwells have different slopes. The lower front panel leans
       back by five degrees on the first truck and ten on the second. */
    static const CabPanel front[2][2] = {
        {
            {{-.125f, .042255f, 3.773245f}, {.5625f, .03125f, .150948f}, -.48181f},
            {{-.125f, .405534f, 3.884972f}, {.5625f, .265288f, .015625f}, -.0872665f}
        },
        {
            {{-.125f, .06253f, 3.818659f}, {.5625f, .03125f, .20109f}, -.466488f},
            {{-.125f, .475627f, 3.948102f}, {.5625f, .296538f, .015625f}, -.174533f}
        }
    };
    /* Part2_Level2b, ::cr::ride.DO. The script starts the operator at
       Y=2.75. The deck is at 2.625, the cabinet and sides reach 3.625
       and the handrails reach 3.75. Keep the two floor panels and the
       cabinet first for the boarding test. Y is relative to the deck. */
    static const CabPanel ride[] = {
        {{.640625f, -.125f, .0625f},       {1.890625f, .125f, 2.359375f}, 0},
        {{-1.890625f, -.125f, -.7109375f}, {.640625f, .125f, 1.5859375f}, 0},
        {{-1.875f, .5f, 1.625f},           {.625f, .5f, .75f}, 0},
        /* Side screens and handrails. Leave the top open. */
        {{-2.546875f, .5f, .0625f},        {.015625f, .5f, 2.359375f}, 0},
        {{2.546875f, .5f, .0625f},         {.015625f, .5f, 2.359375f}, 0},
        {{0, .5f, -2.3125f},               {2.5625f, .5f, .015625f}, 0},
        {{0, .5f, 2.4375f},                {2.5625f, .5f, .015625f}, 0},
        {{-2.46875f, 1.0625f, .0625f},     {.15625f, .0625f, 2.125f}, 0},
        {{2.6875f, 1.0625f, .0625f},       {.1875f, .0625f, 2.125f}, 0},
        {{.125f, 1.0625f, -2.25f},         {2.75f, .0625f, .1875f}, 0},
        {{.125f, 1.0625f, 2.375f},         {2.75f, .0625f, .1875f}, 0},
        /* Switch posts and housings. */
        {{2.453125f, .34375f, .0625f},     {.046875f, .34375f, .09375f}, 0},
        {{-2.453125f, .34375f, .0625f},    {.046875f, .34375f, .09375f}, 0},
        {{0, .34375f, 2.359375f},          {.09375f, .34375f, .046875f}, 0},
        {{0, .34375f, -2.234375f},         {.09375f, .34375f, .046875f}, 0},
        {{-2.375f, .8125f, .0625f},        {.125f, .125f, .25f}, 0},
        {{2.375f, .8125f, .0625f},         {.125f, .125f, .25f}, 0},
        {{0, .8125f, 2.3125f},             {.25f, .125f, .125f}, 0},
        {{0, .8125f, -2.1875f},            {.25f, .125f, .125f}, 0}
    };
    enum { shellCount = sizeof shell / sizeof shell[0], rideCount = sizeof ride / sizeof ride[0] };
    int i;
    out->count = 0;
    out->openDeck = driver == CAB_RIDE;
    if (out->openDeck) {
        if ((int)rideCount > MAX_CAB_PANELS)
            return;
        memcpy(out->panel, ride, sizeof ride);
        out->count = rideCount;
    } else {
        if (driver < 1 || driver > 2 || shellCount + 2 > MAX_CAB_PANELS)
            return;
        memcpy(out->panel, shell, sizeof shell);
        memcpy(out->panel + shellCount, front[driver - 1], sizeof front[0]);
        out->count = shellCount + 2;
    }
    for (i = 0; i < out->count; ++i) {
        out->panel[i].center[0] -= kCabFeet[driver - 1][0];
        out->panel[i].center[2] -= kCabFeet[driver - 1][2];
    }
}

#endif
