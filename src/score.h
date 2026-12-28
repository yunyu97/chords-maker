/* score.h - the in-memory model of a piece of music.
 *
 * Every reader (staff-notation OMR, guitar TAB, jianpu, chord sheets, ABC)
 * produces a Score; the theory engine, the player and the exporters consume it.
 *
 * Time is measured in ticks, TPQ ticks per quarter note.
 */
#ifndef SC_SCORE_H
#define SC_SCORE_H

#include <stddef.h>

#define TPQ 480
#define SC_MAXPITCH 8

enum { SRC_NONE, SRC_ABC, SRC_STAFF, SRC_TAB, SRC_JIANPU, SRC_CHORDSHEET };

/* where a symbol was found on the page (for the GUI overlay) */
typedef struct {
    int page;          /* -1: not from an image */
    int x, y, w, h;    /* pixels in the page image */
} SrcBox;

typedef struct {
    int start;                 /* tick */
    int dur;                   /* ticks */
    int npitch;                /* 0 = rest */
    int pitch[SC_MAXPITCH];    /* MIDI numbers, highest first */
    int tie_next;              /* tied to the next note of the same pitch */
    int measure;
    SrcBox box;
} Note;

/* chord qualities, see chord_quality[] in score.c */
enum {
    Q_MAJ, Q_MIN, Q_7, Q_M7, Q_MAJ7, Q_SUS4, Q_SUS2, Q_DIM, Q_AUG, Q_6, Q_M6,
    Q_ADD9, Q_9, Q_M7B5, Q_DIM7, Q_7SUS4, Q_M9, Q_MAJ9, Q_5, Q_COUNT
};

typedef struct {
    const char *name;      /* short id */
    const char *suffix;    /* display suffix after the root, e.g. "m7" */
    const char *dbsuffix;  /* chords-db suffix */
    int ntones;
    int tones[6];          /* intervals above the root, root first */
    double complexity;     /* 0 = plain triad */
} ChordQuality;

extern const ChordQuality chord_quality[Q_COUNT];

typedef struct {
    int root;      /* pitch class 0..11, -1 = N.C. */
    int quality;   /* Q_* */
    int bass;      /* pitch class of a slash bass, -1 if none */
} ScChord;

typedef struct {
    int start;     /* tick */
    ScChord chord;
    char text[24]; /* as printed */
    SrcBox box;
} ChordSym;

/* picking printed on a TAB under the chords: strings played together */
enum { PK_PLUCK, PK_ROLL, PK_DOWN, PK_UP };   /* fingers, rolled chord (wavy arrow), strum low to high (arrow up the page), high to low */
typedef struct {
    int start;             /* tick */
    int mask;              /* strings, bit 0 = low E */
    signed char fret[6];   /* printed fret, -1 = the fret of the held chord ("x") */
    int how;               /* PK_* */
} PickMark;

/* one line of music on a page (a system: voice + piano, or a single staff, or a jianpu row)
   with a map from time to horizontal position, for the playback bar */
typedef struct {
    int page;
    float y0, y1;      /* vertical extent of the whole system */
    float d;           /* staff space (bar width) */
    int n;
    float *x;          /* positions, in time order */
    int *t;            /* ticks */
} PlayLine;

/* road map: repeats, endings and jumps. Start-type marks (repeat start, volta, segno, coda)
   sit at the tick where their measure starts; end-type marks (repeat end, To Coda, D.C.,
   D.S., Fine) at the tick where their measure ends. */
enum { RM_REPEAT_START, RM_REPEAT_END, RM_VOLTA, RM_SEGNO, RM_CODA, RM_TOCODA, RM_DC, RM_DS, RM_FINE };
enum { AL_END = 0, AL_FINE = 1, AL_CODA = 2 };
typedef struct {
    int kind;
    int tick;
    int tick_end;   /* RM_VOLTA: end of the ending */
    int n;          /* RM_VOLTA: bitmask of passes (1<<0 = "1."); RM_DC/RM_DS: AL_* */
} RoadMark;

/* a measure read from a page: do its notes add up to the time signature? */
typedef struct {
    int staff, first, last;   /* its events in the reader's lists */
    int total, want;          /* ticks found, ticks expected */
    int ok;
} BarCheck;

