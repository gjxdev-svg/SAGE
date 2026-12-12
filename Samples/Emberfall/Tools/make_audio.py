import numpy as np, wave, os
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Assets", "Audio")
SR = 22050
rng = np.random.default_rng(7)

def save(name, x, sr=SR):
    x = np.clip(x, -1, 1)
    d = (x * 32000).astype('<i2')
    with wave.open(os.path.join(OUT, name + ".wav"), 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr); w.writeframes(d.tobytes())

def t(sec, sr=SR): return np.arange(int(sec * sr)) / sr
def env(n, a=0.005, r=0.1, sr=SR):
    e = np.ones(n); na = max(1, int(a * sr)); nr = max(1, int(r * sr))
    e[:na] = np.linspace(0, 1, na); e[-nr:] = np.minimum(e[-nr:], np.linspace(1, 0, nr)); return e
def sine(f, sec, sr=SR):
    tt = t(sec, sr); return np.sin(2 * np.pi * np.cumsum(np.broadcast_to(f, tt.shape)) / sr)
def square(f, sec, duty=0.5, sr=SR):
    p = (np.cumsum(np.broadcast_to(f, t(sec, sr).shape)) / sr) % 1.0; return np.where(p < duty, 1.0, -1.0)
def tri(f, sec, sr=SR):
    p = (np.cumsum(np.broadcast_to(f, t(sec, sr).shape)) / sr) % 1.0; return 4 * np.abs(p - 0.5) - 1
def noise(sec, sr=SR): return rng.uniform(-1, 1, int(sec * sr))
def sweep(f0, f1, sec): return np.linspace(f0, f1, int(sec * SR))

def sfx():
    s = 0.18; x = noise(s) * np.linspace(1, 0, int(s * SR)) ** 2 * 0.5 + sine(sweep(500, 120, s), s) * 0.3
    save("dash", x * env(len(x), 0.002, 0.05))
    s = 0.16; x = sine(sweep(220, 55, s), s) * 0.8 + noise(s) * np.linspace(1, 0, int(s * SR)) * 0.2
    save("stomp", x * env(len(x), 0.002, 0.06))
    s = 0.3; x = sine(sweep(180, 520, s), s) * 0.6 + sine(sweep(360, 1040, s), s) * 0.2
    save("bounce", x * env(len(x), 0.005, 0.12))
    s = 0.7; x = np.zeros(int(s * SR))
    for i, f in enumerate([523.25, 659.25, 783.99, 1046.5]):
        seg = sine(f, 0.4) * np.exp(-t(0.4) * 6) * 0.4; o = int(i * 0.08 * SR); x[o:o + len(seg)] += seg[:len(x) - o]
    save("beacon", x)
    s = 0.35; x = np.zeros(int(s * SR))
    for i, f in enumerate([1318.5, 1760.0]):
        seg = square(f, 0.2, 0.25) * np.exp(-t(0.2) * 9) * 0.25; o = int(i * 0.09 * SR); x[o:o + len(seg)] += seg[:len(x) - o]
    save("key", x)
    s = 0.6; x = sine(sweep(90, 45, s), s) * 0.7 + noise(s) * np.exp(-t(s) * 5) * 0.35
    save("door", x * env(len(x), 0.01, 0.2))
    s = 0.16; x = square(sweep(900, 200, s), s, 0.3) * 0.3
    save("shoot", x * env(len(x), 0.002, 0.05))
    s = 0.28; x = noise(s) * np.exp(-t(s) * 14) * 0.7 + sine(sweep(150, 70, s), s) * 0.3 * np.exp(-t(s) * 8)
    save("smash", x)
    s = 0.4; x = np.zeros(int(s * SR))
    for i, f in enumerate([587.33, 739.99, 880.0]):
        seg = tri(f, 0.2) * np.exp(-t(0.2) * 8) * 0.5; o = int(i * 0.07 * SR); x[o:o + len(seg)] += seg[:len(x) - o]
    save("heart", x)
    s = 0.05; x = square(1500, s, 0.5) * 0.2
    save("click", x * env(len(x), 0.001, 0.03))
    s = 0.09; x = sine(sweep(140, 70, s), s) * 0.5
    save("land", x * env(len(x), 0.002, 0.05))
    s = 0.13; x = square(sweep(320, 760, s), s, 0.25) * 0.22
    save("flap", x * env(len(x), 0.002, 0.05))
    # a few seconds of embers popping, loops cleanly
    s = 4.0; n = int(s * SR); x = noise(s) * 0.05
    x = np.convolve(x, np.ones(6) / 6, mode='same')
    for _ in range(26):
        o = rng.integers(0, n - 800); d = rng.integers(200, 700)
        x[o:o + d] += rng.uniform(-1, 1, d) * np.exp(-np.arange(d) / (d / 5)) * rng.uniform(0.1, 0.4)
    x[:200] *= np.linspace(0, 1, 200); x[-200:] *= np.linspace(1, 0, 200)
    save("embers", x)

