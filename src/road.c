/* road.c - the order of playing: repeats (|: :|), first/second endings, D.C., D.S.,
 * segno, To Coda / Coda and Fine. */
#include "score.h"
#include <stdlib.h>
#include <string.h>

void score_add_mark(Score *s, int kind, int tick, int tick_end, int n) {
    s->marks = realloc(s->marks, sizeof(RoadMark) * (s->nmarks + 1));
    RoadMark *m = &s->marks[s->nmarks++];
    m->kind = kind; m->tick = tick; m->tick_end = tick_end; m->n = n;
}

static int measure_at(const Score *s, int tick) {
    int m = 0;
    while (m + 1 < s->nmeasures && s->mstart[m + 1] <= tick) m++;
    return m;
}

static int measure_end(const Score *s, int m) {
    return m + 1 < s->nmeasures ? s->mstart[m + 1] : s->end_tick;
}

int score_play_segments(const Score *s, int *wstart, int *wlen, int max) {
    int nm = s->nmeasures;
    if (nm <= 0) return 0;
    char *rs = calloc(nm, 1), *re = calloc(nm, 1), *segno = calloc(nm, 1), *coda = calloc(nm, 1), *tocoda = calloc(nm, 1), *fine = calloc(nm, 1);
    int *volta = calloc(nm, sizeof(int)), *jump = calloc(nm, sizeof(int));   /* jump: 0 none, 1 D.C., 2 D.S.; + al*4 */
    for (int i = 0; i < s->nmarks; i++) {
        const RoadMark *k = &s->marks[i];
        int ms = measure_at(s, k->tick);                       /* measure starting at / containing tick */
        int me = measure_at(s, k->tick > 0 ? k->tick - 1 : 0); /* measure ending at tick */
        switch (k->kind) {
        case RM_REPEAT_START: rs[ms] = 1; break;
        case RM_REPEAT_END: re[me] = 1; break;
        case RM_SEGNO: segno[ms] = 1; break;
        case RM_CODA: coda[ms] = 1; break;
        case RM_TOCODA: tocoda[me] = 1; break;
        case RM_FINE: fine[me] = 1; break;
        case RM_DC: jump[me] = 1 + 4 * k->n; break;
        case RM_DS: jump[me] = 2 + 4 * k->n; break;
        case RM_VOLTA:
            for (int m = ms; m < nm && s->mstart[m] < (k->tick_end > k->tick ? k->tick_end : measure_end(s, ms)); m++) volta[m] |= k->n;
            break;
        }
    }
    /* a bracket is often drawn over the first measure of an ending only: a first ending goes on to
       the repeat sign right before the next ending */
    for (int m = 0; m < nm; m++) {
        if (!volta[m] || re[m] || (m + 1 < nm && volta[m + 1])) continue;
        int e = m + 1; while (e < nm && !re[e] && !rs[e] && !volta[e]) e++;
        if (e + 1 < nm && re[e] && !volta[e] && !rs[e] && volta[e + 1] && !(volta[e + 1] & volta[m])) for (int q = m + 1; q <= e; q++) volta[q] = volta[m];
    }
    int segno_m = -1, coda_m = -1;
    for (int m = 0; m < nm; m++) { if (segno[m] && segno_m < 0) segno_m = m; if (coda[m] && coda_m < 0) coda_m = m; }

    int n = 0, i = 0, sec = 0, pass = 1, jumped = 0, al = AL_END, steps = 0, coda_taken = 0;
    while (i < nm && n < max && steps++ < nm * 8 + 64) {
        if (rs[i] && sec != i) { sec = i; pass = 1; }
        if (volta[i]) {
            int want = pass;
            if (jumped) { /* after a jump: the last ending */
                int hi = 0; for (int m = i; m < nm && volta[m]; m++) for (int b = 0; b < 16; b++) if (volta[m] & (1 << b) && b + 1 > hi) hi = b + 1;
                for (int m = i + 1; m < nm && m < i + 16; m++) if (volta[m] && !(volta[m] & volta[i])) for (int b = 0; b < 16; b++) if (volta[m] & (1 << b) && b + 1 > hi) hi = b + 1;
                want = hi;
            }
            if (!(volta[i] & (1 << (want - 1)))) { i++; continue; }
        }
        wstart[n] = s->mstart[i]; wlen[n] = measure_end(s, i) - s->mstart[i]; n++;
        if (jumped && al == AL_FINE && fine[i]) break;
        if (jumped && al == AL_CODA && tocoda[i] && coda_m > i && !coda_taken) { coda_taken = 1; i = coda_m; continue; }
        if (re[i] && !jumped) {
            /* how many passes: two, or as many as the numbered endings that follow */
            int passes = 2;
            for (int m = sec; m < nm && m <= i + 16; m++) for (int b = 0; b < 16; b++) if (volta[m] & (1 << b) && b + 1 > passes) passes = b + 1;
            if (pass < passes) { pass++; i = sec; continue; }
            pass = 1;
        }
        if (jump[i] && !jumped) {
            jumped = 1; al = jump[i] / 4;
            int to = (jump[i] & 3) == 2 && segno_m >= 0 ? segno_m : 0;
            pass = 1; sec = to; i = to;
            continue;
        }
        i++;
    }
    free(rs); free(re); free(segno); free(coda); free(tocoda); free(fine); free(volta); free(jump);
    return n;
}

