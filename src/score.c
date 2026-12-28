/* score.c - Score model helpers, pitch names and chord symbols. */
#include "score.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>

const ChordQuality chord_quality[Q_COUNT] = {
    /* name     suffix   chords-db  n  tones                complexity */
    {"maj",   "",      "major",   3, {0, 4, 7},           0.00},
    {"min",   "m",     "minor",   3, {0, 3, 7},           0.00},
    {"7",     "7",     "7",       4, {0, 4, 7, 10},       0.15},
    {"m7",    "m7",    "m7",      4, {0, 3, 7, 10},       0.20},
    {"maj7",  "maj7",  "maj7",    4, {0, 4, 7, 11},       0.25},
    {"sus4",  "sus4",  "sus4",    3, {0, 5, 7},           0.30},
    {"sus2",  "sus2",  "sus2",    3, {0, 2, 7},           0.35},
    {"dim",   "dim",   "dim",     3, {0, 3, 6},           0.45},
    {"aug",   "aug",   "aug",     3, {0, 4, 8},           0.55},
    {"6",     "6",     "6",       4, {0, 4, 7, 9},        0.35},
    {"m6",    "m6",    "m6",      4, {0, 3, 7, 9},        0.40},
    {"add9",  "add9",  "add9",    4, {0, 4, 7, 2},        0.35},
    {"9",     "9",     "9",       5, {0, 4, 7, 10, 2},    0.45},
    {"m7b5",  "m7b5",  "m7b5",    4, {0, 3, 6, 10},       0.45},
    {"dim7",  "dim7",  "dim7",    4, {0, 3, 6, 9},        0.50},
    {"7sus4", "7sus4", "7sus4",   4, {0, 5, 7, 10},       0.40},
    {"m9",    "m9",    "m9",      5, {0, 3, 7, 10, 2},    0.50},
    {"maj9",  "maj9",  "maj9",    5, {0, 4, 7, 11, 2},    0.50},
    {"5",     "5",     "5",       2, {0, 7},              0.60},
};

void score_init(Score *s) {
    memset(s, 0, sizeof *s);
    s->key_tonic = -1;
    s->ts_num = 4; s->ts_den = 4;
    s->tempo = 100;
}

void score_free(Score *s) {
    free(s->notes); free(s->chords); free(s->picks); free(s->mstart); free(s->acc); free(s->checks);
    for (int i = 0; i < s->nplines; i++) { free(s->plines[i].x); free(s->plines[i].t); }
    free(s->plines); free(s->marks);
    for (int i = 0; i < s->npages; i++) free(s->page_pix[i]);
    memset(s, 0, sizeof *s);
}

Note *score_add_note(Score *s) {
    if (s->nnotes == s->capnotes) {
        s->capnotes = s->capnotes ? s->capnotes * 2 : 256;
        s->notes = realloc(s->notes, s->capnotes * sizeof(Note));
    }
    Note *n = &s->notes[s->nnotes++];
    memset(n, 0, sizeof *n);
    n->box.page = -1;
    return n;
}

Note *score_add_acc(Score *s) {
    if (s->nacc == s->capacc) {
        s->capacc = s->capacc ? s->capacc * 2 : 256;
        s->acc = realloc(s->acc, s->capacc * sizeof(Note));
    }
    Note *n = &s->acc[s->nacc++];
    memset(n, 0, sizeof *n);
    n->box.page = -1;
    return n;
}

void score_add_playline(Score *s, int page, float y0, float y1, float d, const float *x, const int *t, int n) {
    if (n < 2) return;
    s->plines = realloc(s->plines, sizeof(PlayLine) * (s->nplines + 1));
    PlayLine *l = &s->plines[s->nplines++];
    l->page = page; l->y0 = y0; l->y1 = y1; l->d = d; l->n = n;
    l->x = malloc(sizeof(float) * n); l->t = malloc(sizeof(int) * n);
    memcpy(l->x, x, sizeof(float) * n); memcpy(l->t, t, sizeof(int) * n);
}