NOTE = {n: i for i, n in enumerate(["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"])}
def hz(name):
    o = int(name[-1]); k = NOTE[name[:-1]]; return 440.0 * 2 ** ((k - 9) / 12 + (o - 4))

def music(name, bpm, chords, arp_pattern, melody=None, sr=16000):
    beat = 60.0 / bpm; bars = len(chords); total = bars * 4 * beat; n = int(total * sr)
    out = np.zeros(n)
    def place(sig, start):
        o = int(start * sr); e = min(n, o + len(sig)); out[o:e] += sig[:e - o]
    for b, (root, notes) in enumerate(chords):
        bs = b * 4 * beat
        for k in range(8):                       # eighth-note bass
            d = beat / 2; s = square(hz(root), d, 0.5, sr) * np.exp(-t(d, sr) * 5) * 0.16
            place(s * env(len(s), 0.003, 0.02, sr), bs + k * d)
        for k in range(16):                      # sixteenth arpeggio
            f = hz(notes[arp_pattern[k % len(arp_pattern)] % len(notes)]); d = beat / 4
            s = tri(f, d, sr) * np.exp(-t(d, sr) * 6) * 0.2
            place(s * env(len(s), 0.002, 0.01, sr), bs + k * d)
        for k in range(8):                       # hats
            d = 0.03; s = rng.uniform(-1, 1, int(d * sr)) * np.linspace(1, 0, int(d * sr)) * 0.06
            place(s, bs + k * beat / 2 + (beat / 4 if k % 2 else 0) * 0)
        if melody and melody[b]:
            for k, (note, length) in enumerate(melody[b]):
                if note is None: continue
                d = length * beat; s = square(hz(note), d, 0.25, sr) * 0.1
                place(s * env(len(s), 0.004, 0.05, sr), bs + sum(l for _, l in melody[b][:k]) * beat)
    out[:64] *= np.linspace(0, 1, 64); out[-64:] *= np.linspace(1, 0, 64)
    save(name, out / max(1.0, np.abs(out).max() * 1.1), sr)

sfx()
# Cinder Gate: warm, mid tempo
music("theme_cinder", 104,
      [("A2", ["A3", "C4", "E4"]), ("F2", ["F3", "A3", "C4"]), ("C3", ["C4", "E4", "G4"]), ("G2", ["G3", "B3", "D4"])] * 2,
      [0, 1, 2, 1], [[("E5", 1), ("D5", 0.5), ("C5", 0.5), ("A4", 2)], [], [("G5", 1), ("E5", 1), ("C5", 2)], [("B4", 2), ("D5", 2)]] * 2)
music("theme_hollow", 118,
      [("D2", ["D3", "F3", "A3"]), ("A#1", ["A#2", "D3", "F3"]), ("F2", ["F3", "A3", "C4"]), ("C2", ["C3", "E3", "G3"])] * 2,
      [0, 2, 1, 2, 0, 1, 2, 1], None)
music("theme_spire", 92,
      [("E2", ["E3", "G3", "B3"]), ("C3", ["C4", "E4", "G4"]), ("G2", ["G3", "B3", "D4"]), ("D3", ["D4", "F#4", "A4"])] * 2,
      [0, 1, 2, 1, 2, 1], [[("B4", 2), ("E5", 2)], [("G4", 1), ("B4", 1), ("C5", 2)], [("D5", 2), ("B4", 2)], [("A4", 4)]] * 2)
music("theme_menu", 80,
      [("C2", ["C3", "G3", "E4"]), ("G2", ["G3", "D4", "B4"]), ("A2", ["A3", "E4", "C5"]), ("F2", ["F3", "C4", "A4"])] * 2,
      [0, 1, 2, 1], None)
