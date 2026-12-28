/* staff.c - staff detection and removal, and the reader for common (staff) notation.
 *
 * Classic OMR pipeline (Rebelo et al., "Optical music recognition: state-of-the-art
 * and open issues", 2012): find staff lines from long horizontal runs, erase them
 * where no symbol crosses, then recognise noteheads (filled ones by a box-fill test,
 * hollow ones as enclosed holes), stems, beams/flags, dots, rests, accidentals,
 * clef, key and time signature, bar lines and ties from connected components.
 */
#include "staff.h"
#include "ocr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int dbg(void) { static int v = -1; if (v < 0) { const char *e = getenv("SC_DEBUG"); v = e && *e ? atoi(e) : 0; } return v; }

void evlist_add(EvList *l, Ev e) {
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 64; l->e = realloc(l->e, l->cap * sizeof(Ev)); }
    l->e[l->n++] = e;
}

/* ------------------------------------------------------------------ staff lines */

typedef struct { double y; int top, bot; int x0, x1; long score; } Line;

int find_staves(const Bin *b, Staff *st, int max) {
    int w = b->w, h = b->h;
    int minrun = w / 25 > 30 ? w / 25 : 30;
    long *score = calloc(h, sizeof(long));
    int *rx0 = malloc(h * sizeof(int)), *rx1 = malloc(h * sizeof(int));
    long mx = 0;
    for (int y = 0; y < h; y++) {
        rx0[y] = w; rx1[y] = -1;
        int x = 0;
        while (x < w) {
            if (!BIN(b, x, y)) { x++; continue; }
            int s = x;
            /* tolerate 1-2 pixel gaps (scan noise) */
            while (x < w && (BIN(b, x, y) || (x + 2 < w && (BIN(b, x + 1, y) || BIN(b, x + 2, y))))) x++;
            int len = x - s;
            if (len >= minrun) { score[y] += len; if (s < rx0[y]) rx0[y] = s; if (x - 1 > rx1[y]) rx1[y] = x - 1; }
        }
        if (score[y] > mx) mx = score[y];
    }
    int nl = 0, capl = 256;
    Line *L = malloc(capl * sizeof(Line));
    long th = mx * 15 / 100; if (th < w / 12) th = w / 12;
    for (int y = 0; y < h; y++) {
        if (score[y] < th) continue;
        int y2 = y;
        double sy = 0, sw = 0; int x0 = w, x1 = -1; long best = 0;
        while (y2 < h && score[y2] >= th) {
            sy += (double)y2 * score[y2]; sw += score[y2];
            if (rx0[y2] < x0) x0 = rx0[y2]; if (rx1[y2] > x1) x1 = rx1[y2];
            if (score[y2] > best) best = score[y2];
            y2++;
        }
        if (nl == capl) { capl *= 2; L = realloc(L, capl * sizeof(Line)); }
        L[nl].y = sy / sw; L[nl].top = y; L[nl].bot = y2 - 1; L[nl].x0 = x0; L[nl].x1 = x1; L[nl].score = best;
        nl++;
        y = y2;
    }
    free(score); free(rx0); free(rx1);
    if (getenv("SC_LINES")) for (int i = 0; i < nl; i++) fprintf(stderr, "  line y=%.1f rows %d..%d x %d..%d score %ld\n", L[i].y, L[i].top, L[i].bot, L[i].x0, L[i].x1, L[i].score);
    int ns = 0;
    char *used = calloc(nl + 1, 1);
    for (int i = 0; i < nl && ns < max; i++) {
        if (used[i]) continue;
        int chain[8], cn = 1; chain[0] = i;
        double gap = -1;
        for (int j = i + 1; j < nl && cn < 7; j++) {
            if (used[j]) continue;
            double g = L[j].y - L[chain[cn - 1]].y;
            /* the same line, thick; a beam lying on a staff line makes that line look thick, so the
               thinnest line of the chain decides */
            int thick = L[j].bot - L[j].top + 1;
            for (int q = 0; q < cn; q++) { int tq = L[chain[q]].bot - L[chain[q]].top + 1; if (tq < thick) thick = tq; }
            if (g < 2.5 * thick + 3) continue;
            /* horizontal overlap with the chain */
            int ov = (L[j].x1 < L[i].x1 ? L[j].x1 : L[i].x1) - (L[j].x0 > L[i].x0 ? L[j].x0 : L[i].x0);
            if (ov < (L[i].x1 - L[i].x0) / 2) continue;
            if (gap < 0) {
                if (g > h / 8.0) break;
                /* the spacing comes from two thin lines: a beam (thick) is not the second staff line */
                int tj = L[j].bot - L[j].top + 1, t0 = L[chain[0]].bot - L[chain[0]].top + 1;
                if (tj > 2 * t0 + 3) continue;
                gap = g; chain[cn++] = j; continue;
            }
            if (cn >= 5) {
                /* a sixth line (TAB) is as thin as the others; a beam under the staff is not one */
                int tj = L[j].bot - L[j].top + 1, tmin = 1 << 30;
                for (int q = 0; q < cn; q++) { int tq = L[chain[q]].bot - L[chain[q]].top + 1; if (tq < tmin) tmin = tq; }
                if (tj > 2 * tmin + 3) continue;
            }
            if (fabs(g - gap) <= 0.2 * gap + 1) { chain[cn++] = j; gap = (gap * (cn - 2) + g) / (cn - 1); }
            else if (g > gap * 1.25) break;
        }
        if (getenv("SC_LINES")) { fprintf(stderr, "  chain from y=%.0f: %d lines:", L[i].y, cn); for (int q = 0; q < cn; q++) fprintf(stderr, " %.0f", L[chain[q]].y); fprintf(stderr, "\n"); }
        if (cn < 5) continue;
        int nlines = cn >= 6 ? 6 : 5;
        if (cn == 7) nlines = 5;  /* odd: two staves too close; take 5 */
        Staff *s = &st[ns++];
        memset(s, 0, sizeof *s);
        s->nlines = nlines;
        int tsum = 0, xs0[6], xs1[6];
        for (int k = 0; k < nlines; k++) {
            s->y[k] = L[chain[k]].y; used[chain[k]] = 1;
            tsum += L[chain[k]].bot - L[chain[k]].top + 1;
            xs0[k] = L[chain[k]].x0; xs1[k] = L[chain[k]].x1;
        }
        s->d = (s->y[nlines - 1] - s->y[0]) / (nlines - 1);
        s->t = (tsum + nlines / 2) / nlines;
        /* median extents */
        for (int a = 0; a < nlines; a++) for (int c = a + 1; c < nlines; c++) { if (xs0[c] < xs0[a]) { int t = xs0[a]; xs0[a] = xs0[c]; xs0[c] = t; } if (xs1[c] < xs1[a]) { int t = xs1[a]; xs1[a] = xs1[c]; xs1[c] = t; } }
        s->x0 = xs0[nlines / 2]; s->x1 = xs1[nlines / 2];
        /* staff lines run on unbroken for a long way; the fret lines of a row of chord
           diagrams line up too, but each is only a few staff spaces long */
        {
            int longest[6];
            for (int k = 0; k < nlines; k++) {
                int y = (int)lround(s->y[k]), best = 0, run = 0, gap = 0;
                for (int x = s->x0; x <= s->x1; x++) {
                    int v = 0; for (int dy = -1; dy <= 1; dy++) if (y + dy >= 0 && y + dy < h && BIN(b, x, y + dy)) v = 1;
                    if (v) { run += 1 + gap; gap = 0; if (run > best) best = run; }
                    else if (++gap > 2) { run = 0; gap = 0; }
                }
                longest[k] = best;
            }
            /* the bottom edges of a row of chord diagrams, one space above a TAB: seven lines, the first
               one in short pieces */
            if (cn == 7 && longest[0] < 8 * s->d && longest[1] >= 8 * s->d && longest[2] >= 8 * s->d) {
                for (int k = 0; k < nlines; k++) used[chain[k]] = 0;
                ns--;
                continue;
            }
            for (int a = 0; a < nlines; a++) for (int c = a + 1; c < nlines; c++) if (longest[c] < longest[a]) { int t = longest[a]; longest[a] = longest[c]; longest[c] = t; }
            if (longest[nlines / 2] < 12 * s->d) {
                if (getenv("SC_DEBUG")) fprintf(stderr, "not a staff at y=%.0f: lines only %d px long (d=%.1f), chord diagrams?\n", s->y[0], longest[nlines / 2], s->d);
                for (int k = 0; k < nlines; k++) used[chain[k]] = 0;
                ns--;
                continue;
            }
        }
    }
    free(used); free(L);
    /* vertical bands: halfway to the neighbours */
    for (int i = 0; i < ns; i++) {
        double top = st[i].y[0], bot = st[i].y[st[i].nlines - 1];
        double lo = top - 5.5 * st[i].d, hi = bot + 5.5 * st[i].d;
        if (i > 0) { double m = (st[i - 1].y[st[i - 1].nlines - 1] + top) / 2; if (m > lo) lo = m; }
        if (i + 1 < ns) { double m = (bot + st[i + 1].y[0]) / 2; if (m < hi) hi = m; }
        st[i].lo = lo < 0 ? 0 : lo; st[i].hi = hi > b->h - 1 ? b->h - 1 : hi;
        st[i].system = i;
    }
    return ns;
}

static void erase_line(Bin *b, double yc, int t, int x0, int x1, int limit) {
    int ya = (int)floor(yc - t / 2.0 - 1), yb = (int)ceil(yc + t / 2.0 + 1);
    if (x0 < 0) x0 = 0; if (x1 >= b->w) x1 = b->w - 1;
    if (ya < 0) ya = 0; if (yb >= b->h) yb = b->h - 1;
    if (limit <= 0) {
        /* adapt to this line: the 90th percentile of its run lengths (blurred scans
           have thicker, uneven lines), but at least t+1 */
        int hist[64] = {0}, tot = 0;
        for (int x = x0; x <= x1; x++) {
            int y = (int)lround(yc);
            if (!bin_get(b, x, y)) continue;
            int len = vrun_len(b, x, y, NULL, NULL);
            if (len < 64 && len <= 2 * t + 2) { hist[len]++; tot++; }
        }
        int acc = 0, p90 = t + 1;
        for (int k = 0; k < 64; k++) { acc += hist[k]; if (acc >= 0.9 * tot) { p90 = k; break; } }
        limit = p90 > t + 1 ? p90 : t + 1;
        /* never as thick as a beam (about half a staff space): a beam lying on a line must survive */
        if (limit > t + 2) limit = t + 2;
    }
    for (int x = x0; x <= x1; x++) {
        for (int y = ya; y <= yb; y++) {
            if (!BIN(b, x, y)) continue;
            int top, bot;
            int len = vrun_len(b, x, y, &top, &bot);
            if (len <= limit) for (int k = top; k <= bot; k++) BIN(b, x, k) = 0;
            y = bot;
        }
    }
}

/* Slurs and long ties: thin curved strokes that run across stems and land on note heads,
 * where they hide heads and look like beams or flags. Ink that is thin vertically is grouped
 * into strokes, and long flat strokes are erased. Stems (tall), beams (thick), heads and the
 * short strokes of letters and digits stay. */
void remove_slurs(Bin *b, const Staff *st, int n) {
    if (n <= 0) return;
    double dd[64]; int nd = 0;
    for (int i = 0; i < n && nd < 64; i++) if (st[i].nlines == 5) dd[nd++] = st[i].d;
    if (!nd) return;
    for (int i = 1; i < nd; i++) { double v = dd[i]; int j = i; while (j > 0 && dd[j - 1] > v) { dd[j] = dd[j - 1]; j--; } dd[j] = v; }
    double d = dd[nd / 2];
    int W = b->w, H = b->h, thin = (int)(0.36 * d + 0.5); if (thin < 2) thin = 2;
    unsigned char *m = calloc((size_t)W * H, 1);
    for (int x = 0; x < W; x++) {
        int y = 0;
        while (y < H) {
            if (!BIN(b, x, y)) { y++; continue; }
            int y0 = y; while (y < H && BIN(b, x, y)) y++;
            if (y - y0 <= thin) for (int k = y0; k < y; k++) m[(size_t)k * W + x] = 1;
        }
    }
    int *stack = malloc(sizeof(int) * (size_t)W * 64), cap = W * 64;
    int *pix = malloc(sizeof(int) * (size_t)W * 64), pcap = W * 64;
    int erased = 0;
    for (size_t start = 0; start < (size_t)W * H; start++) {
        if (m[start] != 1) continue;
        int sp = 0, np = 0, x0 = W, x1 = -1, y0 = H, y1 = -1;
        stack[sp++] = (int)start; m[start] = 2;
        while (sp) {
            int p = stack[--sp], px = p % W, py = p / W;
            if (np == pcap) { pcap *= 2; pix = realloc(pix, sizeof(int) * pcap); }
            pix[np++] = p;
            if (px < x0) x0 = px; if (px > x1) x1 = px; if (py < y0) y0 = py; if (py > y1) y1 = py;
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                int qx = px + dx, qy = py + dy;
                if (qx < 0 || qy < 0 || qx >= W || qy >= H) continue;
                size_t q = (size_t)qy * W + qx;
                if (m[q] != 1) continue;
                m[q] = 2;
                if (sp == cap) { cap *= 2; stack = realloc(stack, sizeof(int) * cap); }
                stack[sp++] = (int)q;
            }
        }
        int w = x1 - x0 + 1, h = y1 - y0 + 1;
        /* long and flat, and a stroke (about one pixel run per column), not a filled shape */
        if (w >= 2.4 * d && h <= 0.7 * w && h <= 4 * d && np <= w * (thin + 2)) {
            for (int k = 0; k < np; k++) b->b[pix[k]] = 0;
            erased++;
        }
    }
    if (getenv("SC_DEBUG")) fprintf(stderr, "slurs and long ties erased: %d\n", erased);
    free(stack); free(pix); free(m);
}

void remove_staff_lines(Bin *b, const Staff *st, int n) {
    for (int i = 0; i < n; i++) {
        const Staff *s = &st[i];
        int lim = s->t + 1 + (s->t > 4 ? s->t / 4 : 0);
        (void)lim;
        for (int k = 0; k < s->nlines; k++) erase_line(b, s->y[k], s->t, s->x0 - 2, s->x1 + 2, 0);
        if (s->nlines == 5) {
            /* ledger lines */
            int llim = (int)(s->t * 1.6 + 0.12 * s->d + 2);
            if (llim > 0.4 * s->d) llim = (int)(0.4 * s->d);   /* a beam where a ledger line would be must survive */
            if (llim < s->t + 1) llim = s->t + 1;
            for (int k = 1; k <= 5; k++) {
                /* stay inside this staff's band, away from a neighbouring staff */
                double ya = s->y[0] - k * s->d, yb = s->y[4] + k * s->d;
                if (ya > s->lo + s->d * 0.5) erase_line(b, ya, s->t + 1, s->x0, s->x1, llim);
                if (yb < s->hi - s->d * 0.5) erase_line(b, yb, s->t + 1, s->x0, s->x1, llim);
            }
        }
    }
}

