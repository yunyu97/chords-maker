/* staff.h - staff detection and the staff-notation / TAB readers. */
#ifndef SC_STAFF_H
#define SC_STAFF_H
#include "ip.h"

typedef struct {
    int nlines;          /* 5 = notation staff, 6 = guitar TAB */
    double y[6];         /* line centres, top to bottom */
    double d;            /* line spacing (staff space) */
    int t;               /* line thickness */
    int x0, x1;          /* horizontal extent */
    int system;          /* staves joined by bar lines share a system number */
    double lo, hi;       /* vertical band that belongs to this staff */
} Staff;

int  find_staves(const Bin *b, Staff *st, int max);
void remove_staff_lines(Bin *b, const Staff *st, int n);
void remove_slurs(Bin *b, const Staff *st, int n);   /* after remove_staff_lines */
void group_systems(const Bin *nb, const Comp *c, int nc, Staff *st, int n);

/* A recognised musical event on one staff, before timing is resolved. */
typedef struct {
    double x;            /* horizontal position (head centre) */
    int npitch;
    int pitch[SC_MAXPITCH];
    int step[SC_MAXPITCH];  /* staff position, for ties */
    int dur;             /* ticks, 0 = unknown */
    int is_rest, whole_rest, tie_next, grace;
    int barline;         /* 1: this is a bar line marker, not a note */
    int repeat;          /* bar line: 1 = repeat starts after it (|:), 2 = repeat ends before it (:|) */
    int final_bar;
    int meter;           /* bar line: a time signature from here on, num * 16 + den (0 none) */
    SrcBox box;
} Ev;

typedef struct { Ev *e; int n, cap; } EvList;
void evlist_add(EvList *l, Ev e);

typedef struct {
    int fifths, fifths_found;
    int ts_num, ts_den, ts_found;
} StaffHeader;

/* reads one notation staff (staff lines already removed from nb) */
int read_notation_staff(const Bin *orig, const Bin *nb, const Integral *I, const Comp *c, int nc, const int *labels,
                        const Staff *st, int page, StaffHeader *hdr, EvList *out, int carry_fifths);

/* reads one TAB staff: events with pitches (rhythm from stems if present, else from spacing) */
int read_tab_staff(const Bin *orig, const Bin *nb, const Comp *c, int nc, const Staff *st, int page, EvList *out);

/* the fret numbers on a TAB staff, left to right (two-digit frets joined; digit -1 = joined into another);
 * barx (optional, maxbar entries) receives the bar lines */
typedef struct { int x0, y0, x1, y1, id; int digit; int string; float dist; } TabDigit;   /* string 0 = top line */
int tab_glyph(const Bin *orig, const Bin *nb, const Staff *st, int x0, int y0, int x1, int y1, float *dist);   /* '0'..'9' */
int tab_digits(const Bin *orig, const Bin *nb, const Comp *c, int nc, const Staff *st, TabDigit *dg, int max, double *barx, int *nbarx, int maxbar);

/* horizontal position -> score time on a melody staff (bar lines and note starts) */
typedef struct { int staff; double x; int tick; } Anchor;

/* turn events into the score: measures, time signature, pickup.
 * anchors (optional) receives x -> tick pairs for each staff, used to place an accompaniment. */
void events_to_score(Score *s, EvList *staves, int nstaves, const StaffHeader *hdr, Anchor **anchors, int *nanchors);

#endif
