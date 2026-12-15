/* formats.h - text/file formats: ABC, MIDI, MusicXML, LilyPond, WAV. */
#ifndef SC_FORMATS_H
#define SC_FORMATS_H
#include "score.h"

int abc_read_string(const char *text, Score *s);
int abc_read_file(const char *path, Score *s);
/* chords (optional) are written as chord symbols */
int abc_write(const Score *s, const char *path, const ScChord *chords, const int *chord_tick, int nchords);

/* Standard MIDI file: track 1 melody (piano), track 2 chords (acoustic guitar) if given.
 * Each chord is played as the MIDI notes of its guitar voicing (voicing_midi, up to 6 per chord). */
int midi_write(const Score *s, const char *path,
               const int *chord_tick, const int *chord_len, const int (*voicing_midi)[6], int nchords);

int musicxml_write(const Score *s, const char *path, const ScChord *chords, const int *chord_tick, int nchords);

/* LilyPond source used to engrave test scores.
 * style: 0 = staff only, 1 = staff + chord names, 2 = staff + TAB, 3 = TAB only, 4 = staff with numeric time sig only,
 * 5 = voice staff with a piano accompaniment made from the chord symbols,
 * 6 = staff + chord names with guitar chord diagrams under them */
int lilypond_write(const Score *s, const char *path, int style);

int wav_write(const char *path, const float *stereo, int frames, int rate);

#endif
