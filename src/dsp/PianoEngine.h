#pragma once

#include "PianoParams.h"
#include "PianoVoice.h"
#include "SoundboardAndReverb.h"
#include "SympatheticResonator.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>

namespace aether {

// 64-voice physically modelled grand: struck strings -> bridge -> soundboard -> room.
// Zero heap allocation during audio processing; safe for real-time DAW audio threads.
class PianoEngine {
public:
    static constexpr int kMaxVoices = 64;
    static constexpr int kScopeSize = 512;

    PianoEngine()
        : voices(std::make_unique<std::array<PianoVoice, kMaxVoices>>()),
          sympathetic(std::make_unique<SympatheticResonator>()),
          soundboard(std::make_unique<SoundboardProcessor>()),
          reverb(std::make_unique<ConcertHallFDN>()) {}

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        for (auto& v : *voices) v.prepare(sampleRate);
        sympathetic->prepare(sampleRate, params);
        soundboard->prepare(sampleRate);
        computeVoicing();
        reverb->prepare(sampleRate);

        // Pedal mechanical whoosh bandpass filter
        pedalWhooshFilter.setBandpass(sampleRate, 180.0, 1.4);
        pedalWhooshFilter.reset();

        sustainPedal = 0.0f;
        sostenutoPedal = false;
        unaCordaPedal = 0.0f;
        harpParams = params;
        pedalWhooshSamples = 0;
        scopeBuffer.fill(0.0f);
        scopeWritePos.store(0, std::memory_order_relaxed);
        peakLevel.store(0.0f, std::memory_order_relaxed);
        activeVoiceCount.store(0, std::memory_order_relaxed);
    }

    void reset() {
        for (auto& v : *voices) v.reset();
        sympathetic->reset();
        soundboard->reset();
        reverb->reset();
        sustainPedal = 0.0f;
        sostenutoPedal = false;
        unaCordaPedal = 0.0f;
        pedalWhooshSamples = 0;
    }

    void setParams(const PianoParams& newParams) {
        params = newParams;
        auto moved = [](float a, float b) { return std::abs(a - b) > 0.02f; };
        if (moved(params.stretchTuning, harpParams.stretchTuning) || moved(params.inharmonicity, harpParams.inharmonicity)
            || moved(params.decayScale, harpParams.decayScale)) {
            sympathetic->reconfigure(params);
            harpParams = params;
        }
    }

    const PianoParams& getParams() const { return params; }

    void noteOn(int midiNote, float velocity) {
        if (midiNote < 21 || midiNote > 108) return;
        if (velocity <= 0.0f) {
            noteOff(midiNote);
            return;
        }

        sympathetic->setKeyHeld(midiNote, true);

        // Reuse existing voice playing the same note (natural piano string re-strike!)
        PianoVoice* chosen = nullptr;
        for (auto& v : *voices) {
            if (v.isActive() && v.getMidiNote() == midiNote) {
                chosen = &v;
                break;
            }
        }

        // Otherwise pick first inactive voice
        if (!chosen) {
            for (auto& v : *voices) {
                if (!v.isActive()) {
                    chosen = &v;
                    break;
                }
            }
        }

        // Smart voice stealing: steal quietest released/sustained voice, or quietest oldest voice
        if (!chosen) {
            float bestScore = 1e9f;
            for (auto& v : *voices) {
                float score = v.getCurrentEnvelope();
                if (v.isKeyHeld()) score += 2.0f; // Strongly prefer stealing non-held voices
                if (score < bestScore) {
                    bestScore = score;
                    chosen = &v;
                }
            }
        }

        if (chosen) {
            chosen->noteOn(midiNote, velocity, unaCordaPedal, params, voicing[midiNote - 21], colour[midiNote - 21]);
        }
    }

    void noteOff(int midiNote) {
        if (midiNote < 21 || midiNote > 108) return;
        sympathetic->setKeyHeld(midiNote, false);
        const bool pedDown = (sustainPedal >= 0.12f);
        for (auto& v : *voices) {
            if (v.isActive() && v.getMidiNote() == midiNote && v.isKeyHeld()) {
                v.noteOff(pedDown);
                v.updatePedal(sustainPedal, sostenutoPedal); // half-pedal position applies at once
            }
        }
    }

