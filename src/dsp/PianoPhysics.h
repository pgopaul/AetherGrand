#pragma once

#include "PianoParams.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aether {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

// Engine-wide processing chunk. Everything runs in chunks of at most this many samples.
constexpr int kChunk = 64;

// Deterministic hash -> [0,1). The instrument's irregularities must be the same on every strike:
// re-randomising them per note is what makes a synth sound like a synth.
inline double hash01(uint32_t a, uint32_t b = 0) {
    uint32_t h = a * 2654435761u ^ (b + 0x9E3779B9u + (a << 6));
    h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return static_cast<double>(h) / 4294967296.0;
}
inline double hashBipolar(uint32_t a, uint32_t b = 0) { return hash01(a, b) * 2.0 - 1.0; }

// SI-unit description of one key's strings and hammer. Anchor values follow Chaigne & Askenfelt
// (JASA 1994, C2/C4/C7), extrapolated to the ends of the keyboard. Mass and force are per string.
struct KeyPhysics {
    int numStrings;
    double f0, B;
    double stringMass, length, tension, waveImpedance;
    double hammerMass, feltK, feltP, strikePos, feltHalfWidth;
    double gamma;      // bridge coupling rate of one string for unit relative board mobility (1/s)
    double lossBase;   // internal + air loss at DC (1/s)
    double lossHf;     // internal loss growth, multiplies (f/kHz)^1.5 (1/s)
};

inline double interpKey(int note, const std::array<double, 5>& y, bool logScale) {
    static constexpr std::array<double, 5> x = { 21, 36, 60, 96, 108 };
    int i = 0;
    while (i < 3 && note > x[i + 1]) ++i;
    const double u = (note - x[i]) / (x[i + 1] - x[i]);
    return logScale ? y[i] * std::pow(y[i + 1] / y[i], u) : y[i] + u * (y[i + 1] - y[i]);
}

inline double railsbackCents(int note, float amount) {
    const double x = (note - 60.0) / 48.0;
    const double c = x < 0.0 ? -20.0 * std::pow(-x, 2.3) : 30.0 * std::pow(x, 2.5);
    return c * amount;
}

inline KeyPhysics makeKeyPhysics(int note, const PianoParams& p) {
    KeyPhysics k{};
    k.numStrings = note < 32 ? 1 : (note < 45 ? 2 : 3);
    k.f0 = 440.0 * std::pow(2.0, ((note - 69) + railsbackCents(note, p.stretchTuning) / 100.0) / 12.0);

    const double b = note < 40 ? 1.0e-4 + 2.4e-4 * std::pow((40.0 - note) / 19.0, 2.0)
                               : 1.0e-4 * std::pow(2.0, (note - 40.0) / 9.3);
    k.B = std::min(0.03, b * (0.02 + 1.96 * p.inharmonicity));

    k.stringMass = interpKey(note, { 0.200, 0.035, 0.00393, 0.000467, 0.00022 }, true);
    k.length     = interpKey(note, { 2.01, 1.90, 0.62, 0.090, 0.052 }, true);
    k.tension    = 4.0 * k.length * k.f0 * k.f0 * k.stringMass;
    k.waveImpedance = k.tension / (2.0 * k.length * k.f0);

    k.hammerMass = interpKey(note, { 0.0110, 0.0049, 0.00297, 0.0017, 0.0013 }, true);
    // Felt stiffness is pinned at the compression x0 of a firm strike, so soft strikes meet soft felt; the exponent sets how much harder the
    // felt gets when struck faster, i.e. how strongly the tone brightens with velocity.
    const double x0  = interpKey(note, { 0.0012, 0.0010, 0.0006, 0.00012, 0.0001 }, true);
    const double p0  = interpKey(note, { 2.2, 2.3, 2.5, 3.0, 3.1 }, false);
    k.feltP      = interpKey(note, { 4.0, 4.4, 5.0, 4.4, 4.2 }, false);
    k.feltK      = interpKey(note, { 9.0e8, 1.5e9, 2.2e10, 6.0e13, 1.8e14 }, true)
                 * std::pow(x0, p0 - k.feltP) * std::pow(10.0, (p.hammerHardness - 0.55) * 2.2);
    k.strikePos  = note < 66 ? 0.1235 : std::max(0.052, 0.1235 - 0.0020 * (note - 66));
    k.feltHalfWidth = interpKey(note, { 0.008, 0.007, 0.004, 0.0015, 0.001 }, true);

    // Bridge/soundboard impedance in kg/s. decayScale scales every loss together.
    const double loss = std::pow(2.0, (0.60 - p.decayScale) * 2.4);
    k.gamma = 2.0 * k.f0 * k.waveImpedance / interpKey(note, { 4500, 5000, 9000, 9500, 7500 }, true) * loss;
    const double r = k.f0 / 261.6;
    k.lossBase = 0.20 * std::pow(r, r < 1.0 ? 0.35 : 0.80) * loss;
    k.lossHf   = 0.40 * std::pow(r, r < 1.0 ? 0.40 : 0.10) * loss;
    return k;
}

inline double partialFreq(const KeyPhysics& k, int n) {
    return n * k.f0 * std::sqrt((1.0 + k.B * n * n) / (1.0 + k.B));
}

// Relative bridge mobility versus frequency: one fixed irregular curve shared by all keys, so
// partials decay unevenly in the way a real board makes them.
inline double boardMobility(double hz) {
    const double x = 7.0 * std::log2(std::max(20.0, hz) / 20.0);
    const int i = static_cast<int>(x);
    double u = x - i;
    u = u * u * (3.0 - 2.0 * u);
    const double r = hashBipolar(i, 77) * (1.0 - u) + hashBipolar(i + 1, 77) * u;
    const double lowEnd = hz * hz / (hz * hz + 55.0 * 55.0);
    return lowEnd * std::pow(10.0, r * 0.15);
}

// Where a key sits along the bridge: equal-power gains onto the two soundboard inputs.
inline void bridgePosition(int note, float& a, float& b) {
    const double x = 0.5 * kPi * (0.12 + 0.76 * (note - 21) / 87.0);
    a = static_cast<float>(std::cos(x));
    b = static_cast<float>(std::sin(x));
}

} // namespace aether
