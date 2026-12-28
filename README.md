<p align="center"><img src="assets/logo.png" width="220" alt="Chords Maker logo"></p>

# Chords Maker

**Read sheet music, hear it on a piano, and get acoustic-guitar chords at three difficulty levels.**

Chords Maker is a desktop app written in C. Open a score as a photo, scan, PDF or ABC file. It reads
the notes and rhythm, plays them back with a piano sound, and suggests guitar chords for
every measure, with fingering diagrams:

| Level | Chords it may use |
|---|---|
| **Easy** | open chords only, no barre chords. It finds a capo position when that makes the song playable with open shapes. |
| **Normal** | common barre chords are allowed (F, B, Bm, ...), plus triads, sevenths and sus chords. It takes a capo when that saves many barre chords |
| **Difficult** | the best-matching chord for the music (sixths, add9, ninths, half-diminished, ...), whatever the fingering |

When a song sheet prints chord shapes for a capo (say G shapes over a tune in A), the app finds that capo and uses it at every level, so the chords match the melody.

It reads four kinds of notation:

* **common staff notation**: treble or bass clef, key and time signatures, notes from whole to sixteenth, dots, ties, rests and accidentals,
* **songs with piano** (a voice staff above a piano part): the melody comes from the singing staff only. The piano staves are kept as a separate accompaniment part that steers the chord choice and can be played along with the melody, but never on its own,
* **chord names**, printed above a staff, above 简谱, or on a chord sheet with lyrics,
* **guitar TAB**, alone or under a staff,
* **简谱 (jianpu, numbered notation)**: `1=G` keys, octave dots, underlines, dashes, dotted notes, sharps and flats. Scores of several pages are read as one piece.

When the score already prints chord names, they are read and become the starting point for each difficulty level. Easy and normal simplify them; difficult keeps them.

![Chords Maker window](docs/screenshot.png)

## Download

Installers are on the [Releases](../../releases) page:

* **Windows**: `ChordsMaker-windows-setup.exe` (installer) or `ChordsMaker-windows-portable.zip`. The installer finds an earlier Chords Maker (any version, in any folder, for you or for all users) and uninstalls it first, showing the progress, so only one copy stays.
* **Linux**: `ChordsMaker-linux-x86_64.tar.gz` (run `ChordsMaker/chords-maker`)
* **macOS**: `ChordsMaker-macos.zip`. The app is not notarised: on first launch, open
  *System Settings > Privacy & Security* and click *Open Anyway*.

## Using it

**Window**: click *Open...* or drop a file on the window. Recognised notes are boxed in green and printed chord names in blue. You can then:

* choose *Easy*, *Normal* or *Difficult* to see the chord chart and the diagrams,
* use *Play* to hear the melody (piano) and the chords (strummed guitar). *Melody* and *Chords* turn each part on or off. On a song with a piano part, *Piano* plays that part along with the melody. Playback follows the order of playing: repeats, 1st/2nd endings, D.C., D.S., Fine and To Coda/Coda. A bar moves through the line being played,
* see how the guitar strums under *Strum* in the side panel: one measure counted out ("1 & 2 & ..."), with an arrow for each down or up stroke; the stroke being played lights up. *Fingers* plays fingerstyle instead (a picking pattern: bass, then single strings), drawn as a small TAB. On a song sheet that prints its own picking or strumming on the TAB (× on a string, fret numbers, arrows, rolled chords), *As printed* reads it and plays the chords that way, measure by measure; such a sheet starts with it. Click the pattern name to change it:
  * *Beats*: a down stroke on every beat (the default),
  * *Folk*: D - D U - U D U in 4/4 (D - D U D U in 3/4, D D U D D U in 6/8),
  * *Eighths*: down on each beat, up on each "and",
