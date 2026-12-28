/* player.c - see player.h */
#define TSF_IMPLEMENTATION
#include "tsf.h"
#include "player.h"
#include "strum.h"
#include "pick.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum { EV_OFF, EV_ON, EV_STRUM };
typedef struct { long t; int type; int key; float vel; int voicing[6]; int nv; int up;
               int pick, fresh; signed char str[6]; } PEv;   /* pick: 1 + PK_*, 0 for a strum pattern; fresh: a new chord */

#define NPIANO 48
#define NSTRING 24
#define KS_MAX 4096

typedef struct { int active, key; double f, t, rel_t; int released; float vel; } PianoVoice;
typedef struct { int active; float buf[KS_MAX]; int len, pos; float vel, decay, prev, damp; long age; float pan; int str; } StringVoice;   /* str: plucked string 0..5, -1 strummed */

struct Player {
    int strum_kind;                /* STRUM_*: how the chords are strummed */
    PlaySpan *spans; int nspans;   /* the order of playing (repeats, endings, jumps) */
    int rate;
    tsf *sf;
    int preset;
    char voice_name[256];
    PEv *ev; int nev, capev;
    long pos;       /* sample position */
    int next;       /* next event index */
    long length;
    double tempo_scale;
    int tempo;
    PianoVoice pv[NPIANO];
    StringVoice sv[NSTRING];
    unsigned rng;
};

static int file_exists(const char *p) { FILE *f = sc_fopen(p, "rb"); if (f) { fclose(f); return 1; } return 0; }

static int sf_read(void *f, void *p, unsigned int n) { return (int)fread(p, 1, n, (FILE *)f); }
static int sf_skip(void *f, unsigned int n) { return !fseek((FILE *)f, (long)n, SEEK_CUR); }
static tsf *load_sf2(const char *path) {   /* tsf_load_filename cannot open every path on Windows */
    FILE *f = sc_fopen(path, "rb");
    if (!f) return NULL;
    struct tsf_stream st = {f, sf_read, sf_skip};
    tsf *t = tsf_load(&st);
    fclose(f);
    return t;
}

Player *player_create(const char *sf2, const char *argv0, int rate) {
    Player *p = calloc(1, sizeof *p);
    p->rate = rate;
    p->rng = 12345;
    char path[1024] = "";
    if (sf2 && file_exists(sf2)) snprintf(path, sizeof path, "%s", sf2);
    if (!path[0]) { if (argv0) sc_init_paths(argv0); if (!sc_find_data("piano.sf2", path, sizeof path)) path[0] = 0; }
    if (!path[0] && argv0) {
        const char *slash = strrchr(argv0, '/'), *bs = strrchr(argv0, '\\');
        if (bs > slash) slash = bs;
        const char *rel[] = {"data/piano.sf2", "../data/piano.sf2", "../share/chords-maker/piano.sf2", "piano.sf2", NULL};
        for (int i = 0; slash && rel[i] && !path[0]; i++) {
            snprintf(path, sizeof path, "%.*s%s", (int)(slash - argv0 + 1), argv0, rel[i]);
            if (!file_exists(path)) path[0] = 0;
        }
    }
    const char *sys[] = {"data/piano.sf2", "/usr/share/sounds/sf2/FluidR3_GM.sf2", "/usr/share/soundfonts/default.sf2",
                         "/usr/share/soundfonts/FluidR3_GM.sf2", "/usr/share/sounds/sf2/TimGM6mb.sf2", NULL};
    for (int i = 0; !path[0] && sys[i]; i++) if (file_exists(sys[i])) snprintf(path, sizeof path, "%s", sys[i]);
    if (path[0]) p->sf = load_sf2(path);
    if (p->sf) {
        tsf_set_output(p->sf, TSF_STEREO_INTERLEAVED, rate, -3.0f);
        p->preset = tsf_get_presetindex(p->sf, 0, 0);
        if (p->preset < 0) p->preset = 0;
        const char *nm = tsf_get_presetname(p->sf, p->preset);
        const char *base = strrchr(path, '/'); const char *b2 = strrchr(path, '\\');
        if (b2 > base) base = b2;
        snprintf(p->voice_name, sizeof p->voice_name, "SoundFont %s (%s)", base ? base + 1 : path, nm ? nm : "piano");
    } else {
        snprintf(p->voice_name, sizeof p->voice_name, "built-in piano model (no SoundFont found)");
    }
    return p;
}