    void setSustainPedal(float value01) {
        const float clamped = std::clamp(value01, 0.0f, 1.0f);
        const float delta = std::abs(clamped - sustainPedal);
        // Trigger subtle damper-lift / damper-drop mechanical whoosh on significant pedal movement
        if (delta > 0.25f && params.mechanicalNoise > 0.01f) {
            pedalWhooshSamples = static_cast<int>(0.055 * sampleRate);
            pedalWhooshTotal = std::max(1, pedalWhooshSamples);
            pedalWhooshGain = params.mechanicalNoise * delta * 0.045f;
        }
        sustainPedal = clamped;
        for (auto& v : *voices) {
            v.updatePedal(sustainPedal, sostenutoPedal);
        }
    }

    void setSostenutoPedal(bool down) {
        if (down && !sostenutoPedal) {
            for (auto& v : *voices) v.captureSostenuto();
        }
        sostenutoPedal = down;
        if (!down) {
            for (auto& v : *voices) v.updatePedal(sustainPedal, false);
        }
    }

    void setUnaCordaPedal(float value01) {
        unaCordaPedal = std::clamp(value01, 0.0f, 1.0f);
    }

    void allNotesOff() {
        for (auto& v : *voices) {
            if (v.isActive()) v.noteOff(false);
        }
        sustainPedal = 0.0f;
        sostenutoPedal = false;
    }

    // Render a stereo block of audio (adds to or overwrites outL/outR cleanly)
    void processBlock(float* outL, float* outR, int numSamples) {
        float blockPeak = 0.0f;
        int activeCount = 0;
        for (const auto& v : *voices) {
            if (v.isActive()) ++activeCount;
        }
        activeVoiceCount.store(activeCount, std::memory_order_relaxed);

        int sWrite = scopeWritePos.load(std::memory_order_relaxed);
        std::array<bool, 88> sounding{};

        for (int done = 0; done < numSamples;) {
            const int n = std::min(numSamples - done, soundboard->samplesToBoundary());
            alignas(16) float busA[kChunk] = {}, busB[kChunk] = {}, bridge[kChunk];

            // 1. Struck strings push on the bridge
            sounding.fill(false);
            for (auto& v : *voices) {
                if (!v.isActive()) continue;
                sounding[static_cast<size_t>(v.getMidiNote() - 21)] = true;
                v.process(busA, busB, n);
            }

            // 2. The moving bridge excites every other undamped string
            for (int i = 0; i < n; ++i) bridge[i] = 0.7f * (busA[i] + busB[i]);
            sympathetic->process(bridge, busA, busB, n, sustainPedal, params.sympatheticRes, sounding);

            // 3. Damper felt lifting off / landing on the strings
            for (int i = 0; i < n && pedalWhooshSamples > 0; ++i, --pedalWhooshSamples) {
                const float u = static_cast<float>(pedalWhooshSamples) / static_cast<float>(pedalWhooshTotal);
                rngState = rngState * 1664525u + 1013904223u;
                const float wn = static_cast<float>(static_cast<int32_t>(rngState)) * (1.0f / 2147483648.0f);
                const float whoosh = pedalWhooshFilter.process(wn * std::sin(u * static_cast<float>(kPi))) * pedalWhooshGain;
                busA[i] += whoosh;
                busB[i] += whoosh;
            }

            // 4. Everything audible radiates from the soundboard: there is no direct string signal
            float* l = outL + done;
            float* r = outR + done;
            soundboard->process(busA, busB, l, r, n, params.soundboardBody, params.lidPosition);
            const float side = 0.25f + params.stereoWidth;
            for (int i = 0; i < n; ++i) {
                const float mid = 0.5f * (l[i] + r[i]), sd = 0.5f * (l[i] - r[i]) * side;
                l[i] = mid + sd;
                r[i] = mid - sd;
            }
            reverb->process(l, r, n, params.reverbMix, params.reverbSize);

            // 5. Output gain and safety limiter
            auto softLimit = [](float x) -> float {
                const float ax = std::abs(x);
                if (ax <= 0.85f) return x;
                const float shaped = 0.85f + 0.145f * std::tanh((ax - 0.85f) / 0.145f);
                return (x >= 0.0f) ? shaped : -shaped;
            };
            for (int i = 0; i < n; ++i) {
                l[i] = softLimit(l[i] * params.outputGain);
                r[i] = softLimit(r[i] * params.outputGain);
                blockPeak = std::max(blockPeak, std::max(std::abs(l[i]), std::abs(r[i])));
                if (((done + i) & 1) == 0) {
                    scopeBuffer[sWrite] = 0.5f * (l[i] + r[i]);
                    sWrite = (sWrite + 1) & (kScopeSize - 1);
                }
            }
            done += n;
        }

        scopeWritePos.store(sWrite, std::memory_order_relaxed);
        const float prevPeak = peakLevel.load(std::memory_order_relaxed);
        peakLevel.store(std::max(blockPeak, prevPeak * 0.86f), std::memory_order_relaxed);
    }

