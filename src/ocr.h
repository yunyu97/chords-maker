/* ocr.h - glyph recognition for chord names, TAB fret numbers and jianpu digits. */
#ifndef SC_OCR_H
#define SC_OCR_H
#include "staff.h"

typedef struct {
    int x0, y0, x1, y1;
    char text[24];
    ScChord chord;
} OcrWord;

int ocr_init(void);

/* road-map words ("D.S. al Coda", "D.C. al Fine", "Fine", "To Coda") */
typedef struct { int kind; int al; int x0, y0, x1, y1; } RoadText;
int ocr_road_texts(const Bin *b, const Comp *c, int nc, const int *labels, int x0, int y0, int x1, int y1, int maxh, RoadText *out, int max);
/* digit 0-9 for the glyph made of the given components (ids may be NULL to take all ink in the box) */
int ocr_best_digit(const Bin *b, const int *labels, int x0, int y0, int x1, int y1, const int *ids, int nid, float *dist);
int ocr_classify_bitmap(const unsigned char *bm, int w, int h, const int *cps, int ncp, float *dist);
int ocr_best_class(const Bin *b, const int *labels, int x0, int y0, int x1, int y1, const int *ids, int nid,
                   const int *cps, int ncp, float *dist);

int ocr_chords_in_rect(const Bin *b, const Comp *c, int nc, const int *labels, int x0, int y0, int x1, int y1, int maxh, OcrWord *out, int max);

/* chord names printed above a notation staff */
int ocr_chord_symbols(const Bin *nb, const Comp *c, int nc, const int *labels, const Staff *st, int y_limit, OcrWord *out, int max);
/* numbered notation page; returns 1 if the page was read as jianpu */
/* The rows of all pages are collected first and laid out in time together at the end. */
typedef struct JianpuDoc JianpuDoc;
/* the same over a TAB staff that has numbered notation with lyrics around it */
int ocr_chord_symbols_tab(const Bin *b, const Comp *c, int nc, const int *labels, const Staff *st, int y_limit, OcrWord *out, int max);
JianpuDoc *jianpu_begin(void);
void jianpu_free(JianpuDoc *doc);
int  jianpu_read_page(const Bin *b, int page, JianpuDoc *doc, Score *s);   /* 1 when the page has music rows */
int  jianpu_rows_under(const JianpuDoc *doc, const Staff *st, int ns);   /* TAB staves that have a row of numbers under them */
int  jianpu_finish(JianpuDoc *doc, Score *s);                              /* fills in the score, frees doc; 1 when there is music */
/* a page of chord names (optionally with lyrics); returns 1 if chords were found */
int chordsheet_read_page(const Bin *b, int page, Score *s);

#endif
