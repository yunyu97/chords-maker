/* export.c - Standard MIDI files, MusicXML, LilyPond and WAV writers. */
#include "util.h"
#include "formats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- MIDI ---------------- */

typedef struct { int tick; unsigned char b[3]; int n; } MEv;

static int mev_cmp(const void *a, const void *b) {
    const MEv *x = a, *y = b;
    if (x->tick != y->tick) return x->tick - y->tick;
    /* note-offs (or velocity 0) before note-ons at the same tick */
    int xo = (x->b[0] & 0xF0) == 0x80, yo = (y->b[0] & 0xF0) == 0x80;
    return yo - xo;
}

static void put_vlq(FILE *f, unsigned v) {
    unsigned char buf[5]; int n = 0;
    buf[n++] = v & 0x7F;
    while ((v >>= 7)) buf[n++] = 0x80 | (v & 0x7F);
    while (n--) fputc(buf[n], f);
}

static void put32(FILE *f, unsigned v) { fputc(v >> 24, f); fputc(v >> 16, f); fputc(v >> 8, f); fputc(v, f); }

static void write_track(FILE *f, MEv *ev, int n, int program, int channel, int tempo, const char *name) {
    qsort(ev, n, sizeof(MEv), mev_cmp);
    long start = ftell(f);
    fputs("MTrk", f); put32(f, 0);
    long data = ftell(f);
    if (tempo > 0) {
        unsigned us = 60000000u / tempo;
        put_vlq(f, 0); fputc(0xFF, f); fputc(0x51, f); fputc(3, f); fputc(us >> 16, f); fputc(us >> 8, f); fputc(us, f);
    }
    if (name) { put_vlq(f, 0); fputc(0xFF, f); fputc(0x03, f); put_vlq(f, (unsigned)strlen(name)); fputs(name, f); }
    put_vlq(f, 0); fputc(0xC0 | channel, f); fputc(program, f);
    int t = 0;
    for (int i = 0; i < n; i++) {
        put_vlq(f, ev[i].tick - t); t = ev[i].tick;
        for (int k = 0; k < ev[i].n; k++) fputc(ev[i].b[k], f);
    }
    put_vlq(f, 0); fputc(0xFF, f); fputc(0x2F, f); fputc(0, f);
    long end = ftell(f);
    fseek(f, start + 4, SEEK_SET); put32(f, (unsigned)(end - data)); fseek(f, end, SEEK_SET);
}

