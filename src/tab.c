/* tab.c - reader for guitar tablature (six-line staves with fret numbers). */
#include "staff.h"
#include "ocr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static const int OPEN_STRING[6] = {64, 59, 55, 50, 45, 40};   /* standard tuning, top line = high E */

typedef TabDigit Dg;

static int dg_cmp(const void *a, const void *b) { return ((const Dg *)a)->x0 - ((const Dg *)b)->x0; }

/* the digit in a box: staff-free pieces, plus the line rows restored where a stroke continues */
int tab_glyph(const Bin *orig, const Bin *nb, const Staff *st, int x0, int y0, int x1, int y1, float *dist) {
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
        /* glyph = staff-free pieces, plus the line rows restored where a digit stroke
           continues above or below them */
        unsigned char *bm = calloc((size_t)w * h, 1);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) bm[y * w + x] = BIN(nb, x0 + x, y0 + y);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (bm[y * w + x] || !BIN(orig, x0 + x, y0 + y)) continue;
                int up = 0, dn = 0;
                for (int k = 1; k <= st->t + 2; k++) {
                    if (y - k >= 0 && bm[(y - k) * w + x]) up = 1;
                    if (y + k < h && bm[(y + k) * w + x]) dn = 1;
                }
                if (up && dn) bm[y * w + x] = 2;
            }
        for (int i = 0; i < w * h; i++) bm[i] = bm[i] != 0;
        if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 2) { for (int y = 0; y < h; y++) { for (int x = 0; x < w; x++) fputc(bm[y * w + x] ? '#' : '.', stderr); fputc('\n', stderr); } }
        static const int D[] = {'0','1','2','3','4','5','6','7','8','9'};
        int cp = ocr_classify_bitmap(bm, w, h, D, 10, dist);
        free(bm);
    return cp;
}

int tab_digits(const Bin *orig, const Bin *nb, const Comp *c, int nc, const Staff *st, Dg *dg, int max, double *barx_out, int *nbarx, int maxbar) {
    double d = st->d;
    double top = st->y[0], bot = st->y[5];
    int nd = 0;
    double barx[256]; int nbar = 0;
    /* the TAB clef (three stacked letters) occupies the start of the staff */
    double hdr = st->x0 + 0.5 * d;
    for (int k = 0; k < nc; k++) {
        const Comp *q = &c[k];
        if (q->x0 > st->x0 + 3 * d || q->x1 < st->x0) continue;
        if (q->y0 < top - d || q->y1 > bot + d) continue;
        int h = q->y1 - q->y0 + 1;
        if (h > 0.9 * d && q->x1 > hdr && q->x1 < st->x0 + 3 * d) hdr = q->x1;
    }
    /* digit candidates: staff-line removal cuts a digit where the line crosses it,
       so pieces stacked within a line thickness are joined; the glyph is then read
       from the original image (LilyPond and most engravers blank the line behind a digit) */
    typedef struct { int x0, y0, x1, y1; } Box;
    Box *bx = malloc(sizeof(Box) * (nc + 1)); int nbx = 0;
    for (int k = 0; k < nc; k++) {
        const Comp *q = &c[k];
        int w = q->x1 - q->x0 + 1;
        if (q->x0 <= hdr || q->x1 > st->x1 + d) continue;
        if (q->y1 < top - 0.7 * d || q->y0 > bot + 0.7 * d) continue;
        if (w < 0.4 * d && q->y0 <= top + 0.3 * d && q->y1 >= bot - 0.3 * d) {
            double x = (q->x0 + q->x1) / 2.0;
            if (nbar && x - barx[nbar - 1] < 1.0 * d) { barx[nbar - 1] = x; continue; }
            if (nbar < 256) barx[nbar++] = x;
            continue;
        }
        if (q->y1 - q->y0 + 1 > 1.15 * d || w > 1.2 * d) continue;
        int f = -1;
        for (int j = 0; j < nbx; j++) {
            int ov = (q->x1 < bx[j].x1 ? q->x1 : bx[j].x1) - (q->x0 > bx[j].x0 ? q->x0 : bx[j].x0);
            int gap = q->y0 > bx[j].y1 ? q->y0 - bx[j].y1 : bx[j].y0 - q->y1;
            if (ov > 0.5 * w && gap <= st->t + 3) { f = j; break; }
        }
        if (f < 0) { f = nbx++; bx[f].x0 = q->x0; bx[f].y0 = q->y0; bx[f].x1 = q->x1; bx[f].y1 = q->y1; }
        else {
            if (q->x0 < bx[f].x0) bx[f].x0 = q->x0; if (q->x1 > bx[f].x1) bx[f].x1 = q->x1;
            if (q->y0 < bx[f].y0) bx[f].y0 = q->y0; if (q->y1 > bx[f].y1) bx[f].y1 = q->y1;
        }
    }
    if (getenv("SC_DEBUG")) fprintf(stderr, "tab staff y=%.0f d=%.1f hdr=%.0f candidates=%d bars=%d\n", top, d, hdr, nbx, nbar);
    for (int k = 0; k < nbx; k++) {
        Box *q = &bx[k];
        int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        if (h < 0.35 * d || h > 1.15 * d) continue;
        float dist;
        int cp = tab_glyph(orig, nb, st, q->x0, q->y0, q->x1, q->y1, &dist);
        int v = cp - '0';
        double cy = (q->y0 + q->y1) / 2.0;
        int s = (int)lround((cy - top) / d);
        if (getenv("SC_DEBUG")) fprintf(stderr, "  tab digit %d (d=%.1f) at %d,%d %dx%d string %d\n", v, dist, q->x0, q->y0, w, h, s);
        if (v < 0 || dist > 45) continue;
        if (s < 0 || s > 5 || fabs(cy - st->y[s]) > 0.45 * d) continue;
        if (nd >= max) break;
        Dg *g = &dg[nd++];
        g->x0 = q->x0; g->y0 = q->y0; g->x1 = q->x1; g->y1 = q->y1; g->id = 0; g->digit = v; g->string = s; g->dist = dist;
    }
    free(bx);
    qsort(dg, nd, sizeof(Dg), dg_cmp);
    /* join two-digit fret numbers */
    for (int i = 0; i + 1 < nd; i++) {
        if (dg[i].digit < 0) continue;
        for (int j = i + 1; j < nd && dg[j].x0 < dg[i].x1 + 0.5 * d; j++)
            if (dg[j].digit >= 0 && dg[j].string == dg[i].string && dg[j].x0 - dg[i].x1 < 0.3 * (dg[i].y1 - dg[i].y0 + 1) && dg[i].digit <= 2) {
                dg[i].digit = dg[i].digit * 10 + dg[j].digit; dg[i].x1 = dg[j].x1; dg[j].digit = -1;
            }
    }
    if (barx_out) { *nbarx = nbar < maxbar ? nbar : maxbar; memcpy(barx_out, barx, sizeof(double) * *nbarx); }
    return nd;
}

