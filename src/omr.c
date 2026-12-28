/* omr.c - page-level recognition: decide what kind of notation a page shows
 * and hand it to the right reader. */
#include "omr.h"
#include "roadmarks.h"
#include "staff.h"
#include "barfix.h"
#include "ocr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
static double tnow(void) { return (double)clock() / CLOCKS_PER_SEC; }
#define TMARK(name) do { if (getenv("SC_TIME")) { double _t = tnow(); fprintf(stderr, "  %-22s %6.3f s\n", name, _t - t_last); t_last = _t; } } while (0)
static double t_last;

static void upscale(PageImage *im, double f) {
    int w = (int)(im->w * f), h = (int)(im->h * f);
    unsigned char *o = malloc((size_t)w * h);
    for (int y = 0; y < h; y++) {
        double sy = (y + 0.5) / f - 0.5; int y0 = (int)floor(sy); double fy = sy - y0;
        if (y0 < 0) { y0 = 0; fy = 0; } if (y0 >= im->h - 1) { y0 = im->h - 2; fy = 1; }
        for (int x = 0; x < w; x++) {
            double sx = (x + 0.5) / f - 0.5; int x0 = (int)floor(sx); double fx = sx - x0;
            if (x0 < 0) { x0 = 0; fx = 0; } if (x0 >= im->w - 1) { x0 = im->w - 2; fx = 1; }
            const unsigned char *p = im->px + (size_t)y0 * im->w + x0;
            double v = (1 - fx) * (1 - fy) * p[0] + fx * (1 - fy) * p[1] + (1 - fx) * fy * p[im->w] + fx * fy * p[im->w + 1];
            o[(size_t)y * w + x] = (unsigned char)(v + 0.5);
        }
    }
    free(im->px); im->px = o; im->w = w; im->h = h;
}

/* shrink by an area average (f < 1): large photos are read at a normal size */
static void downscale(PageImage *im, double f) {
    int w = (int)(im->w * f), h = (int)(im->h * f);
    unsigned char *o = malloc((size_t)w * h);
    double inv = 1.0 / f;
    for (int y = 0; y < h; y++) {
        int y0 = (int)(y * inv), y1 = (int)((y + 1) * inv); if (y1 > im->h) y1 = im->h; if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < w; x++) {
            int x0 = (int)(x * inv), x1 = (int)((x + 1) * inv); if (x1 > im->w) x1 = im->w; if (x1 <= x0) x1 = x0 + 1;
            unsigned sum = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) { sum += im->px[(size_t)yy * im->w + xx]; n++; }
            o[(size_t)y * w + x] = (unsigned char)(sum / n);
        }
    }
    free(im->px); im->px = o; im->w = w; im->h = h;
}

static void keep_page(Score *s, const PageImage *im) {
    if (s->npages >= 16) return;
    int i = s->npages++;
    s->page_w[i] = im->w; s->page_h[i] = im->h;
    s->page_pix[i] = malloc((size_t)im->w * im->h);
    memcpy(s->page_pix[i], im->px, (size_t)im->w * im->h);
}

/* time at horizontal position x on a melody staff, interpolated between its anchors
   (bar lines and note starts); -1 when the staff has none */
int x_to_tick(const Anchor *a, int n, int staff, double x) {
    int lo = -1, hi = -1;   /* closest anchor at or left of x, and right of x */
    for (int i = 0; i < n; i++) {
        if (a[i].staff != staff) continue;
        if (a[i].x <= x) { if (lo < 0 || a[i].x > a[lo].x || (a[i].x == a[lo].x && a[i].tick > a[lo].tick)) lo = i; }
        else if (hi < 0 || a[i].x < a[hi].x) hi = i;
    }
    if (lo < 0 && hi < 0) return -1;
    if (lo < 0) return a[hi].tick;
    if (hi < 0) return a[lo].tick;
    double f = (x - a[lo].x) / (a[hi].x - a[lo].x);
    int t = a[lo].tick + (int)lround(f * (a[hi].tick - a[lo].tick));
    return t - t % (TPQ / 4);   /* to the nearest sixteenth below */
}

/* numbered notation: ending brackets whose number (or a bar line above) touches the line, so that
   they are one shape with it. Looks for the line itself: long, starting at a short hook down, with a
   digit hanging under it. */
