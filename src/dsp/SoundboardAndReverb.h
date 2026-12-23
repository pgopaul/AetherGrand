#pragma once

#include "PianoPhysics.h"
#include "SoundboardConvolver.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace aether {

// Simple RBJ Biquad filter for soundboard modal resonances, lid shelf, and tone shaping
struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() { z1 = 0.0f; z2 = 0.0f; }

    inline float process(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return (std::abs(y) < 1e-24f) ? 0.0f : y;
    }

    void setPeaking(double sr, double freqHz, double Q, double gainDb) {
        freqHz = std::clamp(freqHz, 20.0, sr * 0.45);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = kTwoPi * freqHz / sr;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * Q);
        const double a0 = 1.0 + alpha / A;
        b0 = static_cast<float>((1.0 + alpha * A) / a0);
        b1 = static_cast<float>((-2.0 * cw) / a0);
        b2 = static_cast<float>((1.0 - alpha * A) / a0);
        a1 = static_cast<float>((-2.0 * cw) / a0);
        a2 = static_cast<float>((1.0 - alpha / A) / a0);
    }

    void setBandpass(double sr, double freqHz, double Q) {
        freqHz = std::clamp(freqHz, 20.0, sr * 0.45);
        const double w0 = kTwoPi * freqHz / sr;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * Q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>(alpha / a0);
        b1 = 0.0f;
        b2 = static_cast<float>(-alpha / a0);
        a1 = static_cast<float>((-2.0 * cw) / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
    }

    void setLowpass(double sr, double freqHz, double Q) {
        freqHz = std::clamp(freqHz, 40.0, sr * 0.46);
        const double w0 = kTwoPi * freqHz / sr;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * Q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>(((1.0 - cw) * 0.5) / a0);
        b1 = static_cast<float>((1.0 - cw) / a0);
        b2 = static_cast<float>(((1.0 - cw) * 0.5) / a0);
        a1 = static_cast<float>((-2.0 * cw) / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
    }

    void setHighShelf(double sr, double freqHz, double gainDb) {
        freqHz = std::clamp(freqHz, 100.0, sr * 0.45);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = kTwoPi * freqHz / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw * 0.5 * std::sqrt(2.0);
        const double sqA = 2.0 * std::sqrt(A) * alpha;
        const double a0 = (A + 1.0) - (A - 1.0) * cw + sqA;
        b0 = static_cast<float>((A * ((A + 1.0) + (A - 1.0) * cw + sqA)) / a0);
        b1 = static_cast<float>((-2.0 * A * ((A - 1.0) + (A + 1.0) * cw)) / a0);
        b2 = static_cast<float>((A * ((A + 1.0) + (A - 1.0) * cw - sqA)) / a0);
        a1 = static_cast<float>((2.0 * ((A - 1.0) - (A + 1.0) * cw)) / a0);
        a2 = static_cast<float>(((A + 1.0) - (A - 1.0) * cw - sqA) / a0);
    }

    void setHighpass(double sr, double freqHz, double Q) {
        freqHz = std::clamp(freqHz, 10.0, sr * 0.45);
        const double w0 = kTwoPi * freqHz / sr;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * Q);
        const double a0 = 1.0 + alpha;
        b0 = static_cast<float>(((1.0 + cw) * 0.5) / a0);
        b1 = static_cast<float>(-(1.0 + cw) / a0);
        b2 = static_cast<float>(((1.0 + cw) * 0.5) / a0);
        a1 = static_cast<float>((-2.0 * cw) / a0);
        a2 = static_cast<float>((1.0 - alpha) / a0);
    }
};

// Soundboard radiation followed by the lid (closed / half stick / full stick) and a body tilt.
class SoundboardProcessor {
public:
    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        convolver.prepare(sampleRate);
        cachedLid = cachedBody = -1.0f;
        reset();
    }

    void reset() {
        convolver.reset();
        for (auto& c : filters) for (auto& f : c) f.reset();
    }

    int samplesToBoundary() const { return convolver.samplesToBoundary(); }
    double powerAt(double hz, double ga, double gb) const { return convolver.powerAt(hz, ga, gb); }

    static double radiation(double hz) { return SoundboardConvolver::radiation(hz); }

    void process(const float* a, const float* b, float* l, float* r, int n, float body, float lid) {
        update(body, lid);
        convolver.process(a, b, l, r, n);
        for (int i = 0; i < n; ++i) {
            for (auto& f : filters[0]) l[i] = f.process(l[i]);
            for (auto& f : filters[1]) r[i] = f.process(r[i]);
        }
    }

private:
    void update(float body, float lid) {
        if (std::abs(lid - cachedLid) > 0.004f) {
            cachedLid = lid;
            const double lp = std::min(1900.0 * std::pow(11.5, static_cast<double>(lid)), sampleRate * 0.44);
            for (auto& c : filters) {
                c[0].setLowpass(sampleRate, lp, 0.6);
                c[1].setHighShelf(sampleRate, 2300.0, (lid - 0.85) * 9.0);
            }
        }
        if (std::abs(body - cachedBody) > 0.004f) {
            cachedBody = body;
            for (auto& c : filters) c[2].setPeaking(sampleRate, 210.0, 0.6, (body - 0.58) * 11.0);
        }
    }

    double sampleRate = 48000.0;
    float cachedLid = -1.0f, cachedBody = -1.0f;
    SoundboardConvolver convolver;
    std::array<std::array<Biquad, 3>, 2> filters{};
};