int midi_write(const Score *s, const char *path, const int *chord_tick, const int *chord_len,
               const int (*vm)[6], int nchords) {
    FILE *f = sc_fopen(path, "wb");
    if (!f) return 0;
    fputs("MThd", f); put32(f, 6); fputc(0, f); fputc(1, f); fputc(0, f); fputc(1 + (nchords ? 1 : 0) + (s->nacc ? 1 : 0), f);
    fputc(TPQ >> 8, f); fputc(TPQ & 0xFF, f);
    /* events follow the order of playing (repeats, endings, jumps) */
    PlaySpan *sp; int nsp = score_play_spans(s, &sp);
    int pt[256];
    MEv *ev = malloc(sizeof(MEv) * ((size_t)(s->nnotes + s->nacc) * SC_MAXPITCH * 2 + nchords * 12 + 4) * nsp);
    int n = 0;
    for (int i = 0; i < s->nnotes; i++) {
        const Note *nt = &s->notes[i];
        /* a tied-into note is not struck again */
        int tied_in = (i > 0 && s->notes[i - 1].tie_next && s->notes[i - 1].npitch && nt->npitch && s->notes[i - 1].pitch[0] == nt->pitch[0]);
        if (tied_in) continue;
        int dur = nt->dur;
        for (int j = i; j + 1 < s->nnotes && s->notes[j].tie_next && s->notes[j + 1].npitch && s->notes[j + 1].pitch[0] == nt->pitch[0]; j++) dur += s->notes[j + 1].dur;
        int np = play_spans_perf(sp, nsp, nt->start, pt, 256);
        for (int r = 0; r < np; r++)
            for (int k = 0; k < nt->npitch; k++) {
                ev[n].tick = pt[r]; ev[n].b[0] = 0x90; ev[n].b[1] = nt->pitch[k]; ev[n].b[2] = 90; ev[n].n = 3; n++;
                ev[n].tick = pt[r] + dur - 1; ev[n].b[0] = 0x80; ev[n].b[1] = nt->pitch[k]; ev[n].b[2] = 0; ev[n].n = 3; n++;
            }
    }
    write_track(f, ev, n, 0, 0, s->tempo, "Melody (piano)");
    if (nchords) {
        n = 0;
        for (int i = 0; i < nchords; i++) {
            int np = play_spans_perf(sp, nsp, chord_tick[i], pt, 256);
            for (int r = 0; r < np; r++)
                for (int k = 0; k < 6; k++) {
                    if (vm[i][k] <= 0) continue;
                    ev[n].tick = pt[r] + k * 12; ev[n].b[0] = 0x91; ev[n].b[1] = vm[i][k]; ev[n].b[2] = 70; ev[n].n = 3; n++;
                    ev[n].tick = pt[r] + chord_len[i] - 1; ev[n].b[0] = 0x81; ev[n].b[1] = vm[i][k]; ev[n].b[2] = 0; ev[n].n = 3; n++;
                }
        }
        write_track(f, ev, n, 25, 1, 0, "Chords (acoustic guitar)");
    }
    if (s->nacc) {
        n = 0;
        for (int i = 0; i < s->nacc; i++) {
            int np = play_spans_perf(sp, nsp, s->acc[i].start, pt, 256);
            for (int r = 0; r < np; r++)
                for (int k = 0; k < s->acc[i].npitch; k++) {
                    ev[n].tick = pt[r]; ev[n].b[0] = 0x92; ev[n].b[1] = s->acc[i].pitch[k]; ev[n].b[2] = 60; ev[n].n = 3; n++;
                    ev[n].tick = pt[r] + s->acc[i].dur - 1; ev[n].b[0] = 0x82; ev[n].b[1] = s->acc[i].pitch[k]; ev[n].b[2] = 0; ev[n].n = 3; n++;
                }
        }
        write_track(f, ev, n, 0, 2, 0, "Piano accompaniment");
    }
    free(sp);
    free(ev);
    fclose(f);
    return 1;
}

/* ---------------- WAV ---------------- */

int wav_write(const char *path, const float *st, int frames, int rate) {
    FILE *f = sc_fopen(path, "wb");
    if (!f) return 0;
    unsigned data = frames * 4;
    #define W32(v) do { unsigned _v = (v); fputc(_v, f); fputc(_v >> 8, f); fputc(_v >> 16, f); fputc(_v >> 24, f); } while (0)
    #define W16(v) do { unsigned _v = (v); fputc(_v, f); fputc(_v >> 8, f); } while (0)
    fputs("RIFF", f); W32(36 + data); fputs("WAVEfmt ", f); W32(16); W16(1); W16(2); W32(rate); W32(rate * 4); W16(4); W16(16);
    fputs("data", f); W32(data);
    for (int i = 0; i < frames * 2; i++) {
        float v = st[i]; if (v > 1) v = 1; if (v < -1) v = -1;
        short x = (short)(v * 32767); W16((unsigned short)x);
    }
    fclose(f);
    return 1;
}

/* ---------------- MusicXML ---------------- */

static void xml_type(int dur, const char **type, int *dots) {
    static const struct { int t; const char *n; } T[] = {
        {1920, "whole"}, {960, "half"}, {480, "quarter"}, {240, "eighth"}, {120, "16th"}, {60, "32nd"}};
    *dots = 0; *type = "quarter";
    for (int i = 0; i < 6; i++) {
        if (dur == T[i].t) { *type = T[i].n; return; }
        if (dur == T[i].t * 3 / 2) { *type = T[i].n; *dots = 1; return; }
        if (dur == T[i].t * 7 / 4) { *type = T[i].n; *dots = 2; return; }
    }
    for (int i = 0; i < 6; i++) if (dur >= T[i].t) { *type = T[i].n; return; }
}

