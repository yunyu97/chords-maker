/* report.c - human-readable and JSON output */
#include "util.h"
#include "report.h"
#include "omr.h"
#include <stdlib.h>
#include <string.h>

static const char *SRC_NAMES[] = {"none", "ABC", "staff notation", "guitar TAB", "jianpu (numbered notation)", "chord sheet"};

void key_name(const Score *s, char *out) {
    if (s->key_tonic < 0) { strcpy(out, "unknown"); return; }
    sprintf(out, "%s %s", pc_name(s->key_tonic, key_prefers_flats(s)), s->key_minor ? "minor" : "major");
}

static void slot_names(const Score *s, const Suggestion *g, const ChordSlot *sl, char *out) {
    int fl = key_prefers_flats(s);
    char a[24], b[24];
    chord_name(&sl->sounding, a, fl);
    if (g->capo && sl->sounding.root >= 0) {
        chord_name(&sl->shape, b, 0);
        sprintf(out, "%s(%s)", b, a);
    } else strcpy(out, a);
}

void report_print(FILE *f, const Score *s, const Suggestion sg[NLEVELS], const GuitarDB *db,
                  int only, int diagrams, int shownotes) {
    char k[32]; key_name(s, k);
    int fl = key_prefers_flats(s);
    fprintf(f, "Title:     %s\n", s->title[0] ? s->title : "(untitled)");
    fprintf(f, "Read as:   %s\n", SRC_NAMES[s->src]);
    if (s->src == SRC_STAFF || s->src == SRC_ABC || (s->src == SRC_TAB && s->key_fifths))
        fprintf(f, "Key:       %s (key signature: %d %s)\n", k, abs(s->key_fifths), s->key_fifths < 0 ? "flats" : "sharps");
    else fprintf(f, "Key:       %s\n", k);
    fprintf(f, "Time:      %d/%d%s%s, %d measures%s, tempo %d\n", s->ts_num, s->ts_den, s->ts_found ? "" : " (inferred)",
            s->meter_changes ? " (the time signature changes on the way)" : "",
            s->nmeasures, s->pickup ? " (with pickup)" : "", s->tempo);
    int nn = 0; for (int i = 0; i < s->nnotes; i++) if (s->notes[i].npitch) nn++;
    fprintf(f, "Notes:     %d notes, %d rests, %d printed chord symbols\n", nn, s->nnotes - nn, s->nchords);
    if (s->bars_bad) fprintf(f, "Checked:   %d measure%s did not add up; %d corrected by reading %s again\n", s->bars_bad, s->bars_bad == 1 ? "" : "s", s->bars_fixed, s->bars_bad == 1 ? "it" : "them");
    if (s->sheet_capo) fprintf(f, "Capo:      the printed chords are shapes for a capo on fret %d\n", s->sheet_capo);
    if (s->nacc) fprintf(f, "Piano:     %d accompaniment chords/notes (used as harmony, not as the melody)\n", s->nacc);
    {
        /* the order of playing, as measure numbers, when it is not simply 1..n */
        int ws[1024], wl[1024], n = score_play_segments(s, ws, wl, 1024), straight = n == s->nmeasures;
        for (int i = 0; straight && i < n; i++) if (ws[i] != s->mstart[i]) straight = 0;
        if (!straight) {
            fprintf(f, "Order:     ");
            for (int i = 0; i < n; i++) { int m = 0; while (m + 1 < s->nmeasures && s->mstart[m + 1] <= ws[i]) m++; fprintf(f, "%s%d", i ? " " : "", m + 1); }
            fprintf(f, "  (%d measures played)\n", n);
        }
    }
    if (s->warnings[0]) fprintf(f, "Warnings:\n%s", s->warnings);
    if (getenv("SC_DEBUG")) for (int i = 0; i < s->nplines; i++)
        fprintf(f, "  line %d: page %d y %.0f..%.0f, %d anchors, ticks %d..%d, x %.0f..%.0f\n", i, s->plines[i].page, s->plines[i].y0, s->plines[i].y1,
                s->plines[i].n, s->plines[i].t[0], s->plines[i].t[s->plines[i].n - 1], s->plines[i].x[0], s->plines[i].x[s->plines[i].n - 1]);
    if (shownotes) {
        int m = -1;
        for (int i = 0; i < s->nnotes; i++) {
            const Note *n = &s->notes[i];
            if (n->measure != m) {
                m = n->measure; fprintf(f, "\n  m%-3d ", m + 1);
                if (getenv("SC_DEBUG") && n->box.page >= 0) fprintf(f, "@p%d %d,%d ", n->box.page + 1, n->box.x, n->box.y);
            }
            if (!n->npitch) fprintf(f, "r");
            for (int j = 0; j < n->npitch; j++) { char nm[8]; midi_name(n->pitch[j], nm, fl); fprintf(f, "%s%s", j ? "+" : "", nm); }
            fprintf(f, "/%g%s ", n->dur / (double)TPQ, n->tie_next ? "~" : "");
        }
        fprintf(f, "\n");
        if (s->nacc) {
            fprintf(f, "  piano part:");
            for (int i = 0; i < s->nacc; i++) {
                fprintf(f, " %g:", s->acc[i].start / (double)TPQ);
                for (int j = 0; j < s->acc[i].npitch; j++) { char nm[8]; midi_name(s->acc[i].pitch[j], nm, fl); fprintf(f, "%s%s", j ? "+" : "", nm); }
            }
            fprintf(f, "\n");
        }
        if (s->nchords) {
            fprintf(f, "  printed chords:");
            for (int i = 0; i < s->nchords; i++) { char nm[24]; chord_name(&s->chords[i].chord, nm, fl); fprintf(f, " %s@%g", nm, s->chords[i].start / (double)TPQ); }
            fprintf(f, "\n");
        }
    }
    for (int l = 0; l < NLEVELS; l++) {
        if (only >= 0 && l != only) continue;
        const Suggestion *g = &sg[l];
        fprintf(f, "\n== %s chords ==", level_name[l]);
        if (l == LEVEL_EASY) fprintf(f, "  (open chords only)");
        if (l == LEVEL_NORMAL) fprintf(f, "  (barre chords allowed)");
        if (l == LEVEL_HARD) fprintf(f, "  (best match)");
        fprintf(f, "\n");
        if (g->capo) fprintf(f, "Capo on fret %d: play the shapes shown first; the sounding chord is in brackets.\n", g->capo);
        /* one line per 4 measures */
        int si = 0;
        for (int m = 0; m < s->nmeasures; m++) {
            if (m % 4 == 0) fprintf(f, "%s m%-3d |", m ? "\n" : "", m + 1);
            int a = s->mstart[m], b = m + 1 < s->nmeasures ? s->mstart[m + 1] : s->end_tick + 1;
            int any = 0;
            char cell[96] = "";
            for (; si < g->nslots && g->slots[si].start < b; si++) {
                if (g->slots[si].start < a) continue;
                char nm[48]; slot_names(s, g, &g->slots[si], nm);
                if (any) strcat(cell, " ");
                strncat(cell, nm, sizeof cell - strlen(cell) - 1);
                any = 1;
            }
            if (!any) strcpy(cell, "%");
            fprintf(f, " %-14s|", cell);
        }
        fprintf(f, "\n");
        if (diagrams) {
            /* unique shapes, printed side by side */
            ScChord uniq[64]; int nu = 0, vidx[64];
            for (int i = 0; i < g->nslots && nu < 64; i++) {
                if (g->slots[i].shape.root < 0) continue;
                int dup = 0;
                for (int j = 0; j < nu; j++) if (uniq[j].root == g->slots[i].shape.root && uniq[j].quality == g->slots[i].shape.quality) dup = 1;
                if (!dup) { vidx[nu] = g->slots[i].voicing; uniq[nu++] = g->slots[i].shape; }
            }
            for (int base = 0; base < nu; base += 6) {
                char d[6][512]; char *lines[6][10]; int nl[6] = {0};
                int cnt = nu - base < 6 ? nu - base : 6;
                for (int j = 0; j < cnt; j++) {
                    char nm[24]; chord_name(&uniq[base + j], nm, g->capo ? 0 : fl);
                    const Voicing *v = guitar_voicing(db, uniq[base + j].root, uniq[base + j].quality, vidx[base + j]);
                    char title[48]; sprintf(title, "%s %s", nm, v ? (v->open ? "" : v->barre ? "(barre)" : "") : "");
                    guitar_diagram_text(v, title, d[j]);
                    char *p = d[j];
                    while (*p && nl[j] < 10) { lines[j][nl[j]++] = p; char *e = strchr(p, '\n'); if (!e) break; *e = 0; p = e + 1; }
                }
                int maxl = 0; for (int j = 0; j < cnt; j++) if (nl[j] > maxl) maxl = nl[j];
                fprintf(f, "\n");
                for (int r = 0; r < maxl; r++) {
                    for (int j = 0; j < cnt; j++) fprintf(f, "  %-15s", r < nl[j] ? lines[j][r] : "");
                    fprintf(f, "\n");
                }
            }
        }
    }
}

