/* player.h - render the melody with a piano voice and the suggested chords
 * with a plucked acoustic-guitar voice. The piano is a SoundFont played by
 * TinySoundFont (MIT) when one is found, otherwise a small built-in
 * additive piano model. The guitar is Karplus-Strong string synthesis. */
#ifndef SC_PLAYER_H
#define SC_PLAYER_H
#include "score.h"
#include "theory.h"

typedef struct Player Player;

Player *player_create(const char *sf2_path, const char *argv0, int rate);
void    player_destroy(Player *p);
const char *player_voice_name(const Player *p);

/* sg may be NULL (melody only). tempo_scale 1.0 = as written. */
void    player_load(Player *p, const Score *s, const Suggestion *sg, const GuitarDB *db,
                    int play_melody, int play_chords, int play_accomp, double tempo_scale);
int     player_render(Player *p, float *stereo, int frames);  /* frames written; < frames at the end */
void    player_seek(Player *p, double seconds);
double  player_time(const Player *p);
double  player_length(const Player *p);
int     player_tick(const Player *p);                          /* score tick being played */

/* how the chords are strummed: STRUM_* (strum.h); takes effect at the next player_load */
void    player_set_strum(Player *p, int kind);
int     player_strum(const Player *p);

/* render everything into a newly allocated stereo buffer */
float  *player_render_all(Player *p, int *frames);

#endif
