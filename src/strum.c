/* strum.c - strum patterns for the guitar part, by time signature.
 *
 * "Beats": a down stroke on every beat (the first one stronger).
 * "Folk": the common folk/pop pattern, D - D U - U D U in 4/4 (D - D U D U in 3/4,
 *         D D U D D U in 6/8).
 * "Eighths": down on the beat, up on the "and", all through. */
#include "strum.h"
#include <string.h>
#include <stdio.h>

const char *strum_kind_name(int kind) {
    static const char *N[STRUM_COUNT] = {"Beats", "Folk", "Eighths", "Fingers", "As printed"};
    return kind >= 0 && kind < STRUM_COUNT ? N[kind] : "Beats";
}

int strum_kind_parse(const char *name) {
    static const char *N[STRUM_COUNT] = {"beats", "folk", "eighths", "fingers", "sheet"};
    for (int i = 0; i < STRUM_COUNT; i++) if (!strcmp(name, N[i])) return i;
    return -1;
}

void strum_pattern(const Score *s, int kind, StrumPattern *o) {
    memset(o, 0, sizeof *o);
    if (kind < 0 || kind >= STRUM_COUNT) kind = STRUM_BEATS;
    o->name = strum_kind_name(kind);
    if (kind >= STRUM_FINGERS) kind = STRUM_BEATS;
    int num = s->ts_num > 0 ? s->ts_num : 4, den = s->ts_den > 0 ? s->ts_den : 4;
    int compound = den == 8 && num % 3 == 0 && num >= 6;
    int eighth = TPQ / 2;
    if (den == 4 || compound) {
        /* counted in eighths */
        int n = den == 4 ? num * 2 : num;
        if (n > 24) n = 24;
        o->slot = eighth; o->nslots = n;
        for (int i = 0; i < n; i++) {
            if (den == 4) snprintf(o->count[i], 4, i % 2 ? "&" : "%d", i / 2 + 1);
            else snprintf(o->count[i], 4, i % 3 ? (i % 3 == 1 ? "&" : "a") : "%d", i / 3 + 1);
            o->grid[i] = '-';
        }
        if (kind == STRUM_BEATS) {
            for (int i = 0; i < n; i += compound ? 3 : 2) o->grid[i] = 'D';
        } else if (kind == STRUM_EIGHTHS) {
            for (int i = 0; i < n; i++) o->grid[i] = compound ? (i % 3 == 1 ? 'U' : 'D') : (i % 2 ? 'U' : 'D');
        } else if (compound) {
            for (int i = 0; i < n; i++) o->grid[i] = i % 3 == 2 ? 'U' : 'D';          /* D D U  D D U */
        } else if (num == 4) {
            memcpy(o->grid, "D-DU-UDU", 8);
        } else if (num == 3) {
            memcpy(o->grid, "D-DUDU", 6);
        } else if (num == 2) {
            memcpy(o->grid, "D-DU", 4);
        } else {
            o->grid[0] = 'D';
            for (int i = 2; i < n; i += 2) { o->grid[i] = 'D'; o->grid[i + 1] = 'U'; }
        }
    } else {
        /* x/2, x/8 and others: strokes on the beats */
        int beat = TPQ * 4 / den, n = num > 24 ? 24 : num;
        o->slot = beat; o->nslots = n;
        for (int i = 0; i < n; i++) { snprintf(o->count[i], 4, "%d", i + 1); o->grid[i] = 'D'; }
        if (kind != STRUM_BEATS) for (int i = 1; i < n; i += 2) o->grid[i] = 'U';
    }
    int beat_slots = (den == 4) ? 2 : compound ? 3 : 1;
    for (int i = 0; i < o->nslots; i++) {
        if (o->grid[i] == '-') continue;
        Stroke *k = &o->st[o->nstroke++];
        k->at = i * o->slot;
        k->up = o->grid[i] == 'U';
        k->vel = i == 0 ? 0.85f : (i % beat_slots == 0 ? 0.6f : 0.42f);
        if (k->up) k->vel *= 0.85f;
    }
}
