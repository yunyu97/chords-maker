/* barfix.c - look again at the bars that do not add up.
 *
 * The time signature says how long every bar must be, so a bar whose notes add up to something
 * else has a missed or misread note. Each such bar is cut out of the page together with the
 * start of its line (clef and key signature), enlarged, and read on its own several times with
 * different sizes and ink thresholds. The reading most of them agree on replaces the first one,
 * but only when it adds up, loses no notes, and agrees with what was already read. */
#include "omr.h"
#include "staff.h"
#include "barfix.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

volatile int sc_progress_bars = 0;

static int dbg(void) { return getenv("SC_DEBUG") != NULL; }

/* bilinear sample of a rectangle of the page into out (white outside the page) */
static void copy_scaled(const unsigned char *px, int pw, int ph, double x0, double y0, double f, PageImage *out, int ox, int w) {
    for (int y = 0; y < out->h; y++) {
        double sy = y0 + (y + 0.5) / f - 0.5; int iy = (int)floor(sy); double fy = sy - iy;
        for (int x = 0; x < w && ox + x < out->w; x++) {
            double sx = x0 + (x + 0.5) / f - 0.5; int ix = (int)floor(sx); double fx = sx - ix;
            double v = 255;
            if (ix >= 0 && iy >= 0 && ix + 1 < pw && iy + 1 < ph) {
                const unsigned char *p = px + (size_t)iy * pw + ix;
                v = (1 - fx) * (1 - fy) * p[0] + fx * (1 - fy) * p[1] + (1 - fx) * fy * p[pw] + fx * fy * p[pw + 1];
            }
            out->px[(size_t)y * out->w + ox + x] = (unsigned char)(v + 0.5);
        }
    }
}

/* the notes of one bar */
typedef struct { Ev *e; int n; int total, sounded; int votes; } Bar;

static void bar_count(Bar *b) {
    b->total = b->sounded = 0;
    for (int i = 0; i < b->n; i++) { b->total += b->e[i].dur; if (!b->e[i].is_rest && b->e[i].npitch) b->sounded++; }
}

static int top_pitch(const Ev *e) { int p = 0; for (int k = 0; k < e->npitch; k++) if (e->pitch[k] > p) p = e->pitch[k]; return e->is_rest ? -1 : p; }

/* how many of a's sounding notes appear, in order, in b */
static int common_notes(const Bar *a, const Bar *b) {
    int row[130] = {0};
    int nb = b->n > 128 ? 128 : b->n;
    for (int i = 0; i < a->n; i++) {
        int p = top_pitch(&a->e[i]), diag = 0;
        if (p < 0) continue;
        for (int j = 0; j < nb; j++) {
            int up = row[j + 1], v = up > row[j] ? up : row[j];
            if (top_pitch(&b->e[j]) == p && diag + 1 > v) v = diag + 1;
            diag = up; row[j + 1] = v;
        }
    }
    return row[nb];
}

static int same_bar(const Bar *a, const Bar *b) {
    if (a->n != b->n) return 0;
    for (int i = 0; i < a->n; i++) if (a->e[i].dur != b->e[i].dur || top_pitch(&a->e[i]) != top_pitch(&b->e[i])) return 0;
    return 1;
}

/* Two voices on one staff: a bar that is too long because notes that sound together were counted
   one after the other. Changes e and returns the new count when the bar then fits exactly, else 0. */
static int join_voices(Ev *e, int n, int want, double d) {
    int total = 0; for (int i = 0; i < n; i++) total += e[i].dur;
    if (total <= want) return 0;
    /* notes struck at the same place become one chord, lasting as long as the shorter */
    Ev *o = malloc(sizeof(Ev) * (n + 1)); int m = 0, t2 = 0;
    for (int i = 0; i < n; i++) {
        Ev *p = m ? &o[m - 1] : NULL;
        if (p && !p->is_rest && !e[i].is_rest && fabs(p->x - e[i].x) < 1.1 * d && p->npitch + e[i].npitch <= SC_MAXPITCH) {
            for (int k = 0; k < e[i].npitch; k++) {
                int q = p->npitch, dup = 0;
                for (int z = 0; z < p->npitch; z++) if (p->pitch[z] == e[i].pitch[k]) dup = 1;
                if (dup) continue;
                while (q > 0 && p->pitch[q - 1] < e[i].pitch[k]) { p->pitch[q] = p->pitch[q - 1]; p->step[q] = p->step[q - 1]; q--; }
                p->pitch[q] = e[i].pitch[k]; p->step[q] = e[i].step[k]; p->npitch++;
            }
            if (e[i].dur < p->dur) p->dur = e[i].dur;
            int x1 = p->box.x + p->box.w, y1 = p->box.y + p->box.h, u1 = e[i].box.x + e[i].box.w, v1 = e[i].box.y + e[i].box.h;
            if (e[i].box.x < p->box.x) p->box.x = e[i].box.x; if (e[i].box.y < p->box.y) p->box.y = e[i].box.y;
            p->box.w = (x1 > u1 ? x1 : u1) - p->box.x; p->box.h = (y1 > v1 ? y1 : v1) - p->box.y;
            continue;
        }
        o[m++] = e[i];
    }
    for (int i = 0; i < m; i++) t2 += o[i].dur;
    int ok = m < n && t2 == want;
    if (ok) memcpy(e, o, sizeof(Ev) * m);
    free(o);
    if (ok) return m;
    /* a long note held under a run: it is struck, and the run goes on while it sounds */
    int h = -1;
    for (int i = 0; i + 1 < n; i++) if (!e[i].is_rest && e[i].dur >= 2 * TPQ && (h < 0 || e[i].dur > e[h].dur)) h = i;
    if (h >= 0 && n - h > 4) {
        int left = want - (total - e[h].dur);
        if (left >= TPQ / 4 && left < e[h].dur) { e[h].dur = left; return n; }
    }
    return 0;
}

