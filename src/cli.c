/* cli.c - command-line front end.
 *
 *   chords-maker-cli [options] <score.png|.jpg|.pdf|.abc>
 */
#include "score.h"
#include "formats.h"
#include "theory.h"
#include "sheet.h"
#include "strum.h"
#include "pick.h"
#include "guitar.h"
#include "player.h"
#include "omr.h"
#include "util.h"
#include "report.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void) {
    puts("Chords Maker - read sheet music, play it, and suggest acoustic-guitar chords\n"
         "\n"
         "usage: chords-maker-cli [options] <file>\n"
         "  <file>               a score image (.png .jpg .bmp), a PDF, or an ABC tune (.abc)\n"
         "  --type T             what the page shows: auto (default), staff, tab, jianpu, chords\n"
         "  --level L            easy, normal, difficult or all (default all)\n"
         "  --grain G            chord changes per: auto (default), measure, half, beat\n"
         "  --diagrams           print chord fingering diagrams\n"
         "  --notes              print the recognised notes\n"
         "  --ignore-printed     ignore chord symbols printed in the score\n"
         "  --transpose N        transpose by N semitones before suggesting chords\n"
         "  --strum P            how the chords are strummed: beats (default), folk, eighths,\n"
         "                       fingers (fingerstyle) or sheet (the picking printed on the sheet's TAB)\n"
         "  --rescan             read the page again in other ways to fill in measures that do not add up\n"
         "  --sheet FILE.png     write the page(s) with the suggested chords written above the music\n"
         "  --midi FILE          write a MIDI file (melody + chords of the chosen level)\n"
         "  --musicxml FILE      write MusicXML with chord symbols\n"
         "  --abc FILE           write ABC with chord symbols\n"
         "  --wav FILE           render the playback to a WAV file\n"
         "  --play               play the melody (and chords with --with-chords)\n"
         "  --with-chords        include the guitar chords when playing / rendering\n"
         "  --with-piano         include the score's piano accompaniment (if it has one) with the melody\n"
         "  --sf2 FILE           piano SoundFont to use\n"
         "  --tempo BPM          override the tempo\n"
         "  --json FILE          write the result as JSON (used by the test suite)\n");
}

