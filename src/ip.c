/* ip.c - binarisation, deskew, connected components, integral images. */
#include "ip.h"
#include "omr.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int otsu(const PageImage *im) {
    long hist[256] = {0};
    size_t n = (size_t)im->w * im->h;
    for (size_t i = 0; i < n; i++) hist[im->px[i]]++;
    double sum = 0; for (int i = 0; i < 256; i++) sum += (double)i * hist[i];
    double sumB = 0, wB = 0, best = -1; int th = 128;
    for (int t = 0; t < 256; t++) {
        wB += hist[t]; if (wB == 0) continue;
        double wF = (double)n - wB; if (wF == 0) break;
        sumB += (double)t * hist[t];
        double mB = sumB / wB, mF = (sum - sumB) / wF;
        double between = wB * wF * (mB - mF) * (mB - mF);
        if (between > best) { best = between; th = t; }
    }
    return th;
}

/* variance of the row profile of ink after shearing by angle (small-angle approx.) */
static double skew_score(const unsigned char *b, int w, int h, double ang) {
    double t = tan(ang * M_PI / 180.0);
    int *rows = calloc(h, sizeof(int));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (b[(size_t)y * w + x]) {
                int yy = y - (int)lround((x - w / 2) * t);
                if (yy >= 0 && yy < h) rows[yy]++;
            }
    double s = 0;
    for (int y = 0; y < h; y++) s += (double)rows[y] * rows[y];
    free(rows);
    return s;
}

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void rotate_grey(PageImage *im, double ang) {
    double c = cos(ang * M_PI / 180.0), s = sin(ang * M_PI / 180.0);
    unsigned char *out = malloc((size_t)im->w * im->h);
    double cx = im->w / 2.0, cy = im->h / 2.0;
    for (int y = 0; y < im->h; y++)
        for (int x = 0; x < im->w; x++) {
            /* inverse map: rotate destination by -ang... we straighten lines tilted by +ang */
            double dx = x - cx, dy = y - cy;
            double sx = c * dx - s * dy + cx, sy = s * dx + c * dy + cy;
            int x0 = (int)floor(sx), y0 = (int)floor(sy);
            double fx = sx - x0, fy = sy - y0;
            double v = 255;
            if (x0 >= 0 && y0 >= 0 && x0 + 1 < im->w && y0 + 1 < im->h) {
                const unsigned char *p = im->px + (size_t)y0 * im->w + x0;
                v = (1 - fx) * (1 - fy) * p[0] + fx * (1 - fy) * p[1] + (1 - fx) * fy * p[im->w] + fx * fy * p[im->w + 1];
            }
            out[(size_t)y * im->w + x] = (unsigned char)(v + 0.5);
        }
    free(im->px);
    im->px = out;
}

Bin bin_from_image(PageImage *im, int deskew, double *angle) {
    int th = otsu(im);
    if (th > 200) th = 200;
    if (th < 60) th = 128;
    /* rescan readings: thicker or thinner ink */
    if (sc_scan_variant == 1 || sc_scan_variant == 4) th += 22;
    else if (sc_scan_variant == 2) th -= 22;
    Bin b = {im->w, im->h, malloc((size_t)im->w * im->h)};
    size_t n = (size_t)im->w * im->h;
    for (size_t i = 0; i < n; i++) b.b[i] = im->px[i] < th;
    if (angle) *angle = 0;
    if (!deskew) return b;
    /* estimate skew on a 1/4 size copy */
    int sw = im->w / 4, sh = im->h / 4;
    if (sw < 50 || sh < 50) return b;
    unsigned char *sm = calloc((size_t)sw * sh, 1);
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            int c = 0;
            for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) c += b.b[(size_t)(y * 4 + j) * b.w + x * 4 + i];
            sm[(size_t)y * sw + x] = c >= 4;
        }
    double best = skew_score(sm, sw, sh, 0), ba = 0;
    for (double a = -4; a <= 4.001; a += 0.25) { double s = skew_score(sm, sw, sh, a); if (s > best * 1.0001) { best = s; ba = a; } }
    for (double a = ba - 0.25; a <= ba + 0.25; a += 0.05) { double s = skew_score(sm, sw, sh, a); if (s > best * 1.0001) { best = s; ba = a; } }
    free(sm);
    if (angle) *angle = ba;
    if (fabs(ba) < 0.08) return b;
    rotate_grey(im, ba);
    for (size_t i = 0; i < n; i++) b.b[i] = im->px[i] < th;
    return b;
}

