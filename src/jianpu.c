/* jianpu.c - reader for numbered musical notation (简谱).
 *
 * Digits 1-7 are scale degrees of the key named in the header ("1=G"), 0 is a rest.
 * Dots above/below raise/lower an octave, each underline halves the value,
 * a dash after a note adds one beat, a dot to the right adds half the value,
 * "#" / "b" before a digit raise/lower it, vertical strokes are bar lines.
 */
#include "ocr.h"
#include "roadmarks.h"
#include "pick.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static const int DIGITS[] = {'0','1','2','3','4','5','6','7'};
static const int MAJOR[8] = {0, 0, 2, 4, 5, 7, 9, 11};

typedef struct { int k; double cx, cy; int h; int digit; float dist; int x0, x1; } JD;   /* x0..x1: this digit's columns */

static int jd_cmp(const void *a, const void *b) { const JD *x = a, *y = b; return x->cx < y->cx ? -1 : x->cx > y->cx; }

int jianpu_base_pitch(int tonic_pc) { return 60 + tonic_pc - (tonic_pc > 7 ? 12 : 0); }

static int fifths_of_major(int pc) { for (int f = -6; f <= 6; f++) if (fifths_to_major_tonic(f) == pc) return f; return 0; }

/* Underlines and an octave dot that touch each other or the lyrics are no shapes of their own:
   follow the ink straight down from a digit. ys gets the heights of the underlines; returns
   how many there are. */
static int trace_underlines(const Bin *b, int x0, int x1, int cx, int y1, int hd, double *ys, int max) {
    int n = 0, y = y1 + 1, last = y1, from = x0 + (x1 - x0) / 6, to = x1 - (x1 - x0) / 6;
    double thick = 0.16 * hd > 3 ? 0.16 * hd : 3;
    while (n < max && y <= last + (n ? 0.36 : 0.42) * hd && y < b->h) {
        int l, r, full = 1;
        for (int x = from; x <= to && full; x++) if (!bin_get(b, x, y)) full = 0;
        if (!full || hrun_len(b, cx, y, &l, &r) < 0.6 * hd || r - l > 8 * hd) { y++; continue; }   /* (a very long line is an ending bracket) */
        int top = y;
        while (y < b->h) { int f2 = 1; for (int x = from; x <= to && f2; x++) if (!bin_get(b, x, y)) f2 = 0; if (!f2) break; y++; }
        if (y - top > thick) break;   /* a black area, not a line */
        ys[n++] = (top + y - 1) / 2.0; last = y - 1;
    }
    return n;
}

/* a round dot hanging right under height last: rows of a dot's width, centred under the digit,
   before the ink ends or widens into the lyric below */
static int trace_dot(const Bin *b, int cx, int last, int hd, double maxgap) {
    int rows = 0, widest = 0, begun = 0;
    for (int y = last + 1; y <= last + (0.45 + maxgap) * hd && y < b->h; y++) {
        int l, r, near = -1;
        for (int k = 0; k <= 0.08 * hd + 1 && near < 0; k++) { if (bin_get(b, cx + k, y)) near = cx + k; else if (bin_get(b, cx - k, y)) near = cx - k; }
        if (near < 0) { if (begun || y > last + 1 + maxgap * hd) break; continue; }
        int w = hrun_len(b, near, y, &l, &r);
        if (w > 0.4 * hd) { if (begun || y > last + 4) break; continue; }   /* the lower edge of the underline; later on the lyric */
        begun = 1;
        if (w < 0.19 * hd || w > 0.33 * hd || fabs((l + r) / 2.0 - cx) > 0.08 * hd + 0.5) continue;   /* pinched where it meets the underline, or a thin stroke */
        rows++; if (w > widest) widest = w;
    }
    return rows >= 0.12 * hd && widest >= 0.225 * hd;
}

/* what has been read so far, over all pages */
typedef struct { int page; double y, hd; } JRow;
typedef struct { int row; TabPick p; } JPick;
typedef struct { int row, tab; OcrWord w; } JChord;   /* tab: over a TAB staff that stands above the row */
struct JianpuDoc {
    EvList *rows; JRow *info; int nrows, cap;      /* one event list per row of music */
    PendMark pm[1024]; int npm;                    /* repeat endings, D.C. and so on; list = row */
    JChord *chords; int nchords, capchords;        /* chord names above the rows */
    JPick *picks; int npicks, cappicks;            /* the picking on the TAB above a row */
    int have_key, tonic, ts_num, ts_den, tempo;    /* from the header, normally on the first page only */
    int repeat_next;                               /* a "|:" at the end of a row belongs to the next one */
};

JianpuDoc *jianpu_begin(void) { return calloc(1, sizeof(JianpuDoc)); }

/* how many notes of about digit height hd stand in rows that are mostly digits; a row of the same
   sign over and over (open-string circles, chord letters) is no melody */