int score_playline_at(const Score *s, int tick, float *x) {
    int best = -1;
    for (int i = 0; i < s->nplines; i++) {
        const PlayLine *l = &s->plines[i];
        if (tick >= l->t[0] && tick <= l->t[l->n - 1] && (best < 0 || l->t[0] >= s->plines[best].t[0])) best = i;
    }
    if (best < 0) return -1;
    const PlayLine *l = &s->plines[best];
    for (int k = 0; k + 1 < l->n; k++)
        if (tick >= l->t[k] && tick <= l->t[k + 1]) {
            float f = l->t[k + 1] > l->t[k] ? (float)(tick - l->t[k]) / (l->t[k + 1] - l->t[k]) : 0;
            *x = l->x[k] + f * (l->x[k + 1] - l->x[k]);
            return best;
        }
    *x = l->x[l->n - 1];
    return best;
}

PickMark *score_add_pick(Score *s) {
    if (s->npicks == s->cappicks) {
        s->cappicks = s->cappicks ? s->cappicks * 2 : 256;
        s->picks = realloc(s->picks, s->cappicks * sizeof(PickMark));
    }
    PickMark *p = &s->picks[s->npicks++];
    memset(p, 0, sizeof *p);
    return p;
}

ChordSym *score_add_chord(Score *s) {
    if (s->nchords == s->capchords) {
        s->capchords = s->capchords ? s->capchords * 2 : 64;
        s->chords = realloc(s->chords, s->capchords * sizeof(ChordSym));
    }
    ChordSym *c = &s->chords[s->nchords++];
    memset(c, 0, sizeof *c);
    c->box.page = -1;
    return c;
}

void score_add_measure(Score *s, int tick) {
    if (s->nmeasures && s->mstart[s->nmeasures - 1] >= tick) return;
    if (s->nmeasures == s->capm) {
        s->capm = s->capm ? s->capm * 2 : 64;
        s->mstart = realloc(s->mstart, s->capm * sizeof(int));
    }
    s->mstart[s->nmeasures++] = tick;
}

void score_warn(Score *s, const char *fmt, ...) {
    size_t n = strlen(s->warnings);
    if (n > sizeof s->warnings - 80) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(s->warnings + n, sizeof s->warnings - n - 1, fmt, ap);
    va_end(ap);
    strcat(s->warnings, "\n");
}

int score_measure_len(const Score *s) {
    return s->ts_num * TPQ * 4 / (s->ts_den ? s->ts_den : 4);
}

static int cmp_note(const void *a, const void *b) {
    const Note *x = a, *y = b;
    if (x->start != y->start) return x->start - y->start;
    return (y->npitch ? y->pitch[0] : -1) - (x->npitch ? x->pitch[0] : -1);
}
static int cmp_chordsym(const void *a, const void *b) {
    return ((const ChordSym *)a)->start - ((const ChordSym *)b)->start;
}
static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

void score_finish(Score *s) {
    qsort(s->notes, s->nnotes, sizeof(Note), cmp_note);
    qsort(s->chords, s->nchords, sizeof(ChordSym), cmp_chordsym);
    qsort(s->acc, s->nacc, sizeof(Note), cmp_note);
    /* sort pitches high to low inside each note */
    for (int i = 0; i < s->nnotes; i++) {
        Note *n = &s->notes[i];
        for (int a = 0; a < n->npitch; a++)
            for (int b = a + 1; b < n->npitch; b++)
                if (n->pitch[b] > n->pitch[a]) { int t = n->pitch[a]; n->pitch[a] = n->pitch[b]; n->pitch[b] = t; }
    }
    int end = 0;
    for (int i = 0; i < s->nnotes; i++)
        if (s->notes[i].start + s->notes[i].dur > end) end = s->notes[i].start + s->notes[i].dur;
    for (int i = 0; i < s->nchords; i++) if (s->chords[i].start + (s->nnotes ? 0 : score_measure_len(s)) > end) end = s->chords[i].start + (s->nnotes ? 0 : score_measure_len(s));
    s->end_tick = end;
    if (s->nmeasures == 0) {
        int ml = score_measure_len(s), t = 0;
        if (s->pickup > 0) { score_add_measure(s, 0); t = s->pickup; }
        for (; t < end; t += ml) score_add_measure(s, t);
        if (s->nmeasures == 0) score_add_measure(s, 0);
    } else {
        qsort(s->mstart, s->nmeasures, sizeof(int), cmp_int);
    }
    /* drop empty measures after the last note (a final bar line opens one) */
    while (s->nmeasures > 1 && s->mstart[s->nmeasures - 1] >= end) s->nmeasures--;
    /* measure index of every note */
    int m = 0;
    for (int i = 0; i < s->nnotes; i++) {
        while (m + 1 < s->nmeasures && s->mstart[m + 1] <= s->notes[i].start) m++;
        s->notes[i].measure = m;
    }
}

