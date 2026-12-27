/* barfix.h - re-reading single bars that do not add up. */
#ifndef SC_BARFIX_H
#define SC_BARFIX_H
#include "staff.h"

/* where one melody line is on its page */
typedef struct {
    int page;
    double y0, y1;     /* the band that belongs to it */
    double x0, x1, d;
    int kind;          /* 0 notation, 1 TAB, 2 notation with a TAB staff under it */
    Staff st[2];       /* its staff lines (and the TAB staff's) */
    double margin;     /* how much is cut out left of the staff lines */
} LineInfo;

/* re-reads every bar of the lists whose notes do not add up; returns how many it corrected.
   nbad: how many there were. */
int bars_reread(const Score *pages, EvList *lists, int nl, const LineInfo *li, const StaffHeader *hdr, int *nbad);

/* omr.c: read a strip cut from a line of music: from height y0 on the page down, enlarged f times */
void read_strip(PageImage *im, const LineInfo *li, double y0, double f, StaffHeader *hdr, EvList *out);
#endif