static void find_glued_endings(const Bin *b, const int *labels, double d, int ya, int yb, int xa, int xb,
                               int list, PendMark *pm, int *npm, int maxpm) {
    if (xa < 1) xa = 1;
    if (xb > b->w - 1) xb = b->w - 1;
    for (int y = ya > 1 ? ya : 1; y < yb && y < b->h; y++) {
        for (int x = xa; x < xb && *npm < maxpm; x++) {
            if (!bin_get(b, x, y) || bin_get(b, x - 1, y)) continue;
            int xe = x; while (xe + 1 < b->w && bin_get(b, xe + 1, y)) xe++;
            if (xe - x < 6 * d) { x = xe; continue; }
            int known = 0;
            for (int j = 0; j < *npm; j++) if (pm[j].list == list && pm[j].kind == RM_VOLTA && pm[j].x0 < xe && pm[j].x1 > x) known = 1;
            int bot = y; while (bot + 1 < b->h && bin_get(b, (x + xe) / 2, bot + 1)) bot++;   /* the line's thickness */
            int hook = bot; while (hook + 1 < b->h && (bin_get(b, x, hook + 1) || bin_get(b, x + 1, hook + 1))) hook++;
            if (known || bot - y > 0.3 * d || hook - bot < 0.3 * d || hook - bot > 2.2 * d) { x = xe; continue; }
            /* first glyph right of the hook, below the line */
            int gx0 = -1, gx1 = -1, gy1 = -1, ylow = bot + (int)(2.2 * d), start = x + 2;
            while (start < xe) { int n = 0; for (int yy = bot + 2; yy <= hook; yy++) n += bin_get(b, start, yy); if (!n) break; start++; }
            for (int xx = start; xx <= x + 3.5 * d && xx < b->w; xx++) {
                int low = -1; for (int yy = bot + 2; yy <= ylow && yy < b->h; yy++) if (bin_get(b, xx, yy)) low = yy;
                if (low < 0) { if (gx0 >= 0) break; continue; }
                if (gx0 < 0) gx0 = xx;
                gx1 = xx; if (low > gy1) gy1 = low;
            }
            int gw = gx1 - gx0 + 1, gh = gy1 - bot;
            if (gx0 >= 0 && gh >= 0.4 * d && gh <= 2 * d && gw <= 1.2 * gh) {
                int ids[2] = {labels[(size_t)y * b->w + x], -1}, full = 0; float dist;
                for (int yy = bot + 2; yy <= gy1 && ids[1] < 0; yy++) for (int xx = gx0; xx <= gx1; xx++) if (bin_get(b, xx, yy)) { ids[1] = labels[(size_t)yy * b->w + xx]; break; }
                static const int ENDNUM[4] = {'1', '2', '3', '4'};
                int v = ocr_best_class(b, labels, gx0, bot + 1, gx1, gy1, ids, 2, ENDNUM, 4, &dist) - '0';
                for (int xx = gx0; xx <= gx1; xx++) { int n = 0; for (int yy = bot + 1; yy <= gy1; yy++) n += bin_get(b, xx, yy); if (n >= 0.85 * gh) full++; }
                if (gw < 0.6 * gh && full) v = 1; else if (dist >= 45) v = 0;
                if (getenv("SC_DEBUG")) fprintf(stderr, "  ending line %d..%d,%d hook %d digit %dx%d -> %d (%.1f) d %.1f\n", x, xe, y, hook - bot, gw, gh, v, dist, d);
                if (v >= 1 && v <= 4) {
                    PendMark *p = &pm[(*npm)++];
                    p->list = list; p->kind = RM_VOLTA; p->n = 1 << (v - 1); p->x0 = x; p->x1 = xe; p->d = d;
                }
            }
            x = xe;
        }
    }
}

/* road-map signs around a melody staff, found in the original image (PendMark: roadmarks.h) */