Bin bin_clone(const Bin *b) {
    Bin c = {b->w, b->h, malloc((size_t)b->w * b->h)};
    memcpy(c.b, b->b, (size_t)b->w * b->h);
    return c;
}

void bin_free(Bin *b) { free(b->b); b->b = NULL; }

/* union-find labelling */
static int uf_find(int *p, int x) { while (p[x] != x) { p[x] = p[p[x]]; x = p[x]; } return x; }

int bin_components(const Bin *b, Comp **out, int **labels_out) {
    int w = b->w, h = b->h;
    int *lab = calloc((size_t)w * h, sizeof(int));
    int cap = 4096, n = 1;
    int *par = malloc(cap * sizeof(int));
    par[0] = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!BIN(b, x, y)) continue;
            int nb[4], k = 0;
            if (x > 0 && lab[(size_t)y * w + x - 1]) nb[k++] = lab[(size_t)y * w + x - 1];
            if (y > 0) {
                if (x > 0 && lab[(size_t)(y - 1) * w + x - 1]) nb[k++] = lab[(size_t)(y - 1) * w + x - 1];
                if (lab[(size_t)(y - 1) * w + x]) nb[k++] = lab[(size_t)(y - 1) * w + x];
                if (x + 1 < w && lab[(size_t)(y - 1) * w + x + 1]) nb[k++] = lab[(size_t)(y - 1) * w + x + 1];
            }
            if (!k) {
                if (n == cap) { cap *= 2; par = realloc(par, cap * sizeof(int)); }
                par[n] = n; lab[(size_t)y * w + x] = n; n++;
            } else {
                int m = uf_find(par, nb[0]);
                for (int i = 1; i < k; i++) { int r = uf_find(par, nb[i]); if (r != m) { if (r < m) { par[m] = r; m = r; } else par[r] = m; } }
                lab[(size_t)y * w + x] = m;
            }
        }
    int *map = calloc(n, sizeof(int));
    int nc = 0;
    for (int i = 1; i < n; i++) { int r = uf_find(par, i); if (!map[r]) map[r] = ++nc; map[i] = map[r]; }
    Comp *c = calloc(nc + 1, sizeof(Comp));
    for (int i = 0; i < nc; i++) { c[i].x0 = w; c[i].y0 = h; c[i].x1 = -1; c[i].y1 = -1; c[i].id = i + 1; }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int l = lab[(size_t)y * w + x];
            if (!l) continue;
            l = map[l]; lab[(size_t)y * w + x] = l;
            Comp *q = &c[l - 1];
            if (x < q->x0) q->x0 = x; if (x > q->x1) q->x1 = x;
            if (y < q->y0) q->y0 = y; if (y > q->y1) q->y1 = y;
            q->area++;
        }
    free(par); free(map);
    *out = c;
    if (labels_out) *labels_out = lab; else free(lab);
    return nc;
}

int bin_holes(const Bin *b, int x0, int y0, int x1, int y1, Comp **out) {
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 >= b->w) x1 = b->w - 1; if (y1 >= b->h) y1 = b->h - 1;
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w <= 0 || h <= 0) { *out = NULL; return 0; }
    int *lab = calloc((size_t)w * h, sizeof(int));
    int *stack = malloc(sizeof(int) * (size_t)w * h);
    int cap = 256, n = 0;
    Comp *c = malloc(cap * sizeof(Comp));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (BIN(b, x0 + x, y0 + y) || lab[(size_t)y * w + x]) continue;
            int id = n + 1, sp = 0, touches = 0;
            Comp q = {x, y, x, y, 0, id, 0};
            stack[sp++] = y * w + x; lab[(size_t)y * w + x] = id;
            while (sp) {
                int p = stack[--sp], px = p % w, py = p / w;
                q.area++;
                if (px < q.x0) q.x0 = px; if (px > q.x1) q.x1 = px; if (py < q.y0) q.y0 = py; if (py > q.y1) q.y1 = py;
                if (px == 0 || py == 0 || px == w - 1 || py == h - 1) touches = 1;
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; k++) {
                    int nx = px + dx[k], ny = py + dy[k];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    if (BIN(b, x0 + nx, y0 + ny) || lab[(size_t)ny * w + nx]) continue;
                    lab[(size_t)ny * w + nx] = id;
                    stack[sp++] = ny * w + nx;
                }
            }
            if (!touches) {
                if (n == cap) { cap *= 2; c = realloc(c, cap * sizeof(Comp)); }
                q.x0 += x0; q.x1 += x0; q.y0 += y0; q.y1 += y0;
                c[n++] = q;
            } else {
                /* keep the label so the region is not revisited, but do not record it */
            }
        }
    free(lab); free(stack);
    *out = c;
    return n;
}

