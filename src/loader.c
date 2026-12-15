/* loader.c - open any supported file. */
#include "omr.h"
#include "formats.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

const char *notation_name(int n) {
    static const char *N[] = {"auto", "staff", "tab", "jianpu", "chords"};
    return (n >= 0 && n <= 4) ? N[n] : "?";
}

static int ext_is(const char *path, const char *ext) {
    size_t n = strlen(path), e = strlen(ext);
    if (n < e) return 0;
    for (size_t i = 0; i < e; i++) if (tolower((unsigned char)path[n - e + i]) != ext[i]) return 0;
    return 1;
}

int load_score_file(const char *path, int notation, Score *s, char *err, int errlen) {
    if (ext_is(path, ".abc") || ext_is(path, ".txt")) {
        if (!abc_read_file(path, s)) { snprintf(err, errlen, "could not read ABC"); return 0; }
        return 1;
    }
    sc_progress_page = 0; sc_progress_pages = 0;
    PageImage pages[16];
    int n = image_load_pages(path, pages, 16, 300, err, errlen);
    if (n <= 0) return 0;
    int ok = omr_read_pages(pages, n, notation, s);
    for (int i = 0; i < n; i++) image_free(&pages[i]);
    if (!ok) snprintf(err, errlen, "no music found on the page%s", n > 1 ? "s" : "");
    if (ok && !s->title[0]) {
        const char *b = path, *p;
        for (p = path; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
        snprintf(s->title, sizeof s->title, "%s", b);
        char *dot = strrchr(s->title, '.'); if (dot) *dot = 0;
    }
    return ok;
}