void road_find_marks(const Bin *b, const Comp *c, int nc, const int *labels, const Staff *st, int ylim,
                            int list, PendMark *pm, int *npm, int maxpm, int signs) {
    double d = st->d, top = st->y[0], bot = st->y[st->nlines - 1];
    int ya = (int)(top - (signs ? 16 : 28) * d);   /* (over numbered notation a TAB staff may stand in between) */ if (ya < ylim) ya = ylim; if (ya < 0) ya = 0;   /* endings sit above chord names and their diagrams */
    int yb = (int)(top - 0.2 * d);
    int xa = st->x0 - (int)d, xb = st->x1 + (int)d;
    for (int k = 0; k < nc && *npm < maxpm; k++) {
        const Comp *q = &c[k];
        if (q->x1 < xa || q->x0 > xb || q->y0 < ya || q->y1 > yb) continue;
        int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        double fill = (double)q->area / ((double)w * h);
        /* ending bracket: a long thin top line with a hook down at the left */
        if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 2 && w >= 2.5 * d) fprintf(stderr, "   bracket candidate %d,%d %dx%d fill %.2f\n", q->x0, q->y0, w, h, fill);
        if (w >= 2.5 * d && h >= 0.4 * d && h <= 4.5 * d && fill <= 0.3) {
            int band = st->t + 2 > 3 ? st->t + 2 : 3;
            int topink = 0, hook = 0;
            for (int x = q->x0; x <= q->x1; x++) { int any = 0; for (int y = q->y0; y < q->y0 + band; y++) if (bin_get(b, x, y)) any = 1; topink += any; }
            for (int y = q->y0; y <= q->y1; y++) { int any = 0; for (int x = q->x0; x < q->x0 + band; x++) if (bin_get(b, x, y)) any = 1; hook += any; }
            if (topink >= 0.75 * w && hook >= 0.35 * h) {
                /* the number(s) under the line near the hook: "1." "2." "1., 2." */
                int mask = 0;
                for (int j = 0; j < nc; j++) {
                    const Comp *r = &c[j];
                    if (j == k || r->x0 < q->x0 || r->x0 > q->x0 + 3.5 * d || r->y0 < q->y0 || r->y1 > q->y0 + 3 * d) continue;
                    int rh = r->y1 - r->y0 + 1, rw = r->x1 - r->x0 + 1;
                    if (rh < 0.4 * d || rh > 2.2 * d || rw > 1.5 * d) continue;
                    float dist;
                    int ids[1] = {r->id};
                    /* endings are numbered 1 to 4 ("1." is easily read as a 7) */
                    static const int ENDNUM[4] = {'1', '2', '3', '4'};
                    int v = ocr_best_class(b, labels, r->x0, r->y0, r->x1, r->y1, ids, 1, ENDNUM, 4, &dist) - '0';
                    if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 2) fprintf(stderr, "    ending number candidate %d,%d %dx%d -> %d (%.1f)\n", r->x0, r->y0, rw, rh, v, dist);
                    /* a full stop touching the digit: columns at the right with ink only low down */
                    int rx1 = r->x1;
                    while (rx1 > r->x0) {
                        int hi = 0; for (int y = r->y0; y < r->y1 - 0.4 * rh; y++) hi += bin_get(b, rx1, y);
                        if (hi) break;
                        rx1--;
                    }
                    if (rx1 < r->x1 && (v < 1 || dist >= 45)) {
                        float d2; int v2 = ocr_best_class(b, labels, r->x0, r->y0, rx1, r->y1, ids, 1, ENDNUM, 4, &d2) - '0';
                        if (d2 < dist) { v = v2; dist = d2; }
                        rw = rx1 - r->x0 + 1;
                    }
                    if (v >= 1 && v <= 9 && dist < 45) mask |= 1 << (v - 1);
                    else if (rw < 0.6 * rh) {
                        /* a narrow glyph with one full-height stroke is a "1" (bold serif ones
                           match the templates poorly) */
                        int full = 0;
                        for (int x = r->x0; x <= rx1; x++) {
                            int n = 0; for (int y = r->y0; y <= r->y1; y++) n += bin_get(b, x, y);
                            if (n >= 0.85 * rh) full++;
                        }
                        /* or a slanted one (italic): one thin stroke, ink in every row */
                        int rows_ink = 0, thick = 0;
                        for (int y = r->y0; y <= r->y1; y++) {
                            int n = 0; for (int x = r->x0; x <= rx1; x++) n += bin_get(b, x, y);
                            if (n) rows_ink++;
                            if (n > 0.3 * rh + 2) thick++;
                        }
                        if (full >= 1 || (rows_ink >= 0.9 * rh && thick <= 2)) mask |= 1;
                    }
                }
                if (mask) {
                    PendMark *p = &pm[(*npm)++];
                    p->list = list; p->kind = RM_VOLTA; p->n = mask; p->x0 = q->x0; p->x1 = q->x1; p->d = d;
                    if (getenv("SC_DEBUG")) fprintf(stderr, "  ending %d at x %d..%d\n", mask, q->x0, q->x1);
                }
                continue;
            }
        }
        /* coda sign: a ring crossed by two lines (several enclosed holes); not looked for
           where there is text in Chinese, whose characters have the same shapes */
        if (!signs) continue;
        if (h >= 1.2 * d && h <= 3.6 * d && w >= 0.7 * h && w <= 1.5 * h) {
            Comp *hl; int nh = bin_holes(b, q->x0, q->y0, q->x1, q->y1, &hl), big = 0;
            for (int z = 0; z < nh; z++) if (hl[z].area > 0.03 * d * d) big++;
            free(hl);
            if (big >= 3 && big <= 6) {   /* a chord diagram has a grid of many more cells */
                PendMark *p = &pm[(*npm)++];
                p->list = list; p->kind = RM_CODA; p->n = 0; p->x0 = q->x0; p->x1 = q->x1; p->d = d;
                if (getenv("SC_DEBUG")) fprintf(stderr, "  coda sign at x %d\n", q->x0);
                continue;
            }
        }
        /* segno: a slanted S with a stroke through it and two dots beside it */
        if (h >= 1.5 * d && h <= 4 * d && w >= 0.8 * d && w <= 3 * d && fill > 0.15 && fill < 0.6) {
            int dots = 0, left = 0, right = 0;
            for (int j = 0; j < nc; j++) {
                const Comp *r = &c[j];
                int rw = r->x1 - r->x0 + 1, rh = r->y1 - r->y0 + 1;
                if (j == k || rw > 0.6 * d || rh > 0.6 * d || rw < 0.15 * d || r->area < 0.5 * rw * rh) continue;
                double rx = (r->x0 + r->x1) / 2.0, ry = (r->y0 + r->y1) / 2.0;
                if (rx < q->x0 - 0.3 * d || rx > q->x1 + 0.3 * d || ry < q->y0 || ry > q->y1) continue;
                dots++;
                if (rx < (q->x0 + q->x1) / 2.0) left = 1; else right = 1;
            }
            Comp *hl; int nh = bin_holes(b, q->x0, q->y0, q->x1, q->y1, &hl); free(hl);
            if (dots == 2 && left && right && nh <= 1) {
                PendMark *p = &pm[(*npm)++];
                p->list = list; p->kind = RM_SEGNO; p->n = 0; p->x0 = q->x0; p->x1 = q->x1; p->d = d;
                if (getenv("SC_DEBUG")) fprintf(stderr, "  segno at x %d\n", q->x0);
                continue;
            }
        }
    }
    if (!signs) find_glued_endings(b, labels, d, (int)(ya - 0.55 * d) /* right under the row above */, yb, xa, xb, list, pm, npm, maxpm);
    /* words above and below the staff */
    RoadText rt[16];
    int below_end = (int)(bot + 5 * d); if (below_end > st->hi) below_end = (int)st->hi;
    for (int pass = 0; pass < 2; pass++) {
        int n = pass == 0 ? ocr_road_texts(b, c, nc, labels, xa, ya, xb, yb, (int)(2.5 * d), rt, 16)
                          : ocr_road_texts(b, c, nc, labels, xa, (int)(bot + 0.8 * d), xb, below_end, (int)(2.5 * d), rt, 16);
        for (int i = 0; i < n && *npm < maxpm; i++) {
            PendMark *p = &pm[(*npm)++];
            p->list = list; p->kind = rt[i].kind; p->n = rt[i].al; p->x0 = rt[i].x0; p->x1 = rt[i].x1; p->d = d; p->y0 = rt[i].y0; p->y1 = rt[i].y1;
        }
    }
}

