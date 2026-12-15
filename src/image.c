/* image.c - load page images: PNG/JPG/BMP/... through stb_image (public domain / MIT),
 * PDF through PDFium (BSD-3/Apache-2.0) when the build has it (SC_HAVE_PDFIUM). */
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC   /* raylib carries its own copy */
#define STBI_WINDOWS_UTF8
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb_image.h"
#include "omr.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifdef SC_HAVE_PDFIUM
#include "fpdfview.h"
#endif

void image_free(PageImage *im) { free(im->px); im->px = NULL; im->w = im->h = 0; }

static int is_pdf(const char *path) {
    FILE *f = sc_fopen(path, "rb");
    if (!f) return 0;
    char b[5] = {0};
    size_t n = fread(b, 1, 4, f);
    fclose(f);
    return n == 4 && !memcmp(b, "%PDF", 4);
}

#ifdef SC_HAVE_PDFIUM
static int load_pdf(const char *path, PageImage *pages, int maxp, int dpi, char *err, int errlen) {
    size_t len;
    unsigned char *data = sc_read_file(path, &len);
    if (!data) { snprintf(err, errlen, "cannot open file"); return 0; }
    static int inited = 0;
    if (!inited) { FPDF_InitLibrary(); inited = 1; }
    FPDF_DOCUMENT doc = FPDF_LoadMemDocument(data, (int)len, NULL);
    if (!doc) { free(data); snprintf(err, errlen, "cannot read PDF (encrypted or damaged?)"); return 0; }
    int n = FPDF_GetPageCount(doc), got = 0;
    for (int i = 0; i < n && got < maxp; i++) {
        FPDF_PAGE page = FPDF_LoadPage(doc, i);
        if (!page) continue;
        /* render at the requested dpi, but no wider than an A4 page at 300 dpi: some PDFs
           have huge pages (scans stored at poster size) that would make 100+ megapixel images */
        double sc = dpi / 72.0, pw = FPDF_GetPageWidthF(page), ph = FPDF_GetPageHeightF(page);
        if (pw * sc > 2600) sc = 2600 / pw;
        int w = (int)(pw * sc), h = (int)(ph * sc);
        FPDF_BITMAP bmp = FPDFBitmap_Create(w, h, 0);
        FPDFBitmap_FillRect(bmp, 0, 0, w, h, 0xFFFFFFFF);
        FPDF_RenderPageBitmap(bmp, page, 0, 0, w, h, 0, FPDF_ANNOT | FPDF_GRAYSCALE);
        const unsigned char *buf = FPDFBitmap_GetBuffer(bmp);
        int stride = FPDFBitmap_GetStride(bmp);
        PageImage *im = &pages[got++];
        im->w = w; im->h = h; im->px = malloc((size_t)w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const unsigned char *p = buf + (size_t)y * stride + x * 4;  /* BGRx */
                im->px[(size_t)y * w + x] = (unsigned char)((p[0] * 29 + p[1] * 150 + p[2] * 77) >> 8);
            }
        FPDFBitmap_Destroy(bmp);
        FPDF_ClosePage(page);
    }
    FPDF_CloseDocument(doc);
    free(data);
    if (!got) snprintf(err, errlen, "the PDF has no pages");
    return got;
}
#endif

int image_load_pages(const char *path, PageImage *pages, int maxp, int dpi, char *err, int errlen) {
    if (is_pdf(path)) {
#ifdef SC_HAVE_PDFIUM
        return load_pdf(path, pages, maxp, dpi, err, errlen);
#else
        (void)dpi;
        snprintf(err, errlen, "this build has no PDF support; export the page as PNG");
        return 0;
#endif
    }
    int w, h, c;
    unsigned char *px = stbi_load(path, &w, &h, &c, 1);
    if (!px) { snprintf(err, errlen, "cannot read image (%s)", stbi_failure_reason()); return 0; }
    pages[0].w = w; pages[0].h = h;
    pages[0].px = malloc((size_t)w * h);
    memcpy(pages[0].px, px, (size_t)w * h);
    stbi_image_free(px);
    (void)maxp;
    return 1;
}
