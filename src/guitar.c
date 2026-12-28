/* guitar.c - load chords-db guitar.json (MIT licence, github.com/tombatossals/chords-db)
 * and choose playable voicings for each difficulty level. */
#include "guitar.h"
#include "cJSON.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *level_name[NLEVELS] = {"easy", "normal", "difficult"};

static const char *DB_KEYS[12] = {"C","Csharp","D","Eb","E","F","Fsharp","G","Ab","A","Bb","B"};

/* qualities allowed per level */
static int level_allows(int level, int q) {
    switch (level) {
    case LEVEL_EASY:   return q == Q_MAJ || q == Q_MIN || q == Q_7 || q == Q_M7 || q == Q_MAJ7 || q == Q_SUS2 || q == Q_SUS4;
    case LEVEL_NORMAL: return q == Q_MAJ || q == Q_MIN || q == Q_7 || q == Q_M7 || q == Q_MAJ7 || q == Q_SUS2 || q == Q_SUS4 || q == Q_DIM;
    default:           return 1;
    }
}

static char *read_all(const char *path) {
    FILE *f = sc_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc(n + 1);
    size_t got = fread(b, 1, n, f); b[got] = 0; fclose(f);
    return b;
}

int guitar_load(GuitarDB *db, const char *path) {
    memset(db, 0, sizeof *db);
    char *txt = (char *)sc_read_file(path, NULL);
    if (!txt) return 0;
    cJSON *root = cJSON_Parse(txt);
    free(txt);
    if (!root) return 0;
    cJSON *chords = cJSON_GetObjectItem(root, "chords");
    for (int k = 0; k < 12 && chords; k++) {
        cJSON *arr = cJSON_GetObjectItem(chords, DB_KEYS[k]);
        cJSON *ch;
        cJSON_ArrayForEach(ch, arr) {
            const char *suf = cJSON_GetStringValue(cJSON_GetObjectItem(ch, "suffix"));
            if (!suf) continue;
            int q = -1;
            for (int i = 0; i < Q_COUNT; i++) if (!strcmp(chord_quality[i].dbsuffix, suf)) { q = i; break; }
            if (q < 0) continue;
            cJSON *pos = cJSON_GetObjectItem(ch, "positions");
            int np = cJSON_GetArraySize(pos);
            VoicingList *vl = &db->list[k][q];
            vl->v = calloc(np ? np : 1, sizeof(Voicing));
            cJSON *p;
            cJSON_ArrayForEach(p, pos) {
                Voicing *v = &vl->v[vl->n];
                cJSON *fr = cJSON_GetObjectItem(p, "frets"), *fi = cJSON_GetObjectItem(p, "fingers");
                if (cJSON_GetArraySize(fr) != 6) continue;
                int maxf = 0, nopen = 0;
                for (int s = 0; s < 6; s++) {
                    v->frets[s] = cJSON_GetArrayItem(fr, s)->valueint;
                    v->fingers[s] = fi ? cJSON_GetArrayItem(fi, s)->valueint : 0;
                    if (v->frets[s] > maxf) maxf = v->frets[s];
                    if (v->frets[s] == 0) nopen++;
                }
                cJSON *bf = cJSON_GetObjectItem(p, "baseFret");
                v->base_fret = bf ? bf->valueint : 1;
                cJSON *ba = cJSON_GetObjectItem(p, "barres");
                v->barre = cJSON_GetArraySize(ba) > 0 ? cJSON_GetArrayItem(ba, 0)->valueint : 0;
                cJSON *mi = cJSON_GetObjectItem(p, "midi"), *m;
                cJSON_ArrayForEach(m, mi) if (v->nmidi < 6) v->midi[v->nmidi++] = m->valueint;
                if (v->nmidi == 0) {
                    static const int open_str[6] = {40, 45, 50, 55, 59, 64};
                    for (int s = 0; s < 6; s++)
                        if (v->frets[s] >= 0) v->midi[v->nmidi++] = open_str[s] + (v->frets[s] ? v->frets[s] + v->base_fret - 1 : 0);
                }
                v->open = (v->base_fret == 1 && v->barre == 0 && maxf <= 3 && nopen >= 1);
                vl->n++;
            }
        }
    }
    cJSON_Delete(root);
    db->loaded = 1;
    return 1;
}