int bars_reread(const Score *pages, EvList *lists, int nl, const LineInfo *li, const StaffHeader *hdr, int *nbad) {
    Score t; Anchor *anc = NULL; int nanc = 0;
    score_init(&t); t.src = pages->src;
    events_to_score(&t, lists, nl, hdr, &anc, &nanc);
    free(anc);
    int fixed = 0; *nbad = 0;
    for (int m = 0; m < t.nchecks; m++) if (!t.checks[m].ok) sc_progress_bars++;
    /* last to first, so that replacing a bar does not move the ones still to do */
    for (int m = t.nchecks - 1; m >= 0; m--) {
        const BarCheck *c = &t.checks[m];
        if (c->ok) continue;
        ++*nbad;
        EvList *l = &lists[c->staff];
        const LineInfo *q = &li[c->staff];
        if (q->page < 0 || q->page >= pages->npages) continue;
        const unsigned char *px = pages->page_pix[q->page]; int pw = pages->page_w[q->page], ph = pages->page_h[q->page];
        double d = q->d;
        /* where the bar is: from the bar line before it (or the end of the clef and key) to the next */
        double ya = q->y0 - 4 * d, yb = q->y1 + 4 * d;   /* some room, so that nothing is cut through */
        double hx0 = q->x0 - d, hx1 = l->n && l->e[0].barline ? l->e[0].x : q->x0 + 5 * d;
        int f = c->first, la = c->last;
        int at_start = 1;
        for (int j = 0; j < f; j++) if (!l->e[j].barline) at_start = 0;
        double bx0 = f > 0 && l->e[f - 1].barline ? l->e[f - 1].x : l->e[f].x - 1.5 * d;
        double bx1 = la + 1 < l->n && l->e[la + 1].barline && l->e[la + 1].x > l->e[la].x ? l->e[la + 1].x + 0.6 * d : q->x1 + 0.5 * d;
        if (bx1 - bx0 < 2 * d || bx1 - bx0 > pw) continue;
        double cut = bx0 - 0.5 * d;
        if (at_start || cut < hx1) { at_start = 1; cut = hx1; }   /* the first bar of a line: one piece */
        Bar old = {&l->e[f], la - f + 1, 0, 0, 0};
        bar_count(&old);

        Bar cand[9], first = {0}; int nc = 0, differ = 0;
        static const double SIZE[3] = {30, 24, 38};   /* staff space to read at, in pixels (a page is read at about 21) */
        static const int INK[3] = {0, 1, 2};
        for (int v = 0; v < 9; v++) {
            double s = SIZE[v % 3] / d;
            int w1 = (int)((cut - hx0) * s), w2 = (int)((bx1 - cut) * s), h = (int)((yb - ya) * s);
            if (w1 + w2 < 60 || h < 60) break;
            PageImage im = {w1 + w2 + (int)(2 * d * s), h, NULL};
            if (at_start) { w1 = 0; }
            else im.w = w1 + w2 + (int)(2 * d * s);
            im.px = malloc((size_t)im.w * im.h);
            memset(im.px, 255, (size_t)im.w * im.h);
            double left = at_start ? hx0 : cut;
            if (at_start) w2 = (int)((bx1 - hx0) * s);
            else {
                w1 = (int)((hx1 - hx0) * s);
                copy_scaled(px, pw, ph, hx0, ya, s, &im, 0, w1);
            }
            copy_scaled(px, pw, ph, left, ya, s, &im, w1, w2);
            EvList r = {0};
            if (getenv("SC_DUMPBARS")) {
                char dn[600]; snprintf(dn, sizeof dn, "%s/bar%d_%d.pgm", getenv("SC_DUMPBARS"), m + 1, v);
                FILE *df = fopen(dn, "wb");
                if (df) { fprintf(df, "P5 %d %d 255\n", im.w, im.h); fwrite(im.px, 1, (size_t)im.w * im.h, df); fclose(df); }
            }
            int save = sc_scan_variant; sc_scan_variant = INK[v / 3];
            StaffHeader h2 = *hdr;
            read_strip(&im, q, ya, s, &h2, &r);
            sc_scan_variant = save;
            free(im.px);
            /* the notes between the bar lines; a bar line among them means it is not one bar */
            Bar b = {malloc(sizeof(Ev) * (r.n + 1)), 0, 0, 0, 1};
            int split = 0;
            for (int i = 0; i < r.n; i++) {
                if (r.e[i].barline) { if (b.n) split = 1; continue; }
                if (split == 1) split = 2;
                Ev e = r.e[i];
                e.x = left + (e.x - w1) / s;
                e.box.page = q->page;
                e.box.x = (int)(left + (e.box.x - w1) / s); e.box.y = (int)(ya + e.box.y / s);
                e.box.w = (int)(e.box.w / s + 0.5); e.box.h = (int)(e.box.h / s + 0.5);
                b.e[b.n++] = e;
            }
            free(r.e);
            /* a whole rest next to notes is another voice's */
            int sounding = 0; for (int i = 0; i < b.n; i++) if (!b.e[i].is_rest) sounding = 1;
            if (sounding) { int k = 0; for (int i = 0; i < b.n; i++) if (!(b.e[i].is_rest && b.e[i].whole_rest)) b.e[k++] = b.e[i]; b.n = k; }
            bar_count(&b);
            int kept = common_notes(&old, &b);
            /* a bar that is too short must not lose notes; one that is too long may have had a note
               too many (one that is not there, or another voice's) */
            int least = old.total > c->want ? old.sounded - 1 - old.sounded / 8 : old.sounded;
            int good = split < 2 && b.n && b.total == c->want && b.sounded >= least && b.sounded > 0 && kept * 4 >= old.sounded * 3;
            if (dbg()) {
                fprintf(stderr, "bar %d reading %d (%.0f px):%s total %g want %g, %d notes (had %d, %d in common)%s:", m + 1, v, SIZE[v % 3], split == 2 ? " split" : "",
                        b.total / (double)TPQ, c->want / (double)TPQ, b.sounded, old.sounded, kept, good ? " FITS" : "");
                for (int i = 0; i < b.n; i++) fprintf(stderr, " %d/%g", top_pitch(&b.e[i]), b.e[i].dur / (double)TPQ);
                fprintf(stderr, "\n");
            }
            if (v == 0) { free(first.e); first = b; first.e = malloc(sizeof(Ev) * (b.n + 1)); memcpy(first.e, b.e, sizeof(Ev) * b.n); }
            else if (v < 3 && !same_bar(&first, &b)) differ = 1;
            /* the same wrong answer at every size: a clean page that this bar's rhythm is too much for */
            if (v == 2 && !differ && !good) { free(b.e); break; }
            if (!good) { free(b.e); continue; }
            int k = 0; while (k < nc && !same_bar(&cand[k], &b)) k++;
            if (k < nc) { free(b.e); if (++cand[k].votes >= 3) break; }
            else cand[nc++] = b;
        }
        int best = -1;
        for (int k = 0; k < nc; k++) if (best < 0 || cand[k].votes > cand[best].votes) best = k;
        free(first.e);
        /* dropping a note takes a second reading that says so */
        if (best >= 0 && cand[best].sounded < old.sounded && cand[best].votes < 2) best = -1;
        if (best >= 0) {
            int nn = cand[best].n, no = old.n, tail = l->n - (la + 1);
            /* room for the change, then the bar */
            Ev dummy = {0};
            for (int k = no; k < nn; k++) evlist_add(l, dummy);
            memmove(&l->e[f + nn], &l->e[la + 1], sizeof(Ev) * tail);
            memcpy(&l->e[f], cand[best].e, sizeof(Ev) * nn);
            l->n = f + nn + tail;
            fixed++;
        } else if (q->kind == 0) {
            int nn = join_voices(&l->e[f], old.n, c->want, d);
            if (nn) {
                memmove(&l->e[f + nn], &l->e[la + 1], sizeof(Ev) * (l->n - la - 1));
                l->n -= old.n - nn;
                fixed++;
                if (dbg()) fprintf(stderr, "bar %d: two voices joined\n", m + 1);
            }
        }
        for (int k = 0; k < nc; k++) free(cand[k].e);
    }
    sc_progress_bars = 0;
    score_free(&t);
    return fixed;
}