void player_destroy(Player *p) {
    if (!p) return;
    if (p->sf) tsf_close(p->sf);
    free(p->ev);
    free(p->spans);
    free(p);
}

const char *player_voice_name(const Player *p) { return p->voice_name; }

static void add_ev(Player *p, PEv e) {
    if (p->nev == p->capev) { p->capev = p->capev ? p->capev * 2 : 512; p->ev = realloc(p->ev, p->capev * sizeof(PEv)); }
    p->ev[p->nev++] = e;
}

static int ev_cmp(const void *a, const void *b) {
    const PEv *x = a, *y = b;
    if (x->t != y->t) return x->t < y->t ? -1 : 1;
    return x->type - y->type;  /* offs first */
}

static long tick_to_sample(const Player *p, long tick) {
    double qps = p->tempo * p->tempo_scale / 60.0;
    return (long)((double)tick / TPQ / qps * p->rate);
}

void player_set_strum(Player *p, int kind) { p->strum_kind = kind; }
int  player_strum(const Player *p) { return p->strum_kind; }

void player_load(Player *p, const Score *s, const Suggestion *sg, const GuitarDB *db,
                 int play_melody, int play_chords, int play_accomp, double tempo_scale) {
    p->nev = 0; p->pos = 0; p->next = 0;
    p->tempo = s->tempo > 0 ? s->tempo : 100;
    p->tempo_scale = tempo_scale > 0 ? tempo_scale : 1.0;
    memset(p->pv, 0, sizeof p->pv);
    memset(p->sv, 0, sizeof p->sv);
    if (p->sf) tsf_reset(p->sf);
    long end = 0;
    free(p->spans);
    p->nspans = score_play_spans(s, &p->spans);
    int pt[256];
    if (play_melody) {
        for (int i = 0; i < s->nnotes; i++) {
            const Note *n = &s->notes[i];
            if (!n->npitch) continue;
            int tied_in = (i > 0 && s->notes[i - 1].tie_next && s->notes[i - 1].npitch && s->notes[i - 1].pitch[0] == n->pitch[0]);
            if (tied_in) continue;
            int dur = n->dur;
            for (int j = i; j + 1 < s->nnotes && s->notes[j].tie_next && s->notes[j + 1].npitch && s->notes[j + 1].pitch[0] == n->pitch[0]; j++) dur += s->notes[j + 1].dur;
            int np = play_spans_perf(p->spans, p->nspans, n->start, pt, 256);
            for (int r = 0; r < np; r++)
                for (int k = 0; k < n->npitch; k++) {
                    PEv on = {tick_to_sample(p, pt[r]), EV_ON, n->pitch[k], k ? 0.55f : 0.8f, {0}, 0};
                    PEv off = {tick_to_sample(p, pt[r] + dur) - p->rate / 100, EV_OFF, n->pitch[k], 0, {0}, 0};
                    if (off.t <= on.t) off.t = on.t + 1;
                    add_ev(p, on); add_ev(p, off);
                    if (off.t > end) end = off.t;
                }
        }
    }
    if (play_accomp) {
        /* the accompaniment (piano part), softer, with the melody */
        for (int i = 0; i < s->nacc; i++) {
            const Note *n = &s->acc[i];
            int np = play_spans_perf(p->spans, p->nspans, n->start, pt, 256);
            for (int r = 0; r < np; r++)
                for (int k = 0; k < n->npitch; k++) {
                    PEv on = {tick_to_sample(p, pt[r]), EV_ON, n->pitch[k], 0.42f, {0}, 0};
                    PEv off = {tick_to_sample(p, pt[r] + n->dur) - p->rate / 100, EV_OFF, n->pitch[k], 0, {0}, 0};
                    if (off.t <= on.t) off.t = on.t + 1;
                    add_ev(p, on); add_ev(p, off);
                    if (off.t > end) end = off.t;
                }
        }
    }
    int npl = 0;
    if (play_chords && sg && db && sg->nslots > 0 && p->strum_kind >= STRUM_FINGERS) {
        /* fingerstyle: strings plucked one by one, ringing until plucked again or the chord changes */
        int ms, me, last = -1;
        Pluck pl[64];
        for (int m = 0; measure_span(s, sg, m, &ms, &me); m++) {
            int n = pick_measure(s, sg, db, p->strum_kind == STRUM_SHEET, m, pl, 64);
            for (int k = 0; k < n; k++) {
                PEv e = {0}; e.type = EV_STRUM; e.pick = 1 + pl[k].how; e.up = pl[k].how == PK_UP; e.nv = pl[k].n;
                for (int q = 0; q < e.nv; q++) { e.voicing[q] = pl[k].midi[q]; e.str[q] = (signed char)pl[k].str[q]; }
                e.fresh = pl[k].slot != last; last = pl[k].slot;
                e.vel = pl[k].how >= PK_DOWN ? (pl[k].at % TPQ ? 0.5f : 0.7f) : pl[k].at == 0 ? 1.0f : pl[k].str[0] <= 2 ? 0.85f : 0.72f;
                int np = play_spans_perf(p->spans, p->nspans, ms + pl[k].at, pt, 256);
                for (int r = 0; r < np; r++) {
                    e.t = tick_to_sample(p, pt[r]);
                    add_ev(p, e); npl++;
                    long e2 = tick_to_sample(p, pt[r] + TPQ);
                    if (e2 > end) end = e2;
                }
            }
        }
    } else if (play_chords && sg && db && sg->nslots > 0) {
        /* the strum pattern, measure by measure; each stroke plays the chord in effect there */
        StrumPattern pat;
        strum_pattern(s, p->strum_kind, &pat);
        int ml = score_measure_len(s);
        int si = 0;
        int nm = s->nmeasures > 0 ? s->nmeasures : 0;
        int last_end = sg->slots[sg->nslots - 1].start + sg->slots[sg->nslots - 1].len;
        if (nm == 0) {   /* no measures (a bare chord list): measures of ml from 0 */
            for (int t = 0; t < last_end; t += ml) nm++;
        }
        for (int m = 0; m < nm; m++) {
            int ms = s->nmeasures ? s->mstart[m] : m * ml;
            int me = s->nmeasures ? (m + 1 < s->nmeasures ? s->mstart[m + 1] : (s->end_tick > ms ? s->end_tick : ms + ml)) : ms + ml;
            /* a pickup plays the pattern's last part; a measure in another metre (5/4 against a
               4/4 pattern, 3/4) plays the pattern from its start for as long as the measure lasts */
            int len = me - ms, shift = (m == 0 && len < ml) ? ml - len : 0;
            for (int kk = 0; kk < pat.nstroke * ((len + shift + ml - 1) / ml); kk++) {
                int k = kk % pat.nstroke, rep = kk / pat.nstroke;
                int t = ms + rep * ml + pat.st[k].at - shift;
                if (t < ms || t >= me) continue;
                while (si > 0 && sg->slots[si].start > t) si--;
                while (si + 1 < sg->nslots && sg->slots[si + 1].start <= t) si++;
                const ChordSlot *sl = &sg->slots[si];
                if (t < sl->start || t >= sl->start + sl->len || sl->sounding.root < 0) continue;
                const Voicing *v = guitar_voicing(db, sl->shape.root, sl->shape.quality, sl->voicing);
                PEv e = {0}; e.type = EV_STRUM; e.up = pat.st[k].up;
                if (v) { for (int q = 0; q < v->nmidi; q++) e.voicing[e.nv++] = v->midi[q] + sg->capo; }
                else { int pcs[8], npc = chord_pcs(&sl->sounding, pcs); for (int q = 0; q < npc && q < 6; q++) e.voicing[e.nv++] = 48 + pcs[q]; }
                float vel = pat.st[k].vel;
                if (t == sl->start && vel < 0.8f) vel = 0.8f;   /* a new chord comes in strongly */
                int np = play_spans_perf(p->spans, p->nspans, t, pt, 256);
                for (int r = 0; r < np; r++) {
                    e.t = tick_to_sample(p, pt[r]);
                    e.vel = vel;
                    add_ev(p, e);
                    long e2 = tick_to_sample(p, pt[r] + TPQ);
                    if (e2 > end) end = e2;
                }
            }
        }
    }
    qsort(p->ev, p->nev, sizeof(PEv), ev_cmp);
    if (getenv("SC_DEBUG")) {
        int nd = 0, nu = 0;
        for (int i = 0; i < p->nev; i++) if (p->ev[i].type == EV_STRUM) { if (p->ev[i].up) nu++; else nd++; }
        if (npl) fprintf(stderr, "player: %d plucks (%s)\n", npl, strum_kind_name(p->strum_kind));
        else fprintf(stderr, "player: %d down strokes, %d up strokes (strum %d)\n", nd, nu, p->strum_kind);
    }
    p->length = end + p->rate * 2;
}

