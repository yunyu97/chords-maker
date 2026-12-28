/* pick.h - fingerstyle: which strings are plucked, and when. */
#ifndef SC_PICK_H
#define SC_PICK_H
#include "score.h"
#include "guitar.h"
#include "theory.h"
#include "ocr.h"

typedef struct {
    int at;                 /* ticks from the start of the measure */
    int n;
    int str[6];             /* strings plucked together, 0 = low E ... 5 = high E */
    int fret[6];            /* counted from the capo */
    int midi[6];            /* as it sounds */
    int exact[6];           /* 1 = this fret is printed on the page; 0 = a string of the held chord ("x") */
    int how;                /* PK_*: plucked, rolled or strummed */
    int slot;               /* index of the chord in effect */
} Pluck;

/* What the fingers do in measure m. printed = follow the picking printed on the sheet's TAB
 * (measures without any fall back to the pattern); else a pattern by time signature:
 * bass 3 2 3 1 3 2 3 in 4/4, bass 3 2 1 2 3 in 3/4 and 6/8. Returns the number of plucks. */
int pick_measure(const Score *s, const Suggestion *sg, const GuitarDB *db, int printed, int m, Pluck *out, int max);

/* where measure m starts and ends; returns 0 when there is no such measure */
int measure_span(const Score *s, const Suggestion *sg, int m, int *ms, int *me);

/* --- reading the picking from a TAB staff ("x" = pluck this string of the chord) --- */
typedef struct {
    double x;
    int mask;               /* bit 0 = low E */
    signed char fret[6];    /* printed fret, -1 = "x" */
    int how;                /* PK_* */
    int dur;                /* from stem, beams and dot; 0 unknown */
} TabPick;
int tab_read_picks(const Bin *b, const Staff *st, TabPick *out, int max);
/* columns of one row, in order of x -> score time; anc/staff as for x_to_tick */
void picks_to_score(Score *s, const TabPick *p, int n, const Anchor *anc, int nanc, int staff);
#endif
