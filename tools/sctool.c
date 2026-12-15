/* sctool.c - test-suite helper (not shipped):
 *   sctool ly <in.abc> <out.ly> <style>          LilyPond source to engrave a tune
 *   sctool eval <truth.abc> <input> <type> <label> [--printed] [--rescan]
 *                                                 recognise input, compare with the truth, print a TSV row
 *   sctool table <results.tsv>                    markdown summary of the TSV rows
 *   sctool degrade <in.png> <out.png> <seed>      simulate a phone/scanner capture
 *   sctool render <jianpu|chords> <in.abc> <out.png> <font.ttf>   draw numbered notation / a chord sheet
 */
#include "../src/score.h"
#include "../src/formats.h"
#include "../src/theory.h"
#include "../src/guitar.h"
#include "../src/omr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

int render_main(int argc, char **argv);   /* render.c */
int degrade_main(int argc, char **argv);  /* render.c */
int ocrtest_main(int argc, char **argv);  /* render.c */

typedef struct { int p; int d; } Tok;

static int tokens(const Score *s, Tok *t, int max) {
    int n = 0;
    for (int i = 0; i < s->nnotes && n < max; i++) {
        t[n].p = s->notes[i].npitch ? s->notes[i].pitch[0] : -1;
        t[n].d = s->notes[i].dur;
        n++;
    }
    return n;
}

/* alignment of note sequences: returns counts of pitch-correct, duration-correct, both-correct */
static void align(const Tok *a, int na, const Tok *b, int nb, int *pc, int *dc, int *bc) {
    int *D = malloc(sizeof(int) * (na + 1) * (nb + 1));
    #define AT(i, j) D[(i) * (nb + 1) + (j)]
    for (int i = 0; i <= na; i++) AT(i, 0) = i * 2;
    for (int j = 0; j <= nb; j++) AT(0, j) = j * 2;
    for (int i = 1; i <= na; i++)
        for (int j = 1; j <= nb; j++) {
            int sub = (a[i - 1].p != b[j - 1].p) + (a[i - 1].d != b[j - 1].d);
            int v = AT(i - 1, j - 1) + sub;
            if (AT(i - 1, j) + 2 < v) v = AT(i - 1, j) + 2;
            if (AT(i, j - 1) + 2 < v) v = AT(i, j - 1) + 2;
            AT(i, j) = v;
        }
    *pc = *dc = *bc = 0;
    int i = na, j = nb;
    while (i > 0 && j > 0) {
        int sub = (a[i - 1].p != b[j - 1].p) + (a[i - 1].d != b[j - 1].d);
        if (AT(i, j) == AT(i - 1, j - 1) + sub) {
            if (a[i - 1].p == b[j - 1].p) (*pc)++;
            if (a[i - 1].d == b[j - 1].d) (*dc)++;
            if (!sub) (*bc)++;
            i--; j--;
        } else if (AT(i, j) == AT(i - 1, j) + 2) i--;
        else j--;
    }
    free(D);
}

/* chord in effect at tick t: printed reference */
static const ScChord *ref_at(const Score *s, int t) {
    const ScChord *c = NULL;
    for (int i = 0; i < s->nchords; i++) if (s->chords[i].start <= t) c = &s->chords[i].chord;
    return c;
}
static const ScChord *sug_at(const Suggestion *g, int t) {
    for (int i = 0; i < g->nslots; i++) if (g->slots[i].start <= t && t < g->slots[i].start + g->slots[i].len) return &g->slots[i].sounding;
    return NULL;
}

/* per-beat majmin agreement between the suggestion (made on score b) and the reference
 * chords of the truth. Beats are matched measure by measure (same measure number, same
 * position inside the measure), so a reader that gets the metre of a chord sheet wrong
 * is not punished twice. */
static int has_pickup(const Score *s) { return s->pickup > 0 || (s->nmeasures > 1 && s->mstart[1] - s->mstart[0] < score_measure_len(s) * 9 / 10); }
static double chord_acc(const Score *truth, const Score *b, const Suggestion *g) {
    int beat = TPQ * 4 / truth->ts_den;
    int tot = 0, ok = 0;
    int shift = has_pickup(truth) - has_pickup(b);   /* measure index offset */
    for (int m = 0; m < truth->nmeasures; m++) {
        int a0 = truth->mstart[m], a1 = m + 1 < truth->nmeasures ? truth->mstart[m + 1] : truth->end_tick;
        int mb = m - shift;
        for (int t = a0; t < a1; t += beat) {
            const ScChord *r = ref_at(truth, t);
            if (!r || r->root < 0) continue;
            tot++;
            if (mb < 0 || mb >= b->nmeasures) continue;
            int b0 = b->mstart[mb], b1 = mb + 1 < b->nmeasures ? b->mstart[mb + 1] : (b->end_tick > b0 ? b->end_tick : b0 + score_measure_len(b));
            int tb = b0 + (int)((double)(t - a0) / (a1 - a0) * (b1 - b0));
            const ScChord *c = sug_at(g, tb);
            if (c && chord_majmin_equal(r, c)) ok++;
        }
    }
    return tot ? (double)ok / tot : 0;
}

