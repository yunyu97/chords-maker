/* render.c - test-image generators for sctool:
 *   degrade: rotate slightly, blur, add noise and uneven lighting (a phone photo / cheap scan)
 *   render jianpu: numbered notation (简谱) drawn with a TrueType font
 *   render chords: a chord sheet (chord names over placeholder lyrics, bar lines between measures)
 */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC

#include "stb_truetype.h"
#include "../src/score.h"
#include "../src/formats.h"
#include "../src/util.h"
#include "../src/omr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif


/* ---------------------------------------------------------------- degrade */

static unsigned rng = 1;
static double urand(void) { rng = rng * 1103515245u + 12345u; return ((rng >> 8) & 0xFFFFFF) / 16777216.0; }
static double nrand(void) { double u = urand() + 1e-9, v = urand(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }

int degrade_main(int argc, char **argv) {
    (void)argc;
    PageImage pg; char err[256];
    if (image_load_pages(argv[2], &pg, 1, 200, err, sizeof err) != 1) { fprintf(stderr, "cannot read %s\n", argv[2]); return 1; }
    int w = pg.w, h = pg.h;
    unsigned char *in = pg.px;
    rng = (unsigned)atoi(argv[4]) * 2654435761u + 7;
    double ang = (urand() - 0.5) * 3.0 * M_PI / 180.0;  /* up to +-1.5 degrees */
    double ca = cos(ang), sa = sin(ang);
    float *f = malloc(sizeof(float) * w * h), *g = malloc(sizeof(float) * w * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double dx = x - w / 2.0, dy = y - h / 2.0;
            double sx = ca * dx - sa * dy + w / 2.0, sy = sa * dx + ca * dy + h / 2.0;
            int x0 = (int)floor(sx), y0 = (int)floor(sy);
            double fx = sx - x0, fy = sy - y0, v = 255;
            if (x0 >= 0 && y0 >= 0 && x0 + 1 < w && y0 + 1 < h) {
                const unsigned char *p = in + (size_t)y0 * w + x0;
                v = (1 - fx) * (1 - fy) * p[0] + fx * (1 - fy) * p[1] + (1 - fx) * fy * p[w] + fx * fy * p[w + 1];
            }
            f[(size_t)y * w + x] = (float)v;
        }
    /* 3x3 blur */
    for (int y = 1; y < h - 1; y++)
        for (int x = 1; x < w - 1; x++) {
            float s = 0;
            for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) s += f[(size_t)(y + j) * w + x + i] * ((i == 0 && j == 0) ? 4 : (i == 0 || j == 0) ? 2 : 1);
            g[(size_t)y * w + x] = s / 16;
        }
    unsigned char *out = malloc((size_t)w * h);
    double gx = urand() * 40, gy = urand() * 40;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double v = (y > 0 && x > 0 && y < h - 1 && x < w - 1) ? g[(size_t)y * w + x] : 255;
            /* paper tone and uneven light, then contrast loss and noise */
            double light = 1.0 - (gx * x / w + gy * y / h) / 255.0;
            v = 30 + v * 0.80 * light + nrand() * 9;
            out[(size_t)y * w + x] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    size_t L = strlen(argv[3]);
    int ok = (L > 4 && !strcmp(argv[3] + L - 4, ".jpg")) ? stbi_write_jpg(argv[3], w, h, 1, out, 80)
                                                         : stbi_write_png(argv[3], w, h, 1, out, w);
    free(in); free(f); free(g); free(out);
    return !ok;
}

/* ---------------------------------------------------------------- drawing */

typedef struct { int w, h; unsigned char *px; } Canvas;
static stbtt_fontinfo font;
static unsigned char *fontbuf;

static void canvas_init(Canvas *c, int w, int h) { c->w = w; c->h = h; c->px = malloc((size_t)w * h); memset(c->px, 255, (size_t)w * h); }

static void fill_rect(Canvas *c, int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++)
        if (x >= 0 && y >= 0 && x < c->w && y < c->h) c->px[(size_t)y * c->w + x] = 0;
}