/* road-map signs: their time from their position on their staff (or 简谱 row): anchors
   with staff == the mark's list */
void road_map_marks(Score *s, const PendMark *pmarks, int npmarks, const Anchor *anc, int nanc) {
    int music_end = 0;   /* the score's end is not finished yet: take it from the notes */
    for (int k = 0; k < s->nnotes; k++) if (s->notes[k].start + s->notes[k].dur > music_end) music_end = s->notes[k].start + s->notes[k].dur;
    for (int k = 0; k < npmarks; k++) {
        const PendMark *p = &pmarks[k];
        int start_type = p->kind == RM_VOLTA || p->kind == RM_SEGNO || p->kind == RM_CODA;
        int sign = p->kind == RM_SEGNO || p->kind == RM_CODA;
        double x = sign ? (p->x0 + p->x1) / 2 : start_type ? p->x0 + 0.6 * p->d : p->x1 - 0.3 * p->d;
        int t = x_to_tick(anc, nanc, p->list, x);
        if (t < 0) continue;
        int m = 0; while (m + 1 < s->nmeasures && s->mstart[m + 1] <= t) m++;
        /* a segno or coda sign is centred over the bar line where its section starts */
        if (sign && m + 1 < s->nmeasures && t - s->mstart[m] > 0.6 * (s->mstart[m + 1] - s->mstart[m])) m++;
        int ms = s->mstart[m], me = m + 1 < s->nmeasures ? s->mstart[m + 1] : music_end;
        if (p->kind == RM_CODA) {
            /* a coda sign right after "To Coda" belongs to it */
            int part_of_tocoda = 0;
            for (int j = 0; j < npmarks; j++) if (pmarks[j].kind == RM_TOCODA && pmarks[j].list == p->list && p->x0 - pmarks[j].x1 < 3 * p->d && p->x0 > pmarks[j].x0) part_of_tocoda = 1;
            if (part_of_tocoda) continue;
        }
        if (p->kind == RM_DC || p->kind == RM_DS) {
            /* jump texts are right-aligned to the bar line that ends their measure */
            if (t - ms < 0.6 * (me - ms)) { if (getenv("SC_DEBUG")) fprintf(stderr, "  jump text not at a measure end: ignored\n"); continue; }
            if (p->kind == RM_DS) {
                int have_segno = 0;
                for (int j = 0; j < npmarks; j++) if (pmarks[j].kind == RM_SEGNO) have_segno = 1;
                if (!have_segno) { score_warn(s, "\"D.S.\" without a segno sign: ignored"); continue; }
            }
        }
        if (p->kind == RM_VOLTA) {
            int t1 = x_to_tick(anc, nanc, p->list, p->x1 - 0.6 * p->d);
            int m1 = m; while (m1 + 1 < s->nmeasures && s->mstart[m1 + 1] <= t1) m1++;
            int me1 = m1 + 1 < s->nmeasures ? s->mstart[m1 + 1] : music_end;
            score_add_mark(s, RM_VOLTA, ms, me1, p->n);
        } else if (start_type) score_add_mark(s, p->kind, ms, ms, 0);
        else score_add_mark(s, p->kind, me, me, p->n);
        if (getenv("SC_DEBUG")) fprintf(stderr, "  road mark kind %d list %d x %.0f -> tick %d, measure %d (%d..%d)\n", p->kind, p->list, x, t, m + 1, ms, me);
    }
}