#include "util.h"
int guitar_load_default(GuitarDB *db, const char *argv0) {
    char path[1024];
    sc_init_paths(argv0);
    if (sc_find_data("chords-db-guitar.json", path, sizeof path) && guitar_load(db, path)) return 1;
    const char *names[] = {"data/chords-db-guitar.json", "../data/chords-db-guitar.json", "../share/chords-maker/chords-db-guitar.json", "chords-db-guitar.json", NULL};
    /* next to the executable first */
    if (argv0) {
        const char *slash = strrchr(argv0, '/');
        const char *bs = strrchr(argv0, '\\');
        if (bs > slash) slash = bs;
        if (slash) {
            size_t n = slash - argv0 + 1;
            for (int i = 0; names[i]; i++) {
                if (n + strlen(names[i]) >= sizeof path) continue;
                memcpy(path, argv0, n); strcpy(path + n, names[i]);
                if (guitar_load(db, path)) return 1;
            }
        }
    }
    for (int i = 0; names[i]; i++) if (guitar_load(db, names[i])) return 1;
    return 0;
}

void guitar_free(GuitarDB *db) {
    for (int k = 0; k < 12; k++) for (int q = 0; q < Q_COUNT; q++) free(db->list[k][q].v);
    memset(db, 0, sizeof *db);
}

const Voicing *guitar_voicing(const GuitarDB *db, int root, int quality, int idx) {
    if (root < 0 || idx < 0) return NULL;
    const VoicingList *vl = &db->list[root % 12][quality];
    return idx < vl->n ? &vl->v[idx] : NULL;
}

const char *voicing_kind(const Voicing *v) {
    if (!v) return "-";
    if (v->open) return "open";
    if (v->barre) return "barre";
    return "other";
}

static int span(const Voicing *v) {
    int lo = 99, hi = 0;
    for (int s = 0; s < 6; s++) if (v->frets[s] > 0) { if (v->frets[s] < lo) lo = v->frets[s]; if (v->frets[s] > hi) hi = v->frets[s]; }
    return hi >= lo ? hi - lo : 0;
}

int guitar_pick(const GuitarDB *db, int root, int q, int level) {
    if (root < 0) return -1;
    if (!level_allows(level, q)) return -1;
    const VoicingList *vl = &db->list[root % 12][q];
    int best = -1; double bs = 1e9;
    for (int i = 0; i < vl->n; i++) {
        const Voicing *v = &vl->v[i];
        double cost;
        /* full-sounding shapes are nicer to strum: penalise muted strings inside the shape */
        int first = -1, last = -1, sounding = 0, inner_mutes = 0;
        for (int s = 0; s < 6; s++) if (v->frets[s] >= 0) { if (first < 0) first = s; last = s; sounding++; }
        for (int s = first; s >= 0 && s <= last; s++) if (v->frets[s] < 0) inner_mutes++;
        double shape_pen = 3.0 * inner_mutes + 0.6 * (sounding < 4 ? 4 - sounding : 0);
        if (level == LEVEL_EASY) {
            if (!v->open) continue;
            cost = i + shape_pen;
        } else if (level == LEVEL_NORMAL) {
            if (!v->open && !v->barre && v->base_fret > 1) continue;  /* odd shapes up the neck */
            if (v->base_fret > 9 || span(v) > 3) continue;
            cost = (v->open ? i : 10 + v->base_fret + i * 0.1) + shape_pen;
        } else {
            cost = (v->open ? 0 : 5) + v->base_fret * 0.5 + i * 0.1 + shape_pen;
        }
        if (cost < bs) { bs = cost; best = i; }
    }
    return best;
}

void guitar_diagram_text(const Voicing *v, const char *name, char *out) {
    out[0] = 0;
    if (!v) { sprintf(out, "%s\n(no diagram)\n", name); return; }
    char line[64];
    sprintf(out, "%s\n", name);
    /* top row: x / o markers */
    char top[16];
    for (int s = 0; s < 6; s++) top[s * 2] = v->frets[s] < 0 ? 'x' : v->frets[s] == 0 ? 'o' : ' ', top[s * 2 + 1] = ' ';
    top[11] = 0;
    sprintf(line, "  %s\n", top); strcat(out, line);
    strcat(out, v->base_fret == 1 ? "  ===========\n" : "  -----------\n");
    for (int f = 1; f <= 4; f++) {
        char row[16];
        for (int s = 0; s < 6; s++) {
            char c = '|';
            if (v->frets[s] == f) c = v->fingers[s] ? (char)('0' + v->fingers[s]) : '*';
            row[s * 2] = c; row[s * 2 + 1] = (s < 5) ? ((v->barre == f && v->frets[s] >= f && v->frets[s + 1] >= f && v->fingers[s] == v->fingers[s + 1] && v->fingers[s] == 1) ? '-' : ' ') : 0;
        }
        row[11] = 0;
        if (f == 1 && v->base_fret > 1) sprintf(line, "%2d%s\n", v->base_fret, row);
        else sprintf(line, "  %s\n", row);
        strcat(out, line);
    }
}