static void fill_circle(Canvas *c, double cx, double cy, double r) {
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            double d = sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
            if (d <= r && x >= 0 && y >= 0 && x < c->w && y < c->h) c->px[(size_t)y * c->w + x] = 0;
        }
}

static void arc(Canvas *c, double x0, double x1, double y, double hgt, double th) {
    for (int i = 0; i <= 200; i++) {
        double t = i / 200.0, x = x0 + (x1 - x0) * t, yy = y - hgt * 4 * t * (1 - t);
        fill_circle(c, x, yy, th);
    }
}

/* draws UTF-8 text with the baseline at y; returns the advance */
static double draw_text(Canvas *c, double x, double y, double px, const char *s) {
    float scale = stbtt_ScaleForPixelHeight(&font, (float)px);
    double pen = x;
    while (*s) {
        int cp = (unsigned char)*s++;
        if (cp >= 0xC0) { int n = cp >= 0xE0 ? 2 : 1; cp &= n == 2 ? 0x0F : 0x1F; while (n-- && *s) cp = (cp << 6) | (*s++ & 0x3F); }
        int adv, lsb; stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
        int x0, y0, x1, y1;
        stbtt_GetCodepointBitmapBox(&font, cp, scale, scale, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0) {
            unsigned char *bm = calloc((size_t)gw * gh, 1);
            stbtt_MakeCodepointBitmap(&font, bm, gw, gh, gw, scale, scale, cp);
            for (int j = 0; j < gh; j++) for (int i = 0; i < gw; i++) {
                int X = (int)pen + x0 + i, Y = (int)y + y0 + j;
                if (X < 0 || Y < 0 || X >= c->w || Y >= c->h) continue;
                int v = 255 - bm[(size_t)j * gw + i];
                if (v < c->px[(size_t)Y * c->w + X]) c->px[(size_t)Y * c->w + X] = (unsigned char)v;
            }
            free(bm);
        }
        pen += adv * scale;
    }
    return pen - x;
}

static double text_width(double px, const char *s) {
    float scale = stbtt_ScaleForPixelHeight(&font, (float)px);
    double w = 0;
    for (; *s; s++) { int adv, lsb; stbtt_GetCodepointHMetrics(&font, (unsigned char)*s, &adv, &lsb); w += adv * scale; }
    return w;
}

/* ---------------------------------------------------------------- jianpu */

static int jianpu_base(int tonic_pc) { return 60 + tonic_pc - (tonic_pc > 7 ? 12 : 0); }