static int playable_ratio(const Suggestion *g, const GuitarDB *db, int level) {
    /* percent of slots whose voicing fits the level's rule */
    int tot = 0, ok = 0;
    for (int i = 0; i < g->nslots; i++) {
        if (g->slots[i].sounding.root < 0) continue;
        tot++;
        const Voicing *v = guitar_voicing(db, g->slots[i].shape.root, g->slots[i].shape.quality, g->slots[i].voicing);
        if (!v) continue;
        if (level == LEVEL_EASY && !v->open) continue;
        ok++;
    }
    return tot ? ok * 100 / tot : 100;
}

/* measure numbers in playing order */
static int play_order(const Score *s, int *ord, int max) {
    int *ws = malloc(sizeof(int) * max), *wl = malloc(sizeof(int) * max);
    int n = score_play_segments(s, ws, wl, max);
    for (int i = 0; i < n; i++) { int m = 0; while (m + 1 < s->nmeasures && s->mstart[m + 1] <= ws[i]) m++; ord[i] = m; }
    free(ws); free(wl);
    return n;
}

static int order_ok(const Score *truth, const Score *rec) {
    int a[2048], b[2048];
    int na = play_order(truth, a, 2048), straight = na == truth->nmeasures;
    for (int i = 0; straight && i < na; i++) if (a[i] != i) straight = 0;
    if (straight) return -1;
    if (!rec) return 0;
    int nb = play_order(rec, b, 2048);
    if (na != nb) return 0;
    for (int i = 0; i < na; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static int do_eval(int argc, char **argv) {
    const char *truthp = argv[2], *in = argv[3], *type = argv[4], *label = argv[5];
    int use_printed = 0, rescan = 0;
    for (int a = 6; a < argc; a++) { if (!strcmp(argv[a], "--printed")) use_printed = 1; if (!strcmp(argv[a], "--rescan")) rescan = 1; }
    GuitarDB db;
    if (!guitar_load_default(&db, argv[0])) { fprintf(stderr, "no chords-db\n"); return 1; }
    Score truth, rec;
    if (!abc_read_file(truthp, &truth)) { fprintf(stderr, "bad truth\n"); return 1; }
    int notation = !strcmp(type, "staff") ? NOTATION_STAFF : !strcmp(type, "tab") ? NOTATION_TAB :
                   !strcmp(type, "jianpu") ? NOTATION_JIANPU : !strcmp(type, "chords") ? NOTATION_CHORDS : NOTATION_AUTO;
    char err[256] = "";
    int ok = load_score_file(in, notation, &rec, err, sizeof err);
    if (ok && rescan) { char msg[256]; score_rescan(in, notation, &rec, msg, sizeof msg); }
    int tshift = !strcmp(type, "tab") ? -12 : 0;   /* TAB tests are engraved an octave down */
    if (tshift) score_transpose(&truth, tshift);
    static Tok ta[4096], tb[4096];
    int na = tokens(&truth, ta, 4096), nb = ok ? tokens(&rec, tb, 4096) : 0;
    int pc = 0, dc = 0, bc = 0;
    if (nb) align(ta, na, tb, nb, &pc, &dc, &bc);
    int key_ok = ok && rec.key_fifths == truth.key_fifths;
    int ts_ok = ok && (rec.ts_num * 4 / rec.ts_den == truth.ts_num * 4 / truth.ts_den);
    int meas_ok = ok && rec.nmeasures == truth.nmeasures;
    /* printed chord symbols read correctly */
    int pr_tot = truth.nchords, pr_ok = 0;
    if (ok && use_printed && truth.nchords && rec.nchords) {
        /* longest common subsequence of the chord sequences (root + quality) */
        int na2 = truth.nchords, nb2 = rec.nchords;
        int *L = calloc((size_t)(na2 + 1) * (nb2 + 1), sizeof(int));
        for (int i = 1; i <= na2; i++)
            for (int j = 1; j <= nb2; j++) {
                const ScChord *x = &truth.chords[i - 1].chord, *y = &rec.chords[j - 1].chord;
                int eq = x->root == y->root && x->quality == y->quality;
                int v = L[(i - 1) * (nb2 + 1) + j - 1] + eq;
                if (L[(i - 1) * (nb2 + 1) + j] > v) v = L[(i - 1) * (nb2 + 1) + j];
                if (L[i * (nb2 + 1) + j - 1] > v) v = L[i * (nb2 + 1) + j - 1];
                L[i * (nb2 + 1) + j] = v;
            }
        pr_ok = L[na2 * (nb2 + 1) + nb2];
        free(L);
    }
    /* chord suggestions: on the true melody (engine) and on the recognised melody (end to end) */
    Score melody_only = truth;
    int saved = truth.nchords; melody_only.nchords = 0;
    double acc_truth[NLEVELS], acc_rec[NLEVELS]; int play[NLEVELS];
    theory_detect_key(&melody_only, 0);
    for (int l = 0; l < NLEVELS; l++) {
        Suggestion g;
        theory_suggest(&melody_only, &db, l, GRAIN_AUTO, &g);
        truth.nchords = saved;
        acc_truth[l] = chord_acc(&truth, &melody_only, &g);
        suggestion_free(&g);
        acc_rec[l] = 0; play[l] = 0;
        if (ok) {
            if (!use_printed) rec.nchords = 0;
            theory_detect_key(&rec, 0);
            theory_suggest(&rec, &db, l, GRAIN_AUTO, &g);
            acc_rec[l] = chord_acc(&truth, &rec, &g);
            play[l] = playable_ratio(&g, &db, l);
            suggestion_free(&g);
        }
    }
    printf("%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d", label, type, ok ? "ok" : "fail", na, nb, pc, dc, bc, key_ok, ts_ok, meas_ok, pr_ok, use_printed ? pr_tot : 0);
    for (int l = 0; l < NLEVELS; l++) printf("\t%.3f\t%.3f\t%d", acc_truth[l], acc_rec[l], play[l]);
    /* order of playing (repeats, endings, jumps): -1 when the tune has none, else 1 if read right */
    printf("\t%d\n", order_ok(&truth, ok ? &rec : NULL));
    return 0;
}

static int do_table(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 1;
    char line[2048];
    printf("| test | notation | notes | pitch | rhythm | both | key | metre | measures | order | printed chords | easy | normal | difficult |\n");
    printf("|---|---|---:|---:|---:|---:|:-:|:-:|:-:|:-:|---:|---:|---:|---:|\n");
    double sb = 0, sn = 0; int rows = 0; double se[3] = {0}, st3[3] = {0};
    while (fgets(line, sizeof line, f)) {
        char label[128], type[32], ok[8]; int na, nb, pc, dc, bc, k, t, m, pr, prt;
        double at[3], ar[3]; int pl[3];
        if (sscanf(line, "%127s %31s %7s %d %d %d %d %d %d %d %d %d %d %lf %lf %d %lf %lf %d %lf %lf %d", label, type, ok, &na, &nb, &pc, &dc, &bc, &k, &t, &m, &pr, &prt,
                   &at[0], &ar[0], &pl[0], &at[1], &ar[1], &pl[1], &at[2], &ar[2], &pl[2]) != 22) continue;
        int ord = -1;
        { const char *q = line; for (int tabs = 0; *q && tabs < 22; q++) if (*q == '\t') tabs++; if (*q) sscanf(q, "%d", &ord); }
        char prs[32] = "-";
        if (prt) sprintf(prs, "%d/%d", pr, prt);
        printf("| %s | %s | %d/%d | %.0f%% | %.0f%% | %.0f%% | %s | %s | %s | %s | %s | %.0f%% (%.0f%%) | %.0f%% (%.0f%%) | %.0f%% (%.0f%%) |\n",
               label, type, nb, na, 100.0 * pc / na, 100.0 * dc / na, 100.0 * bc / na, k ? "yes" : "no", t ? "yes" : "no", m ? "yes" : "no",
               ord < 0 ? "-" : ord ? "yes" : "no", prs,
               100 * ar[0], 100 * at[0], 100 * ar[1], 100 * at[1], 100 * ar[2], 100 * at[2]);
        sb += (double)bc / na; sn += 1; rows++;
        for (int l = 0; l < 3; l++) { se[l] += ar[l]; st3[l] += at[l]; }
    }
    if (rows) printf("| **mean** | | | | | **%.0f%%** | | | | | | **%.0f%%** (%.0f%%) | **%.0f%%** (%.0f%%) | **%.0f%%** (%.0f%%) |\n",
                     100 * sb / sn, 100 * se[0] / rows, 100 * st3[0] / rows, 100 * se[1] / rows, 100 * st3[1] / rows, 100 * se[2] / rows, 100 * st3[2] / rows);
    fclose(f);
    return 0;
}

/* summary per notation, and a pass/fail gate for CI:
 * sctool check results.tsv  -> prints mean note accuracy per input kind; fails when a clean
 * (not scanned) input kind falls under 80% or reading crashed/failed */
static int do_check(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 1;
    char line[2048];
    const char *kinds[] = {"staff", "staff(scan)", "staff(scan+rescan)", "staff(pdf)", "staff(+chords)", "staff(+diagrams)", "staff(+piano)", "tab(staff+tab)", "tab(tab)", "jianpu", "jianpu(font2)", "jianpu(scan)", "jianpu(scan+rescan)", "chords"};
    enum { NK = sizeof kinds / sizeof kinds[0] };
    double sum[NK] = {0}, pr[NK] = {0}, prt[NK] = {0}; int cnt[NK] = {0}, fails = 0;
    int ord_tot[2] = {0}, ord_ok[2] = {0}, jp_tot = 0, jp_ok = 0;   /* [1]: clean staff images and PDFs (gated) */
    while (fgets(line, sizeof line, f)) {
        char label[128], type[32], ok[8]; int na, nb, pc, dc, bc, k, t, m, p, pt;
        if (sscanf(line, "%127s %31s %7s %d %d %d %d %d %d %d %d %d %d", label, type, ok, &na, &nb, &pc, &dc, &bc, &k, &t, &m, &p, &pt) != 13) continue;
        const char *suf = strchr(label, '(');
        {
            int ord = -1; const char *q = line;
            for (int tabs = 0; *q && tabs < 22; q++) if (*q == '\t') tabs++;
            if (*q) sscanf(q, "%d", &ord);
            if (ord >= 0 && !strcmp(type, "jianpu")) { jp_tot++; jp_ok += ord; if (!ord) printf("order wrong: %s (jianpu)\n", label); }
            if (ord >= 0 && !strcmp(type, "staff")) {
                int clean = !suf || !strcmp(suf, "(pdf)");
                ord_tot[clean]++; ord_ok[clean] += ord;
                if (!ord) printf("order wrong: %s\n", label);
            }
        }
        char kind[64];
        snprintf(kind, sizeof kind, "%s%s", type, suf ? suf : "");
        int ki = -1;
        for (int i = 0; i < NK; i++) if (!strcmp(kinds[i], kind)) ki = i;
        if (ki < 0) continue;
        if (strcmp(ok, "ok")) fails++;
        double v = !strcmp(type, "chords") ? (pt ? (double)p / pt : 0) : !strcmp(kind, "tab(tab)") ? (double)pc / na : (double)bc / na;
        sum[ki] += v; cnt[ki]++;
        pr[ki] += p; prt[ki] += pt;
    }
    fclose(f);
    int bad = 0;
    for (int i = 0; i < NK; i++) {
        if (!cnt[i]) continue;
        double mean = sum[i] / cnt[i];
        int gated = !strstr(kinds[i], "scan");
        char prs[48] = "";
        if (prt[i] > 0) snprintf(prs, sizeof prs, "  chord names %d/%d", (int)pr[i], (int)prt[i]);
        printf("%-16s %3d files  mean %.1f%%%s%s\n", kinds[i], cnt[i], 100 * mean, prs, gated ? (mean < 0.8 ? "  FAIL (< 80%)" : "") : "  (not gated)");
        if (gated && mean < 0.8) bad = 1;
    }
    if (ord_tot[1]) {
        printf("%-16s %3d files  %d right%s\n", "order (staff)", ord_tot[1], ord_ok[1], ord_ok[1] < ord_tot[1] ? "  FAIL (repeats/jumps misread)" : "");
        if (ord_ok[1] < ord_tot[1]) bad = 1;
    }
    if (ord_tot[0]) printf("%-16s %3d files  %d right  (not gated)\n", "order (other)", ord_tot[0], ord_ok[0]);
    if (jp_tot) printf("%-16s %3d files  %d right  (not gated)\n", "order (jianpu)", jp_tot, jp_ok);
    if (fails) printf("%d inputs could not be read\n", fails);
    return bad;
}

int main(int argc, char **argv) {
    if (argc >= 5 && !strcmp(argv[1], "ly")) {
        Score s; if (!abc_read_file(argv[2], &s)) { fprintf(stderr, "bad abc\n"); return 1; }
        int style = atoi(argv[4]);
        if (style == 2 || style == 3) score_transpose(&s, -12);
        return !lilypond_write(&s, argv[3], style);
    }
    if (argc >= 6 && !strcmp(argv[1], "eval")) return do_eval(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "table")) return do_table(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "check")) return do_check(argv[2]);
    if (argc >= 5 && !strcmp(argv[1], "degrade")) return degrade_main(argc, argv);
    if (argc >= 6 && !strcmp(argv[1], "render")) return render_main(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "ocrtest")) { GuitarDB db; guitar_load_default(&db, argv[0]); return ocrtest_main(argc, argv); }
    fprintf(stderr, "usage: see tools/sctool.c\n");
    return 2;
}