static int digits_in_rows(const JD *jd, int n, const Comp *c, int nc, int hd) {
    double seen[256]; int nseen = 0, total = 0;
    for (int i = 0; i < n; i++) {
        if (abs(jd[i].h - hd) > hd * 0.12) continue;
        int old = 0;
        for (int q = 0; q < nseen; q++) if (fabs(seen[q] - jd[i].cy) < 0.45 * hd) old = 1;
        if (old || nseen == 256) continue;
        seen[nseen++] = jd[i].cy;
        int dig = 0, all = 0, cnt[10] = {0}, kinds = 0, notes = 0;
        for (int k = 0; k < n; k++) if (abs(jd[k].h - hd) <= hd * 0.25 && fabs(jd[k].cy - jd[i].cy) < 0.45 * hd) { dig++; cnt[jd[k].digit]++; }
        for (int v = 1; v < 10; v++) { notes += cnt[v]; kinds += cnt[v] > 0; }
        if (dig < 4 || kinds < 2) continue;
        for (int k = 0; k < nc; k++) {
            int h = c[k].y1 - c[k].y0 + 1;
            if (h >= 0.55 * hd && h <= 1.4 * hd && fabs((c[k].y0 + c[k].y1) / 2.0 - jd[i].cy) <= 0.45 * hd) all++;
        }
        if (dig >= 0.6 * all) total += notes;
    }
    return total;
}

