/* uifont.h - text in the window: DejaVu Sans, and the system's own fonts for what it lacks
   (Chinese, Japanese, Korean, ... in titles and file names) */
#ifndef SC_UIFONT_H
#define SC_UIFONT_H
#include "raylib.h"
int   uifont_init(void);                                   /* after InitWindow; 0 if the font is missing */
void  uifont_draw(const char *utf8, float x, float y, float size, Color c);
float uifont_width(const char *utf8, float size);
int   uifont_missing(const char *utf8);                    /* characters no font has */
#endif
