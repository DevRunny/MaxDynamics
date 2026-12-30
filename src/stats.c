#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include "stats.h"
#include "config.h"
#include "game.h"
#include "ragdoll.h"

enum { kDeep = 16 };

static LARGE_INTEGER g_freq;
static LONGLONG g_mark;            /* when the part on top last started counting */
static int g_stack[kDeep];
static int g_depth;
static LONGLONG g_part[STAT_PARTS];                        /* this frame */
static LONGLONG g_sum[STAT_PARTS], g_peak[STAT_PARTS];     /* this second */
static LONGLONG g_shown, g_since, g_total, g_worst, g_worst_mod;
static int g_frames;
static LONGLONG g_present_ticks;

long long stats_present_ticks(void) {
    return g_present_ticks;
}

void stats_reset(void) {
    g_depth = g_frames = 0;
    g_mark = g_shown = g_since = g_total = g_worst = g_worst_mod = 0;
    memset(g_part, 0, sizeof g_part);
    memset(g_sum, 0, sizeof g_sum);
    memset(g_peak, 0, sizeof g_peak);
}

static LONGLONG ticks(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

static void charge(LONGLONG now) {
    if (g_depth > 0 && g_depth <= kDeep)
        g_part[g_stack[g_depth - 1]] += now - g_mark;
    g_mark = now;
}

void stats_enter(int part) {
    if (!config_log())
        return;
    charge(ticks());
    if (g_depth < kDeep)
        g_stack[g_depth] = part;
    g_depth++;
}

void stats_leave(void) {
    if (!config_log() || g_depth <= 0)
        return;
    charge(ticks());
    g_depth--;
}

static double ms(LONGLONG t) {
    return 1000.0 * (double)t / (double)g_freq.QuadPart;
}

void stats_frame(void) {
    LONGLONG now, frame, mod;
    double each;
    int i, bodies, moving;
    if (!config_log())
        return;
    if (!g_freq.QuadPart)
        QueryPerformanceFrequency(&g_freq);
    now = ticks();
    g_present_ticks += g_part[STAT_PRESENT];
    if (!g_shown) {
        g_shown = g_since = now;
        memset(g_part, 0, sizeof g_part);
        return;
    }
    frame = now - g_shown;
    g_shown = now;
    mod = g_part[STAT_HOOKS] + g_part[STAT_PHYSICS] + g_part[STAT_POSE] + g_part[STAT_LEVEL];
    for (i = 0; i < STAT_PARTS; i++) {
        g_sum[i] += g_part[i];
        if (g_part[i] > g_peak[i])
            g_peak[i] = g_part[i];
        g_part[i] = 0;
    }
    g_total += frame;
    g_frames++;
    if (frame > g_worst) {
        g_worst = frame;
        g_worst_mod = mod;
    }
    if (now - g_since < g_freq.QuadPart)
        return;
    each = 1.0 / g_frames;
    bodies = ragdoll_count(&moving);
    game_log("frames %d fps %.1f, ms avg %.2f worst %.2f (mod %.2f) | present %.2f"
        " | mod avg/worst: hooks %.2f/%.2f physics %.2f/%.2f pose %.2f/%.2f level %.2f/%.2f | bodies %d moving %d reacting %d",
        g_frames, g_frames * 1000.0 / ms(g_total), ms(g_total) * each, ms(g_worst), ms(g_worst_mod),
        ms(g_sum[STAT_PRESENT]) * each,
        ms(g_sum[STAT_HOOKS]) * each, ms(g_peak[STAT_HOOKS]),
        ms(g_sum[STAT_PHYSICS]) * each, ms(g_peak[STAT_PHYSICS]),
        ms(g_sum[STAT_POSE]) * each, ms(g_peak[STAT_POSE]),
        ms(g_sum[STAT_LEVEL]) * each, ms(g_peak[STAT_LEVEL]),
        bodies, moving, ragdoll_reaction_count());
    g_since = now;
    g_total = g_worst = g_worst_mod = 0;
    g_frames = 0;
    memset(g_sum, 0, sizeof g_sum);
    memset(g_peak, 0, sizeof g_peak);
}