int main(int argc, char **argv) {
    sc_utf8_args(&argc, &argv);
    const char *in = NULL, *midi = NULL, *mxl = NULL, *abc = NULL, *wav = NULL, *sf2 = NULL, *json = NULL;
    int level = -1, grain = GRAIN_AUTO, diagrams = 0, shownotes = 0, play = 0, withchords = 0, withpiano = 0, transpose = 0, tempo = 0;
    int notation = NOTATION_AUTO, ignore_printed = 0, rescan = 0, strum_kind = STRUM_BEATS;
    const char *sheet = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : "";
        if (!strcmp(a, "--level")) { i++; level = !strcmp(v, "easy") ? LEVEL_EASY : !strcmp(v, "normal") ? LEVEL_NORMAL : (!strcmp(v, "difficult") || !strcmp(v, "hard")) ? LEVEL_HARD : -1; }
        else if (!strcmp(a, "--grain")) { i++; grain = !strcmp(v, "measure") ? GRAIN_MEASURE : !strcmp(v, "half") ? GRAIN_HALF : !strcmp(v, "beat") ? GRAIN_BEAT : GRAIN_AUTO; }
        else if (!strcmp(a, "--type")) { i++; notation = !strcmp(v, "staff") ? NOTATION_STAFF : !strcmp(v, "tab") ? NOTATION_TAB : !strcmp(v, "jianpu") ? NOTATION_JIANPU : !strcmp(v, "chords") ? NOTATION_CHORDS : NOTATION_AUTO; }
        else if (!strcmp(a, "--diagrams")) diagrams = 1;
        else if (!strcmp(a, "--ignore-printed")) ignore_printed = 1;
        else if (!strcmp(a, "--notes")) shownotes = 1;
        else if (!strcmp(a, "--rescan")) rescan = 1;
        else if (!strcmp(a, "--strum")) { i++; strum_kind = strum_kind_parse(v); if (strum_kind < 0) { fprintf(stderr, "--strum: beats, folk, eighths, fingers or sheet\n"); return 2; } }
        else if (!strcmp(a, "--sheet")) { i++; sheet = v; }
        else if (!strcmp(a, "--transpose")) { i++; transpose = atoi(v); }
        else if (!strcmp(a, "--tempo")) { i++; tempo = atoi(v); }
        else if (!strcmp(a, "--midi")) { i++; midi = v; }
        else if (!strcmp(a, "--musicxml")) { i++; mxl = v; }
        else if (!strcmp(a, "--abc")) { i++; abc = v; }
        else if (!strcmp(a, "--wav")) { i++; wav = v; }
        else if (!strcmp(a, "--json")) { i++; json = v; }
        else if (!strcmp(a, "--sf2")) { i++; sf2 = v; }
        else if (!strcmp(a, "--play")) play = 1;
        else if (!strcmp(a, "--with-chords")) withchords = 1;
        else if (!strcmp(a, "--with-piano")) withpiano = 1;
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        else if (a[0] == '-' && a[1]) { fprintf(stderr, "unknown option %s\n", a); usage(); return 2; }
        else in = a;
    }
    if (!in) { usage(); return 2; }

    GuitarDB db;
    if (!guitar_load_default(&db, argv[0])) { fprintf(stderr, "cannot find chords-db-guitar.json (data folder)\n"); return 1; }

    Score s;
    char err[512] = "";
    if (!load_score_file(in, notation, &s, err, sizeof err)) { fprintf(stderr, "%s: %s\n", in, err[0] ? err : "nothing recognised"); return 1; }
    if (rescan) { char msg[256]; score_rescan(in, notation, &s, msg, sizeof msg); fprintf(stderr, "%s\n", msg); }
    if (tempo > 0) s.tempo = tempo;
    if (ignore_printed) s.nchords = 0;
    if (transpose) score_transpose(&s, transpose);
    theory_detect_key(&s, 0);

    Suggestion sg[NLEVELS];
    for (int l = 0; l < NLEVELS; l++) theory_suggest(&s, &db, l, grain, &sg[l]);

    report_print(stdout, &s, sg, &db, level, diagrams, shownotes);
    if (strum_kind >= STRUM_FINGERS) {
        /* fingerstyle: the first measures as TAB; x = a string of the held chord, a number = a fret */
        const Suggestion *g = &sg[level >= 0 ? level : LEVEL_NORMAL];
        if (strum_kind == STRUM_SHEET && !s.npicks) printf("\n(no picking is printed on this sheet: using the pattern)\n");
        printf("\n== fingerstyle ==  (%s; x = pluck this string of the chord, a number = this fret, ~ = roll, ^ = strum down, v = strum up)\n", strum_kind_name(strum_kind));
        int ms, me, unit = TPQ / 4;
        for (int m = 0; measure_span(&s, g, m, &ms, &me); m++) {
            Pluck pl[64];
            int n = pick_measure(&s, g, &db, strum_kind == STRUM_SHEET, m, pl, 64), w = (me - ms) / unit;
            if (w > 48) w = 48;
            printf(" m%d\n", m + 1);
            for (int str = 5; str >= 0; str--) {
                char row[128]; memset(row, '-', sizeof row);
                for (int k = 0; k < n; k++)
                    for (int q = 0; q < pl[k].n; q++) {
                        int at = pl[k].at / unit;
                        if (pl[k].str[q] != str || at >= w) continue;
                        if (pl[k].how) row[at * 2] = "x~^v"[pl[k].how];
                        else if (!pl[k].exact[q]) row[at * 2] = 'x';
                        else { if (pl[k].fret[q] > 9) { row[at * 2] = '1'; row[at * 2 + 1] = (char)('0' + pl[k].fret[q] % 10); } else row[at * 2] = (char)('0' + pl[k].fret[q]); }
                    }
                printf("  %c|%.*s|\n", "EADGBe"[str], w * 2, row);
            }
        }
    } else {
        /* how the guitar part is strummed: D = down stroke, U = up stroke, - = let ring */
        StrumPattern pat;
        strum_pattern(&s, strum_kind, &pat);
        printf("\n== strumming ==  (%s; D = down, U = up, - = let it ring; --strum beats|folk|eighths|fingers|sheet)\n count:", pat.name);
        for (int i = 0; i < pat.nslots; i++) printf(" %-2s", pat.count[i]);
        printf("\n strum:");
        for (int i = 0; i < pat.nslots; i++) printf(" %c ", pat.grid[i]);
        printf("\n");
    }
    if (json) report_json(json, &s, sg, &db);

    int out_level = level >= 0 ? level : LEVEL_NORMAL;
    const Suggestion *g = &sg[out_level];
    if (sheet) {
        int nw = sheet_png_write(&s, g, &db, sheet);
        if (nw) fprintf(stderr, "wrote %s%s (chords: %s level)\n", sheet, nw > 1 ? " and the following pages" : "", out_level == LEVEL_EASY ? "easy" : out_level == LEVEL_NORMAL ? "normal" : "difficult");
        else fprintf(stderr, "cannot write %s (no page image, or the font is missing)\n", sheet);
    }
    ScChord *ch = malloc(sizeof(ScChord) * (g->nslots + 1));
    int *tk = malloc(sizeof(int) * (g->nslots + 1)), *ln = malloc(sizeof(int) * (g->nslots + 1));
    int (*vm)[6] = calloc(g->nslots + 1, sizeof *vm);
    for (int i = 0; i < g->nslots; i++) {
        ch[i] = g->slots[i].sounding; tk[i] = g->slots[i].start; ln[i] = g->slots[i].len;
        const Voicing *v = guitar_voicing(&db, g->slots[i].shape.root, g->slots[i].shape.quality, g->slots[i].voicing);
        for (int k = 0; v && k < v->nmidi; k++) vm[i][k] = v->midi[k] + g->capo;
    }
    if (midi && !midi_write(&s, midi, tk, ln, (const int (*)[6])vm, g->nslots)) fprintf(stderr, "cannot write %s\n", midi);
    if (mxl && !musicxml_write(&s, mxl, ch, tk, g->nslots)) fprintf(stderr, "cannot write %s\n", mxl);
    if (abc && !abc_write(&s, abc, ch, tk, g->nslots)) fprintf(stderr, "cannot write %s\n", abc);
    if (wav || play) {
        Player *p = player_create(sf2, argv[0], 44100);
        player_set_strum(p, strum_kind);
        player_load(p, &s, g, &db, 1, withchords, withpiano, 1.0);
        fprintf(stderr, "voice: %s\n", player_voice_name(p));
        int frames;
        float *buf = player_render_all(p, &frames);
        if (wav && !wav_write(wav, buf, frames, 44100)) fprintf(stderr, "cannot write %s\n", wav);
        if (play) audio_play_blocking(buf, frames, 44100);
        free(buf);
        player_destroy(p);
    }
    free(ch); free(tk); free(ln); free(vm);
    for (int l = 0; l < NLEVELS; l++) suggestion_free(&sg[l]);
    score_free(&s);
    guitar_free(&db);
    return 0;
}
