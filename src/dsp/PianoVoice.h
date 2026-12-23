#pragma once

#include "PianoPhysics.h"
#include "Simd.h"
#include <complex>

namespace aether {

// One key: a felt hammer striking 1-3 stiff strings that share a bridge.
//
// The spectrum is never prescribed. A nonlinear felt hammer is integrated against the string modes,
// so brightness, attack shape, the strike-point notch and contact time all follow from hammer speed.
// For every partial the unison strings are solved as one bridge-coupled system (Weinreich 1977),
// which yields the piano's fast "prompt" decay turning into a slow, gently beating aftersound.
// Output is the force on the bridge; it only becomes sound by going through the soundboard.
class PianoVoice {
public:
    static constexpr int kMaxPartials = 100;
    static constexpr double kFeltRoughness = 0.15;
    static constexpr int kMaxModes = 304; // 3 per partial, multiple of 4

    bool isActive() const { return active; }
    int getMidiNote() const { return midiNote; }
    bool isKeyHeld() const { return keyHeld; }
    float getCurrentEnvelope() const { return level; }

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        subSteps = std::max(1, static_cast<int>(std::ceil(190000.0 / sampleRate)));
        reset();
    }

    void reset() {
        active = keyHeld = sostenutoHeld = hammerOn = false;
        midiNote = -1;
        level = damperPos = damperTarget = 0.0f;
        clearState();
    }

    void noteOn(int note, float velocity, float unaCorda, const PianoParams& params, float voicing,
                const std::array<float, kMaxPartials>& colour) {
        note = std::clamp(note, 21, 108);
        const bool restrike = active && note == midiNote;
        if (!restrike) clearState();
        midiNote = note;
        active = keyHeld = true;
        sostenutoHeld = false;
        hasDamper = note < 90;
        damperPos = damperTarget = 0.0f;
        quietChunks = 0;

        const KeyPhysics k = makeKeyPhysics(note, params);
        buildModes(k, params, std::clamp(unaCorda, 0.0f, 1.0f), colour);

        // MIDI velocity -> hammer speed, exponential like a real action (about 0.15 .. 5 m/s)
        const double vel = std::clamp(static_cast<double>(velocity), 0.01, 1.0);
        const double range = std::pow(10.0, 0.55 + 1.35 * params.dynamicRange);
        hammerVel = 5.0 * std::pow(range, vel - 1.0);
        feltNoise = kFeltRoughness * std::min(1.0, hammerVel * hammerVel / 4.4); // a gentle touch is smooth
        hammerMass = k.hammerMass;
        feltK = k.feltK * (1.0 - 0.45 * unaCorda);
        feltP = k.feltP;
        hammerPos = stringAtHammer();
        prevCompression = 0.0;
        rng = feltRng = 0x1234567u + static_cast<uint32_t>(note) * 7919u;
        hammerOn = true;
        hammerSteps = 0;
        maxHammerSteps = static_cast<int>(0.025 * sampleRate * subSteps);

        bridgePosition(note, gainA, gainB);
        outScale = static_cast<float>(k.numStrings) * voicing;

        // Longitudinal string motion ("phantom partials"): tension follows the square of the slope.
        phantomGain = note < 72 ? static_cast<float>(0.5 * 1.6e5 / (k.tension * k.tension) * 0.012) : 0.0f;
        const double fl = std::min(2400.0 / k.length, sampleRate * 0.4);
        longRes[0].set(fl, 45.0, sampleRate);
        longRes[1].set(std::min(2.03 * fl, sampleRate * 0.42), 60.0, sampleRate);
        phantomHp = static_cast<float>(std::exp(-kTwoPi * std::min(6.0 * k.f0, 1500.0) / sampleRate));

        // Key bottoming and action noise: a short dull thud, also radiated by the soundboard.
        const double norm = (note - 21) / 87.0;
        thudEnv = static_cast<float>(params.mechanicalNoise * std::pow(hammerVel, 0.8) * (1.0 - 0.45 * norm) * 1.7);
        thudDecay = static_cast<float>(std::exp(-1.0 / (0.011 * sampleRate)));
        thudAttack = 0.0f;
        thudLpCoeff = static_cast<float>(1.0 - std::exp(-kTwoPi * (260.0 + 420.0 * norm) / sampleRate));
        level = std::max(level, 0.05f);
    }

