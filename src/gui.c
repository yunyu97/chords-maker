/* gui.c - the Chords Maker desktop window (raylib, zlib licence; file dialogs by tinyfiledialogs, zlib).
 *
 *   chords-maker [file]                       open the window, optionally with a score
 *   chords-maker --screenshot out.png [--level easy|normal|difficult] file
 *                                            render one frame to a PNG and exit (used by CI)
 */
#include <wchar.h>
#include "raylib.h"
#include "tinyfiledialogs.h"
#include "score.h"
#include "formats.h"
#include "theory.h"
#include "guitar.h"
#include "player.h"
#include "omr.h"
#include "report.h"
#include "util.h"
#include "uifont.h"
#include "sheet.h"
#include "strum.h"
#include "pick.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
static double g_t0;
static void TM(const char *what) { if (getenv("SC_TIME")) { double t = GetTime(); fprintf(stderr, "[gui] %-28s %6.3f s\n", what, t - g_t0); g_t0 = t; } }

#define RATE 44100
#define CHUNK 2048

static const Color BG = {246, 240, 222, 255};        /* paper, from the logo */
static const Color PANEL = {238, 227, 176, 255};
static const Color INK = {40, 34, 28, 255};
static const Color ACCENT = {133, 0, 27, 255};       /* guitar neck red */
static const Color HILITE = {255, 130, 39, 255};
static const Color WOOD = {184, 123, 87, 255};
static const Color NOTEBOX = {30, 140, 60, 200};
static const Color CHORDBOX = {40, 90, 200, 200};

typedef struct {
    Score s; int loaded;
    Suggestion sg[NLEVELS];
    GuitarDB db;
    Player *pl;
    AudioStream stream; int audio_ok;
    int playing;
    int level, play_melody, play_chords, play_piano;
    int show_tick;      /* --at: draw the playback bar at this tick without playing (screenshots) */
    int notation;
    int transpose;
    double tempo_scale;
    Texture2D pages[16]; int npages;
    int sheet_chords;   /* the suggested chords written on the page view */
    int strum_kind;     /* STRUM_*: how the guitar plays the chords (shown in the side panel) */
    int strum_chosen;   /* picked by the user: keep it for the next sheet */
    const char *hint; Vector2 hint_at;   /* a tooltip to draw on top this frame */
    int hover_slot; Vector2 hover_at;    /* a chord name on the sheet under the mouse (-1 none) */
    float scroll;
    char path[1024];
    char status[512];
    Texture2D logo; int have_logo;
    float sample[CHUNK * 2];
} App;

static App app;

/* ---- demo recording (--record SCRIPT OUTDIR): a scripted tour on a virtual 30 fps clock;
   every frame is written as raw RGBA to OUTDIR/frames.rgba and the sound to OUTDIR/audio.wav */
#define REC_FPS 30
typedef struct { double t; char act[16]; char arg[600]; } DemoStep;
static DemoStep g_steps[128]; static int g_nsteps, g_step;
static FILE *g_rec; static float *g_wav; static long g_wav_n, g_wav_cap;
static double g_vt;                 /* virtual time, seconds */
static char g_caption[200];
static int g_demo_hover = -1;       /* point at the n-th chord name on the page */
static char g_rec_dir[600];

/* demo: named areas of the window (buttons by their label, panels by name), refreshed each frame */
typedef struct { char name[32]; Rectangle r; } Region;
static Region g_reg[64]; static int g_nreg;
static void reg(const char *name, Rectangle r) {
    for (int i = 0; i < g_nreg; i++) if (!strcmp(g_reg[i].name, name)) { g_reg[i].r = r; return; }
    if (g_nreg < 64) { snprintf(g_reg[g_nreg].name, sizeof g_reg[0].name, "%s", name); g_reg[g_nreg++].r = r; }
}
static int region(const char *name, Rectangle *r) {
    for (int i = 0; i < g_nreg; i++) if (!strcmp(g_reg[i].name, name)) { *r = g_reg[i].r; return 1; }
    return 0;
}
/* demo: the pointer glides to a target and may click it */
static Vector2 g_cur = {720, 600}, g_from, g_to;
static double g_mt0 = -1, g_mdur;
static char g_click_target[32], g_fire[32];   /* g_fire: the button clicked this frame */
static double g_ripple_t = -10; static Vector2 g_ripple_at;
static char g_hl[32]; static double g_hl_until;
static char g_card[600]; static double g_card_t0 = -10, g_card_t1 = 1e9;
static char g_demo_file[300];
static Texture2D g_png; static int g_have_png; static double g_png_until;
static double g_save_secs = 4;

/* the mouse, or a fixed point for screenshots (--mouse X Y) */
static int g_mouse_fixed; static Vector2 g_mouse_at;
static Vector2 mouse_pos(void) { return g_mouse_fixed ? g_mouse_at : GetMousePosition(); }

static void text(const char *t, float x, float y, float size, Color c) {
    uifont_draw(t, x, y, size, c);
}
static float text_w(const char *t, float size) {
    return uifont_width(t, size);
}

/* cut a text that is too wide, at a whole character, and end it with "..." */
static void fit_text(char *t, float size, float maxw) {
    if (text_w(t, size) <= maxw) return;
    size_t n = strlen(t);
    char tmp[300];
    while (n > 0) {
        n--; while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80) n--;
        snprintf(tmp, sizeof tmp, "%.*s...", (int)n, t);
        if (text_w(tmp, size) <= maxw) break;
    }
    if (n + 4 <= strlen(t) + 1) strcpy(t + n, "...");
}

static int button(const char *label, float x, float y, float w, float h, int active) {
    Rectangle r = {x, y, w, h};
    reg(label, r);
    int hover = CheckCollisionPointRec(mouse_pos(), r);
    if (g_rec && g_fire[0] && !strcmp(g_fire, label)) { g_fire[0] = 0; return 1; }   /* demo click */
    Color fill = active ? ACCENT : hover ? WOOD : (Color){255, 250, 235, 255};
    DrawRectangleRounded(r, 0.25f, 6, fill);
    DrawRectangleRoundedLinesEx(r, 0.25f, 6, 1.0f, INK);
    float tw = text_w(label, 18);
    text(label, x + (w - tw) / 2, y + (h - 18) / 2, 18, active ? WHITE : INK);
    return hover && IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
}

static void unload_pages(void) {
    for (int i = 0; i < app.npages; i++) UnloadTexture(app.pages[i]);
    app.npages = 0;
}

static void analyse(void) {
    for (int l = 0; l < NLEVELS; l++) suggestion_free(&app.sg[l]);
    theory_detect_key(&app.s, 0);
    for (int l = 0; l < NLEVELS; l++) theory_suggest(&app.s, &app.db, l, GRAIN_AUTO, &app.sg[l]);
}

static void stop(void) { app.playing = 0; if (app.audio_ok) StopAudioStream(app.stream); }
static void rec_audio(const float *st, int n) {
    if (g_wav_n + n > g_wav_cap) { g_wav_cap = (g_wav_n + n) * 2; g_wav = realloc(g_wav, sizeof(float) * 2 * g_wav_cap); }
    if (st) memcpy(g_wav + 2 * g_wav_n, st, sizeof(float) * 2 * n);
    else memset(g_wav + 2 * g_wav_n, 0, sizeof(float) * 2 * n);
    g_wav_n += n;
}

/* Reading runs on a worker thread so the window stays responsive. */
typedef struct { char path[1024]; int notation; Score s; int ok; char err[512]; volatile int done; int rescan; char msg[256]; } LoadJob;
static LoadJob job;
static int loading;

static int load_worker(void *arg) {
    LoadJob *j = arg;
    j->ok = load_score_file(j->path, j->notation, &j->s, j->err, sizeof j->err);
    if (j->ok && j->rescan) score_rescan(j->path, j->notation, &j->s, j->msg, sizeof j->msg);
    j->done = 1;
    return 0;
}

