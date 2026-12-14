#!/bin/sh
# Download the CC0 "Upright Piano KW" (small) SoundFont by FreePats into data/piano.sf2.
# https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html (Creative Commons CC0 1.0)
set -e
DEST=${1:-data/piano.sf2}
TMP=$(mktemp -d)
curl -fsSL -o "$TMP/piano.7z" "https://freepats.zenvoid.org/Piano/UprightPianoKW/UprightPianoKW-small-SF2-20190703.7z"
7z x -y -o"$TMP" "$TMP/piano.7z" >/dev/null
SF=$(find "$TMP" -name '*.sf2' | head -1)
cp "$SF" "$DEST"
rm -rf "$TMP"
echo "SoundFont: $DEST ($(wc -c < "$DEST") bytes)"
