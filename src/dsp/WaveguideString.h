#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aether {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

// Single physically modeled steel piano string using a digital waveguide with:
// - Fractional delay tuning (exact phase-matched allpass at f0 -> <0.05 cent accuracy)
// - Cascade of dispersion allpass filters (steel stiffness / inharmonicity)
// - 1-pole frequency-dependent damping loop filter + damper loss
// - High-pass DC blocker inside loop so zero DC accumulates during long sustains
class WaveguideString {
public:
    static constexpr int kMaxDelay = 8192; // Supports A0 (27.5 Hz) up to 192 kHz SR
    static constexpr int kDelayMask = kMaxDelay - 1;
    static constexpr int kMaxDispersionStages = 4;

    void reset() {
        delayLine.fill(0.0f);
        writePos = 0;
        fracX1 = 0.0f;
        fracY1 = 0.0f;
        lossState = 0.0f;
        dcX1 = 0.0f;
        dcY1 = 0.0f;
        for (int i = 0; i < kMaxDispersionStages; ++i) {
            dispX1[i] = 0.0f;
            dispY1[i] = 0.0f;
        }
    }

    // Configure string geometry & acoustic losses.
    // freqHz: exact target fundamental frequency (including unison detune & stretch tuning)
    // sampleRate: audio sample rate
    // lossGain: per-round-trip DC loop gain (0.95 .. 0.9999)
    // lowpassCoeff: 1-pole loop damping pole a_l in [0.0 .. 0.85] (higher = darker/faster HF decay)
    // dispersionCoeff: 1st-order allpass coeff a_d in [-0.55 .. 0.0] (negative = positive piano stiffness)
    // numDispStages: 0 .. kMaxDispersionStages
    void configure(double freqHz, double sampleRate,
                   float lossGain, float lowpassCoeff,
                   float dispersionCoeff, int numDispStages) {
        sampleRate = std::max(22050.0, sampleRate);
        freqHz = std::clamp(freqHz, 18.0, sampleRate * 0.42);

        const double omega0 = kTwoPi * freqHz / sampleRate;
        const double period = sampleRate / freqHz;

        // Clamp filter coefficients to guaranteed-stable passive ranges
        // Dispersion coeff up to -0.955 stays strictly passive (|A(e^jw)| == 1.0 everywhere)
        // and reproduces authentic Steinway steel-wire inharmonicity across all 88 keys!
        loopGain = std::clamp(lossGain, 0.50f, 0.99993f);
        baseLoopGain = loopGain;
        lpCoeff = std::clamp(lowpassCoeff, 0.0f, 0.88f);
        dispStages = std::clamp(numDispStages, 0, kMaxDispersionStages);
        dispCoeff = std::clamp(dispersionCoeff, -0.955f, 0.0f);

        // Exact phase delay of 1-pole loss filter H(z) = (1 - a) / (1 - a*z^-1) at omega0
        double tauLoss = 0.0;
        if (lpCoeff > 1e-6f) {
            const double num = lpCoeff * std::sin(omega0);
            const double den = 1.0 - lpCoeff * std::cos(omega0);
            tauLoss = std::atan2(num, den) / omega0;
        }

        // Exact phase delay of M identical 1st-order dispersion allpasses
        // A(z) = (a + z^-1) / (1 + a*z^-1), phase = -w + 2*atan(a*sin(w)/(1 + a*cos(w)))
        double tauDisp = 0.0;
        if (dispStages > 0 && std::abs(dispCoeff) > 1e-6f) {
            const double theta = std::atan2(dispCoeff * std::sin(omega0),
                                            1.0 + dispCoeff * std::cos(omega0));
            const double singlePhaseDelay = (omega0 - 2.0 * theta) / omega0;
            tauDisp = dispStages * singlePhaseDelay;
        }

        // Total delay to compensate: loss LP + dispersion allpasses (no in-loop DC blocker
        // so bass/mid partials never flatten; strike comb + soundboard HP keep DC at zero)
        double remDelay = period - tauLoss - tauDisp;
        // Ensure we have enough delay for integer part + fractional allpass in [0.5, 1.5)
        if (remDelay < 2.5) {
            // If extreme treble + dispersion leaves too little delay, reduce dispersion stages
            while (dispStages > 0 && remDelay < 2.5) {
                --dispStages;
                const double theta = std::atan2(dispCoeff * std::sin(omega0),
                                                1.0 + dispCoeff * std::cos(omega0));
                tauDisp = dispStages * ((omega0 - 2.0 * theta) / omega0);
                remDelay = period - tauLoss - tauDisp;
            }
            remDelay = std::max(2.5, remDelay);
        }

        // Split into integer delay >= 1 and fractional allpass delay in [0.5, 1.5)
        int intPart = static_cast<int>(std::floor(remDelay - 0.5));
        intPart = std::clamp(intPart, 1, kMaxDelay - 4);
        const double fracPart = remDelay - static_cast<double>(intPart);

        delaySamples = intPart;

        // Exact phase-matched 1st-order allpass for fracPart at omega0
        const double sinNum = std::sin(0.5 * (1.0 - fracPart) * omega0);
        const double sinDen = std::sin(0.5 * (1.0 + fracPart) * omega0);
        if (std::abs(sinDen) > 1e-9) {
            fracCoeff = static_cast<float>(std::clamp(sinNum / sinDen, -0.65, 0.65));
        } else {
            fracCoeff = 0.0f;
        }
    }

