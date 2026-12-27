/* rescan.c - read a page again in other ways and fill in measures the first reading got wrong.
 *
 * A measure whose notes do not add up to the time signature has a missed or misread note.
 * The page is read again with a darker and a lighter ink threshold and enlarged; any such
 * measure that one of those readings gets right (same measure count, notes adding up) is
 * taken from it. Measures keep their place on the timeline, so nothing else moves. */
#include "omr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sc_scan_variant = 0;

static int measure_total(const Score *s, int m) {
    int t = 0;
    for (int i = 0; i < s->nnotes; i++) if (s->notes[i].measure == m) t += s->notes[i].dur;
    return t;
}

/* 1 when the notes of measure m fill it exactly (the first and last measure may be short) */
static int measure_good(const Score *s, int m) {
    if (s->nchecks >= s->nmeasures && m < s->nchecks) return s->checks[m].ok;   /* judged when it was read */
    int ml = score_measure_len(s), t = measure_total(s, m);
    if (t == 0) return 0;
    if (t == ml) return 1;
    if ((m == 0 || m == s->nmeasures - 1) && t < ml) return 1;
    return 0;
}

/* notes that sound (not rests) in measure m, or in the whole score (m < 0) */
static int sounded(const Score *s, int m) {
    int n = 0;
    for (int i = 0; i < s->nnotes; i++) if (s->notes[i].npitch && (m < 0 || s->notes[i].measure == m)) n++;
    return n;
}

int score_bad_measures(const Score *s) {
    int n = 0;
    for (int m = 0; m < s->nmeasures; m++) if (!measure_good(s, m)) n++;
    return n;
}

static int note_cmp(const void *a, const void *b) {
    const Note *x = a, *y = b;
    return x->start - y->start;
}

/* replace measure m of s by measure m of alt */
static void take_measure(Score *s, const Score *alt, int m) {
    int shift = s->mstart[m] - alt->mstart[m];
    if (m < s->nchecks && m < alt->nchecks) { s->checks[m].total = alt->checks[m].total; s->checks[m].ok = 1; }
    int k = 0;
    for (int i = 0; i < s->nnotes; i++) if (s->notes[i].measure != m) s->notes[k++] = s->notes[i];
    s->nnotes = k;
    for (int i = 0; i < alt->nnotes; i++) {
        if (alt->notes[i].measure != m) continue;
        Note *n = score_add_note(s);
        *n = alt->notes[i];
        n->start += shift;
        /* the reading may have been on an enlarged copy of the page */
        int p = n->box.page;
        if (p >= 0 && p < s->npages && p < alt->npages && alt->page_w[p] > 0 && alt->page_w[p] != s->page_w[p]) {
            double f = (double)s->page_w[p] / alt->page_w[p];
            n->box.x = (int)(n->box.x * f); n->box.y = (int)(n->box.y * f);
            n->box.w = (int)(n->box.w * f); n->box.h = (int)(n->box.h * f);
        }
    }
    qsort(s->notes, s->nnotes, sizeof(Note), note_cmp);
}

static void scale_box(SrcBox *b, double f) { b->x = (int)(b->x * f); b->y = (int)(b->y * f); b->w = (int)(b->w * f); b->h = (int)(b->h * f); }

/* make alt (a whole other reading) the score, keeping the page images of s */
static void adopt_reading(Score *s, Score *alt) {
    double f = (alt->npages > 0 && s->npages > 0 && alt->page_w[0] > 0) ? (double)s->page_w[0] / alt->page_w[0] : 1;
    if (f != 1) {
        for (int i = 0; i < alt->nnotes; i++) scale_box(&alt->notes[i].box, f);
        for (int i = 0; i < alt->nacc; i++) scale_box(&alt->acc[i].box, f);
        for (int i = 0; i < alt->nchords; i++) scale_box(&alt->chords[i].box, f);
        for (int i = 0; i < alt->nplines; i++) {
            PlayLine *l = &alt->plines[i];
            l->y0 *= f; l->y1 *= f; l->d *= f;
            for (int k = 0; k < l->n; k++) l->x[k] *= f;
        }
    }
    for (int p = 0; p < alt->npages; p++) { free(alt->page_pix[p]); alt->page_pix[p] = NULL; }
    for (int p = 0; p < s->npages; p++) { alt->page_pix[p] = s->page_pix[p]; alt->page_w[p] = s->page_w[p]; alt->page_h[p] = s->page_h[p]; s->page_pix[p] = NULL; }
    alt->npages = s->npages; s->npages = 0;
    snprintf(alt->title, sizeof alt->title, "%s", s->title);
    score_free(s);
    *s = *alt;
    score_init(alt);
}

