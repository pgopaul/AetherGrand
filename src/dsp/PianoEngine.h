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

// Complete 64-voice physically modeled Acoustic Grand Piano Engine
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
        sympathetic->prepare(sampleRate, params.stretchTuning);
        soundboard->prepare(sampleRate);
        reverb->prepare(sampleRate);

        // Pedal mechanical whoosh bandpass filter
        pedalWhooshFilter.setBandpass(sampleRate, 180.0, 1.4);
        pedalWhooshFilter.reset();

        sustainPedal = 0.0f;
        sostenutoPedal = false;
        unaCordaPedal = 0.0f;
        lastStretchForHarp = params.stretchTuning;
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
        if (std::abs(params.stretchTuning - lastStretchForHarp) > 0.02f) {
            sympathetic->reconfigure(params.stretchTuning);
            lastStretchForHarp = params.stretchTuning;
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
            ++noteCounter;
            chosen->noteOn(midiNote, velocity, unaCordaPedal, params, noteCounter * 747796405u + 2891336453u);
        }
    }

    void noteOff(int midiNote) {
        if (midiNote < 21 || midiNote > 108) return;
        sympathetic->setKeyHeld(midiNote, false);
        const bool pedDown = (sustainPedal >= 0.15f);
        for (auto& v : *voices) {
            if (v.isActive() && v.getMidiNote() == midiNote && v.isKeyHeld()) {
                v.noteOff(pedDown);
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

        for (int n = 0; n < numSamples; ++n) {
            float mixL = 0.0f;
            float mixR = 0.0f;
            float bridgeSum = 0.0f;

            // Feed small fraction of previous sample's bridge force back into held/open voices
            const float voiceSympFeed = prevBridgeSum * params.sympatheticRes * 0.12f;

            for (auto& v : *voices) {
                if (v.isActive()) {
                    v.processSample(voiceSympFeed, params.stereoWidth, mixL, mixR, bridgeSum);
                }
            }
            prevBridgeSum = std::clamp(bridgeSum, -4.0f, 4.0f);

            // Dedicated 36-string sympathetic resonance harp (rings out when pedal is down or keys silently held)
            sympathetic->processSample(prevBridgeSum, sustainPedal, params.sympatheticRes, mixL, mixR);

            // Mechanical damper pedal felt whoosh
            if (pedalWhooshSamples > 0) {
                const float u = static_cast<float>(pedalWhooshSamples) / static_cast<float>(pedalWhooshTotal);
                const float env = std::sin(u * static_cast<float>(kPi));
                rngState = rngState * 1664525u + 1013904223u;
                const float wn = static_cast<float>(static_cast<int32_t>(rngState)) * (1.0f / 2147483648.0f);
                const float whoosh = pedalWhooshFilter.process(wn * env) * pedalWhooshGain;
                mixL += whoosh;
                mixR += whoosh;
                --pedalWhooshSamples;
            }

            // Spruce soundboard modal body + lid radiation
            soundboard->processStereo(mixL, mixR, params.soundboardBody, params.lidPosition);

            // Built-in Concert Hall FDN Reverb
            reverb->processStereo(mixL, mixR, params.reverbMix, params.reverbSize);

            // Output gain + gentle analog soft-clipping safety limiter (prevents harsh digital clipping on huge chords)
            float finalL = mixL * params.outputGain * 0.78f;
            float finalR = mixR * params.outputGain * 0.78f;

            auto softLimit = [](float x) -> float {
                const float ax = std::abs(x);
                if (ax <= 0.85f) return x;
                const float excess = ax - 0.85f;
                const float shaped = 0.85f + 0.145f * std::tanh(excess / 0.145f);
                return (x >= 0.0f) ? shaped : -shaped;
            };

            finalL = softLimit(finalL);
            finalR = softLimit(finalR);

            outL[n] = finalL;
            outR[n] = finalR;

            const float absMax = std::max(std::abs(finalL), std::abs(finalR));
            if (absMax > blockPeak) blockPeak = absMax;

            // Subsample oscilloscope ring buffer (every 2nd sample -> ~21 ms window at 48 kHz)
            if ((n & 1) == 0) {
                scopeBuffer[sWrite] = 0.5f * (finalL + finalR);
                sWrite = (sWrite + 1) & (kScopeSize - 1);
            }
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

private:
    double sampleRate = 48000.0;
    PianoParams params;
    std::unique_ptr<std::array<PianoVoice, kMaxVoices>> voices;
    std::unique_ptr<SympatheticResonator> sympathetic;
    std::unique_ptr<SoundboardProcessor> soundboard;
    std::unique_ptr<ConcertHallFDN> reverb;

    float sustainPedal = 0.0f;
    bool sostenutoPedal = false;
    float unaCordaPedal = 0.0f;
    float prevBridgeSum = 0.0f;
    float lastStretchForHarp = 0.65f;
    uint32_t noteCounter = 1;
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
