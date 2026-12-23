// Regression checks for the piano engine, plus the musical demo.
// usage: dsp_verify [demo.wav]   (exit code 0 = everything passed)
#include "dsp/PianoEngine.h"
#include <chrono>
#include <complex>
#include <cstdio>
#include <fstream>
#include <functional>
#include <future>
#include <string>
#include <vector>

using namespace aether;
static void writeWavStereo16(const std::string& path,
                             const std::vector<float>& L,
                             const std::vector<float>& R,
                             uint32_t sr) {
    const uint32_t numFrames = static_cast<uint32_t>(L.size());
    const uint16_t numChannels = 2;
    const uint16_t bitsPerSample = 16;
    const uint32_t byteRate = sr * numChannels * (bitsPerSample / 8);
    const uint16_t blockAlign = numChannels * (bitsPerSample / 8);
    const uint32_t dataSize = numFrames * blockAlign;
    const uint32_t chunkSize = 36 + dataSize;

    std::ofstream out(path, std::ios::binary);
    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&chunkSize), 4);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    uint32_t sub1 = 16;
    uint16_t fmt = 1;
    out.write(reinterpret_cast<const char*>(&sub1), 4);
    out.write(reinterpret_cast<const char*>(&fmt), 2);
    out.write(reinterpret_cast<const char*>(&numChannels), 2);
    out.write(reinterpret_cast<const char*>(&sr), 4);
    out.write(reinterpret_cast<const char*>(&byteRate), 4);
    out.write(reinterpret_cast<const char*>(&blockAlign), 2);
    out.write(reinterpret_cast<const char*>(&bitsPerSample), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataSize), 4);

    for (uint32_t i = 0; i < numFrames; ++i) {
        auto toInt16 = [](float x) -> int16_t {
            float c = std::clamp(x, -1.0f, 1.0f);
            return static_cast<int16_t>(std::lround(c * 32767.0f));
        };
        int16_t sL = toInt16(L[i]);
        int16_t sR = toInt16(R[i]);
        out.write(reinterpret_cast<const char*>(&sL), 2);
        out.write(reinterpret_cast<const char*>(&sR), 2);
    }
}


using Buf = std::vector<float>;
struct Take { Buf l, r; };

static void render(PianoEngine& e, Take& t, double seconds, double sr, int block = 128) {
    const size_t start = t.l.size(), n = static_cast<size_t>(seconds * sr);
    t.l.resize(start + n); t.r.resize(start + n);
    for (size_t i = 0; i < n; i += block)
        e.processBlock(&t.l[start + i], &t.r[start + i], static_cast<int>(std::min<size_t>(block, n - i)));
}
static float peak(const Take& t) {
    float p = 0; for (size_t i = 0; i < t.l.size(); ++i) {
        if (!std::isfinite(t.l[i]) || !std::isfinite(t.r[i])) return 1e9f;
        p = std::max(p, std::max(std::abs(t.l[i]), std::abs(t.r[i]))); }
    return p;
}
static double rmsDb(const Take& t, double a, double b, double sr) {
    double s = 0; const size_t i0 = (size_t) (a * sr), i1 = std::min(t.l.size(), (size_t) (b * sr));
    for (size_t i = i0; i < i1; ++i) s += 0.5 * (t.l[i] * t.l[i] + t.r[i] * t.r[i]);
    return 10.0 * std::log10(s / (i1 - i0) + 1e-20);
}
static double levelAt(const Take& t, double hz, double a, double b, double sr) { // windowed single-bin DFT
    std::complex<double> s = 0; const size_t i0 = (size_t) (a * sr), n = (size_t) ((b - a) * sr);
    for (size_t i = 0; i < n; ++i)
        s += (0.5 - 0.5 * std::cos(kTwoPi * i / n)) * t.l[i0 + i] * std::polar(1.0, -kTwoPi * hz * i / sr);
    return std::abs(s) / n;
}
static PianoParams dry() { auto p = getFactoryPresets()[0].params; p.reverbMix = 0; return p; }
static std::string fmt(const char* f, double a, double b = 0, double c = 0) {
    char s[200]; std::snprintf(s, sizeof s, f, a, b, c); return s;
}
struct Result { bool ok; std::string text; };

