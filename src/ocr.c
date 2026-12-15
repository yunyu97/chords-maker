/* ocr.c - a small glyph recogniser for the text that matters on music pages:
 * chord names, TAB fret numbers and jianpu digits.
 *
 * Templates are rendered at start-up from the bundled open fonts (DejaVu, Liberation)
 * with stb_truetype. A glyph is described by a 16x16 ink-density grid plus its aspect
 * ratio and matched to the nearest template. ScChord names are decoded with a closed
 * grammar (root, accidental, suffix, slash bass), which corrects most single-glyph
 * confusions such as s/5 or b/6.
 */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC   /* raylib carries its own copy */
#include "stb_truetype.h"
#include "ocr.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define GS 16
#define NFEAT (GS * GS)

typedef struct { int cp; float f[NFEAT]; float asp; } Tmpl;

static Tmpl *tmpl; static int ntmpl;
static int ocr_ready = -1;

/* classes we can recognise (Unicode code points) */
static const int CLASSES[] = {
    '0','1','2','3','4','5','6','7','8','9',
    'A','B','C','D','E','F','G','M',
    'a','b','d','g','i','j','m','o','s','u',
    '#','+','-','/','(',')','=',
    0x266F /* sharp */, 0x266D /* flat */, 0x25B3 /* white triangle */, 0x0394 /* Delta */,
    0x00B0 /* degree */, 0x00F8 /* o-slash */,
};
#define NCLASS ((int)(sizeof CLASSES / sizeof CLASSES[0]))

static int class_index(int cp) { for (int i = 0; i < NCLASS; i++) if (CLASSES[i] == cp) return i; return -1; }

static void feature_from_bitmap(const unsigned char *bm, int stride, int x0, int y0, int w, int h, float *f, float *asp) {
    for (int j = 0; j < GS; j++)
        for (int i = 0; i < GS; i++) {
            int s = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    int px = x0 + (int)((i + (sx + 0.5) / 4.0) * w / GS);
                    int py = y0 + (int)((j + (sy + 0.5) / 4.0) * h / GS);
                    if (px >= x0 + w) px = x0 + w - 1;
                    if (py >= y0 + h) py = y0 + h - 1;
                    s += bm[(size_t)py * stride + px] ? 1 : 0;
                }
            f[j * GS + i] = s / 16.0f;
        }
    *asp = (float)log((w + 1.0) / (h + 1.0));
}

