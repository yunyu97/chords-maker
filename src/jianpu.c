/* jianpu.c - reader for numbered musical notation (简谱).
 *
 * Digits 1-7 are scale degrees of the key named in the header ("1=G"), 0 is a rest.
 * Dots above/below raise/lower an octave, each underline halves the value,
 * a dash after a note adds one beat, a dot to the right adds half the value,
 * "#" / "b" before a digit raise/lower it, vertical strokes are bar lines.
 */
#include "ocr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static const int DIGITS[] = {'0','1','2','3','4','5','6','7'};
static const int MAJOR[8] = {0, 0, 2, 4, 5, 7, 9, 11};

typedef struct { int k; double cx, cy; int h; int digit; float dist; } JD;

static int jd_cmp(const void *a, const void *b) { const JD *x = a, *y = b; return x->cx < y->cx ? -1 : x->cx > y->cx; }

int jianpu_base_pitch(int tonic_pc) { return 60 + tonic_pc - (tonic_pc > 7 ? 12 : 0); }

static int fifths_of_major(int pc) { for (int f = -6; f <= 6; f++) if (fifths_to_major_tonic(f) == pc) return f; return 0; }

int jianpu_read_page(const Bin *b, int page, Score *s) {
    if (!ocr_init()) return 0;
    Comp *c; int *labels;
    int nc = bin_components(b, &c, &labels);
    if (nc < 8) { free(c); free(labels); return 0; }
    /* 1. digit-like components */
    JD *jd = malloc(sizeof(JD) * nc); int n = 0;
    int maxh = b->h / 12;
    for (int k = 0; k < nc; k++) {
        int w = c[k].x1 - c[k].x0 + 1, h = c[k].y1 - c[k].y0 + 1;
        if (h < 10 || h > maxh || w > h || w * 6 < h) continue;
        int ids[1] = {c[k].id}; float d;
        int cp = ocr_best_class(b, labels, c[k].x0, c[k].y0, c[k].x1, c[k].y1, ids, 1, DIGITS, 8, &d);
        if (cp < 0 || d > 34) continue;
        jd[n].k = k; jd[n].cx = (c[k].x0 + c[k].x1) / 2.0; jd[n].cy = (c[k].y0 + c[k].y1) / 2.0; jd[n].h = h;
        jd[n].digit = cp - '0'; jd[n].dist = d; n++;
    }
    if (n < 8) { free(jd); free(c); free(labels); return 0; }
    /* typical digit height */
    int *hs = malloc(sizeof(int) * n);
    for (int i = 0; i < n; i++) hs[i] = jd[i].h;
    for (int i = 1; i < n; i++) { int v = hs[i], j = i; while (j > 0 && hs[j - 1] > v) { hs[j] = hs[j - 1]; j--; } hs[j] = v; }
    int hd = hs[n / 2];
    free(hs);
    /* 2. rows of digits */
    double rowy[256]; int rown[256], nrow = 0;
    for (int i = 0; i < n; i++) {
        if (abs(jd[i].h - hd) > hd * 0.25) continue;
        int r = -1;
        for (int q = 0; q < nrow; q++) if (fabs(rowy[q] - jd[i].cy) < hd * 0.45) { r = q; break; }
        if (r < 0 && nrow < 256) { r = nrow++; rowy[r] = jd[i].cy; rown[r] = 0; }
        if (r >= 0) { rowy[r] = (rowy[r] * rown[r] + jd[i].cy) / (rown[r] + 1); rown[r]++; }
    }
    /* sort rows top to bottom */
    for (int a = 1; a < nrow; a++) { double y = rowy[a]; int cnt = rown[a], j = a; while (j > 0 && rowy[j - 1] > y) { rowy[j] = rowy[j - 1]; rown[j] = rown[j - 1]; j--; } rowy[j] = y; rown[j] = cnt; }
    /* a text line (the title) has a few digit-like letters among many others: a music row is
       mostly digits (bar lines are taller, dashes and dots smaller) */
    for (int r = 0; r < nrow; r++) {
        if (rown[r] < 4) continue;
        int all = 0;
        for (int k = 0; k < nc; k++) {
            int h = c[k].y1 - c[k].y0 + 1;
            double cy = (c[k].y0 + c[k].y1) / 2.0;
            if (h < 0.55 * hd || h > 1.4 * hd || fabs(cy - rowy[r]) > 0.45 * hd) continue;
            all++;
        }
        if (rown[r] < 0.6 * all) {
            if (getenv("SC_DEBUG")) fprintf(stderr, "jianpu: row y%.0f is text (%d digit-like of %d)\n", rowy[r], rown[r], all);
            rown[r] = 0;
        }
    }
    int nmusic = 0; for (int r = 0; r < nrow; r++) if (rown[r] >= 4) nmusic++;
    if (getenv("SC_DEBUG")) { fprintf(stderr, "jianpu: %d digit-like comps, hd=%d, rows:", n, hd); for (int r = 0; r < nrow; r++) fprintf(stderr, " y%.0f(%d)", rowy[r], rown[r]); fprintf(stderr, "\n"); }
    if (nmusic == 0) { free(jd); free(c); free(labels); return 0; }

    /* 3. header: "1=X" and "n/m" above the first music row */
    int tonic = 0, have_key = 0, ts_num = 0, ts_den = 0;
    double first_music = 1e9; for (int r = 0; r < nrow; r++) if (rown[r] >= 4) { first_music = rowy[r]; break; }
    {
        /* text lines above the music (the header uses smaller digits than the notes) */
        double hy[64]; int nhy = 0;
        for (int k = 0; k < nc; k++) {
            double cy = (c[k].y0 + c[k].y1) / 2.0; int h = c[k].y1 - c[k].y0 + 1;
            if (cy > first_music - 0.8 * hd || h < 0.4 * hd || h > 1.6 * hd) continue;
            int f = -1; for (int q = 0; q < nhy; q++) if (fabs(hy[q] - cy) < 0.5 * h) f = q;
            if (f < 0 && nhy < 64) hy[nhy++] = cy;
        }
        if (getenv("SC_DEBUG")) { fprintf(stderr, "header lines:"); for (int r = 0; r < nhy; r++) fprintf(stderr, " %.0f", hy[r]); fprintf(stderr, "\n"); }
        for (int r = 0; r < nhy && !(have_key && ts_num); r++) {
            double rowc = hy[r];
            /* components on this line, by x */
            int idx[128], m = 0;
            for (int k = 0; k < nc && m < 128; k++) {
                double cy = (c[k].y0 + c[k].y1) / 2.0;
                if (fabs(cy - rowc) < hd * 0.6 && c[k].y1 - c[k].y0 < hd * 1.6) idx[m++] = k;
            }
            for (int a = 1; a < m; a++) { int v = idx[a], j = a; while (j > 0 && c[idx[j - 1]].x0 > c[v].x0) { idx[j] = idx[j - 1]; j--; } idx[j] = v; }
            for (int a = 0; a + 2 < m; a++) {
                const Comp *one = &c[idx[a]];
                int ids[1] = {one->id}; float d1;
                int cp = ocr_best_class(b, labels, one->x0, one->y0, one->x1, one->y1, ids, 1, DIGITS, 8, &d1);
                if (getenv("SC_DEBUG")) fprintf(stderr, "  header comp %d,%d %dx%d -> %c (%.1f)\n", one->x0, one->y0, one->x1 - one->x0 + 1, one->y1 - one->y0 + 1, cp, d1);
                if (cp != '1' || d1 > 45) continue;
                /* '=' : two flat bars next */
                const Comp *e1 = &c[idx[a + 1]];
                int w1 = e1->x1 - e1->x0 + 1, h1 = e1->y1 - e1->y0 + 1;
                if (!(w1 * 10 > 13 * h1)) continue;   /* "=" (its bars may merge in a blurry scan) */
                int nx = a + 2;
                if (nx < m) { const Comp *e2 = &c[idx[nx]]; if (e2->y1 - e2->y0 + 1 < w1 / 2 && abs(e2->x0 - e1->x0) < w1 / 2) nx++; }
                int acc = 0;
                for (int t = nx; t < m && t <= nx + 1; t++) {
                    const Comp *L = &c[idx[t]];
                    static const int LET[] = {'A','B','C','D','E','F','G','#','b',0x266F,0x266D};
                    int lid[1] = {L->id}; float dl;
                    int lc = ocr_best_class(b, labels, L->x0, L->y0, L->x1, L->y1, lid, 1, LET, 11, &dl);
                    if (lc == '#' || lc == 0x266F) { acc = 1; continue; }
                    if (lc == 'b' || lc == 0x266D) { acc = -1; continue; }
                    static const int PC[7] = {9, 11, 0, 2, 4, 5, 7};
                    tonic = (PC[lc - 'A'] + acc + 12) % 12; have_key = 1;
                    /* "b" written after the letter (e.g. Bb) */
                    if (t + 1 < m) {
                        const Comp *A2 = &c[idx[t + 1]];
                        int aid[1] = {A2->id}; float da;
                        static const int AC[] = {'b', 0x266D, '#', 0x266F};
                        int ac = ocr_best_class(b, labels, A2->x0, A2->y0, A2->x1, A2->y1, aid, 1, AC, 4, &da);
                        if (da < 20 && A2->x0 - L->x1 < hd * 0.3) tonic = (tonic + ((ac == '#' || ac == 0x266F) ? 1 : -1) + 12) % 12;
                    }
                    break;
                }
                if (have_key) break;
            }
            /* time signature "n/m" */
            for (int a = 0; a + 2 < m; a++) {
                const Comp *p0 = &c[idx[a]], *p1 = &c[idx[a + 1]], *p2 = &c[idx[a + 2]];
                int w1 = p1->x1 - p1->x0 + 1, h1 = p1->y1 - p1->y0 + 1;
                if (!(h1 > w1 && h1 > hd * 0.6)) continue;
                static const int SL[] = {'/'};
                int sid[1] = {p1->id}; float ds;
                ocr_best_class(b, labels, p1->x0, p1->y0, p1->x1, p1->y1, sid, 1, SL, 1, &ds);
                if (ds > 45) continue;
                float d0, d2;
                int i0[1] = {p0->id}, i2[1] = {p2->id};
                int a0 = ocr_best_digit(b, labels, p0->x0, p0->y0, p0->x1, p0->y1, i0, 1, &d0);
                int a2 = ocr_best_digit(b, labels, p2->x0, p2->y0, p2->x1, p2->y1, i2, 1, &d2);
                if (d0 < 45 && d2 < 45 && (a2 == 2 || a2 == 4 || a2 == 8)) { ts_num = a0; ts_den = a2; break; }
            }
        }
    }
    int base = jianpu_base_pitch(tonic);
    if (!have_key) score_warn(s, "no \"1=\" key found in the header; assuming 1=C");
    /* 4. every music row */
    EvList ev = {0};
    int beat = TPQ * 4 / (ts_den ? ts_den : 4);
    for (int r = 0; r < nrow; r++) {
        if (rown[r] < 4) continue;
        double cy = rowy[r];
        /* digits of the row */
        JD *rd = malloc(sizeof(JD) * n); int m = 0;
        for (int i = 0; i < n; i++) if (fabs(jd[i].cy - cy) < hd * 0.45 && abs(jd[i].h - hd) <= hd * 0.3) rd[m++] = jd[i];
        qsort(rd, m, sizeof(JD), jd_cmp);
        /* other marks near the row */
        typedef struct { double x0, x1, y; int kind; } Mark;   /* 1 underline, 2 dash, 3 dot, 4 bar */
        Mark *mk = malloc(sizeof(Mark) * nc); int nmk = 0;
        for (int k = 0; k < nc; k++) {
            const Comp *q = &c[k];
            int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
            double qy = (q->y0 + q->y1) / 2.0;
            if (qy < cy - 1.8 * hd || qy > cy + 1.9 * hd) continue;
            if (h <= hd * 0.22 && w >= hd * 0.35) {
                if (qy > cy + 0.45 * hd) { mk[nmk].kind = 1; }
                else if (fabs(qy - cy) < 0.3 * hd) mk[nmk].kind = 2;
                else continue;
                mk[nmk].x0 = q->x0; mk[nmk].x1 = q->x1; mk[nmk].y = qy; nmk++;
            } else if (w <= hd * 0.4 && h <= hd * 0.4 && w >= hd * 0.08 && h >= hd * 0.08 && w * 2 >= h && h * 2 >= w && q->area > 0.45 * w * h) {
                mk[nmk].kind = 3; mk[nmk].x0 = q->x0; mk[nmk].x1 = q->x1; mk[nmk].y = qy; nmk++;
            } else if (h >= hd * 1.1 && w <= hd * 0.35 && q->y0 < cy && q->y1 > cy && q->area > 0.6 * w * h) {
                mk[nmk].kind = 4; mk[nmk].x0 = q->x0; mk[nmk].x1 = q->x1; mk[nmk].y = qy; nmk++;
            }
        }
        /* walk left to right */
        int nexti = 0;
        double row_bars[128]; int nb = 0;
        for (int t = 0; t < nmk; t++) if (mk[t].kind == 4 && nb < 128) row_bars[nb++] = (mk[t].x0 + mk[t].x1) / 2;
        for (int a = 1; a < nb; a++) { double v = row_bars[a]; int j = a; while (j > 0 && row_bars[j - 1] > v) { row_bars[j] = row_bars[j - 1]; j--; } row_bars[j] = v; }
        int bi = 0;
        for (int i = 0; i < m; i++) {
            const JD *g = &rd[i];
            const Comp *q = &c[g->k];
            while (bi < nb && row_bars[bi] < g->cx) { Ev e = {0}; e.barline = 1; e.x = row_bars[bi]; evlist_add(&ev, e); bi++; }
            double dw = q->x1 - q->x0 + 1;
            int ul = 0, octave = 0, augdot = 0, dashes = 0;
            double ul_y[4]; int nul = 0;
            double lowest = q->y1;
            for (int t = 0; t < nmk; t++) {
                const Mark *k2 = &mk[t];
                if (k2->kind == 1 && k2->x0 <= g->cx && k2->x1 >= g->cx) {
                    int dup = 0; for (int u = 0; u < nul; u++) if (fabs(ul_y[u] - k2->y) < hd * 0.08) dup = 1;
                    if (!dup && nul < 4) { ul_y[nul++] = k2->y; if (k2->y > lowest) lowest = k2->y; }
                }
            }
            ul = nul;
            double nextx = (i + 1 < m) ? rd[i + 1].cx : 1e9;
            double barx = bi < nb ? row_bars[bi] : 1e9;
            double limit = nextx < barx ? nextx : barx;
            for (int t = 0; t < nmk; t++) {
                const Mark *k2 = &mk[t];
                double mx = (k2->x0 + k2->x1) / 2;
                if (k2->kind == 3) {
                    if (fabs(mx - g->cx) < (dw * 0.6 > 0.35 * hd ? dw * 0.6 : 0.35 * hd)) {
                        if (k2->y < q->y0 && k2->y > q->y0 - 1.3 * hd) octave++;
                        else if (k2->y > lowest && k2->y < lowest + 1.3 * hd) octave--;
                    } else if (mx > q->x1 && mx < q->x1 + 0.9 * hd && mx < limit && fabs(k2->y - (cy - 0.1 * hd)) < 0.4 * hd) augdot = 1;
                } else if (k2->kind == 2 && mx > q->x1 && mx < limit) dashes++;
            }
            /* accidental: a small glyph just left of the digit, raised */
            int acc = 0;
            for (int k = 0; k < nc; k++) {
                const Comp *a = &c[k];
                if (a->x1 >= q->x0 || a->x1 < q->x0 - 0.7 * hd) continue;
                int ah = a->y1 - a->y0 + 1;
                if (ah < hd * 0.35 || ah > hd * 0.95) continue;
                if ((a->y0 + a->y1) / 2.0 > cy || a->y1 < q->y0 || a->y0 < q->y0 - 0.6 * hd) continue;
                static const int AC[] = {'#', 'b', 0x266F, 0x266D};
                int aid[1] = {a->id}; float da;
                int ac = ocr_best_class(b, labels, a->x0, a->y0, a->x1, a->y1, aid, 1, AC, 4, &da);
                if (getenv("SC_DEBUG")) fprintf(stderr, "   acc cand %d,%d %dx%d cls=%d d=%.1f (hd=%d)\n", a->x0, a->y0, a->x1 - a->x0 + 1, ah, ac, da, hd);
                if (da < 22) acc = (ac == '#' || ac == 0x266F) ? 1 : -1;
            }
            int dur = beat;
            for (int u = 0; u < ul; u++) dur /= 2;
            if (augdot) dur = dur * 3 / 2;
            dur += dashes * beat;
            if (getenv("SC_DEBUG")) fprintf(stderr, "  jp digit %d (d=%.1f) x=%.0f ul=%d oct=%d dot=%d dash=%d acc=%d\n", g->digit, g->dist, g->cx, ul, octave, augdot, dashes, acc);
            Ev e = {0};
            e.x = g->cx; e.dur = dur;
            if (g->digit == 0) e.is_rest = 1;
            else { e.npitch = 1; e.pitch[0] = base + MAJOR[g->digit] + acc + 12 * octave; }
            e.box.page = page; e.box.x = q->x0; e.box.y = q->y0; e.box.w = q->x1 - q->x0 + 1; e.box.h = q->y1 - q->y0 + 1;
            evlist_add(&ev, e);
            (void)nexti;
        }
        while (bi < nb) { Ev e = {0}; e.barline = 1; e.x = row_bars[bi]; evlist_add(&ev, e); bi++; }
        /* the end of a row is a bar line in practice */
        if (ev.n && !ev.e[ev.n - 1].barline) { Ev e = {0}; e.barline = 1; evlist_add(&ev, e); }
        free(rd); free(mk);
    }
    /* ties between equal notes: thin arcs above the row */
    StaffHeader hdr = {fifths_of_major(tonic), 1, ts_num ? ts_num : 4, ts_den ? ts_den : 4, ts_num > 0};
    s->src = SRC_JIANPU;
    Anchor *anc = NULL; int nanc = 0;
    events_to_score(s, &ev, 1, &hdr, &anc, &nanc);
    /* play lines, one per row: the anchors come row after row, x jumps back at a new row */
    {
        float *px = malloc(sizeof(float) * (nanc + 1)); int *pt = malloc(sizeof(int) * (nanc + 1));
        int np = 0, row = 0;
        double rows[256]; int nr = 0;
        for (int r = 0; r < nrow; r++) if (rown[r] >= 4 && nr < 256) rows[nr++] = rowy[r];
        for (int k = 0; k <= nanc; k++) {
            if (k == nanc || (np > 0 && anc[k].x < px[np - 1] - b->w * 0.3)) {
                if (row < nr) score_add_playline(s, page, (float)(rows[row] - 1.7 * hd), (float)(rows[row] + 1.7 * hd), (float)hd, px, pt, np);
                row++; np = 0;
                if (k == nanc) break;
            }
            if (np > 0 && anc[k].x < px[np - 1]) continue;
            px[np] = (float)anc[k].x; pt[np] = anc[k].tick; np++;
        }
        free(px); free(pt); free(anc);
    }
    if (have_key) { s->key_fifths = fifths_of_major(tonic); }
    /* chord names above the rows */
    for (int r = 0; r < nrow; r++) {
        if (rown[r] < 4) continue;
        OcrWord w[64];
        int nw = ocr_chords_in_rect(b, c, nc, labels, 0, (int)(rowy[r] - 3.2 * hd), b->w - 1, (int)(rowy[r] - 1.0 * hd), (int)(1.6 * hd), w, 64);
        for (int k = 0; k < nw; k++) {
            int best = -1; double bd = 1e9;
            for (int q = 0; q < s->nnotes; q++) {
                if (fabs(s->notes[q].box.y - rowy[r]) > hd) continue;
                double dx = abs(s->notes[q].box.x - w[k].x0);
                if (dx < bd) { bd = dx; best = q; }
            }
            if (best < 0) continue;
            ChordSym *cs = score_add_chord(s);
            cs->start = s->notes[best].start; cs->chord = w[k].chord;
            snprintf(cs->text, sizeof cs->text, "%s", w[k].text);
            cs->box.page = page; cs->box.x = w[k].x0; cs->box.y = w[k].y0; cs->box.w = w[k].x1 - w[k].x0; cs->box.h = w[k].y1 - w[k].y0;
        }
    }
    free(ev.e); free(jd); free(c); free(labels);
    return s->nnotes > 0;
}