static void render_jianpu(const Score *s, Canvas *c) {
    int tonic = fifths_to_major_tonic(s->key_fifths);
    int base = jianpu_base(tonic);
    double px = 46;                 /* digit font size */
    double beatw = 3.4 * px * 0.6;  /* width per beat */
    int beat = TPQ * 4 / s->ts_den;
    if (s->ts_den == 8) beat = TPQ / 2 * 1;
    double margin = 120, lineh = px * 4.2;
    double x = margin, y = 300;
    draw_text(c, c->w / 2 - text_width(px * 0.9, s->title) / 2, 120, px * 0.9, s->title);
    char hdr[64];
    sprintf(hdr, "1=%s  %d/%d", pc_name(tonic, s->key_fifths < 0), s->ts_num, s->ts_den);
    draw_text(c, margin, 200, px * 0.7, hdr);
    int mi = 0;
    double ulines_y = 0;
    double volta_x0 = -1, volta_y = 0; int volta_n = 0;   /* an ending bracket being drawn */
    for (int m = 0; m < s->nmeasures; m++) {
        int a = s->mstart[m], b = m + 1 < s->nmeasures ? s->mstart[m + 1] : s->end_tick;
        double mw = (b - a) / (double)beat * beatw + px * 1.0;
        int volta, jump, al, mf = score_measure_flags(s, m, &volta, &jump, &al);
        if (mf & MF_REPEAT_START) mw += px * 0.5;
        if (x + mw > c->w - margin && x > margin) {
            if (volta_x0 >= 0) {   /* the bracket goes on in the next row */
                fill_rect(c, (int)volta_x0, (int)volta_y, (int)(x - px * 0.4), (int)(volta_y + 3));
                volta_x0 = margin;
            }
            x = margin; y += lineh;
            if (volta_x0 >= 0) volta_y = y - px * 1.5;
        }
        /* repeat start: a thick and a thin bar line, then two dots */
        if (mf & MF_REPEAT_START) {
            double bx = x - px * 0.3;
            fill_rect(c, (int)bx, (int)(y - px * 0.95), (int)(bx + 6), (int)(y + px * 0.35));
            fill_rect(c, (int)(bx + 11), (int)(y - px * 0.95), (int)(bx + 13), (int)(y + px * 0.35));
            fill_circle(c, bx + 21, y - px * 0.55, px * 0.07); fill_circle(c, bx + 21, y - px * 0.1, px * 0.07);
            x += px * 0.5;
        }
        /* an ending: a bracket over the row with its number */
        if (mf & MF_VOLTA_START) {
            volta_x0 = x - px * 0.3; volta_y = y - px * 1.5; volta_n = volta;
            fill_rect(c, (int)volta_x0, (int)volta_y, (int)(volta_x0 + 3), (int)(volta_y + px * 0.6));
            char num[16] = ""; for (int v = 0; v < 4; v++) if (volta_n & (1 << v)) sprintf(num + strlen(num), "%s%d.", num[0] ? "," : "", v + 1);
            draw_text(c, volta_x0 + px * 0.2, volta_y + px * 0.5, px * 0.4, num);
        }
        double dw = px * 0.55;   /* digit width approx */
        /* previous underline segments to join within a beat */
        double prev_ul_x1[3] = {-1, -1, -1}; int prev_beat_ix = -1;
        for (; mi < s->nnotes && s->notes[mi].start < b; mi++) {
            const Note *n = &s->notes[mi];
            double nx = x + (n->start - a) / (double)beat * beatw + px * 0.3;
            char dg[4] = "0";
            int oct = 0, acc = 0;
            if (n->npitch) {
                int rel = n->pitch[0] - base;
                int o = (int)floor(rel / 12.0);
                int sem = rel - 12 * o;
                static const int deg[12] = {1, 1, 2, 3, 3, 4, 4, 5, 5, 6, 7, 7};
                static const int ac[12] = {0, 1, 0, -1, 0, 0, 1, 0, 1, 0, -1, 0};
                dg[0] = (char)('0' + deg[sem]); acc = ac[sem]; oct = o;
            }
            if (acc) draw_text(c, nx - px * 0.42, y - px * 0.35, px * 0.55, acc > 0 ? "#" : "b");
            draw_text(c, nx, y, px, dg);
            /* underlines for notes shorter than a beat */
            int d = n->dur, base_d = d;
            int dotted = 0;
            { int b3 = d * 2 / 3; if (d * 2 % 3 == 0 && (b3 == 1920 || b3 == 960 || b3 == 480 || b3 == 240 || b3 == 120 || b3 == 60)) { dotted = 1; base_d = b3; } }
            int lines = 0; for (int q = beat; q > base_d && lines < 3; q /= 2) lines++;
            int bix = (n->start - a) / beat;
            if (bix != prev_beat_ix) { prev_ul_x1[0] = prev_ul_x1[1] = prev_ul_x1[2] = -1; prev_beat_ix = bix; }
            for (int k = 0; k < lines; k++) {
                double uy = y + px * 0.18 + k * px * 0.16;
                double ux0 = nx - 2, ux1 = nx + dw + 2;
                if (prev_ul_x1[k] > 0 && nx - prev_ul_x1[k] < beatw) ux0 = prev_ul_x1[k];
                fill_rect(c, (int)ux0, (int)uy, (int)ux1, (int)(uy + px * 0.05));
                prev_ul_x1[k] = ux1;
            }
            for (int k = lines; k < 3; k++) prev_ul_x1[k] = -1;
            ulines_y = y + px * 0.18 + lines * px * 0.16;
            /* octave dots */
            for (int k = 0; k < oct; k++) fill_circle(c, nx + dw / 2, y - px * 0.85 - k * px * 0.2, px * 0.07);
            for (int k = 0; k < -oct; k++) fill_circle(c, nx + dw / 2, ulines_y + px * 0.12 + k * px * 0.2, px * 0.07);
            /* augmentation dot or dashes for long notes */
            if (dotted && base_d < beat) fill_circle(c, nx + dw + px * 0.22, y - px * 0.33, px * 0.07);
            else if (d > beat) {
                int extra = d / beat - 1;
                for (int k = 1; k <= extra; k++) {
                    double dx = nx + k * beatw;
                    fill_rect(c, (int)dx, (int)(y - px * 0.38), (int)(dx + dw * 0.9), (int)(y - px * 0.32));
                }
                if (d % beat) {   /* a dotted note: the dot right after the digit when there are no dashes */
                    double dx = extra ? nx + (extra + 1) * beatw - px * 0.2 : nx + dw + px * 0.22;
                    fill_circle(c, dx, y - px * 0.33, px * 0.07);
                }
            } else if (dotted) fill_circle(c, nx + dw + px * 0.22, y - px * 0.33, px * 0.07);
            if (n->tie_next && mi + 1 < s->nnotes) {
                const Note *n2 = &s->notes[mi + 1];
                double x2 = x + (n2->start - a) / (double)beat * beatw + px * 0.3;
                if (n2->start >= b) x2 = nx + beatw;
                arc(c, nx + dw * 0.5, x2 + dw * 0.5, y - px * 0.95, px * 0.3, 1.2);
            }
        }
        x += mw;
        if (mf & MF_REPEAT_START) x -= px * 0.5;
        double bx = x - px * 0.45;
        fill_rect(c, (int)bx, (int)(y - px * 0.95), (int)(bx + 2), (int)(y + px * 0.35));
        if (mf & MF_REPEAT_END) {   /* two dots, a thin and a thick bar line */
            fill_circle(c, bx - 10, y - px * 0.55, px * 0.07); fill_circle(c, bx - 10, y - px * 0.1, px * 0.07);
            fill_rect(c, (int)(bx + 6), (int)(y - px * 0.95), (int)(bx + 12), (int)(y + px * 0.35));
        } else if (m == s->nmeasures - 1) fill_rect(c, (int)(bx + 7), (int)(y - px * 0.95), (int)(bx + 13), (int)(y + px * 0.35));
        if ((mf & MF_VOLTA_END) && volta_x0 >= 0) {
            fill_rect(c, (int)volta_x0, (int)volta_y, (int)(bx - 4), (int)(volta_y + 3));
            if (mf & MF_REPEAT_END) fill_rect(c, (int)(bx - 7), (int)volta_y, (int)(bx - 4), (int)(volta_y + px * 0.6));
            volta_x0 = -1;
        }
        /* words, right-aligned to the bar line above the row */
        const char *word = NULL; char wb[32];
        if (mf & MF_JUMP) {
            static const char *AL[] = {"", " al Fine", " al Coda"};
            snprintf(wb, sizeof wb, "%s%s", jump == RM_DC ? "D.C." : "D.S.", AL[al >= 0 && al <= 2 ? al : 0]); word = wb;
        } else if (mf & MF_FINE) word = "Fine";
        else if (mf & MF_TOCODA) word = "To Coda";
        if (word) draw_text(c, bx - text_width(px * 0.62, word) - 4, y - px * 1.5, px * 0.62, word);
    }
}

