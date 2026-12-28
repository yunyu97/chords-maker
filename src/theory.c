/* theory.c - key finding and chord fitting.
 *
 * Key: Krumhansl-Schmuckler correlation of the duration-weighted pitch-class
 * histogram with the Krumhansl & Kessler (1982) probe-tone profiles.
 *
 * Chords: template matching of each harmonic segment (Pardo & Birmingham 2002)
 * plus a diatonic prior and a Viterbi pass over the sequence of segments
 * (the HMM smoothing used in chord estimation, e.g. Mauch & Dixon 2010), so the
 * harmonic rhythm stays steady and common progressions (V-I, IV-V) are preferred.
 * The vocabulary depends on the difficulty level. The easy level also searches capo positions
 * so the whole song can be played with open chords, and the normal level takes a capo when that
 * replaces many barre chords. When the sheet's own chords ask for a capo, that one is used.
 */
#include "theory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static const double KK_MAJOR[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
static const double KK_MINOR[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

static double corr(const double *x, const double *prof, int rot) {
    double mx = 0, my = 0;
    for (int i = 0; i < 12; i++) { mx += x[i]; my += prof[i]; }
    mx /= 12; my /= 12;
    double sxy = 0, sxx = 0, syy = 0;
    for (int i = 0; i < 12; i++) {
        double a = x[(i + rot) % 12] - mx, b = prof[i] - my;
        sxy += a * b; sxx += a * a; syy += b * b;
    }
    return (sxx > 0 && syy > 0) ? sxy / sqrt(sxx * syy) : 0;
}

int chord_is_minorish(int q) {
    return q == Q_MIN || q == Q_M7 || q == Q_M6 || q == Q_M9 || q == Q_DIM || q == Q_M7B5 || q == Q_DIM7;
}

int chord_majmin_equal(const ScChord *a, const ScChord *b) {
    if (a->root < 0 || b->root < 0) return a->root == b->root;
    if (a->root != b->root) return 0;
    /* sus and power chords have no third: count them as matching either */
    int qa = a->quality, qb = b->quality;
    int na = (qa == Q_SUS2 || qa == Q_SUS4 || qa == Q_7SUS4 || qa == Q_5);
    int nb = (qb == Q_SUS2 || qb == Q_SUS4 || qb == Q_7SUS4 || qb == Q_5);
    if (na || nb) return 1;
    return chord_is_minorish(qa) == chord_is_minorish(qb);
}

void theory_detect_key(Score *s, int force) {
    if (!force && s->key_tonic >= 0 && s->src == SRC_ABC) return;
    double h[12] = {0};
    int beat = TPQ * 4 / (s->ts_den ? s->ts_den : 4);
    for (int i = 0; i < s->nnotes; i++) {
        const Note *n = &s->notes[i];
        if (!n->npitch) continue;
        double w = (double)n->dur / TPQ;
        int m = n->measure;
        if (m < s->nmeasures && n->start == s->mstart[m]) w *= 1.5;
        else if (beat && (n->start - (m < s->nmeasures ? s->mstart[m] : 0)) % beat == 0) w *= 1.2;
        for (int k = 0; k < n->npitch; k++) h[n->pitch[k] % 12] += w / (k ? 2.0 : 1.0);
    }
    for (int i = 0; i < s->nacc; i++)
        for (int k = 0; k < s->acc[i].npitch; k++) h[s->acc[i].pitch[k] % 12] += 0.4 * s->acc[i].dur / TPQ;
    for (int i = 0; i < s->nchords; i++) {
        int pcs[8], np = chord_pcs(&s->chords[i].chord, pcs);
        for (int k = 0; k < np; k++) h[pcs[k]] += k == 0 ? 2.0 : 1.0;
    }
    int last_pc = -1, first_pc = -1;
    for (int i = s->nnotes - 1; i >= 0; i--) if (s->notes[i].npitch) { last_pc = s->notes[i].pitch[s->notes[i].npitch - 1] % 12; break; }
    for (int i = 0; i < s->nnotes; i++) if (s->notes[i].npitch) { first_pc = s->notes[i].pitch[0] % 12; break; }
    int last_chord_root = -1, last_chord_minor = 0;
    if (s->nchords) { last_chord_root = s->chords[s->nchords - 1].chord.root; last_chord_minor = chord_is_minorish(s->chords[s->nchords - 1].chord.quality); }

    int sig_major = fifths_to_major_tonic(s->key_fifths);
    int have_sig = (s->src == SRC_STAFF || s->src == SRC_ABC || s->src == SRC_TAB || s->src == SRC_JIANPU);
    double best = -1e9; int bt = 0, bm = 0;
    for (int mode = 0; mode < 2; mode++)
        for (int t = 0; t < 12; t++) {
            double c = corr(h, mode ? KK_MINOR : KK_MAJOR, t);
            int relmaj = mode ? (t + 3) % 12 : t;
            if (have_sig) c += (relmaj == sig_major) ? 0.35 : -0.15;
            if (last_pc == t) c += 0.12;
            if (first_pc == t || first_pc == (t + 7) % 12) c += 0.03;
            if (last_chord_root == t && last_chord_minor == mode) c += 0.25;
            if (c > best) { best = c; bt = t; bm = mode; }
        }
    s->key_tonic = bt;
    s->key_minor = bm;
}

/* ------------------------------------------------------------------ */

typedef struct {
    int start, len;
    double w[12];      /* melody/harmony evidence per pitch class */
    double bass[12];   /* lowest sounding note evidence */
    double total;
    ScChord printed;     /* chord symbol in effect, root -1 if none */
    double printed_w;
    int pickup;
    int bar_start;     /* segment starts a measure */
} Seg;

static int build_segments(const Score *s, int grain, Seg **out) {
    int den = s->ts_den ? s->ts_den : 4;
    int beat = TPQ * 4 / den;
    int ml = score_measure_len(s);
    int beats = s->ts_num;
    if (den == 8 && s->ts_num % 3 == 0 && s->ts_num > 3) { beat = TPQ * 3 / 2; beats = s->ts_num / 3; }
    int parts;
    switch (grain) {
    case GRAIN_MEASURE: parts = 1; break;
    case GRAIN_BEAT: parts = beats; break;
    default: parts = (beats % 2 == 0 && beats >= 2 && !(beats == 2 && den == 4)) ? 2 : 1; break;
    }
    (void)beat;
    int cap = s->nmeasures * parts + 4, n = 0;
    Seg *sg = calloc(cap, sizeof(Seg));
    for (int m = 0; m < s->nmeasures; m++) {
        int a = s->mstart[m];
        int b = (m + 1 < s->nmeasures) ? s->mstart[m + 1] : (s->end_tick > a ? s->end_tick : a + ml);
        int len = b - a;
        if (len <= 0) continue;
        int p = (len >= ml * 9 / 10) ? parts : 1;
        for (int k = 0; k < p; k++) {
            Seg *g = &sg[n++];
            g->start = a + len * k / p;
            g->len = len / p;
            g->pickup = (m == 0 && s->pickup > 0 && len < ml * 9 / 10);
            g->bar_start = (k == 0);
            g->printed.root = -1;
        }
    }
    int beatlen = TPQ * 4 / den;
    for (int i = 0; i < s->nnotes; i++) {
        const Note *nt = &s->notes[i];
        if (!nt->npitch) continue;
        for (int j = 0; j < n; j++) {
            Seg *g = &sg[j];
            int a = nt->start > g->start ? nt->start : g->start;
            int b = nt->start + nt->dur < g->start + g->len ? nt->start + nt->dur : g->start + g->len;
            if (b <= a) continue;
            double w = (double)(b - a) / TPQ;
            if (nt->start == g->start) w *= 1.6;                      /* sounds at the chord change */
            else if (nt->start < g->start) w *= 0.9;                 /* held over */
            else if ((nt->start - g->start) % (2 * beatlen) == 0) w *= 1.15; /* strong beat */
            else if ((nt->start - g->start) % beatlen == 0) w *= 0.85;       /* weak beat */
            else if (nt->dur < beatlen / 2 + 1) w *= 0.6;            /* quick off-beat passing note */
            int lowest = nt->pitch[nt->npitch - 1];
            for (int k = 0; k < nt->npitch; k++) {
                double wk = w * (k == 0 ? 1.0 : 0.7);
                g->w[nt->pitch[k] % 12] += wk;
                g->total += wk;
            }
            if (nt->npitch > 1) g->bass[lowest % 12] += w;
        }
    }
    /* the accompaniment (piano under a song) is harmony evidence: every pitch counts a little,
       low notes count as the bass */
    for (int i = 0; i < s->nacc; i++) {
        const Note *nt = &s->acc[i];
        for (int j = 0; j < n; j++) {
            Seg *g = &sg[j];
            int a = nt->start > g->start ? nt->start : g->start;
            int b = nt->start + nt->dur < g->start + g->len ? nt->start + nt->dur : g->start + g->len;
            if (b <= a) continue;
            double w = (double)(b - a) / TPQ * (nt->start <= g->start ? 0.8 : 0.5);
            for (int k = 0; k < nt->npitch; k++) {
                g->w[nt->pitch[k] % 12] += w * 0.55;
                g->total += w * 0.55;
                if (nt->pitch[k] < 57) g->bass[nt->pitch[k] % 12] += w * 0.8;
            }
        }
    }
    /* printed chord symbols: the one in effect over most of the segment */
    for (int j = 0; j < n; j++) {
        Seg *g = &sg[j];
        double bestw = 0;
        for (int i = 0; i < s->nchords; i++) {
            int a = s->chords[i].start;
            int b = (i + 1 < s->nchords) ? s->chords[i + 1].start : (s->end_tick > a ? s->end_tick : a + ml);
            int x = a > g->start ? a : g->start;
            int y = b < g->start + g->len ? b : g->start + g->len;
            if (y > x && y - x > bestw) { bestw = y - x; g->printed = s->chords[i].chord; }
        }
        g->printed_w = bestw / TPQ;
    }
    *out = sg;
    return n;
}

static double diatonic_prior(int root, int q, int tonic, int minor) {
    int d = ((root - tonic) % 12 + 12) % 12;
    int mi = chord_is_minorish(q);
    if (!minor) {
        if (!mi && (d == 0 || d == 5 || d == 7)) {
            if (q == Q_7) return d == 7 ? 0.55 : 0.05;
            if (q == Q_MAJ7) return d == 7 ? -0.2 : 0.3;
            return 0.6;
        }
        if (mi && d == 9) return 0.35;
        if (mi && d == 2) return 0.3;
        if (mi && d == 4) return 0.1;
        if ((q == Q_DIM || q == Q_M7B5) && d == 11) return 0.05;
        if (q == Q_7 && (d == 2 || d == 4 || d == 9)) return 0.1;   /* secondary dominants */
        if (!mi && (d == 10 || d == 8)) return 0.0;                  /* bVII, bVI */
        if (mi && d == 5) return 0.0;                                /* borrowed iv */
        return -0.25;
    } else {
        if (mi && (d == 0 || d == 5)) return 0.5;
        if (!mi && d == 7) return q == Q_7 ? 0.55 : 0.4;
        if (!mi && (d == 3 || d == 8 || d == 10)) return 0.35;
        if (mi && d == 7) return 0.15;
        if ((q == Q_DIM || q == Q_M7B5) && d == 2) return 0.05;
        return -0.25;
    }
}

static double printed_similarity(const ScChord *a, const ScChord *p) {
    if (p->root < 0 || a->root < 0) return 0;
    int pa[8], pp[8];
    int na = chord_pcs(a, pa), np = chord_pcs(p, pp), shared = 0;
    for (int i = 0; i < na; i++) for (int j = 0; j < np; j++) if (pa[i] == pp[j]) shared++;
    double sim = (double)shared / (na > np ? na : np);
    if (a->root == p->root) sim += 0.5;
    if (a->root == p->root && a->quality == p->quality) sim += 0.5;
    else if (a->root == p->root && chord_is_minorish(a->quality) == chord_is_minorish(p->quality)) sim += 0.2;
    return sim;
}

/* how well a chord explains a segment, before the key prior */
static int g_tonic = 0, g_minor = 0;
/* the easy level on a sheet with printed chords: only shapes a beginner can hold, no sus chords */
static int too_hard_for_easy(const GuitarDB *db, int shape_root, int q) {
    if (q == Q_SUS2 || q == Q_SUS4) return 1;
    const Voicing *v = guitar_voicing(db, shape_root, q, guitar_pick(db, shape_root, q, LEVEL_EASY));
    if (!v) return 1;
    int used = 0, fretted = 0;
    for (int i = 0; i < 6; i++) if (v->frets[i] > 0) { fretted++; if (v->fingers[i] > 0) used |= 1 << v->fingers[i]; }
    int n = 0;
    for (; used; used >>= 1) n += used & 1;
    return (n ? n : fretted) > 3;
}
static int in_key(int pc) {
    static const int MAJ[7] = {0, 2, 4, 5, 7, 9, 11}, MIN[8] = {0, 2, 3, 5, 7, 8, 10, 11};  /* minor incl. raised 7th */
    int d = ((pc - g_tonic) % 12 + 12) % 12;
    if (!g_minor) { for (int i = 0; i < 7; i++) if (MAJ[i] == d) return 1; }
    else { for (int i = 0; i < 8; i++) if (MIN[i] == d) return 1; }
    return 0;
}

static double emission(const Seg *g, const ScChord *c, int level, double *fit_out) {
    const ChordQuality *Q = &chord_quality[c->quality];
    int pcs[8], n = chord_pcs(c, pcs);
    int in[12] = {0};
    for (int i = 0; i < n; i++) in[pcs[i]] = 1;
    double e = 0, good = 0;
    for (int pc = 0; pc < 12; pc++) {
        if (g->w[pc] <= 0) continue;
        if (in[pc]) { e += g->w[pc] * (pc == c->root ? 1.15 : 1.0); good += g->w[pc]; }
        else e -= g->w[pc] * 0.75;
        if (g->bass[pc] > 0) e += (pc == c->root ? 0.6 : in[pc] ? 0.1 : -0.3) * g->bass[pc];
    }
    double beats = (double)g->len / TPQ;
    /* tones beyond the triad must be supported by the notes */
    for (int i = 3; i < n; i++) if (g->w[pcs[i]] < 0.2) e -= (level == LEVEL_EASY ? 0.12 : 0.35) * beats;
    if (c->quality == Q_SUS4 || c->quality == Q_SUS2) if (g->w[pcs[1]] < 0.3) e -= 0.4 * beats;
    /* chord tones outside the key that the music does not play */
    for (int i = 0; i < n; i++) if (!in_key(pcs[i]) && g->w[pcs[i]] < 0.15) e -= (level == LEVEL_HARD ? 0.3 : 0.45) * beats;
    double cx = (level == LEVEL_HARD) ? 0.5 : 1.0;
    if (level == LEVEL_EASY && (c->quality == Q_7 || c->quality == Q_M7 || c->quality == Q_MAJ7)) cx = 0.5;
    e -= Q->complexity * cx * beats;
    if (g->printed.root >= 0) e += printed_similarity(c, &g->printed) * g->printed_w * (level == LEVEL_EASY ? 1.6 : 3.0);   /* the sheet knows best; easy may simplify */
    if (fit_out) *fit_out = g->total > 0 ? good / g->total : (g->printed.root >= 0 ? printed_similarity(c, &g->printed) / 2.0 : 0);
    return e;
}

typedef struct { ScChord c; } Cand;

static double run_viterbi(const Score *s, Seg *sg, int nseg, const Cand *cand, int ncand,
                          int level, int *path, double *fits) {
    int tonic = s->key_tonic >= 0 ? s->key_tonic : 0;
    int minor = s->key_minor;
    g_tonic = tonic; g_minor = minor;
    double *E = malloc(sizeof(double) * nseg * ncand);
    double *D = malloc(sizeof(double) * nseg * ncand);
    int *B = malloc(sizeof(int) * nseg * ncand);
    for (int j = 0; j < nseg; j++)
        for (int k = 0; k < ncand; k++) {
            double beats = (double)sg[j].len / TPQ;
            E[j * ncand + k] = emission(&sg[j], &cand[k].c, level, NULL)
                             + diatonic_prior(cand[k].c.root, cand[k].c.quality, tonic, minor) * (0.35 + 0.25 * beats);
        }
    int last = nseg - 1;
    for (int j = 0; j < nseg; j++) {
        for (int k = 0; k < ncand; k++) {
            const ScChord *ck = &cand[k].c;
            double e = E[j * ncand + k];
            int is_tonic = ck->root == tonic && chord_is_minorish(ck->quality) == minor;
            if (j == last && is_tonic) e += 1.2;
            if (j == 0 || (j == 1 && sg[0].pickup)) { if (is_tonic) e += 0.6; }
            if (j == 0) { D[k] = e; B[k] = -1; continue; }
            double best = -1e18; int bi = 0;
            for (int p = 0; p < ncand; p++) {
                double t = D[(j - 1) * ncand + p];
                if (p != k) {
                    const ScChord *cp = &cand[p].c;
                    double pen = sg[j].bar_start ? 0.35 : 1.2;
                    if (sg[j].printed.root >= 0) pen *= 0.3;   /* the sheet tells us where chords change */
                    t -= pen;
                    int iv = ((ck->root - cp->root) % 12 + 12) % 12;
                    if (iv == 5) t += (ck->root == tonic && !chord_is_minorish(cp->quality)) ? 0.3 : 0.08;  /* V-I, other falling fifths */
                    if (iv == 7 && cp->root == tonic) t += 0.05;  /* I-V */
                    if (cp->root == ck->root) t -= 0.15;          /* quality-only change rarely helps */
                }
                if (t > best) { best = t; bi = p; }
            }
            D[j * ncand + k] = best + e;
            B[j * ncand + k] = bi;
        }
    }
    int bk = 0;
    for (int k = 1; k < ncand; k++) if (D[last * ncand + k] > D[last * ncand + bk]) bk = k;
    double total = D[last * ncand + bk];
    for (int j = last; j >= 0; j--) {
        path[j] = bk;
        if (fits) emission(&sg[j], &cand[bk].c, level, &fits[j]);
        bk = B[j * ncand + bk];
    }
    free(E); free(D); free(B);
    return total;
}

void theory_sheet_capo(Score *s) {
    /* only where the key is printed as a number (1=A); on a staff, names agree with the notes */
    if (s->src != SRC_JIANPU || s->sheet_capo || s->nchords < 4) return;
    int tonic = fifths_to_major_tonic(s->key_fifths), save_t = g_tonic, save_m = g_minor;
    double sc[8] = {0};
    g_tonic = tonic; g_minor = 0;
    for (int capo = 0; capo < 8; capo++) {
        double fit = 0, wn = 0, key = 0;
        int nk = 0;
        for (int i = 0; i < s->nchords; i++) {
            ScChord c = s->chords[i].chord;
            if (c.root < 0) continue;
            c.root = (c.root + capo) % 12; c.bass = -1;
            int pcs[8], n = chord_pcs(&c, pcs), out = 0, in[12] = {0};
            for (int k = 0; k < n; k++) { in[pcs[k]] = 1; if (!in_key(pcs[k])) out++; }
            key += (out ? -0.5 * out : 1) + (c.root == tonic && !chord_is_minorish(c.quality) ? 0.5 : 0); nk++;
            int a = s->chords[i].start, b = i + 1 < s->nchords ? s->chords[i + 1].start : s->end_tick;
            for (int k = 0; k < s->nnotes; k++) {
                const Note *q = &s->notes[k];
                int x = q->start > a ? q->start : a, y = q->start + q->dur < b ? q->start + q->dur : b;
                if (!q->npitch || y <= x) continue;
                wn += y - x; if (in[q->pitch[0] % 12]) fit += y - x;
            }
        }
        if (nk) sc[capo] = key / nk + (wn > 0 ? 1.5 * fit / wn : 0);
        if (getenv("SC_DEBUG")) fprintf(stderr, "  printed chords with capo %d: key %.2f melody %.2f\n", capo, nk ? key / nk : 0, wn > 0 ? fit / wn : 0);
    }
    g_tonic = save_t; g_minor = save_m;
    int best = 0;
    for (int c = 1; c < 8; c++) if (sc[c] > sc[best]) best = c;
    if (!best || sc[best] < sc[0] + 0.4) return;
    s->sheet_capo = best;
    for (int i = 0; i < s->nchords; i++) {
        ScChord *c = &s->chords[i].chord;
        if (c->root < 0) continue;
        c->root = (c->root + best) % 12;
        if (c->bass >= 0) c->bass = (c->bass + best) % 12;
    }
}

void suggestion_free(Suggestion *sg) { free(sg->slots); memset(sg, 0, sizeof *sg); }

int theory_suggest(const Score *s, const GuitarDB *db, int level, int grain, Suggestion *out) {
    memset(out, 0, sizeof *out);
    out->level = level;
    Seg *sg;
    int nseg = build_segments(s, grain, &sg);
    if (nseg == 0) { free(sg); return 0; }
    int *path = malloc(sizeof(int) * nseg), *bestpath = malloc(sizeof(int) * nseg);
    double *fits = malloc(sizeof(double) * nseg), *bestfits = malloc(sizeof(double) * nseg);
    Cand *cand = malloc(sizeof(Cand) * 12 * Q_COUNT), *bestcand = malloc(sizeof(Cand) * 12 * Q_COUNT);
    double best = -1e18; int bestcapo = 0, bestn = 0;
    int barres0 = 0;           /* barre chords without a capo */
    int own = s->sheet_capo;   /* the capo the sheet itself asks for */
    int maxcapo = level == LEVEL_EASY ? 7 : level == LEVEL_NORMAL ? 5 : 0;
    if (own && level != LEVEL_EASY) maxcapo = own;
    for (int capo = own && level != LEVEL_EASY ? own : 0; capo <= maxcapo; capo++) {
        int nc = 0;
        for (int r = 0; r < 12; r++)
            for (int q = 0; q < Q_COUNT; q++) {
                int shape_root = ((r - capo) % 12 + 12) % 12;
                if (guitar_pick(db, shape_root, q, level) < 0) continue;
                if (level == LEVEL_EASY && s->nchords > 0 && too_hard_for_easy(db, shape_root, q)) continue;
                cand[nc].c.root = r; cand[nc].c.quality = q; cand[nc].c.bass = -1;
                nc++;
            }
        if (nc == 0) continue;
        double t = run_viterbi(s, sg, nseg, cand, nc, level, path, fits);
        if (capo != own) t -= (capo ? capo : 2) * 0.06 * nseg;  /* a capo is a small inconvenience, and so is another one than the sheet's */
        if (level == LEVEL_NORMAL && maxcapo > 0 && !own) {
            /* barre chords are allowed here, but a capo that saves many of them is worth it */
            int barres = 0;
            for (int j = 0; j < nseg; j++) {
                const ScChord *c = &cand[path[j]].c;
                int sr = ((c->root - capo) % 12 + 12) % 12;
                const Voicing *v = guitar_voicing(db, sr, c->quality, guitar_pick(db, sr, c->quality, level));
                if (v && !v->open) barres++;
            }
            if (!capo) barres0 = barres;
            else if (3 * barres > barres0) continue;   /* it must take most of them away */
            t -= 0.4 * barres;
        }
        if (t > best + 1e-9) {
            best = t; bestcapo = capo; bestn = nc;
            memcpy(bestpath, path, sizeof(int) * nseg);
            memcpy(bestfits, fits, sizeof(double) * nseg);
            memcpy(bestcand, cand, sizeof(Cand) * nc);
        }
    }
    (void)bestn;
    out->capo = bestcapo;
    out->total = best;
    out->slots = calloc(nseg, sizeof(ChordSlot));
    int ns = 0;
    for (int j = 0; j < nseg; j++) {
        ScChord c = bestcand[bestpath[j]].c;
        if (sg[j].pickup && sg[j].total < 1e-9 && sg[j].printed.root < 0) continue;
        if (sg[j].pickup && sg[j].printed.root < 0) c.root = -1;   /* no chord under a pickup */
        /* merge with the previous slot when the chord does not change */
        if (ns > 0 && out->slots[ns - 1].sounding.root == c.root && out->slots[ns - 1].sounding.quality == c.quality
            && out->slots[ns - 1].start + out->slots[ns - 1].len == sg[j].start) {
            ChordSlot *p = &out->slots[ns - 1];
            p->fit = (p->fit * p->len + bestfits[j] * sg[j].len) / (p->len + sg[j].len);
            p->len += sg[j].len;
            continue;
        }
        ChordSlot *sl = &out->slots[ns++];
        sl->start = sg[j].start; sl->len = sg[j].len;
        sl->sounding = c;
        sl->shape = c;
        if (c.root >= 0) sl->shape.root = ((c.root - bestcapo) % 12 + 12) % 12;
        sl->voicing = c.root >= 0 ? guitar_pick(db, sl->shape.root, c.quality, level) : -1;
        sl->fit = bestfits[j];
    }
    out->nslots = ns;
    free(sg); free(path); free(bestpath); free(fits); free(bestfits); free(cand); free(bestcand);
    return 1;
}