static char xml_volta_n[32];

int musicxml_write(const Score *s, const char *path, const ScChord *chords, const int *chord_tick, int nchords) {
    FILE *f = sc_fopen(path, "w");
    if (!f) return 0;
    int flats = key_prefers_flats(s);
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 4.0 Partwise//EN\" \"http://www.musicxml.org/dtds/partwise.dtd\">\n"
               "<score-partwise version=\"4.0\">\n<work><work-title>%s</work-title></work>\n"
               "<part-list><score-part id=\"P1\"><part-name>Melody</part-name></score-part></part-list>\n<part id=\"P1\">\n",
            s->title[0] ? s->title : "Untitled");
    int ni = 0, ci = 0;
    for (int m = 0; m < s->nmeasures; m++) {
        int a = s->mstart[m], b = (m + 1 < s->nmeasures) ? s->mstart[m + 1] : 1 << 30;
        fprintf(f, "<measure number=\"%d\"%s>\n", m + 1, (m == 0 && s->pickup) ? " implicit=\"yes\"" : "");
        int volta, jump, al, mf = score_measure_flags(s, m, &volta, &jump, &al);
        if (mf & MF_VOLTA_START) {
            /* "1, 2" style ending numbers from the pass mask */
            xml_volta_n[0] = 0;
            for (int v = 0; v < 9; v++) if (volta & (1 << v)) snprintf(xml_volta_n + strlen(xml_volta_n), sizeof xml_volta_n - strlen(xml_volta_n), "%s%d", xml_volta_n[0] ? ", " : "", v + 1);
        }
        if (mf & (MF_REPEAT_START | MF_VOLTA_START)) {
            fprintf(f, "<barline location=\"left\">");
            if (mf & MF_REPEAT_START) fprintf(f, "<bar-style>heavy-light</bar-style>");
            if (mf & MF_VOLTA_START) fprintf(f, "<ending number=\"%s\" type=\"start\">%s.</ending>", xml_volta_n, xml_volta_n);
            if (mf & MF_REPEAT_START) fprintf(f, "<repeat direction=\"forward\"/>");
            fprintf(f, "</barline>\n");
        }
        if (mf & MF_SEGNO) fprintf(f, "<direction placement=\"above\"><direction-type><segno/></direction-type><sound segno=\"s1\"/></direction>\n");
        if (mf & MF_CODA) fprintf(f, "<direction placement=\"above\"><direction-type><coda/></direction-type><sound coda=\"c1\"/></direction>\n");
        if (m == 0)
            fprintf(f, "<attributes><divisions>%d</divisions><key><fifths>%d</fifths><mode>%s</mode></key>"
                       "<time><beats>%d</beats><beat-type>%d</beat-type></time><clef><sign>G</sign><line>2</line></clef></attributes>\n"
                       "<direction placement=\"above\"><sound tempo=\"%d\"/></direction>\n",
                    TPQ, s->key_fifths, s->key_minor ? "minor" : "major", s->ts_num, s->ts_den, s->tempo);
        while (ni < s->nnotes && s->notes[ni].start < b) {
            const Note *n = &s->notes[ni];
            while (ci < nchords && chord_tick[ci] <= n->start) {
                if (chords[ci].root >= 0) {
                    static const char *kinds[Q_COUNT] = {"major","minor","dominant","minor-seventh","major-seventh","suspended-fourth",
                        "suspended-second","diminished","augmented","major-sixth","minor-sixth","major","dominant-ninth",
                        "half-diminished","diminished-seventh","suspended-fourth","minor-ninth","major-ninth","power"};
                    const char *rn = pc_name(chords[ci].root, flats);
                    fprintf(f, "<harmony><root><root-step>%c</root-step>", rn[0]);
                    if (rn[1] == '#') fprintf(f, "<root-alter>1</root-alter>"); else if (rn[1] == 'b') fprintf(f, "<root-alter>-1</root-alter>");
                    fprintf(f, "</root><kind text=\"%s\">%s</kind>", chord_quality[chords[ci].quality].suffix, kinds[chords[ci].quality]);
                    if (chords[ci].quality == Q_ADD9) fprintf(f, "<degree><degree-value>9</degree-value><degree-alter>0</degree-alter><degree-type>add</degree-type></degree>");
                    fprintf(f, "</harmony>\n");
                }
                ci++;
            }
            const char *type; int dots;
            xml_type(n->dur, &type, &dots);
            int np = n->npitch ? n->npitch : 1;
            for (int k = 0; k < np; k++) {
                fprintf(f, "<note>%s", k ? "<chord/>" : "");
                if (!n->npitch) fprintf(f, "<rest/>");
                else {
                    int p = n->pitch[k];
                    const char *nm = pc_name(p, flats);
                    fprintf(f, "<pitch><step>%c</step>", nm[0]);
                    if (nm[1] == '#') fprintf(f, "<alter>1</alter>"); else if (nm[1] == 'b') fprintf(f, "<alter>-1</alter>");
                    fprintf(f, "<octave>%d</octave></pitch>", p / 12 - 1);
                }
                fprintf(f, "<duration>%d</duration>", n->dur);
                if (n->tie_next) fprintf(f, "<tie type=\"start\"/>");
                fprintf(f, "<type>%s</type>", type);
                for (int d = 0; d < dots; d++) fprintf(f, "<dot/>");
                if (n->tie_next) fprintf(f, "<notations><tied type=\"start\"/></notations>");
                fprintf(f, "</note>\n");
            }
            ni++;
        }
        (void)a;
        if (mf & MF_FINE) fprintf(f, "<direction placement=\"below\"><direction-type><words font-style=\"italic\">Fine</words></direction-type><sound fine=\"yes\"/></direction>\n");
        if (mf & MF_TOCODA) fprintf(f, "<direction placement=\"above\"><direction-type><words>To Coda</words></direction-type><sound tocoda=\"c1\"/></direction>\n");
        if (mf & MF_JUMP) {
            static const char *alw[] = {"", " al Fine", " al Coda"};
            fprintf(f, "<direction placement=\"above\"><direction-type><words font-style=\"italic\">%s%s</words></direction-type><sound %s=\"%s\"/></direction>\n",
                    jump == RM_DC ? "D.C." : "D.S.", alw[al >= 0 && al <= 2 ? al : 0], jump == RM_DC ? "dacapo" : "dalsegno", jump == RM_DC ? "yes" : "s1");
        }
        if (mf & (MF_REPEAT_END | MF_VOLTA_END)) {
            fprintf(f, "<barline location=\"right\">");
            if (mf & MF_REPEAT_END) fprintf(f, "<bar-style>light-heavy</bar-style>");
            if (mf & MF_VOLTA_END) fprintf(f, "<ending number=\"%s\" type=\"%s\"/>", xml_volta_n, (mf & MF_REPEAT_END) ? "stop" : "discontinue");
            if (mf & MF_REPEAT_END) fprintf(f, "<repeat direction=\"backward\"/>");
            fprintf(f, "</barline>\n");
        }
        fprintf(f, "</measure>\n");
    }
    fprintf(f, "</part>\n</score-partwise>\n");
    fclose(f);
    return 1;
}