static float frand(Player *p) { p->rng = p->rng * 1664525u + 1013904223u; return ((p->rng >> 9) / 4194304.0f) - 1.0f; }

static void piano_on(Player *p, int key, float vel) {
    if (p->sf) { tsf_note_on(p->sf, p->preset, key, vel); return; }
    int best = 0; double oldest = -1;
    for (int i = 0; i < NPIANO; i++) {
        if (!p->pv[i].active) { best = i; break; }
        if (p->pv[i].t > oldest) { oldest = p->pv[i].t; best = i; }
    }
    PianoVoice *v = &p->pv[best];
    v->active = 1; v->key = key; v->f = 440.0 * pow(2.0, (key - 69) / 12.0); v->t = 0; v->released = 0; v->vel = vel; v->rel_t = 0;
}

static void piano_off(Player *p, int key) {
    if (p->sf) { tsf_note_off(p->sf, p->preset, key); return; }
    for (int i = 0; i < NPIANO; i++) if (p->pv[i].active && p->pv[i].key == key && !p->pv[i].released) { p->pv[i].released = 1; p->pv[i].rel_t = 0; }
}

static void strum(Player *p, const PEv *e) {
    /* a string sounds one note at a time; a new chord lifts the fingers off the old one */
    if (e->pick)
        for (int i = 0; i < NSTRING; i++) {
            StringVoice *s = &p->sv[i];
            if (!s->active) continue;
            int again = e->fresh || s->str < 0;
            for (int k = 0; k < e->nv; k++) if (s->str == e->str[k]) again = 1;
            if (again) s->damp = 0.9992f;
        }
    for (int k = 0; k < e->nv; k++) {
        int slot = -1; long oldest = -1;
        for (int i = 0; i < NSTRING; i++) {
            if (!p->sv[i].active) { slot = i; break; }
            if (p->sv[i].age > oldest) { oldest = p->sv[i].age; slot = i; }
        }
        StringVoice *s = &p->sv[slot];
        double f = 440.0 * pow(2.0, (e->voicing[k] - 69) / 12.0);
        s->len = (int)(p->rate / f);
        if (s->len >= KS_MAX) s->len = KS_MAX - 1;
        if (s->len < 2) s->len = 2;
        /* pluck: filtered noise burst, delayed a little per string for a strum */
        float prev = 0;
        for (int i = 0; i < s->len; i++) { float n = frand(p); prev = 0.6f * prev + 0.4f * n; s->buf[i] = prev; }
        s->pos = 0;
        s->vel = e->vel * 0.45f;
        s->decay = 0.996f;
        s->prev = 0;
        /* negative age = waiting for its strum delay: a down stroke reaches the low strings
           first, an up stroke (quicker, lighter) the high strings */
        int order = e->up ? (e->nv - 1 - k) : k;
        s->age = -(long)(order * p->rate * (e->pick == 1 ? 0 : e->pick == 2 ? 0.028 : e->up ? 0.008 : 0.012));
        s->str = e->pick ? e->str[k] : -1;
        s->damp = 1;
        s->pan = 0.3f + 0.08f * (e->pick ? e->str[k] : k);
        s->active = 1;
    }
}

