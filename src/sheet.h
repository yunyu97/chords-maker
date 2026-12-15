/* sheet.h - the suggested chords written on the page images (lead-sheet style). */
#ifndef SC_SHEET_H
#define SC_SHEET_H
#include "theory.h"

typedef struct {
    int page;
    float x, y;        /* left end of the baseline, page pixels */
    float size;        /* text height, page pixels */
    char name[24];
} SheetLabel;

/* where to write each chord: above the line of music, where the chord starts, only when
   it changes. Returns the number of labels (max at most). */
int sheet_chord_labels(const Score *s, const Suggestion *g, SheetLabel *out, int max);

/* write the page(s) with the chords on them as PNG: path, or path-2.png ... for more pages.
   Returns the number of files written. */
int sheet_png_write(const Score *s, const Suggestion *g, const char *path);
#endif
