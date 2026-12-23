#pragma once

#include "PianoPhysics.h"
#include "Simd.h"
#include <complex>
#include <vector>

namespace aether {

// Synthesised soundboard: ~400 plate modes from 46 Hz up, with the damping of real spruce (roughly
// 0.8 s in the bass, tens of ms in the treble). Two bridge inputs (bass end / treble end) radiate to
// two listening positions through the same modes with different mode-shape values.
// Run as a uniformly partitioned FFT convolution; latency is one 64-sample block.
class SoundboardConvolver {
public:
    static constexpr int kBlock = kChunk;
    static constexpr int kFft = kBlock * 2;
    static constexpr int kBins = kBlock + 4;    // 65 used, padded to a multiple of 4
    static constexpr double kSeconds = 0.6;

    void prepare(double sr) {
        sampleRate = std::max(22050.0, sr);
        for (int i = 0; i < kBlock; ++i)
            twiddle[i] = std::polar(1.0f, static_cast<float>(-kTwoPi * i / kFft));
        buildModes();
        buildImpulseResponses();
        reset();
    }

    void reset() {
        pos = head = 0;
        for (auto& c : inBuf) c.fill(0.0f);
        for (auto& c : prevIn) c.fill(0.0f);
        for (auto& c : outBuf) c.fill(0.0f);
        for (auto& s : hist) std::fill(s.begin(), s.end(), F4());
    }

    // Samples until the next internal block boundary; process() must not be asked for more.
    int samplesToBoundary() const { return kBlock - pos; }

    void process(const float* a, const float* b, float* l, float* r, int n) {
        for (int i = 0; i < n; ++i) {
            inBuf[0][pos + i] = a[i]; inBuf[1][pos + i] = b[i];
            l[i] = outBuf[0][pos + i]; r[i] = outBuf[1][pos + i];
        }
        pos += n;
        if (pos >= kBlock) { runBlock(); pos = 0; }
    }

    // |H|^2 averaged over both outputs for a source feeding the inputs with gains ga, gb
    double powerAt(double hz, double ga, double gb) const {
        const double w = kTwoPi * hz;
        std::complex<double> h[2] = {};
        for (const auto& m : modes) {
            const std::complex<double> den(m.alpha * m.alpha + m.w * m.w - w * w, 2.0 * m.alpha * w);
            const std::complex<double> base = m.w / den * std::polar(1.0, -w * m.delay);
            for (int o = 0; o < 2; ++o) h[o] += base * (ga * m.amp[0][o] + gb * m.amp[1][o]);
        }
        return 0.5 * (std::norm(h[0]) + std::norm(h[1]));
    }

    // Average radiated response (bridge force -> pressure) the mode amplitudes are built to follow
    static double radiation(double f) {
        const double hp = f * f / (f * f + 74.0 * 74.0);
        return hp / std::pow(1.0 + std::pow(f / 5000.0, 2.0), 0.6);
    }

private:
    using Cf = std::complex<float>;
    struct Mode { double w, alpha, delay, amp[2][2]; };

    void buildModes() {
        modes.clear();
        uint32_t i = 0;
        double f = 46.0;
        while (f < std::min(13000.0, 0.45 * sampleRate)) {
            ++i;
            const double density = 0.050 * f / (f + 45.0);             // modes per Hz
            const double t60 = std::min(0.85, 0.72 * std::pow(100.0 / f, 0.72));
            Mode m{};
            m.alpha = 6.9078 / t60;
            m.w = kTwoPi * f;
            m.delay = 0.0011 * hash01(i, 3);
            const double a = radiation(f) * std::sqrt(8.0 * m.alpha / density) * 0.5;
            const double corr = std::exp(-f / 450.0);                  // mics agree only at low frequency
            const double side = std::min(1.0, f / 350.0);
            for (int in = 0; in < 2; ++in) {
                const double s0 = shape(i, 20 + in * 8), s1 = shape(i, 21 + in * 8);
                const double near = 1.0, far = 1.0 - 0.38 * side;
                m.amp[in][0] = a * s0 * (in == 0 ? near : far);
                m.amp[in][1] = a * (corr * s0 + std::sqrt(1.0 - corr * corr) * s1) * (in == 0 ? far : near);
            }
            modes.push_back(m);
            f += (0.55 + 0.9 * hash01(i, 9)) / density;
        }
    }

    // Mode shape value: random sign, magnitude kept away from zero so no key falls into a hole
    static double shape(uint32_t i, uint32_t salt) {
        const double u = hashBipolar(i, salt);
        return (u < 0.0 ? -1.0 : 1.0) * (0.55 + 0.80 * std::abs(u));
    }