/* tick of the event closest to x on a given staff, for placing chord symbols */
typedef struct { int staff; double x; int tick; } EvTick;

volatile int sc_progress_page, sc_progress_pages;

/* a notation staff with a TAB staff under it: the TAB gives the pitches, matched by x */
static void pair_tab(EvList *notes, const EvList *tab, double d) {
    for (int a = 0; a < notes->n; a++) {
        Ev *e = &notes->e[a];
        if (e->barline || e->is_rest) continue;
        int best = -1; double bd = d * 1.2;
        for (int k = 0; k < tab->n; k++) if (!tab->e[k].barline && fabs(tab->e[k].x - e->x) < bd) { bd = fabs(tab->e[k].x - e->x); best = k; }
        if (best >= 0) { e->npitch = tab->e[best].npitch; memcpy(e->pitch, tab->e[best].pitch, sizeof e->pitch); }
    }
}

static LineInfo line_info(const Staff *st, int page, int kind) {
    LineInfo l = {page, st->lo, st->hi, st->x0, st->x1, st->d, kind, {*st, *st}, st->d};
    return l;
}

/* part of a line of music on an image of its own (see barfix.c). Where its staff lines are is
   known from the page, so they need not be found again. */
void read_strip(PageImage *im, const LineInfo *li, double y0, double f, StaffHeader *hdr, EvList *out) {
    Bin b = bin_from_image(im, 0, NULL);
    Staff st[2];
    int ns = li->kind == 2 ? 2 : 1;
    for (int i = 0; i < ns; i++) {
        st[i] = li->st[i];
        for (int k = 0; k < st[i].nlines; k++) st[i].y[k] = (st[i].y[k] + 0.5 - y0) * f - 0.5;
        st[i].d *= f; st[i].t = (int)(st[i].t * f + 0.5); if (st[i].t < 1) st[i].t = 1;
        st[i].lo = (st[i].lo - y0) * f; st[i].hi = (st[i].hi - y0) * f;
        if (st[i].lo < 0) st[i].lo = 0; if (st[i].hi > b.h - 1) st[i].hi = b.h - 1;
        /* how far the lines run on this strip */
        int ym = (int)(st[i].y[1] + 0.5), x0 = b.w, x1 = 0;
        for (int x = 0; x < b.w; x++) for (int dy = -2; dy <= 2; dy++) if (bin_get(&b, x, ym + dy)) { if (x < x0) x0 = x; if (x > x1) x1 = x; }
        /* the brace of a piano system stands left of the lines */
        int edge = (int)(li->margin * f);
        st[i].x0 = x0 > edge ? x0 : edge; st[i].x1 = x1;
        st[i].system = 0;
    }
    double k = st[0].d / 21.0;
    bin_despeckle(&b, (int)(10 * k * k));
    Bin nb = bin_clone(&b);
    remove_staff_lines(&nb, st, ns);
    remove_slurs(&nb, st, ns);
    Comp *c; int *labels;
    int nc = bin_components(&nb, &c, &labels);
    if (li->kind == 1) read_tab_staff(&b, &nb, c, nc, &st[0], li->page, out);
    else {
        Integral I = integral_make(&nb);
        read_notation_staff(&b, &nb, &I, c, nc, labels, &st[0], li->page, hdr, out, 1);
        integral_free(&I);
        if (li->kind == 2) {
            EvList tab = {0};
            read_tab_staff(&b, &nb, c, nc, &st[1], li->page, &tab);
            pair_tab(out, &tab, st[1].d);
            free(tab.e);
        }
    }
    free(c); free(labels); bin_free(&nb); bin_free(&b);
}