static void render_block(Player *p, float *out, int n) {
    memset(out, 0, sizeof(float) * n * 2);
    if (p->sf) tsf_render_float(p->sf, out, n, 0);
    else {
        for (int i = 0; i < NPIANO; i++) {
            PianoVoice *v = &p->pv[i];
            if (!v->active) continue;
            double dt = 1.0 / p->rate;
            double decay_base = 1.2 + 3.5 * exp(-(v->key - 40) / 18.0);  /* low notes ring longer */
            for (int j = 0; j < n; j++) {
                double t = v->t, s = 0;
                for (int k = 1; k <= 6; k++) {
                    double fk = k * v->f * sqrt(1.0 + 0.0004 * k * k);
                    if (fk > p->rate * 0.45) break;
                    double amp = pow(k, -1.3) * exp(-t * k * 0.8 / decay_base);
                    s += amp * sin(2 * M_PI * fk * t);
                }
                double env = (t < 0.004 ? t / 0.004 : 1.0) * exp(-t / decay_base);
                if (v->released) { env *= exp(-v->rel_t / 0.08); v->rel_t += dt; }
                float x = (float)(s * env * v->vel * 0.25);
                out[2 * j] += x; out[2 * j + 1] += x;
                v->t += dt;
            }
            if (v->released && v->rel_t > 0.6) v->active = 0;
            if (v->t > 8) v->active = 0;
        }
    }
    for (int i = 0; i < NSTRING; i++) {
        StringVoice *s = &p->sv[i];
        if (!s->active) continue;
        for (int j = 0; j < n; j++) {
            if (s->age < 0) { s->age++; continue; }
            int a = s->pos, b = (s->pos + 1) % s->len;
            float y = s->buf[a];
            s->buf[a] = s->decay * 0.5f * (s->buf[a] + s->buf[b]);
            s->pos = b;
            float x = y * s->vel;
            s->vel *= s->damp;
            out[2 * j] += x * (1.0f - s->pan);
            out[2 * j + 1] += x * s->pan;
            s->age++;
        }
        if (s->age > p->rate * 4 || s->vel < 1e-4f) s->active = 0;
    }
}

