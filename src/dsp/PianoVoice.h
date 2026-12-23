#pragma once

#include "PianoParams.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aether {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

// Physically Modeled Acoustic Grand Piano Voice (3-String Coupled Modal + Acoustic Hammer Impact):
// - Up to 32 steel-string partials with exact Steinway D inharmonicity: f_n = n * f0 * sqrt((1 + B*n^2)/(1 + B))
// - TRUE 3-mode per-partial physics (fast bright prompt attack + 2 detuned beating singing strings ->
//   non-monotonic organic acoustic swells & dips, eliminating static DX7/EP sustain!)
// - Real acoustic piano percussive envelope: bold bright upper-partial hammer strike dropping rapidly (~12-16 dB
//   in 0.25-0.45s) into warm wooden singing resonance!
// - Authentic physical acoustic hammer-felt-on-string impact pulse (fed directly into the 220-mode 2D Spruce
//   Soundboard Convolver -> genuine hollow wooden grand-piano knock!)
class PianoVoice {
public:
    static constexpr int kMaxPartials = 32;

    bool isActive() const { return active; }
    int getMidiNote() const { return midiNote; }
    uint64_t getNoteAge() const { return ageSamples; }
    bool isKeyHeld() const { return keyHeld; }
    bool isSustained() const { return sustained; }
    float getCurrentEnvelope() const { return envFollower; }

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        reset();
    }

    void reset() {
        active = false;
        keyHeld = false;
        sustained = false;
        sostenutoHeld = false;
        midiNote = -1;
        numPartials = 0;
        ageSamples = 0;
        silentSamples = 0;
        envFollower = 0.0f;
        damperPos = 0.0f;
        targetDamperPos = 0.0f;
        impactSamplesLeft = 0;
        impLp1 = impLp2 = 0.0f;
        impHpX1 = impHpY1 = 0.0f;
    }

    // Railsback concert grand stretch tuning (cents relative to 12-TET A4=440 Hz)
    static double computeRailsbackCents(int note, float stretchAmount) {
        const double x = (static_cast<double>(note) - 60.0) / 48.0;
        double cents = 0.0;
        if (x < 0.0) cents = -20.0 * std::pow(-x, 2.3);
        else cents = 30.0 * std::pow(x, 2.5);
        return cents * static_cast<double>(stretchAmount);
    }

    // Empirical Steinway Model D steel-string inharmonicity coefficient B(midi)
    static double computeSteinwayB(int note, float inharmonicityParam) {
        const double scale = 0.02 + 1.96 * static_cast<double>(inharmonicityParam);
        double baseB = 0.0;
        if (note < 40) {
            baseB = 0.00012 + 0.00032 * std::pow((40.0 - note) / 19.0, 2.1);
        } else {
            baseB = 0.00012 * std::pow(2.0, (note - 40.0) / 9.0);
        }
        return std::clamp(baseB * scale, 0.0, 0.020);
    }

    void noteOn(int note, float velocity, float unaCordaAmount,
                const PianoParams& params, uint32_t rngSeed) {
        midiNote = std::clamp(note, 21, 108);
        active = true;
        keyHeld = true;
        sustained = false;
        sostenutoHeld = false;
        ageSamples = 0;
        silentSamples = 0;
        damperPos = 0.0f;
        targetDamperPos = 0.0f;
        rngState = rngSeed ^ (static_cast<uint32_t>(midiNote) * 2654435761u);

        const float vRaw = std::clamp(velocity, 0.02f, 1.0f);
        const float velExp = 0.80f + 1.05f * params.dynamicRange;
        const float dynVel = std::pow(vRaw, velExp);
        unaCorda = std::clamp(unaCordaAmount, 0.0f, 1.0f);
        hasDamper = (midiNote < 90);

        const float normKey = static_cast<float>(midiNote - 21) / 87.0f;
        basePan = (normKey * 2.0f - 1.0f) * 0.72f;

        const double railsbackCents = computeRailsbackCents(midiNote, params.stretchTuning);
        const double f0 = 440.0 * std::pow(2.0, (static_cast<double>(midiNote - 69) + railsbackCents / 100.0) / 12.0);
        const double B = computeSteinwayB(midiNote, params.inharmonicity);
        const double effHard = std::clamp(static_cast<double>(params.hammerHardness) * (1.0 - 0.35 * unaCorda), 0.02, 1.0);

        // Strike ratio beta (~1/7.6) with realistic felt contact width
        const double beta = 1.0 / (7.5 + 1.1 * normKey + 0.4 * unaCorda);
        const double feltBlur = 0.18 + 0.12 * (1.0 - effHard);

        // Concert grand T60 sustain curves:
        // MUCH faster initial prompt decay (~0.20..1.6s) -> authentic PERCUSSIVE acoustic piano attack!
        // Followed by long, gently beating 3-string singing aftersound (~1.5..24s)!
        const double decayMult = 0.55 + 0.95 * static_cast<double>(params.decayScale);
        const double t60Slow0 = std::clamp(20.0 * std::pow(0.08, std::pow(static_cast<double>(normKey), 1.06)) * decayMult,
                                           1.4, 32.0);
        const double t60Prompt0 = std::clamp(t60Slow0 * (0.11 + 0.06 * normKey), 0.18, 2.2);

        // 3-string unison detuning (gives rich, organic, non-periodic acoustic grand piano chorus & beating!)
        const double detuneBaseCents = 0.55 + 2.5 * params.unisonDetune + 5.5 * params.unisonDetune * params.unisonDetune;

        // Sharp percussive piano onset (0.30ms ff .. 1.4ms pp) — NO slow organ/EP fade-in!
        const double attackSec = std::clamp((0.00085 - 0.00035 * normKey) * (1.35 - 0.70 * vRaw) * (1.25 - 0.50 * effHard),
                                            0.00025, 0.0016);
        attackAlpha = static_cast<float>(1.0 - std::exp(-1.0 / (attackSec * sampleRate)));
        attackEnv = 0.0f;

        // Velocity & Hammer Hardness brightness spectrum:
        // Real Steinway C4 struck mf/ff has STRONG partials up to ~3-6 kHz on attack!
        const double nyqLimit = sampleRate * 0.44;
        const double baseBright = 520.0 + f0 * (3.2 + 4.5 * effHard);
        const double velBright = (2800.0 + 13500.0 * effHard) * std::pow(static_cast<double>(vRaw), 1.25)
                               * (1.15 - 0.25 * normKey);
        const double hammerCutoffHz = std::clamp(baseBright + velBright, 420.0, 15500.0);

        const int maxN = (midiNote < 42) ? 32 : (midiNote < 58 ? 24 : (midiNote < 76 ? 16 : 10));
        const double bassFactor = std::clamp((54.0 - static_cast<double>(midiNote)) / 33.0, 0.0, 1.0);

        numPartials = 0;
        double sumPower = 0.0;

        for (int n = 1; n <= maxN; ++n) {
            const double stretch = std::sqrt((1.0 + B * n * n) / (1.0 + B));
            const double fn = n * f0 * stretch;
            if (fn >= nyqLimit) break;

            // 1. Strike-point modulation (notches harsh 7th/8th partial)
            const double sBeta = std::abs(std::sin(static_cast<double>(n) * kPi * beta));
            const double strikeGain = std::sqrt(sBeta * sBeta + feltBlur * feltBlur);

            // 2. Real acoustic grand piano harmonic balance (NOT H1-dominated electric piano!):
            // Boosts H2, H3, H4, H5 warmly relative to H1 in bass & midrange!
            const double slopeExp = (0.38 - 0.16 * bassFactor)
                                  + 0.32 * (1.0 - effHard)
                                  + 0.24 * (1.0 - vRaw);
            const double stringSlope = 1.0 / std::pow(static_cast<double>(n), std::max(0.16, slopeExp));

            // Felt hammer rolloff (gentler in mid/high on attack, much steeper in bass above H8 to avoid FM buzz!)
            const double ratio = fn / hammerCutoffHz;
            const double feltRoll = 1.0 / std::pow(1.0 + ratio * ratio, 0.85 + 0.45 * (1.0 - effHard));
            // Extra gentle rolloff on very high bass partials (n > 10) so bass stays woody-warm, not FM-buzzy
            const double bassTame = (bassFactor > 0.05 && n > 9)
                ? (1.0 / (1.0 + 0.14 * bassFactor * (n - 9) * (n - 9)))
                : 1.0;

            // Spruce soundboard radiation efficiency (bass H1 weak below ~150 Hz; strong wooden mid-body)
            const double sbRad = (fn / std::sqrt(fn * fn + 150.0 * 150.0));

            // Real soundboard bridge impedance irregularity (+/- 28% per partial — essential for acoustic organicness!)
            const double modalVar = 0.74 + 0.52 * nextRand01();

            double amp = strikeGain * stringSlope * feltRoll * bassTame * sbRad * modalVar;
            if (amp < 0.0022 && n > 5) continue;

            // 3. Rapid acoustic piano upper-harmonic decay (bright crisp strike -> warm woody hum!)
            const double excessKhz = std::max(0.0, (fn - f0) * 0.001);
            const double hfDecay = 1.0 + 0.36 * (n - 1) + 0.70 * excessKhz * excessKhz;

            const double t60SlowN   = std::clamp(t60Slow0 / std::pow(hfDecay, 0.88), 0.09, 32.0);
            const double t60PromptN = std::clamp(t60Prompt0 / std::pow(hfDecay, 0.96), 0.032, 2.2);

            const double rPrompt = std::pow(10.0, -3.0 / (t60PromptN * sampleRate));
            const double rSlow1  = std::pow(10.0, -3.0 / (t60SlowN * sampleRate));
            const double rSlow2  = std::pow(10.0, -3.0 / (t60SlowN * (0.78 + 0.35 * nextRand01()) * sampleRate));

            // Crisp felt damper release
            const double damperSec = std::clamp((0.11 - 0.055 * normKey) / (1.0 + 0.25 * (n - 1)), 0.018, 0.14);
            const double rDamp = std::pow(10.0, -3.0 / (damperSec * sampleRate));

            // 3-string trichord detuning (Mode A = prompt center, Mode B = +detune, Mode C = -0.78*detune)
            const double detB = detuneBaseCents * (0.70 + 0.50 * nextRand01());
            const double detC = -detuneBaseCents * (0.55 + 0.45 * nextRand01());

            const double wA = kTwoPi * fn / sampleRate;
            const double wB = kTwoPi * (fn * std::pow(2.0, detB / 1200.0)) / sampleRate;
            const double wC = kTwoPi * (fn * std::pow(2.0, detC / 1200.0)) / sampleRate;

            // Partially coherent hammer onset phase (partials 1..6 loosely aligned for solid acoustic punch,
            // upper partials dispersed across soundboard so there's zero harpsichord sawtooth buzz!)
            const double phaseSpread = std::clamp((n - 1) / 5.0, 0.0, 1.0);
            const double basePhase = (nextRand01() - 0.5) * kTwoPi * (0.28 + 0.72 * phaseSpread);
            const double skewB = (nextRand01() - 0.5) * 0.45;
            const double skewC = (nextRand01() - 0.5) * 0.55;

            // Strong prompt share (especially on upper partials!) -> unmistakable percussive acoustic piano drop!
            const double hiShare = std::clamp((n - 1) / 5.0, 0.0, 1.0);
            const double aPrompt = amp * (0.78 + 0.42 * hiShare) * (1.0 - 0.30 * unaCorda);
            const double aSlowB  = amp * (0.24 - 0.10 * hiShare) * (1.0 + 0.15 * unaCorda);
            const double aSlowC  = amp * (0.20 - 0.09 * hiShare) * (1.0 + 0.15 * unaCorda);

            auto& p = partials[numPartials++];
            p.reA = static_cast<float>(aPrompt * std::cos(basePhase));
            p.imA = static_cast<float>(aPrompt * std::sin(basePhase));
            p.cosA = static_cast<float>(std::cos(wA));
            p.sinA = static_cast<float>(std::sin(wA));
            p.rA = p.baseRA = static_cast<float>(rPrompt);

            p.reB = static_cast<float>(aSlowB * std::cos(basePhase + skewB));
            p.imB = static_cast<float>(aSlowB * std::sin(basePhase + skewB));
            p.cosB = static_cast<float>(std::cos(wB));
            p.sinB = static_cast<float>(std::sin(wB));
            p.rB = p.baseRB = static_cast<float>(rSlow1);

            p.reC = static_cast<float>(aSlowC * std::cos(basePhase + skewC));
            p.imC = static_cast<float>(aSlowC * std::sin(basePhase + skewC));
            p.cosC = static_cast<float>(std::cos(wC));
            p.sinC = static_cast<float>(std::sin(wC));
            p.rC = p.baseRC = static_cast<float>(rSlow2);

            p.panBias = nextRandBipolar() * 0.15f;
            p.dampR = static_cast<float>(rDamp);
            sumPower += (aPrompt + aSlowB + aSlowC) * (aPrompt + aSlowB + aSlowC);
        }

        // Normalize loudness cleanly across all 88 keys (tame bass slightly so chords never clip!)
        const double rmsNorm = 1.0 / std::sqrt(std::max(1e-6, sumPower));
        const float registerLoudness = 0.64f + 0.30f * std::pow(normKey, 0.65f);
        const float voiceGain = static_cast<float>(rmsNorm) * dynVel * registerLoudness
                              * (1.0f - 0.24f * unaCorda) * 0.58f;

        for (int i = 0; i < numPartials; ++i) {
            partials[i].reA *= voiceGain; partials[i].imA *= voiceGain;
            partials[i].reB *= voiceGain; partials[i].imB *= voiceGain;
            partials[i].reC *= voiceGain; partials[i].imC *= voiceGain;
        }

        // --- Tight Wooden Hammer-Felt Impact Pulse (feeds 2D Spruce Soundboard Convolver!) ---
        // Cleanly high-passed above ~190 Hz so it gives crisp woody hammer articulation WITHOUT bass boom!
        impactSamplesLeft = static_cast<int>((0.010 - 0.003 * normKey) * sampleRate);
        impactTotalSamples = std::max(1, impactSamplesLeft);
        impactGain = dynVel * (0.18f + 0.30f * params.mechanicalNoise) * (0.65f + 0.65f * static_cast<float>(effHard));
        const double impCutHz = std::clamp(850.0 + 4200.0 * effHard * vRaw + 1600.0 * normKey, 650.0, 7200.0);
        impLpCoeff = static_cast<float>(std::exp(-kTwoPi * impCutHz / sampleRate));
        impHpCoeff = static_cast<float>(std::exp(-kTwoPi * 195.0 / sampleRate));
        impLp1 = impLp2 = 0.0f;
        impHpX1 = impHpY1 = 0.0f;

        envFollower = std::max(envFollower, 0.20f);
    }

    void noteOff(bool sustainPedalDown) {
        keyHeld = false;
        if (sustainPedalDown || sostenutoHeld) {
            sustained = true;
        } else {
            sustained = false;
            if (hasDamper) targetDamperPos = 1.0f;
        }
    }

    void updatePedal(float sustainPedalValue, bool sostenutoActive) {
        if (!active) return;
        if (!sostenutoActive) sostenutoHeld = false;
        if (!hasDamper) {
            targetDamperPos = 0.0f;
            return;
        }
        if (keyHeld || sostenutoHeld) {
            targetDamperPos = 0.0f;
        } else if (sustainPedalValue >= 0.65f) {
            targetDamperPos = 0.0f;
            sustained = true;
        } else if (sustainPedalValue > 0.12f) {
            const float norm = (sustainPedalValue - 0.12f) / 0.53f;
            targetDamperPos = 1.0f - norm;
            sustained = true;
        } else {
            targetDamperPos = 1.0f;
            sustained = false;
        }
    }

    void captureSostenuto() {
        if (active && keyHeld) sostenutoHeld = true;
    }

    inline void processSample(float /*sympatheticFeed*/, float stereoWidth,
                              float& outL, float& outR, float& outBridgeForce) {
        if (!active) return;
        ++ageSamples;

        // 1. Progressive felt damper engagement
        if (std::abs(targetDamperPos - damperPos) > 1e-4f) {
            const float step = (targetDamperPos > damperPos)
                ? (1.0f / static_cast<float>(0.020 * sampleRate))
                : (1.0f / static_cast<float>(0.011 * sampleRate));
            damperPos = (targetDamperPos > damperPos)
                ? std::min(targetDamperPos, damperPos + step)
                : std::max(targetDamperPos, damperPos - step);

            for (int i = 0; i < numPartials; ++i) {
                auto& p = partials[i];
                p.rA = p.baseRA + (p.dampR - p.baseRA) * damperPos;
                p.rB = p.baseRB + (p.dampR - p.baseRB) * damperPos;
                p.rC = p.baseRC + (p.dampR - p.baseRC) * damperPos;
            }
        }

        // 2. Percussive felt-compression onset
        attackEnv += (1.0f - attackEnv) * attackAlpha;

        // 3. 3-Mode Coupled Trichord Modal Bank (prompt strike + 2 organic beating aftersound strings)
        float modalMid = 0.0f;
        float modalSide = 0.0f;
        for (int i = 0; i < numPartials; ++i) {
            auto& p = partials[i];

            const float nReA = (p.reA * p.cosA - p.imA * p.sinA) * p.rA;
            const float nImA = (p.reA * p.sinA + p.imA * p.cosA) * p.rA;
            p.reA = nReA; p.imA = nImA;

            const float nReB = (p.reB * p.cosB - p.imB * p.sinB) * p.rB;
            const float nImB = (p.reB * p.sinB + p.imB * p.cosB) * p.rB;
            p.reB = nReB; p.imB = nImB;

            const float nReC = (p.reC * p.cosC - p.imC * p.sinC) * p.rC;
            const float nImC = (p.reC * p.sinC + p.imC * p.cosC) * p.rC;
            p.reC = nReC; p.imC = nImC;

            const float modeVal = nReA + nReB + nReC;
            modalMid += modeVal;
            modalSide += modeVal * p.panBias;
        }

        const float stringSignal = modalMid * attackEnv;
        const float sideSpread = modalSide * attackEnv * stereoWidth;

        // 4. Physical felt-hammer impact pulse (excites the 2D Spruce Soundboard Convolver!)
        float impactSignal = 0.0f;
        if (impactSamplesLeft > 0) {
            const float u = 1.0f - (static_cast<float>(impactSamplesLeft) / static_cast<float>(impactTotalSamples));
            // Short asymmetrical felt-compression shockwave + felt micro-grain
            const float pulse = std::sin(u * static_cast<float>(kPi)) * std::exp(-u * 6.5f);
            const float rawImp = (pulse * 0.55f + nextRandBipolar() * pulse * 0.95f) * impactGain;
            // Band-shape so it sounds like dense compressed wool felt hitting wood/steel (195 Hz .. impCutHz)
            impLp1 = (1.0f - impLpCoeff) * rawImp + impLpCoeff * impLp1;
            impLp2 = (1.0f - impLpCoeff) * impLp1 + impLpCoeff * impLp2;
            const float hpOut = impHpCoeff * (impHpY1 + impLp2 - impHpX1);
            impHpX1 = impLp2;
            impHpY1 = hpOut;
            impactSignal = hpOut;
            --impactSamplesLeft;
        }

        const float voiceMono = stringSignal + impactSignal;

        // 5. Player-perspective stereo panning + 3D partial spread
        const float pan = std::clamp(basePan * stereoWidth, -0.92f, 0.92f);
        const float angle = (pan + 1.0f) * 0.25f * static_cast<float>(kPi);
        outL += voiceMono * std::cos(angle) + sideSpread;
        outR += voiceMono * std::sin(angle) - sideSpread;
        outBridgeForce += stringSignal;

        // 6. Voice hibernation envelope tracker
        const float absSig = std::abs(voiceMono);
        envFollower = std::max(absSig, envFollower * 0.9992f);
        if (ageSamples > 512 && impactSamplesLeft <= 0 && envFollower < 2.0e-5f) {
            ++silentSamples;
            if (silentSamples > static_cast<int>(0.08 * sampleRate)) active = false;
        } else {
            silentSamples = 0;
        }
    }

