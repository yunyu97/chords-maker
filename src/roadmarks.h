/* roadmarks.h - repeat endings, segno/coda signs and D.C./D.S./Fine words around a line of
 * music (a staff, or a row of 简谱), and their mapping onto the score's measures. */
#ifndef SC_ROADMARKS_H
#define SC_ROADMARKS_H
#include "staff.h"
#include "ip.h"

typedef struct { int list; int kind; int n; double x0, x1, d; int y0, y1; } PendMark;

/* signs above (and words below) one line of music; st gives its extent and size */
void road_find_marks(const Bin *b, const Comp *c, int nc, const int *labels, const Staff *st, int ylim,
                     int list, PendMark *pm, int *npm, int maxpm, int signs);   /* signs: also segno/coda shapes */
/* add them to the score as RoadMarks; anchors map x on line `list` to time */
void road_map_marks(Score *s, const PendMark *pm, int npm, const Anchor *anc, int nanc);
/* time at position x on one line of music; -1 when it has no anchors */
int x_to_tick(const Anchor *a, int n, int staff, double x);
#endif