int player_render(Player *p, float *out, int frames) {
    int done = 0;
    while (done < frames && p->pos < p->length) {
        while (p->next < p->nev && p->ev[p->next].t <= p->pos) {
            PEv *e = &p->ev[p->next++];
            if (e->type == EV_ON) piano_on(p, e->key, e->vel);
            else if (e->type == EV_OFF) piano_off(p, e->key);
            else strum(p, e);
        }
        long until = p->next < p->nev ? p->ev[p->next].t : p->length;
        int n = frames - done;
        if (until - p->pos < n) n = (int)(until - p->pos);
        if (n <= 0) n = 1;
        render_block(p, out + done * 2, n);
        p->pos += n; done += n;
    }
    for (int i = done; i < frames; i++) out[2 * i] = out[2 * i + 1] = 0;
    return done;
}

void player_seek(Player *p, double sec) {
    p->pos = (long)(sec * p->rate);
    if (p->pos < 0) p->pos = 0;
    p->next = 0;
    while (p->next < p->nev && p->ev[p->next].t < p->pos) p->next++;
    if (p->sf) tsf_note_off_all(p->sf);
    memset(p->pv, 0, sizeof p->pv);
    memset(p->sv, 0, sizeof p->sv);
}

double player_time(const Player *p) { return (double)p->pos / p->rate; }
double player_length(const Player *p) { return (double)p->length / p->rate; }
int player_tick(const Player *p) {
    double qps = p->tempo * p->tempo_scale / 60.0;
    int perf = (int)((double)p->pos / p->rate * qps * TPQ);
    return p->spans ? play_spans_written(p->spans, p->nspans, perf) : perf;
}

float *player_render_all(Player *p, int *frames) {
    long n = p->length;
    float *buf = malloc(sizeof(float) * 2 * (n + 1));
    player_seek(p, 0);
    long done = 0;
    while (done < n) {
        int chunk = (n - done) > 4096 ? 4096 : (int)(n - done);
        int got = player_render(p, buf + done * 2, chunk);
        done += got;
        if (got < chunk) break;
    }
    *frames = (int)done;
    return buf;
}