static Result keyboardSweep(double sr) {
    PianoEngine e; e.setParams(dry()); e.prepare(sr);
    float lo = 9, hi = 0;
    for (int n = 21; n <= 108; ++n) {
        e.reset(); e.noteOn(n, 0.8f); Take t; render(e, t, 0.5, sr);
        const float p = peak(t); lo = std::min(lo, p); hi = std::max(hi, p);
    }
    return { lo > 0.02f && hi < 0.95f, fmt("88 keys at %.0f Hz: peaks %.3f .. %.3f", sr, lo, hi) };
}
static Result tuning() {
    PianoEngine e; auto p = dry(); p.stretchTuning = 0; e.setParams(p); e.prepare(48000);
    double worst = 0;
    for (int n = 33; n <= 100; ++n) {
        e.reset(); e.noteOn(n, 0.6f); Take t; render(e, t, 1.1, 48000);
        const double f0 = 440.0 * std::pow(2.0, (n - 69) / 12.0); double best = 0, at = 0;
        for (double c = -20; c <= 20; c += 1.0) {
            const double v = levelAt(t, f0 * std::pow(2.0, c / 1200.0), 0.05, 1.05, 48000);
            if (v > best) { best = v; at = c; }
        }
        worst = std::max(worst, std::abs(at));
    }
    return { worst <= 6.0, fmt("tuning A1..E7: worst error %.0f cents", worst) };
}
static Result velocityTone() { // harder strikes must be brighter, not just louder
    PianoEngine e; e.setParams(dry()); e.prepare(48000);
    double tilt[2], level[2]; const float vel[2] = { 0.2f, 0.95f };
    for (int i = 0; i < 2; ++i) {
        e.reset(); e.noteOn(60, vel[i]); Take t; render(e, t, 0.6, 48000);
        PianoParams p = dry(); const auto k = makeKeyPhysics(60, p); double hi = 0, low = 0;
        for (int n = 1; n <= 4; ++n) low += std::pow(levelAt(t, partialFreq(k, n), 0.03, 0.33, 48000), 2);
        for (int n = 9; n <= 15; ++n) hi += std::pow(levelAt(t, partialFreq(k, n), 0.03, 0.33, 48000), 2);
        tilt[i] = 10 * std::log10(hi / low); level[i] = rmsDb(t, 0.03, 0.33, 48000);
    }
    return { tilt[1] > tilt[0] + 6 && level[1] > level[0] + 15,
             fmt("C4 pp->ff: %.1f dB louder, upper partials %.1f dB stronger relative to H1-4", level[1] - level[0], tilt[1] - tilt[0]) };
}
static Result twoStageDecay() {
    PianoEngine e; e.setParams(dry()); e.prepare(48000); e.noteOn(60, 0.7f); Take t; render(e, t, 5.0, 48000);
    const double a = rmsDb(t, .1, .3, 48000) - rmsDb(t, 1.1, 1.3, 48000), b = (rmsDb(t, 1.2, 2.0, 48000) - rmsDb(t, 4.2, 5.0, 48000)) / 3.0;
    return { a > 4 && a < 18 && b > 0.5 && b < 0.7 * a, fmt("C4 decay: %.1f dB/s at first, %.1f dB/s later", a, b) };
}
static Result dampers() {
    PianoEngine e; e.setParams(dry()); e.prepare(48000); Take t;
    e.noteOn(48, 0.7f); render(e, t, 0.5, 48000); e.noteOff(48); render(e, t, 1.0, 48000);
    const double drop = rmsDb(t, .4, .5, 48000) - rmsDb(t, 1.0, 1.1, 48000);
    PianoEngine q; q.setParams(dry()); q.prepare(48000); Take u;
    q.setSustainPedal(1); q.noteOn(48, 0.7f); render(q, u, 0.5, 48000); q.noteOff(48); render(q, u, 1.0, 48000);
    const double held = rmsDb(u, .4, .5, 48000) - rmsDb(u, 1.0, 1.1, 48000);
    return { drop > 30 && held < 10, fmt("release: key up drops %.0f dB in 0.5 s, with pedal %.1f dB", drop, held) };
}
static Result sympathetic() { // silently held C4 must sing after a staccato C3
    double lv[2];
    for (int i = 0; i < 2; ++i) {
        PianoEngine e; auto p = dry(); p.sympatheticRes = i ? 0.5f : 0.0f; e.setParams(p); e.prepare(48000); Take t;
        e.noteOn(60, 0.001f); render(e, t, 3.0, 48000); t = {};
        e.noteOn(48, 0.9f); e.setSustainPedal(0); render(e, t, 0.4, 48000); e.noteOff(48);
        e.setSustainPedal(i ? 1.0f : 0.0f); render(e, t, 1.6, 48000);
        lv[i] = rmsDb(t, 1.2, 2.0, 48000);
    }
    return { lv[1] > lv[0] + 6 && lv[1] < -25, fmt("sympathetic ring: %.0f dB (off: %.0f dB)", lv[1], lv[0]) };
}
static Result blockSizes() { // output must not depend on the host's buffer size
    Take a, b; for (int i = 0; i < 2; ++i) {
        PianoEngine e; e.setParams(dry()); e.prepare(48000); e.noteOn(45, 0.7f); e.noteOn(64, 0.7f);
        render(e, i ? b : a, 0.5, 48000, i ? 37 : 512); }
    float d = 0; for (size_t i = 0; i < a.l.size(); ++i) d = std::max(d, std::abs(a.l[i] - b.l[i]));
    return { d < 0.001f, fmt("block size 512 vs 37: max difference %.5f", d) };
}
static Result presets() {
    float hi = 0; for (const auto& pr : getFactoryPresets()) {
        PianoEngine e; e.setParams(pr.params); e.prepare(44100); Take t; e.setSustainPedal(1);
        for (int n : { 36, 43, 48, 55, 60, 64, 67, 72 }) e.noteOn(n, 0.75f);
        render(e, t, 1.5, 44100); const float p = peak(t); if (p > 1.0f || p < 0.05f) return { false, std::string("preset ") + pr.name + fmt(" peak %.2f", p) };
        hi = std::max(hi, p); }
    return { true, fmt("all presets, 8-note chord: max peak %.2f", hi) };
}
static Result extremes() { // every parameter at both ends, repeated hard strikes with pedal
    float hi = 0; for (int i = 0; i < 28; ++i) {
        PianoParams p = getFactoryPresets()[0].params; reinterpret_cast<float*>(&p)[i / 2] = (i & 1) ? 1.0f : 0.0f;
        PianoEngine e; e.setParams(p); e.prepare(48000); e.setSustainPedal(1); Take t;
        for (int r = 0; r < 6; ++r) { for (int n : { 21, 40, 60, 80, 108 }) e.noteOn(n, 1.0f); render(e, t, 0.12, 48000); }
        render(e, t, 1.0, 48000); hi = std::max(hi, peak(t)); }
    return { hi <= 1.0f, fmt("28 parameter extremes with repeated ff strikes: max peak %.2f", hi) };
}
static Result cpu(double sr) {
    _mm_setcsr(_mm_getcsr() | 0x8040); // flush denormals, as the plugin does
    PianoEngine e; e.setParams(getFactoryPresets()[0].params); e.prepare(sr); e.setSustainPedal(1); Take t;
    double worst = 0, total = 0; int blocks = 0, note = 0; float L[128], R[128]; const double budget = 128 / sr;
    for (int i = 0; i < 3 * sr / 128; ++i) {
        const auto a = std::chrono::steady_clock::now();
        if (i % (int) (sr * 0.05 / 128) == 0 && note < 64) { e.noteOn(24 + (note * 37) % 80, 0.8f); ++note; }
        e.processBlock(L, R, 128);
        const double d = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
        worst = std::max(worst, d); total += d; ++blocks;
    }
    return { total / blocks < 0.6 * budget, fmt("CPU at %.0f Hz, up to 60 pedalled notes: avg %.0f%%, worst block %.0f%% of one core", sr, 100 * total / blocks / budget, 100 * worst / budget) };
}

