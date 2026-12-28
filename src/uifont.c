/* uifont.c - window text. Plain ASCII is drawn by raylib from the bundled DejaVu Sans. Any other
 * character is rasterised when it is first needed, from DejaVu Sans or else from a font of the
 * operating system, and kept as a small texture. System fonts are read only when they are needed. */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC   /* raylib carries its own copy */
#include "stb_truetype.h"
#include "uifont.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPACING 0.5f

static Font g_base; static int g_have;
typedef struct { const char *path; int state; unsigned char *buf; stbtt_fontinfo fi; } Face;   /* state: 0 not read, 1 ready, -1 unusable */
static Face g_faces[] = {
    {"fonts/DejaVuSans.ttf"},   /* the bundled one: always first */
#if defined(_WIN32)
    {"msyh.ttc"}, {"msyh.ttf"}, {"simsun.ttc"}, {"simhei.ttf"}, {"msjh.ttc"}, {"YuGothM.ttc"}, {"msgothic.ttc"}, {"malgun.ttf"}, {"segoeui.ttf"}, {"seguisym.ttf"},
#elif defined(__APPLE__)
    {"/System/Library/Fonts/Hiragino Sans GB.ttc"}, {"/System/Library/Fonts/PingFang.ttc"}, {"/System/Library/Fonts/STHeiti Medium.ttc"}, {"/System/Library/Fonts/STHeiti Light.ttc"},
    {"/System/Library/Fonts/Supplemental/Songti.ttc"}, {"/System/Library/Fonts/Supplemental/Arial Unicode.ttf"}, {"/Library/Fonts/Arial Unicode.ttf"}, {"/System/Library/Fonts/AppleSDGothicNeo.ttc"},
#else
    {"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"}, {"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"}, {"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc"},
    {"/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc"}, {"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc"}, {"/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc"},
    {"/usr/share/fonts/wqy-microhei/wqy-microhei.ttc"}, {"/usr/share/fonts/wqy-zenhei/wqy-zenhei.ttc"}, {"/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf"}, {"/usr/share/fonts/truetype/arphic/uming.ttc"},
#endif
};
#define NFACE ((int)(sizeof g_faces / sizeof g_faces[0]))

typedef struct { int cp, px; Texture2D tex; float ox, oy, adv; } Glyph;   /* px: height asked for, in screen pixels */
static Glyph *g_gl; static int g_ngl, g_cap;

static int face_ready(int i) {
    Face *f = &g_faces[i];
    if (f->state) return f->state > 0;
    char p[1200];
    f->state = -1;
    if (i == 0) { if (!sc_find_data(f->path, p, sizeof p)) return 0; }
#ifdef _WIN32
    else { const char *win = getenv("WINDIR"); snprintf(p, sizeof p, "%s\\Fonts\\%s", win ? win : "C:\\Windows", f->path); }
#else
    else snprintf(p, sizeof p, "%s", f->path);
#endif
    f->buf = sc_read_file(p, NULL);
    if (!f->buf) return 0;
    int off = stbtt_GetFontOffsetForIndex(f->buf, 0);
    if (off < 0 || !stbtt_InitFont(&f->fi, f->buf, off)) { free(f->buf); f->buf = NULL; return 0; }
    f->state = 1;
    return 1;
}

static int face_for(int cp) {
    for (int i = 0; i < NFACE; i++) if (face_ready(i) && stbtt_FindGlyphIndex(&g_faces[i].fi, cp)) return i;
    return -1;
}

/* next character of a UTF-8 string; 0xFFFD for a broken one (a title may be cut in the middle) */
static int next_cp(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int n = p[0] < 0x80 ? 1 : (p[0] & 0xE0) == 0xC0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : (p[0] & 0xF8) == 0xF0 ? 4 : 0;
    int cp = n == 1 ? p[0] : n == 2 ? p[0] & 0x1F : n == 3 ? p[0] & 0x0F : p[0] & 0x07;
    if (!n) { *s += 1; return 0xFFFD; }
    for (int k = 1; k < n; k++) {
        if ((p[k] & 0xC0) != 0x80) { *s += k; return 0xFFFD; }
        cp = cp << 6 | (p[k] & 0x3F);
    }
    *s += n;
    return cp;
}

static float screen_scale(void) { float s = GetWindowScaleDPI().x; return s > 0.5f && s < 8 ? s : 1; }

