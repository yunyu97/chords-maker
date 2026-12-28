/* pick.c - fingerstyle for the guitar part.
 *
 * Song sheets for guitar often print the picking on a TAB: an "x" on a string means "pluck this
 * string of the chord you hold", a number is an exact fret, a wavy arrow rolls the whole chord.
 * Stems, beams and dots under the TAB give the rhythm. Without such a TAB, a common picking
 * pattern is made from the chord shapes. */
#include "pick.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static const int OPEN[6] = {40, 45, 50, 55, 59, 64};

/* ---------------------------------------------------------------- the page */

/* an "x" centred here: four diagonal arms, nothing beside them (a stem may run through it) */
static int is_cross(const Bin *b, double cx, double cy, double d, int t, double *score) {
    double worst = 1, sum = 0;
    for (int a = 0; a < 4; a++) {
        int sx = a & 1 ? 1 : -1, sy = a & 2 ? 1 : -1, hit = 0, n = 0;
        for (double r = 0.14 * d; r <= 0.36 * d; r += 1) {
            int X = (int)lround(cx + sx * r), Y = (int)lround(cy + sy * r), ink = 0;
            for (int dx = -1; dx <= 1; dx++) if (bin_get(b, X + dx, Y)) ink = 1;
            hit += ink; n++;
        }
        double f = n ? (double)hit / n : 0;
        if (f < worst) worst = f;
        sum += f;
    }
    if (worst < 0.7) return 0;
    /* left and right of the crossing, just off the line, the paper is white */
    int off = (int)(t / 2.0 + 0.5) + 1, dirt = 0, n = 0;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            for (double r = 0.30 * d; r <= 0.42 * d; r += 1) { n++; dirt += bin_get(b, (int)lround(cx + sx * r), (int)lround(cy + sy * (off + 0.5))); }
    if (n && dirt > 0.4 * n) return 0;
    /* and so it is above and below it, beside a stem */
    dirt = n = 0;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) { n++; dirt += bin_get(b, (int)lround(cx + sx * 0.13 * d), (int)lround(cy + sy * 0.38 * d)); }
    if (dirt > 1) return 0;
    *score = sum - 0.1 * dirt;
    return 1;
}

/* a straight arrow whose tip is at (cx, tip) and whose shaft runs from there in direction dir (1 = down the page) */
static double arrow_head(const Bin *b, int cx, int tip, int dir, double d) {
    int hit[2] = {0, 0}, n = 0;
    for (double r = 0.25 * d; r <= 0.6 * d; r += 1, n++)
        for (int s = 0; s < 2; s++) {
            int X = (int)lround(cx + (s ? 1 : -1) * 0.5 * r), Y = (int)lround(tip + dir * r), ink = 0;
            for (int dx = -2; dx <= 2; dx++) if (abs(X + dx - cx) > 1 && bin_get(b, X + dx, Y)) ink = 1;
            hit[s] += ink;
        }
    if (!n || hit[0] < 0.5 * n || hit[1] < 0.5 * n) return 0;
    /* past the head there is only the shaft */
    int dirt = 0, m = 0;
    for (double r = 1.28 * d; r <= 1.6 * d; r += 1)   /* between two lines */
        for (int s = -1; s <= 1; s += 2)
            for (double q = 0.2 * d; q <= 0.3 * d; q += 1) { m++; dirt += bin_get(b, (int)lround(cx + s * q), (int)lround(tip + dir * r)); }
    return dirt > 0.35 * m ? 0 : (double)(hit[0] + hit[1]) / n;
}

static TabPick *column_at(TabPick *p, int *n, int max, double x, double d) {
    int best = -1;
    for (int i = 0; i < *n; i++) if (fabs(p[i].x - x) < 0.55 * d && (best < 0 || fabs(p[i].x - x) < fabs(p[best].x - x))) best = i;
    if (best >= 0) return &p[best];
    if (*n >= max) return NULL;
    TabPick *q = &p[(*n)++];
    memset(q, 0, sizeof *q);
    q->x = x; memset(q->fret, -1, 6);
    return q;
}

static int by_x(const void *a, const void *b) { double x = ((const TabPick *)a)->x, y = ((const TabPick *)b)->x; return x < y ? -1 : x > y; }

