/* abc.c - read and write a practical subset of ABC notation.
 *
 * ABC is used as an input format (type in or correct a tune), as the
 * export format for recognised scores, and as the ground truth of the
 * test corpus. Supported: X T M L K Q headers, notes with accidentals,
 * octave marks and lengths, rests, chords [CEG], ties, broken rhythm (> <),
 * triplets (3, chord symbols in quotes, bar lines. Repeats are not expanded.
 */
#include "util.h"
#include "formats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int key_from_text(const char *k, int *fifths, int *tonic, int *minor) {
    while (*k == ' ') k++;
    static const int letter_fifths[7] = {3, 5, 0, 2, 4, -1, 1}; /* A B C D E F G as majors */
    if (!(*k >= 'A' && *k <= 'G')) { *fifths = 0; *tonic = 0; *minor = 0; return 0; }
    int f = letter_fifths[*k - 'A'];
    static const int letter_pc[7] = {9, 11, 0, 2, 4, 5, 7};
    int pc = letter_pc[*k - 'A'];
    k++;
    if (*k == '#') { f += 7; pc++; k++; } else if (*k == 'b') { f -= 7; pc--; k++; }
    while (*k == ' ') k++;
    int mi = 0;
    if ((k[0] == 'm' && (k[1] == 0 || k[1] == 'i' || k[1] == ' ')) || !strncmp(k, "min", 3)) mi = 1;
    if (!strncmp(k, "dor", 3) || !strncmp(k, "Dor", 3)) f -= 2;
    if (mi) f -= 3;
    *fifths = f; *tonic = (pc % 12 + 12) % 12; *minor = mi;
    return 1;
}

/* key signature accidental for a letter (0=C..6=B) given fifths */
static int keysig_alter(int fifths, int letter) {
    static const int sharp_order[7] = {3, 0, 4, 1, 5, 2, 6}; /* F C G D A E B */
    if (fifths > 0) { for (int i = 0; i < fifths && i < 7; i++) if (sharp_order[i] == letter) return 1; }
    else if (fifths < 0) { for (int i = 0; i < -fifths && i < 7; i++) if (sharp_order[6 - i] == letter) return -1; }
    return 0;
}

static const int STEP_PC[7] = {0, 2, 4, 5, 7, 9, 11};

static int read_len(const char **pp, int unit) {
    const char *p = *pp;
    int num = 1, den = 1, have = 0;
    if (isdigit((unsigned char)*p)) { num = 0; while (isdigit((unsigned char)*p)) num = num * 10 + (*p++ - '0'); have = 1; }
    while (*p == '/') {
        p++;
        if (isdigit((unsigned char)*p)) { int d = 0; while (isdigit((unsigned char)*p)) d = d * 10 + (*p++ - '0'); den *= d; }
        else den *= 2;
        have = 1;
    }
    (void)have;
    *pp = p;
    return unit * num / den;
}

