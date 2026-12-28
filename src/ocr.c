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
    'S','T','c','e','l','n','p','.',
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
                           "fonts/DejaVuSerif-Bold.ttf", "fonts/NotoSans-Regular.ttf", "fonts/texgyreschola-regular.otf", "fonts/texgyreschola-bold.otf",
                           "fonts/texgyreschola-italic.otf", "fonts/LiberationSerif-Italic.ttf", NULL};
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
static int g_only_diag;
static float decode_chord(Glyph *g, int n, char *text, int textlen) {
    float best = 1e9f;
    char bt[64] = "";
    if (n < 1 || n > 9) return best;
    for (int si = 0; SUFFIXES[si]; si++) {
        int scp[12]; int sl = utf8_cps(SUFFIXES[si], scp, 12);
        for (int acc = 0; acc <= 1; acc++)
            for (int bass = 0; bass <= 4; bass++) {
                if (bass == 1) continue;   /* bass is "/X" or "/Xb"; 4: the accidental first, as in "/#F" */
                int len = 1 + acc + sl + (bass == 4 ? 3 : bass);
                if (len != n) continue;
                float cost = 0, worst = 0, d;
                int k = 0;
                char buf[64], *o = buf;
                int r = best_of(&g[k++], ROOTS, 7, &d); cost += d; if (d > worst) worst = d; cp_to_utf8(r, &o);
                if (acc) { int a = best_of(&g[k++], ACCS, 4, &d); cost += d; if (d > worst) worst = d; cp_to_utf8(a == 0x266F ? '#' : a == 0x266D ? 'b' : a, &o); }
                for (int i = 0; i < sl; i++) { d = dist_of(&g[k++], scp[i]); cost += d; if (d > worst) worst = d; cp_to_utf8(scp[i], &o); }
                if (bass) {
                    d = dist_of(&g[k++], '/'); cost += d; if (d > worst) worst = d; *o++ = '/';
                    int first = 0;
                    if (bass == 4) { first = best_of(&g[k++], ACCS, 4, &d); cost += d; if (d > worst) worst = d; }
                    int br = best_of(&g[k++], ROOTS, 7, &d); cost += d; if (d > worst) worst = d; cp_to_utf8(br, &o);
                    if (bass == 4) *o++ = (first == 0x266F || first == '#') ? '#' : 'b';
                    if (bass == 3) { int a = best_of(&g[k++], ACCS, 4, &d); cost += d; if (d > worst) worst = d; *o++ = (a == 0x266F || a == '#') ? '#' : 'b'; }
                }
                *o = 0;
                float avg = cost / n;
                if (g_only_diag && sl && scp[0] >= 0x80) avg += 6;   /* a small blurred "m" looks like these signs */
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
            if (ov >= narrow * 6 / 10 && gapy >= 0 && gapy < ha && (small || bars) && a->nid < 4) {   /* a dot above or a bar below, not an overhang */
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

/* chord diagrams (fretboard grids) found under the chord names of the current staff:
   a name right above one is almost surely a chord, so it may match less strictly */
typedef struct { int x0, y0, x1, y1; } DiagRect;
static DiagRect g_diag[64]; static int g_ndiag;
static int g_only_diag;   /* where names have diagrams, take nothing else for a name (lyrics, titles) */

static int above_diagram(int x0, int x1, int ybot, int h) {
    for (int k = 0; k < g_ndiag; k++)
        if (x0 < g_diag[k].x1 && x1 > g_diag[k].x0 && g_diag[k].y0 >= ybot - h && g_diag[k].y0 - ybot < 1.2 * h) return 1;
    return 0;
}

/* glyph g cut at the given columns (cuts[0..np-2]) into np parts, each tightened to its ink */
static int cut_glyph(const Bin *b, const int *labels, const Glyph *g, const int *cuts, int np, Glyph *out) {
    int cut[6]; cut[0] = g->x0; cut[np] = g->x1 + 1;
    for (int p = 1; p < np; p++) cut[p] = cuts[p - 1];
    for (int p = 0; p < np; p++) {
        if (cut[p + 1] - 1 < cut[p]) return 0;
        out[p] = *g; out[p].x0 = cut[p]; out[p].x1 = cut[p + 1] - 1;
        int y0 = out[p].y1, y1 = out[p].y0;
        for (int y = g->y0; y <= g->y1; y++)
            for (int x = out[p].x0; x <= out[p].x1; x++) {
                if (!BIN(b, x, y)) continue;
                int l = labels[(size_t)y * b->w + x], in = 0;
                for (int k = 0; k < g->nid; k++) if (g->ids[k] == l) in = 1;
                if (in) { if (y < y0) y0 = y; if (y > y1) y1 = y; }
            }
        if (y1 < y0) return 0;
        out[p].y0 = y0; out[p].y1 = y1;
        glyph_classify(b, labels, &out[p]);
    }
    return 1;
}

/* columns where glyph g is thin: places letters printed touching could be cut apart */
static int thin_columns(const Bin *b, const int *labels, const Glyph *g, int *xs, int max) {
    int w = g->x1 - g->x0 + 1, h = g->y1 - g->y0 + 1, n = 0;
    int *ink = calloc(w, sizeof(int));
    for (int x = 0; x < w; x++)
        for (int y = g->y0; y <= g->y1; y++) {
            int X = g->x0 + x;
            if (!BIN(b, X, y)) continue;
            int l = labels[(size_t)y * b->w + X];
            for (int k = 0; k < g->nid; k++) if (g->ids[k] == l) { ink[x]++; break; }
        }
    for (int x = (int)(0.12 * w); x < (int)(0.88 * w) && n < max; x++) {
        if (ink[x] > 0.45 * h) continue;
        int lmin = (x == 0 || ink[x] <= ink[x - 1]) && (x + 1 >= w || ink[x] <= ink[x + 1]);
        if (!lmin) continue;
        if (n > 0 && g->x0 + x - xs[n - 1] < 3) { if (ink[x] < ink[xs[n - 1] - g->x0]) xs[n - 1] = g->x0 + x; continue; }
        xs[n++] = g->x0 + x;
    }
    free(ink);
    return n;
}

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

/* "D/#F" with the sharp printed against the slash reads as "D/F": in the upper half, such a slash has
   rows with much more ink than the bare stroke of its lower end */
static void slash_sharp(const Bin *b, const int *labels, const Glyph *g, int n, char *text, int textlen) {
    char *sl = strchr(text, '/');
    if (!sl || !sl[1] || sl[2]) return;
    const Glyph *q = &g[n - 2];
    int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1, most = 0, low = 0, nlow = 0;
    if (w < 0.55 * h) return;
    for (int y = q->y0; y <= q->y1; y++) {
        int ink = 0;
        for (int x = q->x0; x <= q->x1; x++) if (bin_get(b, x, y) && labels[(size_t)y * b->w + x] == q->ids[0]) ink++;
        if (y < q->y0 + 0.6 * h) { if (ink > most) most = ink; }
        else if (y > q->y0 + 0.7 * h) { low += ink; nlow++; }
    }
    if (nlow && most * nlow >= 2.2 * low) { size_t l = strlen(text); if (l + 2 < (size_t)textlen) strcpy(text + l, "#"); }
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
            int wx0 = g[i].x0, wx1 = g[j - 1].x1, wy1 = g[i].y1;
            for (int k = i; k < j; k++) if (g[k].y1 > wy1) wy1 = g[k].y1;
            int over_diag = above_diagram(wx0, wx1, wy1, hmax);
            if (g_only_diag && g_ndiag >= 2 && !over_diag) { i = j; continue; }
            float mc = over_diag ? maxcost * (g_only_diag ? 1.5f : 2.2f) : maxcost;
            /* names over a diagram are matched less strictly, so their split readings are always
               compared too (a "C/" printed touching must not pass as some other chord) */
            if (over_diag || !(cost < mc && parse_decoded(text, &ch))) {
                /* letters printed touching ("sus", "m/"): cut a wide glyph at thin columns, in
                   every way that gives letter-sized parts, and keep the best reading */
                Glyph cur[16]; int cn = len;
                for (int k = 0; k < len; k++) cur[k] = g[i + k];
                for (int round = 0; round < 2; round++) {
                    float bestc = cost; Glyph bestg[16]; int bestn = 0; char bestt[64] = "";
                    for (int k = 0; k < cn; k++) {
                        int w = cur[k].x1 - cur[k].x0 + 1, h = cur[k].y1 - cur[k].y0 + 1;
                        if (w < 0.7 * h || h < hmax * 0.35) continue;
                        int xs[12], nx = thin_columns(b, labels, &cur[k], xs, 12);
                        for (int a1 = 0; a1 < nx; a1++)
                            for (int a2 = a1; a2 <= nx; a2++) {   /* a2 == nx: one cut only */
                                int cuts[2], np = 2; cuts[0] = xs[a1];
                                if (a2 < nx) { if (a2 == a1) continue; cuts[1] = xs[a2]; np = 3; }
                                int okw = 1, prev = cur[k].x0;
                                for (int q = 0; q < np - 1; q++) { if (cuts[q] - prev < 0.3 * h) okw = 0; prev = cuts[q]; }
                                if (cur[k].x1 + 1 - prev < 0.3 * h || !okw) continue;
                                if (cn - 1 + np > 9) continue;
                                Glyph tg[16]; int tn = 0;
                                for (int q = 0; q < k; q++) tg[tn++] = cur[q];
                                if (!cut_glyph(b, labels, &cur[k], cuts, np, tg + tn)) continue;
                                tn += np;
                                for (int q = k + 1; q < cn; q++) tg[tn++] = cur[q];
                                char t2[64]; ScChord c2;
                                float cc = decode_chord(tg, tn, t2, sizeof t2);
                                if (cc < bestc && parse_decoded(t2, &c2)) { bestc = cc; memcpy(bestg, tg, sizeof(Glyph) * tn); bestn = tn; snprintf(bestt, sizeof bestt, "%s", t2); }
                            }
                    }
                    if (!bestn) break;
                    if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 1) fprintf(stderr, "    split word at %d,%d -> '%s' cost %.1f\n", g[i].x0, g[i].y0, bestt, bestc);
                    cost = bestc; snprintf(text, sizeof text, "%s", bestt);
                    memcpy(cur, bestg, sizeof(Glyph) * bestn); cn = bestn;
                    if (cost < mc && !over_diag) break;
                }
            }
            if (g_only_diag && cost < mc && len >= 3) slash_sharp(b, labels, &g[i], len, text, sizeof text);
            if (cost < mc && parse_decoded(text, &ch)) {
                OcrWord *w = &out[nw++];
                w->x0 = g[i].x0; w->x1 = g[j - 1].x1; w->y0 = g[i].y0; w->y1 = g[i].y1;
                for (int k = i; k < j; k++) { if (g[k].y0 < w->y0) w->y0 = g[k].y0; if (g[k].y1 > w->y1) w->y1 = g[k].y1; }
                snprintf(w->text, sizeof w->text, "%s", text);
                w->chord = ch;
                if (getenv("SC_DEBUG")) {
                    fprintf(stderr, "  chord word '%s' cost %.1f at %d,%d", text, cost, w->x0, w->y0);
                    if (atoi(getenv("SC_DEBUG")) > 2) for (int k = i; k < j; k++) fprintf(stderr, " [%d,%d %dx%d]", g[k].x0, g[k].y0, g[k].x1 - g[k].x0 + 1, g[k].y1 - g[k].y0 + 1);
                    fprintf(stderr, "\n");
                }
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
    int y0 = (int)(st->y[0] - 16.0 * d), y1 = (int)(st->y[0] - 0.4 * d);   /* names over tall diagrams sit high */
    if (y0 < y_limit) y0 = y_limit;
    if (y0 < 0) y0 = 0;
    /* chord diagrams: square-ish grids with several full-height strings and full-width frets */
    g_ndiag = 0;
    for (int k = 0; k < nc && g_ndiag < 64; k++) {
        const Comp *q = &c[k];
        int w = q->x1 - q->x0 + 1, h = q->y1 - q->y0 + 1;
        if (q->y0 < y0 || q->y1 > y1 + 2 * d || q->x0 < st->x0 - d || q->x1 > st->x1 + 2 * d) continue;
        if (w < 1.4 * d || w > 7 * d || h < 1.4 * d || h > 7 * d) continue;
        int vcols = 0, hrows = 0;
        for (int x = q->x0; x <= q->x1; x++) {
            int n2 = 0; for (int y = q->y0; y <= q->y1; y++) n2 += BIN(nb, x, y) && labels[(size_t)y * nb->w + x] == q->id;
            if (n2 >= 0.8 * h) { vcols++; while (x + 1 <= q->x1) { int m2 = 0; for (int y = q->y0; y <= q->y1; y++) m2 += BIN(nb, x + 1, y) && labels[(size_t)y * nb->w + x + 1] == q->id; if (m2 < 0.8 * h) break; x++; } }
        }
        for (int y = q->y0; y <= q->y1; y++) {
            int n2 = 0; for (int x = q->x0; x <= q->x1; x++) n2 += BIN(nb, x, y) && labels[(size_t)y * nb->w + x] == q->id;
            if (n2 >= 0.8 * w) { hrows++; while (y + 1 <= q->y1) { int m2 = 0; for (int x = q->x0; x <= q->x1; x++) m2 += BIN(nb, x, y + 1) && labels[(size_t)(y + 1) * nb->w + x] == q->id; if (m2 < 0.8 * w) break; y++; } }
        }
        if (vcols >= (g_only_diag ? 6 : 4) && hrows >= 3) {
            g_diag[g_ndiag].x0 = q->x0; g_diag[g_ndiag].x1 = q->x1; g_diag[g_ndiag].y0 = q->y0; g_diag[g_ndiag].y1 = q->y1; g_ndiag++;
            if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 1) fprintf(stderr, "  chord diagram at %d,%d %dx%d\n", q->x0, q->y0, w, h);
        }
    }
    Glyph *g = malloc(sizeof(Glyph) * 512);
    char *skip = NULL;
    if (g_only_diag && g_ndiag && (skip = calloc(nc + 1, 1)) != NULL) {
        /* small print: the letters end where the open/muted marks begin, so the marks go by the size
           of the grid itself (six strings), before any glyph is put together */
        for (int k = 0; k < nc; k++) {
            int in = 0;
            for (int q = 0; q < g_ndiag; q++) {
                const DiagRect *r = &g_diag[q];
                double sp = (r->x1 - r->x0) / 5.0;
                if (c[k].x1 < r->x0 - 2.5 * sp || c[k].x0 > r->x1 + 2.5 * sp || c[k].y1 > r->y1) continue;
                if (c[k].y0 >= r->y0 - 3.4 * sp && c[k].y1 <= r->y0 + 0.3 * sp && c[k].y0 < r->y0 - 0.85 * sp) in = 1;
            }
            skip[k] = !in;
        }
    }
    int n = collect_glyphs(c, nc, st->x0 - (int)d, y0, st->x1 + (int)(2 * d), y1, 0, (int)(3.5 * d), g, 512, skip);
    /* the marks of a diagram (the grid, open/muted-string circles and crosses above it) are not
       letters; a letter touching them is cut off above them */
    if (!skip) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            int drop = 0;
            for (int k = 0; k < g_ndiag && !drop; k++) {
                const DiagRect *r = &g_diag[k];
                int zone = r->y0 - (int)(0.75 * d);
                if (g[i].x1 < r->x0 - 2 || g[i].x0 > r->x1 + 2 || g[i].y1 < zone) continue;
                if (g[i].y0 >= zone - 2) drop = 1;   /* below the name: a diagram mark */
                else {
                    /* reaching down into the marks: keep the part above them, and drop the
                       pieces (marks merged in as "dots") that lie wholly below */
                    g[i].y1 = zone - 1;
                    int bx0 = 1 << 30, bx1 = -1, by0 = 1 << 30, by1 = -1, keep[4], nk = 0;
                    for (int q = 0; q < g[i].nid; q++) {
                        /* a piece that starts just above the marks is a mark itself */
                        int top = 1 << 30;
                        for (int y = g[i].y0; y <= g[i].y1 && top == 1 << 30; y++)
                            for (int x = g[i].x0; x <= g[i].x1; x++)
                                if (BIN(nb, x, y) && labels[(size_t)y * nb->w + x] == g[i].ids[q]) { top = y; break; }
                        if (top >= zone - 0.45 * d) continue;
                        int any = 0;
                        for (int y = g[i].y0; y <= g[i].y1; y++)
                            for (int x = g[i].x0; x <= g[i].x1; x++)
                                if (BIN(nb, x, y) && labels[(size_t)y * nb->w + x] == g[i].ids[q]) {
                                    any = 1;
                                    if (x < bx0) bx0 = x; if (x > bx1) bx1 = x; if (y < by0) by0 = y; if (y > by1) by1 = y;
                                }
                        if (any) keep[nk++] = g[i].ids[q];
                    }
                    if (nk == 0) drop = 1;
                    else { for (int q = 0; q < nk; q++) g[i].ids[q] = keep[q]; g[i].nid = nk; g[i].x0 = bx0; g[i].x1 = bx1; g[i].y0 = by0; g[i].y1 = by1; }
                }
            }
            if (!drop) g[m++] = g[i];
        }
        n = m;
    }
    /* keep the lowest text line above the staff: chord names sit right above it, a title further up */
    if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 2) for (int i = 0; i < n; i++) fprintf(stderr, "   chord glyph %d,%d %dx%d\n", g[i].x0, g[i].y0, g[i].x1 - g[i].x0 + 1, g[i].y1 - g[i].y0 + 1);
    int nw = words_to_chords(nb, labels, g, n, out, max, CHORD_MAXCOST);
    free(g); free(skip);
    g_ndiag = 0;
    return nw;
}