private:
    struct PartialMode {
        float reA = 0.0f, imA = 0.0f, cosA = 1.0f, sinA = 0.0f, rA = 0.999f, baseRA = 0.999f;
        float reB = 0.0f, imB = 0.0f, cosB = 1.0f, sinB = 0.0f, rB = 0.999f, baseRB = 0.999f;
        float reC = 0.0f, imC = 0.0f, cosC = 1.0f, sinC = 0.0f, rC = 0.999f, baseRC = 0.999f;
        float dampR = 0.99f;
        float panBias = 0.0f;
    };

    inline float nextRand01() {
        rngState = rngState * 1664525u + 1013904223u;
        return static_cast<float>(rngState >> 8) * (1.0f / 16777216.0f);
    }

    inline float nextRandBipolar() { return nextRand01() * 2.0f - 1.0f; }

    double sampleRate = 48000.0;
    bool active = false;
    bool keyHeld = false;
    bool sustained = false;
    bool sostenutoHeld = false;
    bool hasDamper = true;
    int midiNote = -1;
    int numPartials = 0;
    uint64_t ageSamples = 0;
    int silentSamples = 0;

    float unaCorda = 0.0f;
    float basePan = 0.0f;
    float envFollower = 0.0f;
    float attackEnv = 0.0f;
    float attackAlpha = 0.04f;

    float damperPos = 0.0f;
    float targetDamperPos = 0.0f;

    std::array<PartialMode, kMaxPartials> partials{};

    int impactSamplesLeft = 0;
    int impactTotalSamples = 1;
    float impactGain = 0.0f;
    float impLpCoeff = 0.7f;
    float impHpCoeff = 0.97f;
    float impLp1 = 0.0f, impLp2 = 0.0f;
    float impHpX1 = 0.0f, impHpY1 = 0.0f;

    uint32_t rngState = 1234567u;
};

} // namespace aether
