/* mkico.c - build-time helper: logo.png -> Windows .ico (PNG-compressed entries) and a square PNG.
 * usage: mkico <in.png> <out.ico> [out-256.png] */
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static unsigned char *square_resize(const unsigned char *src, int w, int h, int size) {
    /* fit the image into a transparent square, area-averaged */
    int side = w > h ? w : h, ox = (side - w) / 2, oy = (side - h) / 2;
    unsigned char *out = calloc((size_t)size * size * 4, 1);
    double scale = (double)side / size;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            double acc[4] = {0}; int n = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    int X = (int)((x + (sx + 0.5) / 4) * scale) - ox, Y = (int)((y + (sy + 0.5) / 4) * scale) - oy;
                    n++;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    const unsigned char *p = src + ((size_t)Y * w + X) * 4;
                    double a = p[3] / 255.0;
                    acc[0] += p[0] * a; acc[1] += p[1] * a; acc[2] += p[2] * a; acc[3] += p[3];
                }
            unsigned char *q = out + ((size_t)y * size + x) * 4;
            double a = acc[3] / n;
            if (a > 0) for (int c = 0; c < 3; c++) q[c] = (unsigned char)(acc[c] / n / (a / 255.0));
            q[3] = (unsigned char)a;
        }
    return out;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: mkico in.png out.ico [out-256.png]\n"); return 2; }
    int w, h, c;
    unsigned char *img = stbi_load(argv[1], &w, &h, &c, 4);
    if (!img) { fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
    static const int sizes[] = {256, 64, 48, 32, 16};
    int n = 5;
    unsigned char *png[5]; int len[5];
    for (int i = 0; i < n; i++) {
        unsigned char *sq = square_resize(img, w, h, sizes[i]);
        png[i] = stbi_write_png_to_mem(sq, sizes[i] * 4, sizes[i], sizes[i], 4, &len[i]);
        if (i == 0 && argc > 3) stbi_write_png(argv[3], 256, 256, 4, sq, 256 * 4);
        free(sq);
    }
    FILE *f = fopen(argv[2], "wb");
    if (!f) return 1;
    unsigned char hdr[6] = {0, 0, 1, 0, (unsigned char)n, 0};
    fwrite(hdr, 1, 6, f);
    unsigned off = 6 + 16 * n;
    for (int i = 0; i < n; i++) {
        unsigned char e[16] = {0};
        e[0] = sizes[i] == 256 ? 0 : sizes[i]; e[1] = e[0];
        e[4] = 1; e[6] = 32;
        e[8] = len[i] & 255; e[9] = (len[i] >> 8) & 255; e[10] = (len[i] >> 16) & 255; e[11] = len[i] >> 24;
        e[12] = off & 255; e[13] = (off >> 8) & 255; e[14] = (off >> 16) & 255; e[15] = off >> 24;
        fwrite(e, 1, 16, f);
        off += len[i];
    }
    for (int i = 0; i < n; i++) fwrite(png[i], 1, len[i], f);
    fclose(f);
    return 0;
}