int abc_read_string(const char *text, Score *s) {
    score_init(s);
    s->src = SRC_ABC;
    int unit = TPQ / 2; /* L:1/8 default */
    int have_L = 0;
    int fifths = 0;
    int tick = 0;
    int in_body = 0;
    int alter_bar[7][10]; int alter_set[7][10];
    memset(alter_set, 0, sizeof alter_set);
    int pending_tie = 0;
    int bar_started_at = 0, first_bar = 1;
    int broken = 0;            /* pending broken-rhythm factor for next note: +1 longer, -1 shorter */
    int open_volta = -1;       /* index of an ending whose end is not known yet */
    int tuplet_left = 0, tuplet_num = 1, tuplet_den = 1;
    char pending_chord[32] = "";
    int nm = 0;
    Note *last = NULL;

    const char *line = text;
    while (*line) {
        const char *eol = strchr(line, '\n');
        size_t len = eol ? (size_t)(eol - line) : strlen(line);
        char buf[4096];
        if (len >= sizeof buf) len = sizeof buf - 1;
        memcpy(buf, line, len); buf[len] = 0;
        if (len && buf[len - 1] == '\r') buf[--len] = 0;
        line = eol ? eol + 1 : line + len;

        if (len >= 2 && isalpha((unsigned char)buf[0]) && buf[1] == ':' && !(in_body && buf[0] != 'K' && buf[0] != 'M' && buf[0] != 'L' && buf[0] != 'Q')) {
            char *v = buf + 2; while (*v == ' ') v++;
            switch (buf[0]) {
            case 'T': if (!s->title[0]) snprintf(s->title, sizeof s->title, "%s", v); break;
            case 'M':
                if (!strcmp(v, "C")) { s->ts_num = 4; s->ts_den = 4; }
                else if (!strcmp(v, "C|")) { s->ts_num = 2; s->ts_den = 2; }
                else sscanf(v, "%d/%d", &s->ts_num, &s->ts_den);
                s->ts_found = 1;
                if (!have_L) {
                    double r = (double)s->ts_num / s->ts_den;
                    unit = r < 0.75 ? TPQ / 4 : TPQ / 2;
                }
                break;
            case 'L': { int a = 1, b = 8; sscanf(v, "%d/%d", &a, &b); unit = TPQ * 4 * a / b; have_L = 1; } break;
            case 'Q': { int a, b, q; if (sscanf(v, "%d/%d=%d", &a, &b, &q) == 3) s->tempo = q * 4 * a / b; else if (sscanf(v, "%d", &q) == 1) s->tempo = q; } break;
            case 'K': key_from_text(v, &fifths, &s->key_tonic, &s->key_minor); s->key_fifths = fifths; in_body = 1; break;
            default: break;
            }
            continue;
        }
        if (!in_body) continue;
        if (buf[0] == '%') continue;

        const char *p = buf;
        while (*p) {
            char c = *p;
            if (c == '%') break;
            if (c == '"') {
                const char *q = strchr(p + 1, '"');
                if (!q) break;
                size_t n = q - p - 1; if (n > 31) n = 31;
                memcpy(pending_chord, p + 1, n); pending_chord[n] = 0;
                p = q + 1;
                continue;
            }
            if (c == '!' || c == '+') {
                /* decorations; the road-map ones are kept */
                const char *q = strchr(p + 1, c);
                if (q) {
                    char d[32]; size_t n = q - p - 1; if (n > 31) n = 31;
                    memcpy(d, p + 1, n); d[n] = 0;
                    if (!strcmp(d, "segno")) score_add_mark(s, RM_SEGNO, tick, tick, 0);
                    else if (!strcmp(d, "coda")) score_add_mark(s, RM_CODA, tick, tick, 0);
                    else if (!strcmp(d, "fine")) score_add_mark(s, RM_FINE, tick, tick, 0);
                    else if (!strcmp(d, "dacoda") || !strcmp(d, "tocoda")) score_add_mark(s, RM_TOCODA, tick, tick, 0);
                    else if (!strcmp(d, "D.C.") || !strcmp(d, "dacapo")) score_add_mark(s, RM_DC, tick, tick, AL_END);
                    else if (!strcmp(d, "D.C.alfine")) score_add_mark(s, RM_DC, tick, tick, AL_FINE);
                    else if (!strcmp(d, "D.C.alcoda")) score_add_mark(s, RM_DC, tick, tick, AL_CODA);
                    else if (!strcmp(d, "D.S.")) score_add_mark(s, RM_DS, tick, tick, AL_END);
                    else if (!strcmp(d, "D.S.alfine")) score_add_mark(s, RM_DS, tick, tick, AL_FINE);
                    else if (!strcmp(d, "D.S.alcoda")) score_add_mark(s, RM_DS, tick, tick, AL_CODA);
                }
                p = q ? q + 1 : p + 1;
                continue;
            }
            if (c == '{') { const char *q = strchr(p, '}'); p = q ? q + 1 : p + 1; continue; }
            if (c == '|' || c == ':' || (c == '[' && (p[1] == '|' || isdigit((unsigned char)p[1])))) {
                /* bar line: |, ||, |], [|, with repeats |: :| :: and endings [1 |1 :|2 [1,2 */
                char tok[16]; int tn = 0;
                int is_bar = 0, rep_end = 0, rep_start = 0, dbl = 0, volta = 0;
                while (tn < 15 && (*p == '|' || *p == ':' || *p == ']' || (*p == '[' && (p[1] == '|' || isdigit((unsigned char)p[1]))))) {
                    if (*p == '[' && isdigit((unsigned char)p[1])) { p++; break; }
                    tok[tn++] = *p++;
                }
                tok[tn] = 0;
                {
                    int first = -1, last = -1, bars = 0;
                    for (int k = 0; k < tn; k++) if (tok[k] == '|') { if (first < 0) first = k; last = k; bars++; }
                    is_bar = bars > 0;
                    dbl = bars >= 2 || strchr(tok, ']') != NULL;
                    for (int k = 0; k < tn; k++) if (tok[k] == ':') {
                        if (first < 0) { rep_end = rep_start = 1; }          /* "::" */
                        else if (k < first) rep_end = 1;
                        else if (k > last) rep_start = 1;
                    }
                }
                /* a number right after the bar starts an ending: 1, 2 or 1,2 */
                while (isdigit((unsigned char)*p) || (*p == ',' && isdigit((unsigned char)p[1])) || (*p == '-' && isdigit((unsigned char)p[1]))) {
                    if (isdigit((unsigned char)*p)) volta |= 1 << (*p - '1');
                    p++;
                }
                if (!is_bar && (rep_end || rep_start)) is_bar = 1;   /* "::" */
                if (is_bar && tick > bar_started_at) {
                    if (first_bar) {
                        int ml = score_measure_len(s);
                        if (tick < ml) s->pickup = tick;
                        score_add_measure(s, 0);
                        first_bar = 0;
                    }
                    score_add_measure(s, tick);
                    bar_started_at = tick;
                    nm++;
                    memset(alter_set, 0, sizeof alter_set);
                }
                if (rep_end) score_add_mark(s, RM_REPEAT_END, tick, tick, 0);
                if (rep_start) score_add_mark(s, RM_REPEAT_START, tick, tick, 0);
                if (open_volta >= 0 && (rep_end || dbl || volta)) { s->marks[open_volta].tick_end = tick; open_volta = -1; }
                if (volta) { score_add_mark(s, RM_VOLTA, tick, -1, volta); open_volta = s->nmarks - 1; }
                continue;
            }
            if (c == '(' && isdigit((unsigned char)p[1])) {
                int n = p[1] - '0';
                tuplet_left = n; tuplet_num = (n == 2) ? 3 : 2; tuplet_den = n;
                if (n == 3) { tuplet_num = 2; tuplet_den = 3; }
                p += 2;
                continue;
            }
            if (c == '>' || c == '<') {
                /* broken rhythm: previous note longer/shorter, next the opposite */
                if (last) {
                    int d = last->dur;
                    int nd = (c == '>') ? d * 3 / 2 : d / 2;
                    tick += nd - d; last->dur = nd;
                    broken = (c == '>') ? -1 : 1;
                }
                p++;
                continue;
            }
            if (c == '-') { if (last) last->tie_next = 1; pending_tie = 1; p++; continue; }

            /* note, rest or chord */
            int is_chord = (c == '[');
            if (is_chord || c == '^' || c == '_' || c == '=' || (c >= 'A' && c <= 'G') || (c >= 'a' && c <= 'g') || c == 'z' || c == 'x') {
                int pitches[SC_MAXPITCH], np = 0, rest = 0;
                if (is_chord) p++;
                int dur = -1;
                do {
                    int acc = 0, has_acc = 0;
                    while (*p == '^' || *p == '_' || *p == '=') {
                        has_acc = 1;
                        if (*p == '^') acc++; else if (*p == '_') acc--;
                        p++;
                    }
                    char l = *p;
                    if (l == 'z' || l == 'x') { rest = 1; p++; }
                    else if ((l >= 'A' && l <= 'G') || (l >= 'a' && l <= 'g')) {
                        int letter = (toupper((unsigned char)l) - 'C' + 7) % 7; /* C=0..B=6 */
                        int oct = (l >= 'a') ? 5 : 4;
                        p++;
                        while (*p == '\'' || *p == ',') { oct += (*p == '\'') ? 1 : -1; p++; }
                        int okey = oct < 0 ? 0 : (oct > 9 ? 9 : oct);
                        int alter;
                        if (has_acc) { alter = acc; alter_bar[letter][okey] = acc; alter_set[letter][okey] = 1; }
                        else if (alter_set[letter][okey]) alter = alter_bar[letter][okey];
                        else alter = keysig_alter(fifths, letter);
                        if (np < SC_MAXPITCH) pitches[np++] = 12 * (oct + 1) + STEP_PC[letter] + alter;
                    } else break;
                    int d = read_len(&p, unit);
                    if (dur < 0) dur = d;
                } while (is_chord && *p && *p != ']');
                if (is_chord && *p == ']') { p++; int d = read_len(&p, dur); dur = d; }
                if (dur <= 0) dur = unit;
                if (broken) { dur = broken > 0 ? dur * 3 / 2 : dur / 2; broken = 0; }
                if (tuplet_left > 0) { dur = dur * tuplet_num / tuplet_den; tuplet_left--; }
                /* tie continuation: extend the previous note instead of adding a new one */
                if (pending_tie && last && !rest && np && last->npitch && last->pitch[0] == pitches[0] && !pending_chord[0]) {
                    last->tie_next = 1;
                }
                Note *n = score_add_note(s);
                n->start = tick; n->dur = dur;
                n->npitch = rest ? 0 : np;
                for (int i = 0; i < n->npitch; i++) n->pitch[i] = pitches[i];
                if (pending_chord[0]) {
                    ChordSym *cs = score_add_chord(s);
                    cs->start = tick;
                    snprintf(cs->text, sizeof cs->text, "%s", pending_chord);
                    if (!chord_parse(pending_chord, &cs->chord)) { s->nchords--; }
                    pending_chord[0] = 0;
                }
                pending_tie = 0;
                last = n;
                tick += dur;
                continue;
            }
            p++;
        }
    }
    if (tick > bar_started_at) {
        if (first_bar) score_add_measure(s, 0);
        else score_add_measure(s, bar_started_at);
    }
    if (s->key_tonic < 0) s->key_tonic = 0;
    if (open_volta >= 0) s->marks[open_volta].tick_end = tick;
    score_finish(s);
    (void)nm;
    return s->nnotes > 0 || s->nchords > 0;
}

