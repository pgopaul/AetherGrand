#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace aether {

// Ultra-low-latency (1.3ms = physical bridge-to-rim acoustic travel time!) Uniformly Partitioned FFT Convolver
// + Physical 2D Sitka Spruce Grand Piano Soundboard & Rim/Lid Impulse Response Synthesizer.
// Synthesizes a tight, woody, stereo 85ms acoustic grand piano cabinet IR on prepare() — ZERO external WAV files!
class SoundboardConvolver {
public:
    static constexpr int kBlockSize = 64;          // 1.33 ms at 48 kHz -> zero double-attack slap!
    static constexpr int kFftSize = kBlockSize * 2; // 128
    static constexpr int kNumPartitions = 64;       // 64 * 64 = 4096 samples (~85 ms tight spruce wood body)
    static constexpr int kIrLength = kBlockSize * kNumPartitions;
    static constexpr int kNumBins = kFftSize / 2 + 1;

    using Complex = std::complex<float>;

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        synthesizeSpruceSoundboardIR();
        reset();
    }

    void reset() {
        inPos = 0;
        fdlHead = 0;
        inBufL.fill(0.0f);
        inBufR.fill(0.0f);
        overlapL.fill(0.0f);
        overlapR.fill(0.0f);
        outRingL.fill(0.0f);
        outRingR.fill(0.0f);
        for (int p = 0; p < kNumPartitions; ++p) {
            fdlL[p].fill(Complex(0.0f, 0.0f));
            fdlR[p].fill(Complex(0.0f, 0.0f));
        }
    }

    inline void processStereo(float& l, float& r, float bodyAmount) {
        const float rawL = l;
        const float rawR = r;

        inBufL[inPos] = rawL;
        inBufR[inPos] = rawR;

        const float bodyL = outRingL[inPos];
        const float bodyR = outRingR[inPos];

        ++inPos;
        if (inPos >= kBlockSize) {
            processPartitionBlock();
            inPos = 0;
        }

        // Seamless blend of direct bridge wave + 1.3ms-coupled 2D spruce soundboard & wooden rim radiation
        const float wet = 0.30f + 0.62f * std::clamp(bodyAmount, 0.0f, 1.0f);
        const float dry = 1.0f - 0.32f * wet;
        l = rawL * dry + bodyL * wet;
        r = rawR * dry + bodyR * wet;
    }