static void open_file_ex(const char *path, int rescan) {
    if (loading) return;
    stop();
    if (app.loaded) { score_free(&app.s); app.loaded = 0; }
    unload_pages();
    snprintf(app.path, sizeof app.path, "%s", path);
    memset(&job, 0, sizeof job);
    snprintf(job.path, sizeof job.path, "%s", path);
    job.notation = app.notation;
    job.rescan = rescan;
    loading = 1;
    if (g_rec || !sc_thread_run(load_worker, &job)) load_worker(&job);   /* no thread (or recording): read here */
}

static void open_file(const char *path) { open_file_ex(path, 0); }

/* called every frame: shows progress, and installs the score once the worker is done */
static void poll_loading(void) {
    if (!loading) return;
    if (!job.done) {
        static const char *spin[4] = {"", ".", "..", "..."};
        int k = (int)(GetTime() * 3) % 4;
        if (job.rescan) snprintf(app.status, sizeof app.status, "Rescanning %s: reading it again in other ways%s", GetFileName(job.path), spin[k]);
        else if (sc_progress_bars) snprintf(app.status, sizeof app.status, "Reading %s: looking again at %d bar%s that do%s not add up%s", GetFileName(job.path), sc_progress_bars, sc_progress_bars == 1 ? "" : "s", sc_progress_bars == 1 ? "es" : "", spin[k]);
        else if (sc_progress_pages > 1) snprintf(app.status, sizeof app.status, "Reading %s: page %d of %d%s", GetFileName(job.path), sc_progress_page, sc_progress_pages, spin[k]);
        else snprintf(app.status, sizeof app.status, "Reading %s%s", GetFileName(job.path), spin[k]);
        return;
    }
    loading = 0;
    TM("load_score_file");
    if (!job.ok) {
        snprintf(app.status, sizeof app.status, "Could not read %s: %s", GetFileName(job.path), job.err);
        return;
    }
    app.s = job.s;
    app.loaded = 1;
    app.transpose = 0;
    analyse();
    TM("chords (3 levels)");
    for (int i = 0; i < app.s.npages && i < 16; i++) {
        Image im = {app.s.page_pix[i], app.s.page_w[i], app.s.page_h[i], 1, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE};
        app.pages[app.npages++] = LoadTextureFromImage(im);
        SetTextureFilter(app.pages[i], TEXTURE_FILTER_BILINEAR);
    }
    TM("page textures");
    app.scroll = 0;
    /* a sheet that prints how to pick or strum is played that way, unless another way was chosen */
    if (app.s.npicks && !app.strum_chosen) app.strum_kind = STRUM_SHEET;
    if (!app.s.npicks && app.strum_kind == STRUM_SHEET) app.strum_kind = app.strum_chosen ? STRUM_FINGERS : STRUM_BEATS;
    app.sheet_chords = app.s.nchords == 0;   /* printed chord names are already on the page */
    int nn = 0; for (int i = 0; i < app.s.nnotes; i++) if (app.s.notes[i].npitch) nn++;
    char again[96] = "";
    if (app.s.bars_fixed) snprintf(again, sizeof again, ", %d bar%s corrected by a closer look", app.s.bars_fixed, app.s.bars_fixed == 1 ? "" : "s");
    snprintf(app.status, sizeof app.status, "%s: %d melody notes%s, %d measures%s, %d chord symbols%s", GetFileName(job.path), nn,
             app.s.nacc ? " (piano part used for the chords; \"Piano\" plays it along)" : "", app.s.nmeasures, again, app.s.nchords,
             app.s.warnings[0] ? "  (some measures look wrong: try Rescan)" : "");
    if (job.rescan && job.msg[0]) snprintf(app.status, sizeof app.status, "%s: %s", GetFileName(job.path), job.msg);
}

static void start_playback(void) {
    if (!app.loaded || (!app.audio_ok && !g_rec)) return;
    player_set_strum(app.pl, app.strum_kind);
    player_load(app.pl, &app.s, &app.sg[app.level], &app.db, app.play_melody, app.play_chords, app.play_piano, app.tempo_scale);
    player_seek(app.pl, 0);
    app.playing = 1;
    if (app.audio_ok) PlayAudioStream(app.stream);
}
/* after a change of level, pattern or parts: go on from the same place */
static void restart_playback(void) {
    if (!app.playing) return;
    double t = player_time(app.pl);
    start_playback();
    player_seek(app.pl, t);
}

static void feed_audio(void) {
    if (g_rec) {   /* recording: exactly one frame's worth of sound per frame */
        static float buf[2 * (RATE / REC_FPS)];
        int got = 0;
        if (app.playing) { got = player_render(app.pl, buf, RATE / REC_FPS); if (got < RATE / REC_FPS) app.playing = 0; }
        if (got < RATE / REC_FPS) memset(buf + 2 * got, 0, sizeof(float) * 2 * (RATE / REC_FPS - got));
        rec_audio(buf, RATE / REC_FPS);
        return;
    }
    if (!app.playing) return;
    while (IsAudioStreamProcessed(app.stream)) {
        int got = player_render(app.pl, app.sample, CHUNK);
        UpdateAudioStream(app.stream, app.sample, CHUNK);
        if (got < CHUNK) { app.playing = 0; break; }
    }
}

/* ---- chord diagram */
static void draw_diagram(const Voicing *v, const char *name, float x, float y, float w) {
    float h = w * 1.25f;
    float gx = x + w * 0.18f, gw = w * 0.7f, gy = y + 34, gh = h - 44;
    text(name, x + (w - text_w(name, 20)) / 2, y, 20, INK);
    if (!v) { text("(no shape)", x + 4, gy + 10, 14, INK); return; }
    float sx = gw / 5.0f, fy = gh / 4.0f;
    for (int s = 0; s < 6; s++) DrawLineEx((Vector2){gx + s * sx, gy}, (Vector2){gx + s * sx, gy + gh}, 1.5f, INK);
    for (int f = 0; f <= 4; f++) DrawLineEx((Vector2){gx, gy + f * fy}, (Vector2){gx + gw, gy + f * fy}, f == 0 && v->base_fret == 1 ? 5.0f : 1.2f, INK);
    if (v->base_fret > 1) { char b[8]; sprintf(b, "%dfr", v->base_fret); text(b, x, gy + fy * 0.25f, 14, INK); }
    if (v->barre) {
        int lo = 6, hi = -1;
        for (int s = 0; s < 6; s++) if (v->frets[s] == v->barre && v->fingers[s] == 1) { if (s < lo) lo = s; if (s > hi) hi = s; }
        if (hi > lo) DrawRectangleRounded((Rectangle){gx + lo * sx - 6, gy + (v->barre - 0.5f) * fy - 6, (hi - lo) * sx + 12, 12}, 1.0f, 6, ACCENT);
    }
    for (int s = 0; s < 6; s++) {
        float cx = gx + s * sx;
        if (v->frets[s] < 0) text("x", cx - 4, gy - 20, 16, INK);
        else if (v->frets[s] == 0) DrawCircleLines((int)cx, (int)(gy - 11), 5, INK);
        else {
            float cy = gy + (v->frets[s] - 0.5f) * fy;
            DrawCircle((int)cx, (int)cy, sx * 0.32f, ACCENT);
            if (v->fingers[s]) { char f[4]; sprintf(f, "%d", v->fingers[s]); text(f, cx - 4, cy - 8, 14, WHITE); }
        }
    }
}