    void noteOff(bool sustainPedalDown) {
        keyHeld = false;
        if (!sustainPedalDown && !sostenutoHeld && hasDamper) damperTarget = 1.0f;
    }

    void updatePedal(float pedal, bool sostenutoActive) {
        if (!active) return;
        if (!sostenutoActive) sostenutoHeld = false;
        damperTarget = (!hasDamper || keyHeld || sostenutoHeld)
            ? 0.0f : 1.0f - std::clamp((pedal - 0.12f) / 0.53f, 0.0f, 1.0f);
    }

    void captureSostenuto() { if (active && keyHeld) sostenutoHeld = true; }

    // Adds n (<= kChunk) samples of bridge force onto the two soundboard inputs.
    void process(float* busA, float* busB, int n) {
        if (!active) return;
        updateDamper(n);

        alignas(16) float force[kChunk];
        int i = 0;
        for (; i < n && hammerOn; ++i) force[i] = hammerStep();
        if (i < n) runFree(force + i, n - i);

        float peak = 0.0f;
        for (int s = 0; s < n; ++s) {
            const float fb = force[s];
            float out = fb;
            if (phantomGain > 0.0f) {
                const float sq = fb * fb * phantomGain;
                hpY1 = phantomHp * (hpY1 + sq - hpX1); hpX1 = sq;
                hpY2 = phantomHp * (hpY2 + hpY1 - hpX2); hpX2 = hpY1;
                out += hpY2 + 0.8f * longRes[0].process(hpY2) + 0.4f * longRes[1].process(hpY2);
            }
            if (thudEnv > 1.0e-5f) {
                rng = rng * 1664525u + 1013904223u;
                const float white = static_cast<float>(static_cast<int32_t>(rng)) * (1.0f / 2147483648.0f);
                thudAttack += (1.0f - thudAttack) * 0.02f;
                thudLp1 += thudLpCoeff * (white * thudEnv * thudAttack - thudLp1);
                thudLp2 += thudLpCoeff * (thudLp1 - thudLp2);
                out += 6.0f * thudLp2;
                thudEnv *= thudDecay;
            }
            out *= outScale;
            peak = std::max(peak, std::abs(out));
            busA[s] += out * gainA;
            busB[s] += out * gainB;
        }
        level = std::max(peak, level * 0.97f);

        if (!hammerOn) {
            retireModes();
            quietChunks = level < 1.5e-5f ? quietChunks + 1 : 0;
            if (quietChunks > 30) { active = false; clearState(); }
        }
    }

private:
    struct Resonator {
        float a1 = 0, a2 = 0, g = 0, y1 = 0, y2 = 0;
        void set(double hz, double q, double sr) {
            const double w = kTwoPi * hz / sr, r = std::exp(-0.5 * w / q);
            a1 = static_cast<float>(2.0 * r * std::cos(w)); a2 = static_cast<float>(-r * r);
            g = static_cast<float>((1.0 - r * r) * std::sin(w) * 2.5);
        }
        float process(float x) { const float y = g * x + a1 * y1 + a2 * y2; y2 = y1; y1 = y; return y; }
    };

    void clearState() {
        re.fill(0.0f); im.fill(0.0f);
        numModes = 0;
        hpX1 = hpY1 = hpX2 = hpY2 = thudLp1 = thudLp2 = thudEnv = 0.0f;
        for (auto& r : longRes) r.y1 = r.y2 = 0.0f;
    }

