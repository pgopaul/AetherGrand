#pragma once

#include "PianoParams.h"
#include "PianoVoice.h"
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

// Short Schroeder Allpass Plate Diffuser: smears raw waveguide spike coherence into the
// dense, hollow, woody acoustic projection of a 9-foot spruce piano soundboard!
struct PlateDiffuser {
    static constexpr int kMaxDelay = 512;
    static constexpr int kMask = kMaxDelay - 1;
    std::array<float, kMaxDelay> buf{};
    int writeIdx = 0;
    int delayLen = 32;
    float g = 0.45f;

    void configure(double sr, double delayMs, float feedback) {
        delayLen = std::clamp(static_cast<int>(std::round(delayMs * 0.001 * sr)), 4, kMaxDelay - 2);
        g = std::clamp(feedback, -0.75f, 0.75f);
    }

    void reset() { buf.fill(0.0f); writeIdx = 0; }

    inline float process(float x) {
        const int rPos = (writeIdx - delayLen) & kMask;
        const float d = buf[rPos];
        const float w = x + g * d;
        buf[writeIdx] = (std::abs(w) < 1e-22f) ? 0.0f : w;
        writeIdx = (writeIdx + 1) & kMask;
        return d - g * w;
    }
};

// Spruce Concert Grand Soundboard Model + Lid Acoustics:
// - Real-time Partitioned FFT 2D Sitka Spruce Soundboard + Maple Rim + Open Lid Convolution (~220 wood plate modes!)
// - Concert grand bridge radiation EQ + Lid Position filter (closed / half-stick / full open)
class SoundboardProcessor {
public:
    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        convolver.prepare(sampleRate);

        // Clean acoustic grand tonal balance
        warmthL.setPeaking(sampleRate, 185.0, 0.85, 2.0);
        warmthR.setPeaking(sampleRate, 185.0, 0.85, 2.0);
        dipL.setPeaking(sampleRate, 540.0, 1.10, -1.8);
        dipR.setPeaking(sampleRate, 540.0, 1.10, -1.8);
        presenceL.setPeaking(sampleRate, 2400.0, 0.85, 2.2);
        presenceR.setPeaking(sampleRate, 2400.0, 0.85, 2.2);
        subHpL.setHighpass(sampleRate, 26.0, 0.707);
        subHpR.setHighpass(sampleRate, 26.0, 0.707);

        updateLid(0.85f);
        reset();
    }

    void reset() {
        convolver.reset();
        warmthL.reset(); warmthR.reset();
        dipL.reset(); dipR.reset();
        presenceL.reset(); presenceR.reset();
        lidLpL.reset(); lidLpR.reset();
        lidShelfL.reset(); lidShelfR.reset();
        subHpL.reset(); subHpR.reset();
    }

    void updateLid(float lidPos) {
        if (std::abs(lidPos - cachedLid) < 0.005f) return;
        cachedLid = std::clamp(lidPos, 0.0f, 1.0f);

        const double lpHz = 1850.0 * std::pow(10.5, static_cast<double>(cachedLid));
        const double shelfDb = -5.2 + 7.2 * static_cast<double>(cachedLid);

        lidLpL.setLowpass(sampleRate, std::min(lpHz, sampleRate * 0.44), 0.707);
        lidLpR.setLowpass(sampleRate, std::min(lpHz, sampleRate * 0.44), 0.707);
        lidShelfL.setHighShelf(sampleRate, 2800.0, shelfDb);
        lidShelfR.setHighShelf(sampleRate, 2800.0, shelfDb);
    }

    inline void processStereo(float& l, float& r, float bodyAmount, float lidPos) {
        updateLid(lidPos);

        // 1. 220-mode 2D Sitka Spruce Soundboard + Rim/Lid Partitioned FFT Convolution!
        convolver.processStereo(l, r, bodyAmount);

        // 2. Concert grand tonal radiation + lid acoustics + subsonic protection
        l = subHpL.process(lidShelfL.process(lidLpL.process(presenceL.process(dipL.process(warmthL.process(l))))));
        r = subHpR.process(lidShelfR.process(lidLpR.process(presenceR.process(dipR.process(warmthR.process(r))))));
    }

private:
    double sampleRate = 48000.0;
    float cachedLid = -1.0f;
    SoundboardConvolver convolver;
    Biquad warmthL, warmthR;
    Biquad dipL, dipR;
    Biquad presenceL, presenceR;
    Biquad lidLpL, lidLpR;
    Biquad lidShelfL, lidShelfR;
    Biquad subHpL, subHpR;
};

