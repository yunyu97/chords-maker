/* theory.h - key detection and guitar chord suggestion. */
#ifndef SC_THEORY_H
#define SC_THEORY_H
#include "score.h"
#include "guitar.h"

typedef struct {
    int start, len;    /* ticks */
    ScChord sounding;    /* the chord as it sounds */
    ScChord shape;       /* the chord shape to finger (sounding minus capo) */
    int voicing;       /* index into the chords-db list of the shape, -1 none */
    double fit;        /* 0..1: how well the notes of this slot fit the chord */
} ChordSlot;

typedef struct {
    int level;
    int capo;
    ChordSlot *slots; int nslots;
    double total;
} Suggestion;

enum { GRAIN_AUTO, GRAIN_MEASURE, GRAIN_HALF, GRAIN_BEAT };

/* Krumhansl-Schmuckler key finding (Krumhansl & Kessler 1982 profiles),
 * steered by the key signature and the printed chord symbols when present.
 * Sets s->key_tonic and s->key_minor unless the source declared them. */
void theory_detect_key(Score *s, int force);

/* Song sheets often print chord shapes for a capo ("play in G, capo 2" over a tune in A). Finds the
 * capo that makes the printed chords fit the sheet's key and melody, sets s->sheet_capo and turns
 * the printed chords into sounding ones. */
void theory_sheet_capo(Score *s);

/* Fit chords to the score at a difficulty level. Returns 1 on success. */
int  theory_suggest(const Score *s, const GuitarDB *db, int level, int grain, Suggestion *out);
void suggestion_free(Suggestion *sg);

/* Compare two chords the way MIREX "majmin" does: same root and same third (major/minor family). */
int  chord_majmin_equal(const ScChord *a, const ScChord *b);
int  chord_is_minorish(int quality);

#endif
