import os
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'make_audio.py')).read().split("sfx()\n# Cinder")[0])
s = 0.2; x = square(sweep(260, 620, s), s, 0.5) * 0.25
save("jump", x * env(len(x), 0.002, 0.08))
s = 0.25; x = np.zeros(int(s * SR))
for i, f in enumerate([987.77, 1318.5]):
    seg = square(f, 0.15, 0.5) * np.exp(-t(0.15) * 10) * 0.22; o = int(i * 0.07 * SR); x[o:o + len(seg)] += seg[:len(x) - o]
save("coin", x)
s = 0.4; x = square(sweep(300, 70, s), s, 0.5) * 0.3 + noise(s) * np.exp(-t(s) * 12) * 0.25
save("hurt", x * env(len(x), 0.002, 0.15))
s = 1.2; x = np.zeros(int(s * SR))
for i, f in enumerate([523.25, 659.25, 783.99, 1046.5, 1318.5]):
    seg = tri(f, 0.5) * np.exp(-t(0.5) * 4) * 0.45; o = int(i * 0.14 * SR); x[o:o + len(seg)] += seg[:len(x) - o]
save("win", x)
