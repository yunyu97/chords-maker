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
#include "sheet.h"
#include "strum.h"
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
    int strum_kind;     /* STRUM_*: how the guitar strums (shown in the side panel) */
    const char *hint; Vector2 hint_at;   /* a tooltip to draw on top this frame */
    int hover_slot; Vector2 hover_at;    /* a chord name on the sheet under the mouse (-1 none) */
    float scroll;
    char path[1024];
    char status[512];
    Font font; int have_font;
    Texture2D logo; int have_logo;
    float sample[CHUNK * 2];
} App;

static App app;

/* ---- demo recording (--record SCRIPT OUTDIR): a scripted tour on a virtual 30 fps clock;
   every frame is written as raw RGBA to OUTDIR/frames.rgba and the sound to OUTDIR/audio.wav */
#define REC_FPS 30
typedef struct { double t; char act[16]; char arg[200]; } DemoStep;
static DemoStep g_steps[128]; static int g_nsteps, g_step;
static FILE *g_rec; static float *g_wav; static long g_wav_n, g_wav_cap;
static double g_vt;                 /* virtual time, seconds */
static char g_caption[200];
static int g_demo_hover = -1;       /* point at the n-th chord name on the page */
static char g_rec_dir[600];

/* the mouse, or a fixed point for screenshots (--mouse X Y) */
static int g_mouse_fixed; static Vector2 g_mouse_at;
static Vector2 mouse_pos(void) { return g_mouse_fixed ? g_mouse_at : GetMousePosition(); }

static void text(const char *t, float x, float y, float size, Color c) {
    if (app.have_font) DrawTextEx(app.font, t, (Vector2){x, y}, size, 0.5f, c);
    else DrawText(t, (int)x, (int)y, (int)size, c);
}
static float text_w(const char *t, float size) {
    return app.have_font ? MeasureTextEx(app.font, t, size, 0.5f).x : (float)MeasureText(t, (int)size);
}