static void add_font(const char *path) {
    size_t n;
    unsigned char *buf = sc_read_file(path, &n);
    if (!buf) return;
    stbtt_fontinfo fi;
    if (!stbtt_InitFont(&fi, buf, stbtt_GetFontOffsetForIndex(buf, 0))) { free(buf); return; }
    float scale = stbtt_ScaleForPixelHeight(&fi, 64);
    for (int c = 0; c < NCLASS; c++) {
        if (!stbtt_FindGlyphIndex(&fi, CLASSES[c])) continue;
        int w, h, xo, yo;
        unsigned char *bm = stbtt_GetCodepointBitmap(&fi, scale, scale, CLASSES[c], &w, &h, &xo, &yo);
        if (!bm || w <= 0 || h <= 0) { if (bm) stbtt_FreeBitmap(bm, NULL); continue; }
        for (int i = 0; i < w * h; i++) bm[i] = bm[i] >= 110;
        int x0 = w, y0 = h, x1 = -1, y1 = -1;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (bm[y * w + x]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        if (x1 >= x0) {
            tmpl = realloc(tmpl, sizeof(Tmpl) * (ntmpl + 1));
            Tmpl *t = &tmpl[ntmpl++];
            t->cp = CLASSES[c];
            feature_from_bitmap(bm, w, x0, y0, x1 - x0 + 1, y1 - y0 + 1, t->f, &t->asp);
        }
        stbtt_FreeBitmap(bm, NULL);
    }
    free(buf);
}

int ocr_init(void) {
    if (ocr_ready >= 0) return ocr_ready;
    const char *fonts[] = {"fonts/DejaVuSans.ttf", "fonts/DejaVuSerif.ttf", "fonts/DejaVuSans-Bold.ttf",
                           "fonts/LiberationSans-Regular.ttf", "fonts/LiberationSans-Bold.ttf",
                           "fonts/LiberationSerif-Regular.ttf", "fonts/LiberationSerif-Bold.ttf",
                           "fonts/DejaVuSerif-Bold.ttf", "fonts/NotoSans-Regular.ttf", "fonts/texgyreschola-regular.otf", "fonts/texgyreschola-bold.otf", NULL};
    char path[1100];
    for (int i = 0; fonts[i]; i++) if (sc_find_data(fonts[i], path, sizeof path)) add_font(path);
    ocr_ready = ntmpl > 0;
    if (!ocr_ready) fprintf(stderr, "chords-maker: OCR fonts not found (data/fonts); chord names and digits cannot be read\n");
    return ocr_ready;
}

/* ------------------------------------------------------------------ glyphs */

typedef struct {
    int x0, y0, x1, y1;
    int ids[4], nid;
    float dist[NCLASS];   /* best distance per class */
} Glyph;

static void glyph_feature(const Bin *b, const int *labels, const Glyph *g, float *f, float *asp) {
    int w = g->x1 - g->x0 + 1, h = g->y1 - g->y0 + 1;
    unsigned char *bm = calloc((size_t)w * h, 1);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int X = g->x0 + x, Y = g->y0 + y;
            if (!BIN(b, X, Y)) continue;
            if (labels) {
                int l = labels[(size_t)Y * b->w + X], in = 0;
                for (int k = 0; k < g->nid; k++) if (g->ids[k] == l) in = 1;
                if (!in) continue;
            }
            bm[(size_t)y * w + x] = 1;
        }
    feature_from_bitmap(bm, w, 0, 0, w, h, f, asp);
    free(bm);
}

static void glyph_classify(const Bin *b, const int *labels, Glyph *g) {
    float f[NFEAT], asp;
    glyph_feature(b, labels, g, f, &asp);
    for (int c = 0; c < NCLASS; c++) g->dist[c] = 1e9f;
    for (int t = 0; t < ntmpl; t++) {
        float d = 0;
        for (int i = 0; i < NFEAT; i++) { float e = f[i] - tmpl[t].f[i]; d += e * e; }
        float da = asp - tmpl[t].asp;
        d += 12.0f * da * da;
        int c = class_index(tmpl[t].cp);
        if (c >= 0 && d < g->dist[c]) g->dist[c] = d;
    }
}

static float dist_of(const Glyph *g, int cp) { int c = class_index(cp); return c >= 0 ? g->dist[c] : 1e9f; }

static int best_of(const Glyph *g, const int *cps, int n, float *d) {
    int best = cps[0]; float bd = 1e9f;
    for (int i = 0; i < n; i++) { float x = dist_of(g, cps[i]); if (x < bd) { bd = x; best = cps[i]; } }
    *d = bd;
    return best;
}

int ocr_best_digit(const Bin *b, const int *labels, int x0, int y0, int x1, int y1, const int *ids, int nid, float *dist) {
    if (!ocr_init()) return -1;
    Glyph g = {x0, y0, x1, y1, {0}, 0, {0}};
    for (int i = 0; ids && i < nid && i < 4; i++) g.ids[g.nid++] = ids[i];
    glyph_classify(b, g.nid ? labels : NULL, &g);
    static const int D[] = {'0','1','2','3','4','5','6','7','8','9'};
    float d; int c = best_of(&g, D, 10, &d);
    if (dist) *dist = d;
    return c - '0';
}