/* ---------------- LilyPond (test engraving) ---------------- */

static void ly_pitch(FILE *f, int p, int flats) {
    static const char *S[12] = {"c","cis","d","dis","e","f","fis","g","gis","a","ais","b"};
    static const char *F[12] = {"c","des","d","ees","e","f","ges","g","aes","a","bes","b"};
    fputs((flats ? F : S)[p % 12], f);
    int oct = p / 12 - 1;   /* c' is C4 */
    for (int o = 3; o < oct; o++) fputc('\'', f);
    for (int o = oct; o < 3; o++) fputc(',', f);
}

/* write a duration, splitting into tied pieces when needed; 'what' prints the pitch (or r/s) */
static int ly_dur_piece(int dur, char *out) {
    static const int base[] = {1920, 960, 480, 240, 120, 60};
    static const char *nm[] = {"1", "2", "4", "8", "16", "32"};
    for (int i = 0; i < 6; i++) {
        if (dur >= base[i] * 7 / 4 && i < 5 && dur >= base[i] * 7 / 4) { if (dur == base[i] * 7 / 4) { sprintf(out, "%s..", nm[i]); return base[i] * 7 / 4; } }
        if (dur >= base[i] * 3 / 2 && i < 5) { sprintf(out, "%s.", nm[i]); return base[i] * 3 / 2; }
        if (dur >= base[i]) { sprintf(out, "%s", nm[i]); return base[i]; }
    }
    sprintf(out, "32"); return 60;
}

