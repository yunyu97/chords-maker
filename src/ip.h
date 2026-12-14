/* ip.h - image processing primitives used by the recognisers. */
#ifndef SC_IP_H
#define SC_IP_H
#include "omr.h"

typedef struct { int w, h; unsigned char *b; } Bin;   /* 1 = ink */

typedef struct {
    int x0, y0, x1, y1;   /* inclusive bounding box */
    int area;             /* ink pixels */
    int id;               /* label */
    int used;             /* claimed by some symbol */
} Comp;

#define BIN(bm, x, y) ((bm)->b[(size_t)(y) * (bm)->w + (x)])
static inline int bin_get(const Bin *b, int x, int y) { return (x >= 0 && y >= 0 && x < b->w && y < b->h) ? BIN(b, x, y) : 0; }

/* Otsu threshold; returns a binary image (deskewed by up to +-4 degrees when deskew != 0).
 * The deskew angle (degrees) is stored in *angle. The grey image is rotated in place too. */
Bin  bin_from_image(PageImage *im, int deskew, double *angle);
Bin  bin_clone(const Bin *b);
void bin_despeckle(Bin *b, int min_area);
Bin  bin_close3(const Bin *b);
void bin_free(Bin *b);

/* 8-connected components of the whole image; labels (w*h ints, 0 = background) optional. */
int  bin_components(const Bin *b, Comp **out, int **labels_out);
/* 4-connected white components fully enclosed by ink within the rectangle (holes). */
int  bin_holes(const Bin *b, int x0, int y0, int x1, int y1, Comp **out);

int  comp_ink(const Bin *b, const Comp *c, int x0, int y0, int x1, int y1); /* ink count in a sub-box of a component's area */
int  box_ink(const Bin *b, int x0, int y0, int x1, int y1);

/* integral image of ink for O(1) box sums */
typedef struct { int w, h; int *s; } Integral;
Integral integral_make(const Bin *b);
int  integral_sum(const Integral *I, int x0, int y0, int x1, int y1);  /* inclusive, clipped */
void integral_free(Integral *I);

int  vrun_len(const Bin *b, int x, int y, int *top, int *bot);   /* vertical ink run through (x,y) */
int  hrun_len(const Bin *b, int x, int y, int *left, int *right);

#endif