static const Glyph *glyph(int cp, float size) {
    float ss = screen_scale();
    int px = (int)(size * ss + 0.5f);
    for (int i = 0; i < g_ngl; i++) if (g_gl[i].cp == cp && g_gl[i].px == px) return &g_gl[i];
    if (g_ngl == g_cap) {
        Glyph *ng = realloc(g_gl, sizeof(Glyph) * (g_cap ? g_cap * 2 : 64));
        if (!ng) return NULL;
        g_gl = ng; g_cap = g_cap ? g_cap * 2 : 64;
    }
    Glyph *g = &g_gl[g_ngl++];
    memset(g, 0, sizeof *g);
    g->cp = cp; g->px = px; g->adv = size * 0.85f;
    int fi = face_for(cp);
    if (fi < 0) fi = face_for(cp = 0x25A1);   /* no font has it: an empty box */
    if (fi < 0 || !face_ready(0)) return g;
    /* the same letter size and base line as the bundled font drawn at this size */
    const stbtt_fontinfo *b = &g_faces[0].fi, *f = &g_faces[fi].fi;
    int asc, desc, gap, adv, lsb, x0, y0, x1, y1;
    float bs = stbtt_ScaleForPixelHeight(b, (float)px), em = bs / stbtt_ScaleForMappingEmToPixels(b, 1);
    float sc = fi ? stbtt_ScaleForMappingEmToPixels(f, em) : bs;
    stbtt_GetFontVMetrics(b, &asc, &desc, &gap);
    stbtt_GetCodepointHMetrics(f, cp, &adv, &lsb);
    stbtt_GetCodepointBitmapBox(f, cp, sc, sc, &x0, &y0, &x1, &y1);
    g->adv = adv * sc / ss; g->ox = x0 / ss; g->oy = (float)((int)(asc * bs + 0.5f) + y0) / ss;
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return g;
    unsigned char *bm = calloc((size_t)w * h, 1), *ga = malloc((size_t)w * h * 2);
    if (bm && ga) {
        stbtt_MakeCodepointBitmap(f, bm, w, h, w, sc, sc, cp);
        for (int i = 0; i < w * h; i++) { ga[2 * i] = 255; ga[2 * i + 1] = bm[i]; }
        Image im = {ga, w, h, 1, PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA};
        g->tex = LoadTextureFromImage(im);
        SetTextureFilter(g->tex, TEXTURE_FILTER_BILINEAR);
    }
    free(bm); free(ga);
    return g;
}

int uifont_init(void) {
    char p[1200]; size_t n;
    if (!sc_find_data("fonts/DejaVuSans.ttf", p, sizeof p)) return 0;
    unsigned char *b = sc_read_file(p, &n);
    if (!b) return 0;
    g_base = LoadFontFromMemory(".ttf", b, (int)n, 40, NULL, 0);
    free(b);
    if (!g_base.texture.id) return 0;
    SetTextureFilter(g_base.texture, TEXTURE_FILTER_BILINEAR);
    return g_have = 1;
}

/* draw (or only measure) runs of ASCII with raylib and the other characters one by one */
static float run(const char *t, float x, float y, float size, Color c, int draw) {
    float x0 = x;
    while (*t) {
        char buf[256]; int n = 0;
        while (*t && (unsigned char)*t < 0x80 && n < 255) buf[n++] = *t++;
        buf[n] = 0;
        if (n) {
            if (draw) DrawTextEx(g_base, buf, (Vector2){x, y}, size, SPACING, c);
            x += MeasureTextEx(g_base, buf, size, SPACING).x + SPACING;
            continue;
        }
        const Glyph *g = glyph(next_cp(&t), size);
        if (!g) continue;
        if (draw && g->tex.id) {
            float ss = screen_scale();
            Rectangle src = {0, 0, (float)g->tex.width, (float)g->tex.height};
            Rectangle dst = {(int)((x + g->ox) * ss + 0.5f) / ss, (int)((y + g->oy) * ss + 0.5f) / ss, g->tex.width / ss, g->tex.height / ss};
            DrawTexturePro(g->tex, src, dst, (Vector2){0, 0}, 0, c);
        }
        x += g->adv + SPACING;
    }
    return x > x0 ? x - x0 - SPACING : 0;
}

void uifont_draw(const char *t, float x, float y, float size, Color c) {
    if (!g_have) { DrawText(t, (int)x, (int)y, (int)size, c); return; }
    /* several lines, as DrawTextEx: only plain text uses them */
    if (strchr(t, '\n')) { DrawTextEx(g_base, t, (Vector2){x, y}, size, SPACING, c); return; }
    run(t, x, y, size, c, 1);
}

float uifont_width(const char *t, float size) {
    if (!g_have) return (float)MeasureText(t, (int)size);
    if (strchr(t, '\n')) return MeasureTextEx(g_base, t, size, SPACING).x;
    return run(t, 0, 0, size, WHITE, 0);
}

int uifont_missing(const char *t) {
    int n = 0;
    while (*t) { int cp = next_cp(&t); if (cp >= 0x80 && face_for(cp) < 0) n++; }
    return n;
}