    // Free vibration of N strings coupled through the bridge at one partial. Returns the growth
    // rates mu (relative to the partial's own frequency) and the complex weight of each eigenmode.
    static void solveUnison(int N, const double* detune, const double* hit, std::complex<double> g,
                            std::complex<double>* mu, std::complex<double>* weight) {
        using C = std::complex<double>;
        C D[3];
        for (int i = 0; i < N; ++i) D[i] = C(0.0, detune[i]);
        // dx/dt = (D - g*11^T)x. Characteristic polynomial: prod(D_i - x) - g * sum_i prod_{j!=i}(D_j - x) = 0
        auto poly = [&](C x) {
            C all = 1.0, sum = 0.0;
            for (int i = 0; i < N; ++i) {
                C pr = 1.0;
                for (int j = 0; j < N; ++j) if (j != i) pr *= D[j] - x;
                sum += pr;
                all *= D[i] - x;
            }
            return (all - g * sum) * ((N & 1) ? -1.0 : 1.0);
        };
        const double scale = std::abs(g) * N + std::abs(detune[0]) + std::abs(detune[N - 1]) + 1e-3;
        C seed = 1.0;
        for (int i = 0; i < N; ++i) { seed *= C(0.4, 0.9); mu[i] = seed * scale; }
        for (int it = 0; it < 40; ++it) {
            double move = 0.0;
            for (int i = 0; i < N; ++i) {
                C den = 1.0;
                for (int j = 0; j < N; ++j) if (j != i) den *= mu[i] - mu[j];
                const C d = poly(mu[i]) / den;
                mu[i] -= d;
                move += std::abs(d);
            }
            if (move < 1e-9 * scale) break;
        }
        for (int m = 0; m < N; ++m) {
            C sum = 0.0, sumHit = 0.0, sumSq = 0.0;
            for (int i = 0; i < N; ++i) {
                const C v = 1.0 / (D[i] - mu[m]);
                sum += v; sumHit += hit[i] * v; sumSq += v * v;
            }
            weight[m] = sum * sumHit / sumSq / static_cast<double>(N);
        }
    }