static void draw_page_view(Rectangle area) {
    reg("page", area);
    DrawRectangleRec(area, (Color){252, 250, 244, 255});
    if (!app.loaded) {
        if (app.have_logo) {
            float sc = fminf(area.width * 0.6f / app.logo.width, area.height * 0.6f / app.logo.height);
            DrawTextureEx(app.logo, (Vector2){area.x + (area.width - app.logo.width * sc) / 2, area.y + 30}, 0, sc, WHITE);
        }
        const char *m = loading ? app.status : "Open or drop a score: image, PDF or ABC (staff notation, guitar TAB, jianpu or a chord sheet)";
        text(m, area.x + (area.width - text_w(m, 20)) / 2, area.y + area.height - 80, 20, INK);
        return;
    }
    if (app.npages == 0) {
        text("Score read from text (ABC): no page image.", area.x + 20, area.y + 20, 20, INK);
        return;
    }
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
    float y = area.y - app.scroll;
    int ptick = app.playing ? player_tick(app.pl) : app.show_tick;
    float total = 0;
    float bar_top = -1, bar_bot = -1;   /* where the playback bar is, in content coordinates */
    float barx = 0; int bl = ptick >= 0 ? score_playline_at(&app.s, ptick, &barx) : -1;
    for (int p = 0; p < app.npages; p++) {
        float sc = (area.width - 20) / app.pages[p].width;
        DrawTextureEx(app.pages[p], (Vector2){area.x + 10, y}, 0, sc, WHITE);
        for (int i = 0; i < app.s.nnotes; i++) {
            const Note *n = &app.s.notes[i];
            if (n->box.page != p) continue;
            Rectangle r = {area.x + 10 + n->box.x * sc - 2, y + n->box.y * sc - 2, n->box.w * sc + 4, n->box.h * sc + 4};
            DrawRectangleLinesEx(r, 1.2f, n->npitch ? NOTEBOX : Fade(NOTEBOX, 0.5f));
        }
        for (int i = 0; i < app.s.nacc; i++) {
            const Note *n = &app.s.acc[i];
            if (n->box.page != p) continue;
            Rectangle r = {area.x + 10 + n->box.x * sc - 2, y + n->box.y * sc - 2, n->box.w * sc + 4, n->box.h * sc + 4};
            DrawRectangleLinesEx(r, 1.0f, Fade(GRAY, 0.6f));
        }
        for (int i = 0; i < app.s.nchords; i++) {
            const ChordSym *c = &app.s.chords[i];
            if (c->box.page != p) continue;
            DrawRectangleLinesEx((Rectangle){area.x + 10 + c->box.x * sc - 2, y + c->box.y * sc - 2, c->box.w * sc + 4, c->box.h * sc + 4}, 1.5f, CHORDBOX);
        }
        /* where this level plays another chord than the printed one, name it beside it */
        if (!app.sheet_chords) {
            const Suggestion *g = &app.sg[app.level];
            for (int i = 0; i < app.s.nchords; i++) {
                const ChordSym *c = &app.s.chords[i];
                if (c->box.page != p || c->chord.root < 0) continue;
                const ChordSlot *sl = NULL;
                for (int k = 0; k < g->nslots; k++) if (g->slots[k].start <= c->start && c->start < g->slots[k].start + g->slots[k].len) sl = &g->slots[k];
                if (!sl || sl->sounding.root < 0) continue;
                int slash = c->chord.bass >= 0 && c->chord.bass != c->chord.root;
                if (sl->sounding.root == c->chord.root && sl->sounding.quality == c->chord.quality && !(slash && app.level == LEVEL_EASY)) continue;
                char nm[24]; chord_name(g->capo ? &sl->shape : &sl->sounding, nm, g->capo ? 0 : key_prefers_flats(&app.s));
                float fs = c->box.h * sc; if (fs < 13) fs = 13; if (fs > 26) fs = 26;
                float lx = area.x + 10 + (c->box.x + c->box.w) * sc + 6, ly = y + (c->box.y + c->box.h / 2) * sc - fs / 2;
                DrawRectangleRec((Rectangle){lx - 2, ly - 1, text_w(nm, fs) + 4, fs + 2}, Fade((Color){255, 246, 214, 255}, 0.9f));
                text(nm, lx, ly, fs, (Color){160, 10, 30, 255});
            }
        }
        /* the suggested chords, written above the music where they change */
        if (app.sheet_chords) {
            const Suggestion *g = &app.sg[app.level];
            static SheetLabel lab[2048];
            int nlab = sheet_chord_labels(&app.s, g, lab, 2048);
            for (int k = 0; k < nlab; k++) {
                if (lab[k].page != p) continue;
                float fs = lab[k].size * sc; if (fs < 11) fs = 11;
                float lx = area.x + 10 + lab[k].x * sc, ly = y + lab[k].y * sc - fs;
                float tw = text_w(lab[k].name, fs);
                Rectangle lr = {lx - 3, ly - 1, tw + 6, fs + 2};
                int over = CheckCollisionPointRec(mouse_pos(), lr) && CheckCollisionPointRec(mouse_pos(), area);
                DrawRectangleRec(lr, over ? Fade(HILITE, 0.5f) : Fade((Color){255, 246, 214, 255}, 0.8f));
                text(lab[k].name, lx, ly, fs, (Color){160, 10, 30, 255});
                if (over) { app.hover_slot = lab[k].slot; app.hover_at = (Vector2){lx, ly + fs + 4}; }
                if (g_demo_hover >= 0 && k == g_demo_hover && ly > area.y + 20 && ly < area.y + area.height - 60) {   /* demo: point at this chord */
                    Vector2 t = {lx + tw / 2, ly + fs / 2};
                    if (fabsf(t.x - g_to.x) > 1 || fabsf(t.y - g_to.y) > 1) { g_from = g_cur; g_to = t; g_mt0 = g_vt; g_mdur = 0.7; }
                }
            }
        }
        /* the playback bar: through the whole system (voice and piano), or the one staff */
        if (bl >= 0 && app.s.plines[bl].page == p) {
            const PlayLine *L = &app.s.plines[bl];
            float bw = L->d * 1.1f * sc; if (bw < 6) bw = 6;
            Rectangle r = {area.x + 10 + barx * sc - bw / 2, y + L->y0 * sc, bw, (L->y1 - L->y0) * sc};
            DrawRectangleRec(r, Fade(HILITE, 0.35f));
            DrawRectangleLinesEx(r, 1.5f, Fade(HILITE, 0.9f));
            bar_top = r.y - area.y + app.scroll; bar_bot = bar_top + r.height;
        }
        y += app.pages[p].height * sc + 16;
        total += app.pages[p].height * sc + 16;
    }
    EndScissorMode();
    /* keep the bar in view while playing */
    if (bar_top >= 0 && (app.playing || app.show_tick >= 0)) {
        if (bar_top < app.scroll + 20 || bar_bot > app.scroll + area.height - 20) app.scroll = bar_top - area.height * 0.25f;
    }
    float maxs = total - area.height; if (maxs < 0) maxs = 0;
    if (CheckCollisionPointRec(mouse_pos(), area)) app.scroll -= GetMouseWheelMove() * 80;
    if (app.scroll < 0) app.scroll = 0; if (app.scroll > maxs) app.scroll = maxs;
}