int omr_read_pages(const PageImage *pages, int npages, int notation, Score *s) {
    sc_progress_pages = npages;
    score_init(s);
    s->key_tonic = -1;
    EvList lists[256]; int nl = 0;
    memset(lists, 0, sizeof lists);
    static EvList acl[256]; int acl_of[256], nacl = 0;   /* accompaniment staves and their melody staff */
    int lpage[256]; float ly0[256], ly1[256], ld[256];   /* page area of each melody staff's system */
    static PendMark pmarks[1024]; int npmarks = 0;
    StaffHeader hdr = {0, 0, 4, 4, 0};
    static LineInfo li[256];
    int any_staff = 0, any_tab = 0;
    /* chord symbols found above staves, kept with their staff list index and x */
    typedef struct { int list; double x; ScChord c; char text[24]; SrcBox box; } Sym;
    Sym syms[512]; int nsym = 0;
    int all_jianpu = 1, nochords = 0;
    JianpuDoc *jp = NULL; int jp_pages = 0;   /* numbered notation, collected over the pages */

    for (int p = 0; p < npages; p++) {
        sc_progress_page = p + 1;
        PageImage im = {pages[p].w, pages[p].h, malloc((size_t)pages[p].w * pages[p].h)};
        memcpy(im.px, pages[p].px, (size_t)im.w * im.h);
        double ang;
        t_last = tnow();
        /* very large photos: bring them near 300 dpi A4 width first (staves are re-checked below) */
        if (im.w > 3600 && im.h > 1000) downscale(&im, 3000.0 / im.w);
        if (getenv("SC_TIME")) fprintf(stderr, "page %d: %dx%d\n", p, im.w, im.h);
        Bin b = bin_from_image(&im, 1, &ang);
        TMARK("binarise+deskew");
        Staff st[64];
        int ns = notation == NOTATION_JIANPU || (notation == NOTATION_CHORDS && nochords) ? 0 : find_staves(&b, st, 64);
        if ((notation == NOTATION_AUTO || notation == NOTATION_CHORDS) && ns > 0 && !nl) {
            /* guitar song sheets print the tune as numbers under each TAB staff, and chord names over
               it: the numbers are the melody, and the names belong to them */
            int five = 0, wide = 0;
            for (int i = 0; i < ns; i++) { if (st[i].nlines == 5) five = 1; if (st[i].x1 - st[i].x0 > 0.5 * im.w) wide++; }
            if (!five) {
                JianpuDoc *t = jianpu_begin();
                int rows = jianpu_read_page(&b, 0, t, s) ? jianpu_rows_under(t, st, ns) : 0;
                jianpu_free(t);
                if (getenv("SC_DEBUG")) fprintf(stderr, "%d of %d TAB staves have numbered notation under them\n", rows, ns);
                if (rows * 3 >= ns * 2) { notation = NOTATION_JIANPU; ns = 0; }
            }
            /* a chord sheet has no staves; if they were asked for on a page of music, read the music and its chords */
            if (notation == NOTATION_CHORDS && !wide) { ns = 0; nochords = 1; }
        }
        if (ns > 0) {
            double dmin = 1e9;
            for (int i = 0; i < ns; i++) if (st[i].nlines == 5 && st[i].d < dmin) dmin = st[i].d;
            if (dmin > 1e8) for (int i = 0; i < ns; i++) if (st[i].d * 0.7 < dmin) dmin = st[i].d * 0.7;
            if (dmin < 17 && dmin > 3) {
                double f = 20.0 / dmin; if (f > 4) f = 4;
                bin_free(&b);
                upscale(&im, f);
                b = bin_from_image(&im, 0, NULL);
                ns = find_staves(&b, st, 64);
                if (getenv("SC_TIME")) fprintf(stderr, "  upscaled x%.2f to %dx%d\n", f, im.w, im.h);
            } else if (dmin > 28 && dmin < 1e8) {
                /* a large photo: a staff space of about 21 pixels is plenty and much faster */
                double f = 21.0 / dmin; if (f < 0.3) f = 0.3;
                bin_free(&b);
                downscale(&im, f);
                b = bin_from_image(&im, 0, NULL);
                ns = find_staves(&b, st, 64);
                if (getenv("SC_TIME")) fprintf(stderr, "  downscaled x%.2f to %dx%d\n", f, im.w, im.h);
            }
        }
        TMARK("staves (+upscale)");
        {
            /* noise specks: a few pixels at 300 dpi, scaled with the page size */
            double sc = im.w / 2480.0;
            int a = (int)(10 * sc * sc); if (a < 4) a = 4;
            bin_despeckle(&b, a);
        }
        if (getenv("SC_DEBUG")) for (int i = 0; i < ns; i++) {
            fprintf(stderr, "staff %d: %d lines d=%.1f x=%d..%d y:", i, st[i].nlines, st[i].d, st[i].x0, st[i].x1);
            for (int k = 0; k < st[i].nlines; k++) fprintf(stderr, " %.0f", st[i].y[k]);
            fprintf(stderr, "\n");
        }
        TMARK("despeckle");
        keep_page(s, &im);
        int page = s->npages - 1;
        if (ns == 0) {
            /* numbered notation or a chord sheet */
            int got = 0;
            if (notation != NOTATION_CHORDS) {
                if (!jp) jp = jianpu_begin();
                got = jianpu_read_page(&b, page, jp, s);
                jp_pages += got;
            }
            if (!got && !jp_pages) { got = chordsheet_read_page(&b, page, s); }
            else all_jianpu = all_jianpu && 1;
            bin_free(&b); free(im.px);
            continue;
        }
        all_jianpu = 0;
        Bin nb = bin_clone(&b);
        remove_staff_lines(&nb, st, ns);
        if (!getenv("SC_NO_SLURS")) remove_slurs(&nb, st, ns);
        if (getenv("SC_DUMPNB")) {
            char dn[600]; snprintf(dn, sizeof dn, "%s.%d.pgm", getenv("SC_DUMPNB"), page);
            FILE *df = fopen(dn, "wb");
            if (df) { fprintf(df, "P5 %d %d 255\n", nb.w, nb.h); for (size_t q = 0; q < (size_t)nb.w * nb.h; q++) fputc(nb.b[q] ? 0 : 255, df); fclose(df); }
        }
        TMARK("staff-line removal");
        Comp *c; int *labels;
        int nc = bin_components(&nb, &c, &labels);
        Comp *oc; int *olabels;
        int onc = bin_components(&b, &oc, &olabels);
        group_systems(&nb, c, nc, st, ns);
        if (getenv("SC_DEBUG")) { fprintf(stderr, "systems:"); for (int i = 0; i < ns; i++) fprintf(stderr, " %d", st[i].system); fprintf(stderr, "\n"); }
        Integral I = integral_make(&nb);
        TMARK("components+integral");
        for (int i = 0; i < ns && nl < 256; i++) {
            /* in a system with a notation staff and a TAB staff, the TAB gives the pitches;
               with several notation staves (piano), the top one is the melody */
            int first_in_system = (i == 0 || st[i - 1].system != st[i].system);
            if (st[i].nlines == 6) {
                any_tab = 1;
                EvList tab = {0};
                read_tab_staff(&b, &nb, c, nc, &st[i], page, &tab);
                if (!first_in_system && nl > 0) {
                    pair_tab(&lists[nl - 1], &tab, st[i].d);
                    li[nl - 1].kind = 2; li[nl - 1].st[1] = st[i]; li[nl - 1].y1 = st[i].hi;
                    free(tab.e);
                    ly1[nl - 1] = (float)(st[i].y[5] + st[i].d);
                } else {
                    lpage[nl] = page; ly0[nl] = (float)(st[i].y[0] - st[i].d); ly1[nl] = (float)(st[i].y[5] + st[i].d); ld[nl] = (float)st[i].d;
                    li[nl] = line_info(&st[i], page, 1);
                    lists[nl++] = tab;
                }
                continue;
            }
            any_staff = 1;
            if (!first_in_system && nl > 0 && nacl < 256) {
                /* lower staves of the system (the piano under a song, or a piano's left hand):
                   an accompaniment part, placed in time against the melody staff above */
                StaffHeader h2 = hdr;
                memset(&acl[nacl], 0, sizeof acl[nacl]);
                double ta0 = tnow();
                read_notation_staff(&b, &nb, &I, c, nc, labels, &st[i], page, &h2, &acl[nacl], 1);
                /* bar lines run through the whole system: copy ones the melody staff missed */
                {
                    EvList *mel = &lists[nl - 1];
                    int first_bar = 1;
                    for (int k = 0; k < acl[nacl].n; k++) {
                        const Ev *bar = &acl[nacl].e[k];
                        if (!bar->barline) continue;
                        if (first_bar) {
                            /* the line start: repeat dots may be drawn on one staff only */
                            first_bar = 0;
                            for (int m = 0; m < mel->n; m++) if (mel->e[m].barline) { mel->e[m].repeat |= bar->repeat & 1; break; }
                            continue;
                        }
                        int have = -1, pos = mel->n;
                        for (int m = 0; m < mel->n; m++) {
                            if (mel->e[m].barline && fabs(mel->e[m].x - bar->x) < 1.2 * st[i].d) have = m;
                            if (pos == mel->n && mel->e[m].x > bar->x) pos = m;
                        }
                        if (have >= 0) { mel->e[have].repeat |= bar->repeat; continue; }
                        if (pos == 0) continue;   /* nothing before it: the start of the system */
                        Ev nb2 = *bar; nb2.final_bar = 0;
                        evlist_add(mel, nb2);
                        memmove(&mel->e[pos + 1], &mel->e[pos], sizeof(Ev) * (mel->n - 1 - pos));
                        mel->e[pos] = nb2;
                    }
                }
                if (getenv("SC_TIME")) fprintf(stderr, "    piano staff %.3f s\n", tnow() - ta0);
                acl_of[nacl++] = nl - 1;
                ly1[nl - 1] = (float)(st[i].y[st[i].nlines - 1] + st[i].d);   /* the system reaches down to here */
                continue;
            }
            double tr0 = tnow();
            read_notation_staff(&b, &nb, &I, c, nc, labels, &st[i], page, &hdr, &lists[nl], nl > 0);
            double tr1 = tnow();
            /* chord symbols above the staff */
            OcrWord words[64];
            int ylim = i > 0 ? (int)(st[i - 1].y[st[i - 1].nlines - 1] + 1.5 * st[i - 1].d) : 0;
            int nw = ocr_chord_symbols(&b, oc, onc, olabels, &st[i], ylim, words, 64);
            int npm0 = npmarks;
            road_find_marks(&b, oc, onc, olabels, &st[i], ylim, nl, pmarks, &npmarks, 1024, 1);
            /* "D.S. al Coda" and the like are stricter matches than chord names: a chord name
               read inside such a phrase is a misreading */
            for (int k = npm0; k < npmarks; k++) {
                if (pmarks[k].kind != RM_DC && pmarks[k].kind != RM_DS && pmarks[k].kind != RM_FINE && pmarks[k].kind != RM_TOCODA) continue;
                for (int w = 0; w < nw; w++)
                    if (pmarks[k].x0 < words[w].x1 && pmarks[k].x1 > words[w].x0 && words[w].y0 >= pmarks[k].y0 - 2 * st[i].d && words[w].y0 <= pmarks[k].y1 + 2 * st[i].d) {
                        if (getenv("SC_DEBUG")) fprintf(stderr, "  chord name inside a road-map text dropped\n");
                        words[w] = words[--nw]; w--;
                    }
            }
            for (int k = 0; k < nw && nsym < 512; k++) {
                syms[nsym].list = nl; syms[nsym].x = words[k].x0; syms[nsym].c = words[k].chord;
                snprintf(syms[nsym].text, sizeof syms[nsym].text, "%s", words[k].text);
                syms[nsym].box.page = page; syms[nsym].box.x = words[k].x0; syms[nsym].box.y = words[k].y0;
                syms[nsym].box.w = words[k].x1 - words[k].x0 + 1; syms[nsym].box.h = words[k].y1 - words[k].y0 + 1;
                nsym++;
            }
            lpage[nl] = page; ly0[nl] = (float)(st[i].y[0] - st[i].d); ly1[nl] = (float)(st[i].y[4] + st[i].d); ld[nl] = (float)st[i].d;
            li[nl] = line_info(&st[i], page, 0);
            nl++;
        }
        TMARK("read staves");
        integral_free(&I);
        free(c); free(labels); free(oc); free(olabels);
        bin_free(&nb); bin_free(&b); free(im.px);
    }
    (void)all_jianpu;
    if (jp) {
        if (nl > 0) jp_pages = 0;   /* the document is staff notation or TAB */
        if (jp_pages) {
            /* a page of words before the music was tried as a chord sheet */
            s->nchords = 0; s->nmeasures = 0; s->end_tick = 0;
            jianpu_finish(jp, s);
        } else jianpu_free(jp);
    }
    if (nl > 0) {
        s->src = any_staff ? SRC_STAFF : SRC_TAB;
        if (any_tab && any_staff) s->src = SRC_TAB;
        /* bars that do not add up are read again, one by one */
        int nbad = 0, nfix = 0;
        if (!getenv("SC_NO_BARFIX") && !sc_scan_variant) nfix = bars_reread(s, lists, nl, li, &hdr, &nbad);
        TMARK("bars read again");
        Anchor *anc = NULL; int nanc = 0;
        events_to_score(s, lists, nl, &hdr, &anc, &nanc);
        /* chord symbols: the time at their x position on their staff */
        for (int k = 0; k < nsym; k++) {
            int t = x_to_tick(anc, nanc, syms[k].list, syms[k].x + 12);
            if (t < 0) continue;
            ChordSym *cs = score_add_chord(s);
            cs->start = t; cs->chord = syms[k].c; cs->box = syms[k].box;
            snprintf(cs->text, sizeof cs->text, "%s", syms[k].text);
        }
        /* accompaniment: each event at the time of its x position on the melody staff */
        for (int a2 = 0; a2 < nacl; a2++) {
            for (int i = 0; i < acl[a2].n; i++) {
                const Ev *e = &acl[a2].e[i];
                if (e->barline || e->is_rest || !e->npitch) continue;
                int t = x_to_tick(anc, nanc, acl_of[a2], e->x);
                if (t < 0) continue;
                Note *n = score_add_acc(s);
                n->start = t; n->dur = e->dur > 0 ? e->dur : TPQ; n->box = e->box;
                n->npitch = e->npitch;
                for (int k = 0; k < e->npitch; k++) n->pitch[k] = e->pitch[k];
            }
            free(acl[a2].e);
        }
        s->bars_bad = nbad; s->bars_fixed = nfix;
        road_map_marks(s, pmarks, npmarks, anc, nanc);
        /* play lines: each melody staff's system with its time -> x map */
        for (int l = 0; l < nl; l++) {
            float *px = malloc(sizeof(float) * (nanc + 1)); int *pt = malloc(sizeof(int) * (nanc + 1)); int np = 0;
            for (int k = 0; k < nanc; k++) if (anc[k].staff == l) { px[np] = (float)anc[k].x; pt[np] = anc[k].tick; np++; }
            /* time order, keeping x increasing */
            for (int a2 = 1; a2 < np; a2++) {
                float vx = px[a2]; int vt = pt[a2]; int j = a2;
                while (j > 0 && (pt[j - 1] > vt || (pt[j - 1] == vt && px[j - 1] > vx))) { px[j] = px[j - 1]; pt[j] = pt[j - 1]; j--; }
                px[j] = vx; pt[j] = vt;
            }
            int m = 0;
            for (int a2 = 0; a2 < np; a2++) if (m == 0 || px[a2] >= px[m - 1]) { px[m] = px[a2]; pt[m] = pt[a2]; m++; }
            score_add_playline(s, lpage[l], ly0[l], ly1[l], ld[l], px, pt, m);
            free(px); free(pt);
        }
        free(anc);
        score_finish(s);
    } else if (s->nnotes || s->nchords) {
        score_finish(s);
    }
    for (int l = 0; l < nl; l++) free(lists[l].e);
    return s->nnotes > 0 || s->nchords > 0;
}