int jianpu_read_page(const Bin *b, int page, JianpuDoc *doc, Score *s) {
    if (!ocr_init()) return 0;
    Comp *c; int *labels;
    int nc = bin_components(b, &c, &labels);
    if (nc < 8) { free(c); free(labels); return 0; }
    /* 1. digit-like components */
    JD *jd = malloc(sizeof(JD) * nc); int n = 0;
    int maxh = b->h / 12;
    /* the numbers on TAB lines are frets, not notes */
    Staff ts[64]; int nts = find_staves(b, ts, 64);
    for (int k = 0; k < nc; k++) {
        int w = c[k].x1 - c[k].x0 + 1, h = c[k].y1 - c[k].y0 + 1;
        if (h < 10 || h > maxh || w > h || w * 6 < h) continue;
        int fret = 0;
        for (int q = 0; q < nts && !fret; q++) {
            double cy = (c[k].y0 + c[k].y1) / 2.0;
            fret = ts[q].nlines == 6 && cy > ts[q].y[0] - 0.6 * ts[q].d && cy < ts[q].y[5] + 0.6 * ts[q].d;
        }
        if (fret) continue;
        int ids[1] = {c[k].id}; float d;
        int cp = ocr_best_class(b, labels, c[k].x0, c[k].y0, c[k].x1, c[k].y1, ids, 1, DIGITS, 8, &d);
        if (cp < 0 || d > 34) continue;
        jd[n].k = k; jd[n].cx = (c[k].x0 + c[k].x1) / 2.0; jd[n].cy = (c[k].y0 + c[k].y1) / 2.0; jd[n].h = h; jd[n].x0 = c[k].x0; jd[n].x1 = c[k].x1;
        jd[n].digit = cp - '0'; jd[n].dist = d; n++;
    }
    if (n < 8) { free(jd); free(c); free(labels); return 0; }
    /* typical digit height */
    int *hs = malloc(sizeof(int) * n);
    for (int i = 0; i < n; i++) hs[i] = jd[i].h;
    for (int i = 1; i < n; i++) { int v = hs[i], j = i; while (j > 0 && hs[j - 1] > v) { hs[j] = hs[j - 1]; j--; } hs[j] = v; }
    int hd = hs[n / 2];
    /* on song sheets with TAB, other print may outnumber the notes (chord letters: a "G" looks like
       a "6"): another height may give far more digits in proper rows */
    int with_tab = 0;
    for (int q = 0; q < nts; q++) if (ts[q].nlines == 6) with_tab = 1;
    if (with_tab) {
        int base = digits_in_rows(jd, n, c, nc, hd), most = base, alt = hd;
        for (int i = 0; i < n; i++) {
            if (i && hs[i] == hs[i - 1]) continue;
            int v = digits_in_rows(jd, n, c, nc, hs[i]);
            if (v > most) { most = v; alt = hs[i]; }
        }
        if (most > 1.5 * base && most >= 8) {
            if (getenv("SC_DEBUG")) fprintf(stderr, "jianpu: digit height %d (%d digits in rows) instead of %d (%d)\n", alt, most, hd, base);
            hd = alt;
        }
    }
    free(hs);
    /* a plain "1" (a stem with a small flag) of some fonts matches the templates poorly: a narrow
       shape of digit height with one straight stroke from top to bottom */
    for (int k = 0; k < nc; k++) {
        int w = c[k].x1 - c[k].x0 + 1, h = c[k].y1 - c[k].y0 + 1;
        if (abs(h - hd) > hd * 0.12 || w > 0.85 * h || w * 6 < h) continue;
        int taken = 0; for (int i = 0; i < n; i++) if (jd[i].k == k) taken = 1;
        if (taken) continue;
        if (w > 0.45 * h) {
            /* likewise a "6" with a straight slanting stem: one loop, in the lower half */
            int ids6[1] = {c[k].id}; float d6;
            if (ocr_best_class(b, labels, c[k].x0, c[k].y0, c[k].x1, c[k].y1, ids6, 1, DIGITS, 8, &d6) == '6' && d6 <= 48) {
                Comp *hl; int nh = bin_holes(b, c[k].x0, c[k].y0, c[k].x1, c[k].y1, &hl), loops = 0, lower = 0;
                for (int z = 0; z < nh; z++) if (hl[z].area >= 0.03 * w * h) { loops++; if (hl[z].y0 > c[k].y0 + 0.35 * h) lower = 1; }
                free(hl);
                if (loops == 1 && lower) {
                    jd = realloc(jd, sizeof(JD) * (n + 1));
                    jd[n].k = k; jd[n].cx = (c[k].x0 + c[k].x1) / 2.0; jd[n].cy = (c[k].y0 + c[k].y1) / 2.0; jd[n].h = h; jd[n].x0 = c[k].x0; jd[n].x1 = c[k].x1;
                    jd[n].digit = 6; jd[n].dist = d6; n++;
                    continue;
                }
            }
        }
        if (w > 0.6 * h) continue;
        int full = 0, low_ink = 0;
        for (int x = c[k].x0; x <= c[k].x1; x++) {
            int ink = 0, lo = 0;
            for (int y = c[k].y0; y <= c[k].y1; y++) if (labels[(size_t)y * b->w + x] == c[k].id) { ink++; if (y > c[k].y0 + 0.5 * h && y < c[k].y1 - 0.15 * h) lo++; }
            if (ink >= 0.85 * h) full++; else low_ink += lo;
        }
        if (!full || full > 0.3 * h || low_ink > 0.06 * h * w) continue;   /* only the stroke in the lower half */
        int ids[1] = {c[k].id}; float d;
        int cp = ocr_best_class(b, labels, c[k].x0, c[k].y0, c[k].x1, c[k].y1, ids, 1, DIGITS, 8, &d);
        if (cp != '1' && cp != '7') continue;
        if (getenv("SC_DEBUG")) fprintf(stderr, "jianpu: plain 1 at %d,%d (%c %.1f)\n", c[k].x0, c[k].y0, cp, d);
        jd = realloc(jd, sizeof(JD) * (n + 1));
        jd[n].k = k; jd[n].cx = (c[k].x0 + c[k].x1) / 2.0; jd[n].cy = (c[k].y0 + c[k].y1) / 2.0; jd[n].h = h; jd[n].x0 = c[k].x0; jd[n].x1 = c[k].x1;
        jd[n].digit = 1; jd[n].dist = d; n++;
    }
    /* digits printed touching each other ("565" in a bold font) form one wide shape: cut it at its
       thinnest columns into digit-wide pieces and read each */
    {
        int *ws = malloc(sizeof(int) * n), nw2 = 0;
        for (int i = 0; i < n; i++) if (abs(jd[i].h - hd) <= hd * 0.25 && jd[i].digit != 1) ws[nw2++] = jd[i].x1 - jd[i].x0 + 1;
        for (int i = 1; i < nw2; i++) { int v = ws[i], j = i; while (j > 0 && ws[j - 1] > v) { ws[j] = ws[j - 1]; j--; } ws[j] = v; }
        int dw = nw2 ? ws[nw2 / 2] : hd * 2 / 3;
        free(ws);
        int n0 = n;
        for (int k = 0; k < nc; k++) {
            int w = c[k].x1 - c[k].x0 + 1, h = c[k].y1 - c[k].y0 + 1;
            if (abs(h - hd) > hd * 0.25 || w < dw * 1.6 || w > dw * 4.6) continue;
            int taken = 0; for (int i = 0; i < n0; i++) if (jd[i].k == k) taken = 1;
            if (taken) continue;
            int parts = (int)(w / (double)dw + 0.5);
            if (parts < 2 || parts > 4) continue;
            int cut[5]; cut[0] = c[k].x0; cut[parts] = c[k].x1 + 1;
            for (int p = 1; p < parts; p++) {
                int mid = c[k].x0 + w * p / parts, best = mid, mn = 1 << 30;
                for (int x = mid - dw / 3; x <= mid + dw / 3; x++) {
                    int ink = 0; for (int y = c[k].y0; y <= c[k].y1; y++) ink += labels[(size_t)y * b->w + x] == c[k].id;
                    if (ink < mn) { mn = ink; best = x; }
                }
                cut[p] = best;
            }
            JD tmp[4]; int ok = 1;
            for (int p = 0; p < parts && ok; p++) {
                int ids[1] = {c[k].id}; float d;
                int cp = ocr_best_class(b, labels, cut[p], c[k].y0, cut[p + 1] - 1, c[k].y1, ids, 1, DIGITS, 8, &d);
                if (cp < 0 || d > 38) ok = 0;
                tmp[p].k = k; tmp[p].x0 = cut[p]; tmp[p].x1 = cut[p + 1] - 1; tmp[p].cx = (cut[p] + cut[p + 1] - 1) / 2.0;
                tmp[p].cy = (c[k].y0 + c[k].y1) / 2.0; tmp[p].h = h; tmp[p].digit = cp - '0'; tmp[p].dist = d;
            }
            if (getenv("SC_DEBUG")) fprintf(stderr, "jianpu: touching digits at %d,%d %dx%d in %d parts: %s\n", c[k].x0, c[k].y0, w, h, parts, ok ? "read" : "not digits");
            if (!ok) continue;
            jd = realloc(jd, sizeof(JD) * (n + parts));
            for (int p = 0; p < parts; p++) jd[n++] = tmp[p];
        }
    }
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
        /* chord letters over a TAB ("G" looks like "6", "D" like "0"): the same sign all along,
           and no bar lines between */
        int cnt[10] = {0}, kinds = 0, over = 0, bars = 0;
        for (int i = 0; i < n; i++) if (abs(jd[i].h - hd) <= hd * 0.25 && fabs(jd[i].cy - rowy[r]) < hd * 0.45) cnt[jd[i].digit]++;
        for (int v = 1; v < 10; v++) kinds += cnt[v] > 0;
        for (int q = 0; q < nts; q++) if (ts[q].nlines == 6 && ts[q].y[0] > rowy[r] && ts[q].y[0] - rowy[r] < 9 * ts[q].d) over = 1;
        for (int k = 0; k < nc; k++)
            if (c[k].y1 - c[k].y0 + 1 > 1.3 * hd && c[k].x1 - c[k].x0 + 1 < 0.3 * hd && c[k].y0 < rowy[r] - 0.4 * hd && c[k].y1 > rowy[r] + 0.4 * hd) bars++;
        if (kinds < 2 && over && !bars) rown[r] = 0;
    }
    int nmusic = 0; for (int r = 0; r < nrow; r++) if (rown[r] >= 4) nmusic++;
    if (getenv("SC_DEBUG")) { fprintf(stderr, "jianpu: %d digit-like comps, hd=%d, rows:", n, hd); for (int r = 0; r < nrow; r++) fprintf(stderr, " y%.0f(%d)", rowy[r], rown[r]); fprintf(stderr, "\n"); }
    if (nmusic == 0) { free(jd); free(c); free(labels); return 0; }

    /* 3. header: "1=X" and "n/m" above the first music row */
    int tonic = 0, have_key = 0, ts_num = 0, ts_den = 0, tempo = 0;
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
        for (int r = 0; r < nhy && !(have_key && ts_num && tempo); r++) {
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
                if (cp != '1' || d1 > 45) {
                    /* a bold serif "1": narrow, with one stroke the full height */
                    int w = one->x1 - one->x0 + 1, h = one->y1 - one->y0 + 1, full = 0;
                    if (w * 2 < h && h > hd * 0.6) {
                        for (int x = one->x0; x <= one->x1; x++) {
                            int n = 0; for (int y = one->y0; y <= one->y1; y++) n += b->b[(size_t)y * b->w + x];
                            if (n >= 0.85 * h) full++;
                        }
                    }
                    if (!full) continue;
                }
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
                    if (dl > 55) break;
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
            /* tempo (a quarter-note sign, "=", then the number): an "=" after a tall mark
               (not after a "1"), then two or three digits */
            for (int a = 1; a + 2 < m && !tempo; a++) {
                const Comp *eq = &c[idx[a]], *pv = &c[idx[a - 1]];
                int w1 = eq->x1 - eq->x0 + 1, h1 = eq->y1 - eq->y0 + 1;
                if (!(w1 > 2 * h1 && h1 < hd * 0.3 && w1 < hd)) continue;
                if (pv->y1 - pv->y0 + 1 < hd * 0.9 || eq->x0 - pv->x1 > hd) continue;
                int t = a + 1;
                if (t < m && c[idx[t]].y1 - c[idx[t]].y0 + 1 < h1 * 2 && abs(c[idx[t]].x0 - eq->x0) < w1 / 2) t++;   /* second bar of "=" */
                int val = 0, nd = 0, lastx = eq->x1;
                for (; t < m && nd < 3; t++) {
                    const Comp *q = &c[idx[t]];
                    if (q->x0 - lastx > hd * 0.6) break;
                    float dq; int iq[1] = {q->id};
                    int dg = ocr_best_digit(b, labels, q->x0, q->y0, q->x1, q->y1, iq, 1, &dq);
                    if (dq > 50 || dg < 0) break;
                    val = val * 10 + dg; nd++; lastx = q->x1;
                }
                if (nd >= 2 && val >= 30 && val <= 300) tempo = val;
            }
            /* time signature stacked: a digit over a short line over a digit */
            for (int a = 0; a < m && !ts_num; a++) {
                const Comp *ln = &c[idx[a]];
                int w = ln->x1 - ln->x0 + 1, h = ln->y1 - ln->y0 + 1;
                if (h > 5 || w < hd * 0.5 || w > hd * 2) continue;
                const Comp *up = NULL, *dn = NULL;
                double lx = (ln->x0 + ln->x1) / 2.0;
                for (int k = 0; k < nc; k++) {
                    const Comp *q = &c[k];
                    int qh = q->y1 - q->y0 + 1;
                    if (q == ln || qh < hd * 0.4 || qh > hd * 1.2 || fabs((q->x0 + q->x1) / 2.0 - lx) > w * 0.5) continue;
                    if (q->y1 < ln->y0 && ln->y0 - q->y1 < hd * 0.5) up = q;
                    if (q->y0 > ln->y1 && q->y0 - ln->y1 < hd * 0.5) dn = q;
                }
                if (!up || !dn) continue;
                float d0, d2; int i0[1] = {up->id}, i2[1] = {dn->id};
                int a0 = ocr_best_digit(b, labels, up->x0, up->y0, up->x1, up->y1, i0, 1, &d0);
                int a2 = ocr_best_digit(b, labels, dn->x0, dn->y0, dn->x1, dn->y1, i2, 1, &d2);
                if (getenv("SC_DEBUG")) fprintf(stderr, "  stacked time signature? %d (%.1f) over %d (%.1f)\n", a0, d0, a2, d2);
                if (d0 < 50 && d2 < 50 && a0 >= 1 && (a2 == 2 || a2 == 4 || a2 == 8)) { ts_num = a0; ts_den = a2; }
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
    /* the header stands on the first page: later pages go on in the same key and metre */
    if (have_key) { if (!doc->have_key) { doc->have_key = 1; doc->tonic = tonic; } }
    else if (doc->have_key) tonic = doc->tonic;
    if (doc->ts_num) { ts_num = doc->ts_num; ts_den = doc->ts_den; }
    else if (ts_num) { doc->ts_num = ts_num; doc->ts_den = ts_den; }
    if (tempo && !doc->tempo) doc->tempo = tempo;
    int base = jianpu_base_pitch(tonic);
    int row0 = doc->nrows;
    /* 4. every music row */
    int beat = TPQ * 4 / (ts_den ? ts_den : 4);
    for (int r = 0; r < nrow; r++) {
        if (rown[r] < 4) continue;
        EvList ev = {0};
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
            if (h <= hd * 0.22 && w >= hd * 0.35 && w <= 8 * hd) {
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
        /* bar lines touching a slur or bracket are not separate shapes: find them as tall
           vertical runs of ink through the row (digits are only one row high) */
        {
            int x0 = 0, run = -1;
            for (int x = 0; x <= b->w; x++) {
                int tall = 0;
                if (x < b->w) {
                    int y = (int)cy, t = y, u = y;
                    if (b->b[(size_t)y * b->w + x]) {
                        while (t > 0 && b->b[(size_t)(t - 1) * b->w + x]) t--;
                        while (u + 1 < b->h && b->b[(size_t)(u + 1) * b->w + x]) u++;
                        tall = (u - t + 1 >= 1.3 * hd && t < cy - 0.55 * hd && u > cy + 0.55 * hd && u - t + 1 < 4 * hd);
                    }
                }
                if (tall && run < 0) { run = 1; x0 = x; }
                else if (!tall && run > 0) {
                    run = -1;
                    int x1 = x - 1;
                    if (x1 - x0 + 1 > hd * 0.35) continue;
                    int have = 0;
                    for (int t = 0; t < nmk; t++) if (mk[t].kind == 4 && mk[t].x0 <= x1 + 2 && mk[t].x1 >= x0 - 2) have = 1;
                    if (have || nmk >= nc) continue;
                    if (getenv("SC_DEBUG")) fprintf(stderr, "jianpu: bar line found as a vertical run at x %d (row y %.0f)\n", x0, cy);
                    mk[nmk].kind = 4; mk[nmk].x0 = x0; mk[nmk].x1 = x1; mk[nmk].y = cy; nmk++;
                }
            }
        }
        /* walk left to right */
        int nexti = 0;
        double row_bars[128]; int nb = 0, bar_rep[128] = {0};
        for (int t = 0; t < nmk; t++) if (mk[t].kind == 4 && nb < 128) row_bars[nb++] = (mk[t].x0 + mk[t].x1) / 2;
        for (int a = 1; a < nb; a++) { double v = row_bars[a]; int j = a; while (j > 0 && row_bars[j - 1] > v) { row_bars[j] = row_bars[j - 1]; j--; } row_bars[j] = v; }
        {
            /* a double bar (thin + thick) is one bar line */
            int m2 = 0;
            for (int a = 0; a < nb; a++) {
                if (m2 > 0 && row_bars[a] - row_bars[m2 - 1] < 0.6 * hd) { row_bars[m2 - 1] = (row_bars[m2 - 1] + row_bars[a]) / 2; continue; }
                row_bars[m2++] = row_bars[a];
            }
            nb = m2;
            /* repeat signs: two dots stacked in the middle of the row, right of a bar line ("‖:",
               play from here again) or left of it (":‖", go back) */
            for (int a = 0; a < nb; a++) {
                for (int side = 0; side < 2; side++) {
                    int found = 0;
                    for (int t = 0; t < nmk && !found; t++) {
                        if (mk[t].kind != 3) continue;
                        double mx = (mk[t].x0 + mk[t].x1) / 2;
                        if (side == 1 ? (mx < row_bars[a] || mx > row_bars[a] + 0.9 * hd) : (mx > row_bars[a] || mx < row_bars[a] - 0.9 * hd)) continue;
                        for (int u = 0; u < nmk; u++) {
                            if (u == t || mk[u].kind != 3) continue;
                            double ux = (mk[u].x0 + mk[u].x1) / 2, dy = fabs(mk[u].y - mk[t].y);
                            if (fabs(ux - mx) < 0.25 * hd && dy > 0.2 * hd && dy < 0.9 * hd && fabs((mk[u].y + mk[t].y) / 2 - cy) < 0.35 * hd) { found = 1; break; }
                        }
                    }
                    if (found) bar_rep[a] |= side == 1 ? 1 : 2;
                }
                if (bar_rep[a] && getenv("SC_DEBUG")) fprintf(stderr, "jianpu: repeat sign %s at x %.0f (row y %.0f)\n", bar_rep[a] == 1 ? "|:" : bar_rep[a] == 2 ? ":|" : ":|:", row_bars[a], cy);
            }
        }
        int bi = 0;
        for (int i = 0; i < m; i++) {
            const JD *g = &rd[i];
            Comp qq = c[g->k]; qq.x0 = g->x0; qq.x1 = g->x1;   /* this digit's own columns */
            const Comp *q = &qq;
            while (bi < nb && row_bars[bi] < g->cx) { Ev e = {0}; e.barline = 1; e.x = row_bars[bi]; e.repeat = bar_rep[bi]; evlist_add(&ev, e); bi++; }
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
            {
                double ty[4]; int nt = trace_underlines(b, q->x0, q->x1, (int)g->cx, q->y1, hd, ty, 2);   /* (a third one would be a lyric's stroke) */
                for (int u = 0; u < nt; u++) {
                    int dup = 0; for (int v = 0; v < nul; v++) if (fabs(ul_y[v] - ty[u]) < hd * 0.12) dup = 1;
                    if (!dup && nul < 4) ul_y[nul++] = ty[u];
                }
            }
            /* underlines stack right under the digit; a stroke of a lyric below is not one */
            for (int a = 1; a < nul; a++) { double v = ul_y[a]; int j = a; while (j > 0 && ul_y[j - 1] > v) { ul_y[j] = ul_y[j - 1]; j--; } ul_y[j] = v; }
            {
                int keep = 0; double prev = q->y1;
                for (int u = 0; u < nul; u++) {
                    double gap = ul_y[u] - prev, lim = (keep == 0 ? 0.65 : 0.45) * hd;
                    /* lines of one stack are as close to each other as the first is to the digit;
                       the top stroke of a lyric comes later */
                    if (keep && lim > 1.25 * (ul_y[0] - q->y1)) lim = 1.25 * (ul_y[0] - q->y1);
                    if (gap > lim) break;
                    prev = ul_y[u]; keep++;
                }
                nul = keep;
                lowest = q->y1; for (int u = 0; u < nul; u++) if (ul_y[u] > lowest) lowest = ul_y[u];
            }
            ul = nul;
            int traced_dot = trace_dot(b, (int)g->cx, (int)lowest, hd, ul ? 0.1 : 0.15);   /* under an underline it (nearly) touches; the top of a lyric comes later */
            double low[4]; int nlow = 0;   /* octave dots under the digit */
            double nextx = (i + 1 < m) ? rd[i + 1].cx : 1e9;
            double barx = bi < nb ? row_bars[bi] : 1e9;
            double limit = nextx < barx ? nextx : barx;
            for (int t = 0; t < nmk; t++) {
                const Mark *k2 = &mk[t];
                double mx = (k2->x0 + k2->x1) / 2;
                if (k2->kind == 3) {
                    if (fabs(mx - g->cx) < (dw * 0.6 > 0.35 * hd ? dw * 0.6 : 0.35 * hd)) {
                        if (k2->y < q->y0 && k2->y > q->y0 - 1.3 * hd) octave++;
                        else if (k2->y > lowest && k2->y < lowest + 1.3 * hd && nlow < 4 && fabs(mx - g->cx) <= 0.16 * hd && k2->x1 - k2->x0 + 1 >= 0.185 * hd) low[nlow++] = k2->y;   /* centred: specks of the lyrics are not */
                    } else if (mx > q->x1 && mx < q->x1 + 2.5 * hd && mx < limit && fabs(k2->y - (cy - 0.1 * hd)) < 0.4 * hd) {   /* a dot in the gap before the next digit belongs to this one */
                        /* one of two dots stacked (the ":" of a repeat sign) is not a duration dot */
                        int stacked = 0;
                        for (int t2 = 0; t2 < nmk; t2++) {
                            const Mark *o = &mk[t2];
                            if (t2 == t || o->kind != 3) continue;
                            if (fabs((o->x0 + o->x1) / 2 - mx) < 0.25 * hd && fabs(o->y - k2->y) > 0.2 * hd && fabs(o->y - k2->y) < 0.8 * hd) stacked = 1;
                        }
                        if (!stacked) augdot = 1;
                    }
                } else if (k2->kind == 2 && mx > q->x1 && mx < limit) dashes++;
            }
            {
                /* each dot close under the one before: a dot further down belongs to the lyrics */
                for (int a = 1; a < nlow; a++) { double v = low[a]; int j = a; while (j > 0 && low[j - 1] > v) { low[j] = low[j - 1]; j--; } low[j] = v; }
                double prev = lowest; int cnt = 0;
                for (int a = 0; a < nlow; a++) { if (low[a] - prev > (a ? 0.4 : 0.6) * hd || (a && traced_dot)) break; prev = low[a]; cnt++; }
                if (!cnt && traced_dot) cnt = 1;
                octave -= cnt;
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
            if (getenv("SC_DEBUG")) fprintf(stderr, "  jp digit %d (d=%.1f) y=%.0f x=%.0f ul=%d oct=%d dot=%d dash=%d acc=%d\n", g->digit, g->dist, g->cy, g->cx, ul, octave, augdot, dashes, acc);
            Ev e = {0};
            e.x = g->cx; e.dur = dur;
            if (g->digit == 0) e.is_rest = 1;
            else { e.npitch = 1; e.pitch[0] = base + MAJOR[g->digit] + acc + 12 * octave; }
            e.box.page = page; e.box.x = q->x0; e.box.y = q->y0; e.box.w = q->x1 - q->x0 + 1; e.box.h = q->y1 - q->y0 + 1;
            evlist_add(&ev, e);
            (void)nexti;
        }
        while (bi < nb) { Ev e = {0}; e.barline = 1; e.x = row_bars[bi]; e.repeat = bar_rep[bi]; evlist_add(&ev, e); bi++; }
        /* the end of a row is a bar line in practice */
        if (ev.n && !ev.e[ev.n - 1].barline) { Ev e = {0}; e.barline = 1; evlist_add(&ev, e); }
        free(rd); free(mk);
        if (doc->repeat_next && ev.n) {
            if (!ev.e[0].barline) { Ev e = {0}; evlist_add(&ev, e); memmove(&ev.e[1], &ev.e[0], sizeof(Ev) * (ev.n - 1)); ev.e[0] = e; ev.e[0].barline = 1; }
            ev.e[0].repeat |= 1; doc->repeat_next = 0;
        }
        if (ev.n > 1 && (ev.e[ev.n - 1].repeat & 1)) { ev.e[ev.n - 1].repeat &= ~1; doc->repeat_next = 1; }
        if (doc->nrows == doc->cap) {
            doc->cap = doc->cap ? doc->cap * 2 : 32;
            doc->rows = realloc(doc->rows, sizeof(EvList) * doc->cap); doc->info = realloc(doc->info, sizeof(JRow) * doc->cap);
        }
        doc->rows[doc->nrows] = ev;
        doc->info[doc->nrows].page = page; doc->info[doc->nrows].y = cy; doc->info[doc->nrows].hd = hd;
        doc->nrows++;
    }
    /* repeat endings, segno/coda and D.C./D.S./Fine around each row, as on a staff: each row is
       described as a staff of its own */
    int pm0 = doc->npm;
    for (int q = row0; q < doc->nrows; q++) {
        const EvList *l = &doc->rows[q];
        double x0 = 1e9, x1 = -1e9, y = doc->info[q].y;
        for (int k = 0; k < l->n; k++) {
            if (l->e[k].x <= 0) continue;
            double a = l->e[k].x - (l->e[k].barline ? 0 : 30), z = l->e[k].x + (l->e[k].barline ? 0 : 60);
            if (a < x0) x0 = a; if (z > x1) x1 = z;
        }
        if (x1 < x0) continue;
        Staff st; memset(&st, 0, sizeof st);
        st.nlines = 5; st.d = 0.5 * hd; st.t = 2;
        st.y[0] = y - 0.6 * hd; st.y[4] = y + 0.6 * hd;
        for (int k = 1; k < 4; k++) st.y[k] = st.y[0] + k * (st.y[4] - st.y[0]) / 4;
        st.x0 = (int)(x0 - hd); st.x1 = (int)(x1 + hd);
        st.hi = q + 1 < doc->nrows ? (y + doc->info[q + 1].y) / 2 : y + 3 * hd;
        int ylim = q > row0 ? (int)(doc->info[q - 1].y + 0.9 * hd) : 0;
        road_find_marks(b, c, nc, labels, &st, ylim, q, doc->pm, &doc->npm, 1024, 0);
    }
    /* chord names above the rows */
    for (int q = row0; q < doc->nrows; q++) {
        double y = doc->info[q].y, yprev = q > row0 ? doc->info[q - 1].y : 0;
        OcrWord w[64];
        int nw = 0, tab = -1;
        for (int i = 0; i < nts; i++) if (ts[i].nlines == 6 && ts[i].y[0] > yprev && ts[i].y[5] < y) tab = i;
        if (tab >= 0) {
            TabPick tp[256];
            int np = tab_read_picks(b, &ts[tab], tp, 256);
            for (int k = 0; k < np; k++) {
                if (doc->npicks == doc->cappicks) { doc->cappicks = doc->cappicks ? doc->cappicks * 2 : 256; doc->picks = realloc(doc->picks, sizeof(JPick) * doc->cappicks); }
                doc->picks[doc->npicks].row = q; doc->picks[doc->npicks].p = tp[k]; doc->npicks++;
            }
        }
        if (tab >= 0) nw = ocr_chord_symbols_tab(b, c, nc, labels, &ts[tab], q > row0 ? (int)(yprev + 0.6 * hd) : 0, w, 64);
        else nw = ocr_chords_in_rect(b, c, nc, labels, 0, (int)(y - 3.2 * hd), b->w - 1, (int)(y - 1.0 * hd), (int)(1.6 * hd), w, 64);
        for (int k = 0; k < nw; k++) {
            /* "D.C. al Fine" and the like are not chord names */
            int in_word = 0;
            const PendMark *pm = doc->pm;
            for (int z = pm0; z < doc->npm; z++)
                if (pm[z].kind != RM_VOLTA && w[k].x0 < pm[z].x1 + 2 && w[k].x1 > pm[z].x0 - 2 && w[k].y0 < pm[z].y1 + 2 && w[k].y1 > pm[z].y0 - 2) in_word = 1;
            if (in_word) continue;
            if (doc->nchords == doc->capchords) { doc->capchords = doc->capchords ? doc->capchords * 2 : 64; doc->chords = realloc(doc->chords, sizeof(JChord) * doc->capchords); }
            doc->chords[doc->nchords].row = q; doc->chords[doc->nchords].tab = tab >= 0; doc->chords[doc->nchords].w = w[k]; doc->nchords++;
        }
    }
    (void)s;
    free(jd); free(c); free(labels);
    return doc->nrows > row0;
}

int jianpu_rows_under(const JianpuDoc *doc, const Staff *st, int ns) {
    int n = 0;
    for (int i = 0; i < ns; i++) {
        if (st[i].nlines != 6) continue;
        double lim = i + 1 < ns ? st[i + 1].y[0] : st[i].y[5] + 12 * st[i].d;
        for (int q = 0; q < doc->nrows; q++) {
            int dig = 0, bars = 0;
            for (int k = 0; k < doc->rows[q].n; k++) { if (doc->rows[q].e[k].barline) bars++; else dig++; }
            if (doc->info[q].y > st[i].y[5] + st[i].d && doc->info[q].y < lim && dig >= 4 && bars >= 1) { n++; break; }
        }
    }
    return n;
}

void jianpu_free(JianpuDoc *doc) {
    for (int q = 0; q < doc->nrows; q++) free(doc->rows[q].e);
    free(doc->rows); free(doc->info); free(doc->chords); free(doc->picks); free(doc);
}

/* all pages read: lay the rows out in time, one after the other */
int jianpu_finish(JianpuDoc *doc, Score *s) {
    int got = 0;
    if (doc->nrows) {
        if (!doc->have_key) score_warn(s, "no \"1=\" key found in the header; assuming 1=C");
        StaffHeader hdr = {fifths_of_major(doc->tonic), 1, doc->ts_num ? doc->ts_num : 4, doc->ts_num ? doc->ts_den : 4, doc->ts_num > 0};
        s->src = SRC_JIANPU;
        if (doc->tempo) s->tempo = doc->tempo;
        Anchor *anc = NULL; int nanc = 0;
        events_to_score(s, doc->rows, doc->nrows, &hdr, &anc, &nanc);
        /* play lines, one per row */
        float *px = malloc(sizeof(float) * (nanc + 1)); int *pt = malloc(sizeof(int) * (nanc + 1));
        for (int q = 0; q < doc->nrows; q++) {
            double y = doc->info[q].y, hd = doc->info[q].hd; int np = 0;
            for (int k = 0; k < nanc; k++) {
                if (anc[k].staff != q || (np > 0 && anc[k].x < px[np - 1])) continue;
                px[np] = (float)anc[k].x; pt[np] = anc[k].tick; np++;
            }
            if (np) score_add_playline(s, doc->info[q].page, (float)(y - 1.7 * hd), (float)(y + 1.7 * hd), (float)hd, px, pt, np);
        }
        free(px); free(pt);
        road_map_marks(s, doc->pm, doc->npm, anc, nanc);
        if (doc->have_key) s->key_fifths = fifths_of_major(doc->tonic);
        /* chord names: at the nearest note of their row */
        for (int k = 0; k < doc->nchords; k++) {
            const JRow *r = &doc->info[doc->chords[k].row]; const OcrWord *w = &doc->chords[k].w;
            int best = -1, at = -1; double bd = 1e9;
            if (doc->chords[k].tab) {
                /* over a TAB: at the beat it stands over (the row may have only rests there) */
                double xc = (w->x0 + w->x1) / 2.0;
                int t = x_to_tick(anc, nanc, doc->chords[k].row, xc), m = 0, beat = TPQ * 4 / (s->ts_den ? s->ts_den : 4);
                if (t < 0) continue;
                while (m + 1 < s->nmeasures && s->mstart[m + 1] <= t) m++;
                int ms = s->nmeasures ? s->mstart[m] : 0, ml = m + 1 < s->nmeasures ? s->mstart[m + 1] - ms : score_measure_len(s);
                at = (t - ms + beat / 2) / beat * beat;
                if (at > ml - beat) at = ml - beat;
                if (at < 0) at = 0;
                at += ms;
            }
            for (int q = 0; q < s->nnotes; q++) {
                if (s->notes[q].box.page != r->page || fabs(s->notes[q].box.y - r->y) > r->hd) continue;
                double dx = abs(s->notes[q].box.x - w->x0);
                if (dx < bd) { bd = dx; best = q; }
            }
            if (best < 0 && at < 0) continue;
            ChordSym *cs = score_add_chord(s);
            cs->start = at >= 0 ? at : s->notes[best].start; cs->chord = w->chord;
            snprintf(cs->text, sizeof cs->text, "%s", w->text);
            cs->box.page = r->page; cs->box.x = w->x0; cs->box.y = w->y0; cs->box.w = w->x1 - w->x0; cs->box.h = w->y1 - w->y0;
        }
        for (int i = 0; i < doc->npicks;) {
            TabPick tp[256]; int n = 0, row = doc->picks[i].row;
            while (i < doc->npicks && doc->picks[i].row == row) { if (n < 256) tp[n++] = doc->picks[i].p; i++; }
            picks_to_score(s, tp, n, anc, nanc, row);
        }
        free(anc);
        got = s->nnotes > 0;
    }
    jianpu_free(doc);
    return got;
}
