"""Measures what makes a tone piano-like. usage: analyze_piano.py <dir from render_notes>"""
import sys, numpy as np, soundfile as sf
d = sys.argv[1]
def db(x): return 20*np.log10(np.maximum(x, 1e-9))
def partials(x, sr, f0, t0, dur=0.25, N=12):
    seg = x[int(t0*sr):int((t0+dur)*sr)]
    S = np.abs(np.fft.rfft(seg*np.hanning(len(seg)), 1 << 17))/len(seg)*4
    f = np.fft.rfftfreq(1 << 17, 1/sr); out = []; guess = f0; B = 0
    for n in range(1, N+1):
        c = n*f0*np.sqrt(1+B*n*n)
        if c*1.03 > sr/2: out.append(1e-9); continue
        m = (f > c-0.35*f0) & (f < c+0.45*f0); out.append(S[m].max())
        fm = f[m][S[m].argmax()]
        if n >= 3 and S[m].max() > 1e-6: B = max(0, min(.05, ((fm/(n*f0))**2-1)/(n*n)))
    return np.array(out)
def run(d):
    for note in (21, 28, 36, 48, 60, 72, 84, 96, 108):
        for v in (30, 75, 115):
            x, sr = sf.read(f"{d}/n{note}_v{v}.wav"); m = x.mean(1); f0 = 440*2**((note-69)/12)
            pk = np.abs(x).max(); e = lambda a, b: np.sqrt(np.mean(m[int(a*sr):int(b*sr)]**2))
            r0 = e(.03, .13)
            S = np.abs(np.fft.rfft(m[:int(.5*sr)]*np.hanning(int(sr)-1)[int(sr)//2-1:][:int(.5*sr)]))**2
            f = np.fft.rfftfreq(int(.5*sr), 1/sr); cent = (f*S).sum()/S.sum()
            env = np.abs(m[:int(.2*sr)]); tp = env.argmax()/sr*1000
            if v == 75 or note == 60:
                P = partials(m, sr, f0, .05 if note > 40 else .08, .15 if note > 40 else .3)
                print(f"{note:3d} v{v:3d} pk {db(pk):6.1f} rms {db(r0):6.1f} tpk {tp:5.1f}ms cent {cent:5.0f} | dB @.5s {db(e(.45,.55)/r0):6.1f} @1s {db(e(.95,1.05)/r0):6.1f} @2s {db(e(1.9,2.1)/r0):6.1f} @4s {db(e(3.9,4.1)/r0):6.1f} | rel " + " ".join(f"{a:4.0f}" for a in db(P/P.max())))
            else: print(f"{note:3d} v{v:3d} pk {db(pk):6.1f} rms {db(r0):6.1f} tpk {tp:5.1f}ms cent {cent:5.0f}")
if __name__ == "__main__": run(d)