static int button(const char *label, float x, float y, float w, float h, int active) {
    Rectangle r = {x, y, w, h};
    int hover = CheckCollisionPointRec(mouse_pos(), r);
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
    app.sheet_chords = app.s.nchords == 0;   /* printed chord names are already on the page */
    int nn = 0; for (int i = 0; i < app.s.nnotes; i++) if (app.s.notes[i].npitch) nn++;
    snprintf(app.status, sizeof app.status, "%s: %d melody notes%s, %d measures, %d chord symbols%s", GetFileName(job.path), nn,
             app.s.nacc ? " (piano part used for the chords; \"Piano\" plays it along)" : "", app.s.nmeasures, app.s.nchords,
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
                    g_mouse_fixed = 1; g_mouse_at = (Vector2){lx + tw / 2, ly + fs / 2};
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

static void draw_side(Rectangle area) {
    DrawRectangleRec(area, PANEL);
    float x = area.x + 14, y = area.y + 10;
    if (!app.loaded) return;
    char line[256], k[32];
    key_name(&app.s, k);
    snprintf(line, sizeof line, "%s", app.s.title);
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
    if (g->capo) { snprintf(line, sizeof line, "Capo on fret %d (shapes shown; sounding chord in brackets)", g->capo); text(line, x, y, 17, ACCENT); }
    else text(app.level == LEVEL_EASY ? "Open chords only" : app.level == LEVEL_NORMAL ? "Barre chords allowed" : "Best-matching chords", x, y, 17, ACCENT);
    y += 26;
    {
        /* how the guitar strums: the pattern of one measure, the stroke being played lit */
        StrumPattern pat;
        strum_pattern(&app.s, app.strum_kind, &pat);
        text("Strum", x, y + 14, 17, INK);
        char bl[48]; snprintf(bl, sizeof bl, "%s", pat.name);
        if (button(bl, x + 54, y + 6, 96, 32, 0)) {
            app.strum_kind = (app.strum_kind + 1) % STRUM_COUNT;
            if (app.playing) { double t = player_time(app.pl); start_playback(); player_seek(app.pl, t); }
        }
        if (CheckCollisionPointRec(mouse_pos(), (Rectangle){x + 54, y + 6, 96, 32}))
            { app.hint = "How the chords are strummed (click to change):\nBeats: a down stroke on every beat\nFolk: D - D U - U D U (in 4/4)\nEighths: down on the beat, up on the \"and\""; app.hint_at = mouse_pos(); }
        /* which slot is sounding */
        int cur = -1;
        int pt = app.playing ? player_tick(app.pl) : app.show_tick;
        if (pt >= 0 && app.s.nmeasures > 0 && app.play_chords) {
            int m = 0; while (m + 1 < app.s.nmeasures && app.s.mstart[m + 1] <= pt) m++;
            int ms = app.s.mstart[m], me = m + 1 < app.s.nmeasures ? app.s.mstart[m + 1] : app.s.end_tick;
            int ml = score_measure_len(&app.s), shift = me - ms < ml ? ml - (me - ms) : 0;
            int off = pt - ms + shift;
            if (off >= 0 && pat.slot > 0) cur = off / pat.slot;
            if (cur >= pat.nslots) cur = -1;
        }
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
        y += 48;
    }
    /* chord chart: 4 measures per row */
    int fl = key_prefers_flats(&app.s);
    float cw = (area.width - 28) / 4.0f, ch = 30;
    int ptick = app.playing ? player_tick(app.pl) : -1;
    int si = 0;
    float chart_bottom = area.y + area.height * 0.55f;
    for (int m = 0; m < app.s.nmeasures; m++) {
        float cx = x + (m % 4) * cw, cy = y + (m / 4) * ch;
        if (cy > chart_bottom) { text("...", x, cy, 18, INK); break; }
        int a = app.s.mstart[m], b = m + 1 < app.s.nmeasures ? app.s.mstart[m + 1] : app.s.end_tick + 1;
        int cur = ptick >= a && ptick < b;
        DrawRectangleRec((Rectangle){cx, cy, cw - 4, ch - 4}, cur ? Fade(HILITE, 0.6f) : (Color){255, 251, 238, 255});
        DrawRectangleLinesEx((Rectangle){cx, cy, cw - 4, ch - 4}, 1, Fade(INK, 0.4f));
        char cell[64] = "";
        for (; si < g->nslots && g->slots[si].start < b; si++) {
            if (g->slots[si].start < a) continue;
            char nm[24]; chord_name(g->capo ? &g->slots[si].shape : &g->slots[si].sounding, nm, g->capo ? 0 : fl);
            if (cell[0]) strcat(cell, " ");
            strncat(cell, nm, sizeof cell - strlen(cell) - 1);
        }
        if (!cell[0]) strcpy(cell, "-");
        text(cell, cx + 6, cy + 5, 17, INK);
    }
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
    for (int i = 0; i < nu; i++) {
        float ddx = x + (i % 5) * dw, ddy = dy + (i / 5) * (dw * 1.35f);
        if (ddy + dw * 1.25f > area.y + area.height) break;
        char nm[24]; chord_name(&uniq[i], nm, g->capo ? 0 : fl);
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
    const char *shot = NULL, *file = NULL;
    int rescan_arg = 0, mouse_x = -1, mouse_y = -1;
    app.hover_slot = -1;
    app.level = LEVEL_EASY; app.play_melody = 1; app.play_chords = 1; app.tempo_scale = 1.0; app.show_tick = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--rescan")) rescan_arg = 1;
        else if (!strcmp(argv[i], "--record") && i + 2 < argc) {
            FILE *sf = fopen(argv[i + 1], "r");
            char line[256];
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
            g_rec = fopen(fp, "wb");
            if (!g_rec) { fprintf(stderr, "cannot write %s\n", fp); return 1; }
            i += 2;
        }
        else if (!strcmp(argv[i], "--mouse") && i + 2 < argc) { mouse_x = atoi(argv[i + 1]); mouse_y = atoi(argv[i + 2]); i += 2; }
        else if (!strcmp(argv[i], "--strum") && i + 1 < argc) { i++; app.strum_kind = !strcmp(argv[i], "folk") ? STRUM_FOLK : !strcmp(argv[i], "eighths") ? STRUM_EIGHTHS : STRUM_BEATS; }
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
        Image ic = LoadImage(path);
        if (ic.data) {
            ImageFormat(&ic, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            app.logo = LoadTextureFromImage(ic); app.have_logo = 1;
            SetTextureFilter(app.logo, TEXTURE_FILTER_BILINEAR);
            Image small = ImageCopy(ic); ImageResize(&small, 64, 57);
            SetWindowIcon(small);
            UnloadImage(small); UnloadImage(ic);
        }
    }
    if (sc_find_data("fonts/DejaVuSans.ttf", path, sizeof path)) {
        app.font = LoadFontEx(path, 40, NULL, 0);
        if (app.font.texture.id) { app.have_font = 1; SetTextureFilter(app.font.texture, TEXTURE_FILTER_BILINEAR); }
    }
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
            else if (!strcmp(d->act, "level")) { app.level = !strcmp(d->arg, "normal") ? LEVEL_NORMAL : !strcmp(d->arg, "difficult") ? LEVEL_HARD : LEVEL_EASY; if (app.playing) { double t = player_time(app.pl); start_playback(); player_seek(app.pl, t); } }
            else if (!strcmp(d->act, "strum")) { app.strum_kind = !strcmp(d->arg, "folk") ? STRUM_FOLK : !strcmp(d->arg, "eighths") ? STRUM_EIGHTHS : STRUM_BEATS; if (app.playing) { double t = player_time(app.pl); start_playback(); player_seek(app.pl, t); } }
            else if (!strcmp(d->act, "point")) g_demo_hover = atoi(d->arg);
            else if (!strcmp(d->act, "nopoint")) { g_demo_hover = -1; g_mouse_at = (Vector2){-100, -100}; }
            else if (!strcmp(d->act, "caption")) snprintf(g_caption, sizeof g_caption, "%s", d->arg);
            else if (!strcmp(d->act, "end")) g_vt = 1e9;
        }
        if (g_rec && g_vt >= 1e8) break;
        poll_loading();
        feed_audio();
        int W = GetScreenWidth(), H = GetScreenHeight();
        if (mouse_x >= 0) { g_mouse_fixed = 1; g_mouse_at = (Vector2){(float)mouse_x, (float)mouse_y}; }   /* --mouse: for screenshots */
        BeginDrawing();
        ClearBackground(BG);
        /* toolbar */
        DrawRectangle(0, 0, W, 54, PANEL);
        float bx = 10;
        if (app.have_logo) { DrawTextureEx(app.logo, (Vector2){bx, 4}, 0, 46.0f / app.logo.height, WHITE); bx += 58; }
        if (button("Open...", bx, 10, 90, 34, 0)) {
            const char *pats[] = {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.pdf", "*.abc"};
            const char *f = tinyfd_openFileDialog("Open a score", "", 6, pats, "Scores (images, PDF, ABC)", 0);
            if (f) open_file(f);
        }
        bx += 100;
        if (button(app.playing ? "Stop" : "Play", bx, 10, 80, 34, app.playing)) { if (app.playing) stop(); else start_playback(); }
        bx += 90;
        if (button("Melody", bx, 10, 84, 34, app.play_melody)) { app.play_melody = !app.play_melody; if (app.playing) start_playback(); }
        bx += 90;
        if (button("Chords", bx, 10, 84, 34, app.play_chords)) { app.play_chords = !app.play_chords; if (app.playing) start_playback(); }
        bx += 90;
        if (app.loaded && app.s.nacc > 0) {
            /* the score's own piano part: played together with the melody, never on its own */
            if (button("Piano", bx, 10, 76, 34, app.play_piano)) { app.play_piano = !app.play_piano; if (app.playing) start_playback(); }
            bx += 82;
        }
        bx += 10;
        for (int l = 0; l < NLEVELS; l++) {
            static const char *L[] = {"Easy", "Normal", "Difficult"};
            if (button(L[l], bx, 10, 84, 34, app.level == l)) { app.level = l; if (app.playing) start_playback(); }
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
        if (button("Save as...", ex, 10, 100, 34, 0)) save_dialog(NULL, NULL);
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
        if (g_rec && g_caption[0]) {
            /* demo caption over the bottom of the page */
            float fs = 30, tw = text_w(g_caption, fs);
            Rectangle r = {(W - tw) / 2 - 24, H - 28 - 72, tw + 48, fs + 24};
            DrawRectangleRounded(r, 0.3f, 8, Fade((Color){40, 34, 28, 255}, 0.86f));
            text(g_caption, (W - tw) / 2, r.y + 12, fs, (Color){255, 246, 214, 255});
        }
        EndDrawing();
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