static void ly_event(FILE *f, const Note *n, int flats, int dur, int is_chordname, const ScChord *ch, int tie_after) {
    int first = 1;
    while (dur > 0) {
        char d[8]; int used = ly_dur_piece(dur, d);
        if (is_chordname) {
            if (!ch || ch->root < 0 || !first) fprintf(f, "s%s ", d);
            else {
                static const char *mods[Q_COUNT] = {"", ":m", ":7", ":m7", ":maj7", ":sus4", ":sus2", ":dim", ":aug", ":6", ":m6",
                    ":5.9", ":9", ":m7.5-", ":dim7", ":sus4.7", ":m9", ":maj9", ":1.5"};
                static const char *R[12] = {"c","cis","d","ees","e","f","fis","g","aes","a","bes","b"};
                static const char *RF[12] = {"c","des","d","ees","e","f","ges","g","aes","a","bes","b"};
                fprintf(f, "%s%s%s", (flats ? RF : R)[ch->root], d, mods[ch->quality]);
                if (ch->bass >= 0) fprintf(f, "/%s", (flats ? RF : R)[ch->bass]);
                fputc(' ', f);
            }
        } else if (!n->npitch) fprintf(f, "r%s ", d);
        else {
            if (n->npitch > 1) { fputc('<', f); for (int k = 0; k < n->npitch; k++) { ly_pitch(f, n->pitch[k], flats); fputc(' ', f); } fputc('>', f); }
            else ly_pitch(f, n->pitch[0], flats);
            fputs(d, f);
            if (dur - used > 0 || tie_after) fputc('~', f);
            fputc(' ', f);
        }
        dur -= used; first = 0;
    }
}

/* road-map marks at the start of measure m (skip_bar: its repeat bar was already written) */
static void ly_marks_start(FILE *f, const Score *s, int m, int skip_bar) {
    int v, j, a, fl = score_measure_flags(s, m, &v, &j, &a);
    if ((fl & MF_REPEAT_START) && !skip_bar) fputs("\\bar \".|:\" ", f);
    if (fl & MF_SEGNO) fputs("\\mark \\markup { \\musicglyph \"scripts.segno\" } ", f);
    if (fl & MF_VOLTA_START) {
        char t[32] = ""; for (int b = 0; b < 9; b++) if (v & (1 << b)) { char x[4]; sprintf(x, "%d.", b + 1); strcat(t, x); }
        fprintf(f, "\\set Score.repeatCommands = #'((volta \"%s\")) ", t);
    }
}

/* marks at the end of measure m; returns 1 when a repeat-start bar for the next measure was written */
static int ly_marks_end(FILE *f, const Score *s, int m) {
    int v, j, a, fl = score_measure_flags(s, m, &v, &j, &a), wrote_start = 0;
    const char *txt = NULL;
    if (fl & MF_TOCODA) txt = "To Coda";
    if (fl & MF_FINE) txt = "Fine";
    if (fl & MF_JUMP) txt = j == RM_DC ? (a == AL_FINE ? "D.C. al Fine" : a == AL_CODA ? "D.C. al Coda" : "D.C.")
                                       : (a == AL_FINE ? "D.S. al Fine" : a == AL_CODA ? "D.S. al Coda" : "D.S.");
    if (txt) fprintf(f, "\\once \\override Score.RehearsalMark.break-visibility = #begin-of-line-invisible "
                        "\\once \\override Score.RehearsalMark.self-alignment-X = #RIGHT \\mark \\markup { \\small \\italic \"%s\" } ", txt);
    if (fl & MF_VOLTA_END) fputs("\\set Score.repeatCommands = #'((volta #f)) ", f);
    int next_rs = 0;
    if (m + 1 < s->nmeasures) { int v2, j2, a2; next_rs = (score_measure_flags(s, m + 1, &v2, &j2, &a2) & MF_REPEAT_START) != 0; }
    if (fl & MF_REPEAT_END) { fputs(next_rs ? "\\bar \":|.|:\" " : "\\bar \":|.\" ", f); wrote_start = next_rs; }
    return wrote_start;
}