/* the note value under a column: stem, beams, dot */
static int stem_value(const Bin *b, const Staff *st, double cx) {
    double d = st->d, bot = st->y[5];
    int bx = -1, y0 = 0, y1 = 0;
    for (int x = (int)(cx - 0.3 * d); x <= (int)(cx + 0.3 * d); x++) {
        int run = 0, top = 0;
        for (int y = (int)(bot + st->t + 1); y < bot + 3.5 * d; y++) {
            if (bin_get(b, x, y)) { if (!run++) top = y; if (run > y1 - y0 + 1) { bx = x; y0 = top; y1 = y; } }
            else run = 0;
        }
    }
    if (bx < 0 || y1 - y0 + 1 < 0.4 * d) return 0;
    int beams = 0;
    for (int side = -1; side <= 1; side += 2) {
        int cnt = 0, run = 0, x = (int)lround(bx + side * 0.35 * d);
        for (int y = y0; y <= y1 + 2; y++) {
            /* a beam runs on from the stem */
            int ink = bin_get(b, x, y) && bin_get(b, x + side, y) && bin_get(b, (int)lround(bx + side * 0.2 * d), y);
            if (ink) run++;
            else { if (run >= 2) cnt++; run = 0; }
        }
        if (run >= 2) cnt++;
        if (cnt > beams) beams = cnt;
    }
    if (beams) return TPQ >> beams;
    /* a dot beside the foot of the stem */
    int dot = 0;
    for (int y = (int)(y1 - 0.7 * d); y <= y1 + 2; y++)
        for (int x = (int)(bx + 0.15 * d); x <= (int)(bx + 0.6 * d); x++) dot += bin_get(b, x, y);
    return dot >= 0.02 * d * d && dot < 0.25 * d * d ? TPQ * 3 / 2 : TPQ;
}

/* ink above or below the line within a digit's height, at column x (a crossing stem counts too) */
static int off_line_ink(const Bin *nb, int x, double yk, double d, int t) {
    int n = 0;
    for (int y = (int)lround(yk - 0.45 * d); y <= (int)lround(yk + 0.45 * d); y++) if (abs((int)lround(y - yk)) > t / 2 + 1) n += bin_get(nb, x, y);
    return n > 0;
}