* use *Key* to transpose and the `<` `>` buttons to change the tempo,
* *Read as* says what kind of sheet music the page is. Leave it on *Auto* unless the page is read wrongly; then click to choose *Staff* (notes on five lines), *TAB* (fret numbers on six lines), *Jianpu* (简谱, digits 1 to 7) or *Chords* (chord names over lyrics). Hover over it for this list,
* the suggested chords of the chosen level are written on the page above the music, where they change, as on a lead sheet. This works for staff, TAB and 简谱. Point at a chord name on the page to see its fingering diagram. *On sheet* turns this on or off; it starts off when the page already has printed chord names,
* the time signature says how long every measure must be, so a measure that comes out too short or too long has a missed or misread note. The app looks at each of those again by itself: it cuts the measure out of the page, enlarges it, reads it at several sizes and ink thresholds, and takes the new reading only when it adds up and fits what was already read. The status line says how many were corrected. (简谱 pages are read again as a whole.)
* when some measures still do not add up (the status line says so), click *Rescan*. It reads the page again in other ways (darker and lighter ink threshold, enlarged) and keeps the reading, or the single measures, where the notes add up without losing notes. It helps with faint, blurred or small print; a symbol the reader does not know is missed the same way every time, and Rescan cannot fix that,
* use *Save as...* to export MIDI, MusicXML (opens in MuseScore), ABC, a WAV recording, or the page with the chords written on it (PNG, with a chart of the chord diagrams above the first page, as in a song book).

**Command line**: run `chords-maker-cli [options] <file>`.

```
chords-maker-cli song.png                       # key, metre, and chords at all three levels
chords-maker-cli --level easy --diagrams song.pdf
chords-maker-cli --notes jianpu.jpg             # list the notes it read
chords-maker-cli --play --with-chords song.png  # listen
chords-maker-cli --play --with-piano song.pdf   # melody together with the score's piano part
chords-maker-cli --midi out.mid --musicxml out.musicxml --wav out.wav --level normal song.png
chords-maker-cli --transpose -2 song.abc        # transpose before choosing chords
chords-maker-cli --type jianpu page.png         # force a notation reader
chords-maker-cli --play --with-chords --strum folk song.png   # hear it with the folk strum
chords-maker-cli --strum fingers song.png            # fingerstyle, written out as TAB (--strum sheet: as printed)
chords-maker-cli --rescan photo.jpg             # read again to fill in measures that do not add up
chords-maker-cli --level easy --sheet out.png page.jpg   # the page with the easy chords on it, and their diagrams
```

Example output (the bundled `examples/happy-birthday-staff-chords.png`):

```
Key:       G major (key signature: 1 sharps)
Time:      3/4 (inferred), 9 measures (with pickup), tempo 100
Notes:     25 notes, 0 rests, 9 printed chord symbols

== easy chords ==  (open chords only)
 m1   | N.C.          | G             | D             | %             |
 m5   | G             | %             | C             | G             |
```

## How it works

Everything except the build tooling is C11.

1. **Page reading** (`src/image.c`, `src/ip.c`): stb_image loads images and PDFium renders PDF pages at 300 dpi. Each page is binarised (Otsu), cleaned of specks and straightened by up to ±4°.
2. **Staff notation** (`src/staff.c`): staff lines are found from long horizontal runs and grouped as 5 lines (staff) or 6 lines (TAB), then erased where no symbol crosses them. The reader then finds:
   * filled noteheads with a box-fill test,
   * hollow noteheads as enclosed holes,
   * stems, beams and flags from vertical and horizontal runs,
   * dots, rests, accidentals and the clef, key signature and bar lines from connected components.

   Pitches come from the staff position, the key signature and accidentals that last to the bar line. The metre comes from the note values in each measure.

   The road map is read too: repeat bar lines (`|:` `:|`), ending brackets with their numbers, the segno and coda signs, and the words *D.C.*, *D.S.*, *al Fine*, *al Coda*, *Fine* and *To Coda* (`src/omr.c`, `src/road.c`). The order of playing is then worked out from them. A repeated section plays twice, or as many times as its highest ending number. After a D.C. or D.S. jump, repeats are not taken again and the last ending is played. Playback, MIDI and WAV export follow that order; the command line prints it as `Order:` when it is not simply first to last.