/* ---------------------------------------------------------------- chord sheet */

static void render_chords(const Score *s, Canvas *c) {
    double px = 44, margin = 120, y = 320, lineh = px * 3.2;
    draw_text(c, c->w / 2 - text_width(px, s->title) / 2, 140, px, s->title);
    int ml = score_measure_len(s);
    double mw = (c->w - 2 * margin) / 4.0;
    int ci = 0;
    for (int m = 0; m < s->nmeasures; m++) {
        int col = m % 4;
        if (m && col == 0) y += lineh;
        double x = margin + col * mw;
        int a = s->mstart[m], b = m + 1 < s->nmeasures ? s->mstart[m + 1] : s->end_tick;
        int len = b - a > 0 ? b - a : ml;
        fill_rect(c, (int)x, (int)(y - px * 1.1), (int)x + 2, (int)(y + px * 0.4));
        while (ci < s->nchords && s->chords[ci].start < b) {
            if (s->chords[ci].start >= a) {
                char nm[32]; chord_name(&s->chords[ci].chord, nm, key_prefers_flats(s));
                double cx = x + px * 0.4 + (s->chords[ci].start - a) / (double)len * (mw - px * 0.6);
                draw_text(c, cx, y, px, nm);
            }
            ci++;
        }
        draw_text(c, x + px * 0.4, y + px * 1.2, px * 0.6, (m % 2) ? "la la la" : "la di da");
        if (m == s->nmeasures - 1 || col == 3) fill_rect(c, (int)(x + mw), (int)(y - px * 1.1), (int)(x + mw) + 2, (int)(y + px * 0.4));
    }
}