int tab_read_picks(const Bin *b, const Staff *st, TabPick *out, int max) {
    if (st->nlines != 6) return 0;
    double d = st->d;
    int n = 0, ncross = 0;
    /* crosses */
    for (int k = 0; k < 6; k++) {
        double lastx = -1e9, lasts = 0;
        for (int x = (int)(st->x0 + 1.5 * d); x < st->x1; x++) {
            double best = 0, s;
            for (int dy = -1; dy <= 1; dy++) if (is_cross(b, x, st->y[k] + dy, d, st->t, &s) && s > best) best = s;
            if (best <= 0) continue;
            TabPick *q;
            if (x - lastx < 0.6 * d) {
                if (best <= lasts) continue;
                q = column_at(out, &n, max, lastx, d);
                if (q && !(q->mask & (q->mask - 1))) q->x = x;
                lastx = x; lasts = best;
                continue;
            }
            q = column_at(out, &n, max, x, d);
            if (!q) break;
            q->mask |= 1 << (5 - k); q->fret[5 - k] = -1; ncross++;
            lastx = x; lasts = best;
        }
    }
    /* strum arrows: up the page = from the low strings to the high ones */
    int narrow = 0;
    {
        double lastx = -1e9, lasts = 0; TabPick keep = {0};
        for (int x = (int)(st->x0 + 1.5 * d); x < st->x1; x++) {
            double best = 0; int by0 = 0, by1 = 0, bh = 0;
            int lo = (int)(st->y[0] - 0.6 * d), hi = (int)(st->y[5] + 0.8 * d), run = 0;
            for (int y = lo; y <= hi + 1; y++) {
                if (y <= hi && bin_get(b, x, y)) { run++; continue; }
                if (run >= 1.7 * d && run <= 5.9 * d) {
                    double u = arrow_head(b, x, y - run, 1, d), w = arrow_head(b, x, y - 1, -1, d);
                    if (u > best) { best = u; by0 = y - run; by1 = y - 1; bh = PK_DOWN; }
                    if (w > best) { best = w; by0 = y - run; by1 = y - 1; bh = PK_UP; }
                }
                run = 0;
            }
            if (lastx > 0 && (x - lastx >= 0.5 * d || x + 1 >= st->x1)) {
                TabPick *q = column_at(out, &n, max, lastx, d);
                if (q && !q->mask) { double at = q->x; *q = keep; q->x = at; narrow++; }
                lastx = -1e9; lasts = 0;
            }
            if (best > lasts) {
                lastx = x; lasts = best;
                memset(&keep, 0, sizeof keep); memset(keep.fret, -1, 6); keep.how = bh;
                for (int z = 0; z < 6; z++) if (st->y[z] >= by0 - 0.35 * d && st->y[z] <= by1 + 0.35 * d) keep.mask |= 1 << (5 - z);
            }
        }
    }
    /* a TAB of numbers only is a melody, not a picking of chords */
    if (ncross + narrow < 3) return 0;
    /* fret numbers and rolled chords: what is left between the lines */
    Bin nb = bin_clone(b);
    remove_staff_lines(&nb, st, 1);
    Comp *c; int nc = bin_components(&nb, &c, NULL);
    /* a thin wave falls apart where the lines crossed it: join the pieces standing on each other */
    char *seg = calloc((size_t)nc + 1, 1);   /* pieces standing between two lines (numbers stand on one) */
    for (int i = 0; i < nc; i++) {
        double mid = (c[i].y0 + c[i].y1) / 2.0, pos = (mid - st->y[0]) / d, h = c[i].y1 - c[i].y0 + 1;
        pos -= floor(pos);
        seg[i] = c[i].x1 - c[i].x0 < 0.9 * d && h > 0.6 * d && h < 1.2 * d && pos > 0.25 && pos < 0.75 && c[i].y0 > st->y[0] - 0.5 * d && c[i].y1 < st->y[5] + 0.7 * d;
    }
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < nc; i++) for (int j = 0; j < nc; j++) {
            if (i == j || !seg[i] || !seg[j] || c[j].y0 <= c[i].y0) continue;
            int gap = c[j].y0 - c[i].y1;
            if (gap < -4 || gap > 0.45 * d) continue;
            if (abs((c[i].x0 + c[i].x1) - (c[j].x0 + c[j].x1)) > 1.0 * d) continue;
            if (c[j].x0 < c[i].x0) c[i].x0 = c[j].x0;
            if (c[j].x1 > c[i].x1) c[i].x1 = c[j].x1;
            c[i].y1 = c[j].y1; c[j].y1 = -1; seg[j] = 0; again = 1;
        }
    }
    free(seg);
    for (int k = 0; k < nc; k++) {
        if (c[k].y1 < 0) continue;
        int w = c[k].x1 - c[k].x0 + 1, h = c[k].y1 - c[k].y0 + 1;
        if (w < 0.25 * d || w > 0.9 * d || h < 2.4 * d || c[k].y0 > st->y[2] || c[k].y1 > st->y[5] + 2.4 * d || c[k].y0 < st->y[0] - 1.2 * d) continue;
        if (c[k].x0 < st->x0 + 2.5 * d) continue;
        /* wavy: the ink swings from side to side; a stem or bar line does not */
        int swings = 0, dir = 0; double ext = -1;
        for (int y = c[k].y0; y <= c[k].y1; y++) {
            double sx = 0; int m = 0;
            for (int x = c[k].x0; x <= c[k].x1; x++) if (BIN(&nb, x, y)) { sx += x; m++; }
            if (!m || m > 0.7 * w) continue;
            double at = sx / m;
            if (ext < 0) { ext = at; continue; }
            if (dir > 0 && at > ext) ext = at;
            else if (dir < 0 && at < ext) ext = at;
            if (dir >= 0 && ext - at > 0.09 * d) { dir = -1; swings++; ext = at; }
            else if (dir <= 0 && at - ext > 0.09 * d) { dir = 1; swings++; ext = at; }
        }
        if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 2) fprintf(stderr, "  tall mark %d,%d %dx%d swings %d\n", c[k].x0, c[k].y0, w, h, swings);
        if (swings < 5) continue;
        double cx = (c[k].x0 + c[k].x1) / 2.0;
        /* two crosses joined by a stem look wavy too */
        int crossed = 0;
        for (int i = 0; i < n; i++) if (fabs(out[i].x - cx) < 0.6 * d && out[i].how == PK_PLUCK && out[i].mask) crossed = 1;
        if (crossed) continue;
        TabPick *q = column_at(out, &n, max, cx, d);
        if (!q) continue;
        if (q->how) memset(q->fret, -1, 6), q->mask = 0;
        q->how = PK_ROLL;
        for (int z = 0; z < 6; z++) if (st->y[z] >= c[k].y0 - 0.5 * d && st->y[z] <= c[k].y1 + 0.5 * d) q->mask |= 1 << (5 - z);
    }
    /* fret numbers stand on their line, sometimes joined to a stem: look at every place on every
       line where ink of a digit's size stands across it */
    for (int k = 0; k < 6; k++) {
        double yk = st->y[k];
        int y0 = (int)lround(yk - 0.6 * d), y1 = (int)lround(yk + 0.6 * d);
        for (int x = (int)(st->x0 + 2.2 * d); x < st->x1 - 0.3 * d; x++) {
            /* the next run of columns with ink just off the line */
            int a = x;
            if (!off_line_ink(&nb, x, yk, d, st->t)) continue;
            while (x < st->x1 && (off_line_ink(&nb, x + 1, yk, d, st->t) || off_line_ink(&nb, x + 2, yk, d, st->t))) x++;
            int e = x, w = e - a + 1;
            if (w < 0.22 * d || w > 0.95 * d) continue;
            double cx = (a + e) / 2.0;
            int str = 5 - k, taken = 0;
            for (int q = 0; q < n; q++) {
                if (fabs(out[q].x - cx) > 0.6 * d) continue;
                if (out[q].how != PK_PLUCK || ((out[q].mask >> str & 1) && out[q].fret[str] < 0)) taken = 1;
            }
            if (taken) continue;
            /* its rows: more than a stem's width of ink somewhere, a digit's height in all */
            int top = -1, bot = -1;
            for (int y = y0; y <= y1; y++) {
                int ink = 0, l = -1, r = -1;
                for (int X = a; X <= e; X++) if (BIN(&nb, X, y)) { ink++; if (l < 0) l = X; r = X; }
                if (!ink || (r - l + 1 <= st->t + 2 && fabs(y - yk) > 0.5 * d)) continue;
                if (top < 0) top = y;
                bot = y;
            }
            if (top < 0 || bot - top + 1 < 0.75 * d || top > yk - 0.3 * d || bot < yk + 0.3 * d) continue;
            /* a stem coming down from a higher string only crosses this line */
            int crossing = 0;
            for (int X = (int)(cx - 0.25 * d); X <= (int)(cx + 0.25 * d) && !crossing; X++) {
                int all = 1;
                for (int y = (int)(yk - 0.85 * d); y < yk - 0.6 * d; y++) if (!bin_get(b, X, y)) all = 0;
                crossing = all;
            }
            if (crossing && w < 0.35 * d) continue;
            float dist; int cp = tab_glyph(b, &nb, st, a, top, e, bot, &dist), v = cp - '0';
            if (w <= 0.6 * d) {
                /* a "1": one stroke from top to bottom at the right, a flag at the top left */
                int full = 0, lowleft = 0, upleft = 0;
                for (int X = a; X <= e; X++) {
                    int ink = 0;
                    for (int y = top; y <= bot; y++) if (bin_get(b, X, y)) ink++;
                    if (ink >= 0.85 * (bot - top + 1)) { if (X > a + 0.3 * w) full++; continue; }
                    for (int y = top; y <= bot; y++) if (BIN(&nb, X, y) && X < cx + 0.1 * w && fabs(y - yk) > st->t + 1) { if (y > yk) lowleft++; else upleft++; }
                }
                if (full && upleft >= 3 && lowleft <= upleft / 3) { v = 1; dist = 0; }
                else if (v == 1 && dist > 32) continue;
            }
            if (v == 5 || v == 6) {   /* a "6" is closed at the lower left */
                int left = 0, rows = 0;
                for (int y = (int)lround(yk + 0.12 * d); y <= (int)lround(yk + 0.32 * d); y++, rows++)
                    for (int X = a; X <= a + 0.3 * w; X++) if (BIN(&nb, X, y)) { left++; break; }
                v = left > 0.6 * rows ? 6 : 5;
            }
            if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 1) fprintf(stderr, "  fret %d (%.1f) at %d,%d %dx%d string %d\n", v, dist, a, top, w, bot - top + 1, k + 1);
            if (v < 0 || v > 9 || dist > 42) continue;
            if (v == 1 || (v == 7 && w < 0.55 * d)) {   /* the stem under a number on the string above looks like a "1" or "7" */
                int under = w < 0.3 * d;
                for (int q = 0; q < n; q++) if (str < 5 && fabs(out[q].x - cx) < 0.5 * d && (out[q].mask >> (str + 1) & 1)) under = 1;
                if (under) continue;
            }
            TabPick *q = column_at(out, &n, max, cx, d);
            if (!q) break;
            if ((q->mask >> str & 1) && q->fret[str] >= 0) continue;
            q->mask |= 1 << str; q->fret[str] = (signed char)v;
        }
    }
    free(c); bin_free(&nb);
    qsort(out, n, sizeof *out, by_x);
    int m = 0, stems = 0;
    for (int i = 0; i < n; i++) { out[i].dur = stem_value(b, st, out[i].x); stems += out[i].dur > 0; }
    for (int i = 0; i < n; i++) {
        /* where the notes have stems, an "arrow" without one is a bar line */
        if (out[i].how >= PK_DOWN && !out[i].dur && stems * 2 > n) continue;
        out[m++] = out[i];
    }
    n = m;
    if (getenv("SC_DEBUG")) {
        fprintf(stderr, "picking on the TAB at y=%.0f: %d columns\n", st->y[0], n);
        if (atoi(getenv("SC_DEBUG")) > 1) for (int i = 0; i < n; i++) {
            fprintf(stderr, "  x=%.0f %s", out[i].x, out[i].how == PK_ROLL ? "roll " : out[i].how == PK_DOWN ? "down " : out[i].how == PK_UP ? "up " : "");
            for (int z = 0; z < 6; z++) if (out[i].mask >> z & 1) { if (out[i].fret[z] < 0) fprintf(stderr, "%d:x ", 6 - z); else fprintf(stderr, "%d:%d ", 6 - z, out[i].fret[z]); }
            fprintf(stderr, "dur %.2f\n", out[i].dur / (double)TPQ);
        }
    }
    return n;
}

