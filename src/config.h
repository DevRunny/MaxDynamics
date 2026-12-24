#ifndef MAXRAGDOLLS_CONFIG_H
#define MAXRAGDOLLS_CONFIG_H

#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The player's settings, MaxRagdolls.ini next to the game. */

/* Reads the file, writing it with the defaults first when it is not there.
   Anything missing or unreadable keeps its default. */
void config_load(const wchar_t* path);
/* Whether the log file is wanted. Off until a file turns it on. */
int config_log(void);
/* Frames a second the mod holds the game to, 0 for no limit. */
int config_max_fps(void);
/* How many times as hard as usual a weapon (WEAPONID_*, 0 when unknown)
   throws bodies, 0 to 5. */
float config_push(int weapon);
/* How heavy bodies are, 0.2 to 5: pushes are divided by it. */
float config_weight(void);
/* How many times as hard as usual bodies fall, 0.2 to 3. */
float config_gravity(void);
/* Seconds the game's blown-away animation plays before the bodies take over. */
float config_blast_time(void);
/* Seconds it plays for a man who burns to death. */
float config_burn_time(void);

#ifdef __cplusplus
}
#endif

#endif