    void buildModes(const KeyPhysics& k, const PianoParams& params, double unaCorda,
                    const std::array<float, kMaxPartials>& colour) {
        const int N = k.numStrings;
        const uint32_t id = static_cast<uint32_t>(midiNote);

        // Tuner's residual error, fixed per string (cents), and slightly uneven hammer contact.
        const double d = params.unisonDetune;
        const double spread = 0.12 + 0.9 * d + 11.0 * std::pow(d, 4.0);
        double cents[3] = { 0.0, 0.0, 0.0 }, hit[3] = { 1.0, 1.0, 1.0 };
        if (N == 2) { cents[0] = -0.5 * spread; cents[1] = 0.5 * spread; }
        if (N == 3) { cents[0] = -spread * (0.55 + 0.35 * hash01(id, 1)); cents[1] = spread * 0.3 * hashBipolar(id, 2);
                      cents[2] = spread * (0.55 + 0.35 * hash01(id, 3)); }
        for (int i = 0; i < N; ++i) hit[i] = 1.0 + 0.10 * hashBipolar(id, 10 + i);
        if (N > 1) hit[N - 1] *= 1.0 - 0.92 * unaCorda; // shifted action misses one string

        const double dt = 1.0 / (sampleRate * subSteps);
        const double fMax = std::min(0.45 * sampleRate, 15000.0);
        const double damp0 = 11.0 + 45.0 * std::pow((midiNote - 21) / 87.0, 1.3);
        int m = 0;
        for (int n = 1; n <= kMaxPartials; ++n) {
            const double f = partialFreq(k, n);
            if (f > fMax) break;
            const double w = kTwoPi * f;
            const double kn = n * kPi / k.length;
            const double width = kn * k.feltHalfWidth;
            // The finite felt patch never sits on an exact node, so the notch is deep but not infinite
            const double node = std::sin(n * kPi * k.strikePos);
            const double phi = std::copysign(std::sqrt(node * node + 0.0200), node) * std::exp(-0.25 * width * width);
            const double khz = f * 0.001;
            const double internal = k.lossBase + k.lossHf * khz * std::sqrt(khz);
            const double mob = boardMobility(f);
            // Resistive plus some reactive load; the sign wanders as board modes are passed.
            const std::complex<double> g(k.gamma * mob,
                0.5 * k.gamma * mob * hashBipolar(static_cast<uint32_t>(12.0 * std::log2(f)), 5));

            std::complex<double> mu[3] = {}, c[3] = {};
            double det[3];
            for (int i = 0; i < N; ++i) det[i] = w * cents[i] * 5.7762e-4;
            solveUnison(N, det, hit, g, mu, c);
            if (N < 3) { // horizontal polarisation: weakly driven, weakly coupled
                mu[N] = { -0.10 * k.gamma * mob, w * 1.2e-4 * hashBipolar(id, 40) };
                c[N] = 0.10;
            }
            const double kick = dt * 2.0 / k.stringMass * phi;
            for (int s = 0; s < 3; ++s, ++m) {
                const std::complex<double> rate = mu[s] + std::complex<double>(-internal, w);
                const std::complex<double> zs = std::exp(rate * dt), zf = std::exp(rate / sampleRate);
                subC[m] = static_cast<float>(zs.real()); subS[m] = static_cast<float>(zs.imag());
                baseC[m] = static_cast<float>(zf.real()); baseS[m] = static_cast<float>(zf.imag());
                inRe[m] = static_cast<float>(kick * c[s].real());
                inIm[m] = static_cast<float>(kick * c[s].imag());
                contact[m] = static_cast<float>(phi / w);
                bridge[m] = static_cast<float>(k.tension * kn / w * ((n & 1) ? 1.0 : -1.0) * colour[n - 1]);
                damp[m] = static_cast<float>(damp0 * (1.0 + 0.05 * (n - 1)) / sampleRate);
            }
        }
        for (int j = m; j < kMaxModes; ++j) {
            re[j] = im[j] = subC[j] = subS[j] = baseC[j] = baseS[j] = 0.0f;
            inRe[j] = inIm[j] = contact[j] = bridge[j] = damp[j] = 0.0f;
        }
        numModes = (m + 3) & ~3;
        rotC = baseC; rotS = baseS;
    }

    double stringAtHammer() const {
        F4 y;
        for (int j = 0; j < numModes; j += 4) y = y + F4::load(&im[j]) * F4::load(&contact[j]);
        return y.sum();
    }

    // One output sample while the felt touches the strings (oversampled hammer/string integration)
    float hammerStep() {
        F4 out;
        const double dt = 1.0 / (sampleRate * subSteps);
        double ys = stringAtHammer();
        for (int o = 0; o < subSteps; ++o) {
            const double x = hammerPos - ys;
            double F = 0.0;
            if (x > 0.0) {
                const double rate = (x - prevCompression) / dt;
                F = feltK * std::pow(x, feltP) * std::clamp(1.0 + 0.12 * rate, 0.25, 1.8);
                // Wool is not smooth: fibres catching on the wire add the breathy edge of the attack
                feltRng = feltRng * 1664525u + 1013904223u;
                F *= 1.0 + feltNoise * static_cast<double>(static_cast<int32_t>(feltRng)) / 2147483648.0;
            }
            prevCompression = std::max(0.0, x);
            hammerVel -= F / hammerMass * dt;
            hammerPos += hammerVel * dt;

            const F4 f(static_cast<float>(F));
            F4 y;
            out = F4();
            for (int j = 0; j < numModes; j += 4) {
                const F4 a = F4::load(&re[j]) + f * F4::load(&inRe[j]);
                const F4 b = F4::load(&im[j]) + f * F4::load(&inIm[j]);
                const F4 c = F4::load(&subC[j]), s = F4::load(&subS[j]);
                const F4 r = a * c - b * s, i = a * s + b * c;
                r.store(&re[j]); i.store(&im[j]);
                y = y + i * F4::load(&contact[j]);
                out = out + i * F4::load(&bridge[j]);
            }
            ys = y.sum();
            ++hammerSteps;
        }
        if ((hammerVel < 0.0 && hammerPos < ys - 0.0015) || hammerSteps > maxHammerSteps) hammerOn = false;
        return out.sum();
    }

