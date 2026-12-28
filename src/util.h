/* util.h - small portable helpers */
#ifndef SC_UTIL_H
#define SC_UTIL_H
#include <stdio.h>
#include <stddef.h>

FILE *sc_fopen(const char *utf8_path, const char *mode);   /* UTF-8 paths on Windows too */
unsigned char *sc_read_file(const char *utf8_path, size_t *len);  /* NUL-terminated, free() */


/* the program's arguments as UTF-8 (Windows hands them over in the system's code page, which
   loses Chinese file names), and UTF-8 text in its console */
void sc_utf8_args(int *argc, char ***argv);

/* data files (chord database, fonts, SoundFont) are looked up next to the executable,
   in ../data, ../share/chords-maker, ./data and the folder given by CHORDSMAKER_DATA */
void sc_init_paths(const char *argv0);
int  sc_find_data(const char *name, char *out, size_t n);   /* 1 if found */
/* run fn(arg) on a new detached thread; 1 on success */
int sc_thread_run(int (*fn)(void *), void *arg);
#endif