int read_tab_staff(const Bin *orig, const Bin *nb, const Comp *c, int nc, const Staff *st, int page, EvList *out) {
    double d = st->d, barx[256];
    int nbar = 0;
    Dg *dg = malloc(sizeof(Dg) * (nc + 1));
    int nd = tab_digits(orig, nb, c, nc, st, dg, nc + 1, barx, &nbar, 256);
    /* events: digits at the same x form a chord */
    int bi = 0;
    for (int i = 0; i < nd; i++) {
        if (dg[i].digit < 0) continue;
        double cx = (dg[i].x0 + dg[i].x1) / 2.0;
        while (bi < nbar && barx[bi] < cx) { Ev b = {0}; b.x = barx[bi]; b.barline = 1; evlist_add(out, b); bi++; }
        Ev e = {0};
        e.x = cx; e.dur = 0;
        int minx = dg[i].x0, maxx = dg[i].x1, miny = dg[i].y0, maxy = dg[i].y1;
        for (int j = i; j < nd && (dg[j].x0 + dg[j].x1) / 2.0 - cx < 0.5 * d; j++) {
            if (dg[j].digit < 0) continue;
            if (e.npitch < SC_MAXPITCH) e.pitch[e.npitch++] = OPEN_STRING[dg[j].string] + dg[j].digit;
            if (dg[j].x0 < minx) minx = dg[j].x0; if (dg[j].x1 > maxx) maxx = dg[j].x1;
            if (dg[j].y0 < miny) miny = dg[j].y0; if (dg[j].y1 > maxy) maxy = dg[j].y1;
            if (j != i) dg[j].digit = -1;
        }
        e.box.page = page; e.box.x = minx; e.box.y = miny; e.box.w = maxx - minx; e.box.h = maxy - miny;
        evlist_add(out, e);
    }
    while (bi < nbar) { Ev b = {0}; b.x = barx[bi]; b.barline = 1; evlist_add(out, b); bi++; }
    /* rhythm from spacing: inside each measure, durations follow the gaps to the next event,
       quantised to eighth notes and scaled so that the measure holds four beats */
    int start = 0;
    for (int i = 0; i <= out->n; i++) {
        if (i < out->n && !out->e[i].barline) continue;
        double endx = i < out->n ? out->e[i].x : st->x1;
        int n = 0; double total = 0;
        for (int j = start; j < i; j++) if (!out->e[j].barline) n++;
        if (n) {
            double gaps[64]; int k = 0;
            for (int j = start; j < i && k < 64; j++) {
                if (out->e[j].barline) continue;
                double nx = endx - 0.8 * d;
                for (int m = j + 1; m < i; m++) if (!out->e[m].barline) { nx = out->e[m].x; break; }
                gaps[k] = nx - out->e[j].x; if (gaps[k] < 0.5 * d) gaps[k] = 0.5 * d;
                total += gaps[k]; k++;
            }
            int units = 8, acc = 0;
            k = 0;
            for (int j = start; j < i; j++) {
                if (out->e[j].barline) continue;
                int u = (int)lround(gaps[k] / total * units);
                if (u < 1) u = 1;
                if (k == n - 1) u = units - acc > 0 ? units - acc : 1;
                acc += u;
                out->e[j].dur = u * TPQ / 2;
                k++;
            }
        }
        start = i + 1;
    }
    free(dg);
    (void)page;
    return 1;
}
