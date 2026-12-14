/* report.h - text and JSON reports, and blocking audio playback for the CLI. */
#ifndef SC_REPORT_H
#define SC_REPORT_H
#include <stdio.h>
#include "score.h"
#include "theory.h"
#include "guitar.h"

void report_print(FILE *f, const Score *s, const Suggestion sg[NLEVELS], const GuitarDB *db,
                  int only_level, int diagrams, int shownotes);
int  report_json(const char *path, const Score *s, const Suggestion sg[NLEVELS], const GuitarDB *db);
void key_name(const Score *s, char *out);
void audio_play_blocking(const float *stereo, int frames, int rate);

#endif