/* classify a glyph given as a 0/1 bitmap (w*h, tight box) among the code points */
int ocr_classify_bitmap(const unsigned char *bm, int w, int h, const int *cps, int ncp, float *dist) {
    if (!ocr_init()) return -1;
    float f[NFEAT], asp;
    feature_from_bitmap(bm, w, 0, 0, w, h, f, &asp);
    Glyph g; memset(&g, 0, sizeof g);
    for (int c = 0; c < NCLASS; c++) g.dist[c] = 1e9f;
    for (int t = 0; t < ntmpl; t++) {
        float d = 0;
        for (int i = 0; i < NFEAT; i++) { float e = f[i] - tmpl[t].f[i]; d += e * e; }
        float da = asp - tmpl[t].asp;
        d += 12.0f * da * da;
        int c = class_index(tmpl[t].cp);
        if (c >= 0 && d < g.dist[c]) g.dist[c] = d;
    }
    float d; int c = best_of(&g, cps, ncp, &d);
    if (dist) *dist = d;
    return c;
}

/* best class among a set, for callers outside (jianpu) */
int ocr_best_class(const Bin *b, const int *labels, int x0, int y0, int x1, int y1, const int *ids, int nid,
                   const int *cps, int ncp, float *dist) {
    if (!ocr_init()) return -1;
    Glyph g = {x0, y0, x1, y1, {0}, 0, {0}};
    for (int i = 0; i < nid && i < 4; i++) g.ids[g.nid++] = ids[i];
    glyph_classify(b, labels, &g);
    float d; int c = best_of(&g, cps, ncp, &d);
    if (dist) *dist = d;
    return c;
}

/* ------------------------------------------------------------------ chord grammar */

static const char *SUFFIXES[] = {
    "", "m", "7", "m7", "maj7", "M7", "\xE2\x96\xB3", "\xE2\x96\xB3" "7", "\xCE\x94", "\xCE\x94" "7", "ma7",
    "sus4", "sus2", "sus", "dim", "\xC2\xB0", "\xC2\xB0" "7", "dim7", "o", "o7", "aug", "+",
    "6", "m6", "9", "add9", "add2", "2", "m9", "maj9", "\xC3\xB8", "\xC3\xB8" "7", "m7b5", "m7\xE2\x99\xAD" "5",
    "7sus4", "7sus", "5", "-", "-7", "11", "13", "69", "mi", "mi7", "min", "min7", NULL};

static int utf8_cps(const char *s, int *out, int max) {
    int n = 0;
    while (*s && n < max) {
        int cp = (unsigned char)*s++;
        if (cp >= 0xC0) { int k = cp >= 0xE0 ? 2 : 1; cp &= k == 2 ? 0x0F : 0x1F; while (k-- && *s) cp = (cp << 6) | (*s++ & 0x3F); }
        out[n++] = cp;
    }
    return n;
}

