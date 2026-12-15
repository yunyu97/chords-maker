#!/bin/sh
# Engrave every test tune in several notations, recognise it, and score the result.
# usage: tests/run_tests.sh <sctool> <lilypond> <out-dir> <font-for-test-pages> [font2]
# Writes <out-dir>/results.tsv and <out-dir>/results.md
set -e
SCTOOL=$1; LY=$2; OUT=$3; FONT=$4; FONT2=${5:-$4}
mkdir -p "$OUT"
: > "$OUT/results.tsv"
for abc in tests/songs/*.abc; do
  name=$(basename "$abc" .abc)
  d="$OUT/$name"; mkdir -p "$d"
  # staff notation, staff with chord names, staff + TAB, TAB alone, voice over a piano part,
  # staff with chord names and chord diagrams
  for style in 0 1 2 3 5 6; do
    "$SCTOOL" ly "$abc" "$d/s$style.ly" $style
    (cd "$d" && "$LY" -s --png -dresolution=300 -o "s$style" "s$style.ly" >/dev/null 2>&1 || true)
    [ -f "$d/s$style.png" ] || [ -f "$d/s$style-page1.png" ] && true
    if [ -f "$d/s$style-page1.png" ] && [ ! -f "$d/s$style.png" ]; then mv "$d/s$style-page1.png" "$d/s$style.png"; fi
  done
  (cd "$d" && "$LY" -s -o s0pdf s0.ly >/dev/null 2>&1 || true)
  "$SCTOOL" degrade "$d/s0.png" "$d/s0_scan.jpg" 1
  "$SCTOOL" render jianpu "$abc" "$d/jianpu.png" "$FONT"
  "$SCTOOL" render jianpu "$abc" "$d/jianpu2.png" "$FONT2"
  "$SCTOOL" degrade "$d/jianpu.png" "$d/jianpu_scan.jpg" 2
  "$SCTOOL" render chords "$abc" "$d/chords.png" "$FONT2"
  "$SCTOOL" eval "$abc" "$d/s0.png" staff "$name" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/s0_scan.jpg" staff "$name(scan)" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/s0_scan.jpg" staff "$name(scan+rescan)" --rescan >> "$OUT/results.tsv"
  [ -f "$d/s0pdf.pdf" ] && "$SCTOOL" eval "$abc" "$d/s0pdf.pdf" staff "$name(pdf)" >> "$OUT/results.tsv" || true
  "$SCTOOL" eval "$abc" "$d/s1.png" staff "$name(+chords)" --printed >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/s6.png" staff "$name(+diagrams)" --printed >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/s5.png" staff "$name(+piano)" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/s2.png" tab "$name(staff+tab)" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/s3.png" tab "$name(tab)" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/jianpu.png" jianpu "$name" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/jianpu2.png" jianpu "$name(font2)" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/jianpu_scan.jpg" jianpu "$name(scan)" >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/jianpu_scan.jpg" jianpu "$name(scan+rescan)" --rescan >> "$OUT/results.tsv"
  "$SCTOOL" eval "$abc" "$d/chords.png" chords "$name" --printed >> "$OUT/results.tsv"
done
"$SCTOOL" table "$OUT/results.tsv" > "$OUT/results.md"
cat "$OUT/results.md"
