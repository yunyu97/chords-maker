#!/bin/sh
# Quick self-test of a built command-line tool on the bundled example pages.
# usage: tests/selftest.sh <path to chords-maker-cli>
set -e
CLI=$1
OUT=${TMPDIR:-/tmp}/sc-selftest
mkdir -p "$OUT"
fail() { echo "SELFTEST FAILED: $*"; exit 1; }

"$CLI" --help > /dev/null
# staff notation with printed chord names (PNG and PDF)
"$CLI" --level easy examples/happy-birthday-staff-chords.png > "$OUT/a.txt"
grep -q "Notes:     25 notes" "$OUT/a.txt" || fail "staff PNG: expected 25 notes"; grep -q "9 printed chord symbols" "$OUT/a.txt" || fail "staff PNG: chord names"
"$CLI" --level easy examples/happy-birthday-staff-chords.pdf > "$OUT/b.txt"
grep -q "Notes:     25 notes" "$OUT/b.txt" || fail "PDF: expected 25 notes"
# guitar TAB with staff, jianpu, chord sheet, phone-like scan
"$CLI" examples/greensleeves-staff-tab.png > "$OUT/c.txt"; grep -q "guitar TAB" "$OUT/c.txt" || fail "TAB not detected"
"$CLI" examples/twinkle-jianpu.png > "$OUT/d.txt"; grep -q "jianpu" "$OUT/d.txt" || fail "jianpu not detected"; grep -q "42 notes" "$OUT/d.txt" || fail "jianpu notes"
# two pages of numbered notation are played one after the other, not on top of each other
"$CLI" tests/pages/twinkle-twice-jianpu.pdf --notes > "$OUT/g.txt"; grep -q "84 notes" "$OUT/g.txt" || fail "jianpu on two pages: notes"; grep -q "^  m24 " "$OUT/g.txt" || fail "jianpu on two pages: measures"
# a song sheet: chord names and diagrams for a capo over a TAB, numbered notation below
"$CLI" tests/pages/capo-sheet.png > "$OUT/h.txt"; grep -q "42 notes, 0 rests, 24 printed chord symbols" "$OUT/h.txt" || fail "song sheet: notes and chord names"
[ "$(grep -c "Capo on fret 2" "$OUT/h.txt")" = 3 ] || fail "song sheet: capo at every level"
"$CLI" examples/four-chords-chord-sheet.png > "$OUT/e.txt"; grep -q "14 printed chord symbols" "$OUT/e.txt" || fail "chord sheet"
"$CLI" examples/amazing-grace-scan.jpg > "$OUT/f.txt"; grep -q "F major" "$OUT/f.txt" || fail "scan: key"
# exports and audio rendering (piano + guitar chords)
"$CLI" --level normal --with-chords --midi "$OUT/t.mid" --musicxml "$OUT/t.musicxml" --abc "$OUT/t.abc" --wav "$OUT/t.wav" tests/songs/twinkle.abc > /dev/null 2> "$OUT/voice.txt"
cat "$OUT/voice.txt"
if [ -f data/piano.sf2 ]; then grep -q "SoundFont" "$OUT/voice.txt" || fail "piano SoundFont not used"; fi
for f in t.mid t.musicxml t.abc; do test -s "$OUT/$f" || fail "missing $f"; done
size=$(wc -c < "$OUT/t.wav"); [ "$size" -gt 1000000 ] || fail "wav too small"
# the exported ABC reads back to the same number of notes
"$CLI" "$OUT/t.abc" | grep -q "42 notes" || fail "ABC round trip"
# strumming: the folk pattern in 4/4 has up strokes, and they are played
"$CLI" --strum folk tests/songs/twinkle.abc | grep -q "strum: D  -  D  U  -  U  D  U" || fail "folk strum pattern"
SC_DEBUG=1 "$CLI" --level easy --with-chords --strum folk --wav "$OUT/s.wav" tests/songs/twinkle.abc 2>&1 >/dev/null | grep -q "36 down strokes, 36 up strokes" || fail "folk strum not played"
# fingerstyle: the pattern (bass 3 2 3 1 3 2 3), and the picking printed on a TAB
"$CLI" --level easy --strum fingers tests/songs/twinkle.abc > "$OUT/i.txt"; grep -q "B|--------x---------------x-------|" "$OUT/i.txt" || fail "fingerstyle pattern"
SC_DEBUG=1 "$CLI" --level easy --with-chords --strum fingers --wav "$OUT/i.wav" tests/songs/twinkle.abc 2>&1 >/dev/null | grep -q "96 plucks" || fail "fingerstyle not played"
"$CLI" --level normal --strum sheet tests/pages/picking-sheet.png > "$OUT/j.txt"; sed -n '/fingerstyle/,$p' "$OUT/j.txt" | tail -n +2 | tr -d '\r' > "$OUT/k.txt"
tr -d '\r' < tests/pages/picking-sheet.txt | diff "$OUT/k.txt" - || fail "picking read from the TAB"
# easy on a sheet with printed chords: no sus chords, no four-finger shapes
"$CLI" --level easy tests/songs/saints.abc > "$OUT/l.txt"; sed -n '/== easy/,/^$/p' "$OUT/l.txt" | grep -q "sus" && fail "easy keeps a sus chord"
# difficulty rules: easy uses open shapes only
"$CLI" --level easy --diagrams examples/four-chords-chord-sheet.png | grep -q "(barre)" && fail "easy level used a barre chord"
# Chinese file names: reading, and writing every format
Z="$OUT/一生有你"; cp examples/twinkle-jianpu.png "$Z.png"
"$CLI" "$Z.png" --midi "$Z.mid" --musicxml "$Z.musicxml" --abc "$Z.abc" --wav "$Z.wav" --sheet "$Z-chords.png" > "$OUT/z.txt" || fail "Chinese file name: not read"
grep -q "42 notes" "$OUT/z.txt" || fail "Chinese file name: notes"; grep -q "一生有你" "$OUT/z.txt" || fail "Chinese file name: title"
for f in .mid .musicxml .abc .wav -chords.png; do test -s "$Z$f" || fail "Chinese file name: $f not written"; done
"$CLI" "$Z.abc" | grep -q "42 notes" || fail "Chinese file name: ABC"
echo "selftest OK"