/* fingerstyle: measure m as a small TAB, high E on top; now = ticks into it while playing, else -1 */
static void draw_picking(const Suggestion *g, int m, int now, float x, float y, float w, float h) {
    Pluck pl[64];
    int ms, me;
    if (!measure_span(&app.s, g, m, &ms, &me) || me <= ms) return;
    int n = pick_measure(&app.s, g, &app.db, app.strum_kind == STRUM_SHEET, m, pl, 64);
    int beat = TPQ * 4 / (app.s.ts_den > 0 ? app.s.ts_den : 4), len = me - ms;
    if (w > 300) w = 300;
    float top = y + 21, gap = (h - 27) / 5, in = 14, px = (w - in) / len;
    DrawRectangleRec((Rectangle){x, y, w, h}, (Color){255, 251, 238, 255});
    for (int t = 0, b = 1; t < len; t += beat, b++) {
        char num[8]; snprintf(num, sizeof num, "%d", b);
        text(num, x + in + t * px - text_w(num, 13) / 2, y + 1, 13, Fade(INK, 0.7f));
    }
    for (int k = 0; k < 6; k++) DrawLineEx((Vector2){x, top + k * gap}, (Vector2){x + w, top + k * gap}, 1, Fade(INK, 0.35f));
    int cur = -1;
    for (int i = 0; i < n; i++) if (now >= 0 && pl[i].at <= now) cur = i;
    for (int i = 0; i < n; i++) {
        float cx = x + in + pl[i].at * px;
        Color col = i == cur ? ACCENT : INK;
        if (i == cur) DrawRectangleRec((Rectangle){cx - 8, y + 16, 16, h - 17}, Fade(HILITE, 0.6f));
        if (!pl[i].n) continue;
        float hi = top + (5 - pl[i].str[pl[i].n - 1]) * gap, lo = top + (5 - pl[i].str[0]) * gap;
        if (pl[i].how != PK_PLUCK) {
            /* an arrow over the strings, as on song sheets: up the page = low strings first */
            if (pl[i].how == PK_ROLL) {
                Vector2 a = {cx, lo + 2};
                for (float v = lo + 2; v > hi + 4;) { v -= 3; Vector2 b = {cx + (((int)((lo + 2 - v) / 3)) % 2 ? 2.5f : -2.5f), v}; DrawLineEx(a, b, 1.5f, col); a = b; }
            } else DrawLineEx((Vector2){cx, lo + 2}, (Vector2){cx, hi - 2}, 1.8f, col);
            if (pl[i].how == PK_UP) DrawTriangle((Vector2){cx - 4, lo - 4}, (Vector2){cx, lo + 4}, (Vector2){cx + 4, lo - 4}, col);
            else DrawTriangle((Vector2){cx + 4, hi + 4}, (Vector2){cx, hi - 4}, (Vector2){cx - 4, hi + 4}, col);
            continue;
        }
        if (pl[i].n > 1) DrawLineEx((Vector2){cx, lo}, (Vector2){cx, hi}, 1, Fade(col, 0.6f));
        for (int q = 0; q < pl[i].n; q++) {
            float cy = top + (5 - pl[i].str[q]) * gap;
            if (pl[i].exact[q]) {
                char f[8]; snprintf(f, sizeof f, "%d", pl[i].fret[q]);
                float tw = text_w(f, 14);
                DrawRectangleRec((Rectangle){cx - tw / 2 - 1, cy - 5, tw + 2, 10}, (Color){255, 251, 238, 255});
                text(f, cx - tw / 2, cy - 8, 14, col);
            } else {
                DrawLineEx((Vector2){cx - 4, cy - 4}, (Vector2){cx + 4, cy + 4}, 1.8f, col);
                DrawLineEx((Vector2){cx - 4, cy + 4}, (Vector2){cx + 4, cy - 4}, 1.8f, col);
            }
        }
    }
}

