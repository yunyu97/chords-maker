/* guitar.h - acoustic-guitar chord voicings from chords-db (MIT, tombatossals). */
#ifndef SC_GUITAR_H
#define SC_GUITAR_H
#include "score.h"

typedef struct {
    int frets[6];     /* low E .. high E; -1 muted, 0 open, else fret relative to base_fret */
    int fingers[6];
    int base_fret;    /* 1 = nut position */
    int barre;        /* relative fret of the barre, 0 if none */
    int midi[6]; int nmidi;
    int open;         /* first position, no barre, all frets <= 3: "easy" */
} Voicing;

typedef struct { Voicing *v; int n; } VoicingList;

typedef struct {
    VoicingList list[12][Q_COUNT];
    int loaded;
} GuitarDB;

enum { LEVEL_EASY, LEVEL_NORMAL, LEVEL_HARD, NLEVELS };
extern const char *level_name[NLEVELS];

int  guitar_load(GuitarDB *db, const char *json_path);   /* 1 on success */
int  guitar_load_default(GuitarDB *db, const char *argv0);
void guitar_free(GuitarDB *db);

/* Best voicing of a chord for a level, or -1 when the chord is not allowed at that level. */
int  guitar_pick(const GuitarDB *db, int root, int quality, int level);
const Voicing *guitar_voicing(const GuitarDB *db, int root, int quality, int idx);
const char *voicing_kind(const Voicing *v);   /* "open", "barre", "other" */

/* Multi-line ASCII fretboard diagram. out must hold >= 512 bytes. */
void guitar_diagram_text(const Voicing *v, const char *name, char *out);

#endif
