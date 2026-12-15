/* sheet.c - the suggested chords written on the page images (lead-sheet style). */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC   /* raylib carries its own copy */
#include "stb_truetype.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "stb_image_write.h"
#include "sheet.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

int sheet_chord_labels(const Score *s, const Suggestion *g, SheetLabel *out, int max) {
    int n = 0, fl = key_prefers_flats(s);
    char prev[24] = "";
    int prev_line = -1; float prev_end = -1e9f;
    for (int i = 0; i < g->nslots && n < max; i++) {
        const ChordSlot *sl = &g->slots[i];
        if (sl->sounding.root < 0) { prev[0] = 0; continue; }
        char nm[24];
        chord_name(g->capo ? &sl->shape : &sl->sounding, nm, g->capo ? 0 : fl);
        float x;
        int li = score_playline_at(s, sl->start, &x);
        if (li < 0) continue;
        const PlayLine *L = &s->plines[li];
        if (!strcmp(nm, prev) && li == prev_line) continue;   /* the same chord goes on */
        SheetLabel *lb = &out[n];
        lb->page = L->page;
        if (s->src == SRC_JIANPU) { lb->size = L->d * 0.95f; lb->y = L->y0 + 0.45f * L->d; }      /* d: digit height */
        else { lb->size = L->d * 2.0f; lb->y = L->y0 - 0.3f * L->d; }                              /* d: staff space */
        if (lb->y - lb->size < 0) lb->y = lb->size;
        float w = lb->size * 0.62f * (float)strlen(nm);
        lb->x = x - lb->size * 0.25f;
        if (li == prev_line && lb->x < prev_end + lb->size * 0.3f) lb->x = prev_end + lb->size * 0.3f;   /* no overlap */
        snprintf(lb->name, sizeof lb->name, "%s", nm);
        lb->slot = i;
        prev_end = lb->x + w; prev_line = li;
        snprintf(prev, sizeof prev, "%s", nm);
        n++;
    }
    return n;
}


int sheet_chords_used(const Suggestion *g, ScChord *shape, int *voicing, int max) {
    int n = 0;
    for (int i = 0; i < g->nslots && n < max; i++) {
        if (g->slots[i].shape.root < 0) continue;
        int dup = 0;
        for (int j = 0; j < n; j++) if (shape[j].root == g->slots[i].shape.root && shape[j].quality == g->slots[i].shape.quality) dup = 1;
        if (!dup) { voicing[n] = g->slots[i].voicing; shape[n++] = g->slots[i].shape; }
    }
    return n;
}

/* ---- tiny RGB painter for the chord chart ---- */
typedef struct { unsigned char *px; int w, h; } Canvas;

static void put(Canvas *c, int x, int y, const unsigned char col[3], float a) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0) return;
    if (a > 1) a = 1;
    unsigned char *q = c->px + ((size_t)y * c->w + x) * 3;
    for (int k = 0; k < 3; k++) q[k] = (unsigned char)(q[k] * (1 - a) + col[k] * a);
}
static void rect(Canvas *c, float x0, float y0, float x1, float y1, const unsigned char col[3]) {
    for (int y = (int)floorf(y0); y < (int)ceilf(y1); y++)
        for (int x = (int)floorf(x0); x < (int)ceilf(x1); x++) put(c, x, y, col, 1);
}
static void disc(Canvas *c, float cx, float cy, float r, const unsigned char col[3], int ring) {
    for (int y = (int)(cy - r - 2); y <= (int)(cy + r + 2); y++)
        for (int x = (int)(cx - r - 2); x <= (int)(cx + r + 2); x++) {
            float dd = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            float a = ring ? 1.0f - fabsf(dd - r) / (r * 0.18f + 0.8f) : r + 0.5f - dd;
            put(c, x, y, col, a);
        }
}
static float text_width(stbtt_fontinfo *f, const char *t, float size) {
    float sc = stbtt_ScaleForPixelHeight(f, size), w = 0;
    for (const char *p = t; *p; p++) { int adv, lsb; stbtt_GetCodepointHMetrics(f, *p, &adv, &lsb); w += adv * sc; }
    return w;
}
/* text with its top-left at (x, y) */
static void text_at(Canvas *c, stbtt_fontinfo *f, const char *t, float x, float y, float size, const unsigned char col[3]) {
    float sc = stbtt_ScaleForPixelHeight(f, size);
    int asc, desc, gap; stbtt_GetFontVMetrics(f, &asc, &desc, &gap);
    int base = (int)(y + asc * sc);
    float pen = x;
    for (const char *p = t; *p; p++) {
        int adv, lsb, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(f, *p, &adv, &lsb);
        stbtt_GetCodepointBitmapBox(f, *p, sc, sc, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0) {
            unsigned char *bm = calloc((size_t)gw * gh, 1);
            stbtt_MakeCodepointBitmap(f, bm, gw, gh, gw, sc, sc, *p);
            for (int yy = 0; yy < gh; yy++) for (int xx = 0; xx < gw; xx++) put(c, (int)pen + x0 + xx, base + y0 + yy, col, bm[yy * gw + xx] / 255.0f);
            free(bm);
        }
        pen += adv * sc;
    }
}