static void cp_to_utf8(int cp, char **p) {
    char *o = *p;
    if (cp < 0x80) *o++ = (char)cp;
    else if (cp < 0x800) { *o++ = (char)(0xC0 | (cp >> 6)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    else { *o++ = (char)(0xE0 | (cp >> 12)); *o++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    *p = o;
}

static const int ROOTS[] = {'A','B','C','D','E','F','G'};
static const int ACCS[] = {'#','b',0x266F,0x266D};

/* decode a word of n glyphs as a chord; returns average cost or 1e9 */
static float decode_chord(Glyph *g, int n, char *text, int textlen) {
    float best = 1e9f;
    char bt[64] = "";
    if (n < 1 || n > 9) return best;
    for (int si = 0; SUFFIXES[si]; si++) {
        int scp[12]; int sl = utf8_cps(SUFFIXES[si], scp, 12);
        for (int acc = 0; acc <= 1; acc++)
            for (int bass = 0; bass <= 3; bass++) {
                if (bass == 1) continue;   /* bass is "/X" or "/Xb" */
                int len = 1 + acc + sl + bass;
                if (len != n) continue;
                float cost = 0, worst = 0, d;
                int k = 0;
                char buf[64], *o = buf;
                int r = best_of(&g[k++], ROOTS, 7, &d); cost += d; if (d > worst) worst = d; cp_to_utf8(r, &o);
                if (acc) { int a = best_of(&g[k++], ACCS, 4, &d); cost += d; if (d > worst) worst = d; cp_to_utf8(a == 0x266F ? '#' : a == 0x266D ? 'b' : a, &o); }
                for (int i = 0; i < sl; i++) { d = dist_of(&g[k++], scp[i]); cost += d; if (d > worst) worst = d; cp_to_utf8(scp[i], &o); }
                if (bass) {
                    d = dist_of(&g[k++], '/'); cost += d; if (d > worst) worst = d; *o++ = '/';
                    int br = best_of(&g[k++], ROOTS, 7, &d); cost += d; if (d > worst) worst = d; cp_to_utf8(br, &o);
                    if (bass == 3) { int a = best_of(&g[k++], ACCS, 4, &d); cost += d; if (d > worst) worst = d; *o++ = (a == 0x266F || a == '#') ? '#' : 'b'; }
                }
                *o = 0;
                float avg = cost / n;
                if (worst > 60) avg += 30;
                if (avg < best) { best = avg; snprintf(bt, sizeof bt, "%s", buf); }
            }
    }
    snprintf(text, textlen, "%s", bt);
    return best;
}

/* map our decoded spelling to something chord_parse understands */
static int parse_decoded(const char *t, ScChord *c) {
    char buf[64]; const char *p = t; char *o = buf;
    while (*p && o - buf < 60) {
        if (!strncmp(p, "\xE2\x96\xB3", 3) || !strncmp(p, "\xCE\x94", 2)) {
            int is7 = 0; p += (*p == '\xE2') ? 3 : 2; if (*p == '7') { p++; is7 = 1; }
            (void)is7; strcpy(o, "maj7"); o += 4; continue;
        }
        if (!strncmp(p, "\xC2\xB0", 2)) { p += 2; if (*p == '7') { p++; strcpy(o, "dim7"); o += 4; } else { strcpy(o, "dim"); o += 3; } continue; }
        if (!strncmp(p, "\xC3\xB8", 2)) { p += 2; if (*p == '7') p++; strcpy(o, "m7b5"); o += 4; continue; }
        if (!strncmp(p, "\xE2\x99\xAD", 3)) { p += 3; *o++ = 'b'; continue; }
        *o++ = *p++;
    }
    *o = 0;
    return chord_parse(buf, c);
}

/* ------------------------------------------------------------------ word finding */

static int glyph_cmp(const void *a, const void *b) { return ((const Glyph *)a)->x0 - ((const Glyph *)b)->x0; }

/* Build glyphs from components in a rectangle (merging dots of i/j and the bars of =). */
static int collect_glyphs(const Comp *c, int nc, int x0, int y0, int x1, int y1, int minh, int maxh, Glyph *out, int max, const char *skip) {
    int n = 0;
    for (int k = 0; k < nc && n < max; k++) {
        const Comp *q = &c[k];
        if (skip && skip[k]) continue;
        if (q->x0 < x0 || q->x1 > x1 || q->y0 < y0 || q->y1 > y1) continue;
        int h = q->y1 - q->y0 + 1, w = q->x1 - q->x0 + 1;
        if (h > maxh || w > maxh * 3) continue;
        if (h < 2 && w < 2) continue;
        if (w * 7 < h) continue;   /* bar lines and stems */
        Glyph *g = &out[n++];
        memset(g, 0, sizeof *g);
        g->x0 = q->x0; g->y0 = q->y0; g->x1 = q->x1; g->y1 = q->y1; g->ids[0] = q->id; g->nid = 1;
    }
    (void)minh;
    qsort(out, n, sizeof(Glyph), glyph_cmp);
    /* merge small pieces that sit above/below another glyph and overlap it horizontally */
    for (int i = 0; i < n; i++) {
        if (out[i].nid == 0) continue;
        for (int j = 0; j < n; j++) {
            if (i == j || out[j].nid == 0) continue;
            Glyph *a = &out[i], *b = &out[j];
            int wa = a->x1 - a->x0 + 1, wb = b->x1 - b->x0 + 1;
            int ha = a->y1 - a->y0 + 1, hb = b->y1 - b->y0 + 1;
            int ov = (a->x1 < b->x1 ? a->x1 : b->x1) - (a->x0 > b->x0 ? a->x0 : b->x0) + 1;
            int narrow = wa < wb ? wa : wb;
            int gapy = b->y0 > a->y1 ? b->y0 - a->y1 : a->y0 - b->y1;
            int small = (long)wb * hb * 4 < (long)wa * ha;   /* b is much smaller (an i-dot) */
            int bars = (hb * 3 < wb && ha * 3 < wa && abs(wa - wb) < wa / 3);  /* = sign */
            if (ov >= narrow * 6 / 10 && gapy < ha && (small || bars) && a->nid < 4) {
                if (b->x0 < a->x0) a->x0 = b->x0; if (b->x1 > a->x1) a->x1 = b->x1;
                if (b->y0 < a->y0) a->y0 = b->y0; if (b->y1 > a->y1) a->y1 = b->y1;
                for (int k = 0; k < b->nid && a->nid < 4; k++) a->ids[a->nid++] = b->ids[k];
                b->nid = 0;
            }
        }
    }
    int m = 0;
    for (int i = 0; i < n; i++) if (out[i].nid) out[m++] = out[i];
    return m;
}

static int words_to_chords_line(const Bin *b, const int *labels, Glyph *g, int n, OcrWord *out, int max, float maxcost);

/* glyphs from several text lines: split into lines first (by vertical position) */
static int words_to_chords(const Bin *b, const int *labels, Glyph *g, int n, OcrWord *out, int max, float maxcost) {
    if (n <= 0) return 0;
    int *line = malloc(sizeof(int) * n), nl = 0;
    double ly[256]; int lh[256];
    for (int i = 0; i < n; i++) {
        double cy = (g[i].y0 + g[i].y1) / 2.0; int h = g[i].y1 - g[i].y0 + 1;
        int best = -1;
        for (int l = 0; l < nl; l++) {
            /* superscripts sit higher: accept glyphs whose box overlaps the line's band */
            double top = ly[l] - lh[l] * 0.75, bot = ly[l] + lh[l] * 0.5;
            if (cy > top && cy < bot) { best = l; break; }
        }
        if (best < 0 && nl < 256) { best = nl++; ly[best] = cy; lh[best] = h; }
        line[i] = best;
        if (best >= 0 && h > lh[best]) { lh[best] = h; ly[best] = cy; }
    }
    Glyph *lg = malloc(sizeof(Glyph) * n);
    int nw = 0;
    for (int l = 0; l < nl && nw < max; l++) {
        int m = 0;
        for (int i = 0; i < n; i++) if (line[i] == l) lg[m++] = g[i];
        nw += words_to_chords_line(b, labels, lg, m, out + nw, max - nw, maxcost);
    }
    free(lg); free(line);
    return nw;
}

/* split a sorted glyph list into words (by horizontal gaps) and decode the words that read as chords */
static int words_to_chords_line(const Bin *b, const int *labels, Glyph *g, int n, OcrWord *out, int max, float maxcost) {
    int nw = 0;
    int i = 0;
    while (i < n && nw < max) {
        int j = i + 1;
        int hmax = g[i].y1 - g[i].y0 + 1;
        while (j < n) {
            int h = g[j].y1 - g[j].y0 + 1; if (h > hmax) hmax = h;
            int gap = g[j].x0 - g[j - 1].x1;
            int vov = (g[j].y1 < g[i].y1 ? g[j].y1 : g[i].y1) - (g[j].y0 > g[i].y0 ? g[j].y0 : g[i].y0);
            if (gap > hmax * 0.5 || vov < -hmax / 2) break;
            j++;
        }
        int len = j - i;
        if (len <= 9) {
            for (int k = i; k < j; k++) glyph_classify(b, labels, &g[k]);
            char text[64];
            float cost = decode_chord(&g[i], len, text, sizeof text);
            ScChord ch;
            if (cost < maxcost && parse_decoded(text, &ch)) {
                OcrWord *w = &out[nw++];
                w->x0 = g[i].x0; w->x1 = g[j - 1].x1; w->y0 = g[i].y0; w->y1 = g[i].y1;
                for (int k = i; k < j; k++) { if (g[k].y0 < w->y0) w->y0 = g[k].y0; if (g[k].y1 > w->y1) w->y1 = g[k].y1; }
                snprintf(w->text, sizeof w->text, "%s", text);
                w->chord = ch;
                if (getenv("SC_DEBUG")) fprintf(stderr, "  chord word '%s' cost %.1f at %d,%d\n", text, cost, w->x0, w->y0);
            } else if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 1) {
                fprintf(stderr, "  word of %d glyphs at %d,%d -> '%s' cost %.1f rejected:", len, g[i].x0, g[i].y0, text, cost);
                for (int k = i; k < j; k++) fprintf(stderr, " [%d,%d %dx%d]", g[k].x0, g[k].y0, g[k].x1 - g[k].x0 + 1, g[k].y1 - g[k].y0 + 1);
                fprintf(stderr, "\n");
            }
        }
        i = j;
    }
    return nw;
}

#define CHORD_MAXCOST 26.0f

int ocr_chord_symbols(const Bin *nb, const Comp *c, int nc, const int *labels, const Staff *st, int y_limit, OcrWord *out, int max) {
    if (!ocr_init()) return 0;
    double d = st->d;
    /* chord names (often with fretboard diagrams under them) can sit high above the melody
       staff; look up to just below the previous system */
    int y0 = (int)(st->y[0] - 12.0 * d), y1 = (int)(st->y[0] - 0.4 * d);
    if (y0 < y_limit) y0 = y_limit;
    if (y0 < 0) y0 = 0;
    Glyph *g = malloc(sizeof(Glyph) * 512);
    int n = collect_glyphs(c, nc, st->x0 - (int)d, y0, st->x1 + (int)(2 * d), y1, 0, (int)(3.5 * d), g, 512, NULL);
    /* keep the lowest text line above the staff: chord names sit right above it, a title further up */
    int nw = words_to_chords(nb, labels, g, n, out, max, CHORD_MAXCOST);
    free(g);
    return nw;
}

int ocr_chords_in_rect(const Bin *b, const Comp *c, int nc, const int *labels, int x0, int y0, int x1, int y1, int maxh, OcrWord *out, int max) {
    if (!ocr_init()) return 0;
    Glyph *g = malloc(sizeof(Glyph) * 1024);
    int n = collect_glyphs(c, nc, x0, y0, x1, y1, 0, maxh, g, 1024, NULL);
    int nw = words_to_chords(b, labels, g, n, out, max, CHORD_MAXCOST);
    free(g);
    return nw;
}

/* ------------------------------------------------------------------ chord sheets */

int chordsheet_read_page(const Bin *b, int page, Score *s) {
    if (!ocr_init()) return 0;
    Comp *c; int *labels;
    int nc = bin_components(b, &c, &labels);
    Glyph *g = malloc(sizeof(Glyph) * (nc + 1));
    int n = collect_glyphs(c, nc, 0, 0, b->w - 1, b->h - 1, 0, b->h / 10, g, nc + 1, NULL);
    /* text lines: cluster glyphs by vertical centre */
    int *line = malloc(sizeof(int) * (n + 1));
    for (int i = 0; i < n; i++) line[i] = -1;
    int nl = 0;
    double ly[512]; int lh[512];
    for (int i = 0; i < n; i++) {
        double cy = (g[i].y0 + g[i].y1) / 2.0; int h = g[i].y1 - g[i].y0 + 1;
        int best = -1;
        for (int l = 0; l < nl; l++) if (fabs(ly[l] - cy) < 0.6 * (h > lh[l] ? h : lh[l])) { best = l; break; }
        if (best < 0 && nl < 512) { best = nl++; ly[best] = cy; lh[best] = h; }
        if (best >= 0) { line[i] = best; if (h > lh[best]) lh[best] = h; }
    }
    /* bar lines: tall thin components */
    typedef struct { int x, y0, y1; } Bar;
    Bar *bars = malloc(sizeof(Bar) * (nc + 1)); int nbar = 0;
    for (int k = 0; k < nc; k++) {
        int w = c[k].x1 - c[k].x0 + 1, h = c[k].y1 - c[k].y0 + 1;
        if (w * 8 < h && h > 20 && c[k].area > 0.7 * w * h) { bars[nbar].x = (c[k].x0 + c[k].x1) / 2; bars[nbar].y0 = c[k].y0; bars[nbar].y1 = c[k].y1; nbar++; }
    }
    /* sort lines top to bottom */
    int order[512]; for (int l = 0; l < nl; l++) order[l] = l;
    for (int a = 1; a < nl; a++) { int v = order[a], k = a; while (k > 0 && ly[order[k - 1]] > ly[v]) { order[k] = order[k - 1]; k--; } order[k] = v; }
    int ml = score_measure_len(s);
    int tick = 0, found = 0;
    OcrWord words[128];
    Glyph *lg = malloc(sizeof(Glyph) * (n + 1));
    for (int oi = 0; oi < nl; oi++) {
        int l = order[oi], m = 0;
        for (int i = 0; i < n; i++) if (line[i] == l) lg[m++] = g[i];
        int nw = words_to_chords(b, labels, lg, m, words, 128, CHORD_MAXCOST);
        /* a chord line has mostly chord words */
        int nwords = 1; for (int i = 1; i < m; i++) if (lg[i].x0 - lg[i - 1].x1 > lh[l] * 0.5) nwords++;
        if (nw == 0 || nw * 2 < nwords) continue;
        found += nw;
        /* bar lines crossing this text line split it into measures */
        int bx[64], nb2 = 0;
        for (int k = 0; k < nbar && nb2 < 64; k++) if (bars[k].y0 < ly[l] && bars[k].y1 > ly[l] - lh[l] * 0.3) bx[nb2++] = bars[k].x;
        for (int a = 1; a < nb2; a++) { int v = bx[a], k = a; while (k > 0 && bx[k - 1] > v) { bx[k] = bx[k - 1]; k--; } bx[k] = v; }
        if (nb2 >= 2) {
            for (int mm = 0; mm + 1 < nb2; mm++) {
                int in = 0;
                for (int w = 0; w < nw; w++) if (words[w].x0 > bx[mm] && words[w].x0 < bx[mm + 1]) in++;
                score_add_measure(s, tick);
                for (int w = 0; w < nw; w++) {
                    if (!(words[w].x0 > bx[mm] && words[w].x0 < bx[mm + 1])) continue;
                    double frac = (double)(words[w].x0 - bx[mm]) / (bx[mm + 1] - bx[mm]);
                    int beat = TPQ * 4 / s->ts_den;
                    int t = tick + (int)lround(frac * ml / beat) * beat;
                    if (in == 1) t = tick;
                    ChordSym *cs = score_add_chord(s);
                    cs->start = t; cs->chord = words[w].chord;
                    snprintf(cs->text, sizeof cs->text, "%s", words[w].text);
                    cs->box.page = page; cs->box.x = words[w].x0; cs->box.y = words[w].y0;
                    cs->box.w = words[w].x1 - words[w].x0; cs->box.h = words[w].y1 - words[w].y0;
                }
                tick += ml;
            }
        } else {
            /* no bars: one chord per measure */
            for (int w = 0; w < nw; w++) {
                score_add_measure(s, tick);
                ChordSym *cs = score_add_chord(s);
                cs->start = tick; cs->chord = words[w].chord;
                snprintf(cs->text, sizeof cs->text, "%s", words[w].text);
                cs->box.page = page; cs->box.x = words[w].x0; cs->box.y = words[w].y0;
                cs->box.w = words[w].x1 - words[w].x0; cs->box.h = words[w].y1 - words[w].y0;
                tick += ml;
            }
        }
    }
    if (found) { s->src = SRC_CHORDSHEET; s->end_tick = tick; }
    free(lg); free(bars); free(line); free(g); free(c); free(labels);
    return found > 0;
}