int ocr_chord_symbols_tab(const Bin *b, const Comp *c, int nc, const int *labels, const Staff *st, int y_limit, OcrWord *out, int max) {
    g_only_diag = 1;
    int n = ocr_chord_symbols(b, c, nc, labels, st, y_limit, out, max);
    g_only_diag = 0;
    return n;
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
    int tick = s->src == SRC_CHORDSHEET ? s->end_tick : 0, found = 0;   /* a later page goes on where the last one ended */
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

/* ------------------------------------------------------------------ road-map texts */

static const char *ROAD_WORDS[] = {"D.C.", "D.S.", "al", "Fine", "Coda", "To", "to", "Da", "Capo", "Dal", "Segno", "fine", NULL};

/* best vocabulary word for n classified glyphs; cost in *cost */
static const char *decode_road_word(Glyph *g, int n, int hmax, float *cost_out) {
    float best = 1e9f; const char *bw = NULL;
    for (int v = 0; ROAD_WORDS[v]; v++) {
        if ((int)strlen(ROAD_WORDS[v]) != n) continue;
        float cost = 0, worst = 0;
        for (int k = 0; k < n; k++) {
            int cp = ROAD_WORDS[v][k];
            float d = dist_of(&g[k], cp);
            if (cp == '.') {   /* a full stop: just a small dot near the baseline */
                int w = g[k].x1 - g[k].x0 + 1, h = g[k].y1 - g[k].y0 + 1;
                d = (w < hmax / 3 && h < hmax / 3) ? 5 : 80;
            }
            cost += d; if (d > worst) worst = d;
        }
        cost /= n;
        if (worst > 70) cost += 30;
        if (cost < best) { best = cost; bw = ROAD_WORDS[v]; }
    }
    *cost_out = best;
    return bw;
}

/* words like "D.S. al Coda" or "Fine" in a rectangle; kind RM_* and al for D.C./D.S. */
int ocr_road_texts(const Bin *b, const Comp *c, int nc, const int *labels, int x0, int y0, int x1, int y1, int maxh, RoadText *out, int max) {
    if (!ocr_init()) return 0;
    Glyph *g = malloc(sizeof(Glyph) * 1024);
    int n = collect_glyphs(c, nc, x0, y0, x1, y1, 0, maxh, g, 1024, NULL);
    /* text lines from the letters; full stops and other tiny marks then join the line of the
       letter right beside them */
    int *line = malloc(sizeof(int) * (n + 1)), nl = 0;
    double ly[128]; int lh[128];
    int medh = 0;
    {
        int *hs = malloc(sizeof(int) * (n + 1));
        for (int i = 0; i < n; i++) hs[i] = g[i].y1 - g[i].y0 + 1;
        for (int i = 1; i < n; i++) { int v = hs[i], j = i; while (j > 0 && hs[j - 1] > v) { hs[j] = hs[j - 1]; j--; } hs[j] = v; }
        medh = n ? hs[n / 2] : 0;
        free(hs);
    }
    for (int i = 0; i < n; i++) {
        double cy = (g[i].y0 + g[i].y1) / 2.0; int h = g[i].y1 - g[i].y0 + 1;
        line[i] = -1;
        if (h < 0.4 * medh) continue;
        /* same line: close vertically and of a similar size (a title is much bigger) */
        int best = -1; double bd = 1e9;
        for (int l = 0; l < nl; l++) {
            double dy = fabs(ly[l] - cy);
            if (dy < 0.6 * (h > lh[l] ? h : lh[l]) && h < 1.8 * lh[l] && lh[l] < 1.8 * h && dy < bd) { bd = dy; best = l; }
        }
        if (best < 0 && nl < 128) { best = nl++; ly[best] = cy; lh[best] = h; }
        line[i] = best;
        if (best >= 0 && h > lh[best]) { lh[best] = h; ly[best] = cy; }
    }
    for (int i = 0; i < n; i++) {
        if (line[i] >= 0) continue;
        int best = -1, bg = 1 << 30;
        for (int j = 0; j < n; j++) {
            if (line[j] < 0 || j == i) continue;
            int gap = g[i].x0 > g[j].x1 ? g[i].x0 - g[j].x1 : g[j].x0 > g[i].x1 ? g[j].x0 - g[i].x1 : 0;
            int hj = g[j].y1 - g[j].y0 + 1;
            if (gap > 1.2 * hj || g[i].y1 < g[j].y0 - 0.2 * hj || g[i].y0 > g[j].y1 + 0.2 * hj) continue;
            if (gap < bg) { bg = gap; best = line[j]; }
        }
        line[i] = best;
    }
    int nout = 0;
    Glyph *lg = malloc(sizeof(Glyph) * (n + 1));
    for (int l = 0; l < nl && nout < max; l++) {
        int m = 0;
        for (int i = 0; i < n; i++) if (line[i] == l) lg[m++] = g[i];
        if (m < 2) continue;
        /* words by gaps; decode each against the vocabulary */
        char words[16][12]; int wx0[16], wx1[16], wy0[16], wy1[16], nw = 0;
        int i = 0;
        while (i < m && nw < 16) {
            int j = i + 1, hmax = lh[l];
            for (;;) {
                if (j >= m) break;
                int gap = lg[j].x0 - lg[j - 1].x1;
                /* judge the gap against the letters next to it, not the tallest on the line */
                int ha = lg[j - 1].y1 - lg[j - 1].y0 + 1, hb = lg[j].y1 - lg[j].y0 + 1;
                hmax = ha > hb ? ha : hb;
                if (hmax < medh) hmax = medh;
                /* a full stop sits in its own gap: "D.S." stays one word; after "D." the "S" follows closely */
                int tiny = hb < hmax / 3;
                int after_dot = ha < hmax / 3;
                if (gap < hmax * (tiny ? 0.75 : after_dot ? 0.3 : 0.38)) j++; else break;
            }
            float best = 1e9f; const char *bw = NULL;
            for (int k = i; k < j; k++) glyph_classify(b, labels, &lg[k]);
            bw = decode_road_word(lg + i, j - i, hmax, &best);
            /* italic overhangs make uneven gaps and touching letters: try the word together
               with the next one, and with a wide blob cut at its thinnest column */
            int j_next = j;
            if (j < m && lg[j].x0 - lg[j - 1].x1 < hmax * 0.9) {
                j_next = j + 1;
                while (j_next < m && lg[j_next].x0 - lg[j_next - 1].x1 < hmax * 0.38) j_next++;
                for (int k = j; k < j_next; k++) glyph_classify(b, labels, &lg[k]);
            }
            for (int variant = 0; variant < 4 && (!bw || best >= 30); variant++) {
                int jj = (variant & 1) ? j_next : j;
                if ((variant & 1) && jj == j) continue;
                if (!(variant & 2)) {
                    float b2; const char *w2 = decode_road_word(lg + i, jj - i, hmax, &b2);
                    if (w2 && b2 < 30) { bw = w2; best = b2; j = jj; }
                    continue;
                }
                for (int k = i; k < jj && (!bw || best >= 30) && jj - i < 10; k++) {
                    int w = lg[k].x1 - lg[k].x0 + 1, h = lg[k].y1 - lg[k].y0 + 1;
                    if (w < 0.85 * h) continue;
                    int cut = -1, mn = 1 << 30;
                    for (int x = lg[k].x0 + (int)(0.35 * w); x <= lg[k].x0 + (int)(0.75 * w); x++) {
                        int ink = 0; for (int y = lg[k].y0; y <= lg[k].y1; y++) ink += bin_get(b, x, y);
                        if (ink < mn) { mn = ink; cut = x; }
                    }
                    if (cut < 0) continue;
                    Glyph tmp[12]; int tn = 0;
                    for (int q = i; q < jj && tn < 11; q++) {
                        if (q != k) { tmp[tn++] = lg[q]; continue; }
                        tmp[tn] = lg[q]; tmp[tn].x1 = cut; tn++;
                        tmp[tn] = lg[q]; tmp[tn].x0 = cut + 1; tn++;
                    }
                    for (int q = 0; q < tn; q++) glyph_classify(b, labels, &tmp[q]);
                    float b3; const char *w3 = decode_road_word(tmp, tn, hmax, &b3);
                    if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 2) fprintf(stderr, "    split try %d glyphs cut %d -> %s %.1f\n", tn, cut, w3 ? w3 : "-", b3);
                    if (w3 && b3 < 85) {
                        /* the cut pieces of touching letters match poorly; the letters that were
                           not cut must match well for the reading to count */
                        float other = 0; int no = 0, ksplit = k - i;
                        for (int q = 0; q < tn; q++) {
                            if (q == ksplit || q == ksplit + 1) continue;
                            int cp = w3[q];
                            float dq = cp == '.' ? 5 : dist_of(&tmp[q], cp);
                            other += dq; no++;
                        }
                        if (no >= 2 && other / no < 22) { bw = w3; best = 29; j = jj; }
                    }
                }
            }
            int len = j - i;
            if (getenv("SC_DEBUG") && atoi(getenv("SC_DEBUG")) > 1) {
                fprintf(stderr, "   road word of %d glyphs at %d,%d -> %s (%.1f):", len, lg[i].x0, lg[i].y0, bw ? bw : "-", best);
                for (int k = i; k < j; k++) fprintf(stderr, " [%d,%d %dx%d]", lg[k].x0, lg[k].y0, lg[k].x1 - lg[k].x0 + 1, lg[k].y1 - lg[k].y0 + 1);
                fprintf(stderr, "\n");
            }
            if (bw && best < 30) {
                snprintf(words[nw], 12, "%s", bw);
                wx0[nw] = lg[i].x0; wx1[nw] = lg[j - 1].x1;
                wy0[nw] = lg[i].y0; wy1[nw] = lg[i].y1;
                for (int k = i; k < j; k++) { if (lg[k].y0 < wy0[nw]) wy0[nw] = lg[k].y0; if (lg[k].y1 > wy1[nw]) wy1[nw] = lg[k].y1; }
                nw++;
            } else if (nw < 16) {
                words[nw][0] = 0;
                /* a lone capital D, C or S: "D.C." / "D.S." whose full stops were too small to see */
                if (j - i == 1) {
                    glyph_classify(b, labels, &lg[i]);
                    static const int DCS[3] = {'D', 'C', 'S'};
                    float dl; int cp = best_of(&lg[i], DCS, 3, &dl);
                    if (dl < 22) { words[nw][0] = (char)cp; words[nw][1] = 0; }
                }
                wx0[nw] = lg[i].x0; wx1[nw] = lg[j - 1].x1; wy0[nw] = lg[i].y0; wy1[nw] = lg[i].y1; nw++;
            }
            i = j;
        }
        /* phrases */
        for (int w = 0; w < nw && nout < max; w++) {
            const char *a = words[w];
            int kind = -1, al = AL_END, last = w;
            if (!strncmp(a, "D.C", 3) || !strncmp(a, "D.S", 3)) kind = a[2] == 'C' ? RM_DC : RM_DS;
            else if (!strcmp(a, "D") && w + 1 < nw && (!strcmp(words[w + 1], "C") || !strcmp(words[w + 1], "S"))
                     && wx0[w + 1] - wx1[w] < 1.5 * (wy1[w] - wy0[w] + 1)) { kind = words[w + 1][0] == 'C' ? RM_DC : RM_DS; last = w + 1; }
            else if ((!strcmp(a, "Da") || !strcmp(a, "Dal")) && w + 1 < nw && (!strcmp(words[w + 1], "Capo") || !strcmp(words[w + 1], "Segno"))) {
                kind = !strcmp(words[w + 1], "Capo") ? RM_DC : RM_DS; last = w + 1;
            } else if (!strcmp(a, "Fine") || !strcmp(a, "fine")) kind = RM_FINE;
            else if ((!strcmp(a, "To") || !strcmp(a, "to")) && w + 1 < nw && !strcmp(words[w + 1], "Coda")) { kind = RM_TOCODA; last = w + 1; }
            if (kind < 0) continue;
            if ((kind == RM_DC || kind == RM_DS) && last + 2 < nw + 1 && last + 1 < nw && !strcmp(words[last + 1], "al") && last + 2 < nw) {
                if (!strcmp(words[last + 2], "Fine") || !strcmp(words[last + 2], "fine")) { al = AL_FINE; last += 2; }
                else if (!strcmp(words[last + 2], "Coda")) { al = AL_CODA; last += 2; }
            }
            RoadText *r = &out[nout++];
            r->kind = kind; r->al = al;
            r->x0 = wx0[w]; r->x1 = wx1[last]; r->y0 = wy0[w]; r->y1 = wy1[w];
            if (getenv("SC_DEBUG")) fprintf(stderr, "  road text kind %d al %d at %d..%d,%d\n", kind, al, r->x0, r->x1, r->y0);
            w = last;
        }
    }
    free(lg); free(line); free(g);
    return nout;
}