    void buildImpulseResponses() {
        const int len = static_cast<int>(kSeconds * sampleRate);
        parts = (len + kBlock - 1) / kBlock;
        std::vector<double> ir[2][2];
        for (auto& x : ir) for (auto& y : x) y.assign(static_cast<size_t>(parts) * kBlock, 0.0);
        for (const auto& m : modes) {
            const double t0 = m.delay * sampleRate;
            const int start = static_cast<int>(std::ceil(t0));
            const std::complex<double> rot = std::exp(std::complex<double>(-m.alpha, m.w) / sampleRate);
            std::complex<double> z = std::exp(std::complex<double>(-m.alpha, m.w) * ((start - t0) / sampleRate));
            const int stop = std::min(parts * kBlock, start + static_cast<int>(1.5 * 6.9078 / m.alpha * sampleRate));
            for (int n = start; n < stop; ++n, z *= rot)
                for (int i = 0; i < 2; ++i) for (int o = 0; o < 2; ++o) ir[i][o][n] += m.amp[i][o] * z.imag();
        }
        const int total = parts * kBlock, fade = total / 4;
        for (auto& x : ir) for (auto& y : x) for (int n = 0; n < fade; ++n) {
            const double u = static_cast<double>(n) / fade;
            y[total - 1 - n] *= u * u * (3.0 - 2.0 * u);
        }

        const size_t groups = static_cast<size_t>(parts) * (kBins / 4) * 2;
        for (auto& h : hist) h.assign(groups, F4());
        std::array<Cf, kFft> buf;
        for (int i = 0; i < 2; ++i) for (int o = 0; o < 2; ++o) {
            irSpec[i][o].assign(groups, F4());
            for (int p = 0; p < parts; ++p) {
                buf.fill(Cf());
                for (int n = 0; n < kBlock; ++n)
                    buf[n] = static_cast<float>(ir[i][o][static_cast<size_t>(p) * kBlock + n] / sampleRate);
                fft(buf, false);
                storeSpec(buf, &irSpec[i][o][static_cast<size_t>(p) * (kBins / 4) * 2]);
            }
        }
    }

    // Layout per partition: [re x4][im x4] repeated kBins/4 times
    static void storeSpec(const std::array<Cf, kFft>& b, F4* dst) {
        alignas(16) float re[4], im[4];
        for (int g = 0; g < kBins / 4; ++g) {
            for (int k = 0; k < 4; ++k) {
                const int bin = g * 4 + k;
                re[k] = bin <= kBlock ? b[bin].real() : 0.0f;
                im[k] = bin <= kBlock ? b[bin].imag() : 0.0f;
            }
            dst[2 * g] = F4::load(re); dst[2 * g + 1] = F4::load(im);
        }
    }

    void fft(std::array<Cf, kFft>& a, bool inverse) const {
        for (int i = 1, j = 0; i < kFft; ++i) {
            int bit = kFft >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(a[i], a[j]);
        }
        for (int len = 2; len <= kFft; len <<= 1) {
            const int half = len / 2, stride = kFft / len;
            for (int i = 0; i < kFft; i += len)
                for (int k = 0; k < half; ++k) {
                    const Cf t = twiddle[k * stride];
                    const float wr = t.real(), wi = inverse ? -t.imag() : t.imag();
                    const Cf x = a[i + k + half];
                    const Cf v(x.real() * wr - x.imag() * wi, x.real() * wi + x.imag() * wr);
                    a[i + k + half] = a[i + k] - v;
                    a[i + k] += v;
                }
        }
    }

    void runBlock() {
        constexpr int G = kBins / 4;
        std::array<Cf, kFft> buf;
        for (int i = 0; i < 2; ++i) { // overlap-save: previous block followed by the current one
            for (int n = 0; n < kBlock; ++n) { buf[n] = prevIn[i][n]; buf[n + kBlock] = inBuf[i][n]; }
            prevIn[i] = inBuf[i];
            fft(buf, false);
            storeSpec(buf, &hist[i][static_cast<size_t>(head) * G * 2]);
        }
        F4 acc[2][G * 2];
        for (int p = 0; p < parts; ++p) {
            int h = head - p; if (h < 0) h += parts;
            for (int i = 0; i < 2; ++i) {
                const F4* x = &hist[i][static_cast<size_t>(h) * G * 2];
                const F4* hl = &irSpec[i][0][static_cast<size_t>(p) * G * 2];
                const F4* hr = &irSpec[i][1][static_cast<size_t>(p) * G * 2];
                for (int g = 0; g < G * 2; g += 2) {
                    acc[0][g]     = acc[0][g]     + x[g] * hl[g] - x[g + 1] * hl[g + 1];
                    acc[0][g + 1] = acc[0][g + 1] + x[g] * hl[g + 1] + x[g + 1] * hl[g];
                    acc[1][g]     = acc[1][g]     + x[g] * hr[g] - x[g + 1] * hr[g + 1];
                    acc[1][g + 1] = acc[1][g + 1] + x[g] * hr[g + 1] + x[g + 1] * hr[g];
                }
            }
        }
        head = head + 1 == parts ? 0 : head + 1;
        for (int o = 0; o < 2; ++o) {
            alignas(16) float re[4], im[4];
            for (int g = 0; g < G; ++g) {
                acc[o][2 * g].store(re); acc[o][2 * g + 1].store(im);
                for (int k = 0; k < 4 && g * 4 + k <= kBlock; ++k) buf[g * 4 + k] = Cf(re[k], im[k]);
            }
            for (int k = 1; k < kBlock; ++k) buf[kFft - k] = std::conj(buf[k]);
            fft(buf, true);
            for (int n = 0; n < kBlock; ++n) outBuf[o][n] = buf[n + kBlock].real() * (1.0f / kFft);
        }
    }

    double sampleRate = 48000.0;
    std::vector<Mode> modes;
    int parts = 0, pos = 0, head = 0;
    std::array<Cf, kBlock> twiddle{};
    std::array<float, kBlock> inBuf[2]{}, prevIn[2]{}, outBuf[2]{};
    std::vector<F4> irSpec[2][2], hist[2];
};

} // namespace aether