int render_main(int argc, char **argv) {
    (void)argc;
    Score s;
    if (!abc_read_file(argv[3], &s)) { fprintf(stderr, "bad abc\n"); return 1; }
    size_t n;
    fontbuf = sc_read_file(argv[5], &n);
    if (!fontbuf || !stbtt_InitFont(&font, fontbuf, stbtt_GetFontOffsetForIndex(fontbuf, 0))) { fprintf(stderr, "bad font\n"); return 1; }
    Canvas c; canvas_init(&c, 2480, 3508);
    if (!strcmp(argv[2], "jianpu")) render_jianpu(&s, &c);
    else render_chords(&s, &c);
    int ok = stbi_write_png(argv[4], c.w, c.h, 1, c.px, c.w);
    free(c.px); free(fontbuf);
    return !ok;
}

#include "../src/ocr.h"
/* render digits with a font at a few sizes and report how the OCR classifies them */
int ocrtest_main(int argc, char **argv) {
    (void)argc;
    size_t n;
    fontbuf = sc_read_file(argv[2], &n);
    if (!fontbuf || !stbtt_InitFont(&font, fontbuf, stbtt_GetFontOffsetForIndex(fontbuf, 0))) return 1;
    const char *chars = "0123456789";
    static const int D[] = {'0','1','2','3','4','5','6','7','8','9'};
    for (int px = 20; px <= 48; px += 14)
        for (const char *p = chars; *p; p++) {
            float sc = stbtt_ScaleForPixelHeight(&font, (float)px);
            int w, h, xo, yo;
            unsigned char *bm = stbtt_GetCodepointBitmap(&font, sc, sc, *p, &w, &h, &xo, &yo);
            int x0 = w, y0 = h, x1 = -1, y1 = -1;
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (bm[y * w + x] >= 128) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
            int gw = x1 - x0 + 1, gh = y1 - y0 + 1;
            unsigned char *g = calloc((size_t)gw * gh, 1);
            for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) g[y * gw + x] = bm[(y + y0) * w + x + x0] >= 128;
            float d; int c = ocr_classify_bitmap(g, gw, gh, D, 10, &d);
            if (getenv("SC_DEBUG") && *p == '1' && px == 48) for (int y = 0; y < gh; y++) { for (int x = 0; x < gw; x++) putchar(g[y * gw + x] ? '#' : '.'); putchar('\n'); }
            printf("%dpx '%c' -> '%c' %.1f\n", px, *p, c, d);
            free(g); stbtt_FreeBitmap(bm, NULL);
        }
    return 0;
}