    void runFree(float* out, int n) {
        F4 acc[kChunk];
        for (int j = 0; j < numModes; j += 4) {
            F4 r = F4::load(&re[j]), i = F4::load(&im[j]);
            const F4 c = F4::load(&rotC[j]), s = F4::load(&rotS[j]), b = F4::load(&bridge[j]);
            for (int t = 0; t < n; ++t) {
                const F4 nr = r * c - i * s;
                i = r * s + i * c;
                r = nr;
                acc[t] = acc[t] + i * b;
            }
            r.store(&re[j]); i.store(&im[j]);
        }
        for (int t = 0; t < n; ++t) out[t] = acc[t].sum();
    }

    void updateDamper(int n) {
        if (damperPos == damperTarget) return;
        const float step = static_cast<float>(n / (0.030 * sampleRate));
        damperPos = damperTarget > damperPos ? std::min(damperTarget, damperPos + step)
                                             : std::max(damperTarget, damperPos - 2.0f * step);
        // Squared: felt only brushing the string (half pedal) damps far less than full contact
        const float amount = damperPos * damperPos;
        for (int j = 0; j < numModes; ++j) {
            const float g = 1.0f - amount * std::min(0.5f, damp[j]);
            rotC[j] = baseC[j] * g;
            rotS[j] = baseS[j] * g;
        }
    }

    // High partials die first: drop finished groups from the top so long notes get cheap.
    void retireModes() {
        const float floorLevel = 4.0e-7f / std::max(1e-9f, outScale);
        while (numModes > 0) {
            float mx = 0.0f;
            for (int j = numModes - 4; j < numModes; ++j)
                mx = std::max(mx, (std::abs(re[j]) + std::abs(im[j])) * std::abs(bridge[j]));
            if (mx > floorLevel) break;
            for (int j = numModes - 4; j < numModes; ++j) re[j] = im[j] = 0.0f;
            numModes -= 4;
        }
    }

    using Arr = std::array<float, kMaxModes>;
    alignas(16) Arr re{}; alignas(16) Arr im{};
    alignas(16) Arr rotC{}; alignas(16) Arr rotS{};
    alignas(16) Arr baseC{}; alignas(16) Arr baseS{};
    alignas(16) Arr subC{}; alignas(16) Arr subS{};
    alignas(16) Arr inRe{}; alignas(16) Arr inIm{};
    alignas(16) Arr contact{}; alignas(16) Arr bridge{}; alignas(16) Arr damp{};
    int numModes = 0;

    double sampleRate = 48000.0;
    int subSteps = 4;
    bool active = false, keyHeld = false, sostenutoHeld = false, hasDamper = true;
    int midiNote = -1, quietChunks = 0;
    float level = 0.0f, damperPos = 0.0f, damperTarget = 0.0f;
    float gainA = 0.7f, gainB = 0.7f, outScale = 1.0f;

    bool hammerOn = false;
    int hammerSteps = 0, maxHammerSteps = 0;
    double feltNoise = 0, hammerPos = 0, hammerVel = 0, hammerMass = 0.003, feltK = 1e9, feltP = 2.5, prevCompression = 0;

    float phantomGain = 0, phantomHp = 0, hpX1 = 0, hpY1 = 0, hpX2 = 0, hpY2 = 0;
    Resonator longRes[2];
    float thudEnv = 0, thudDecay = 0, thudAttack = 0, thudLpCoeff = 0, thudLp1 = 0, thudLp2 = 0;
    uint32_t rng = 1, feltRng = 1;
};

} // namespace aether