/* time at x between the anchors of its row, not rounded */
static double tick_at(const Anchor *a, int n, int staff, double x) {
    int lo = -1, hi = -1;
    for (int i = 0; i < n; i++) {
        if (a[i].staff != staff) continue;
        if (a[i].x <= x) { if (lo < 0 || a[i].x > a[lo].x || (a[i].x == a[lo].x && a[i].tick > a[lo].tick)) lo = i; }
        else if (hi < 0 || a[i].x < a[hi].x) hi = i;
    }
    if (lo < 0 && hi < 0) return -1;
    if (lo < 0) return a[hi].tick;
    if (hi < 0) return a[lo].tick;
    return a[lo].tick + (x - a[lo].x) / (a[hi].x - a[lo].x) * (a[hi].tick - a[lo].tick);
}

void picks_to_score(Score *s, const TabPick *p, int n, const Anchor *anc, int nanc, int staff) {
    if (!s->nmeasures) return;
    /* the TAB sign and the time signature stand before the first beat */
    double first = 1e9;
    for (int i = 0; i < nanc; i++) if (anc[i].staff == staff && anc[i].x < first) first = anc[i].x;
    while (n > 0 && p->x < first) { p++; n--; }
    int *mea = malloc(sizeof(int) * (n + 1)); double *at = malloc(sizeof(double) * (n + 1));
    for (int i = 0; i < n; i++) {
        at[i] = tick_at(anc, nanc, staff, p[i].x);
        /* a little left of its beat still belongs to this measure */
        int m = 0; while (m + 1 < s->nmeasures && s->mstart[m + 1] <= at[i] + TPQ / 6.0) m++;
        mea[i] = m;
    }
    for (int i = 0; i < n;) {
        int j = i, m = mea[i], sum = 0, known = 1;
        while (j < n && mea[j] == m) { sum += p[j].dur; if (!p[j].dur) known = 0; j++; }
        int ms = s->mstart[m], len = m + 1 < s->nmeasures ? s->mstart[m + 1] - ms : score_measure_len(s);
        int t = ms, prev = -1;
        int whole = known && sum == len;   /* the printed rhythm fills the measure: take it as it is */
        for (int k = i; k < j; k++) {
            int v;
            if (whole) { v = t; t += p[k].dur; }
            else {
                int fine = (p[k].dur && p[k].dur < TPQ / 2) || (k > i && p[k - 1].dur && p[k - 1].dur < TPQ / 2) ? TPQ / 4 : TPQ / 2;
                v = ms + (int)lround((at[k] - ms) / fine) * fine;
                if (v < ms) v = ms;
                if (prev >= 0 && v <= prev) v = prev + TPQ / 4;
            }
            if (at[k] < 0 || v >= ms + len) continue;
            prev = v;
            PickMark *q = score_add_pick(s);
            q->start = v; q->mask = p[k].mask; memcpy(q->fret, p[k].fret, 6); q->how = p[k].how;
        }
        i = j;
    }
    free(mea); free(at);
}

