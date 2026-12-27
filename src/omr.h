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

/* Rescan: read the file again in other ways (ink threshold, enlarged) and take measures that
 * did not add up from a reading that gets them right. Returns the number of measures fixed;
 * msg says what happened. sc_scan_variant selects the reading (0 = normal). */
int  score_rescan(const char *path, int notation, Score *s, char *msg, int msglen);
int  score_bad_measures(const Score *s);
extern int sc_scan_variant;

/* progress of the current read, for a GUI status line: page being read (1-based) and page count */
extern volatile int sc_progress_page, sc_progress_pages;
extern volatile int sc_progress_bars;   /* bars being read again because they did not add up, 0 otherwise */

#endif