/* staves whose bar lines are joined belong to one system */
void group_systems(const Bin *nb, const Comp *c, int nc, Staff *st, int n) {
    (void)nb;
    for (int i = 0; i + 1 < n; i++) {
        const Staff *a = &st[i], *b = &st[i + 1];
        int joined = 0;
        for (int k = 0; k < nc && !joined; k++) {
            const Comp *q = &c[k];
            int wq = q->x1 - q->x0 + 1;
            if (wq > a->d * 1.2) continue;
            if (q->y0 <= a->y[a->nlines - 1] - a->d && q->y1 >= b->y[0] + b->d && q->x0 > a->x0 - 2 * a->d && q->x1 < a->x1 + a->d
                && q->area > 0.6 * wq * (q->y1 - q->y0 + 1)) {
                /* a solid vertical stroke crossing the gap between the staves: a bar line drawn
                   through both, or the system line at the left that joins a voice to its piano */
                joined = 1;
            }
        }
        if (joined) st[i + 1].system = st[i].system;
    }
    /* fallback: when the page shows a regular layout (e.g. voice + two piano staves), join
       left-over staves the same way if they are as close together as inside the others */
    int size[64] = {0}, maxgap = 0, cnt[8] = {0};
    for (int i = 0; i < n && i < 64; i++) size[st[i].system]++;
    for (int i = 0; i + 1 < n; i++)
        if (st[i + 1].system == st[i].system) {
            int g = (int)(st[i + 1].y[0] - st[i].y[st[i].nlines - 1]);
            if (g > maxgap) maxgap = g;
        }
    for (int i = 0; i < n && i < 64; i++) if (size[i] >= 2 && size[i] < 8) cnt[size[i]]++;
    int G = 0; for (int k = 2; k < 8; k++) if (cnt[k] > (G ? cnt[G] : 0)) G = k;
    if (G >= 2 && maxgap > 0) {
        for (int i = 0; i + 1 < n; i++) {
            if (st[i + 1].system == st[i].system) continue;
            int a = st[i].system, b = st[i + 1].system;
            int sa = 0, sb = 0;
            for (int k = 0; k < n; k++) { if (st[k].system == a) sa++; if (st[k].system == b) sb++; }
            int g = (int)(st[i + 1].y[0] - st[i].y[st[i].nlines - 1]);
            if (sa + sb <= G && sa < G && g <= maxgap * 1.15 && abs(st[i].x0 - st[i + 1].x0) < 3 * st[i].d)
                for (int k = 0; k < n; k++) if (st[k].system == b) st[k].system = a;
        }
    }
}

/* ------------------------------------------------------------------ symbol helpers */

static int runs_in_row(const Bin *b, int x0, int x1, int y, int *first_x, int *last_x) {
    int runs = 0, in = 0;
    if (first_x) *first_x = -1;
    for (int x = x0; x <= x1; x++) {
        int v = bin_get(b, x, y);
        if (v && !in) { runs++; if (first_x && *first_x < 0) *first_x = x; }
        if (v && last_x) *last_x = x;
        in = v;
    }
    return runs;
}

/* accidental classifier on a component box: 1 sharp, -1 flat, 2 natural, 0 unknown.
 * It looks for long vertical strokes, which survive staff-line removal: a flat has one
 * (its stem), a sharp two of equal height, a natural two that are offset (left one up). */
static int classify_accidental(const Bin *b, int x0, int y0, int x1, int y1, double d) {
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (h < 1.4 * d || h > 3.8 * d || w < 0.3 * d || w > 1.4 * d) return 0;
    int minrun = (int)(1.1 * d);
    int ng = 0, gx[4], gtop[4], gbot[4], in = 0;
    for (int x = x0; x <= x1; x++) {
        int best = 0, bt = 0, bb = 0;
        for (int y = y0; y <= y1; y++) {
            if (!BIN(b, x, y)) continue;
            int t, bo, len = vrun_len(b, x, y, &t, &bo);
            if (len > best) { best = len; bt = t; bb = bo; }
            y = bo;
        }
        if (best >= minrun) {
            if (!in && ng < 4) { gx[ng] = x; gtop[ng] = bt; gbot[ng] = bb; ng++; }
            else if (ng) { if (bt < gtop[ng - 1]) gtop[ng - 1] = bt; if (bb > gbot[ng - 1]) gbot[ng - 1] = bb; }
            in = 1;
        } else in = 0;
    }
    if (dbg() > 1) fprintf(stderr, "  acc box %d,%d %dx%d strokes=%d%s\n", x0, y0, w, h, ng, ng >= 2 ? "" : "");
    if (ng == 1) {
        /* a flat has its belly to the right of the stem, in the lower half */
        int right_ink = box_ink(b, gx[0] + (int)(0.25 * d), y0 + h / 2, x1, y1);
        int upper_right = box_ink(b, gx[0] + (int)(0.3 * d), y0, x1, y0 + (int)(0.35 * h));
        int stem_len = gbot[0] - gtop[0] + 1;
        return (right_ink > 0.05 * d * d && upper_right < 0.04 * d * d && stem_len >= 1.5 * d) ? -1 : 0;
    }
    if (ng >= 2) {
        double dtop = gtop[0] - gtop[ng - 1], dbot = gbot[ng - 1] - gbot[0];
        if (dtop < -0.45 * d && dbot > 0.45 * d) return 2;   /* left stroke higher, right lower */
        return 1;
    }
    (void)gx;
    return 0;
}

/* time-signature digit classifier; returns digit or -1 */
static int classify_digit(const Bin *b, const Comp *q, double d) {
    int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
    if (h < 1.2 * d || h > 2.6 * d) return -1;
    if (w < 0.5 * h * 0.6) return 1;
    Comp *holes; int nh = bin_holes(b, q->x0, q->y0, q->x1, q->y1, &holes);
    int big = 0; double hy = 0;
    for (int i = 0; i < nh; i++) if (holes[i].area > 0.02 * w * h) { big++; hy += (holes[i].y0 + holes[i].y1) / 2.0; }
    free(holes);
    if (big >= 2) return 8;
    /* ink extents of the bottom and top rows */
    int fx, lx; runs_in_row(b, q->x0, q->x1, q->y1 - h / 10, &fx, &lx);
    double bottom_w = fx >= 0 ? (double)(lx - fx + 1) / w : 0;
    runs_in_row(b, q->x0, q->x1, q->y0 + h / 10, &fx, &lx);
    double top_w = fx >= 0 ? (double)(lx - fx + 1) / w : 0;
    double top_c = fx >= 0 ? ((fx + lx) / 2.0 - q->x0) / w : 0.5;
    if (big == 1) {
        double rel = (hy / 1 - q->y0) / h;
        if (rel > 0.55) return 6;
        if (rel < 0.4) {
            /* 9 or 4: 4 has its crossbar near 2/3 height spanning the width and a bottom only on the right */
            int bfx, blx; runs_in_row(b, q->x0, q->x1, q->y1 - h / 8, &bfx, &blx);
            double bcen = bfx >= 0 ? ((bfx + blx) / 2.0 - q->x0) / w : 0.5;
            if (bcen > 0.55) return 4;
            return 9;
        }
        return 4;
    }
    /* no hole: 2 3 5 7 */
    if (bottom_w > 0.65) return 2;
    if (top_w > 0.6 && bottom_w < 0.45) {
        /* 7 or 5: 5 has ink on the left in the upper third */
        int f2, l2; runs_in_row(b, q->x0, q->x1, q->y0 + h / 3, &f2, &l2);
        if (f2 >= 0 && f2 < q->x0 + 0.35 * w) return 5;
        return 7;
    }
    (void)top_c;
    return 3;
}

/* ------------------------------------------------------------------ the reader */

typedef struct {
    double cx, cy; int w, h;
    int hollow;
    int stem;          /* 1 up, -1 down, 0 none */
    int stem_x, stem_tip;
    int beams;
    int dots;
    int step;          /* staff position: 0 = bottom line, +1 per line/space upwards */
    int acc;           /* accidental in front: 1 sharp, -1 flat, 2 natural, 0 none */
    int label;
    int used;
    int dotx;          /* x of the last augmentation dot (pieces of one dot are counted once) */
    int ringshape;     /* found by the whole-note ring test (already a strict shape check) */
} Head;

static int head_cmp(const void *a, const void *b) {
    const Head *x = a, *y = b;
    return x->cx < y->cx ? -1 : x->cx > y->cx;
}

static const int STEP_PC[7] = {0, 2, 4, 5, 7, 9, 11};

static int keysig_alter(int fifths, int letter) {
    static const int order[7] = {3, 0, 4, 1, 5, 2, 6};
    if (fifths > 0) { for (int i = 0; i < fifths && i < 7; i++) if (order[i] == letter) return 1; }
    else for (int i = 0; i < -fifths && i < 7; i++) if (order[6 - i] == letter) return -1;
    return 0;
}

/* ---- time signatures anywhere on a staff: two digits stacked in the upper and lower half
   (5 over 4), or the C of common time (4/4) */
typedef struct { double x0, x1, y0, y1; int num, den; } Meter;

static int find_meters(const Bin *nb, const Comp *c, const int *mine, int nm, char *taken,
                       double top, double bot, double d, double xa, double xb, Meter *out, int max) {
    double mid = (top + bot) / 2;
    /* pieces: digits are broken by staff-line removal, so join pieces that overlap in x
       within each half of the staff */
    typedef struct { double x0, x1, y0, y1; int idx[12], n; int half; } Gl;   /* half: 0 upper, 1 lower, 2 across */
    Gl g[96]; int ng = 0;
    for (int i = 0; i < nm; i++) {
        const Comp *q = &c[mine[i]];
        if (taken[mine[i]] || q->x1 < xa || q->x0 > xb) continue;
        int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        if (q->y0 < top - 0.6 * d || q->y1 > bot + 0.6 * d || w > 2.4 * d || h > 4.8 * d || (w < 0.12 * d && h < 0.12 * d)) continue;
        if (h >= 3.3 * d && w <= 0.45 * d) continue;   /* a bar line */
        double cy = (q->y0 + q->y1) / 2.0;
        int half = (q->y0 < mid - 0.5 * d && q->y1 > mid + 0.5 * d) ? 2 : cy < mid ? 0 : 1;
        int f = -1;
        for (int k = 0; k < ng; k++) {
            if (g[k].half != half && !(g[k].half == 2 || half == 2)) continue;
            if (q->x0 <= g[k].x1 + 0.15 * d && q->x1 >= g[k].x0 - 0.15 * d) { f = k; break; }
        }
        if (f < 0) { if (ng >= 96) continue; f = ng++; g[f].x0 = q->x0; g[f].x1 = q->x1; g[f].y0 = q->y0; g[f].y1 = q->y1; g[f].n = 0; g[f].half = half; }
        Gl *G = &g[f];
        if (q->x0 < G->x0) G->x0 = q->x0; if (q->x1 > G->x1) G->x1 = q->x1;
        if (q->y0 < G->y0) G->y0 = q->y0; if (q->y1 > G->y1) G->y1 = q->y1;
        if (half == 2) G->half = 2;
        if (G->n < 12) G->idx[G->n++] = mine[i];
    }
    /* join groups that overlap in x (a digit cut in two by line removal, the two digits of a
       time signature); a C's body takes the small pieces just right of it (its ball and tail) */
    for (int changed = 1; changed; ) {
        changed = 0;
        for (int a = 0; a < ng && !changed; a++)
            for (int b = 0; b < ng && !changed; b++) {
                if (a == b) continue;
                Gl *A = &g[a], *B = &g[b];
                double ov = fmin(A->x1, B->x1) - fmax(A->x0, B->x0), nar = fmin(A->x1 - A->x0, B->x1 - B->x0) + 1;
                int join = ov >= 0.5 * nar;
                if (!join && A->half == 2 && B->x0 > A->x1 - 1 && B->x0 - A->x1 < 0.8 * d && B->y0 >= A->y0 - 0.25 * d && B->y1 <= A->y1 + 0.25 * d
                    && (B->x1 - B->x0) < 1.0 * d && (A->x1 - A->x0) < 1.2 * d) join = 1;
                if (!join) continue;
                if (B->x0 < A->x0) A->x0 = B->x0; if (B->x1 > A->x1) A->x1 = B->x1;
                if (B->y0 < A->y0) A->y0 = B->y0; if (B->y1 > A->y1) A->y1 = B->y1;
                for (int k = 0; k < B->n && A->n < 12; k++) A->idx[A->n++] = B->idx[k];
                A->half = (A->y0 < mid - 0.5 * d && A->y1 > mid + 0.5 * d) ? 2 : A->half;
                g[b] = g[--ng];
                changed = 1;
            }
    }
    int n = 0;
    if (dbg() > 2) for (int a = 0; a < ng; a++) fprintf(stderr, "   meter group %.0f..%.0f x %.0f..%.0f half %d (%d pieces)\n", g[a].y0, g[a].y1, g[a].x0, g[a].x1, g[a].half, g[a].n);
    for (int a = 0; a < ng && n < max; a++) {
        Gl *A = &g[a];
        double wa = A->x1 - A->x0 + 1, ha = A->y1 - A->y0 + 1;
        if (A->half == 0) {
            /* a digit over a digit */
            if (ha < 1.3 * d || ha > 2.5 * d || wa < 1.1 * d || wa > 2.3 * d || A->y0 < top - 0.4 * d || A->y1 > mid + 0.4 * d) continue;
            for (int b = 0; b < ng; b++) {
                Gl *B = &g[b];
                double wb = B->x1 - B->x0 + 1, hb = B->y1 - B->y0 + 1;
                if (B->half != 1 || hb < 1.3 * d || hb > 2.5 * d || wb < 1.1 * d || wb > 2.3 * d || B->y0 < mid - 0.4 * d || B->y1 > bot + 0.4 * d) continue;
                double ov = fmin(A->x1, B->x1) - fmax(A->x0, B->x0);
                if (ov < 0.5 * fmin(wa, wb)) continue;
                float d1, d2;
                int u = ocr_best_digit(nb, NULL, (int)A->x0, (int)A->y0, (int)A->x1, (int)A->y1, NULL, 0, &d1);
                int l = ocr_best_digit(nb, NULL, (int)B->x0, (int)B->y0, (int)B->x1, (int)B->y1, NULL, 0, &d2);
                if (dbg() > 1) fprintf(stderr, "  time signature? %d (%.0f) over %d (%.0f) at x %.0f\n", u, d1, l, d2, A->x0);
                if (u < 1 || u > 9 || d1 > 45 || d2 > 45 || !(l == 2 || l == 4 || l == 8)) continue;
                Meter *m = &out[n++];
                m->x0 = fmin(A->x0, B->x0); m->x1 = fmax(A->x1, B->x1); m->y0 = A->y0; m->y1 = B->y1; m->num = u; m->den = l;
                for (int k = 0; k < A->n; k++) taken[A->idx[k]] = 1;
                for (int k = 0; k < B->n; k++) taken[B->idx[k]] = 1;
                break;
            }
        }
        if (n >= max) break;
        if (ha >= 3.0 * d && A->y0 < top + 0.5 * d && A->y1 > bot - 0.5 * d && wa >= 1.35 * d && wa <= 2.3 * d) {   /* (a sixteenth rest is narrower) */
            /* two digits printed touching (5 over 4): one shape across the whole staff, cut at the middle line */
            float d1, d2;
            int u = ocr_best_digit(nb, NULL, (int)A->x0, (int)A->y0, (int)A->x1, (int)mid - 1, NULL, 0, &d1);
            int l = ocr_best_digit(nb, NULL, (int)A->x0, (int)mid + 1, (int)A->x1, (int)A->y1, NULL, 0, &d2);
            if (dbg() > 1) fprintf(stderr, "  time signature (touching)? %d (%.0f) over %d (%.0f) at x %.0f\n", u, d1, l, d2, A->x0);
            if (u < 1 || u > 9 || d1 > 45 || d2 > 45 || !(l == 2 || l == 4 || l == 8)) continue;
            Meter *m = &out[n++];
            m->x0 = A->x0; m->x1 = A->x1; m->y0 = A->y0; m->y1 = A->y1; m->num = u; m->den = l;
            for (int k = 0; k < A->n; k++) taken[A->idx[k]] = 1;
        } else if (A->half == 2) {
            /* the C of common time: ink all down its left side, open on the right at the middle
               line, with arms reaching right at the top and the bottom (a cut C is 2/2) */
            if (ha < 1.5 * d || ha > 3.3 * d || wa < 1.3 * d || wa > 2.4 * d || fabs((A->y0 + A->y1) / 2 - mid) > 0.6 * d) continue;   /* (a quarter rest is narrower) */
            int cut = ha > 2.7 * d;
            double y0 = cut ? mid - 1.05 * d : A->y0, y1 = cut ? mid + 1.05 * d : A->y1, h2 = y1 - y0;
            int open_mid = 0, left_rows = 0, rows = 0, top_arm = 0, bot_arm = 0;
            for (int y = (int)(mid - 0.05 * d); y <= (int)(mid + 0.25 * d); y++)
                for (int x = (int)(A->x0 + 0.6 * wa); x <= (int)A->x1; x++) open_mid += bin_get(nb, x, y);
            for (int y = (int)(y0 + 0.3 * h2); y <= (int)(y1 - 0.3 * h2); y++) {
                int any = 0; for (int x = (int)A->x0; x <= (int)(A->x0 + 0.4 * wa); x++) any |= bin_get(nb, x, y);
                rows++; left_rows += any;
            }
            for (int y = (int)y0; y <= (int)(y0 + 0.35 * h2); y++) for (int x = (int)(A->x0 + 0.6 * wa); x <= (int)A->x1; x++) top_arm |= bin_get(nb, x, y);
            for (int y = (int)(y1 - 0.35 * h2); y <= (int)y1; y++) for (int x = (int)(A->x0 + 0.6 * wa); x <= (int)A->x1; x++) bot_arm |= bin_get(nb, x, y);
            if (dbg() > 1) fprintf(stderr, "  common time? open %d left %d/%d arms %d %d at x %.0f\n", open_mid, left_rows, rows, top_arm, bot_arm, A->x0);
            double band_area = (0.3 * d + 1) * (0.4 * wa + 1);   /* crumbs of a thick staff line are allowed */
            if (open_mid > fmax(cut ? 6 : 2, 0.08 * band_area) || left_rows < 0.8 * rows || !top_arm || !bot_arm) continue;
            Meter *m = &out[n++];
            m->x0 = A->x0; m->x1 = A->x1; m->y0 = A->y0; m->y1 = A->y1; m->num = cut ? 2 : 4; m->den = cut ? 2 : 4;
            for (int k = 0; k < A->n; k++) taken[A->idx[k]] = 1;
        }
    }
    return n;
}

