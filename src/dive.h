#ifndef MAXDYNAMICS_DIVE_H
#define MAXDYNAMICS_DIVE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Animation starts on the player. -1 leaves that half of the body playing. */
void dive_animation(void* player, int lower, int upper);
void dive_reset(void);
int dive_active(void);
/* Once per simulation frame, in level coordinates. Returns 1 for a small
   horizontal correction to the player's position, in metres. */
int dive_frame(void* player, const float at[3], float seconds, int slow, float shift[3]);
/* Match a separately placed weapon to the render pose, in player space. */
int dive_attachment(void* player, const char* name, const float place[12], float bone[12]);
/* The brace belongs to the draw only, between addTo and remove. */
void dive_draw(void* top, const float placement[12]);
void dive_remove(void* top);

#ifdef __cplusplus
}
#endif
#endif
