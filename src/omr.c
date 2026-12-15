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

/* tick of the event closest to x on a given staff, for placing chord symbols */
typedef struct { int staff; double x; int tick; } EvTick;

volatile int sc_progress_page, sc_progress_pages;

int omr_read_pages(const PageImage *pages, int npages, int notation, Score *s) {
    sc_progress_pages = npages;
    score_init(s);
    s->key_tonic = -1;
    EvList lists[256]; int nl = 0;
    memset(lists, 0, sizeof lists);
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
                } else {
                    lists[nl++] = tab;
                }
                continue;
            }
            any_staff = 1;
            if (!first_in_system) {
                /* lower staves of a piano system: add their notes as harmony (voice 1) later */
                EvList low = {0};
                StaffHeader h2 = hdr;
                read_notation_staff(&b, &nb, &I, c, nc, labels, &st[i], page, &h2, &low, 1);
                /* attach the lowest note under each melody event as extra pitch evidence */
                EvList *mel = &lists[nl - 1];
                for (int a = 0; a < mel->n; a++) {
                    Ev *e = &mel->e[a];
                    if (e->barline || e->is_rest) continue;
                    for (int k = 0; k < low.n; k++) {
                        if (low.e[k].barline || low.e[k].is_rest) continue;
                        if (fabs(low.e[k].x - e->x) < st[i].d * 1.5)
                            for (int q = 0; q < low.e[k].npitch && e->npitch < SC_MAXPITCH; q++) e->pitch[e->npitch++] = low.e[k].pitch[q];
                    }
                }
                free(low.e);
                continue;
            }
            read_notation_staff(&b, &nb, &I, c, nc, labels, &st[i], page, &hdr, &lists[nl], nl > 0);
            /* chord symbols above the staff */
            OcrWord words[64];
            int nw = ocr_chord_symbols(&b, oc, onc, olabels, &st[i], words, 64);
            for (int k = 0; k < nw && nsym < 512; k++) {
                syms[nsym].list = nl; syms[nsym].x = words[k].x0; syms[nsym].c = words[k].chord;
                snprintf(syms[nsym].text, sizeof syms[nsym].text, "%s", words[k].text);
                syms[nsym].box.page = page; syms[nsym].box.x = words[k].x0; syms[nsym].box.y = words[k].y0;
                syms[nsym].box.w = words[k].x1 - words[k].x0 + 1; syms[nsym].box.h = words[k].y1 - words[k].y0 + 1;
                nsym++;
            }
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
        events_to_score(s, lists, nl, &hdr);
        /* place chord symbols at the tick of the nearest event on their staff */
        /* rebuild ticks: walk the lists the same way events_to_score did */
        int ni = 0;
        for (int l = 0; l < nl; l++) {
            int first_note = ni;
            int cnt = 0;
            for (int i = 0; i < lists[l].n; i++) if (!lists[l].e[i].barline) cnt++;
            /* notes of list l are s->notes[first_note .. first_note+cnt) unless clipped; match by box */
            for (int k = 0; k < nsym; k++) {
                if (syms[k].list != l) continue;
                int best = -1; double bd = 1e9;
                for (int n = first_note; n < s->nnotes && n < first_note + cnt + 4; n++) {
                    if (s->notes[n].box.page != syms[k].box.page) continue;
                    double dx = fabs(s->notes[n].box.x - syms[k].x);
                    if (dx < bd) { bd = dx; best = n; }
                }
                if (best < 0) continue;
                ChordSym *cs = score_add_chord(s);
                cs->start = s->notes[best].start; cs->chord = syms[k].c; cs->box = syms[k].box;
                snprintf(cs->text, sizeof cs->text, "%s", syms[k].text);
            }
            ni += cnt;
        }
        score_finish(s);
    } else if (s->nnotes || s->nchords) {
        score_finish(s);
    }
    for (int l = 0; l < nl; l++) free(lists[l].e);
    return s->nnotes > 0 || s->nchords > 0;
}
