/* omr.h - reading music from page images (optical music recognition). */
#ifndef SC_OMR_H
#define SC_OMR_H
#include "score.h"

enum { NOTATION_AUTO, NOTATION_STAFF, NOTATION_TAB, NOTATION_JIANPU, NOTATION_CHORDS };

typedef struct {
    int w, h;
    unsigned char *px;   /* 8-bit grey, 0 = black, 255 = white */
} PageImage;

/* Load PNG/JPG/BMP/GIF/TGA (stb_image) or PDF (PDFium, when built with it).
 * Returns the number of pages loaded (max_pages), 0 on error. */
int  image_load_pages(const char *path, PageImage *pages, int max_pages, int dpi, char *err, int errlen);
void image_free(PageImage *im);

/* Recognise one or more page images into a score. notation: NOTATION_*.
 * The page images are copied into the score for display. */
int  omr_read_pages(const PageImage *pages, int npages, int notation, Score *s);

/* Load any supported file: .abc, images, .pdf. */
int  load_score_file(const char *path, int notation, Score *s, char *err, int errlen);

const char *notation_name(int n);

/* progress of the current read, for a GUI status line: page being read (1-based) and page count */
extern volatile int sc_progress_page, sc_progress_pages;

#endif