/* ---------------------------------------------------------------- the fingers */

int measure_span(const Score *s, const Suggestion *sg, int m, int *ms, int *me) {
    int ml = score_measure_len(s);
    if (s->nmeasures) {
        if (m < 0 || m >= s->nmeasures) return 0;
        *ms = s->mstart[m];
        *me = m + 1 < s->nmeasures ? s->mstart[m + 1] : (s->end_tick > *ms ? s->end_tick : *ms + ml);
        return 1;
    }
    /* a bare chord list: measures of equal length from 0 */
    if (m < 0 || !sg || !sg->nslots || m * ml >= sg->slots[sg->nslots - 1].start + sg->slots[sg->nslots - 1].len) return 0;
    *ms = m * ml; *me = *ms + ml;
    return 1;
}

static int slot_at(const Suggestion *sg, int t) {
    int a = -1;
    for (int i = 0; i < sg->nslots && sg->slots[i].start <= t; i++) a = i;
    return a >= 0 && t < sg->slots[a].start + sg->slots[a].len && sg->slots[a].sounding.root >= 0 ? a : -1;
}

static int held_fret(const Voicing *v, int str) { return v->frets[str] <= 0 ? v->frets[str] : v->frets[str] + v->base_fret - 1; }

/* slash bass printed for the chord in effect at t (as a shape, i.e. without the capo), or -1 */
static int printed_bass(const Score *s, int t, int capo) {
    int a = -1;
    for (int i = 0; i < s->nchords && s->chords[i].start <= t; i++) a = i;
    return a >= 0 && s->chords[a].chord.bass >= 0 ? ((s->chords[a].chord.bass - capo) % 12 + 12) % 12 : -1;
}