/* one chord diagram, w wide (1.35 w tall), top-left at (x, y) */
static void diagram(Canvas *c, stbtt_fontinfo *f, const Voicing *v, const char *name, float x, float y, float w) {
    static const unsigned char INK[3] = {40, 34, 28}, RED[3] = {133, 0, 27}, WHITE[3] = {255, 255, 255};
    float h = w * 1.35f, gx = x + w * 0.2f, gw = w * 0.66f, gy = y + w * 0.42f, gh = h - w * 0.5f;
    float ts = w * 0.22f;
    text_at(c, f, name, x + (w - text_width(f, name, ts)) / 2, y, ts, INK);
    if (!v) return;
    float sx = gw / 5.0f, fy = gh / 4.0f, lw = w * 0.012f + 1;
    for (int s2 = 0; s2 < 6; s2++) rect(c, gx + s2 * sx - lw / 2, gy, gx + s2 * sx + lw / 2, gy + gh, INK);
    for (int fr = 0; fr <= 4; fr++) {
        float t = (fr == 0 && v->base_fret == 1) ? lw * 3.5f : lw;
        rect(c, gx - lw / 2, gy + fr * fy - (fr == 0 ? t - lw : 0) - lw / 2, gx + gw + lw / 2, gy + fr * fy + lw / 2, INK);
    }
    if (v->base_fret > 1) { char b[8]; snprintf(b, sizeof b, "%dfr", v->base_fret); text_at(c, f, b, x, gy + fy * 0.1f, ts * 0.6f, INK); }
    if (v->barre) {
        int lo = 6, hi = -1;
        for (int s2 = 0; s2 < 6; s2++) if (v->frets[s2] == v->barre && v->fingers[s2] == 1) { if (s2 < lo) lo = s2; if (s2 > hi) hi = s2; }
        if (hi > lo) {
            float cy = gy + (v->barre - 0.5f) * fy, r = sx * 0.3f;
            rect(c, gx + lo * sx, cy - r, gx + hi * sx, cy + r, RED);
            disc(c, gx + lo * sx, cy, r, RED, 0); disc(c, gx + hi * sx, cy, r, RED, 0);
        }
    }
    for (int s2 = 0; s2 < 6; s2++) {
        float cx = gx + s2 * sx, my = gy - w * 0.1f, r = sx * 0.22f;
        if (v->frets[s2] < 0) {   /* muted: a small cross */
            for (float t = -r; t <= r; t += 0.5f) { put(c, (int)(cx + t), (int)(my + t), INK, 1); put(c, (int)(cx + t), (int)(my - t), INK, 1); put(c, (int)(cx + t) + 1, (int)(my + t), INK, 0.6f); put(c, (int)(cx + t) + 1, (int)(my - t), INK, 0.6f); }
        } else if (v->frets[s2] == 0) disc(c, cx, my, r, INK, 1);
        else {
            float cy = gy + (v->frets[s2] - 0.5f) * fy;
            disc(c, cx, cy, sx * 0.34f, RED, 0);
            if (v->fingers[s2]) { char fg[4]; snprintf(fg, sizeof fg, "%d", v->fingers[s2]); float fs = sx * 0.5f; text_at(c, f, fg, cx - text_width(f, fg, fs) / 2, cy - fs * 0.55f, fs, WHITE); }
        }
    }
}

static void png_out(void *ctx, void *data, int size) { fwrite(data, 1, (size_t)size, (FILE *)ctx); }

