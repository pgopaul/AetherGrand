#include "../src/dsp/PianoEngine.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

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

struct Metrics {
    bool finite = true;
    float peak = 0.0f;
    double dc = 0.0;
    double rmsFirstHalf = 0.0;
    double rmsSecondHalf = 0.0;
};

static Metrics analyzeBlock(const std::vector<float>& L, const std::vector<float>& R) {
    Metrics m;
    double sum = 0.0, sq1 = 0.0, sq2 = 0.0;
    const size_t n = L.size();
    const size_t half = n / 2;
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(L[i]) || !std::isfinite(R[i])) {
            m.finite = false;
            return m;
        }
        float mono = 0.5f * (L[i] + R[i]);
        m.peak = std::max(m.peak, std::max(std::abs(L[i]), std::abs(R[i])));
        sum += mono;
        if (i < half) sq1 += mono * mono;
        else sq2 += mono * mono;
    }
    m.dc = sum / std::max<size_t>(1, n);
    m.rmsFirstHalf = std::sqrt(sq1 / std::max<size_t>(1, half));
    m.rmsSecondHalf = std::sqrt(sq2 / std::max<size_t>(1, n - half));
    return m;
}

int main() {
    using namespace aether;
    const double sr = 48000.0;
    PianoEngine engine;

    // 1. Stability & level sweep across ALL 88 keys (A0=21 .. C8=108)
    std::cout << "=== 88-Key Stability & Gain Sweep (48 kHz) ===\n";
    auto preset = getFactoryPresets()[0].params;
    preset.reverbMix = 0.0f; // dry for exact acoustic inspection
    preset.stretchTuning = 0.0f; // 12-TET for exact tuning test
    engine.setParams(preset);
    engine.prepare(sr);

    int failures = 0;
    float minPeak = 1e9f, maxPeak = 0.0f;
    for (int note = 21; note <= 108; ++note) {
        engine.reset();
        engine.noteOn(note, 0.8f);
        const int total = static_cast<int>(sr * 0.6);
        std::vector<float> L(total), R(total);
        for (int pos = 0; pos < total; pos += 256) {
            int bs = std::min(256, total - pos);
            engine.processBlock(L.data() + pos, R.data() + pos, bs);
        }
        Metrics m = analyzeBlock(L, R);
        minPeak = std::min(minPeak, m.peak);
        maxPeak = std::max(maxPeak, m.peak);
        if (!m.finite || m.peak < 0.02f || m.peak > 0.999f || std::abs(m.dc) > 0.01) {
            std::cout << "FAIL note " << note << " finite=" << m.finite
                      << " peak=" << m.peak << " dc=" << m.dc << "\n";
            ++failures;
        }
    }
    std::cout << "88-key sweep done. Failures=" << failures
              << " minPeak=" << minPeak << " maxPeak=" << maxPeak << "\n";

    // 2. Render reference single notes (A0, C2, C4, A4, C6, C8) for Python FFT tuning & decay analysis
    const int refNotes[] = { 21, 36, 60, 69, 84, 108 };
    for (int note : refNotes) {
        engine.reset();
        engine.setParams(preset);
        engine.noteOn(note, 0.80f);
        const int total = static_cast<int>(sr * 3.0);
        std::vector<float> L(total), R(total);
        for (int pos = 0; pos < total; pos += 256) {
            int bs = std::min(256, total - pos);
            engine.processBlock(L.data() + pos, R.data() + pos, bs);
        }
        writeWavStereo16("AetherGrand/tests/ref_note_" + std::to_string(note) + ".wav", L, R, 48000);
    }

    // 3. Velocity sweep on C4 (pp=0.18, mf=0.55, ff=0.98) to verify brightness scaling
    const float vels[] = { 0.18f, 0.55f, 0.98f };
    for (int i = 0; i < 3; ++i) {
        engine.reset();
        engine.setParams(preset);
        engine.noteOn(60, vels[i]);
        const int total = static_cast<int>(sr * 1.5);
        std::vector<float> L(total), R(total);
        for (int pos = 0; pos < total; pos += 256) {
            int bs = std::min(256, total - pos);
            engine.processBlock(L.data() + pos, R.data() + pos, bs);
        }
        writeWavStereo16("AetherGrand/tests/vel_" + std::to_string(i) + ".wav", L, R, 48000);
    }

    // 4. Musical Concert Grand Demo with Sustain Pedal (lush arpeggiated chord progression)
    auto concert = getFactoryPresets()[0].params;
    engine.setParams(concert);
    engine.prepare(sr);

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

    const int demoTotal = static_cast<int>(sr * 11.0);
    std::vector<float> demoL(demoTotal), demoR(demoTotal);
    size_t evIdx = 0;
    for (int pos = 0; pos < demoTotal; pos += 128) {
        const double tNow = static_cast<double>(pos) / sr;
        while (evIdx < score.size() && score[evIdx].timeSec <= tNow) {
            const auto& e = score[evIdx++];
            if (e.type == 1) engine.noteOn(e.note, e.val);
            else if (e.type == 0) engine.noteOff(e.note);
            else if (e.type == 2) engine.setSustainPedal(e.val);
        }
        int bs = std::min(128, demoTotal - pos);
        engine.processBlock(demoL.data() + pos, demoR.data() + pos, bs);
    }
    Metrics dm = analyzeBlock(demoL, demoR);
    std::cout << "Concert demo rendered: finite=" << dm.finite
              << " peak=" << dm.peak << " dc=" << dm.dc << "\n";
    writeWavStereo16("AetherGrand/demo_concert_grand.wav", demoL, demoR, 48000);

    return (failures == 0 && dm.finite) ? 0 : 1;
}