int score_rescan(const char *path, int notation, Score *s, char *msg, int msglen) {
    int bad0 = score_bad_measures(s), fixed = 0, tried = 0, whole = 0;
    if (bad0 == 0) { snprintf(msg, msglen, "Every measure already adds up: nothing to rescan"); return 0; }
    for (int v = getenv("SC_RESCAN_FROM") ? atoi(getenv("SC_RESCAN_FROM")) : 1; v <= 4 && score_bad_measures(s) > 0; v++) {
        Score alt; char err[256];
        score_init(&alt);
        sc_scan_variant = v;
        int ok = load_score_file(path, notation, &alt, err, sizeof err);
        sc_scan_variant = 0;
        tried++;
        if (getenv("SC_DEBUG")) {
            fprintf(stderr, "rescan reading %d: %s, %d measures (want %d), %d bad:", v, ok ? "ok" : "failed", ok ? alt.nmeasures : 0, s->nmeasures, ok ? score_bad_measures(&alt) : -1);
            for (int m = 0; ok && m < alt.nmeasures; m++) if (!measure_good(&alt, m)) fprintf(stderr, " m%d", m + 1);
            fprintf(stderr, "\n");
        }
        if (ok && alt.src == s->src && alt.nmeasures == s->nmeasures && score_measure_len(&alt) == score_measure_len(s)) {
            for (int m = 0; m < s->nmeasures; m++)
                /* a measure that adds up only because the reading filled a gap with a rest has
                   lost notes: take a measure only when it has at least as many notes */
                if (!measure_good(s, m) && measure_good(&alt, m) &&
                    (m >= s->nchecks || m >= alt.nchecks || s->checks[m].want == alt.checks[m].want) && sounded(&alt, m) >= sounded(s, m)) { take_measure(s, &alt, m); fixed++; }
        } else if (ok && alt.src == s->src) {
            /* a reading that found other bar lines: take it whole when more of its measures add up */
            int good_s = s->nmeasures - score_bad_measures(s), good_a = alt.nmeasures - score_bad_measures(&alt);
            if (good_a > good_s && sounded(&alt, -1) >= sounded(s, -1)) { fixed += good_a - good_s; whole = 1; adopt_reading(s, &alt); }
        }
        score_free(&alt);
    }
    int bad1 = score_bad_measures(s);
    if (fixed) {
        /* rewrite the measure warnings */
        char keep[1024] = ""; const char *w = s->warnings;
        while (*w) {
            const char *e = strchr(w, '\n'); size_t len = e ? (size_t)(e - w + 1) : strlen(w);
            if (strncmp(w, "measure ", 8) && strlen(keep) + len < sizeof keep) strncat(keep, w, len);
            w += len;
        }
        snprintf(s->warnings, sizeof s->warnings, "%s", keep);
        int ml = score_measure_len(s);
        for (int m = 0; m < s->nmeasures; m++)
            if (!measure_good(s, m)) {
                int c = m < s->nchecks;
                score_warn(s, "measure %d: notes add up to %g beats instead of %g", m + 1, (c ? s->checks[m].total : measure_total(s, m)) / (double)TPQ, (c ? s->checks[m].want : ml) / (double)TPQ);
            }
    }
    if (whole && bad1) snprintf(msg, msglen, "Rescan found a better reading: %d measures, %d still not adding up", s->nmeasures, bad1);
    else if (whole) snprintf(msg, msglen, "Rescan found a better reading: %d measures, all adding up", s->nmeasures);
    else if (fixed) snprintf(msg, msglen, "Rescan fixed %d of %d measures that did not add up%s", fixed, bad0, bad1 ? "; the rest still need a look" : "");
    else snprintf(msg, msglen, "Rescan (%d more readings) found nothing better for the %d measure%s that do not add up", tried, bad0, bad0 == 1 ? "" : "s");
    return fixed;
}