typedef struct {
    char title[128];
    int src;               /* SRC_* */
    int key_fifths;        /* key signature: -7..7 */
    int key_tonic;         /* detected/declared tonic pc, -1 unknown */
    int key_minor;         /* 1 = minor */
    int ts_num, ts_den;    /* time signature */
    int ts_found;          /* 1 if read from the page, 0 if inferred */
    int meter_changes;     /* how often the time signature changes (read from the page) */
    int tempo;             /* quarter notes per minute */
    int pickup;            /* ticks of an anacrusis before measure 1, 0 if none */

    Note *notes; int nnotes, capnotes;
    ChordSym *chords; int nchords, capchords;   /* chord symbols printed in the source (as they sound) */
    int sheet_capo;                             /* the printed names are shapes for a capo on this fret; 0 none */
    PickMark *picks; int npicks, cappicks;      /* the picking printed on the sheet, in time order */
    Note *acc; int nacc, capacc;                /* accompaniment (e.g. the piano under a song):
                                                   harmony evidence and optional playback, never the melody */
    int *mstart; int nmeasures, capm;           /* tick where each measure starts */
    PlayLine *plines; int nplines;              /* where the music is on the pages */
    RoadMark *marks; int nmarks;                /* repeats, endings, D.C./D.S./Coda/Fine */
    BarCheck *checks; int nchecks;              /* one per measure when read from a page, else none */
    int bars_bad, bars_fixed;                   /* measures that did not add up at first, and those corrected by looking again */
    int end_tick;

    /* page images the score was read from (grey, 8 bit), kept for the GUI */
    int npages;
    unsigned char *page_pix[16];
    int page_w[16], page_h[16];
    char warnings[1024];
} Score;

void score_init(Score *s);
void score_free(Score *s);
Note *score_add_note(Score *s);
ChordSym *score_add_chord(Score *s);
PickMark *score_add_pick(Score *s);
Note *score_add_acc(Score *s);
void score_add_mark(Score *s, int kind, int tick, int tick_end, int n);
/* the order of playing: segments of written time (start, length), in performance order */
int  score_play_segments(const Score *s, int *wstart, int *wlen, int max);
/* the performance as spans of written ticks: written [wa, wb) is heard from performance tick p */
typedef struct { int wa, wb, p; } PlaySpan;
int  score_play_spans(const Score *s, PlaySpan **out);          /* malloc'd; returns the count (>= 1) */
int  play_spans_perf(const PlaySpan *sp, int n, int wtick, int *perf, int max);  /* every time a written tick is heard */
int  play_spans_written(const PlaySpan *sp, int n, int ptick);  /* the written tick heard at a performance tick */
enum { MF_REPEAT_START = 1, MF_REPEAT_END = 2, MF_SEGNO = 4, MF_CODA = 8, MF_TOCODA = 16, MF_FINE = 32,
       MF_VOLTA_START = 64, MF_VOLTA_END = 128, MF_JUMP = 256 };
int  score_measure_flags(const Score *s, int m, int *volta, int *jump, int *al);
void score_add_playline(Score *s, int page, float y0, float y1, float d, const float *x, const int *t, int n);
/* page position of a tick: returns the line index or -1 */
int  score_playline_at(const Score *s, int tick, float *x);
void score_add_measure(Score *s, int tick);
void score_finish(Score *s);   /* sort, fix measures, resolve ties, compute end */
int  score_measure_len(const Score *s);
void score_warn(Score *s, const char *fmt, ...);
void score_transpose(Score *s, int semis);

/* pitch helpers */
const char *pc_name(int pc, int prefer_flats);
void midi_name(int midi, char *out, int prefer_flats); /* e.g. "C#4" */
int  key_prefers_flats(const Score *s);
int  fifths_to_major_tonic(int fifths);

/* chords */
int  chord_parse(const char *text, ScChord *out);              /* 1 on success */
void chord_name(const ScChord *c, char *out, int prefer_flats);
int  chord_has_pc(const ScChord *c, int pc);
int  chord_pcs(const ScChord *c, int *pcs);                    /* returns count */

#endif
