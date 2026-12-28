/* strum.h - how the guitar part strums each measure: down and up strokes in time. */
#ifndef SC_STRUM_H
#define SC_STRUM_H
#include "score.h"

enum { STRUM_BEATS, STRUM_FOLK, STRUM_EIGHTHS,
       STRUM_FINGERS,   /* fingerstyle: a picking pattern (pick.h) */
       STRUM_SHEET,     /* fingerstyle as printed on the sheet's TAB */
       STRUM_COUNT };

typedef struct {
    int at;          /* ticks from the start of the measure */
    int up;          /* 0 = down stroke (low string to high), 1 = up stroke */
    float vel;       /* loudness 0..1 (accents louder) */
} Stroke;

typedef struct {
    const char *name;      /* "Beats", "Folk", "Eighths" */
    int slot;              /* ticks per counting slot shown (an eighth or a beat) */
    int nslots;            /* slots in a measure */
    char grid[32];         /* one char per slot: 'D', 'U' or '-' (no stroke) */
    char count[32][4];     /* what to count on each slot: "1", "&", "2", ... */
    int nstroke;
    Stroke st[32];
} StrumPattern;

/* the pattern for this score's time signature; kind = STRUM_*. Fingerstyle kinds
 * give the beats; their plucks come from pick_measure (pick.h). */
void strum_pattern(const Score *s, int kind, StrumPattern *out);
const char *strum_kind_name(int kind);
int strum_kind_parse(const char *name);     /* "beats", "folk", "eighths", "fingers", "sheet"; -1 unknown */
#endif