// Room/hall: per-channel allpass diffusion into a 16-line Hadamard feedback delay network.
class ConcertHallFDN {
public:
    static constexpr int kLines = 16;

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        int size = 1;
        while (size < static_cast<int>(0.16 * sampleRate) + 8) size <<= 1;
        mask = size - 1;
        for (auto& b : lines) b.assign(static_cast<size_t>(size), 0.0f);
        for (auto& c : pre) c.assign(static_cast<size_t>(size), 0.0f);
        for (auto& c : diff) for (auto& d : c) d.assign(static_cast<size_t>(size), 0.0f);
        cachedSize = -1.0f;
        updateRoomSize(0.58f);
        reset();
    }

    void reset() {
        for (auto& b : lines) std::fill(b.begin(), b.end(), 0.0f);
        for (auto& c : pre) std::fill(c.begin(), c.end(), 0.0f);
        for (auto& c : diff) for (auto& d : c) std::fill(d.begin(), d.end(), 0.0f);
        lp.fill(0.0f); hpState.fill(0.0f);
        w = 0;
    }

    void process(float* l, float* r, int n, float mix, float roomSize) {
        updateRoomSize(roomSize);
        if (mix <= 0.0005f) return;
        const float dry = std::cos(mix * 0.35f * static_cast<float>(kPi));
        const float wet = std::sin(mix * 0.5f * static_cast<float>(kPi)) * 0.80f;
        for (int i = 0; i < n; ++i) {
            const float in[2] = { l[i], r[i] };
            float d[2];
            for (int c = 0; c < 2; ++c) {
                pre[c][w] = in[c];
                float x = pre[c][(w - preDelay) & mask];
                hpState[c] += hpCoeff * (x - hpState[c]);   // keep rumble out of the tail
                x -= hpState[c];
                for (int k = 0; k < 4; ++k) {
                    const float z = diff[c][k][(w - diffLen[c][k]) & mask];
                    const float v = x - 0.62f * z;
                    diff[c][k][w] = v;
                    x = z + 0.62f * v;
                }
                d[c] = x;
            }
            float x[kLines], outL = 0.0f, outR = 0.0f;
            for (int k = 0; k < kLines; ++k) {
                lp[k] += dampCoeff * (lines[k][(w - len[k]) & mask] - lp[k]);
                x[k] = lp[k] * fb[k];
                const float s = (k & 2) ? -x[k] : x[k];
                if (k & 1) outR += s; else outL += s;
            }
            for (int h = 1; h < kLines; h <<= 1)
                for (int a = 0; a < kLines; a += 2 * h)
                    for (int b = a; b < a + h; ++b) {
                        const float p = x[b], q = x[b + h];
                        x[b] = p + q; x[b + h] = p - q;
                    }
            for (int k = 0; k < kLines; ++k)
                lines[k][w] = 0.25f * x[k] + ((k & 4) ? -d[k & 1] : d[k & 1]) * 0.35f;
            w = (w + 1) & mask;
            l[i] = l[i] * dry + outL * wet;
            r[i] = r[i] * dry + outR * wet;
        }
    }

private:
    void updateRoomSize(float size) {
        if (std::abs(size - cachedSize) < 0.005f) return;
        cachedSize = std::clamp(size, 0.0f, 1.0f);
        static constexpr double ms[kLines] = { 31.3, 35.9, 38.7, 42.1, 45.7, 49.3, 53.9, 57.1,
                                               61.9, 65.3, 70.7, 74.9, 79.3, 84.1, 89.9, 95.3 };
        static constexpr double dms[2][4] = { { 4.31, 6.97, 10.13, 14.71 }, { 4.73, 6.37, 10.91, 13.93 } };
        const double scale = 0.40 + 1.05 * cachedSize;
        const double rt60 = 0.55 + 3.2 * cachedSize * cachedSize;
        auto smp = [&](double m) { return std::clamp(static_cast<int>(m * 0.001 * sampleRate), 1, mask - 1); };
        for (int k = 0; k < kLines; ++k) {
            len[k] = smp(ms[k] * scale);
            fb[k] = static_cast<float>(std::pow(10.0, -3.0 * len[k] / sampleRate / rt60));
        }
        for (int c = 0; c < 2; ++c) for (int k = 0; k < 4; ++k) diffLen[c][k] = smp(dms[c][k] * (0.6 + 0.6 * cachedSize));
        dampCoeff = static_cast<float>(1.0 - std::exp(-kTwoPi * (7500.0 - 2500.0 * cachedSize) / sampleRate));
        hpCoeff = static_cast<float>(1.0 - std::exp(-kTwoPi * 90.0 / sampleRate));
        preDelay = smp(6.0 + 16.0 * cachedSize);
    }

    double sampleRate = 48000.0;
    float cachedSize = -1.0f, dampCoeff = 0.5f, hpCoeff = 0.01f;
    int mask = 1, w = 0, preDelay = 1;
    std::array<std::vector<float>, kLines> lines;
    std::vector<float> pre[2], diff[2][4];
    std::array<int, kLines> len{};
    std::array<float, kLines> fb{}, lp{};
    std::array<float, 2> hpState{};
    int diffLen[2][4]{};
};

} // namespace aether