int box_ink(const Bin *b, int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 >= b->w) x1 = b->w - 1; if (y1 >= b->h) y1 = b->h - 1;
    int c = 0;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) c += BIN(b, x, y);
    return c;
}

int comp_ink(const Bin *b, const Comp *c, int x0, int y0, int x1, int y1) {
    if (x0 < c->x0) x0 = c->x0; if (y0 < c->y0) y0 = c->y0; if (x1 > c->x1) x1 = c->x1; if (y1 > c->y1) y1 = c->y1;
    return box_ink(b, x0, y0, x1, y1);
}

Integral integral_make(const Bin *b) {
    Integral I = {b->w + 1, b->h + 1, calloc((size_t)(b->w + 1) * (b->h + 1), sizeof(int))};
    for (int y = 0; y < b->h; y++) {
        int row = 0;
        for (int x = 0; x < b->w; x++) {
            row += BIN(b, x, y);
            I.s[(size_t)(y + 1) * I.w + x + 1] = I.s[(size_t)y * I.w + x + 1] + row;
        }
    }
    return I;
}

int integral_sum(const Integral *I, int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > I->w - 2) x1 = I->w - 2; if (y1 > I->h - 2) y1 = I->h - 2;
    if (x1 < x0 || y1 < y0) return 0;
    return I->s[(size_t)(y1 + 1) * I->w + x1 + 1] - I->s[(size_t)y0 * I->w + x1 + 1]
         - I->s[(size_t)(y1 + 1) * I->w + x0] + I->s[(size_t)y0 * I->w + x0];
}

void integral_free(Integral *I) { free(I->s); I->s = NULL; }

int vrun_len(const Bin *b, int x, int y, int *top, int *bot) {
    if (!bin_get(b, x, y)) { if (top) *top = y; if (bot) *bot = y - 1; return 0; }
    int t = y, d = y;
    while (t > 0 && BIN(b, x, t - 1)) t--;
    while (d + 1 < b->h && BIN(b, x, d + 1)) d++;
    if (top) *top = t; if (bot) *bot = d;
    return d - t + 1;
}

int hrun_len(const Bin *b, int x, int y, int *left, int *right) {
    if (!bin_get(b, x, y)) { if (left) *left = x; if (right) *right = x - 1; return 0; }
    int l = x, r = x;
    while (l > 0 && BIN(b, l - 1, y)) l--;
    while (r + 1 < b->w && BIN(b, r + 1, y)) r++;
    if (left) *left = l; if (right) *right = r;
    return r - l + 1;
}

/* remove specks of scanner/camera noise: components smaller than min_area pixels */
void bin_despeckle(Bin *b, int min_area) {
    Comp *c; int *lab;
    int n = bin_components(b, &c, &lab);
    char *kill = calloc(n + 1, 1);
    int any = 0;
    for (int i = 0; i < n; i++) if (c[i].area < min_area) { kill[c[i].id] = 1; any = 1; }
    if (any) {
        size_t N = (size_t)b->w * b->h;
        for (size_t i = 0; i < N; i++) if (lab[i] && kill[lab[i]]) b->b[i] = 0;
    }
    free(kill); free(c); free(lab);
}

/* morphological closing with a 3x3 square: bridges one- and two-pixel gaps in ink */
Bin bin_close3(const Bin *b) {
    int w = b->w, h = b->h;
    Bin d = {w, h, calloc((size_t)w * h, 1)}, e = {w, h, calloc((size_t)w * h, 1)};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int v = 0;
            for (int j = -1; j <= 1 && !v; j++) for (int i = -1; i <= 1; i++) if (bin_get(b, x + i, y + j)) { v = 1; break; }
            d.b[(size_t)y * w + x] = (unsigned char)v;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int v = 1;
            for (int j = -1; j <= 1 && v; j++) for (int i = -1; i <= 1; i++) {
                int X = x + i, Y = y + j;
                if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                if (!d.b[(size_t)Y * w + X]) { v = 0; break; }
            }
            e.b[(size_t)y * w + x] = (unsigned char)v;
        }
    free(d.b);
    return e;
}
