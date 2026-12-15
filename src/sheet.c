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
        prev_end = lb->x + w; prev_line = li;
        snprintf(prev, sizeof prev, "%s", nm);
        n++;
    }
    return n;
}

static void png_out(void *ctx, void *data, int size) { fwrite(data, 1, (size_t)size, (FILE *)ctx); }

int sheet_png_write(const Score *s, const Suggestion *g, const char *path) {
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
        int W = s->page_w[p], H = s->page_h[p];
        unsigned char *rgb = malloc((size_t)W * H * 3);
        for (size_t i = 0; i < (size_t)W * H; i++) rgb[i * 3] = rgb[i * 3 + 1] = rgb[i * 3 + 2] = s->page_pix[p][i];
        for (int k = 0; k < nl; k++) {
            if (lb[k].page != p) continue;
            float sc = stbtt_ScaleForPixelHeight(&font, lb[k].size);
            int asc, desc, gap; stbtt_GetFontVMetrics(&font, &asc, &desc, &gap);
            int base = (int)lb[k].y - (int)(-desc * sc);
            /* text width, for the backing */
            float pen = 0;
            for (const char *c = lb[k].name; *c; c++) { int adv, lsb; stbtt_GetCodepointHMetrics(&font, *c, &adv, &lsb); pen += adv * sc; }
            int bx0 = (int)lb[k].x - 3, bx1 = (int)(lb[k].x + pen) + 3, by0 = base - (int)(asc * sc) - 2, by1 = (int)lb[k].y + 2;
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