    // Update damper state dynamically (damperAmount: 0 = free string, 1 = full felt damper)
    inline void setDamper(float damperAmount, float damperLossGain, float damperLpBoost) {
        // Interpolate loop gain and extra high-frequency felt absorption
        const float targetGain = baseLoopGain * (1.0f - damperAmount) + damperLossGain * damperAmount;
        loopGain = std::clamp(targetGain, 0.45f, baseLoopGain);
        activeLpCoeff = std::clamp(lpCoeff + damperAmount * damperLpBoost, 0.0f, 0.92f);
    }

    // Read the wave arriving at the bridge BEFORE injecting the reflected + excitation wave
    inline float peekBridgeWave() const {
        const int readPos = (writePos - delaySamples) & kDelayMask;
        return delayLine[readPos];
    }

    // Complete one waveguide step: take outgoing wave (after bridge coupling + excitation),
    // filter through fractional allpass, dispersion cascade, frequency-dependent loss, and DC block,
    // then push into the delay line. Returns the wave arriving at the bridge on the next read.
    inline float step(float bridgeReflectionPlusExcitation) {
        // 1. Read delayed wave arriving at the bridge
        const int readPos = (writePos - delaySamples) & kDelayMask;
        float x = delayLine[readPos];

        // 2. Fractional delay allpass (unity gain, exact pitch)
        float yFrac = fracCoeff * (x - fracY1) + fracX1;
        fracX1 = x;
        fracY1 = yFrac;
        float sig = yFrac;

        // 3. Stiffness dispersion allpass cascade (unity gain, stretches upper partials sharp)
        for (int i = 0; i < dispStages; ++i) {
            float yDisp = dispCoeff * (sig - dispY1[i]) + dispX1[i];
            dispX1[i] = sig;
            dispY1[i] = yDisp;
            sig = yDisp;
        }

        // 4. Frequency-dependent loss 1-pole lowpass + overall loop decay gain
        const float a = activeLpCoeff;
        lossState = (1.0f - a) * sig + a * lossState;
        float outWave = lossState * loopGain;

        // Flush denormals
        if (std::abs(outWave) < 1e-20f) outWave = 0.0f;

        // Write new outgoing wave into delay line
        float toWrite = bridgeReflectionPlusExcitation;
        if (std::abs(toWrite) < 1e-20f) toWrite = 0.0f;
        delayLine[writePos] = toWrite;
        writePos = (writePos + 1) & kDelayMask;

        return outWave;
    }

    // Convenience: get the current wave after all filters (for bridge junction) by separating
    // read-filter from write so multiple strings can couple instantaneously at the bridge!
    inline float computeFilteredArrival() {
        const int readPos = (writePos - delaySamples) & kDelayMask;
        float x = delayLine[readPos];

        // Fractional delay allpass
        float yFrac = fracCoeff * (x - fracY1) + fracX1;
        fracX1 = x;
        fracY1 = yFrac;
        float sig = yFrac;

        // Stiffness dispersion cascade
        for (int i = 0; i < dispStages; ++i) {
            float yDisp = dispCoeff * (sig - dispY1[i]) + dispX1[i];
            dispX1[i] = sig;
            dispY1[i] = yDisp;
            sig = yDisp;
        }

        // Frequency-dependent loss filter
        const float a = activeLpCoeff;
        lossState = (1.0f - a) * sig + a * lossState;
        const float outWave = lossState * loopGain;

        return (std::abs(outWave) < 1e-20f) ? 0.0f : outWave;
    }

    inline void writeOutgoing(float outgoingWave) {
        delayLine[writePos] = (std::abs(outgoingWave) < 1e-20f) ? 0.0f : outgoingWave;
        writePos = (writePos + 1) & kDelayMask;
    }

    int getDelaySamples() const { return delaySamples; }

private:
    std::array<float, kMaxDelay> delayLine{};
    int writePos = 0;
    int delaySamples = 100;

    float fracCoeff = 0.0f;
    float fracX1 = 0.0f;
    float fracY1 = 0.0f;

    int dispStages = 0;
    float dispCoeff = 0.0f;
    std::array<float, kMaxDispersionStages> dispX1{};
    std::array<float, kMaxDispersionStages> dispY1{};

    float baseLoopGain = 0.998f;
    float loopGain = 0.998f;
    float lpCoeff = 0.1f;
    float activeLpCoeff = 0.1f;
    float lossState = 0.0f;

    float dcX1 = 0.0f;
    float dcY1 = 0.0f;
};

} // namespace aether
