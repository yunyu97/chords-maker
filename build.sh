#!/bin/sh
# local developer build with zig cc (CI uses CMake)
Z="../zigenv/Scripts/python -m ziglang"
SRC="src/score.c src/abc.c src/guitar.c src/theory.c src/export.c src/player.c src/report.c src/loader.c src/image.c src/util.c src/ip.c src/staff.c src/tab.c src/ocr.c src/jianpu.c src/omr.c src/road.c src/rescan.c src/sheet.c src/strum.c third_party/cJSON.c"
F="-O2 -g -std=c11 -D_CRT_SECURE_NO_WARNINGS -Wall -Wno-unused-function -Ithird_party -target x86_64-windows-gnu"
mkdir -p build-local
$Z cc $F $SRC src/cli.c src/audio_cli.c -o build-local/chords-maker-cli.exe 2>&1 | grep -E "error|warning" | head -40
$Z cc $F $SRC tools/sctool.c tools/render.c -o build-local/sctool.exe 2>&1 | grep -E "error|warning" | head -20