static void ly_notes(FILE *f, const Score *s, int flats, int tab) {
    int ml = score_measure_len(s);
    (void)tab;
    if (s->pickup) { char d[8]; ly_dur_piece(s->pickup, d); fprintf(f, "\\partial %s ", d); }
    int cur = -1, skip_bar = 0;
    for (int i = 0; i < s->nnotes; i++) {
        const Note *n = &s->notes[i];
        if (n->measure != cur) {
            if (cur >= 0) { skip_bar = ly_marks_end(f, s, cur); fputs("|\n  ", f); }
            cur = n->measure;
            ly_marks_start(f, s, cur, skip_bar);
            skip_bar = 0;
        }
        /* split notes that cross a bar line */
        int a = n->start, b = n->start + n->dur;
        int m = n->measure;
        int first_in_measure = (i == 0 || s->notes[i - 1].measure != n->measure);
        while (a < b) {
            int mend = (m + 1 < s->nmeasures) ? s->mstart[m + 1] : a + ml * 8;
            int e = b < mend ? b : mend;
            ly_event(f, n, flats, e - a, 0, NULL, (e < b) || n->tie_next);
            if (first_in_measure && a == n->start) {
                /* the coda sign goes on the first note of the coda (a \mark there would clash
                   with a jump text at the same bar line) */
                int v, j, al, fl = score_measure_flags(s, n->measure, &v, &j, &al);
                if (fl & MF_CODA) fputs("^\\markup { \\musicglyph \"scripts.coda\" } ", f);
            }
            a = e; m++;
        }
    }
    if (cur >= 0) {
        int v, j, a, fl = score_measure_flags(s, cur, &v, &j, &a);
        ly_marks_end(f, s, cur);
        if (!(fl & MF_REPEAT_END)) fputs("\\bar \"|.\"", f);
    }
    fputs("\n", f);
}

