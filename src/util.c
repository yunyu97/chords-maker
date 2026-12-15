#include "util.h"
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#endif

FILE *sc_fopen(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t wp[1024], wm[16];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wp, 1024) && MultiByteToWideChar(CP_UTF8, 0, mode, -1, wm, 16))
        return _wfopen(wp, wm);
#endif
    return fopen(path, mode);
}

unsigned char *sc_read_file(const char *path, size_t *len) {
    FILE *f = sc_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return NULL; }
    unsigned char *b = malloc((size_t)n + 1);
    size_t got = fread(b, 1, (size_t)n, f);
    b[got] = 0;
    fclose(f);
    if (len) *len = got;
    return b;
}

#include <string.h>
static char exe_dir[1024] = "";

void sc_init_paths(const char *argv0) {
    if (!argv0) return;
#ifdef _WIN32
    wchar_t wp[1024];
    if (GetModuleFileNameW(NULL, wp, 1024)) WideCharToMultiByte(CP_UTF8, 0, wp, -1, exe_dir, sizeof exe_dir, NULL, NULL);
    else snprintf(exe_dir, sizeof exe_dir, "%s", argv0);
#else
    snprintf(exe_dir, sizeof exe_dir, "%s", argv0);
#endif
    char *s1 = strrchr(exe_dir, '/'), *s2 = strrchr(exe_dir, '\\');
    if (s2 > s1) s1 = s2;
    if (s1) s1[1] = 0; else exe_dir[0] = 0;
}

static int exists(const char *p) { FILE *f = sc_fopen(p, "rb"); if (f) { fclose(f); return 1; } return 0; }

int sc_find_data(const char *name, char *out, size_t n) {
    const char *env = getenv("CHORDSMAKER_DATA");
    if (env && *env) { snprintf(out, n, "%s/%s", env, name); if (exists(out)) return 1; }
    const char *rel[] = {"data/", "../data/", "../share/chords-maker/", "../Resources/data/", "", "../../data/", NULL};
    for (int i = 0; rel[i]; i++) {
        snprintf(out, n, "%s%s%s", exe_dir, rel[i], name);
        if (exists(out)) return 1;
    }
    for (int i = 0; rel[i]; i++) { snprintf(out, n, "%s%s", rel[i], name); if (exists(out)) return 1; }
    return 0;
}

/* ---- a detached worker thread (Win32 or POSIX) */
typedef struct { int (*fn)(void *); void *arg; } ScThreadStart;
#ifdef _WIN32
static DWORD WINAPI sc_thread_main(LPVOID p) { ScThreadStart t = *(ScThreadStart *)p; free(p); return (DWORD)t.fn(t.arg); }
int sc_thread_run(int (*fn)(void *), void *arg) {
    ScThreadStart *t = malloc(sizeof *t); t->fn = fn; t->arg = arg;
    HANDLE h = CreateThread(NULL, 0, sc_thread_main, t, 0, NULL);
    if (!h) { free(t); return 0; }
    CloseHandle(h);
    return 1;
}
#else
#include <pthread.h>
static void *sc_thread_main(void *p) { ScThreadStart t = *(ScThreadStart *)p; free(p); t.fn(t.arg); return NULL; }
int sc_thread_run(int (*fn)(void *), void *arg) {
    ScThreadStart *t = malloc(sizeof *t); t->fn = fn; t->arg = arg;
    pthread_t th;
    if (pthread_create(&th, NULL, sc_thread_main, t)) { free(t); return 0; }
    pthread_detach(th);
    return 1;
}
#endif