int sheet_png_write(const Score *s, const Suggestion *g, const GuitarDB *db, const char *path) {
    char fp[1024];
    if (!sc_find_data("fonts/DejaVuSans-Bold.ttf", fp, sizeof fp)) return 0;
    size_t flen; unsigned char *ttf = sc_read_file(fp, &flen);
    if (!ttf) return 0;
    stbtt_fontinfo font;
    if (!stbtt_InitFont(&font, ttf, stbtt_GetFontOffsetForIndex(ttf, 0))) { free(ttf); return 0; }
    int maxl = g->nslots + 1;
    SheetLabel *lb = malloc(sizeof(SheetLabel) * maxl);
    int nl = sheet_chord_labels(s, g, lb, maxl), written = 0;
    for (int p = 0; p < s->npages; p++) {
        int W = s->page_w[p], H0 = s->page_h[p];
        /* the chord chart: a band of diagrams above the first page */
        ScChord used[32]; int vi[32], nu = 0, band = 0, perrow = 1;
        float dw = 0;
        if (p == 0 && db) {
            nu = sheet_chords_used(g, used, vi, 32);
            dw = W / 11.0f; if (dw > 260) dw = 260;
            perrow = (int)((W - dw * 0.6f) / (dw * 1.15f)); if (perrow < 1) perrow = 1;
            int rows = nu ? (nu + perrow - 1) / perrow : 0;
            if (nu) band = (int)(dw * 0.75f + rows * dw * 1.5f);
        }
        int H = H0 + band;
        unsigned char *rgb = malloc((size_t)W * H * 3);
        memset(rgb, 255, (size_t)W * band * 3);
        for (size_t i = 0; i < (size_t)W * H0; i++) rgb[((size_t)W * band + i) * 3] = rgb[((size_t)W * band + i) * 3 + 1] = rgb[((size_t)W * band + i) * 3 + 2] = s->page_pix[p][i];
        if (band) {
            Canvas cv = {rgb, W, H};
            static const unsigned char INK[3] = {40, 34, 28}, RED[3] = {133, 0, 27};
            char head[96];
            if (g->capo) snprintf(head, sizeof head, "Chords (capo on fret %d: play these shapes)", g->capo);
            else snprintf(head, sizeof head, "Chords");
            text_at(&cv, &font, head, dw * 0.3f, dw * 0.12f, dw * 0.24f, g->capo ? RED : INK);
            for (int k = 0; k < nu; k++) {
                char nm[24]; chord_name(&used[k], nm, g->capo ? 0 : key_prefers_flats(s));
                float x = dw * 0.3f + (k % perrow) * dw * 1.15f, y = dw * 0.6f + (k / perrow) * dw * 1.5f;
                diagram(&cv, &font, guitar_voicing(db, used[k].root, used[k].quality, vi[k]), nm, x, y, dw);
            }
            rect(&cv, dw * 0.3f, band - 3, W - dw * 0.3f, band - 1, INK);
        }
        for (int k = 0; k < nl; k++) {
            if (lb[k].page != p) continue;
            float sc = stbtt_ScaleForPixelHeight(&font, lb[k].size);
            int asc, desc, gap; stbtt_GetFontVMetrics(&font, &asc, &desc, &gap);
            int base = (int)lb[k].y + band - (int)(-desc * sc);
            /* text width, for the backing */
            float pen = 0;
            for (const char *c = lb[k].name; *c; c++) { int adv, lsb; stbtt_GetCodepointHMetrics(&font, *c, &adv, &lsb); pen += adv * sc; }
            int bx0 = (int)lb[k].x - 3, bx1 = (int)(lb[k].x + pen) + 3, by0 = base - (int)(asc * sc) - 2, by1 = (int)lb[k].y + band + 2;
            for (int y = by0; y <= by1; y++)
                for (int x = bx0; x <= bx1; x++) {
                    if (x < 0 || y < 0 || x >= W || y >= H) continue;
                    unsigned char *q = rgb + ((size_t)y * W + x) * 3;
                    q[0] = (unsigned char)(q[0] * 0.25 + 255 * 0.75); q[1] = (unsigned char)(q[1] * 0.25 + 246 * 0.75); q[2] = (unsigned char)(q[2] * 0.25 + 214 * 0.75);
                }
            pen = lb[k].x;
            for (const char *c = lb[k].name; *c; c++) {
                int adv, lsb, x0, y0, x1, y1;
                stbtt_GetCodepointHMetrics(&font, *c, &adv, &lsb);
                stbtt_GetCodepointBitmapBox(&font, *c, sc, sc, &x0, &y0, &x1, &y1);
                int gw = x1 - x0, gh = y1 - y0;
                if (gw > 0 && gh > 0) {
                    unsigned char *bm = calloc((size_t)gw * gh, 1);
                    stbtt_MakeCodepointBitmap(&font, bm, gw, gh, gw, sc, sc, *c);
                    for (int y = 0; y < gh; y++)
                        for (int x = 0; x < gw; x++) {
                            int X = (int)pen + x0 + x, Y = base + y0 + y;
                            if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
                            float a = bm[y * gw + x] / 255.0f;
                            unsigned char *q = rgb + ((size_t)Y * W + X) * 3;
                            q[0] = (unsigned char)(q[0] * (1 - a) + 160 * a); q[1] = (unsigned char)(q[1] * (1 - a) + 10 * a); q[2] = (unsigned char)(q[2] * (1 - a) + 30 * a);
                        }
                    free(bm);
                }
                pen += adv * sc;
                if (c[1]) pen += sc * stbtt_GetCodepointKernAdvance(&font, c[0], c[1]);
            }
        }
        char out[1100];
        if (p == 0) snprintf(out, sizeof out, "%s", path);
        else {
            const char *dot = strrchr(path, '.');
            int stem = dot ? (int)(dot - path) : (int)strlen(path);
            snprintf(out, sizeof out, "%.*s-%d%s", stem, path, p + 1, dot ? dot : ".png");
        }
        FILE *f = sc_fopen(out, "wb");
        if (f) { if (stbi_write_png_to_func(png_out, f, W, H, 3, rgb, W * 3)) written++; fclose(f); }
        free(rgb);
    }
    free(lb); free(ttf);
    return written;
}
