/* sheet.h - the suggested chords written on the page images (lead-sheet style). */
#ifndef SC_SHEET_H
#define SC_SHEET_H
#include "theory.h"

typedef struct {
    int page;
    float x, y;        /* left end of the baseline, page pixels */
    float size;        /* text height, page pixels */
    char name[24];
    int slot;          /* index into the suggestion's slots */
} SheetLabel;

/* where to write each chord: above the line of music, where the chord starts, only when
   it changes. Returns the number of labels (max at most). */
int sheet_chord_labels(const Score *s, const Suggestion *g, SheetLabel *out, int max);

/* write the page(s) with the chords on them as PNG: path, or path-2.png ... for more pages.
   With db, a chart of the chord diagrams (every chord used) is added above the first page.
   Returns the number of files written. */
int sheet_png_write(const Score *s, const Suggestion *g, const GuitarDB *db, const char *path);

/* the distinct chord shapes of a suggestion, in order of first use (for a chord chart) */
int sheet_chords_used(const Suggestion *g, ScChord *shape, int *voicing, int max);
#endif
