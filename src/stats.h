#ifndef MAXDYNAMICS_STATS_H
#define MAXDYNAMICS_STATS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Where the time of a frame goes, one line a second in the log. Nothing is
   measured while the log is off. */

/* Our hooks, the physics step, posing a corpse, reading the level around one,
   showing the frame. */
enum { STAT_HOOKS, STAT_PHYSICS, STAT_POSE, STAT_LEVEL, STAT_PRESENT, STAT_PARTS };

/* Each part counts its own time only: entering one stops the clock of the one
   around it. */
void stats_enter(int part);
void stats_leave(void);
/* A frame has been shown. */
void stats_frame(void);
void stats_reset(void);
/* Cumulative QPC ticks, including Present during level transitions. */
long long stats_present_ticks(void);

#ifdef __cplusplus
}
#endif

#endif
