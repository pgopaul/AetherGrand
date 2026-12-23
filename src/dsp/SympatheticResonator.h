#pragma once

#include "PianoPhysics.h"
#include "Simd.h"

namespace aether {

// Every undamped string that was NOT struck, driven by the bridge: 88 keys x up to 8 partials.
class SympatheticResonator {
public:
    static constexpr int kKeys = 88, kPartials = 8;

    void prepare(double sr, const PianoParams& p) {
        sampleRate = std::max(22050.0, sr);
        reconfigure(p);
        reset();
    }

    void reset() {
        re.fill(0.0f); im.fill(0.0f);
        held.fill(false); open.fill(0.0f); ringing.fill(false);
    }

    void reconfigure(const PianoParams& p) {
        for (int key = 0; key < kKeys; ++key) {
            const int note = key + 21;
            const KeyPhysics k = makeKeyPhysics(note, p);
            bridgePosition(note, gainA[key], gainB[key]);
            for (int n = 1; n <= kPartials; ++n) {
                const int j = key * kPartials + n - 1;
                const double f = partialFreq(k, n);
                if (f > std::min(6000.0, 0.45 * sampleRate)) { rotC[j] = rotS[j] = drive[j] = 0.0f; continue; }
                const double khz = f * 0.001, g = k.gamma * boardMobility(f);
                const double loss = k.lossBase + k.lossHf * khz * std::sqrt(khz) + g * k.numStrings;
                const double r = std::exp(-loss / sampleRate), w = kTwoPi * f / sampleRate;
                rotC[j] = static_cast<float>(r * std::cos(w));
                rotS[j] = static_cast<float>(r * std::sin(w));
                drive[j] = static_cast<float>(g * k.numStrings / sampleRate);
            }
            dampRate[key] = static_cast<float>((11.0 + 45.0 * std::pow(key / 87.0, 1.3)) / sampleRate);
        }
    }

    void setKeyHeld(int note, bool h) { if (note >= 21 && note <= 108) held[note - 21] = h; }

    // in: total bridge force of the struck strings. sounding[key]: that key already has its own voice.
    void process(const float* in, float* busA, float* busB, int n, float pedal, float amount,
                 const std::array<bool, 88>& sounding) {
        const float pedalOpen = std::clamp((pedal - 0.12f) / 0.53f, 0.0f, 1.0f);
        const float step = static_cast<float>(n / (0.030 * sampleRate));
        const float scale = 1.6f * amount;
        for (int key = 0; key < kKeys; ++key) {
            const float target = (held[key] || key + 21 >= 90) ? 1.0f : pedalOpen;
            open[key] += std::clamp(target - open[key], -step, step);
            const bool driven = open[key] > 0.0f && !sounding[key] && amount > 0.001f;
            if (!driven && !ringing[key]) continue;

            const float shut = 1.0f - open[key];
            const F4 dampMul(1.0f - shut * shut * std::min(0.5f, dampRate[key]));
            const F4 gain(driven ? open[key] : 0.0f);
            F4 acc[kChunk];
            float energy = 0.0f;
            for (int j = key * kPartials; j < (key + 1) * kPartials; j += 4) {
                F4 r = F4::load(&re[j]), i = F4::load(&im[j]);
                const F4 c = F4::load(&rotC[j]) * dampMul, s = F4::load(&rotS[j]) * dampMul;
                const F4 d = F4::load(&drive[j]) * gain;
                for (int t = 0; t < n; ++t) {
                    // i carries the in-phase drive, so i is the string's force on the bridge
                    const F4 b = i - d * F4(in[t]);
                    const F4 nr = r * c - b * s;
                    i = r * s + b * c;
                    r = nr;
                    acc[t] = acc[t] + i;
                }
                r.store(&re[j]); i.store(&im[j]);
                energy += (r * r + i * i).sum();
            }
            ringing[key] = energy > 1.0e-13f;
            if (!ringing[key]) for (int j = key * kPartials; j < (key + 1) * kPartials; ++j) re[j] = im[j] = 0.0f;
            const float a = gainA[key] * scale, b = gainB[key] * scale;
            for (int t = 0; t < n; ++t) {
                const float y = acc[t].sum();
                busA[t] += y * a;
                busB[t] += y * b;
            }
        }
    }

private:
    using Arr = std::array<float, kKeys * kPartials>;
    alignas(16) Arr re{}; alignas(16) Arr im{};
    alignas(16) Arr rotC{}; alignas(16) Arr rotS{}; alignas(16) Arr drive{};
    std::array<float, kKeys> gainA{}, gainB{}, dampRate{}, open{};
    std::array<bool, kKeys> held{}, ringing{};
    double sampleRate = 48000.0;
};

} // namespace aether