int abc_read_file(const char *path, Score *s) {
    FILE *f = sc_fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc(n + 1);
    size_t got = fread(buf, 1, n, f); buf[got] = 0;
    fclose(f);
    int ok = abc_read_string(buf, s);
    free(buf);
    return ok;
}

/* ---- writer ---- */

static void abc_len(FILE *f, int dur, int unit) {
    /* express dur/unit as a fraction */
    int a = dur, b = unit;
    for (int g = a; g > 1; g--) if (a % g == 0 && b % g == 0) { a /= g; b /= g; break; }
    int g0 = a, g1 = b; while (g1) { int t = g0 % g1; g0 = g1; g1 = t; }
    a = dur / g0; b = unit / g0;
    if (a == 1 && b == 1) return;
    if (b == 1) fprintf(f, "%d", a);
    else if (a == 1 && b == 2) fprintf(f, "/");
    else if (a == 1) fprintf(f, "/%d", b);
    else fprintf(f, "%d/%d", a, b);
}

static int wr_alt[7][11], wr_set[7][11];
static void abc_pitch(FILE *f, int midi, int fifths) {
    /* spell with sharps in sharp keys, flats in flat keys; always write explicit accidentals
       relative to the key signature (simple and unambiguous) */
    static const int sharp_letter[12] = {0,0,1,1,2,3,3,4,4,5,5,6};
    static const int sharp_alt[12]    = {0,1,0,1,0,0,1,0,1,0,1,0};
    static const int flat_letter[12]  = {0,1,1,2,2,3,4,4,5,5,6,6};
    static const int flat_alt[12]     = {0,-1,0,-1,0,0,-1,0,-1,0,-1,0};
    int pc = midi % 12, oct = midi / 12 - 1;
    int letter = fifths < 0 ? flat_letter[pc] : sharp_letter[pc];
    int alt = fifths < 0 ? flat_alt[pc] : sharp_alt[pc];
    int ok = oct < 0 ? 0 : oct > 10 ? 10 : oct;
    int cur = wr_set[letter][ok] ? wr_alt[letter][ok] : keysig_alter(fifths, letter);
    if (alt != cur) { fputs(alt > 0 ? "^" : alt < 0 ? "_" : "=", f); wr_set[letter][ok] = 1; wr_alt[letter][ok] = alt; }
    char L = "CDEFGAB"[letter];
    if (oct >= 5) { fputc(tolower(L), f); for (int o = 5; o < oct; o++) fputc('\'', f); }
    else { fputc(L, f); for (int o = oct; o < 4; o++) fputc(',', f); }
}