void score_transpose(Score *s, int semis) {
    for (int i = 0; i < s->nnotes; i++)
        for (int k = 0; k < s->notes[i].npitch; k++) s->notes[i].pitch[k] += semis;
    for (int i = 0; i < s->nacc; i++)
        for (int k = 0; k < s->acc[i].npitch; k++) s->acc[i].pitch[k] += semis;
    for (int i = 0; i < s->nchords; i++) {
        ScChord *c = &s->chords[i].chord;
        if (c->root >= 0) c->root = ((c->root + semis) % 12 + 12) % 12;
        if (c->bass >= 0) c->bass = ((c->bass + semis) % 12 + 12) % 12;
    }
    if (s->key_tonic >= 0) s->key_tonic = ((s->key_tonic + semis) % 12 + 12) % 12;
    int f = ((s->key_fifths + 7 * semis) % 12 + 12) % 12;   /* 0..11 */
    s->key_fifths = f > 6 ? f - 12 : f;
}

static const char *SHARP_NAMES[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
static const char *FLAT_NAMES[12]  = {"C","Db","D","Eb","E","F","Gb","G","Ab","A","Bb","B"};

const char *pc_name(int pc, int prefer_flats) {
    pc = ((pc % 12) + 12) % 12;
    return prefer_flats ? FLAT_NAMES[pc] : SHARP_NAMES[pc];
}

void midi_name(int midi, char *out, int prefer_flats) {
    sprintf(out, "%s%d", pc_name(midi, prefer_flats), midi / 12 - 1);
}

int fifths_to_major_tonic(int fifths) { return ((fifths * 7) % 12 + 12) % 12; }

int key_prefers_flats(const Score *s) {
    if (s->key_tonic >= 0) {
        int maj = s->key_minor ? (s->key_tonic + 3) % 12 : s->key_tonic;
        /* F, Bb, Eb, Ab, Db, Gb majors use flats */
        return maj == 5 || maj == 10 || maj == 3 || maj == 8 || maj == 1 || maj == 6;
    }
    return s->key_fifths < 0;
}

static int letter_pc(char c) {
    switch (toupper((unsigned char)c)) {
    case 'C': return 0; case 'D': return 2; case 'E': return 4; case 'F': return 5;
    case 'G': return 7; case 'A': return 9; case 'B': return 11;
    }
    return -1;
}

/* Parse a chord symbol such as "C", "F#m7", "Bbmaj7", "Dsus4", "G/B", "E7(b9)".
 * Accepts the usual spellings (min, -, M7, Δ, °, ø, +). */
int chord_parse(const char *text, ScChord *out) {
    const char *p = text;
    while (*p == ' ' || *p == '(') p++;
    if (!strncmp(p, "N.C", 3) || !strncmp(p, "NC", 2)) { out->root = -1; out->quality = Q_MAJ; out->bass = -1; return 1; }
    int r = letter_pc(*p);
    if (r < 0 || !(*p >= 'A' && *p <= 'G')) return 0;
    p++;
    for (;;) {
        if (*p == '#' || !strncmp(p, "\xE2\x99\xAF", 3)) { r++; p += (*p == '#') ? 1 : 3; }
        else if (*p == 'b' && !(p[1] == '5' || p[1] == '9')) { r--; p++; }
        else if (!strncmp(p, "\xE2\x99\xAD", 3)) { r--; p += 3; }
        else break;
    }
    r = (r % 12 + 12) % 12;
    char q[32]; int n = 0;
    while (*p && *p != '/' && n < 31) { if (*p != ' ' && *p != '(' && *p != ')') q[n++] = *p; p++; }
    q[n] = 0;
    int bass = -1;
    if (*p == '/') {
        p++;
        int b = letter_pc(*p);
        if (b < 0 || !(*p >= 'A' && *p <= 'G')) return 0;
        p++;
        if (*p == '#') { b++; p++; } else if (*p == 'b') { b--; p++; }
        bass = (b % 12 + 12) % 12;
        while (*p == ' ' || *p == ')') p++;
        if (*p) return 0;
    }
    static const struct { const char *s; int q; } map[] = {
        {"", Q_MAJ}, {"maj", Q_MAJ}, {"M", Q_MAJ}, {"major", Q_MAJ},
        {"m", Q_MIN}, {"min", Q_MIN}, {"-", Q_MIN}, {"mi", Q_MIN}, {"minor", Q_MIN},
        {"7", Q_7}, {"dom7", Q_7},
        {"m7", Q_M7}, {"min7", Q_M7}, {"-7", Q_M7}, {"mi7", Q_M7},
        {"maj7", Q_MAJ7}, {"M7", Q_MAJ7}, {"\xCE\x94", Q_MAJ7}, {"\xCE\x94" "7", Q_MAJ7}, {"ma7", Q_MAJ7},
        {"sus4", Q_SUS4}, {"sus", Q_SUS4}, {"sus2", Q_SUS2},
        {"dim", Q_DIM}, {"o", Q_DIM}, {"\xC2\xB0", Q_DIM}, {"mb5", Q_DIM},
        {"aug", Q_AUG}, {"+", Q_AUG}, {"+5", Q_AUG}, {"#5", Q_AUG},
        {"6", Q_6}, {"m6", Q_M6}, {"min6", Q_M6}, {"-6", Q_M6},
        {"add9", Q_ADD9}, {"add2", Q_ADD9}, {"2", Q_ADD9},
        {"9", Q_9}, {"7(9)", Q_9},
        {"m7b5", Q_M7B5}, {"m7-5", Q_M7B5}, {"\xC3\xB8", Q_M7B5}, {"\xC3\xB8" "7", Q_M7B5}, {"-7b5", Q_M7B5},
        {"dim7", Q_DIM7}, {"o7", Q_DIM7}, {"\xC2\xB0" "7", Q_DIM7},
        {"7sus4", Q_7SUS4}, {"7sus", Q_7SUS4},
        {"m9", Q_M9}, {"min9", Q_M9}, {"maj9", Q_MAJ9}, {"M9", Q_MAJ9},
        {"5", Q_5},
        /* extensions we fold into the nearest quality */
        {"11", Q_9}, {"13", Q_9}, {"7b9", Q_7}, {"7#9", Q_7}, {"9sus4", Q_7SUS4}, {"69", Q_6}, {"6/9", Q_6},
        {"m11", Q_M9}, {"maj13", Q_MAJ9}, {"madd9", Q_MIN}, {"m(maj7)", Q_MIN}, {"mmaj7", Q_MIN},
        {"7b5", Q_7}, {"7#5", Q_7}, {"aug7", Q_7}, {"+7", Q_7},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcmp(q, map[i].s)) {
            out->root = r; out->quality = map[i].q; out->bass = bass;
            return 1;
        }
    return 0;
}

void chord_name(const ScChord *c, char *out, int prefer_flats) {
    if (c->root < 0) { strcpy(out, "N.C."); return; }
    sprintf(out, "%s%s", pc_name(c->root, prefer_flats), chord_quality[c->quality].suffix);
    if (c->bass >= 0 && c->bass != c->root) { strcat(out, "/"); strcat(out, pc_name(c->bass, prefer_flats)); }
}

int chord_pcs(const ScChord *c, int *pcs) {
    if (c->root < 0) return 0;
    const ChordQuality *q = &chord_quality[c->quality];
    for (int i = 0; i < q->ntones; i++) pcs[i] = (c->root + q->tones[i]) % 12;
    return q->ntones;
}

int chord_has_pc(const ScChord *c, int pc) {
    int pcs[8], n = chord_pcs(c, pcs);
    for (int i = 0; i < n; i++) if (pcs[i] == ((pc % 12) + 12) % 12) return 1;
    return 0;
}