static void draw_side(Rectangle area) {
    DrawRectangleRec(area, PANEL);
    float x = area.x + 14, y = area.y + 10;
    if (!app.loaded) return;
    char line[256], k[32];
    key_name(&app.s, k);
    snprintf(line, sizeof line, "%s", app.s.title);
    fit_text(line, 22, area.width - 28);
    text(line, x, y, 22, INK); y += 28;
    {
        /* repeats, endings and jumps make the song longer than the page */
        static int ws[1024], wl[1024];
        int played = score_play_segments(&app.s, ws, wl, 1024);
        if (played != app.s.nmeasures)
            snprintf(line, sizeof line, "Key %s   Time %d/%d   %d measures (%d played with repeats)", k, app.s.ts_num, app.s.ts_den, app.s.nmeasures, played);
        else
            snprintf(line, sizeof line, "Key %s   Time %d/%d   %d measures", k, app.s.ts_num, app.s.ts_den, app.s.nmeasures);
    }
    text(line, x, y, 18, INK); y += 24;
    const Suggestion *g = &app.sg[app.level];
    reg("levelinfo", (Rectangle){x - 6, y - 4, area.width - 16, 26});
    if (g->capo) { snprintf(line, sizeof line, g->capo == app.s.sheet_capo ? "Capo on fret %d, as this sheet's chords need (shapes shown)" : "Capo on fret %d (shapes shown; sounding chord in brackets)", g->capo); text(line, x, y, 17, ACCENT); }
    else text(app.level == LEVEL_EASY ? "Open chords only" : app.level == LEVEL_NORMAL ? "Barre chords allowed" : "Best-matching chords", x, y, 17, ACCENT);
    y += 26;
    {
        /* how the guitar plays: the pattern of one measure, the stroke being played lit */
        StrumPattern pat;
        strum_pattern(&app.s, app.strum_kind, &pat);
        int fingers = app.strum_kind >= STRUM_FINGERS;
        float sh = fingers ? 84 : 46;
        reg("strum", (Rectangle){x - 6, y, area.width - 16, sh});
        text(fingers ? "Pick" : "Strum", x, y + 14, 17, INK);
        char bl[48]; snprintf(bl, sizeof bl, "%s", pat.name);
        if (button(bl, x + 54, y + 6, 96, 32, 0)) {
            do app.strum_kind = (app.strum_kind + 1) % STRUM_COUNT; while (app.strum_kind == STRUM_SHEET && !app.s.npicks);
            app.strum_chosen = 1;
            restart_playback();
        }
        if (CheckCollisionPointRec(mouse_pos(), (Rectangle){x + 54, y + 6, 96, 32})) {
            app.hint = app.s.npicks ? "How the guitar plays the chords (click to change):\nBeats: a down stroke on every beat\nFolk: D - D U - U D U (in 4/4)\nEighths: down on the beat, up on the \"and\"\nFingers: fingerstyle, one string after another\nAs printed: the picking and strumming on this sheet's TAB"
                                    : "How the guitar plays the chords (click to change):\nBeats: a down stroke on every beat\nFolk: D - D U - U D U (in 4/4)\nEighths: down on the beat, up on the \"and\"\nFingers: fingerstyle, one string after another";
            app.hint_at = mouse_pos();
        }
        /* which slot is sounding */
        int cur = -1, mnow = 0, off = -1;
        int pt = app.playing ? player_tick(app.pl) : app.show_tick;
        if (pt >= 0 && app.s.nmeasures > 0) {
            while (mnow + 1 < app.s.nmeasures && app.s.mstart[mnow + 1] <= pt) mnow++;
            int ms = app.s.mstart[mnow], me = mnow + 1 < app.s.nmeasures ? app.s.mstart[mnow + 1] : app.s.end_tick;
            int ml = score_measure_len(&app.s), shift = me - ms < ml ? ml - (me - ms) : 0;
            if (app.play_chords) {
                off = pt - ms;
                if (off + shift >= 0 && pat.slot > 0) cur = (off + shift) / pat.slot;
                if (cur >= pat.nslots) cur = -1;
            }
        }
        if (fingers) draw_picking(g, mnow, off, x + 160, y + 2, area.x + area.width - 14 - (x + 160), sh - 6);
        else {
        float gx = x + 160, cw2 = (area.x + area.width - 14 - gx) / (pat.nslots > 0 ? pat.nslots : 1);
        if (cw2 > 34) cw2 = 34;
        for (int i = 0; i < pat.nslots; i++) {
            float cx = gx + i * cw2;
            Rectangle cell = {cx + 1, y + 2, cw2 - 2, 40};
            if (i == cur) DrawRectangleRec(cell, Fade(HILITE, 0.6f));
            else DrawRectangleRec(cell, (Color){255, 251, 238, 255});
            float tw = text_w(pat.count[i], 14);
            text(pat.count[i], cx + (cw2 - tw) / 2, y + 3, 14, Fade(INK, 0.7f));
            float ax = cx + cw2 / 2, top = y + 20, bot = y + 38;
            if (pat.grid[i] == 'D' || pat.grid[i] == 'U') {
                int beat_start = i == 0;
                Color col = beat_start ? ACCENT : INK;
                float th = pat.grid[i] == 'D' ? 2.5f : 1.8f;
                DrawLineEx((Vector2){ax, top}, (Vector2){ax, bot}, th, col);
                if (pat.grid[i] == 'D') DrawTriangle((Vector2){ax - 5, bot - 6}, (Vector2){ax, bot + 1}, (Vector2){ax + 5, bot - 6}, col);
                else DrawTriangle((Vector2){ax + 5, top + 6}, (Vector2){ax, top - 1}, (Vector2){ax - 5, top + 6}, col);
            } else {
                DrawLineEx((Vector2){ax - 4, (top + bot) / 2}, (Vector2){ax + 4, (top + bot) / 2}, 1.5f, Fade(INK, 0.35f));
            }
        }
        }
        y += sh + 2;
    }
    reg("chart", (Rectangle){x - 6, y - 4, area.width - 16, area.y + area.height * 0.55f - y + 34});
    reg("info", (Rectangle){x - 6, area.y + 36, area.width - 16, 26});
    /* chord chart: 4 measures per row */
    int fl = key_prefers_flats(&app.s);
    float cw = (area.width - 28) / 4.0f, ch = 30;
    int ptick = app.playing ? player_tick(app.pl) : app.show_tick;
    int si = 0;
    float chart_bottom = area.y + area.height * 0.55f;
    /* a long song: the rows follow the music */
    int rows = (int)((chart_bottom - y) / ch) + 1, nrows = (app.s.nmeasures + 3) / 4, row0 = 0, mcur = -1;
    if (rows < 1) rows = 1;
    for (int m = 0; ptick >= 0 && m < app.s.nmeasures; m++) if (app.s.mstart[m] <= ptick) mcur = m;
    if (mcur >= 0 && nrows > rows) {
        row0 = mcur / 4 - rows / 2;
        if (row0 > nrows - rows) row0 = nrows - rows;
        if (row0 < 0) row0 = 0;
    }
    for (int m = 0; m < app.s.nmeasures; m++) {
        float cx = x + (m % 4) * cw, cy = y + (m / 4 - row0) * ch;
        if (m / 4 >= row0 + rows) { text("...", x, cy, 18, INK); break; }
        int a = app.s.mstart[m], b = m + 1 < app.s.nmeasures ? app.s.mstart[m + 1] : app.s.end_tick + 1;
        int cur = ptick >= a && ptick < b;
        if (m / 4 >= row0) DrawRectangleRec((Rectangle){cx, cy, cw - 4, ch - 4}, cur ? Fade(HILITE, 0.6f) : (Color){255, 251, 238, 255});
        if (m / 4 >= row0) DrawRectangleLinesEx((Rectangle){cx, cy, cw - 4, ch - 4}, 1, Fade(INK, 0.4f));
        char cell[64] = "";
        for (; si < g->nslots && g->slots[si].start < b; si++) {
            if (g->slots[si].start < a) continue;
            char nm[24]; chord_name(g->capo ? &g->slots[si].shape : &g->slots[si].sounding, nm, g->capo ? 0 : fl);
            if (cell[0]) strcat(cell, " ");
            strncat(cell, nm, sizeof cell - strlen(cell) - 1);
        }
        if (!cell[0]) strcpy(cell, "-");
        if (m / 4 >= row0) text(cell, cx + 6, cy + 5, 17, INK);
    }
    reg("diagrams", (Rectangle){x - 6, area.y + area.height * 0.55f + 30, area.width - 16, area.height * 0.45f - 34});
    /* diagrams of the chords used */
    float dy = chart_bottom + 40;
    ScChord uniq[24]; int vi[24], nu = 0;
    for (int i = 0; i < g->nslots && nu < 24; i++) {
        if (g->slots[i].shape.root < 0) continue;
        int dup = 0;
        for (int j = 0; j < nu; j++) if (uniq[j].root == g->slots[i].shape.root && uniq[j].quality == g->slots[i].shape.quality) dup = 1;
        if (!dup) { vi[nu] = g->slots[i].voicing; uniq[nu++] = g->slots[i].shape; }
    }
    float dw = (area.width - 28) / 5.0f;
    const ChordSlot *now = NULL;   /* the chord being played: its diagram is lit */
    for (int i = 0; ptick >= 0 && i < g->nslots; i++) if (g->slots[i].start <= ptick && ptick < g->slots[i].start + g->slots[i].len) now = &g->slots[i];
    for (int i = 0; i < nu; i++) {
        float ddx = x + (i % 5) * dw, ddy = dy + (i / 5) * (dw * 1.35f);
        if (ddy + dw * 1.25f > area.y + area.height) break;
        char nm[24]; chord_name(&uniq[i], nm, g->capo ? 0 : fl);
        if (now && now->shape.root == uniq[i].root && now->shape.quality == uniq[i].quality)
            DrawRectangleRec((Rectangle){ddx - 2, ddy - 3, dw - 6, dw * 1.3f}, Fade(HILITE, 0.35f));
        draw_diagram(guitar_voicing(&app.db, uniq[i].root, uniq[i].quality, vi[i]), nm, ddx, ddy, dw - 8);
    }
}

static void save_dialog(const char *ext_unused, const char *desc_unused) {
    (void)ext_unused; (void)desc_unused;
    if (!app.loaded) return;
    char def[1100];
    snprintf(def, sizeof def, "%s.mid", app.s.title[0] ? app.s.title : "score");
    const char *pats[5] = {"*.mid", "*.musicxml", "*.abc", "*.wav", "*.png"};
    const char *out = tinyfd_saveFileDialog("Save as MIDI (.mid), MusicXML (.musicxml), ABC (.abc), audio (.wav) or the sheet with chords (.png)", def, 5, pats, "MIDI, MusicXML, ABC, WAV or PNG");
    if (!out) return;
    const char *ext = strrchr(out, '.');
    if (!ext) ext = ".mid";
    const Suggestion *g = &app.sg[app.level];
    ScChord *ch = malloc(sizeof(ScChord) * (g->nslots + 1));
    int *tk = malloc(sizeof(int) * (g->nslots + 1)), *ln = malloc(sizeof(int) * (g->nslots + 1));
    int (*vm)[6] = calloc(g->nslots + 1, sizeof *vm);
    for (int i = 0; i < g->nslots; i++) {
        ch[i] = g->slots[i].sounding; tk[i] = g->slots[i].start; ln[i] = g->slots[i].len;
        const Voicing *v = guitar_voicing(&app.db, g->slots[i].shape.root, g->slots[i].shape.quality, g->slots[i].voicing);
        for (int k = 0; v && k < v->nmidi; k++) vm[i][k] = v->midi[k] + g->capo;
    }
    int ok = 0;
    if (!strcmp(ext, ".mid") || !strcmp(ext, ".midi")) ok = midi_write(&app.s, out, tk, ln, (const int (*)[6])vm, g->nslots);
    else if (!strcmp(ext, ".musicxml") || !strcmp(ext, ".xml")) ok = musicxml_write(&app.s, out, ch, tk, g->nslots);
    else if (!strcmp(ext, ".abc")) ok = abc_write(&app.s, out, ch, tk, g->nslots);
    else if (!strcmp(ext, ".png")) ok = sheet_png_write(&app.s, g, &app.db, out) > 0;
    else if (!strcmp(ext, ".wav")) {
        Player *p = player_create(NULL, NULL, RATE);
        player_set_strum(p, app.strum_kind);
        player_load(p, &app.s, g, &app.db, app.play_melody, app.play_chords, app.play_piano, app.tempo_scale);
        int frames; float *buf = player_render_all(p, &frames);
        ok = wav_write(out, buf, frames, RATE);
        free(buf); player_destroy(p);
    }
    snprintf(app.status, sizeof app.status, ok ? "Saved %s" : "Could not save %s", out);
    free(ch); free(tk); free(ln); free(vm);
}