int abc_write(const Score *s, const char *path, const ScChord *chords, const int *chord_tick, int nchords) {
    FILE *f = sc_fopen(path, "w");
    if (!f) return 0;
    int unit = TPQ / 2;
    fprintf(f, "X:1\nT:%s\nM:%d/%d\nL:1/8\nQ:1/4=%d\n", s->title[0] ? s->title : "Untitled", s->ts_num, s->ts_den, s->tempo);
    int tonic = s->key_tonic >= 0 ? s->key_tonic : fifths_to_major_tonic(s->key_fifths);
    fprintf(f, "K:%s%s\n", pc_name(tonic, s->key_fifths < 0), s->key_minor ? "m" : "");
    int ci = 0, m = 0;
    memset(wr_set, 0, sizeof wr_set);
    if (s->nmeasures) {
        int v, j, a, f0 = score_measure_flags(s, 0, &v, &j, &a);
        if (f0 & MF_REPEAT_START) fputs("|: ", f);
        if (f0 & MF_SEGNO) fputs("!segno!", f);
    }
    for (int i = 0; i < s->nnotes; i++) {
        const Note *n = &s->notes[i];
        while (m + 1 < s->nmeasures && s->mstart[m + 1] <= n->start) {
            /* end of measure m: jump texts, repeat signs, endings */
            int v0, j0, a0, v1, j1, a1;
            int f0 = score_measure_flags(s, m, &v0, &j0, &a0);
            int f1 = score_measure_flags(s, m + 1, &v1, &j1, &a1);
            if (f0 & MF_TOCODA) fputs("!dacoda!", f);
            if (f0 & MF_FINE) fputs("!fine!", f);
            if (f0 & MF_JUMP) fputs(j0 == RM_DC ? (a0 == AL_FINE ? "!D.C.alfine!" : a0 == AL_CODA ? "!D.C.alcoda!" : "!D.C.!")
                                                : (a0 == AL_FINE ? "!D.S.alfine!" : a0 == AL_CODA ? "!D.S.alcoda!" : "!D.S.!"), f);
            m++;
            memset(wr_set, 0, sizeof wr_set);
            int re = (f0 & MF_REPEAT_END) != 0, rs = (f1 & MF_REPEAT_START) != 0;
            fputs(re && rs ? " ::" : re ? " :|" : rs ? " |:" : " |", f);
            if (f1 & MF_VOLTA_START) { for (int b = 0, first = 1; b < 9; b++) if (v1 & (1 << b)) { fprintf(f, first ? "%d" : ",%d", b + 1); first = 0; } }
            fputs(m % 4 == 0 ? "\n" : " ", f);
            if (f1 & MF_SEGNO) fputs("!segno!", f);
            if (f1 & MF_CODA) fputs("!coda!", f);
        }
        while (ci < nchords && chord_tick[ci] <= n->start) {
            char nm[24]; chord_name(&chords[ci], nm, s->key_fifths < 0);
            fprintf(f, "\"%s\"", nm);
            ci++;
        }
        if (n->npitch == 0) fputc('z', f);
        else if (n->npitch == 1) abc_pitch(f, n->pitch[0], s->key_fifths);
        else { fputc('[', f); for (int k = 0; k < n->npitch; k++) abc_pitch(f, n->pitch[k], s->key_fifths); fputc(']', f); }
        abc_len(f, n->dur, unit);
        if (n->tie_next) fputc('-', f);
        fputc(' ', f);
    }
    if (s->nmeasures) {
        int v, j, a, fl = score_measure_flags(s, s->nmeasures - 1, &v, &j, &a);
        if (fl & MF_FINE) fputs("!fine!", f);
        if (fl & MF_JUMP) fputs(j == RM_DC ? (a == AL_FINE ? "!D.C.alfine!" : a == AL_CODA ? "!D.C.alcoda!" : "!D.C.!")
                                          : (a == AL_FINE ? "!D.S.alfine!" : a == AL_CODA ? "!D.S.alcoda!" : "!D.S.!"), f);
        fputs(fl & MF_REPEAT_END ? ":|\n" : "|]\n", f);
    } else fputs("|]\n", f);
    fclose(f);
    return 1;
}