private:
    static void fftInPlace(std::array<Complex, kFftSize>& a, bool inverse) {
        int j = 0;
        for (int i = 1; i < kFftSize; ++i) {
            int bit = kFftSize >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(a[i], a[j]);
        }

        const double sign = inverse ? 1.0 : -1.0;
        for (int len = 2; len <= kFftSize; len <<= 1) {
            const double ang = sign * 2.0 * 3.14159265358979323846 / static_cast<double>(len);
            const Complex wlen(static_cast<float>(std::cos(ang)), static_cast<float>(std::sin(ang)));
            for (int i = 0; i < kFftSize; i += len) {
                Complex w(1.0f, 0.0f);
                const int half = len >> 1;
                for (int k = 0; k < half; ++k) {
                    const Complex u = a[i + k];
                    const Complex v = a[i + k + half] * w;
                    a[i + k] = u + v;
                    a[i + k + half] = u - v;
                    w *= wlen;
                }
            }
        }

        if (inverse) {
            const float invN = 1.0f / static_cast<float>(kFftSize);
            for (int i = 0; i < kFftSize; ++i) a[i] *= invN;
        }
    }

    // Mathematically synthesize a clean, tight, woody stereo 9-foot Sitka spruce soundboard + rim + lid IR
    void synthesizeSpruceSoundboardIR() {
        std::vector<float> irL(kIrLength, 0.0f);
        std::vector<float> irR(kIrLength, 0.0f);

        uint32_t rng = 0x57E1A4D1u;
        auto rand01 = [&rng]() -> double {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<double>(rng >> 8) / 16777216.0;
        };

        // 1. 200 Orthotropic 2D Sitka Spruce Plate & Rib Eigenmodes (105 Hz .. 5600 Hz)
        // Balanced spectral weighting (no muddy <150Hz boom; strong hollow spruce wood projection 250Hz..3.8kHz!)
        constexpr int kNumPlateModes = 200;
        for (int m = 0; m < kNumPlateModes; ++m) {
            const double u = (static_cast<double>(m) + 0.5 * rand01()) / static_cast<double>(kNumPlateModes);
            const double freq = 105.0 * std::pow(5600.0 / 105.0, u);
            if (freq >= sampleRate * 0.44) continue;

            // Tight wooden spruce damping (~55ms at 120Hz down to ~9ms at 4.5kHz)
            const double t60 = 0.062 * std::pow(120.0 / std::max(105.0, freq), 0.52) * (0.75 + 0.50 * rand01());
            const double decayRate = 6.9078 / std::max(0.007, t60);

            // Clean spruce soundboard radiation curve: gentle highpass below 180Hz (prevents bass boom!),
            // rich wooden midrange (280-950 Hz), crisp piano presence (1.3-3.5 kHz)
            const double hpRoll = freq / std::sqrt(freq * freq + 185.0 * 185.0);
            const double wBody = hpRoll * (0.90
                + 0.55 * std::exp(-std::pow(std::log2(freq / 320.0), 2.0) * 1.1)
                + 0.65 * std::exp(-std::pow(std::log2(freq / 1150.0), 2.0) * 0.9)
                + 0.60 * std::exp(-std::pow(std::log2(freq / 2600.0), 2.0) * 0.8));
            const double amp = (0.015 / std::sqrt(freq / 450.0 + 0.6)) * wBody * (0.65 + 0.70 * rand01());

            const double phaseL = rand01() * 6.283185307179586;
            const double phaseR = phaseL + (rand01() - 0.5) * 3.14159 * std::min(1.0, freq / 380.0);
            const double panL = 0.75 + 0.50 * rand01();
            const double panR = 0.75 + 0.50 * rand01();

            const int startSamp = std::clamp(static_cast<int>((0.0001 + 0.0028 * rand01()) * sampleRate), 1, kIrLength - 64);
            const int maxLen = std::min(kIrLength - startSamp, static_cast<int>(t60 * 1.35 * sampleRate));

            const double w = 6.283185307179586 * freq / sampleRate;
            const double r = std::exp(-decayRate / sampleRate);
            const float c = static_cast<float>(std::cos(w) * r);
            const float s = static_cast<float>(std::sin(w) * r);

            float reL = static_cast<float>(amp * panL * std::cos(phaseL));
            float imL = static_cast<float>(amp * panL * std::sin(phaseL));
            float reR = static_cast<float>(amp * panR * std::cos(phaseR));
            float imR = static_cast<float>(amp * panR * std::sin(phaseR));

            for (int n = 0; n < maxLen; ++n) {
                irL[startSamp + n] += reL;
                irR[startSamp + n] += reR;
                const float nReL = reL * c - imL * s;
                const float nImL = reL * s + imL * c;
                reL = nReL; imL = nImL;
                const float nReR = reR * c - imR * s;
                const float nImR = reR * s + imR * c;
                reR = nReR; imR = nImR;
            }
        }

        // 2. Curved Maple Rim & Angled Open-Lid Early Acoustic Reflections (0.4ms .. 19ms)
        constexpr int kNumEarlyTaps = 24;
        for (int t = 0; t < kNumEarlyTaps; ++t) {
            const double ms = 0.4 + 18.5 * std::pow(static_cast<double>(t) / kNumEarlyTaps, 1.35) + rand01() * 0.45;
            const int idxL = std::clamp(static_cast<int>(ms * 0.001 * sampleRate), 2, kIrLength - 8);
            const int idxR = std::clamp(static_cast<int>((ms + (rand01() - 0.5) * 0.7) * 0.001 * sampleRate), 2, kIrLength - 8);
            const float signL = (rand01() > 0.5) ? 1.0f : -1.0f;
            const float signR = (rand01() > 0.5) ? 1.0f : -1.0f;
            const float tapAmp = static_cast<float>(0.085 * std::exp(-ms / 9.5) * (0.6 + 0.8 * rand01()));
            irL[idxL - 1] += signL * tapAmp * 0.25f;
            irL[idxL]     += signL * tapAmp * 0.50f;
            irL[idxL + 1] += signL * tapAmp * 0.25f;
            irR[idxR - 1] += signR * tapAmp * 0.25f;
            irR[idxR]     += signR * tapAmp * 0.50f;
            irR[idxR + 1] += signR * tapAmp * 0.25f;
        }

        // 3. Soft woody diffuse cabinet air tail (1.5ms .. 55ms, band-limited 200..3000 Hz)
        float lpL = 0.0f, lpR = 0.0f;
        float hpX1L = 0.0f, hpY1L = 0.0f, hpX1R = 0.0f, hpY1R = 0.0f;
        const float woodLp = static_cast<float>(std::exp(-6.283185307179586 * 2800.0 / sampleRate));
        const int tailEnd = std::min(kIrLength, static_cast<int>(0.058 * sampleRate));
        for (int n = static_cast<int>(0.0015 * sampleRate); n < tailEnd; ++n) {
            const float tSec = static_cast<float>(n) / static_cast<float>(sampleRate);
            const float env = std::exp(-tSec / 0.018f) * (1.0f - std::exp(-tSec / 0.002f));
            const float nL = static_cast<float>(rand01() * 2.0 - 1.0) * env * 0.028f;
            const float nR = static_cast<float>(rand01() * 2.0 - 1.0) * env * 0.028f;
            lpL = (1.0f - woodLp) * nL + woodLp * lpL;
            lpR = (1.0f - woodLp) * nR + woodLp * lpR;
            const float hL = 0.975f * (hpY1L + lpL - hpX1L); hpX1L = lpL; hpY1L = hL;
            const float hR = 0.975f * (hpY1R + lpR - hpX1R); hpX1R = lpR; hpY1R = hR;
            irL[n] += hL;
            irR[n] += hR;
        }

        // 4. Clean 1-pole highpass on final IR (~100 Hz) + RMS normalization -> ZERO bass boom!
        float fHpXL = 0.0f, fHpYL = 0.0f, fHpXR = 0.0f, fHpYR = 0.0f;
        const float hpA = static_cast<float>(std::exp(-6.283185307179586 * 95.0 / sampleRate));
        double energy = 0.0;
        for (int n = 0; n < kIrLength; ++n) {
            const float yL = hpA * (fHpYL + irL[n] - fHpXL); fHpXL = irL[n]; fHpYL = yL; irL[n] = yL;
            const float yR = hpA * (fHpYR + irR[n] - fHpXR); fHpXR = irR[n]; fHpYR = yR; irR[n] = yR;
            energy += 0.5 * (irL[n] * irL[n] + irR[n] * irR[n]);
        }
        const float norm = static_cast<float>(0.68 / std::sqrt(std::max(1e-9, energy)));
        for (int n = 0; n < kIrLength; ++n) {
            irL[n] *= norm;
            irR[n] *= norm;
        }

        // 5. Pre-transform all IR partitions into frequency domain
        std::array<Complex, kFftSize> tmp{};
        for (int p = 0; p < kNumPartitions; ++p) {
            tmp.fill(Complex(0.0f, 0.0f));
            for (int i = 0; i < kBlockSize; ++i) tmp[i] = Complex(irL[p * kBlockSize + i], 0.0f);
            fftInPlace(tmp, false);
            for (int k = 0; k < kNumBins; ++k) irSpecL[p][k] = tmp[k];

            tmp.fill(Complex(0.0f, 0.0f));
            for (int i = 0; i < kBlockSize; ++i) tmp[i] = Complex(irR[p * kBlockSize + i], 0.0f);
            fftInPlace(tmp, false);
            for (int k = 0; k < kNumBins; ++k) irSpecR[p][k] = tmp[k];
        }
    }

    void processPartitionBlock() {
        fftBuf.fill(Complex(0.0f, 0.0f));
        for (int i = 0; i < kBlockSize; ++i) fftBuf[i] = Complex(inBufL[i], 0.0f);
        fftInPlace(fftBuf, false);
        for (int k = 0; k < kNumBins; ++k) fdlL[fdlHead][k] = fftBuf[k];

        fftBuf.fill(Complex(0.0f, 0.0f));
        for (int i = 0; i < kBlockSize; ++i) fftBuf[i] = Complex(inBufR[i], 0.0f);
        fftInPlace(fftBuf, false);
        for (int k = 0; k < kNumBins; ++k) fdlR[fdlHead][k] = fftBuf[k];

        accBuf.fill(Complex(0.0f, 0.0f));
        for (int p = 0; p < kNumPartitions; ++p) {
            const int idx = (fdlHead - p + kNumPartitions) & (kNumPartitions - 1);
            const auto& X = fdlL[idx];
            const auto& H = irSpecL[p];
            for (int k = 0; k < kNumBins; ++k) accBuf[k] += X[k] * H[k];
        }
        for (int k = 1; k < kBlockSize; ++k) accBuf[kFftSize - k] = std::conj(accBuf[k]);
        fftInPlace(accBuf, true);
        for (int i = 0; i < kBlockSize; ++i) {
            outRingL[i] = accBuf[i].real() + overlapL[i];
            overlapL[i] = accBuf[i + kBlockSize].real();
        }

        accBuf.fill(Complex(0.0f, 0.0f));
        for (int p = 0; p < kNumPartitions; ++p) {
            const int idx = (fdlHead - p + kNumPartitions) & (kNumPartitions - 1);
            const auto& X = fdlR[idx];
            const auto& H = irSpecR[p];
            for (int k = 0; k < kNumBins; ++k) accBuf[k] += X[k] * H[k];
        }
        for (int k = 1; k < kBlockSize; ++k) accBuf[kFftSize - k] = std::conj(accBuf[k]);
        fftInPlace(accBuf, true);
        for (int i = 0; i < kBlockSize; ++i) {
            outRingR[i] = accBuf[i].real() + overlapR[i];
            overlapR[i] = accBuf[i + kBlockSize].real();
        }

        fdlHead = (fdlHead + 1) & (kNumPartitions - 1);
    }

    double sampleRate = 48000.0;
    int inPos = 0;
    int fdlHead = 0;

    std::array<float, kBlockSize> inBufL{};
    std::array<float, kBlockSize> inBufR{};
    std::array<float, kBlockSize> overlapL{};
    std::array<float, kBlockSize> overlapR{};
    std::array<float, kBlockSize> outRingL{};
    std::array<float, kBlockSize> outRingR{};

    std::array<std::array<Complex, kNumBins>, kNumPartitions> irSpecL{};
    std::array<std::array<Complex, kNumBins>, kNumPartitions> irSpecR{};
    std::array<std::array<Complex, kNumBins>, kNumPartitions> fdlL{};
    std::array<std::array<Complex, kNumBins>, kNumPartitions> fdlR{};

    std::array<Complex, kFftSize> fftBuf{};
    std::array<Complex, kFftSize> accBuf{};
};

} // namespace aether