int read_notation_staff(const Bin *orig, const Bin *nb, const Integral *I, const Comp *c, int nc, const int *labels,
                        const Staff *st, int page, StaffHeader *hdr, EvList *out, int carry_fifths) {
    double d = st->d;
    double top = st->y[0], bot = st->y[4];
    int ylo = (int)st->lo, yhi = (int)st->hi;
    int xlo = st->x0 - (int)d, xhi = st->x1 + (int)d;
    if (xlo < 0) xlo = 0; if (xhi >= nb->w) xhi = nb->w - 1;
    char *taken = calloc(nc + 1, 1);   /* component claimed by header/barline/etc. */

    /* components that belong to this staff band */
    int *mine = malloc(sizeof(int) * (nc + 1)), nm = 0;
    for (int k = 0; k < nc; k++) {
        const Comp *q = &c[k];
        double cy = (q->y0 + q->y1) / 2.0;
        int spans = (q->y0 <= top + 0.4 * d && q->y1 >= bot - 0.4 * d);
        if ((cy < ylo || cy > yhi) && !spans) continue;
        if (q->x1 < xlo || q->x0 > xhi) continue;
        mine[nm++] = k;
    }
    /* sort by x0 */
    for (int i = 1; i < nm; i++) { int v = mine[i], j = i; while (j > 0 && c[mine[j - 1]].x0 > c[v].x0) { mine[j] = mine[j - 1]; j--; } mine[j] = v; }

    /* ---- clef */
    int clef = 0; /* 0 treble, 1 bass, 2 alto */
    int octave_shift = 0;
    double hdr_end = st->x0, clef_x0 = st->x0 + 3 * st->d;
    for (int i = 0; i < nm; i++) {
        const Comp *q = &c[mine[i]];
        if (q->x0 > st->x0 + 5 * d) break;
        int hq = q->y1 - q->y0 + 1;
        if (q->x1 <= st->x0 + 0.3 * d || hq > 8.5 * d) continue;   /* system brackets and braces */
        if (hq >= 2.5 * d && q->x1 - q->x0 < 3 * d) {
            if (hq >= 5.0 * d) clef = 0;
            else if (q->y0 < top + 0.6 * d && q->y1 < bot) clef = 1;
            else clef = 2;
            taken[mine[i]] = 1;
            hdr_end = q->x1; clef_x0 = q->x0;
            /* bits belonging to the clef: bass-clef dots, the small 8 of a guitar clef */
            for (int j = 0; j < nm; j++) {
                const Comp *r = &c[mine[j]];
                if (r == q || r->x0 > q->x1 + 0.8 * d || r->x1 < q->x0 - 0.2 * d) continue;
                if (r->y1 - r->y0 > 2.5 * d) continue;
                /* right of the clef only its small dots (bass clef); a flat set close to the clef
                   belongs to the key signature */
                if (r->x0 > q->x1 - 0.1 * d && r->y1 - r->y0 > 0.9 * d) continue;
                taken[mine[j]] = 1;
                Comp *hl; int nholes = 0;
                if (r->y0 > q->y1 - 0.6 * d && r->y1 - r->y0 > 0.4 * d) {
                    /* a real "8" has loops; the clef's own tail (cut off by line removal) has none */
                    int nh = bin_holes(orig, r->x0, r->y0, r->x1, r->y1, &hl);
                    for (int h = 0; h < nh; h++) if (hl[h].area >= 2) nholes++;
                    free(hl);
                }
                if (nholes >= 1) {
                    octave_shift = -12;  /* 8 below */
                    if (dbg()) fprintf(stderr, "  clef 8 below: comp %d,%d %dx%d (clef %d,%d %dx%d)\n", r->x0, r->y0, r->x1 - r->x0 + 1, r->y1 - r->y0 + 1, q->x0, q->y0, q->x1 - q->x0 + 1, q->y1 - q->y0 + 1);
                }
                if (r->x1 > hdr_end) hdr_end = r->x1;
            }
            break;
        }
    }
    /* ---- key signature: accidentals right after the clef. Staff-line removal can break
       a flat into pieces, so pieces that overlap horizontally are joined first. */
    int nsh = 0, nfl = 0;
    double kx = hdr_end;
    {
        typedef struct { int x0, y0, x1, y1; int idx[6], n; } Cl;
        Cl cl[24]; int ncl = 0;
        for (int i = 0; i < nm; i++) {
            const Comp *q = &c[mine[i]];
            if (dbg() > 2 && q->x0 < hdr_end + 9 * d) fprintf(stderr, "   cand %d,%d %dx%d taken=%d hdr_end=%.0f\n", q->x0, q->y0, q->x1 - q->x0 + 1, q->y1 - q->y0 + 1, taken[mine[i]], hdr_end);
            if (taken[mine[i]] || q->x1 < hdr_end + 0.1 * d) continue;
            if (q->x0 > hdr_end + 9 * d) break;
            if (dbg() > 2) fprintf(stderr, "   key-region comp %d,%d %dx%d\n", q->x0, q->y0, q->x1 - q->x0 + 1, q->y1 - q->y0 + 1);
            if (q->y0 < top - 2 * d || q->y1 > bot + 1.5 * d) continue;
            int f = -1;
            for (int k = 0; k < ncl; k++) {
                int ov = (q->x1 < cl[k].x1 ? q->x1 : cl[k].x1) - (q->x0 > cl[k].x0 ? q->x0 : cl[k].x0);
                int piece = (q->y1 - q->y0) < 1.2 * d;
                if (ov >= 0.5 * (q->x1 - q->x0) || (piece && ov > -0.3 * d && q->y0 >= cl[k].y0 - 0.2 * d && q->y1 <= cl[k].y1 + 0.2 * d)) { f = k; break; }
            }
            if (f < 0) { if (ncl == 24) break; f = ncl++; cl[f].x0 = q->x0; cl[f].y0 = q->y0; cl[f].x1 = q->x1; cl[f].y1 = q->y1; cl[f].n = 0; }
            Cl *k = &cl[f];
            if (q->x0 < k->x0) k->x0 = q->x0; if (q->x1 > k->x1) k->x1 = q->x1;
            if (q->y0 < k->y0) k->y0 = q->y0; if (q->y1 > k->y1) k->y1 = q->y1;
            if (k->n < 6) k->idx[k->n++] = mine[i];
        }
        for (int k = 0; k < ncl; k++) {
            if (cl[k].x0 > kx + 1.6 * d) break;
            int a2 = classify_accidental(nb, cl[k].x0, cl[k].y0, cl[k].x1, cl[k].y1, d);
            if (a2 == 1 && !nfl) nsh++;
            else if (a2 == -1 && !nsh) nfl++;
            else break;
            for (int j = 0; j < cl[k].n; j++) taken[cl[k].idx[j]] = 1;
            kx = cl[k].x1;
            if (nsh + nfl >= 7) break;
        }
    }
    int fifths = (nsh || nfl) ? (nsh ? nsh : -nfl) : 0;
    if (nsh || nfl || !hdr->fifths_found) { hdr->fifths = fifths; }
    if (!(nsh || nfl) && carry_fifths) fifths = hdr->fifths;  /* later systems repeat the key; if missed, keep it */
    if (nsh || nfl) hdr->fifths_found = 1;
    hdr_end = kx;
    /* ---- time signatures (anywhere on the line, a change after a bar line too) */
    Meter meters[16];
    int nmeter = find_meters(nb, c, mine, nm, taken, top, bot, d, hdr_end - 0.5 * d, st->x1 + d, meters, 16);
    for (int k = 0; k < nmeter; k++) {
        if (dbg()) fprintf(stderr, "  time signature %d/%d at x %.0f y %.0f..%.0f w %.0f (staff %.0f..%.0f)\n", meters[k].num, meters[k].den, meters[k].x0, meters[k].y0, meters[k].y1, meters[k].x1 - meters[k].x0, top, bot);
        if (meters[k].x0 < hdr_end + 3 * d && meters[k].x1 > hdr_end) hdr_end = meters[k].x1;   /* part of the header */
    }
    if (nmeter && !carry_fifths && meters[0].x0 < hdr_end + 1) { hdr->ts_num = meters[0].num; hdr->ts_den = meters[0].den; hdr->ts_found = 1; }
    /* ---- 8va / 8vb: an "8" above (below) the staff and a dashed line to where it ends; the
       notes under it sound an octave higher (lower) */
    typedef struct { double x0, x1; int shift; } Ottava;
    Ottava ott[8]; int nott = 0;
    for (int i = 0; i < nm && nott < 8; i++) {
        const Comp *q = &c[mine[i]];
        double w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        if (h < 0.9 * d || h > 2.3 * d || w < 0.5 * d || w > 1.7 * d) continue;
        int above = q->y1 < top - 0.3 * d, below = q->y0 > bot + 0.3 * d;
        if (!above && !below) continue;
        /* an 8: two loops */
        Comp *hl; int nh = bin_holes(orig, q->x0, q->y0, q->x1, q->y1, &hl), loops = 0;
        for (int z = 0; z < nh; z++) if (hl[z].area >= 0.02 * d * d) loops++;
        free(hl);
        if (loops != 2) continue;
        float dist; int ids[1] = {q->id};
        int dg = ocr_best_digit(nb, labels, q->x0, q->y0, q->x1, q->y1, ids, 1, &dist);
        if (dg != 8 || dist > 60) continue;
        /* the dashes */
        double cy = (q->y0 + q->y1) / 2.0, endx = q->x1;
        int dashes = 0;
        for (int pass = 0; pass < 200; pass++) {
            int best = -1; double bx = 1e9;
            for (int j = 0; j < nm; j++) {
                const Comp *r = &c[mine[j]];
                double rw = r->x1 - r->x0 + 1, rh = r->y1 - r->y0 + 1, ry = (r->y0 + r->y1) / 2.0;
                if (rh > 0.3 * d || rw < 0.1 * d || rw > 1.2 * d || fabs(ry - cy) > 0.7 * d) continue;
                if (r->x0 <= endx || r->x0 - endx > 1.3 * d) continue;
                if (r->x0 < bx) { bx = r->x0; best = j; }
            }
            if (best < 0) break;
            endx = c[mine[best]].x1; dashes++;
        }
        if (dashes < 3) continue;
        ott[nott].x0 = q->x0; ott[nott].x1 = endx + 0.5 * d; ott[nott].shift = above ? 12 : -12; nott++;
        if (dbg()) fprintf(stderr, "  ottava %s from x %d to %.0f (%d dashes)\n", above ? "8va" : "8vb", q->x0, endx, dashes);
    }
    /* ---- clef changes in the line (a piano's left hand moving to the treble clef and back) */
    typedef struct { double x0, x1, y0, y1; int clef; } ClefChange;
    ClefChange clefs[16]; int nclef = 0;
    for (int i = 0; i < nm && nclef < 16; i++) {
        const Comp *q = &c[mine[i]];
        if (taken[mine[i]] || q->x0 < hdr_end + 1.0 * d) continue;
        double w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        double fill = q->area / (w * h);
        int kind = -1;
        if (h >= 5.0 * d && h <= 8.5 * d && w >= 1.2 * d && w <= 3.2 * d && q->y0 < top - 0.3 * d && q->y1 > bot + 0.3 * d && fill > 0.12 && fill < 0.5) {
            /* a treble clef: tall, with a loop (a note on a long stem has none) */
            Comp *hl; int nh = bin_holes(orig, q->x0, q->y0, q->x1, q->y1, &hl), big = 0;
            for (int z = 0; z < nh; z++) if (hl[z].area > 0.1 * d * d) big++;
            free(hl);
            if (big >= 1) kind = 0;
        } else if (h >= 2.4 * d && h <= 3.8 * d && w >= 1.5 * d && w <= 3.2 * d && fabs(q->y0 - top) < 0.6 * d && q->y1 < bot + 0.4 * d) {
            /* a bass clef: its two dots just right of it, in the top two spaces */
            int dots = 0;
            for (int j = 0; j < nm; j++) {
                const Comp *r = &c[mine[j]];
                double rw = r->x1 - r->x0 + 1, rh = r->y1 - r->y0 + 1, rx = (r->x0 + r->x1) / 2.0, ry = (r->y0 + r->y1) / 2.0;
                if (rw > 0.6 * d || rh > 0.6 * d || rw < 0.15 * d || rx < q->x1 - 0.2 * d || rx > q->x1 + 1.0 * d) continue;
                if (fabs(ry - (top + 0.5 * d)) < 0.35 * d || fabs(ry - (top + 1.5 * d)) < 0.35 * d) dots++;
            }
            if (dots >= 2) kind = 1;
        }
        if (kind < 0) continue;
        ClefChange *cc = &clefs[nclef++];
        cc->x0 = q->x0; cc->x1 = q->x1; cc->y0 = q->y0; cc->y1 = q->y1; cc->clef = kind;
        taken[mine[i]] = 1;
        if (dbg()) fprintf(stderr, "  clef change to %s at x %d\n", kind == 0 ? "treble" : "bass", q->x0);
    }
    /* ---- time signature: only skipped here. Staff-line removal breaks the digits apart,
       and the note values give the metre reliably (see events_to_score), so the glyphs
       are not read. Only the first staff of a piece carries one. */
    if (!carry_fifths) {
        double rx = hdr_end;
        for (int i = 0; i < nm; i++) {
            const Comp *q = &c[mine[i]];
            if (dbg() > 2) fprintf(stderr, "   ts cand %d,%d %dx%d taken=%d hdr_end=%.0f rx=%.0f\n", c[mine[i]].x0, c[mine[i]].y0, c[mine[i]].x1 - c[mine[i]].x0 + 1, c[mine[i]].y1 - c[mine[i]].y0 + 1, taken[mine[i]], hdr_end, rx);
            if (taken[mine[i]] || q->x1 < hdr_end - 1) continue;
            if (q->x0 > (rx > hdr_end ? rx + 0.5 * d : hdr_end + 2.2 * d)) break;
            if (q->y0 < top - 0.4 * d || q->y1 > bot + 0.4 * d) continue;
            if (q->x1 - q->x0 > 2.2 * d) continue;
            taken[mine[i]] = 1;
            if (q->x1 > rx) rx = q->x1;
        }
        hdr_end = rx;
    }
    hdr_end += 0.3 * d;
    if (dbg()) fprintf(stderr, "staff y=%.0f d=%.1f t=%d clef=%d key=%d hdr_end=%.0f page %d\n", top, d, st->t, clef, fifths, hdr_end, page);

    /* ---- filled noteheads */
    int hw = (int)(0.40 * d), hh = (int)(0.27 * d);
    if (hh < 1) hh = 1;
    int area = (2 * hw + 1) * (2 * hh + 1);
    int rw = xhi - xlo + 1, rh = yhi - ylo + 1;
    unsigned char *cand = calloc((size_t)rw * rh, 1);
    for (int y = ylo + hh; y <= yhi - hh; y++)
        for (int x = (int)hdr_end + hw; x <= xhi - hw; x++) {
            if (!BIN(nb, x, y)) continue;
            int s = integral_sum(I, x - hw, y - hh, x + hw, y + hh);
            if (s >= area * 0.93) cand[(size_t)(y - ylo) * rw + (x - xlo)] = 1;
        }
    Head *heads = NULL; int nhd = 0, caph = 0;
    /* group candidate pixels: a simple flood fill */
    int *stack = malloc(sizeof(int) * (size_t)rw * rh);
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++) {
            if (cand[(size_t)y * rw + x] != 1) continue;
            int sp = 0; double sx = 0, sy = 0; int n = 0;
            stack[sp++] = y * rw + x; cand[(size_t)y * rw + x] = 2;
            while (sp) {
                int p = stack[--sp], px = p % rw, py = p / rw;
                sx += px; sy += py; n++;
                for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                    int qx = px + dx, qy = py + dy;
                    if (qx < 0 || qy < 0 || qx >= rw || qy >= rh) continue;
                    if (cand[(size_t)qy * rw + qx] != 1) continue;
                    cand[(size_t)qy * rw + qx] = 2; stack[sp++] = qy * rw + qx;
                }
            }
            double cx = sx / n + xlo, cy = sy / n + ylo;
            /* a blob of candidates wider than a head may be two heads (a chord's second) or a beam piece */
            int l, r, t, bb;
            int W = hrun_len(nb, (int)cx, (int)cy, &l, &r);
            int H = vrun_len(nb, (int)cx, (int)cy, &t, &bb);
            /* a chord stacked in thirds is one tall blob: split it into heads one staff
               space apart */
            int nstack = 1;
            if (W >= 0.9 * d && W <= 2.2 * d && H > 1.35 * d && H <= 5.2 * d) {
                nstack = (int)lround((H + 0.05 * d) / d);
                if (nstack < 2) nstack = 2;
            }
            if (nstack == 1 && (W < 0.9 * d || W > 2.2 * d || H < 0.65 * d || H > 1.35 * d)) {
                if (dbg() > 1) fprintf(stderr, "  reject head at %.0f,%.0f W=%.2f H=%.2f\n", cx, cy, W / d, H / d);
                continue;
            }
            for (int k = 0; k < nstack; k++) {
                double hy = nstack == 1 ? (t + bb) / 2.0 : t + (k + 0.5) * (double)H / nstack;
                int dup = 0;
                for (int j = 0; j < nhd; j++) if (fabs(heads[j].cx - cx) < 0.5 * d && fabs(heads[j].cy - hy) < 0.4 * d) dup = 1;
                if (dup) continue;
                if (nhd == caph) { caph = caph ? caph * 2 : 64; heads = realloc(heads, caph * sizeof(Head)); }
                Head *hd = &heads[nhd++];
                memset(hd, 0, sizeof *hd);
                hd->cx = cx; hd->cy = hy; hd->w = W > 1.6 * d ? (int)(1.25 * d) : W; hd->h = nstack == 1 ? H : (int)d;
                hd->label = labels[(size_t)(int)hd->cy * nb->w + (int)cx];
            }
        }
    free(stack); free(cand);
    /* ---- hollow noteheads (half and whole notes) */
    {
        /* holes are searched in the original image: removing the staff lines would open
           the thin top and bottom of a head that sits in a space. A head on a line has
           its hole split in two by the line, so vertically adjacent holes are merged. */
        Comp *holes, *holes2;
        int nh = bin_holes(orig, (int)hdr_end, ylo, xhi, yhi, &holes);
        for (int pass = 0; pass < 2; pass++) {
            /* also in the staff-free image, and in a copy with one-pixel gaps closed
               (thin head rims that touch a staff line) */
            Bin cl = {0, 0, NULL};
            if (pass == 1) {
                int bx0 = (int)hdr_end, by0 = ylo;
                Bin sub = {xhi - bx0 + 1, yhi - by0 + 1, NULL};
                sub.b = malloc((size_t)sub.w * sub.h);
                for (int y = 0; y < sub.h; y++) memcpy(sub.b + (size_t)y * sub.w, orig->b + (size_t)(by0 + y) * orig->w + bx0, sub.w);
                cl = bin_close3(&sub);
                free(sub.b);
            }
            int nh2 = pass == 0 ? bin_holes(nb, (int)hdr_end, ylo, xhi, yhi, &holes2) : bin_holes(&cl, 0, 0, cl.w - 1, cl.h - 1, &holes2);
            if (pass == 1) {
                for (int i = 0; i < nh2; i++) { holes2[i].x0 += (int)hdr_end; holes2[i].x1 += (int)hdr_end; holes2[i].y0 += ylo; holes2[i].y1 += ylo; }
                free(cl.b);
            }
            holes = realloc(holes, sizeof(Comp) * (nh + nh2 + 1));
            for (int i = 0; i < nh2; i++) {
                int dup = 0;
                for (int j = 0; j < nh; j++) if (abs(holes[j].x0 - holes2[i].x0) < 3 && abs(holes[j].y0 - holes2[i].y0) < 3) dup = 1;
                if (!dup) holes[nh++] = holes2[i];
            }
            free(holes2);
        }
        for (int i = 0; i < nh; i++) {
            Comp *o = &holes[i];
            if (o->area <= 0) continue;
            for (int j = 0; j < nh; j++) {
                Comp *p2 = &holes[j];
                if (j == i || p2->area <= 0) continue;
                int ov = (o->x1 < p2->x1 ? o->x1 : p2->x1) - (o->x0 > p2->x0 ? o->x0 : p2->x0);
                int gapy = p2->y0 > o->y1 ? p2->y0 - o->y1 - 1 : o->y0 - p2->y1 - 1;
                /* only a staff line splits a head's hole in two */
                int upper_y1 = p2->y0 > o->y1 ? o->y1 : p2->y1, lower_y0 = p2->y0 > o->y1 ? p2->y0 : o->y0, on_line = 0;
                for (int L = 0; L < st->nlines; L++) if (st->y[L] > upper_y1 - 1 && st->y[L] < lower_y0 + 1) on_line = 1;
                if (ov > 0 && gapy >= 0 && gapy <= st->t + 2 && on_line) {
                    if (p2->x0 < o->x0) o->x0 = p2->x0; if (p2->x1 > o->x1) o->x1 = p2->x1;
                    if (p2->y0 < o->y0) o->y0 = p2->y0; if (p2->y1 > o->y1) o->y1 = p2->y1;
                    o->area += p2->area + gapy * ov; p2->area = 0;
                }
            }
        }
        for (int i = 0; i < nh; i++) {
            Comp *o = &holes[i];
            if (o->area <= 0) continue;
            int hw2 = o->x1 - o->x0 + 1, hh2 = o->y1 - o->y0 + 1;
            if (dbg() > 2 && o->x0 > 1000 && o->x0 < 1120 && o->y0 > 200) fprintf(stderr, "   raw hole %d,%d %dx%d\n", o->x0, o->y0, hw2, hh2);
            if (hw2 < 0.2 * d || hw2 > 1.2 * d || hh2 < 0.15 * d || hh2 > 0.9 * d) continue;
            int hx = (o->x0 + o->x1) / 2, hy = (o->y0 + o->y1) / 2;
            /* measure the ring in the staff-free image, from the hole centre row */
            if (BIN(orig, hx, hy)) { /* hole centre lies on a staff line: use a row just above */
                hy = o->y0 + hh2 / 4;
            }
            int L = o->x0 - 1, R = o->x1 + 1, T = o->y0 - 1, B = o->y1 + 1;
            while (L > 0 && BIN(orig, L - 1, hy)) L--;
            while (R + 1 < orig->w && BIN(orig, R + 1, hy)) R++;
            while (T > 0 && BIN(nb, hx, T - 1)) T--;
            while (B + 1 < nb->h && BIN(nb, hx, B + 1)) B++;
            if (!BIN(nb, hx, T)) T = o->y0 - 2;
            if (!BIN(nb, hx, B)) B = o->y1 + 2;
            int W = R - L + 1, H = B - T + 1;
            if (dbg() > 1) fprintf(stderr, "  hole at %d,%d %dx%d -> W=%.2f H=%.2f margins l%d r%d t%d b%d ink=%d/%d\n", hx, hy, hw2, hh2, W / d, H / d,
                o->x0 - L, R - o->x1, o->y0 - T, B - o->y1, box_ink(nb, L, T, R, B), W * H - o->area);
            if (W < 0.95 * d || W > 2.3 * d || H < 0.5 * d || H > 1.5 * d) continue;
            if ((o->x0 - L) < 1 || (R - o->x1) < 1) continue;
            if ((o->y0 - T) > 0.38 * d || (B - o->y1) > 0.38 * d) continue;   /* a beam, not a head rim */
            int ink = box_ink(nb, L, T, R, B), tot = W * H, holea = o->area;
            if (ink < 0.4 * (tot - holea)) continue;
            if (nhd == caph) { caph = caph ? caph * 2 : 64; heads = realloc(heads, caph * sizeof(Head)); }
            Head *hd = &heads[nhd++];
            memset(hd, 0, sizeof *hd);
            hd->cx = (L + R) / 2.0; hd->cy = (o->y0 + o->y1) / 2.0; hd->w = W; hd->h = (int)(0.95 * d); hd->hollow = 1;
            hd->label = 0;
            for (int x = L; x <= R && !hd->label; x++) hd->label = labels[(size_t)(T + 1) * nb->w + x];
            for (int x = L; x <= R && !hd->label; x++) hd->label = labels[(size_t)hy * nb->w + x];
        }
        free(holes);
    }
    /* ring-shape fallback for hollow heads (whole notes above all) whose hole is not enclosed:
       at every staff position, test an oval ring with an empty core and empty surroundings,
       ignoring the staff-line rows */
    {
        int nsteps = 0; double steps[32];
        for (int p2 = -6; p2 <= 14 && nsteps < 32; p2++) steps[nsteps++] = bot - p2 * d / 2;
        for (int si = 0; si < nsteps; si++) {
            double cy = steps[si];
            if (cy < ylo + d || cy > yhi - d) continue;
            double best_score = 0; int best_x = -1; double best_a = 0;
            for (int x = (int)hdr_end + (int)d; x <= xhi - (int)d; x += 2) {
                for (int sz = 0; sz < 2; sz++) {
                    double a = sz ? 0.85 * d : 0.62 * d, bb = 0.5 * d;
                    /* ink on both sides of the centre row, white in the middle
                       (first, because it is quick and rules out nearly every place) */
                    int lside = 0, rside = 0, mid = 0, row = (int)cy;
                    for (int k = 0; k < 5; k++) if (fabs(row - st->y[k]) <= st->t / 2.0 + 1) row = (int)(cy - 0.25 * d);
                    for (int xx = (int)(x - a); xx <= (int)(x - 0.55 * a); xx++) lside |= bin_get(orig, xx, row);
                    for (int xx = (int)(x + 0.55 * a); xx <= (int)(x + a); xx++) rside |= bin_get(orig, xx, row);
                    for (int xx = (int)(x - 0.2 * a); xx <= (int)(x + 0.2 * a); xx++) mid += bin_get(orig, xx, row);
                    if (!lside || !rside || mid) continue;
                    int ring = 0, ringn = 0, core = 0, coren = 0, out = 0, outn = 0;
                    for (int yy = (int)(cy - 1.45 * bb); yy <= (int)(cy + 1.45 * bb); yy++) {
                        int online = 0;
                        for (int k = 0; k < 5; k++) if (fabs(yy - st->y[k]) <= st->t / 2.0 + 1) online = 1;
                        if (online) continue;
                        for (int xx = (int)(x - 1.45 * a); xx <= (int)(x + 1.45 * a); xx += 2) {
                            double nx = (xx - x) / a, ny = (yy - cy) / bb, r = sqrt(nx * nx + ny * ny);
                            int v = bin_get(orig, xx, yy);
                            if (r <= 0.35) { core += v; coren++; }
                            else if (r >= 0.72 && r <= 1.0) { ring += v; ringn++; }
                            else if (r >= 1.2 && r <= 1.45) { out += v; outn++; }
                        }
                    }
                    if (!ringn || !coren || !outn) continue;
                    double fr = (double)ring / ringn, fc = (double)core / coren, fo = (double)out / outn;
                    if (fr >= 0.68 && fc <= 0.10 && fo <= 0.14) {
                        double sc2 = fr - fc - fo;
                        if (sc2 > best_score) { best_score = sc2; best_x = x; best_a = a; }
                    }
                }
                /* report each separate ring (end of a run of hits) */
                if (best_x >= 0 && x - best_x > 1.5 * d) {
                    int have = 0;
                    for (int i = 0; i < nhd; i++) if (fabs(heads[i].cx - best_x) < 0.9 * d && fabs(heads[i].cy - cy) < 0.6 * d) have = 1;
                    /* a full-height bar line touching the "ring": a head beside a bar, not a whole note */
                    for (int xx = (int)(best_x - 1.2 * best_a); !have && xx <= (int)(best_x + 1.2 * best_a); xx++) {
                        int t2, b2;
                        if (xx < 0 || xx >= orig->w) continue;
                        if (vrun_len(orig, xx, (int)st->y[2], &t2, &b2) > 0 && t2 <= st->y[0] + 0.3 * d && b2 >= st->y[4] - 0.3 * d) have = 1;
                    }
                    if (!have) {
                        if (nhd == caph) { caph = caph ? caph * 2 : 64; heads = realloc(heads, caph * sizeof(Head)); }
                        Head *hd = &heads[nhd++];
                        memset(hd, 0, sizeof *hd);
                        hd->cx = best_x; hd->cy = cy; hd->w = (int)(2 * best_a); hd->h = (int)d; hd->hollow = 1; hd->ringshape = 1;
                        hd->label = labels[(size_t)(int)cy * nb->w + best_x + (int)(0.8 * best_a)];
                        if (dbg() > 1) fprintf(stderr, "  ring-shape head at %d,%.0f (a=%.2f)\n", best_x, cy, best_a / d);
                    }
                    best_score = 0; best_x = -1;
                }
            }
        }
    }
    /* stem-first fallback for hollow heads whose thin rim touches a staff line (common in
       scans): the inside then leaks into the staff space and is no enclosed hole. Look for
       stems with no head at either end and test that end for a ring-shaped head. */
    {
        int lim_stem = (int)(2.8 * d);
        int seen_x[512], seen_t[512], nseen = 0;
        for (int x = (int)hdr_end; x <= xhi; x++) {
            int y = (int)(top - 3 * d); if (y < ylo) y = ylo;
            int yend = (int)(bot + 3 * d); if (yend > yhi) yend = yhi;
            while (y <= yend) {
                if (!BIN(nb, x, y)) { y++; continue; }
                int t, b2; int len = vrun_len(nb, x, y, &t, &b2);
                y = b2 + 1;
                if (len < lim_stem || len > 5 * d) continue;
                /* thin: a stem, not a bar line part of a wide symbol */
                int wl, wr; hrun_len(nb, x, (t + b2) / 2, &wl, &wr);
                if (wr - wl + 1 > 0.35 * d) continue;
                /* handle each stem once: skip runs next to a stem already tested */
                int seen = 0;
                for (int q = 0; q < nseen; q++) if (abs(seen_x[q] - x) <= 0.5 * d && abs(seen_t[q] - t) < d) seen = 1;
                if (seen) continue;
                if (nseen < 512) { seen_x[nseen] = x; seen_t[nseen] = t; nseen++; }
                for (int end = 0; end < 2; end++) {
                    /* end 0: stem down, head at the top, right of the stem; end 1: stem up, head at the bottom, left */
                    double hx0 = end == 0 ? x + 1 : x - 1.35 * d, hx1 = end == 0 ? x + 1.35 * d : wr - 1;
                    double hy0 = end == 0 ? t - 0.45 * d : b2 - 0.75 * d, hy1 = end == 0 ? t + 0.75 * d : b2 + 0.45 * d;
                    double cx = (hx0 + hx1) / 2, cy = (hy0 + hy1) / 2;
                    int have = 0;
                    for (int i = 0; i < nhd; i++) if (fabs(heads[i].cx - cx) < 0.9 * d && fabs(heads[i].cy - cy) < 0.9 * d) have = 1;
                    if (have) continue;
                    /* ink of the ring, ignoring staff-line rows */
                    int ink = 0, tot = 0;
                    for (int yy = (int)hy0; yy <= (int)hy1; yy++) {
                        int online = 0;
                        for (int k = 0; k < 5; k++) if (fabs(yy - st->y[k]) <= st->t / 2.0 + 1) online = 1;
                        if (online) continue;
                        for (int xx = (int)hx0; xx <= (int)hx1; xx++) { tot++; ink += bin_get(orig, xx, yy); }
                    }
                    if (tot == 0) continue;
                    double fr = (double)ink / tot;
                    if (dbg() > 2) fprintf(stderr, "   stem x=%d %d..%d end %d box ink %.2f\n", x, t, b2, end, fr);
                    if (fr < 0.3 || fr > 0.8) continue;
                    /* a ring: rows through the middle go ink-white-ink */
                    int ringrows = 0;
                    for (int yy = (int)(cy - 0.2 * d); yy <= (int)(cy + 0.2 * d); yy++) {
                        int runs = 0, in = 0;
                        for (int xx = (int)hx0; xx <= (int)hx1; xx++) { int v = bin_get(orig, xx, yy); if (v && !in) runs++; in = v; }
                        if (runs >= 2) ringrows++;
                    }
                    if (ringrows < 2) continue;
                    /* not a flag: a flag keeps going along the stem beyond the head zone */
                    double fy0 = end == 0 ? t + 0.9 * d : b2 - 1.7 * d, fy1 = end == 0 ? t + 1.7 * d : b2 - 0.9 * d;
                    int fl = box_ink(nb, (int)hx0 + 2, (int)fy0, (int)hx1, (int)fy1);
                    if (fl > 0.12 * (hx1 - hx0) * (fy1 - fy0)) continue;
                    if (nhd == caph) { caph = caph ? caph * 2 : 64; heads = realloc(heads, caph * sizeof(Head)); }
                    Head *hd = &heads[nhd++];
                    memset(hd, 0, sizeof *hd);
                    hd->cx = cx; hd->cy = cy; hd->w = (int)(1.3 * d); hd->h = (int)(0.95 * d); hd->hollow = 1;
                    hd->label = labels[(size_t)((t + b2) / 2) * nb->w + x];
                    if (dbg() > 1) fprintf(stderr, "  ring head at stem end %.0f,%.0f (ink %.2f)\n", cx, cy, fr);
                }
            }
        }
    }
    qsort(heads, nhd, sizeof(Head), head_cmp);
    /* the same hollow head can be found in both images */
    {
        int k2 = 0;
        for (int i = 0; i < nhd; i++) {
            int dup = 0;
            for (int j = 0; j < k2; j++) if (fabs(heads[j].cx - heads[i].cx) < 0.5 * d && fabs(heads[j].cy - heads[i].cy) < 0.4 * d) dup = 1;
            if (!dup) heads[k2++] = heads[i];
        }
        nhd = k2;
    }
    /* a head outside the staff needs ledger lines (in the original image); this removes
       letters of titles and lyrics that look like noteheads */
    {
        int k2 = 0;
        for (int i = 0; i < nhd; i++) {
            Head *hd = &heads[i];
            int step = (int)lround((bot - hd->cy) / (d / 2));
            int ok = 1;
            if (step >= 10 || step <= -2) {
                double ly = step >= 10 ? top - d : bot + d;
                int found = 0;
                for (int y = (int)(ly - st->t - 2); y <= (int)(ly + st->t + 2) && !found; y++) {
                    int l, r;
                    if (hrun_len(orig, (int)hd->cx, y, &l, &r) >= 1.2 * d && l < hd->cx - 0.5 * d && r > hd->cx + 0.5 * d
                        && r - l < 3.2 * d && vrun_len(orig, l + 1, y, NULL, NULL) <= 2 * st->t + 2) found = 1;   /* thin and short: not a beam */
                }
                ok = found;
            }
            if (ok) heads[k2++] = *hd;
            else if (dbg() > 1) fprintf(stderr, "  no ledger for head at %.0f,%.0f\n", hd->cx, hd->cy);
        }
        nhd = k2;
    }

    /* ---- stems, beams, flags, pitch positions */
    for (int i = 0; i < nhd; i++) {
        Head *hd = &heads[i];
        hd->step = (int)lround((bot - hd->cy) / (d / 2));
        int best_up = 0, bx_up = 0, tip_up = 0, best_dn = 0, bx_dn = 0, tip_dn = 0;
        for (int x = (int)(hd->cx + 0.2 * hd->w); x <= (int)(hd->cx + 0.75 * hd->w); x++) {
            int t, b2; vrun_len(nb, x, (int)(hd->cy - 0.35 * d), &t, &b2);
            int len = (int)(hd->cy - t);
            if (bin_get(nb, x, (int)(hd->cy - 0.35 * d)) && len > best_up) { best_up = len; bx_up = x; tip_up = t; }
        }
        for (int x = (int)(hd->cx - 0.75 * hd->w); x <= (int)(hd->cx - 0.2 * hd->w); x++) {
            int t, b2; vrun_len(nb, x, (int)(hd->cy + 0.35 * d), &t, &b2);
            int len = (int)(b2 - hd->cy);
            if (bin_get(nb, x, (int)(hd->cy + 0.35 * d)) && len > best_dn) { best_dn = len; bx_dn = x; tip_dn = b2; }
        }
        /* a stem is a thin straight line: the zigzag of a quarter rest is wide and wanders */
        for (int dir = 1; dir >= -1; dir -= 2) {
            int len = dir == 1 ? best_up : best_dn, sx = dir == 1 ? bx_up : bx_dn;
            if (len < 2.2 * d) continue;
            int wide = 0, n = 0;
            static const double FR[4] = {0.3, 0.42, 0.54, 0.66};   /* the middle: clear of head, beams and flags */
            for (int k = 0; k < 4; k++) {
                double off = 0.6 * d + FR[k] * (len - 0.6 * d);
                int y = (int)(dir == 1 ? hd->cy - off : hd->cy + off);
                if (!bin_get(nb, sx, y)) continue;
                int l, r; hrun_len(nb, sx, y, &l, &r);
                n++; if (r - l + 1 > 0.42 * d) wide++;
            }
            if (n >= 3 && wide >= 3) {
                if (dbg() > 1) fprintf(stderr, "  not a stem (wide, wandering) at head %.0f,%.0f\n", hd->cx, hd->cy);
                if (dir == 1) best_up = 0; else best_dn = 0;
            }
        }
        if (best_up >= 2.2 * d && best_up >= best_dn) { hd->stem = 1; hd->stem_x = bx_up; hd->stem_tip = tip_up; }
        else if (best_dn >= 2.2 * d) { hd->stem = -1; hd->stem_x = bx_dn; hd->stem_tip = tip_dn; }
        if (hd->stem && !hd->hollow) {
            int maxc = 0;
            for (int side = -1; side <= 1; side += 2) {
                int x = hd->stem_x + side * (int)(0.6 * d);
                int y0 = hd->stem == 1 ? hd->stem_tip - (int)(0.2 * d) : hd->stem_tip - (int)(2.6 * d);
                int y1 = hd->stem == 1 ? hd->stem_tip + (int)(2.6 * d) : hd->stem_tip + (int)(0.2 * d);
                /* do not look into the head itself */
                if (hd->stem == 1 && y1 > hd->cy - 0.7 * d) y1 = (int)(hd->cy - 0.7 * d);
                if (hd->stem == -1 && y0 < hd->cy + 0.7 * d) y0 = (int)(hd->cy + 0.7 * d);
                int cnt = 0, in = 0, runlen = 0, gap = 0;
                for (int y = y0; y <= y1 + 1; y++) {
                    int v = y <= y1 && (bin_get(nb, x, y) || bin_get(nb, x + 1, y) || bin_get(nb, x - 1, y));
                    if (v) { if (!in && gap > 0.08 * d) runlen = 0; in = 1; runlen++; gap = 0; }
                    else {
                        if (in && gap == 0 && runlen >= (int)(0.3 * d) + 1) cnt++;   /* a beam: thicker than a slur */
                        in = 0; gap++;
                    }
                }
                if (cnt > maxc) maxc = cnt;
                if (dbg() > 2) fprintf(stderr, "   beams head %.0f side %d x=%d y %d..%d -> %d\n", hd->cx, side, x, y0, y1, cnt);
            }
            hd->beams = maxc > 4 ? 4 : maxc;
        }
    }
    /* a whole note (hollow, no stem) has a wide oval head with a wide hole; the blob of an
       eighth rest in some fonts also encloses a small hole, so narrow stemless rings are dropped */
    {
        int k2 = 0;
        for (int i = 0; i < nhd; i++) {
            /* a "hollow head" inside the staff whose stem runs from the top line to the bottom
               line is the space between a bar line and a slur or tie, not a note */
            if (heads[i].hollow && heads[i].stem && heads[i].cy > top + 0.4 * d && heads[i].cy < bot - 0.4 * d) {
                int t2, b2;
                if (vrun_len(nb, heads[i].stem_x, (int)st->y[2], &t2, &b2) > 0 && t2 <= top + 0.2 * d && b2 >= bot - 0.2 * d) {
                    if (dbg() > 1) fprintf(stderr, "  hollow head on a bar line dropped at %.0f,%.0f\n", heads[i].cx, heads[i].cy);
                    continue;
                }
            }
            /* where a beam meets the top of a stem, the joint is a solid blob that passes for a
               head; a real note is never at the far end of another note's stem */
            {
                int at_tip = 0;
                for (int j = 0; j < nhd && !at_tip; j++) {
                    if (j == i || !heads[j].stem) continue;
                    if (dbg() > 2 && fabs(heads[j].cx - heads[i].cx) < 2 * d) fprintf(stderr, "   tip? head %.0f,%.0f vs %.0f,%.0f stem_x %d tip %d\n", heads[i].cx, heads[i].cy, heads[j].cx, heads[j].cy, heads[j].stem_x, heads[j].stem_tip);
                    /* how far from the tip, back along the stem towards its head */
                    double back = heads[j].stem == 1 ? heads[i].cy - heads[j].stem_tip : heads[j].stem_tip - heads[i].cy;
                    if (fabs(heads[j].stem_x - heads[i].cx) < 0.7 * d && back > -0.7 * d && back < 1.2 * d
                        && fabs(heads[i].cy - heads[j].cy) > 1.5 * d) at_tip = 1;
                }
                if (at_tip) {
                    /* ... and the beam runs on sideways from it (a head is only a head wide) */
                    int longest = 0;
                    for (int dy = -(int)(0.25 * d); dy <= (int)(0.25 * d); dy++) {
                        int l, r, y = (int)heads[i].cy + dy;
                        if (!bin_get(nb, (int)heads[i].cx, y)) continue;
                        hrun_len(nb, (int)heads[i].cx, y, &l, &r);
                        if (r - l + 1 > longest) longest = r - l + 1;
                    }
                    if (longest < 1.8 * d && !heads[i].hollow) at_tip = 0;   /* an open "head" there is a ring of slur and fingering */
                }
                if (at_tip) {
                    if (dbg() > 1) fprintf(stderr, "  head at the tip of another stem dropped at %.0f,%.0f\n", heads[i].cx, heads[i].cy);
                    continue;
                }
            }
            /* a whole note (open, no stem) is never in a chord with a stemmed note: an "open head"
               right above or below a stemmed one is a ring of slur and fingering, not a note */
            if (heads[i].hollow && !heads[i].stem) {
                int beside_stemmed = 0;
                for (int j = 0; j < nhd; j++)
                    if (j != i && heads[j].stem && fabs(heads[j].cx - heads[i].cx) < 0.6 * d && fabs(heads[j].cy - heads[i].cy) > 0.7 * d) beside_stemmed = 1;
                if (beside_stemmed) {
                    if (dbg() > 1) fprintf(stderr, "  stemless open head over a stemmed note dropped at %.0f,%.0f\n", heads[i].cx, heads[i].cy);
                    continue;
                }
            }
            int keep_ring = 0;
            if (heads[i].ringshape && heads[i].w >= 1.1 * d) {
                /* a whole note has no long vertical stroke beside it (the curl of a flag on a
                   stem encloses a ring too) */
                keep_ring = 1;
                for (int x = (int)(heads[i].cx - 0.75 * heads[i].w); x <= (int)(heads[i].cx + 0.75 * heads[i].w) && keep_ring; x++)
                    for (int y = (int)(heads[i].cy - 0.4 * d); y <= (int)(heads[i].cy + 0.4 * d); y += 2) {
                        int t2, b2;
                        if (bin_get(nb, x, y) && vrun_len(nb, x, y, &t2, &b2) >= 1.8 * d) { keep_ring = 0; break; }
                    }
            }
            if (heads[i].hollow && !heads[i].stem && heads[i].w < 1.4 * d && !keep_ring) {
                if (dbg() > 1) fprintf(stderr, "  narrow stemless ring dropped at %.0f,%.0f (w=%.2f)\n", heads[i].cx, heads[i].cy, heads[i].w / d);
                continue;
            }
            heads[k2++] = heads[i];
        }
        nhd = k2;
    }
    /* a filled notehead always has a stem: a stemless "head" is the thick middle of a
       quarter rest or of a clef, so it is dropped (it can then be read as a rest) */
    {
        int k2 = 0;
        for (int i = 0; i < nhd; i++) {
            if (!heads[i].hollow && !heads[i].stem) {
                int shared = 0;   /* a chord note can share its stem with a neighbour */
                for (int j = 0; j < nhd; j++)
                    if (j != i && heads[j].stem && fabs(heads[j].cx - heads[i].cx) < 1.3 * d && fabs(heads[j].cy - heads[i].cy) < 1.6 * d) shared = 1;
                if (!shared) { if (dbg() > 1) fprintf(stderr, "  stemless filled head dropped at %.0f,%.0f\n", heads[i].cx, heads[i].cy); continue; }
            }
            heads[k2++] = heads[i];
        }
        nhd = k2;
    }
    /* ---- bar lines (before dots: repeat dots must not become augmentation dots) */
    double barx[256], barl[256], barr[256]; int barrep[256]; int nbar = 0, finalbar = 0;
    for (int k = 0; k < nm; k++) {
        const Comp *q = &c[mine[k]];
        if (taken[mine[k]] || q->x0 < hdr_end) continue;
        int w = q->x1 - q->x0 + 1;
        if (q->y0 > top + 0.35 * d || q->y1 < bot - 0.35 * d) continue;
        if (dbg() > 2 && w > 0.5 * d) fprintf(stderr, "   bar candidate %d,%d %dx%d area %d\n", q->x0, q->y0, w, q->y1 - q->y0 + 1, q->area);
        int bx0 = q->x0, bx1 = q->x1;
        if (w > 0.9 * d || q->area < 0.55 * w * (q->y1 - q->y0 + 1)) {
            /* a thick bar with curved "wings" at its ends: accept it if it holds full-height
               vertical strokes, and keep only those columns */
            if (w > 1.8 * d) continue;
            int c0 = -1, c1 = -1;
            for (int x = q->x0; x <= q->x1; x++) {
                int t2, b2; int len = vrun_len(nb, x, (int)st->y[2], &t2, &b2);
                if (len > 0 && t2 <= top + 0.3 * d && b2 >= bot - 0.3 * d) { if (c0 < 0) c0 = x; c1 = x; }
            }
            if (c0 < 0 || c1 - c0 + 1 > 1.4 * d) continue;   /* a thick and a thin line side by side */
            /* the wings are at the two ends only: no ink beside the stroke in the middle */
            int side_ink = 0;   /* this component's own pixels only (repeat dots nearby are separate) */
            for (int y = (int)(top + d); y <= (int)(bot - d); y++)
                for (int x = q->x0; x <= q->x1; x++)
                    if ((x < c0 - 1 || x > c1 + 1) && BIN(nb, x, y) && labels[(size_t)y * nb->w + x] == q->id) side_ink++;
            if (side_ink > 0.05 * d * d) continue;
            bx0 = c0; bx1 = c1; w = c1 - c0 + 1;
        }
        int has_head = 0; double hx0 = 1e9, hx1 = -1e9;
        for (int i = 0; i < nhd; i++) if (heads[i].label == q->id) {
            has_head++;
            if (heads[i].cx < hx0) hx0 = heads[i].cx;
            if (heads[i].cx > hx1) hx1 = heads[i].cx;
        }
        /* three or more "heads" stacked on one full-height thick stroke are the bar line itself */
        if (has_head && !(has_head >= 3 && hx1 - hx0 < 0.5 * d && (bx1 - bx0) >= 0.3 * d && hx0 >= bx0 - 0.3 * d && hx1 <= bx1 + 0.3 * d)) continue;
        taken[mine[k]] = 1;
        double x = (bx0 + bx1) / 2.0;
        if (nbar && x - barx[nbar - 1] < 1.5 * d) {
            barx[nbar - 1] = x; if (bx0 < barl[nbar - 1]) barl[nbar - 1] = bx0; if (bx1 > barr[nbar - 1]) barr[nbar - 1] = bx1;
            if (w > 0.35 * d) finalbar = 1;
            continue;
        }
        if (nbar < 256) { barx[nbar] = x; barl[nbar] = bx0; barr[nbar] = bx1; barrep[nbar] = 0; nbar++; }
        if (w > 0.35 * d) finalbar = 1;
    }
    /* bar lines touched by a slur or a tie are not shapes of their own: find them as straight
       vertical runs from the top line to the bottom line with no note head beside them */
    {
        int run0 = -1;
        for (int x = (int)(hdr_end + d); x <= xhi + 1; x++) {
            int ok = 0;
            if (x <= xhi) {
                int t2, b2;
                /* (a bar may run on down to the staff below, in a piano system) */
                /* the staff exactly, or on through the staff above/below (a stem that crosses the
                   whole staff stops soon after it) */
                if (vrun_len(nb, x, (int)st->y[2], &t2, &b2) > 0 && t2 <= top + 0.2 * d && b2 >= bot - 0.2 * d) {
                    int top_ok = t2 >= top - 0.6 * d || t2 <= top - 3 * d;
                    int bot_ok = b2 <= bot + 0.6 * d || b2 >= bot + 3 * d;
                    ok = top_ok && bot_ok;
                    /* a stem ends in a note head: rows near either end with a head's worth of ink
                       beside the line (a head broken by line removal counts too) */
                    for (int e = 0; e < 2 && ok; e++) {
                        int wide = 0;
                        for (int k = 0; k <= (int)(0.6 * d); k++) {
                            int y = e ? b2 - k : t2 + k, ink = 0;
                            if (y < 0 || y >= nb->h) continue;
                            for (int xx = x - (int)(1.0 * d); xx <= x + (int)(1.0 * d); xx++)
                                if (abs(xx - x) > 3 && bin_get(nb, xx, y)) ink++;
                            if (ink >= 0.55 * d) wide++;
                        }
                        if (dbg() > 2) fprintf(stderr, "   bar run x=%d t2=%d b2=%d end %d wide %d\n", x, t2, b2, e, wide);
                        if (wide >= 0.25 * d) ok = 0;
                    }
                }
            }
            if (ok && run0 < 0) run0 = x;
            if (!ok && run0 >= 0) {
                int x0b = run0, x1b = x - 1; run0 = -1;
                if (x1b - x0b + 1 > 0.45 * d) continue;
                double bx = (x0b + x1b) / 2.0;
                int near = 0;
                for (int q = 0; q < nbar; q++) if (fabs(barx[q] - bx) < 1.0 * d) near = 1;
                for (int q = 0; q < nhd && !near; q++) if (fabs(heads[q].cx - bx) < 1.1 * d) near = 1;
                if (near || nbar >= 256) continue;
                if (dbg() > 1) fprintf(stderr, "  bar line found as a vertical run at x %.0f\n", bx);
                int at = nbar;
                while (at > 0 && barx[at - 1] > bx) { barx[at] = barx[at - 1]; barl[at] = barl[at - 1]; barr[at] = barr[at - 1]; barrep[at] = barrep[at - 1]; at--; }
                barx[at] = bx; barl[at] = x0b; barr[at] = x1b; barrep[at] = 0; nbar++;
            }
        }
    }
    /* repeat signs: two dots in the middle spaces just left (end of repeat) or right (start) of a bar line */
    int line_start_repeat = 0;
    {
        double ys[2] = {(st->y[1] + st->y[2]) / 2, (st->y[2] + st->y[3]) / 2};
        for (int side = 0; side < 3; side++) {            /* 0 left of bars, 1 right of bars, 2 at the line start before the clef */
            for (int bi2 = 0; bi2 < (side == 2 ? 1 : nbar); bi2++) {
                double xa = side == 0 ? barl[bi2] - 1.3 * d : side == 1 ? barr[bi2] + 0.05 * d : st->x0 - d;
                double xb = side == 0 ? barl[bi2] - 0.05 * d : side == 1 ? barr[bi2] + 1.3 * d : clef_x0;
                int found[2] = {-1, -1};
                for (int k = 0; k < nm; k++) {
                    const Comp *q = &c[mine[k]];
                    if (taken[mine[k]]) continue;
                    int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
                    if (w < 0.2 * d || w > 0.9 * d || h < 0.2 * d || h > 0.95 * d || q->area < 0.45 * w * h) continue;
                    double qx = (q->x0 + q->x1) / 2.0, qy = (q->y0 + q->y1) / 2.0;
                    if (qx < xa || qx > xb) continue;
                    for (int z = 0; z < 2; z++) if (fabs(qy - ys[z]) < 0.4 * d) found[z] = k;
                }
                /* dots touching the bar line are part of its component: look at the pixels */
                for (int z = 0; z < 2; z++) {
                    if (found[z] >= 0) continue;
                    for (int x = (int)xa; x <= (int)xb && found[z] < 0; x++) {
                        int y = (int)ys[z];
                        if (!bin_get(nb, x, y)) continue;
                        int l, r, t2, b2;
                        hrun_len(nb, x, y, &l, &r);
                        /* a dot touching the bar line: measure it only beside the bar */
                        if (l < (int)xa) l = (int)xa; if (r > (int)xb) r = (int)xb;
                        int hl = r - l + 1, vl = vrun_len(nb, (l + r) / 2, y, &t2, &b2);
                        if (hl >= 0.2 * d && hl <= 0.9 * d && vl >= 0.2 * d && vl <= 1.0 * d) found[z] = 0;
                        x = r;
                    }
                }
                if (dbg() > 1 && (found[0] >= 0 || found[1] >= 0)) fprintf(stderr, "  repeat dots side %d bar %d: %d %d\n", side, bi2, found[0] >= 0, found[1] >= 0);
                if (found[0] >= 0 && found[1] >= 0) {
                    if (found[0] > 0) taken[mine[found[0]]] = 1;
                    if (found[1] > 0) taken[mine[found[1]]] = 1;
                    if (side == 2) line_start_repeat = 1;
                    else barrep[bi2] |= side == 0 ? 2 : 1;
                }
            }
        }
    }
    /* ---- dots, accidentals in front of heads */
    for (int k = 0; k < nm; k++) {
        const Comp *q = &c[mine[k]];
        if (taken[mine[k]]) continue;
        int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        double qx = (q->x0 + q->x1) / 2.0, qy = (q->y0 + q->y1) / 2.0;
        if (w >= 0.1 * d && w <= 0.75 * d && h >= 0.2 * d && h <= 0.75 * d && q->area >= 0.5 * w * h) {
            /* augmentation dot: right of a head (skip staccato dots above/below); a dot cut
               in two by line removal is counted once */
            for (int i = nhd - 1; i >= 0; i--) {
                Head *hd = &heads[i];
                if (qx > hd->cx + 0.5 * hd->w && qx < hd->cx + 0.5 * hd->w + 1.6 * d + (hd->stem == 1 && hd->beams ? 0.6 * d : 0) && fabs(qy - hd->cy) < 0.8 * d) {
                    if (hd->dots && fabs(qx - hd->dotx) < 0.35 * d) { taken[mine[k]] = 1; break; }
                    hd->dotx = (int)qx;
                    if (hd->dots < 2) hd->dots++;
                    taken[mine[k]] = 1;
                    break;
                }
            }
            continue;
        }
        int a = classify_accidental(nb, q->x0, q->y0, q->x1, q->y1, d);
        if (a) {
            for (int i = 0; i < nhd; i++) {
                Head *hd = &heads[i];
                double gapx = (hd->cx - hd->w / 2.0) - q->x1;
                if (gapx < -0.2 * d || gapx > 1.2 * d) continue;
                double ref = (a == -1) ? q->y1 - 0.55 * d : qy;   /* flats: the belly sits on the note */
                if (fabs(ref - hd->cy) < 0.45 * d) { hd->acc = a; taken[mine[k]] = 1; break; }
            }
        }
    }
    /* ---- rests */
    typedef struct { double x; int dur; int whole; SrcBox box; } Rest;
    Rest rests[256]; int nrest = 0;
    for (int k = 0; k < nm; k++) {
        const Comp *q = &c[mine[k]];
        if (taken[mine[k]] || q->x0 < hdr_end) continue;
        int has_head = 0;
        for (int i = 0; i < nhd; i++) {
            if (heads[i].label == q->id) { has_head = 1; break; }
            if (heads[i].cx >= q->x0 && heads[i].cx <= q->x1 && heads[i].cy >= q->y0 && heads[i].cy <= q->y1) { has_head = 1; break; }
        }
        if (has_head) continue;
        double w = (q->x1 - q->x0 + 1) / d, h = (q->y1 - q->y0 + 1) / d;
        double fill = (double)q->area / ((q->x1 - q->x0 + 1) * (q->y1 - q->y0 + 1));
        double cy = (q->y0 + q->y1) / 2.0;
        if (cy < top - 1.0 * d || cy > bot + 1.0 * d) continue;
        int dur = 0, whole = 0;
        if (w >= 0.8 && w <= 1.6 && h >= 0.3 && h <= 0.75 && fill > 0.75) {
            if (fabs(q->y0 - st->y[1]) < 0.35 * d) { dur = TPQ * 4; whole = 1; }
            else if (fabs(q->y1 - st->y[2]) < 0.35 * d) dur = TPQ * 2;
            else {
                /* elsewhere only inside the staff and clear of stems: a short piece of a second
                   beam between two stems is the same small block */
                int stem_by = 0;
                for (int e = 0; e < 2; e++) {
                    int x = e ? q->x1 + 2 : q->x0 - 2, t2, b2;
                    for (int dx = -2; dx <= 2 && !stem_by; dx++)
                        if (bin_get(nb, x + dx, (int)cy) && vrun_len(nb, x + dx, (int)cy, &t2, &b2) >= 1.5 * d) stem_by = 1;
                    if (!stem_by) for (int dx = -3; dx <= 3 && !stem_by; dx++) {
                        /* a stem may end at the block: look just above and below its edge */
                        for (int yy = q->y0 - 3; yy <= q->y1 + 3 && !stem_by; yy += 3)
                            if (bin_get(nb, x + dx, yy) && vrun_len(nb, x + dx, yy, &t2, &b2) >= 1.5 * d) stem_by = 1;
                    }
                }
                if (cy > top && cy < bot && !stem_by) { dur = TPQ * 4; whole = 1; }
            }
        } else if (h >= 2.2 && h <= 3.4 && w >= 0.6 && w <= 1.6) {
            /* quarter rest is a narrow zig-zag; a sixteenth rest has two blobs on the left */
            /* the flags on the left: the most separate runs in any column of the left part */
            int blobs = 0;
            for (int xs = q->x0 + (int)(0.1 * (q->x1 - q->x0)); xs <= q->x0 + (int)(0.45 * (q->x1 - q->x0)); xs++) {
                int b2 = 0, in = 0;
                for (int y = q->y0; y <= q->y1; y++) { int v = BIN(nb, xs, y); if (v && !in) b2++; in = v; }
                if (b2 > blobs) blobs = b2;
            }
            dur = (w > 1.15 && blobs >= 2) ? TPQ / 4 : TPQ;
            /* some fonts draw a tall eighth rest whose blob encloses a small hole near the
               top; a quarter rest is a solid zig-zag without one */
            if (dur == TPQ) {
                Comp *hl; int nh = bin_holes(orig, q->x0, q->y0, q->x1, q->y0 + (q->y1 - q->y0) / 2, &hl);
                int holes = 0;
                for (int k = 0; k < nh; k++) if (hl[k].area >= 3) holes++;
                free(hl);
                if (holes) dur = blobs >= 2 && w > 1.15 ? TPQ / 4 : TPQ / 2;
            }
        } else if (h >= 1.4 && h < 2.2 && w >= 0.6 && w <= 1.4) dur = TPQ / 2;
        else if (h > 3.4 && h <= 4.6 && w >= 0.9 && w <= 1.9) dur = TPQ / 8;
        if (!dur) {
            if (dbg() > 1) fprintf(stderr, "  unclassified comp x=%d y=%d w=%.2f h=%.2f fill=%.2f\n", q->x0, q->y0, w, h, fill);
            continue;
        }
        taken[mine[k]] = 1;
        if (dbg() > 1) fprintf(stderr, "  rest %d ticks at %d,%d w=%.2f h=%.2f fill=%.2f\n", dur, q->x0, q->y0, w, h, fill);
        if (nrest < 256) {
            Rest *r = &rests[nrest++];
            r->x = (q->x0 + q->x1) / 2.0; r->dur = dur; r->whole = whole;
            r->box.page = page; r->box.x = q->x0; r->box.y = q->y0; r->box.w = q->x1 - q->x0 + 1; r->box.h = q->y1 - q->y0 + 1;
        }
    }
    /* dots after rests */
    for (int k = 0; k < nm; k++) {
        const Comp *q = &c[mine[k]];
        if (taken[mine[k]]) continue;
        int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        if (!(w >= 0.2 * d && w <= 0.75 * d && h >= 0.2 * d && h <= 0.75 * d)) continue;
        double qx = (q->x0 + q->x1) / 2.0;
        for (int i = 0; i < nrest; i++)
            if (!rests[i].whole && qx > rests[i].x && qx - rests[i].x < 1.8 * d) { rests[i].dur = rests[i].dur * 3 / 2; taken[mine[k]] = 1; break; }
    }
    /* ---- ties: thin arcs between heads */
    typedef struct { int x0, x1; double y; } Arc;
    Arc arcs[256]; int narc = 0;
    for (int k = 0; k < nm; k++) {
        const Comp *q = &c[mine[k]];
        if (taken[mine[k]]) continue;
        double w = (q->x1 - q->x0 + 1) / d, h = (q->y1 - q->y0 + 1) / d;
        if (w < 1.0 || h > 1.2 || h < 0.1) continue;
        int has_head = 0;
        for (int i = 0; i < nhd; i++) if (heads[i].label == q->id) { has_head = 1; break; }
        if (has_head) continue;
        double fill = (double)q->area / ((q->x1 - q->x0 + 1) * (q->y1 - q->y0 + 1));
        if (fill > 0.6) continue;
        if (narc < 256) { arcs[narc].x0 = q->x0; arcs[narc].x1 = q->x1; arcs[narc].y = (q->y0 + q->y1) / 2.0; narc++; }
    }

    /* ---- assemble events: heads sharing a stem (or x position) form a chord */
    int base_letter, base_oct;   /* pitch of the bottom line */
    if (clef == 0) { base_letter = 2; base_oct = 4; }        /* E4 */
    else if (clef == 1) { base_letter = 4; base_oct = 2; }   /* G2 */
    else { base_letter = 3; base_oct = 3; }                  /* F3 (alto) */
    int alter_set[7][10] = {{0}}, alter_val[7][10];
    int bi = 0;
    /* the music of this line starts after the clef/key: a start marker anchors the timeline there
       (a bar line before any note opens no measure) */
    {
        /* bar lines before the first note or rest (a start repeat after the key signature) are
           the line start itself: they open no empty measure, here or in staves that copy them */
        /* a thick bar line (with its repeat wings) can look like a column of stacked heads */
        int kept = 0;
        for (int k = 0; k < nhd; k++) {
            int inside = 0;
            for (int q = 0; q < nbar; q++)
                if (heads[k].cx >= barl[q] - 0.15 * d && heads[k].cx <= barr[q] + 0.15 * d && barr[q] - barl[q] >= 0.3 * d) inside = 1;
            if (inside) { if (dbg() > 1) fprintf(stderr, "  head inside a bar line dropped at %.0f\n", heads[k].cx); continue; }
            heads[kept++] = heads[k];
        }
        nhd = kept;
        /* nothing inside a time signature or a clef is a note or a rest */
        kept = 0;
        for (int k = 0; k < nhd; k++) {
            int in = 0;
            for (int q = 0; q < nmeter; q++) if (heads[k].cx > meters[q].x0 - 0.3 * d && heads[k].cx < meters[q].x1 + 0.3 * d && heads[k].cy > meters[q].y0 - 0.3 * d && heads[k].cy < meters[q].y1 + 0.3 * d) in = 1;
            for (int q = 0; q < nclef; q++) if (heads[k].cx > clefs[q].x0 - 0.2 * d && heads[k].cx < clefs[q].x1 + 0.2 * d && heads[k].cy > clefs[q].y0 && heads[k].cy < clefs[q].y1) in = 1;
            if (!in) heads[kept++] = heads[k];
        }
        nhd = kept;
        kept = 0;
        for (int k = 0; k < nrest; k++) {
            int in = 0;
            for (int q = 0; q < nmeter; q++) if (rests[k].x > meters[q].x0 - 0.3 * d && rests[k].x < meters[q].x1 + 0.3 * d) in = 1;
            for (int q = 0; q < nclef; q++) if (rests[k].x > clefs[q].x0 - 0.2 * d && rests[k].x < clefs[q].x1 + 0.2 * d) in = 1;
            if (!in) rests[kept++] = rests[k];
        }
        nrest = kept;
        double first = 1e9;
        if (nhd > 0) first = heads[0].cx;
        for (int k = 0; k < nhd; k++) if (heads[k].cx < first) first = heads[k].cx;
        if (nrest > 0 && rests[0].x < first) first = rests[0].x;
        int drop = 0;
        while (drop < nbar && barx[drop] < first && barx[drop] < hdr_end + 4 * d) {
            if (barrep[drop] & 1) line_start_repeat = 1;
            drop++;
        }
        if (drop) {
            for (int k = drop; k < nbar; k++) { barx[k - drop] = barx[k]; barl[k - drop] = barl[k]; barr[k - drop] = barr[k]; barrep[k - drop] = barrep[k]; }
            nbar -= drop;
            if (finalbar && nbar == 0) finalbar = 0;
        }
    }
    /* a time signature takes effect after the bar line before it (or at the start of the line) */
    int barmeter[256] = {0}, line_meter = 0;
    for (int q = 0; q < nmeter; q++) {
        int code = meters[q].num * 16 + meters[q].den, at = -1;
        for (int k = 0; k < nbar; k++) if (barx[k] < meters[q].x0 && meters[q].x0 - barx[k] < 4 * d) at = k;
        if (at >= 0) barmeter[at] = code; else line_meter = code;
    }
    { Ev e0 = {0}; e0.x = hdr_end; e0.barline = 1; e0.repeat = line_start_repeat ? 1 : 0; e0.meter = line_meter; evlist_add(out, e0); }
    /* merge rests and head groups in x order */
    int ri = 0;
    for (int i = 0; i <= nhd; i++) {
        /* emit rests and bar lines before head i */
        double hx = i < nhd ? heads[i].cx : 1e9;
        for (;;) {
            double nx_rest = ri < nrest ? rests[ri].x : 1e9;
            double nx_bar = bi < nbar ? barx[bi] : 1e9;
            if (nx_rest < hx && nx_rest <= nx_bar) {
                Ev e = {0};
                e.x = rests[ri].x; e.is_rest = 1; e.dur = rests[ri].dur; e.whole_rest = rests[ri].whole; e.box = rests[ri].box;
                evlist_add(out, e); ri++;
            } else if (nx_bar < hx && nx_bar < nx_rest) {
                Ev e = {0}; e.x = barx[bi]; e.barline = 1; e.final_bar = (bi == nbar - 1 && finalbar); e.repeat = barrep[bi]; e.meter = barmeter[bi];
                evlist_add(out, e); bi++;
                memset(alter_set, 0, sizeof alter_set);
            } else break;
        }
        if (i == nhd) break;
        Head *hd = &heads[i];
        if (hd->used) continue;
        /* group */
        int grp[SC_MAXPITCH], ng = 0;
        grp[ng++] = i; hd->used = 1;
        for (int j = i + 1; j < nhd && ng < SC_MAXPITCH; j++) {
            Head *o = &heads[j];
            if (o->used) continue;
            if (o->cx - hd->cx > 1.6 * d) break;
            int same = 0;
            if (hd->stem && o->stem && abs(o->stem_x - hd->stem_x) <= 0.3 * d + 1) same = 1;
            if (!hd->stem && !o->stem && fabs(o->cx - hd->cx) < 0.5 * d) same = 1;
            if (hd->stem && !o->stem && fabs(o->cx - hd->cx) < 1.3 * d && o->hollow == hd->hollow && abs(o->step - hd->step) <= 8) same = 1;
            if (same) { grp[ng++] = j; o->used = 1; }
        }
        Ev e = {0};
        e.x = hd->cx;
        int hollow = 0, stem = 0, beams = 0, dots = 0;
        double minx = 1e9, maxx = -1e9, miny = 1e9, maxy = -1e9;
        for (int g = 0; g < ng; g++) {
            Head *h2 = &heads[grp[g]];
            if (h2->hollow) hollow = 1;
            if (h2->stem) stem = 1;
            if (h2->beams > beams) beams = h2->beams;
            if (h2->dots > dots) dots = h2->dots;
            int pos = h2->step;
            int bl = base_letter, bo = base_oct;
            {
                /* a clef change earlier in the line decides the pitches after it */
                int cl = -1; double cx0 = -1;
                for (int q = 0; q < nclef; q++) if (clefs[q].x1 < h2->cx && clefs[q].x0 > cx0) { cl = clefs[q].clef; cx0 = clefs[q].x0; }
                if (cl == 0) { bl = 2; bo = 4; } else if (cl == 1) { bl = 4; bo = 2; }
            }
            int dia = bo * 7 + bl + pos;
            int letter = ((dia % 7) + 7) % 7, oct = (dia - letter) / 7;
            int okey = oct < 0 ? 0 : oct > 9 ? 9 : oct;
            int alt;
            if (h2->acc) { alt = h2->acc == 2 ? 0 : h2->acc; alter_set[letter][okey] = 1; alter_val[letter][okey] = alt; }
            else if (alter_set[letter][okey]) alt = alter_val[letter][okey];
            else alt = keysig_alter(fifths, letter);
            int p = 12 * (oct + 1) + STEP_PC[letter] + alt + octave_shift;
            for (int q = 0; q < nott; q++) if (h2->cx >= ott[q].x0 && h2->cx <= ott[q].x1) p += ott[q].shift;
            if (e.npitch < SC_MAXPITCH) { e.step[e.npitch] = pos; e.pitch[e.npitch++] = p; }
            if (h2->cx - h2->w / 2.0 < minx) minx = h2->cx - h2->w / 2.0;
            if (h2->cx + h2->w / 2.0 > maxx) maxx = h2->cx + h2->w / 2.0;
            if (h2->cy - h2->h / 2.0 < miny) miny = h2->cy - h2->h / 2.0;
            if (h2->cy + h2->h / 2.0 > maxy) maxy = h2->cy + h2->h / 2.0;
        }
        int dur;
        if (hollow) dur = stem ? TPQ * 2 : TPQ * 4;
        else { dur = TPQ; for (int b = 0; b < beams; b++) dur /= 2; }
        if (dots == 1) dur = dur * 3 / 2; else if (dots >= 2) dur = dur * 7 / 4;
        e.dur = dur;
        e.box.page = page; e.box.x = (int)minx; e.box.y = (int)miny; e.box.w = (int)(maxx - minx); e.box.h = (int)(maxy - miny);
        /* grace notes are small: skip them */
        if (hd->h < 0.6 * d) continue;
        evlist_add(out, e);
    }
    /* ties */
    for (int a = 0; a < narc; a++) {
        Ev *prev = NULL;
        for (int i = 0; i < out->n; i++) {
            Ev *e = &out->e[i];
            if (e->barline || e->is_rest) continue;
            if (prev && e->x > arcs[a].x1 - 0.8 * d && prev->x < arcs[a].x0 + 0.8 * d && e->x < arcs[a].x1 + 1.6 * d && prev->x > arcs[a].x0 - 1.6 * d) {
                if (prev->npitch && e->npitch && prev->pitch[0] == e->pitch[0]) prev->tie_next = 1;
                break;
            }
            if (e->x < arcs[a].x0 + 0.8 * d) prev = e; else if (e->x > arcs[a].x1 + 1.6 * d) break;
        }
    }
    if (dbg()) {
        fprintf(stderr, "  %d heads, %d rests, %d bars, %d arcs; bars at", nhd, nrest, nbar, narc);
        for (int i = 0; i < nbar; i++) fprintf(stderr, " %.0f", barx[i]);
        fprintf(stderr, "\n");
        for (int i = 0; i < nhd; i++) fprintf(stderr, "   head x=%.0f y=%.0f step=%d hollow=%d stem=%d beams=%d dots=%d acc=%d\n",
            heads[i].cx, heads[i].cy, heads[i].step, heads[i].hollow, heads[i].stem, heads[i].beams, heads[i].dots, heads[i].acc);
    }
    free(heads); free(mine); free(taken);
    return 1;
}

