/* loader.c - open any supported file. */
#include "omr.h"
#include "formats.h"
#include "theory.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

const char *notation_name(int n) {
    static const char *N[] = {"auto", "staff", "tab", "jianpu", "chords"};
    return (n >= 0 && n <= 4) ? N[n] : "?";
}

static int ext_is(const char *path, const char *ext) {
    size_t n = strlen(path), e = strlen(ext);
    if (n < e) return 0;
    for (size_t i = 0; i < e; i++) if (tolower((unsigned char)path[n - e + i]) != ext[i]) return 0;
    return 1;
}

int load_score_file(const char *path, int notation, Score *s, char *err, int errlen) {
    if (ext_is(path, ".abc") || ext_is(path, ".txt")) {
        if (!abc_read_file(path, s)) { snprintf(err, errlen, "could not read ABC"); return 0; }
        return 1;
    }
    sc_progress_page = 0; sc_progress_pages = 0;
    PageImage pages[16];
    int n = image_load_pages(path, pages, 16, 300, err, errlen);
    if (n <= 0) return 0;
    if (sc_scan_variant >= 3) {
        /* rescan reading: the page enlarged by half, so small dots and thin strokes survive */
        for (int i = 0; i < n; i++) {
            int w = pages[i].w * 3 / 2, h = pages[i].h * 3 / 2;
            if (w > 5200) continue;
            unsigned char *px = malloc((size_t)w * h);
            for (int y = 0; y < h; y++) {
                double sy = y / 1.5; int y0 = (int)sy; double fy = sy - y0; if (y0 >= pages[i].h - 1) { y0 = pages[i].h - 2; fy = 1; }
                for (int x = 0; x < w; x++) {
                    double sx = x / 1.5; int x0 = (int)sx; double fx = sx - x0; if (x0 >= pages[i].w - 1) { x0 = pages[i].w - 2; fx = 1; }
                    const unsigned char *p = pages[i].px + (size_t)y0 * pages[i].w + x0;
                    double v = (1 - fx) * (1 - fy) * p[0] + fx * (1 - fy) * p[1] + (1 - fx) * fy * p[pages[i].w] + fx * fy * p[pages[i].w + 1];
                    px[(size_t)y * w + x] = (unsigned char)(v + 0.5);
                }
            }
            free(pages[i].px); pages[i].px = px; pages[i].w = w; pages[i].h = h;
        }
    }
    int ok = omr_read_pages(pages, n, notation, s);
    for (int i = 0; i < n; i++) image_free(&pages[i]);
    if (!ok) snprintf(err, errlen, "no music found on the page%s", n > 1 ? "s" : "");
    if (ok && !s->title[0]) {
        const char *b = path, *p;
        for (p = path; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
        snprintf(s->title, sizeof s->title, "%s", b);
        char *dot = strrchr(s->title, '.'); if (dot) *dot = 0;
    }
    if (ok) theory_sheet_capo(s);
    /* numbered notation: when bars do not add up, the page is read again in other ways (enlarged,
       darker, lighter) and those bars taken from a reading that gets them right. Staves have had
       their bars read again one by one already (barfix.c). */
    if (ok && s->src == SRC_JIANPU && !sc_scan_variant && !getenv("SC_NO_BARFIX")) {
        int bad = score_bad_measures(s);
        if (bad) {
            char msg[256];
            score_rescan(path, notation, s, msg, sizeof msg);
            int left = score_bad_measures(s);
            s->bars_bad = bad; s->bars_fixed = left < bad ? bad - left : 0;
        }
    }
    return ok;
}
