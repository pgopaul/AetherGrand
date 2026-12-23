import numpy as np
import soundfile as sf

def analyze_note(midi_note, path):
    data, sr = sf.read(path)
    mono = data.mean(axis=1)
    peak = np.max(np.abs(data))
    rms_early = np.sqrt(np.mean(mono[int(0.02*sr):int(0.32*sr)]**2))
    rms_late = np.sqrt(np.mean(mono[int(1.5*sr):int(2.5*sr)]**2))
    decay_db = 20 * np.log10((rms_late + 1e-12) / (rms_early + 1e-12))

    # High-resolution FFT on 1.0s segment starting at 0.1s
    seg = mono[int(0.1*sr):int(1.1*sr)]
    win = np.hanning(len(seg))
    spec = np.abs(np.fft.rfft(seg * win, n=len(seg)*4))
    freqs = np.fft.rfftfreq(len(seg)*4, 1.0/sr)

    target_f0 = 440.0 * (2.0 ** ((midi_note - 69) / 12.0))
    # Search within +/- 8% of target_f0
    mask = (freqs >= target_f0 * 0.92) & (freqs <= target_f0 * 1.08)
    f0_idx = np.argmax(spec[mask])
    est_f0 = freqs[mask][f0_idx]
    cents_err = 1200.0 * np.log2(est_f0 / target_f0)

    # Check 3rd harmonic stretch (inharmonicity verification)
    h3_target = 3.0 * est_f0
    h3_cents = float('nan')
    if h3_target < sr * 0.42:
        m3 = (freqs >= h3_target * 0.95) & (freqs <= h3_target * 1.08)
        if np.any(m3):
            est_h3 = freqs[m3][np.argmax(spec[m3])]
            h3_cents = 1200.0 * np.log2(est_h3 / h3_target)

    # Power-weighted spectral centroid
    pwr = spec ** 2
    centroid = np.sum(freqs * pwr) / (np.sum(pwr) + 1e-18)
    print(f"MIDI {midi_note:3d} | target={target_f0:7.2f}Hz | est={est_f0:7.2f}Hz | err={cents_err:+5.2f}c | h3_stretch={h3_cents:+5.1f}c | peak={peak:.3f} | 2s_decay={decay_db:5.1f}dB | cent={centroid:6.0f}Hz")

print("=== Reference Note Acoustic Analysis ===")
for n in [21, 36, 60, 69, 84, 108]:
    analyze_note(n, f"AetherGrand/tests/ref_note_{n}.wav")

print("\n=== Velocity Timbre Scaling (C4: pp -> mf -> ff) ===")
for i, label in enumerate(["pp (0.18)", "mf (0.55)", "ff (0.98)"]):
    data, sr = sf.read(f"AetherGrand/tests/vel_{i}.wav")
    mono = data.mean(axis=1)[:int(0.4*sr)]
    spec = np.abs(np.fft.rfft(mono * np.hanning(len(mono))))
    pwr = spec ** 2
    freqs = np.fft.rfftfreq(len(mono), 1.0/sr)
    centroid = np.sum(freqs * pwr) / (np.sum(pwr) + 1e-18)
    peak = np.max(np.abs(data))
    print(f"{label:10s} | peak={peak:.3f} | spectral_centroid={centroid:6.0f} Hz")