static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') { fputc('\\', f); fputc(*s, f); }
        else if ((unsigned char)*s < 0x20) fprintf(f, "\\u%04x", *s);
        else fputc(*s, f);
    }
    fputc('"', f);
}

int report_json(const char *path, const Score *s, const Suggestion sg[NLEVELS], const GuitarDB *db) {
    FILE *f = sc_fopen(path, "w");
    if (!f) return 0;
    int fl = key_prefers_flats(s);
    fprintf(f, "{\n \"title\": "); json_str(f, s->title);
    fprintf(f, ",\n \"source\": \"%s\", \"key_fifths\": %d, \"key_tonic\": %d, \"key_minor\": %d, \"ts\": [%d, %d], \"ts_found\": %d, \"pickup\": %d, \"measures\": %d, \"tempo\": %d,\n",
            SRC_NAMES[s->src], s->key_fifths, s->key_tonic, s->key_minor, s->ts_num, s->ts_den, s->ts_found, s->pickup, s->nmeasures, s->tempo);
    fprintf(f, " \"notes\": [");
    for (int i = 0; i < s->nnotes; i++) {
        const Note *n = &s->notes[i];
        fprintf(f, "%s\n  {\"t\": %d, \"d\": %d, \"m\": %d, \"p\": [", i ? "," : "", n->start, n->dur, n->measure);
        for (int k = 0; k < n->npitch; k++) fprintf(f, "%s%d", k ? ", " : "", n->pitch[k]);
        fprintf(f, "], \"tie\": %d}", n->tie_next);
    }
    fprintf(f, "],\n \"printed_chords\": [");
    for (int i = 0; i < s->nchords; i++) {
        char nm[24]; chord_name(&s->chords[i].chord, nm, fl);
        fprintf(f, "%s{\"t\": %d, \"name\": ", i ? ", " : "", s->chords[i].start); json_str(f, nm);
        fprintf(f, ", \"root\": %d, \"quality\": %d}", s->chords[i].chord.root, s->chords[i].chord.quality);
    }
    fprintf(f, "],\n \"levels\": {");
    for (int l = 0; l < NLEVELS; l++) {
        const Suggestion *g = &sg[l];
        fprintf(f, "%s\n  \"%s\": {\"capo\": %d, \"chords\": [", l ? "," : "", level_name[l], g->capo);
        for (int i = 0; i < g->nslots; i++) {
            const ChordSlot *sl = &g->slots[i];
            char a[24], b[24]; chord_name(&sl->sounding, a, fl); chord_name(&sl->shape, b, 0);
            const Voicing *v = guitar_voicing(db, sl->shape.root, sl->shape.quality, sl->voicing);
            fprintf(f, "%s\n    {\"t\": %d, \"len\": %d, \"sounding\": ", i ? "," : "", sl->start, sl->len); json_str(f, a);
            fprintf(f, ", \"shape\": "); json_str(f, b);
            fprintf(f, ", \"root\": %d, \"quality\": %d, \"kind\": \"%s\", \"fit\": %.3f", sl->sounding.root, sl->sounding.quality, voicing_kind(v), sl->fit);
            if (v) { fprintf(f, ", \"frets\": ["); for (int k = 0; k < 6; k++) fprintf(f, "%s%d", k ? "," : "", v->frets[k] > 0 ? v->frets[k] + v->base_fret - 1 : v->frets[k]); fprintf(f, "]"); }
            fprintf(f, "}");
        }
        fprintf(f, "]}");
    }
    fprintf(f, "\n }\n}\n");
    fclose(f);
    return 1;
}