// Lush 8-Channel Hadamard Feedback Delay Network (FDN) Concert Hall Reverb
// Zero external IR files; smooth, metallic-free concert hall acoustics with air absorption.
class ConcertHallFDN {
public:
    static constexpr int kChannels = 8;
    static constexpr int kMaxDelay = 8192;
    static constexpr int kMask = kMaxDelay - 1;

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        updateRoomSize(0.58f);
        reset();
    }

    void reset() {
        for (int c = 0; c < kChannels; ++c) {
            buffers[c].fill(0.0f);
            writeIdx[c] = 0;
            dampState[c] = 0.0f;
        }
        preDelayBufL.fill(0.0f);
        preDelayBufR.fill(0.0f);
        preIdx = 0;
    }

    void updateRoomSize(float roomSize) {
        if (std::abs(roomSize - cachedSize) < 0.005f) return;
        cachedSize = std::clamp(roomSize, 0.0f, 1.0f);

        // Mutually prime base delay times in ms (23 ms .. 68 ms), scaled by room size
        static constexpr double baseMs[kChannels] = { 23.7, 29.3, 35.1, 41.9, 48.7, 55.3, 61.7, 68.9 };
        const double sizeScale = 0.55 + 0.95 * static_cast<double>(cachedSize);
        const double rt60 = 0.75 + 3.4 * static_cast<double>(cachedSize) * static_cast<double>(cachedSize);

        for (int c = 0; c < kChannels; ++c) {
            const double dMs = baseMs[c] * sizeScale;
            delayLen[c] = std::clamp(static_cast<int>(std::round(dMs * 0.001 * sampleRate)), 32, kMaxDelay - 4);
            const double loopSec = static_cast<double>(delayLen[c]) / sampleRate;
            feedbackGain[c] = static_cast<float>(std::clamp(std::pow(10.0, -3.0 * loopSec / rt60), 0.45, 0.965));
        }

        // Air absorption high-frequency damping inside reverb loop
        const double airCutHz = 6500.0 - 2400.0 * static_cast<double>(cachedSize);
        dampCoeff = static_cast<float>(std::exp(-kTwoPi * airCutHz / sampleRate));

        // Pre-delay (8 ms .. 26 ms) for clarity and realistic concert hall distance
        preDelaySamples = std::clamp(static_cast<int>((0.008 + 0.018 * cachedSize) * sampleRate), 16, kPreMax - 2);
    }

    inline void processStereo(float& l, float& r, float mix, float roomSize) {
        updateRoomSize(roomSize);
        if (mix <= 0.0005f) return;

        // Pre-delay
        preDelayBufL[preIdx] = l;
        preDelayBufR[preIdx] = r;
        const int pr = (preIdx - preDelaySamples) & (kPreMax - 1);
        const float inL = preDelayBufL[pr];
        const float inR = preDelayBufR[pr];
        preIdx = (preIdx + 1) & (kPreMax - 1);

        // Read all 8 delay lines & apply air absorption damping
        float x[kChannels];
        for (int c = 0; c < kChannels; ++c) {
            const int rPos = (writeIdx[c] - delayLen[c]) & kMask;
            const float raw = buffers[c][rPos];
            dampState[c] = (1.0f - dampCoeff) * raw + dampCoeff * dampState[c];
            x[c] = dampState[c] * feedbackGain[c];
        }

        // Fast orthonormal 8x8 Walsh-Hadamard mixing matrix (factor 1/sqrt(8) = 0.35355339)
        // Energy-preserving maximum diffusion!
        float t0 = x[0] + x[1], t1 = x[0] - x[1];
        float t2 = x[2] + x[3], t3 = x[2] - x[3];
        float t4 = x[4] + x[5], t5 = x[4] - x[5];
        float t6 = x[6] + x[7], t7 = x[6] - x[7];

        float u0 = t0 + t2, u1 = t1 + t3, u2 = t0 - t2, u3 = t1 - t3;
        float u4 = t4 + t6, u5 = t5 + t7, u6 = t4 - t6, u7 = t5 - t7;

        constexpr float invSqrt8 = 0.35355339f;
        float m[kChannels] = {
            (u0 + u4) * invSqrt8, (u1 + u5) * invSqrt8,
            (u2 + u6) * invSqrt8, (u3 + u7) * invSqrt8,
            (u0 - u4) * invSqrt8, (u1 - u5) * invSqrt8,
            (u2 - u6) * invSqrt8, (u3 - u7) * invSqrt8
        };

        // Inject stereo input with alternating polarity into all 8 channels
        const float inMid = 0.5f * (inL + inR);
        const float inSide = 0.5f * (inL - inR);
        const float inject[kChannels] = {
            (inMid + inSide) * 0.35f,  (inMid - inSide) * 0.35f,
            (inMid + inSide) * -0.35f, (inMid - inSide) * -0.35f,
            inL * 0.35f,               inR * 0.35f,
            -inL * 0.35f,              -inR * 0.35f
        };

        for (int c = 0; c < kChannels; ++c) {
            float w = m[c] + inject[c];
            if (std::abs(w) < 1e-22f) w = 0.0f;
            buffers[c][writeIdx[c]] = w;
            writeIdx[c] = (writeIdx[c] + 1) & kMask;
        }

        // Decorrelated stereo tap out
        const float wetL = (x[0] + x[2] - x[4] + x[6]) * 0.38f;
        const float wetR = (x[1] - x[3] + x[5] + x[7]) * 0.38f;

        const float dryGain = std::cos(mix * 0.5f * static_cast<float>(kPi) * 0.7f);
        const float wetGain = std::sin(mix * 0.5f * static_cast<float>(kPi)) * 0.95f;
        l = l * dryGain + wetL * wetGain;
        r = r * dryGain + wetR * wetGain;
    }

private:
    static constexpr int kPreMax = 4096;
    double sampleRate = 48000.0;
    float cachedSize = -1.0f;
    float dampCoeff = 0.3f;

    std::array<std::array<float, kMaxDelay>, kChannels> buffers{};
    std::array<int, kChannels> writeIdx{};
    std::array<int, kChannels> delayLen{};
    std::array<float, kChannels> feedbackGain{};
    std::array<float, kChannels> dampState{};

    std::array<float, kPreMax> preDelayBufL{};
    std::array<float, kPreMax> preDelayBufR{};
    int preIdx = 0;
    int preDelaySamples = 512;
};

} // namespace aether
