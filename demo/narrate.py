"""Voice-over of the demo: speaks the "say" lines of demo.txt at their times (used in demo.yml only).
usage: narrate.py demo.txt kokoro.onnx voices.bin out.wav
The voice is synthetic: a blend of two stock Kokoro voices (Apache-2.0), not a real person's."""
import sys
import numpy as np
import soundfile as sf
from kokoro_onnx import Kokoro

SPEED = 0.9
script, model, voices, out = sys.argv[1:5]
k = Kokoro(model, voices)
voice = 0.5 * k.get_voice_style("am_michael") + 0.5 * k.get_voice_style("am_onyx")
says, end = [], 0.0
for line in open(script, encoding="utf-8"):
    p = line.split(None, 2)
    if not p or p[0].startswith("#"):
        continue
    if p[1] == "say":
        says.append((float(p[0]), p[2].strip()))
    if p[1] == "end":
        end = float(p[0])

def pitch(x, sr):
    f0 = []
    for i in range(0, len(x) - 2048, 1024):
        w = x[i:i + 2048] - x[i:i + 2048].mean()
        if np.sqrt((w ** 2).mean()) < 0.02:
            continue
        a = np.correlate(w, w, "full")[2047:]
        lo, hi = sr // 250, sr // 60
        j = lo + int(np.argmax(a[lo:hi]))
        if a[j] > 0.5 * a[0]:
            f0.append(sr / j)
    return float(np.median(f0)) if f0 else 0

track, late = None, 0
for i, (t, text) in enumerate(says):
    x, sr = k.create(text, voice=voice, speed=SPEED, lang="en-us")
    x = np.asarray(x).ravel()
    if track is None:
        track = np.zeros(int(end * sr), np.float32)
    stop = t + len(x) / sr
    limit = says[i + 1][0] if i + 1 < len(says) else end
    print(f"{t:5.1f}..{stop:5.1f}  free {limit - stop:4.1f} s  {pitch(x, sr):3.0f} Hz  {text}")
    if stop > limit - 0.1:
        late += 1
    a = int(t * sr)
    n = min(len(x), len(track) - a)
    track[a:a + n] += x[:n]
sf.write(out, track, sr)
if late:
    sys.exit(f"{late} lines run into the next one: move the times in {script}")
