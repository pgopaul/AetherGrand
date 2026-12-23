#pragma once

#include "PianoParams.h"
#include "PianoVoice.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace aether {

// Modal Sympathetic Resonance Harp (36 tuned 2-pole resonant modes across C2..B4):
// Zero delay-line twang — pure harmonic acoustic bloom when sustain pedal is pressed or keys are silently held!
class SympatheticResonator {
public:
    static constexpr int kStartNote = 36;  // C2
    static constexpr int kNumStrings = 36; // C2..B4

    void prepare(double sr, float stretchTuning) {
        sampleRate = std::max(22050.0, sr);
        reconfigure(stretchTuning);
        reset();
    }

    void reset() {
        for (auto& m : modes) {
            m.y1 = m.y2 = 0.0f;
        }
        damperState.fill(1.0f);
        keyHeldFlags.fill(false);
        hpX1 = hpY1 = 0.0f;
    }

    void reconfigure(float stretchTuning) {
        for (int i = 0; i < kNumStrings; ++i) {
            const int note = kStartNote + i;
            const double cents = PianoVoice::computeRailsbackCents(note, stretchTuning);
            const double freq = 440.0 * std::pow(2.0, (static_cast<double>(note - 69) + cents / 100.0) / 12.0);
            const double w = kTwoPi * freq / sampleRate;
            const float norm = static_cast<float>(i) / static_cast<float>(kNumStrings - 1);

            // Free-ringing T60 ~ 5.5s (bass) .. 2.5s (mid)
            const double t60Free = 5.5 - 3.0 * norm;
            const double rFree = std::pow(10.0, -3.0 / (t60Free * sampleRate));
            const double rDamp = std::pow(10.0, -3.0 / (0.09 * sampleRate));

            modes[i].cosW = static_cast<float>(std::cos(w));
            modes[i].sinW = static_cast<float>(std::sin(w));
            modes[i].rFree = static_cast<float>(rFree);
            modes[i].rDamp = static_cast<float>(rDamp);
            modes[i].rCur = modes[i].rDamp;
            modes[i].normGain = static_cast<float>((1.0 - rFree) * std::sin(w));
        }
    }

    void setKeyHeld(int midiNote, bool held) {
        const int idx = midiNote - kStartNote;
        if (idx >= 0 && idx < kNumStrings) keyHeldFlags[idx] = held;
    }

    inline void processSample(float bridgeInput, float sustainPedal, float amount,
                              float& outL, float& outR) {
        if (amount <= 0.001f) return;

        // Clean high-pass so sub-bass doesn't muddy the sympathetic harp
        const float hp = 0.992f * (bridgeInput - hpX1 + hpY1);
        hpX1 = bridgeInput;
        hpY1 = hp;
        const float drive = hp * 0.28f;

        const float smoothRate = 1.0f / static_cast<float>(0.035 * sampleRate);
        float sumL = 0.0f;
        float sumR = 0.0f;

        for (int i = 0; i < kNumStrings; ++i) {
            float targetDamper = 1.0f;
            if (keyHeldFlags[i]) {
                targetDamper = 0.0f;
            } else if (sustainPedal > 0.10f) {
                targetDamper = 1.0f - std::clamp((sustainPedal - 0.10f) / 0.60f, 0.0f, 1.0f);
            }

            if (std::abs(targetDamper - damperState[i]) > 1e-3f) {
                damperState[i] += (targetDamper > damperState[i]) ? smoothRate : -smoothRate;
                damperState[i] = std::clamp(damperState[i], 0.0f, 1.0f);
                modes[i].rCur = modes[i].rFree + (modes[i].rDamp - modes[i].rFree) * damperState[i];
            }

            auto& m = modes[i];
            const float openFactor = 1.0f - damperState[i];
            const float y = drive * openFactor * m.normGain
                          + (2.0f * m.rCur * m.cosW) * m.y1
                          - (m.rCur * m.rCur) * m.y2;
            m.y2 = m.y1;
            m.y1 = (std::abs(y) < 1e-22f) ? 0.0f : y;

            const float pan = static_cast<float>(i) / static_cast<float>(kNumStrings - 1);
            sumL += m.y1 * (1.0f - 0.55f * pan);
            sumR += m.y1 * (0.45f + 0.55f * pan);
        }

        const float gain = amount * 0.24f;
        outL += sumL * gain;
        outR += sumR * gain;
    }

private:
    struct SympMode {
        float cosW = 1.0f, sinW = 0.0f;
        float rFree = 0.9998f, rDamp = 0.998f, rCur = 0.998f;
        float normGain = 0.0002f;
        float y1 = 0.0f, y2 = 0.0f;
    };

    double sampleRate = 48000.0;
    std::array<SympMode, kNumStrings> modes{};
    std::array<float, kNumStrings> damperState{};
    std::array<bool, kNumStrings> keyHeldFlags{};
    float hpX1 = 0.0f, hpY1 = 0.0f;
};

} // namespace aether