3. **Glyph OCR** (`src/ocr.c`): it reads chord names, fret numbers and 简谱 digits. Templates are rendered at start-up from bundled open fonts with stb_truetype. Glyphs are matched on a 16×16 ink grid. Chord names are decoded against a chord grammar (root, accidental, suffix, slash bass), which corrects most single-letter confusions. Letters printed touching ("sus", "m/", a raised "5" against its "F") are cut apart at their thin columns, trying each way and keeping the reading that fits best. Song-book chord diagrams are recognised as grids: their open- and muted-string marks are not read as letters, and a name right above a diagram is accepted on weaker evidence, since it can hardly be anything but a chord.
4. **TAB** (`src/tab.c`) and **简谱** (`src/jianpu.c`): the digits are read with the same OCR, then mapped to string and fret, or to a scale degree with its octave, underline and dash marks.
5. **Harmony** (`src/theory.c`):
   * The key comes from Krumhansl–Schmuckler correlation with the Krumhansl & Kessler profiles, steered by the key signature.
   * Chord fitting scores the chords for each half-measure (template matching after Pardo & Birmingham) and adds a diatonic prior. A Viterbi pass over the whole song keeps the harmonic rhythm steady and prefers common progressions.
   * Each level has its own chord vocabulary. Guitar shapes and fingerings come from the [chords-db](https://github.com/tombatossals/chords-db) database; a shape counts as *open* when it is at the nut, has no barre and no fret above 3.
6. **Sound** (`src/player.c`): the melody plays through TinySoundFont with the CC0 *Upright Piano KW* SoundFont from FreePats; without it, a small built-in piano model plays instead. Chords are strummed with Karplus–Strong string synthesis using the voicing shown in the diagram, following the chosen strum pattern (`src/strum.c`) or picking (`src/pick.c`): a down stroke sounds the strings from low to high, an up stroke from high to low, a little quicker and softer, and the first beat and each new chord are accented. Output goes through raylib (window) or miniaudio (command line).

No C library for symbolic music theory exists (the open ones are C++, Python or JavaScript), so these
published methods are implemented here. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
for every library and data file and its licence.

## Accuracy

Every build runs the test corpus in CI (`tests/run_tests.sh`). The corpus has 17 tunes: public-domain
songs (*Happy Birthday*, *Amazing Grace*, *Oh! Susanna*, *When the Saints*, *Greensleeves*, *Auld Lang
Syne*, *Jingle Bells*, *Ode to Joy*, *Twinkle Twinkle*) and five short pop-style studies written for this
project on common pop progressions:

* I–V–vi–IV
* vi–IV–I–V
* I–vi–IV–V
* i–VI–III–VII
* a 12-bar blues with seventh chords

Three more short tunes test the order of playing: *Ode to Joy* with a repeat and 1st/2nd endings, *When the Saints* with *Fine* and *D.C. al Fine*, and a study with a segno, *To Coda*, *D.S. al Coda* and a coda.

The keys are C, G, D, A, E, F, B♭, E♭, A minor and F♯ minor, in 3/4, 4/4 and 6/8.
Each tune is engraved with LilyPond as staff, staff with chord names, voice over a piano part, staff with TAB and TAB alone. It is also drawn as 简谱 in two fonts and as a chord sheet. Simulated phone or scanner captures add rotation, blur, noise and uneven light.

"Notes" counts a note as right only when both its pitch and its duration are right, after aligning the read sequence with the truth. For TAB alone it counts pitch only, because plain TAB has no rhythm. For chord sheets it counts chord names read. "Chords" is the share of beats where the suggested chord has the same root and third as the reference chords of a common arrangement (the MIREX *majmin* measure). It is computed on the true melody, without printed chord names.

Results of the CI run on the 17 tunes (averages; [full per-song table](../../actions) in each run's summary):

| Input (17 tunes each) | Notes right (pitch + duration) | Pitch right | Key signature | Printed chord names read |
|---|---:|---:|:-:|---:|
| Staff, clean PNG | 97% | 97% | 17/17 | — |
| Staff, PDF | 98% | 98% | 17/17 | — |
| Staff, simulated phone/scanner capture | 98% | 99% | 17/17 | — |
| the same, after *Rescan* | 99% | 100% | 17/17 | — |
| Staff with chord names above | 95% | 96% | 17/17 | 187/196 |
| Staff with chord names and guitar chord diagrams above | 96% | 97% | 17/17 | 194/196 |
| Voice staff over a piano part (melody from the voice only) | 95% | 96% | 15/17 | — |
| Staff + guitar TAB | 98% | 98% | 17/17 | — |
| Guitar TAB alone (no rhythm marks) | 48%* | 97% | — | — |
| 简谱, template font (DejaVu Sans) | 99% | 99% | 17/17 (`1=` key) | — |
| 简谱, other font (FreeSans) | 98% | 98% | 17/17 | — |
| 简谱, simulated capture | 92% | 95% | 16/17 | — |
| the same, after *Rescan* | 92% | 95% | 16/17 | — |
| Chord sheet (names over lyrics) | — | — | — | 196/196 |

\* TAB alone has no note values; durations are guessed from spacing.

Chord suggestions, share of beats that agree with the reference chords (same root and third):

| Music given to the chord engine | Easy | Normal | Difficult |
|---|---:|---:|---:|
| the true melody (engine alone) | 75% | 75% | 74% |
| melody read from a clean staff image | 64% | 66% | 63% |
| voice read from a song page, with its piano part as harmony | 83% | 84% | 85% |
| staff image with chord names printed above | 89% | 90% | 90% |
| chord sheet | 77% | 76% | 76% |

Order of playing (repeats, endings, jumps) on the three road-map tunes: right on every clean staff image and PDF (6/6, a CI gate). On the other staff inputs it was right 6 times out of 9: the simulated captures of two tunes and one page with chord names lost a mark.

Every *easy* suggestion in every test used an open shape (100%). Reading errors cost more in chords
than in notes because a missed or extra note shifts the measures that follow.

What these numbers mean, and the known limits:

* The engraved test pages are clean. Real scans of old prints, handwriting, several voices on one staff, lyrics touching notes and tuplets are beyond this version. Repeat signs, endings and jumps are read on staff notation and on 简谱 (repeat signs ‖: :‖, 1./2. endings, D.C., D.S., Fine; the segno and coda symbols only on staff notation, since Chinese characters look too much like them). TAB alone and chord sheets play straight through.
* TAB without rhythm marks gives pitches only. Durations are then estimated from the spacing.
* The chord measure compares with one reference arrangement. Another valid choice (for example *Em* instead of *C* under a melody note E) counts as a miss.
* The easy level may move the song with a capo and replace a chord by an open relative (F → Fmaj7, Bm → Bm7).

## Building from source

You need CMake 3.16 or newer and a C compiler (MSVC, GCC or Clang). On Linux, also install the X11 and GL headers:
`sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`.

```
sh packaging/fetch-soundfont.sh data/piano.sf2   # optional: the CC0 piano (needs 7z)
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
build/chords-maker-cli examples/twinkle-jianpu.png
```

CMake downloads raylib 5.5 and a prebuilt PDFium. Use `-DSC_PDF=OFF` to build without PDF support and `-DSC_GUI=OFF` to build only the command-line tool. The installers, the test run and the release are all built by `.github/workflows/build.yml`.

## Licence

MIT. See [LICENSE](LICENSE). Third-party components and data keep their own licences; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