int lilypond_write(const Score *s, const char *path, int style) {
    FILE *f = sc_fopen(path, "w");
    if (!f) return 0;
    int flats = s->key_fifths < 0;
    int tonic = s->key_tonic >= 0 ? s->key_tonic : fifths_to_major_tonic(s->key_fifths);
    static const char *KS[12] = {"c","cis","d","ees","e","f","fis","g","aes","a","bes","b"};
    static const char *KF[12] = {"c","des","d","ees","e","f","ges","g","aes","a","bes","b"};
    const char *kn = (s->key_fifths >= 6) ? (const char *[]){"c","cis","d","dis","e","eis","fis","g","gis","a","ais","b"}[tonic]
                   : (flats ? KF[tonic] : KS[tonic]);
    fprintf(f, "\\version \"2.24.0\"\n\\header { title = \"%s\" tagline = ##f }\n", s->title);
    if (style == 6) fputs("\\include \"predefined-guitar-fretboards.ly\"\n", f);
    fprintf(f, "\\paper { indent = 0 }\n");
    fprintf(f, "melody = {\n  \\key %s \\%s \\time %d/%d %s\n  ", kn, s->key_minor ? "minor" : "major", s->ts_num, s->ts_den,
            (style == 4 || style == 2 || style == 3) ? "\\numericTimeSignature" : "");
    ly_notes(f, s, flats, 0);
    fputs("}\n", f);
    if (style == 1 || style == 6) {
        fputs("harm = \\chordmode {\n  ", f);
        int ml = score_measure_len(s);
        if (s->pickup) { char d[8]; ly_dur_piece(s->pickup, d); fprintf(f, "\\partial %s ", d); }
        int t = 0;
        for (int i = 0; i < s->nchords; i++) {
            const ChordSym *c = &s->chords[i];
            if (c->start > t) { Note dummy = {0}; ly_event(f, &dummy, flats, c->start - t, 1, NULL, 0); t = c->start; }
            int end = (i + 1 < s->nchords) ? s->chords[i + 1].start : s->end_tick;
            if (end <= t) end = t + ml;
            /* split at bar lines so durations stay simple */
            while (t < end) {
                int m = 0; while (m + 1 < s->nmeasures && s->mstart[m + 1] <= t) m++;
                int mend = (m + 1 < s->nmeasures) ? s->mstart[m + 1] : end;
                int e = end < mend ? end : mend;
                Note dummy = {0};
                ly_event(f, &dummy, flats, e - t, 1, (t == c->start) ? &c->chord : NULL, 0);
                t = e;
            }
        }
        fputs("\n}\n", f);
    }
    if (style == 5) {
        /* a simple piano accompaniment from the chord symbols: right hand plays the chord on
           every beat, left hand the root, like the piano part under a song */
        int beat = TPQ * 4 / (s->ts_den ? s->ts_den : 4);
        if (s->ts_den == 8 && s->ts_num % 3 == 0) beat = TPQ * 3 / 2;
        for (int hand = 0; hand < 2; hand++) {
            fprintf(f, "%s = {\n  \\key %s \\%s \\time %d/%d \\numericTimeSignature ", hand ? "pianoLH" : "pianoRH", kn,
                    s->key_minor ? "minor" : "major", s->ts_num, s->ts_den);
            if (s->pickup) { char d[8]; ly_dur_piece(s->pickup, d); fprintf(f, "\\partial %s ", d); }
            for (int m = 0; m < s->nmeasures; m++) {
                int a = s->mstart[m], b = m + 1 < s->nmeasures ? s->mstart[m + 1] : s->end_tick;
                for (int t = a; t < b; t += beat) {
                    int len = (t + beat <= b) ? beat : b - t;
                    const ScChord *c = NULL;
                    for (int i = 0; i < s->nchords; i++) if (s->chords[i].start <= t) c = &s->chords[i].chord;
                    Note n; memset(&n, 0, sizeof n);
                    if (c && c->root >= 0) {
                        if (hand == 0) { int pcs[8], np = chord_pcs(c, pcs); for (int k = 0; k < np && k < 4; k++) n.pitch[n.npitch++] = 60 + pcs[k]; }
                        else { n.npitch = 1; n.pitch[0] = 36 + c->root; }
                    }
                    ly_event(f, &n, flats, len, 0, NULL, 0);
                }
                fputs("|\n  ", f);
            }
            fputs("\\bar \"|.\"\n}\n", f);
        }
    }
    fputs("\\score {\n  <<\n", f);
    if (style == 1 || style == 6) fputs("    \\new ChordNames \\harm\n", f);
    if (style == 6) fputs("    \\new FretBoards \\harm\n", f);   /* chord diagrams under the names, as in song books */
    if (style == 2) {
        fputs("    \\new StaffGroup <<\n      \\new Staff { \\clef \"treble_8\" \\melody }\n"
              "      \\new TabStaff { \\melody }\n    >>\n", f);
    } else if (style == 3) {
        fputs("    \\new TabStaff { \\melody }\n", f);
    } else if (style == 5) {
        fputs("    \\new Staff \\with { instrumentName = \"Voice\" } { \\clef treble \\melody }\n"
              "    \\new PianoStaff \\with { instrumentName = \"Piano\" } <<\n"
              "      \\new Staff { \\clef treble \\pianoRH }\n      \\new Staff { \\clef bass \\pianoLH }\n    >>\n", f);
    } else {
        fputs("    \\new Staff { \\clef treble \\melody }\n", f);
    }
    fputs("  >>\n  \\layout { }\n}\n", f);
    fclose(f);
    return 1;
}