/* the fret for a string the chord shape leaves out: its bass or another chord tone near the nut */
static int spare_fret(const ChordSlot *sl, int str, int bass) {
    int pcs[8], n = chord_pcs(&sl->shape, pcs);
    if (bass >= 0) for (int f = 0; f <= 4; f++) if ((OPEN[str] + f) % 12 == bass) return f;
    for (int f = 0; f <= 3; f++) if ((OPEN[str] + f) % 12 == sl->shape.root) return f;
    for (int f = 0; f <= 3; f++) for (int k = 0; k < n; k++) if ((OPEN[str] + f) % 12 == pcs[k]) return f;
    return -1;
}

static void add_string(Pluck *p, int str, int fret, int exact, int capo) {
    if (str < 0 || str > 5 || fret < 0 || p->n >= 6) return;
    for (int i = 0; i < p->n; i++) if (p->str[i] == str) return;
    int i = p->n++;
    while (i > 0 && p->str[i - 1] > str) { p->str[i] = p->str[i - 1]; p->fret[i] = p->fret[i - 1]; p->midi[i] = p->midi[i - 1]; p->exact[i] = p->exact[i - 1]; i--; }
    p->str[i] = str; p->fret[i] = fret; p->exact[i] = exact; p->midi[i] = OPEN[str] + fret + capo;
}