/* marks of one measure, for writers: bitmask of MF_* ; *volta = pass mask of an ending that
   starts here; *jump = RM_DC/RM_DS at its end (0 none), *al = AL_* */
int score_measure_flags(const Score *s, int m, int *volta, int *jump, int *al) {
    int f = 0, ms = s->mstart[m], me = measure_end(s, m);
    *volta = 0; *jump = 0; *al = 0;
    for (int i = 0; i < s->nmarks; i++) {
        const RoadMark *k = &s->marks[i];
        int start_here = measure_at(s, k->tick) == m;
        int end_here = measure_at(s, k->tick > 0 ? k->tick - 1 : 0) == m && k->tick > ms;
        switch (k->kind) {
        case RM_REPEAT_START: if (start_here && k->tick == ms) f |= MF_REPEAT_START; break;
        case RM_REPEAT_END: if (end_here) f |= MF_REPEAT_END; break;
        case RM_SEGNO: if (start_here) f |= MF_SEGNO; break;
        case RM_CODA: if (start_here) f |= MF_CODA; break;
        case RM_TOCODA: if (end_here) f |= MF_TOCODA; break;
        case RM_FINE: if (end_here) f |= MF_FINE; break;
        case RM_DC: case RM_DS: if (end_here) { f |= MF_JUMP; *jump = k->kind; *al = k->n; } break;
        case RM_VOLTA:
            if (start_here && k->tick == ms) { f |= MF_VOLTA_START; *volta = k->n; }
            if (k->tick_end > k->tick && k->tick_end == me) f |= MF_VOLTA_END;
            break;
        }
    }
    (void)me;
    return f;
}

int score_play_spans(const Score *s, PlaySpan **out) {
    int n = 0, cap = 0;
    PlaySpan *sp = NULL;
    int nm = s->nmeasures;
    int *ws = malloc(sizeof(int) * 4096), *wl = malloc(sizeof(int) * 4096);
    int ns = nm > 0 ? score_play_segments(s, ws, wl, 4096) : 0;   /* one per measure played, in ticks */
    int last_end = nm > 0 ? measure_end(s, nm - 1) : 0, tail = last_end;
    for (int k = 0; k < s->nnotes; k++) if (s->notes[k].start + s->notes[k].dur > tail) tail = s->notes[k].start + s->notes[k].dur;
    for (int k = 0; k < s->nacc; k++) if (s->acc[k].start + s->acc[k].dur > tail) tail = s->acc[k].start + s->acc[k].dur;
    int p = 0;
    for (int i = 0; i < ns; i++) {
        int a = ws[i], b = ws[i] + wl[i];
        if (a == s->mstart[0]) a = 0;          /* anything before the first bar belongs to the first measure */
        if (b >= last_end) b = tail;           /* and anything after the last one to the last */
        if (b <= a) continue;
        if (n > 0 && sp[n - 1].wb == a) { sp[n - 1].wb = b; p += b - a; continue; }   /* straight on */
        if (n == cap) { cap = cap ? cap * 2 : 16; sp = realloc(sp, sizeof(PlaySpan) * cap); }
        sp[n].wa = a; sp[n].wb = b; sp[n].p = p; p += b - a; n++;
    }
    free(ws); free(wl);
    if (n == 0) {
        sp = realloc(sp, sizeof(PlaySpan));
        sp[0].wa = 0; sp[0].wb = 1 << 30; sp[0].p = 0; n = 1;
    }
    *out = sp;
    return n;
}

int play_spans_perf(const PlaySpan *sp, int n, int wtick, int *perf, int max) {
    int k = 0;
    for (int i = 0; i < n && k < max; i++)
        if (wtick >= sp[i].wa && wtick < sp[i].wb) perf[k++] = sp[i].p + wtick - sp[i].wa;
    return k;
}

int play_spans_written(const PlaySpan *sp, int n, int ptick) {
    for (int i = 0; i < n; i++) {
        int len = sp[i].wb - sp[i].wa;
        if (ptick >= sp[i].p && ptick < sp[i].p + len) return sp[i].wa + ptick - sp[i].p;
    }
    if (n > 0 && ptick >= sp[n - 1].p) return sp[n - 1].wb + (ptick - sp[n - 1].p - (sp[n - 1].wb - sp[n - 1].wa));
    return ptick;
}