    // UI Telemetry getters (lock-free)
    int getActiveVoiceCount() const { return activeVoiceCount.load(std::memory_order_relaxed); }
    float getPeakLevel() const { return peakLevel.load(std::memory_order_relaxed); }
    float getSustainPedal() const { return sustainPedal; }
    void copyScopeData(std::array<float, kScopeSize>& dest) const {
        const int pos = scopeWritePos.load(std::memory_order_relaxed);
        for (int i = 0; i < kScopeSize; ++i) {
            dest[i] = scopeBuffer[(pos + i) & (kScopeSize - 1)];
        }
    }

    // The convolution soundboard answers one internal block late
    static constexpr int getLatencySamples() { return kChunk; }

private:
    // Regulate the instrument: even out how strongly each key happens to couple to the board, the
    // way a technician voices a piano, then apply the keyboard's overall loudness contour.
    void computeVoicing() {
        PianoParams neutral;
        for (int key = 0; key < 88; ++key) {
            const int note = key + 21;
            const KeyPhysics k = makeKeyPhysics(note, neutral);
            float a, b;
            bridgePosition(note, a, b);
            double p = 0.0, wsum = 0.0;
            auto& col = colour[static_cast<size_t>(key)];
            col.fill(1.0f);
            for (int n = 1; n <= PianoVoice::kMaxPartials; ++n) {
                const double f = partialFreq(k, n);
                if (f > std::min(12000.0, 0.45 * sampleRate)) break;
                // Soften the board's deepest peaks and holes, so no partial of any key vanishes
                const double pw = soundboard->powerAt(f, a, b), mean = SoundboardProcessor::radiation(f);
                const double c = std::clamp(std::pow(mean * mean / pw, 0.5 * 0.92), 0.2, 6.0);
                col[static_cast<size_t>(n - 1)] = static_cast<float>(c);
                if (n > 12) continue;
                const double w = std::pow(std::sin(n * kPi * k.strikePos), 2.0) * std::pow(1.0 + f / 900.0, -2.6);
                p += w * pw * c * c;
                wsum += w;
            }
            voicing[static_cast<size_t>(key)] = static_cast<float>(kOutputCalibration * interpKey(note, kKeyLoudness, true)
                                                                   / std::sqrt(p / wsum));
        }
    }

    static constexpr double kOutputCalibration = 0.008;
    static constexpr std::array<double, 5> kKeyLoudness = { 1.70, 1.55, 1.15, 0.62, 0.65 };
    std::array<float, 88> voicing{};
    std::array<std::array<float, PianoVoice::kMaxPartials>, 88> colour{};

    double sampleRate = 48000.0;
    PianoParams params;
    std::unique_ptr<std::array<PianoVoice, kMaxVoices>> voices;
    std::unique_ptr<SympatheticResonator> sympathetic;
    std::unique_ptr<SoundboardProcessor> soundboard;
    std::unique_ptr<ConcertHallFDN> reverb;

    float sustainPedal = 0.0f;
    bool sostenutoPedal = false;
    float unaCordaPedal = 0.0f;
    PianoParams harpParams;
    uint32_t rngState = 987654321u;

    Biquad pedalWhooshFilter;
    int pedalWhooshSamples = 0;
    int pedalWhooshTotal = 1;
    float pedalWhooshGain = 0.0f;

    std::array<float, kScopeSize> scopeBuffer{};
    std::atomic<int> scopeWritePos{ 0 };
    std::atomic<float> peakLevel{ 0.0f };
    std::atomic<int> activeVoiceCount{ 0 };
};

} // namespace aether