static void demo(const std::string& path) {
    const double sr = 48000.0;
    PianoEngine engine; engine.setParams(getFactoryPresets()[0].params); engine.prepare(sr);
    struct Event { double timeSec; int type; int note; float val; }; // type: 1=on, 0=off, 2=sustain
    std::vector<Event> score = {
        // Bar 1: Cmaj9 arpeggio
        {0.00, 2, 0, 1.0f},
        {0.02, 1, 36, 0.65f}, {0.18, 1, 48, 0.55f}, {0.34, 1, 55, 0.52f},
        {0.50, 1, 62, 0.58f}, {0.66, 1, 64, 0.68f}, {0.82, 1, 71, 0.72f},
        {1.10, 1, 76, 0.76f}, {1.65, 1, 74, 0.62f}, {2.10, 1, 71, 0.58f},
        // Pedal lift & re-press -> Bar 2: Am9
        {2.55, 2, 0, 0.0f}, {2.65, 2, 0, 1.0f},
        {2.70, 1, 33, 0.68f}, {2.86, 1, 45, 0.54f}, {3.02, 1, 52, 0.50f},
        {3.18, 1, 59, 0.58f}, {3.34, 1, 60, 0.66f}, {3.50, 1, 67, 0.70f},
        {3.80, 1, 72, 0.74f}, {4.35, 1, 71, 0.60f}, {4.75, 1, 67, 0.56f},
        // Bar 3: Fmaj9 -> G13 -> Cmaj9 grand final chord
        {5.20, 2, 0, 0.0f}, {5.30, 2, 0, 1.0f},
        {5.35, 1, 29, 0.72f}, {5.50, 1, 41, 0.56f}, {5.65, 1, 52, 0.58f},
        {5.80, 1, 57, 0.62f}, {5.95, 1, 64, 0.70f}, {6.10, 1, 67, 0.75f},
        {6.75, 2, 0, 0.0f}, {6.85, 2, 0, 1.0f},
        {6.90, 1, 36, 0.78f}, {6.92, 1, 48, 0.65f}, {6.94, 1, 55, 0.62f},
        {6.96, 1, 62, 0.66f}, {6.98, 1, 64, 0.72f}, {7.00, 1, 71, 0.74f},
        {7.02, 1, 76, 0.80f},
        {9.80, 2, 0, 0.0f}
    };


    Take t; size_t ev = 0;
    for (double now = 0; now < 13.0; now += 128 / sr) {
        for (; ev < score.size() && score[ev].timeSec <= now; ++ev) {
            const auto& e = score[ev];
            if (e.type == 1) engine.noteOn(e.note, e.val); else if (e.type == 0) engine.noteOff(e.note); else engine.setSustainPedal(e.val);
        }
        render(engine, t, 128.5 / sr, sr);
    }
    std::printf("demo peak %.2f -> %s\n", peak(t), path.c_str());
    writeWavStereo16(path, t.l, t.r, 48000);
}

int main(int argc, char** argv) {
    std::vector<std::function<Result()>> tests = {
        [] { return keyboardSweep(44100); }, [] { return keyboardSweep(48000); }, [] { return keyboardSweep(96000); },
        tuning, velocityTone, twoStageDecay, dampers, sympathetic, blockSizes, presets, extremes };
    std::vector<std::future<Result>> jobs;
    for (auto& t : tests) jobs.push_back(std::async(std::launch::async, t));
    int failed = 0;
    auto report = [&](const Result& r) { std::printf("%s  %s\n", r.ok ? "PASS" : "FAIL", r.text.c_str()); failed += !r.ok; };
    for (auto& j : jobs) report(j.get());
    report(cpu(48000)); report(cpu(96000)); // timed alone so the other tests do not disturb them
    if (argc > 1) demo(argv[1]);
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
