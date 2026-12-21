#!/usr/bin/env python3
"""Synthesize a 2-bar 120 BPM test beat (kick, snare, hats; all generated, no samples) as 16-bit stereo 44.1 kHz WAV.
   make_test_loop.py <out.wav>   Deterministic: the same bytes every build."""
import sys, wave
import numpy as np

SR, BPM = 44100, 120.0
step = int(SR * 60 / BPM / 4)          # 1/16 = 5512 frames (5512.5 rounded; the loop is padded to exact length below)
total = int(round(SR * 60 / BPM * 8))  # 2 bars = 8 beats
rng = np.random.default_rng(7)
out = np.zeros((total, 2))

def at(i): return int(round(i * SR * 60 / BPM / 4))
def kick(g=1.0):
    t = np.arange(int(0.35 * SR)) / SR
    f = 45 + 110 * np.exp(-t * 28)
    return g * np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-t * 7)
def snare(g=1.0):
    t = np.arange(int(0.22 * SR)) / SR
    body = np.sin(2 * np.pi * 185 * t) * np.exp(-t * 22)
    noise = rng.uniform(-1, 1, len(t)) * np.exp(-t * 16)
    return g * (0.5 * body + 0.6 * noise)
def hat(g=1.0, open_=False):
    t = np.arange(int((0.25 if open_ else 0.05) * SR)) / SR
    n = rng.uniform(-1, 1, len(t))
    n = np.diff(np.concatenate([[0], n]))   # crude high-pass
    return g * 0.35 * n * np.exp(-t * (9 if open_ else 70))
def place(sig, i, pan=0.0):
    s = at(i); e = min(total, s + len(sig))
    out[s:e, 0] += sig[:e - s] * (1 - max(pan, 0)); out[s:e, 1] += sig[:e - s] * (1 + min(pan, 0))

for i in (0, 6, 10, 16, 19, 22, 26): place(kick(1.0 if i % 16 == 0 else 0.85), i)
for i in (4, 12, 20, 28): place(snare(0.9), i)
for i in (15, 27, 31): place(snare(0.25), i)          # ghosts
for i in range(32):
    if i % 2 == 0: place(hat(0.8 if i % 4 == 0 else 0.55), i, 0.3)
    elif i in (7, 23): place(hat(0.5, True), i, 0.3)
    elif i % 4 == 3: place(hat(0.3), i, 0.3)

out *= 0.8 / np.max(np.abs(out))
pcm = (out * 32767).astype("<i2")
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(pcm.tobytes())
print(sys.argv[1], total, "frames")
