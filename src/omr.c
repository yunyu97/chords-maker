/* omr.c - page-level recognition: decide what kind of notation a page shows
 * and hand it to the right reader. */
#include "omr.h"
#include "staff.h"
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
static int x_to_tick(const Anchor *a, int n, int staff, double x) {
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

/* tick of the event closest to x on a given staff, for placing chord symbols */
typedef struct { int staff; double x; int tick; } EvTick;

volatile int sc_progress_page, sc_progress_pages;

int omr_read_pages(const PageImage *pages, int npages, int notation, Score *s) {
    sc_progress_pages = npages;
    score_init(s);
    s->key_tonic = -1;
    EvList lists[256]; int nl = 0;
    memset(lists, 0, sizeof lists);
    static EvList acl[256]; int acl_of[256], nacl = 0;   /* accompaniment staves and their melody staff */
    int lpage[256]; float ly0[256], ly1[256], ld[256];   /* page area of each melody staff's system */
    StaffHeader hdr = {0, 0, 4, 4, 0};
    int any_staff = 0, any_tab = 0;
    /* chord symbols found above staves, kept with their staff list index and x */
    typedef struct { int list; double x; ScChord c; char text[24]; SrcBox box; } Sym;
    Sym syms[512]; int nsym = 0;
    int all_jianpu = 1;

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
        int ns = (notation == NOTATION_JIANPU || notation == NOTATION_CHORDS) ? 0 : find_staves(&b, st, 64);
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
            if (notation != NOTATION_CHORDS) got = jianpu_read_page(&b, page, s);
            if (!got) { got = chordsheet_read_page(&b, page, s); }
            else all_jianpu = all_jianpu && 1;
            bin_free(&b); free(im.px);
            continue;
        }
        all_jianpu = 0;
        Bin nb = bin_clone(&b);
        remove_staff_lines(&nb, st, ns);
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
                    /* pair with the notation staff above: take pitches from TAB by x */
                    EvList *nl_prev = &lists[nl - 1];
                    for (int a = 0; a < nl_prev->n; a++) {
                        Ev *e = &nl_prev->e[a];
                        if (e->barline || e->is_rest) continue;
                        int best = -1; double bd = st[i].d * 1.2;
                        for (int k = 0; k < tab.n; k++) if (!tab.e[k].barline && fabs(tab.e[k].x - e->x) < bd) { bd = fabs(tab.e[k].x - e->x); best = k; }
                        if (best >= 0) { e->npitch = tab.e[best].npitch; memcpy(e->pitch, tab.e[best].pitch, sizeof e->pitch); }
                    }
                    free(tab.e);
                    ly1[nl - 1] = (float)(st[i].y[5] + st[i].d);
                } else {
                    lpage[nl] = page; ly0[nl] = (float)(st[i].y[0] - st[i].d); ly1[nl] = (float)(st[i].y[5] + st[i].d); ld[nl] = (float)st[i].d;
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
                    for (int k = 0; k < acl[nacl].n; k++) {
                        const Ev *bar = &acl[nacl].e[k];
                        if (!bar->barline) continue;
                        int have = 0, pos = mel->n;
                        for (int m = 0; m < mel->n; m++) {
                            if (mel->e[m].barline && fabs(mel->e[m].x - bar->x) < 1.2 * st[i].d) have = 1;
                            if (pos == mel->n && mel->e[m].x > bar->x) pos = m;
                        }
                        if (have || pos == 0) continue;   /* nothing before it: the start of the system */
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
            if (getenv("SC_TIME")) fprintf(stderr, "    melody staff %.3f s, chord names %.3f s\n", tr1 - tr0, tnow() - tr1);
            for (int k = 0; k < nw && nsym < 512; k++) {
                syms[nsym].list = nl; syms[nsym].x = words[k].x0; syms[nsym].c = words[k].chord;
                snprintf(syms[nsym].text, sizeof syms[nsym].text, "%s", words[k].text);
                syms[nsym].box.page = page; syms[nsym].box.x = words[k].x0; syms[nsym].box.y = words[k].y0;
                syms[nsym].box.w = words[k].x1 - words[k].x0 + 1; syms[nsym].box.h = words[k].y1 - words[k].y0 + 1;
                nsym++;
            }
            lpage[nl] = page; ly0[nl] = (float)(st[i].y[0] - st[i].d); ly1[nl] = (float)(st[i].y[4] + st[i].d); ld[nl] = (float)st[i].d;
            nl++;
        }
        TMARK("read staves");
        integral_free(&I);
        free(c); free(labels); free(oc); free(olabels);
        bin_free(&nb); bin_free(&b); free(im.px);
    }
    (void)all_jianpu;
    if (nl > 0) {
        s->src = any_staff ? SRC_STAFF : SRC_TAB;
        if (any_tab && any_staff) s->src = SRC_TAB;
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