static int bass_string(const Voicing *v, int root) {
    int low = -1;
    for (int k = 0; k < 6; k++) {
        if (v->frets[k] < 0) continue;
        if (low < 0) low = k;
        if (k <= 3 && (OPEN[k] + held_fret(v, k)) % 12 == root) return k;
    }
    return low;
}

static int pattern_measure(const Score *s, const Suggestion *sg, const GuitarDB *db, int ms, int me, int first, Pluck *out, int max) {
    /* 0 = the bass string of the chord, else the string counted from the high E */
    static const int P4[8] = {0, 3, 2, 3, 1, 3, 2, 3}, P3[6] = {0, 3, 2, 1, 2, 3};
    int num = s->ts_num > 0 ? s->ts_num : 4, den = s->ts_den > 0 ? s->ts_den : 4;
    int six = num % 3 == 0, len = six ? 6 : 8, ml = score_measure_len(s);
    int step = den == 8 || den == 4 ? TPQ / 2 : den == 2 ? TPQ / 2 : TPQ * 4 / den;
    const int *P = six ? P3 : P4;
    int shift = first && me - ms < ml ? ml - (me - ms) : 0;   /* a pickup plays the end of the pattern */
    int n = 0, last = -1;
    for (int k = 0; k * step < me - ms + shift && n < max; k++) {
        int t = ms + k * step - shift;
        if (t < ms) continue;
        int a = slot_at(sg, t);
        if (a < 0) { last = -1; continue; }
        const ChordSlot *sl = &sg->slots[a];
        const Voicing *v = guitar_voicing(db, sl->shape.root, sl->shape.quality, sl->voicing);
        if (!v) continue;
        int role = P[k % len];
        if (a != last && sl->start > t - step) role = 0;   /* a new chord starts with its bass */
        last = a;
        int bass = bass_string(v, sl->shape.root), str = role ? 6 - role : bass;
        /* a string this shape does not use: the next one that sounds */
        for (int g = 0; role && g < 6 && (str < 0 || str > 5 || v->frets[str] < 0 || str == bass); g++) {
            str = 6 - role + (g % 2 ? -(g / 2 + 1) : g / 2 + 1);
        }
        if (str < 0 || str > 5 || v->frets[str] < 0) str = bass;
        Pluck *p = &out[n];
        memset(p, 0, sizeof *p);
        p->at = t - ms; p->slot = a;
        add_string(p, str, held_fret(v, str), 0, sg->capo);
        if (p->n) n++;
    }
    return n;
}

int pick_measure(const Score *s, const Suggestion *sg, const GuitarDB *db, int printed, int m, Pluck *out, int max) {
    int ms, me, n = 0;
    if (!sg || !db || !sg->nslots || !measure_span(s, sg, m, &ms, &me)) return 0;
    if (printed)
        for (int i = 0; i < s->npicks && n < max; i++) {
            const PickMark *q = &s->picks[i];
            if (q->start < ms || q->start >= me) continue;
            int a = slot_at(sg, q->start), bass = printed_bass(s, q->start, sg->capo), low = 1;
            const ChordSlot *sl = a >= 0 ? &sg->slots[a] : NULL;
            const Voicing *v = sl ? guitar_voicing(db, sl->shape.root, sl->shape.quality, sl->voicing) : NULL;
            Pluck *p = &out[n];
            memset(p, 0, sizeof *p);
            p->at = q->start - ms; p->slot = a; p->how = q->how;
            for (int k = 0; k < 6; k++) {
                if (!(q->mask >> k & 1)) continue;
                if (q->fret[k] >= 0) { add_string(p, k, q->fret[k], 1, sg->capo); low = 0; continue; }
                if (!v) continue;
                int f = held_fret(v, k);
                /* the lowest string carries the printed bass (the F# of D/F#) */
                if (f < 0 && q->how == PK_PLUCK) f = spare_fret(sl, k, low ? bass : -1);
                add_string(p, k, f, 0, sg->capo);
                low = 0;
            }
            if (p->n) n++;
        }
    if (n) return n;
    return pattern_measure(s, sg, db, ms, me, m == 0, out, max);
}
