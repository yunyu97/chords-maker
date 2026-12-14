# Third-party components

Chords Maker itself is MIT-licensed. It uses these open components; every one is
compatible with redistribution in the installers.

| Component | Used for | Licence | Where |
|---|---|---|---|
| [raylib](https://github.com/raysan5/raylib) 5.5 | window, drawing, audio output (GUI) | zlib | downloaded by CMake |
| [miniaudio](https://github.com/mackron/miniaudio) | audio output (command line) | public domain / MIT-0 | `third_party/miniaudio.h` |
| [TinySoundFont](https://github.com/schellingb/TinySoundFont) | SoundFont piano playback | MIT | `third_party/tsf.h` |
| [stb_image, stb_image_write, stb_truetype](https://github.com/nothings/stb) | image loading, font rendering for OCR templates | public domain / MIT | `third_party/` |
| [cJSON](https://github.com/DaveGamble/cJSON) | reading the chord database | MIT | `third_party/cJSON.*` |
| [tinyfiledialogs](https://sourceforge.net/projects/tinyfiledialogs/) | open / save dialogs | zlib | `third_party/tinyfd/` |
| [PDFium](https://pdfium.googlesource.com/pdfium/) via [pdfium-binaries](https://github.com/bblanchon/pdfium-binaries) | reading PDF scores | BSD-3-Clause, Apache-2.0 (see `licenses/PDFium-LICENSE.txt`) | downloaded by CMake |
| [chords-db](https://github.com/tombatossals/chords-db) | guitar chord shapes, fingers and barres | MIT (`data/chords-db.LICENSE`) | `data/chords-db-guitar.json` |
| [Upright Piano KW](https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html) (FreePats) | piano sound | CC0 1.0 | downloaded at build time to `data/piano.sf2` |
| DejaVu Sans / Serif | OCR templates, GUI text | Bitstream Vera / DejaVu licence (`data/fonts/DejaVu-LICENSE.txt`) | `data/fonts/` |
| Liberation Sans / Serif | OCR templates | SIL OFL 1.1 (`data/fonts/Liberation-LICENSE.txt`) | `data/fonts/` |
| Noto Sans | OCR templates | SIL OFL 1.1 (`data/fonts/NotoSans-OFL.txt`) | `data/fonts/` |
| TeX Gyre Schola | OCR templates (LilyPond-style fret numbers) | GUST Font Licence (`data/fonts/TeXGyre-GUST-FONT-LICENSE.txt`) | `data/fonts/` |

Music-theory methods are implemented from the published literature rather than
copied code (no maintained C library for symbolic key and chord analysis exists):

* Key finding: Krumhansl-Schmuckler algorithm with the Krumhansl & Kessler (1982) probe-tone profiles.
* Chord fitting: template matching per harmonic segment (Pardo & Birmingham, 2002) with a
  Viterbi pass over the segments, as in HMM chord estimation (e.g. Mauch & Dixon, 2010).
* Optical music recognition follows the classic staff-removal pipeline surveyed by
  Rebelo et al., "Optical music recognition: state-of-the-art and open issues" (2012).

Test-only tools (not shipped): LilyPond (GPL) engraves the test scores in CI, and the
FreeFont package (GPL) supplies a font that is not among the OCR templates.