int main(int argc, char **argv) {
    sc_utf8_args(&argc, &argv);
    const char *shot = NULL, *file = NULL;
    int rescan_arg = 0, mouse_x = -1, mouse_y = -1;
    app.hover_slot = -1;
    app.level = LEVEL_EASY; app.play_melody = 1; app.play_chords = 1; app.tempo_scale = 1.0; app.show_tick = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--rescan")) rescan_arg = 1;
        else if (!strcmp(argv[i], "--record") && i + 2 < argc) {
            FILE *sf = sc_fopen(argv[i + 1], "r");
            char line[700];
            while (sf && fgets(line, sizeof line, sf) && g_nsteps < 128) {
                DemoStep *d = &g_steps[g_nsteps];
                if (line[0] == '#' || line[0] == '\n') continue;
                d->arg[0] = 0;
                int n = 0;
                if (sscanf(line, "%lf %15s %n", &d->t, d->act, &n) >= 2) {
                    snprintf(d->arg, sizeof d->arg, "%s", line + n);
                    d->arg[strcspn(d->arg, "\r\n")] = 0;
                    g_nsteps++;
                }
            }
            if (sf) fclose(sf);
            snprintf(g_rec_dir, sizeof g_rec_dir, "%s", argv[i + 2]);
            char fp[700]; snprintf(fp, sizeof fp, "%s/frames.rgba", g_rec_dir);
            g_rec = sc_fopen(fp, "wb");
            if (!g_rec) { fprintf(stderr, "cannot write %s\n", fp); return 1; }
            i += 2;
        }
        else if (!strcmp(argv[i], "--mouse") && i + 2 < argc) { mouse_x = atoi(argv[i + 1]); mouse_y = atoi(argv[i + 2]); i += 2; }
        else if (!strcmp(argv[i], "--strum") && i + 1 < argc) { i++; int k = strum_kind_parse(argv[i]); if (k >= 0) { app.strum_kind = k; app.strum_chosen = 1; } }
        else if (!strcmp(argv[i], "--at") && i + 1 < argc) app.show_tick = (int)(atof(argv[++i]) * TPQ);
        else if (!strcmp(argv[i], "--level") && i + 1 < argc) { i++; app.level = !strcmp(argv[i], "normal") ? LEVEL_NORMAL : !strcmp(argv[i], "difficult") ? LEVEL_HARD : LEVEL_EASY; }
        else file = argv[i];
    }
    sc_init_paths(argv[0]);
    SetConfigFlags(FLAG_MSAA_4X_HINT | (g_rec ? 0 : FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI) | (shot ? FLAG_WINDOW_HIDDEN : 0));
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(1440, 880, "Chords Maker");
    g_t0 = GetTime(); TM("InitWindow");
    SetTargetFPS(g_rec ? 0 : 60);
    if (g_rec) { g_mouse_fixed = 1; g_mouse_at = (Vector2){-100, -100}; }
    char path[1100];
    if (sc_find_data("logo.png", path, sizeof path)) {
        size_t ln = 0; unsigned char *lb = sc_read_file(path, &ln);   /* (raylib cannot open every path) */
        Image ic = {0};
        if (lb) ic = LoadImageFromMemory(".png", lb, (int)ln);
        free(lb);
        if (ic.data) {
            ImageFormat(&ic, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            app.logo = LoadTextureFromImage(ic); app.have_logo = 1;
            SetTextureFilter(app.logo, TEXTURE_FILTER_BILINEAR);
            Image small = ImageCopy(ic); ImageResize(&small, 64, 57);
            SetWindowIcon(small);
            UnloadImage(small); UnloadImage(ic);
        }
    }
    uifont_init();
    TM("logo + font");
    if (!guitar_load_default(&app.db, argv[0])) snprintf(app.status, sizeof app.status, "chord database not found (data/chords-db-guitar.json)");
    if (!shot && !g_rec) {
        InitAudioDevice();
        app.audio_ok = IsAudioDeviceReady();
        if (app.audio_ok) {
            SetAudioStreamBufferSizeDefault(CHUNK);
            app.stream = LoadAudioStream(RATE, 32, 2);
        }
    }
    TM("chord db + audio");
    app.pl = player_create(NULL, argv[0], RATE);
    TM("player (SoundFont)");
    if (!app.status[0]) snprintf(app.status, sizeof app.status, "Ready. Playback voice: %s", player_voice_name(app.pl));
    if (file) open_file_ex(file, rescan_arg);

    int frames = 0;
    while (!WindowShouldClose()) {
        if (IsFileDropped()) {
            FilePathList fl = LoadDroppedFiles();
            if (fl.count) open_file(fl.paths[0]);
            UnloadDroppedFiles(fl);
        }
        while (g_rec && g_step < g_nsteps && g_steps[g_step].t <= g_vt + 1e-6) {
            /* the demo script: open FILE, play, stop, level L, strum S, piano on|off, point N, nopoint, caption TEXT, end */
            DemoStep *d = &g_steps[g_step++];
            if (!strcmp(d->act, "open")) { open_file(d->arg); poll_loading(); }
            else if (!strcmp(d->act, "play")) start_playback();
            else if (!strcmp(d->act, "stop")) stop();
            else if (!strcmp(d->act, "level")) { app.level = !strcmp(d->arg, "normal") ? LEVEL_NORMAL : !strcmp(d->arg, "difficult") ? LEVEL_HARD : LEVEL_EASY; restart_playback(); }
            else if (!strcmp(d->act, "strum")) { int k = strum_kind_parse(d->arg); if (k >= 0) app.strum_kind = k; restart_playback(); }
            else if (!strcmp(d->act, "point")) g_demo_hover = atoi(d->arg);
            else if (!strcmp(d->act, "click") || !strcmp(d->act, "move") || !strcmp(d->act, "openclick") || !strcmp(d->act, "saveclick")) {
                /* glide the pointer to a button or area, then (click*) press it */
                const char *target = d->arg;
                if (!strcmp(d->act, "openclick")) { snprintf(g_demo_file, sizeof g_demo_file, "%s", d->arg); target = "Open..."; }
                if (!strcmp(d->act, "saveclick")) { g_save_secs = atof(d->arg) > 0 ? atof(d->arg) : 4; target = "Save as..."; }
                Rectangle r;
                if (region(target, &r)) {
                    g_from = g_cur; g_to = (Vector2){r.x + r.width * 0.55f, r.y + r.height * 0.6f}; g_mt0 = g_vt; g_mdur = 0.7;
                    snprintf(g_click_target, sizeof g_click_target, "%s", strcmp(d->act, "move") ? target : "");
                    g_demo_hover = -1;
                }
            }
            else if (!strcmp(d->act, "hl")) {
                char nm[32]; double secs = 2.5;
                if (sscanf(d->arg, "%31s %lf", nm, &secs) >= 1) { snprintf(g_hl, sizeof g_hl, "%s", nm); g_hl_until = g_vt + secs; }
            }
            else if (!strcmp(d->act, "card")) { snprintf(g_card, sizeof g_card, "%s", d->arg); g_card_t0 = g_vt; g_card_t1 = 1e9; }
            else if (!strcmp(d->act, "nocard")) g_card_t1 = g_vt;
            else if (!strcmp(d->act, "nopoint")) { g_demo_hover = -1; g_mouse_at = (Vector2){-100, -100}; }
            else if (!strcmp(d->act, "caption")) snprintf(g_caption, sizeof g_caption, "%s", d->arg);
            else if (!strcmp(d->act, "end")) g_vt = 1e9;
        }
        if (g_rec && g_vt >= 1e8) break;
        if (g_rec) {
            if (g_mt0 >= 0) {
                double f = (g_vt - g_mt0) / g_mdur; if (f > 1) f = 1;
                double e = f * f * (3 - 2 * f);
                g_cur = (Vector2){g_from.x + (float)e * (g_to.x - g_from.x), g_from.y + (float)e * (g_to.y - g_from.y)};
                if (f >= 1) {
                    g_mt0 = -1;
                    if (g_click_target[0]) { snprintf(g_fire, sizeof g_fire, "%s", g_click_target); g_click_target[0] = 0; g_ripple_t = g_vt; g_ripple_at = g_cur; }
                }
            }
            g_mouse_fixed = 1; g_mouse_at = g_cur;
        }
        poll_loading();
        feed_audio();
        int W = GetScreenWidth(), H = GetScreenHeight();
        if (mouse_x >= 0) { g_mouse_fixed = 1; g_mouse_at = (Vector2){(float)mouse_x, (float)mouse_y}; }   /* --mouse: for screenshots */
        if (g_rec) g_nreg = 0;
        BeginDrawing();
        ClearBackground(BG);
        /* toolbar */
        DrawRectangle(0, 0, W, 54, PANEL);
        float bx = 10;
        if (app.have_logo) { DrawTextureEx(app.logo, (Vector2){bx, 4}, 0, 46.0f / app.logo.height, WHITE); bx += 58; }
        if (button("Open...", bx, 10, 90, 34, 0)) {
            if (g_rec) { if (g_demo_file[0]) open_file(g_demo_file); }   /* demo: the script's file, no dialog */
            else {
                const char *pats[] = {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.pdf", "*.abc"};
                const char *f = tinyfd_openFileDialog("Open a score", "", 6, pats, "Scores (images, PDF, ABC)", 0);
                if (f) open_file(f);
            }
        }
        bx += 100;
        if (button(app.playing ? "Stop" : "Play", bx, 10, 80, 34, app.playing)) { if (app.playing) stop(); else start_playback(); }
        bx += 90;
        if (button("Melody", bx, 10, 84, 34, app.play_melody)) { app.play_melody = !app.play_melody; restart_playback(); }
        bx += 90;
        if (button("Chords", bx, 10, 84, 34, app.play_chords)) { app.play_chords = !app.play_chords; restart_playback(); }
        bx += 90;
        if (app.loaded && app.s.nacc > 0) {
            /* the score's own piano part: played together with the melody, never on its own */
            if (button("Piano", bx, 10, 76, 34, app.play_piano)) { app.play_piano = !app.play_piano; restart_playback(); }
            bx += 82;
        }
        bx += 10;
        for (int l = 0; l < NLEVELS; l++) {
            static const char *L[] = {"Easy", "Normal", "Difficult"};
            if (button(L[l], bx, 10, 84, 34, app.level == l)) { app.level = l; restart_playback(); }
            bx += 88;
        }
        bx += 10;
        if (button("-", bx, 10, 30, 34, 0) && app.loaded) { app.transpose--; score_transpose(&app.s, -1); analyse(); }
        char tr[32]; snprintf(tr, sizeof tr, "Key %+d", app.transpose);
        text(tr, bx + 36, 18, 17, INK);
        if (button("+", bx + 98, 10, 30, 34, 0) && app.loaded) { app.transpose++; score_transpose(&app.s, 1); analyse(); }
        bx += 140;
        char tp[32]; snprintf(tp, sizeof tp, "%d%%", (int)lround(app.tempo_scale * 100));
        if (button("<", bx, 10, 26, 34, 0) && app.tempo_scale > 0.3) app.tempo_scale -= 0.1;
        text(tp, bx + 32, 18, 17, INK);
        if (button(">", bx + 80, 10, 26, 34, 0) && app.tempo_scale < 2.0) app.tempo_scale += 0.1;
        bx += 116;
        static const char *NT[] = {"Read as: Auto", "Read as: Staff", "Read as: TAB", "Read as: Jianpu", "Read as: Chords"};
        if (button(NT[app.notation], bx, 10, 150, 34, app.notation != 0)) { app.notation = (app.notation + 1) % 5; if (app.path[0]) open_file(app.path); }
        if (CheckCollisionPointRec(mouse_pos(), (Rectangle){bx, 10, 150, 34})) {
            app.hint = "What kind of sheet music this is (click to change, the page is read again):\n"
                       "Auto: the app works it out (use this unless it reads the page wrongly)\n"
                       "Staff: ordinary notes on five lines\n"
                       "TAB: guitar tablature, fret numbers on six lines\n"
                       "Jianpu: numbered notation, digits 1 to 7\n"
                       "Chords: a chord sheet, chord names over lyrics";
            app.hint_at = (Vector2){bx, 48};
        }
        bx += 158;
        if (app.loaded && app.npages > 0) {
            if (button("On sheet", bx, 10, 84, 34, app.sheet_chords)) app.sheet_chords = !app.sheet_chords;
            bx += 92;
        }
        float ex = W - 110.0f;
        if (ex < bx) ex = bx;
        if (button("Save as...", ex, 10, 100, 34, 0)) {
            if (g_rec && app.loaded) {
                /* demo: save the page with its chords as PNG and show it */
                char pp[700]; snprintf(pp, sizeof pp, "%s/sheet.png", g_rec_dir);
                if (sheet_png_write(&app.s, &app.sg[app.level], &app.db, pp) > 0) {
                    if (g_have_png) UnloadTexture(g_png);
                    g_png = LoadTexture(pp); g_have_png = g_png.id != 0; g_png_until = g_vt + g_save_secs;
                    snprintf(app.status, sizeof app.status, "Saved %s.png (the page with its chords and a chord chart)", app.s.title);
                }
            } else save_dialog(NULL, NULL);
        }
        /* panes */
        float side = W * 0.38f; if (side < 420) side = 420;
        draw_page_view((Rectangle){0, 56, W - side, H - 56 - 28});
        draw_side((Rectangle){W - side, 56, side, H - 56 - 28});
        if (app.hover_slot >= 0 && app.loaded && app.hover_slot < app.sg[app.level].nslots) {
            /* the fingering of the chord name under the mouse */
            const Suggestion *g = &app.sg[app.level];
            const ChordSlot *sl = &g->slots[app.hover_slot];
            char nm[24]; chord_name(g->capo ? &sl->shape : &sl->sounding, nm, g->capo ? 0 : key_prefers_flats(&app.s));
            float pw = 150, ph = pw * 1.25f + 30;
            float px = app.hover_at.x, py = app.hover_at.y;
            if (px + pw + 10 > W) px = W - pw - 10;
            if (py + ph + 10 > H) py = app.hover_at.y - ph - 40;
            DrawRectangleRounded((Rectangle){px - 8, py - 8, pw + 16, ph + 16}, 0.08f, 6, (Color){255, 252, 240, 250});
            DrawRectangleRoundedLinesEx((Rectangle){px - 8, py - 8, pw + 16, ph + 16}, 0.08f, 6, 1.2f, INK);
            draw_diagram(guitar_voicing(&app.db, sl->shape.root, sl->shape.quality, sl->voicing), nm, px, py, pw);
            if (g->capo) { char cp[32]; snprintf(cp, sizeof cp, "capo %d", g->capo); text(cp, px, py + ph - 14, 14, ACCENT); }
        }
        app.hover_slot = -1;
        if (app.hint) {
            /* tooltip, on top of everything */
            const char *h = app.hint; int nlines = 1; float wmax = 0;
            char line[256]; const char *p = h;
            while (*p) { const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p); if (n > 255) n = 255; memcpy(line, p, n); line[n] = 0; float w = text_w(line, 16); if (w > wmax) wmax = w; if (!e) break; p = e + 1; nlines++; }
            float hx = app.hint_at.x, hy = app.hint_at.y + 18;
            if (hx + wmax + 20 > W) hx = W - wmax - 20;
            DrawRectangleRec((Rectangle){hx, hy, wmax + 16, nlines * 20 + 10}, (Color){255, 252, 240, 250});
            DrawRectangleLinesEx((Rectangle){hx, hy, wmax + 16, nlines * 20 + 10}, 1, INK);
            p = h; float ly = hy + 5;
            while (*p) { const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p); if (n > 255) n = 255; memcpy(line, p, n); line[n] = 0; text(line, hx + 8, ly, 16, INK); ly += 20; if (!e) break; p = e + 1; }
            app.hint = NULL;
        }
        DrawRectangle(0, H - 28, W, 28, PANEL);
        text(app.status, 10, H - 24, 17, INK);
        if (app.loaded && app.npages > 0 && !loading) {
            /* read the page again in other ways, for notes that were missed */
            if (button("Rescan", W - 96.0f, H - 27.0f, 88, 26, 0)) { stop(); open_file_ex(app.path, 1); }
        }
        if (g_rec) {
            if (g_hl[0] && g_vt < g_hl_until) {
                /* highlight: a pulsing outline around an area being explained */
                Rectangle r;
                if (region(g_hl, &r)) {
                    float pulse = 0.55f + 0.45f * sinf((float)(g_vt * 6.0));
                    Rectangle o = {r.x - 6, r.y - 6, r.width + 12, r.height + 12};
                    DrawRectangleRounded(o, 0.12f, 8, Fade(HILITE, 0.10f + 0.08f * pulse));
                    DrawRectangleRoundedLinesEx(o, 0.12f, 8, 4.0f, Fade(HILITE, 0.6f + 0.4f * pulse));
                }
            }
            if (g_have_png && g_vt < g_png_until) {
                /* the saved PNG, shown over the window */
                DrawRectangle(0, 0, W, H, Fade(BLACK, 0.55f));
                float sc = fminf((W * 0.86f) / g_png.width, (H * 0.80f) / g_png.height);
                float pw = g_png.width * sc, ph = g_png.height * sc, px = (W - pw) / 2, py = 30;
                /* show the top of the page (the chord chart and the first lines) large */
                float sc2 = (W * 0.62f) / g_png.width; if (sc2 > sc) { sc = sc2; pw = g_png.width * sc; px = (W - pw) / 2; ph = fminf(g_png.height * sc, H * 0.80f); }
                DrawRectangle((int)px - 4, (int)py - 4, (int)pw + 8, (int)ph + 8, (Color){255, 252, 240, 255});
                BeginScissorMode((int)px, (int)py, (int)pw, (int)ph);
                DrawTextureEx(g_png, (Vector2){px, py}, 0, sc, WHITE);
                EndScissorMode();
                DrawRectangleLinesEx((Rectangle){px - 4, py - 4, pw + 8, ph + 8}, 2, INK);
            }
            if (g_caption[0] && !(g_card[0] && g_vt < g_card_t1 + 0.35)) {
                float fs = 30, tw = text_w(g_caption, fs);
                Rectangle r = {(W - tw) / 2 - 24, H - 28 - 72, tw + 48, fs + 24};
                DrawRectangleRounded(r, 0.3f, 8, Fade((Color){40, 34, 28, 255}, 0.88f));
                text(g_caption, (W - tw) / 2, r.y + 12, fs, (Color){255, 246, 214, 255});
            }
            if (g_card[0] && g_vt >= g_card_t0 && g_vt < g_card_t1 + 0.35) {
                /* title card: "Title|line|line|..." */
                float a = (float)fminf(1.0, (g_vt - g_card_t0) / 0.35);
                if (g_vt > g_card_t1) a = (float)fmax(0.0, 1.0 - (g_vt - g_card_t1) / 0.35);
                DrawRectangle(0, 0, W, H, Fade(BG, a));
                char buf[600]; snprintf(buf, sizeof buf, "%s", g_card);
                char *parts[12]; int np = 0;
                for (char *p = strtok(buf, "|"); p && np < 12; p = strtok(NULL, "|")) parts[np++] = p;
                float y = H * 0.18f;
                if (app.have_logo) {
                    float lh = 150, sc = lh / app.logo.height;
                    DrawTextureEx(app.logo, (Vector2){(W - app.logo.width * sc) / 2, y}, 0, sc, Fade(WHITE, a));
                    y += lh + 26;
                }
                if (np > 0) { float fs = 62, tw = text_w(parts[0], fs); text(parts[0], (W - tw) / 2, y, fs, Fade(ACCENT, a)); y += fs + 22; }
                for (int i = 1; i < np; i++) {
                    float fs = 31, tw = text_w(parts[i], fs);
                    int bullet = parts[i][0] == '*';
                    const char *t = bullet ? parts[i] + 1 : parts[i];
                    tw = text_w(t, fs);
                    if (bullet) {
                        float bx2 = (W - tw) / 2 - 22;
                        DrawCircle((int)bx2, (int)(y + fs * 0.55f), 6, Fade(ACCENT, a));
                    }
                    text(t, (W - tw) / 2, y, fs, Fade(INK, a));
                    y += fs + 16;
                }
            }
            /* the pointer, and a ripple where it clicks */
            if (g_vt - g_ripple_t < 0.45) {
                float f = (float)((g_vt - g_ripple_t) / 0.45);
                DrawCircleLines((int)g_ripple_at.x, (int)g_ripple_at.y, 8 + 26 * f, Fade(ACCENT, 1 - f));
                DrawCircleLines((int)g_ripple_at.x, (int)g_ripple_at.y, 7 + 26 * f, Fade(ACCENT, 1 - f));
            }
            if (!(g_card[0] && g_vt < g_card_t1)) {
                Vector2 p = g_cur;
                Vector2 a1 = p, a2 = {p.x, p.y + 26}, a3 = {p.x + 18, p.y + 19};
                Vector2 o1 = {p.x - 2, p.y - 3}, o2 = {p.x - 2, p.y + 30}, o3 = {p.x + 23, p.y + 21};
                DrawTriangle(o1, o2, o3, WHITE);
                DrawTriangle(a1, a2, a3, (Color){30, 26, 22, 255});
                DrawLineEx((Vector2){p.x + 6, p.y + 20}, (Vector2){p.x + 11, p.y + 31}, 4, (Color){30, 26, 22, 255});
            }
        }
        EndDrawing();
        g_fire[0] = 0;
        if (g_rec) {
            Image im = LoadImageFromScreen();
            ImageFormat(&im, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            /* every frame the same size (display scaling may change the framebuffer) */
            if (im.width != 1440 || im.height != 880) ImageResize(&im, 1440, 880);
            if (frames == 0) printf("record %dx%d at %d fps\n", im.width, im.height, REC_FPS);
            fwrite(im.data, 4, (size_t)im.width * im.height, g_rec);
            UnloadImage(im);
            frames++;
            g_vt += 1.0 / REC_FPS;
            continue;
        }
        if (frames < 3 && !loading) TM("frame");
        if (shot && !loading && ++frames >= 3) {
            Image im = LoadImageFromScreen();
            ExportImage(im, shot);
            if (uifont_missing(app.s.title)) fprintf(stderr, "no font for %d characters of the title\n", uifont_missing(app.s.title));
            UnloadImage(im);
            break;
        }
    }
    if (g_rec) {
        fclose(g_rec);
        char wp[700]; snprintf(wp, sizeof wp, "%s/audio.wav", g_rec_dir);
        wav_write(wp, g_wav, (int)g_wav_n, RATE);
        printf("recorded %d frames, %.1f s\n", frames, frames / (double)REC_FPS);
    }
    while (loading && !job.done) WaitTime(0.05);   /* do not exit under a running reader */
    stop();
    if (app.audio_ok) { UnloadAudioStream(app.stream); CloseAudioDevice(); }
    player_destroy(app.pl);
    CloseWindow();
    return 0;
}