/* ------------------------------------------------------------------ timing */

static int ev_is_note(const Ev *e) { return !e->barline; }

static void add_anchor(Anchor **a, int *n, int *cap, int staff, double x, int tick) {
    if (!a) return;
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 256; *a = realloc(*a, sizeof(Anchor) * *cap); }
    (*a)[*n].staff = staff; (*a)[*n].x = x; (*a)[*n].tick = tick; (*n)++;
}

void events_to_score(Score *s, EvList *staves, int nstaves, const StaffHeader *hdr, Anchor **anchors, int *nanchors) {
    int acap = 0;
    if (anchors) { *anchors = NULL; *nanchors = 0; }
    /* a whole-measure rest in a measure that also has notes is a second voice resting (two
       voices on one staff): it takes no time of the melody */
    for (int k = 0; k < nstaves; k++) {
        EvList *l = &staves[k];
        int start = 0;
        for (int i = 0; i <= l->n; i++) {
            if (i < l->n && !l->e[i].barline) continue;
            int pitched = 0;
            for (int j = start; j < i; j++) if (!l->e[j].is_rest && l->e[j].npitch) pitched = 1;
            if (pitched)
                for (int j = start; j < i; j++)
                    if (l->e[j].is_rest && l->e[j].whole_rest) l->e[j].dur = -1;   /* dropped below */
            start = i + 1;
        }
        int m = 0;
        for (int i = 0; i < l->n; i++) if (l->e[i].dur != -1) l->e[m++] = l->e[i];
        l->n = m;
    }
    /* split into measures: a measure is the events between bar lines; the end of a
       staff also ends a measure unless the music continues (LilyPond breaks at bar lines) */
    typedef struct { int first, last, staff; int total; } Meas;
    int capm = 64, nm = 0;
    Meas *M = malloc(capm * sizeof(Meas));
    for (int k = 0; k < nstaves; k++) {
        EvList *l = &staves[k];
        int start = 0;
        for (int i = 0; i <= l->n; i++) {
            if (i == l->n || l->e[i].barline) {
                int notes = 0, tot = 0;
                for (int j = start; j < i; j++) if (ev_is_note(&l->e[j])) { notes++; tot += l->e[j].dur; }
                if (notes) {
                    if (nm == capm) { capm *= 2; M = realloc(M, capm * sizeof(Meas)); }
                    M[nm].first = start; M[nm].last = i - 1; M[nm].staff = k; M[nm].total = tot; nm++;
                }
                start = i + 1;
            }
        }
    }
    /* time signature: printed, else the most common measure length */
    int ml;
    if (hdr->ts_found) { s->ts_num = hdr->ts_num; s->ts_den = hdr->ts_den; s->ts_found = 1; }
    /* time signatures read on the page (at line starts and after bar lines): the metre of each
       measure is the last one before it */
    int *mmeter = calloc(nm + 1, sizeof(int)), any_meter = 0;
    {
        int cur = 0;
        for (int i = 0; i < nm; i++) {
            EvList *l = &staves[M[i].staff];
            /* bar lines between the previous measure and this one */
            int from = (i > 0 && M[i - 1].staff == M[i].staff) ? M[i - 1].last + 1 : 0;
            for (int j = from; j < M[i].first; j++) if (l->e[j].barline && l->e[j].meter) cur = l->e[j].meter;
            mmeter[i] = cur;
            if (cur) any_meter = 1;
        }
        if (any_meter) {
            int first = 0; for (int i = 0; i < nm && !first; i++) first = mmeter[i];
            s->ts_num = first / 16; s->ts_den = first % 16; s->ts_found = 1;
            for (int i = 0; i < nm; i++) if (!mmeter[i]) mmeter[i] = first;
            int changes = 0; for (int i = 1; i < nm; i++) if (mmeter[i] != mmeter[i - 1]) changes++;
            s->meter_changes = changes;
        }
    }
    {
        int cnt[64] = {0}, vals[64], nv = 0;
        for (int i = 0; i < nm; i++) {
            if (M[i].staff == 0 && i == 0 && nm > 2) continue;  /* possible pickup */
            int v = M[i].total, f = -1;
            for (int j = 0; j < nv; j++) if (vals[j] == v) f = j;
            if (f < 0 && nv < 64) { vals[nv] = v; f = nv++; }
            if (f >= 0) cnt[f]++;
        }
        int bi = -1; for (int j = 0; j < nv; j++) if (bi < 0 || cnt[j] > cnt[bi]) bi = j;
        int common = bi >= 0 ? vals[bi] : TPQ * 4;
        int printed = s->ts_num * TPQ * 4 / s->ts_den;
        if (!any_meter && (!hdr->ts_found || (common != printed && bi >= 0 && cnt[bi] >= nm / 2 + 1))) {
            if (hdr->ts_found) score_warn(s, "time signature %d/%d does not match the measures; using the note values", s->ts_num, s->ts_den);
            s->ts_found = 0;
            /* express as n/4 or n/8 */
            if (common % TPQ == 0) {
                int q = common / TPQ;
                /* 6/8 puts notes on the dotted-quarter pulse (offset 3/8), 3/4 on quarter beats */
                int at38 = 0, atq = 0;
                for (int k = 0; k < nstaves; k++) {
                    int off = 0;
                    for (int i = 0; i < staves[k].n; i++) {
                        if (staves[k].e[i].barline) { off = 0; continue; }
                        if (off == TPQ * 3 / 2) at38++;
                        if (off == TPQ || off == 2 * TPQ) atq++;
                        off += staves[k].e[i].dur;
                    }
                }
                if (q == 3 && at38 > atq) { s->ts_num = 6; s->ts_den = 8; }
                else { s->ts_num = q > 0 ? q : 4; s->ts_den = 4; }
            } else if (common % (TPQ / 2) == 0) { s->ts_num = common / (TPQ / 2); s->ts_den = 8; }
            else { s->ts_num = 4; s->ts_den = 4; }
        }
    }
    ml = score_measure_len(s);
    free(s->checks); s->checks = calloc(nm + 1, sizeof(BarCheck)); s->nchecks = nm;
    s->key_fifths = hdr->fifths;
    int tick = 0;
    for (int i = 0; i < nm; i++) {
        EvList *l = &staves[M[i].staff];
        if (any_meter) ml = (mmeter[i] / 16) * TPQ * 4 / (mmeter[i] % 16);   /* this measure's metre */
        int len = ml;
        int tot = M[i].total;
        /* a lone whole rest fills the measure */
        int notes = 0; for (int j = M[i].first; j <= M[i].last; j++) if (ev_is_note(&l->e[j])) notes++;
        if (i == 0 && tot < ml && nm > 1) { s->pickup = tot; len = tot; }
        if (i == nm - 1 && tot < ml) len = tot;   /* last measure completes the pickup */
        BarCheck *ck = &s->checks[i];
        ck->staff = M[i].staff; ck->first = M[i].first; ck->last = M[i].last; ck->total = tot; ck->want = ml;
        ck->ok = tot == ml || (i == 0 && s->pickup) || (i == nm - 1 && tot < ml) || (notes == 1 && tot == TPQ * 4);
        if (!ck->ok && i != nm - 1)
            score_warn(s, "measure %d: notes add up to %g beats instead of %g", i + 1, tot / (double)TPQ, ml / (double)TPQ);
        score_add_measure(s, tick);
        {
            /* bar lines around this measure as time anchors */
            int f = M[i].first, la = M[i].last;
            /* a bar line counts only if it is on the same line of music (left of the first note,
               right of the last); at a line break the previous bar line belongs to the line above */
            double xs = (f > 0 && l->e[f - 1].barline && l->e[f - 1].x > 0 && l->e[f - 1].x < l->e[f].x) ? l->e[f - 1].x : l->e[f].x - 30;
            double xe = (la + 1 < l->n && l->e[la + 1].barline && l->e[la + 1].x > l->e[la].x) ? l->e[la + 1].x : l->e[la].x + 60;
            add_anchor(anchors, nanchors, &acap, M[i].staff, xs, tick);
            add_anchor(anchors, nanchors, &acap, M[i].staff, xe, tick + len);
        }
        {
            /* repeat signs on the bar lines around this measure */
            int f = M[i].first, la = M[i].last;
            if (f > 0 && l->e[f - 1].barline && (l->e[f - 1].repeat & 1)) score_add_mark(s, RM_REPEAT_START, tick, tick, 0);
            if (la + 1 < l->n && l->e[la + 1].barline && (l->e[la + 1].repeat & 2)) score_add_mark(s, RM_REPEAT_END, tick + len, tick + len, 0);
        }
        int t = tick;
        /* a measure whose notes add up to less than it lasts (part of a run printed on the
           other staff, a missed note): place each note by its position across the measure,
           never before the previous one ends and leaving room for the rest */
        int underfull = tot < len - TPQ / 4 && len >= ml && notes >= 2 && !(i == 0 && s->pickup) && s->src != SRC_JIANPU;   /* (简谱 has no runs across staves) */
        double xfirst = 0, xend = 0;
        if (underfull) {
            int f = M[i].first, la = M[i].last;
            xfirst = l->e[f].x;
            xend = (la + 1 < l->n && l->e[la + 1].barline && l->e[la + 1].x > l->e[la].x) ? l->e[la + 1].x : l->e[la].x + 60;
            if (xend - xfirst < 1) underfull = 0;
        }
        int remaining = tot;
        for (int j = M[i].first; j <= M[i].last; j++) {
            Ev *e = &l->e[j];
            if (!ev_is_note(e)) continue;
            if (underfull) {
                double f = (e->x - xfirst) / (xend - xfirst);
                int at = tick + (int)(f * len);
                at -= (at - tick) % (TPQ / 4);
                if (at > tick + len - remaining) at = tick + len - remaining;
                /* only a clear gap (a beat or more) moves a note: smaller differences are just
                   uneven spacing, and the notes stay in sequence */
                if (at - t < TPQ) at = t;
                if (at > t) {
                    Note *gap = score_add_note(s);
                    gap->start = t; gap->dur = at - t; gap->npitch = 0; gap->box.page = -1;
                    t = at;
                }
                remaining -= e->dur > 0 ? e->dur : 0;
            }
            if (!(e->is_rest && e->whole_rest)) add_anchor(anchors, nanchors, &acap, M[i].staff, e->x, t);
            int dur = e->dur;
            if (e->is_rest && e->whole_rest && notes == 1) dur = len;
            if (t + dur > tick + len && len >= ml) dur = tick + len - t;   /* overfull measure: clip */
            if (dur <= 0) continue;
            Note *n = score_add_note(s);
            n->start = t; n->dur = dur; n->tie_next = e->tie_next; n->box = e->box;
            n->npitch = e->is_rest ? 0 : e->npitch;
            for (int k = 0; k < n->npitch; k++) n->pitch[k] = e->pitch[k];
            t += dur;
        }
        tick += len;
    }
    free(M); free(mmeter);
}
