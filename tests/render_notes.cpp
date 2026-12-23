// Renders single notes to <outdir>/n<midi>_v<vel>.wav (32-bit float stereo) for tests/analyze_piano.py
#define _CRT_SECURE_NO_WARNINGS
#include "dsp/PianoEngine.h"
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <cstdlib>
static void wav(const std::string& p, const std::vector<float>& L, const std::vector<float>& R, uint32_t sr) {
    FILE* f = std::fopen(p.c_str(), "wb"); if (!f) { std::printf("cannot write %s\n", p.c_str()); std::exit(2); }
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); }; auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    const uint32_t d = (uint32_t) L.size() * 8;
    std::fwrite("RIFF", 1, 4, f); u32(36 + d); std::fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(3); u16(2);
    u32(sr); u32(sr * 8); u16(8); u16(32); std::fwrite("data", 1, 4, f); u32(d);
    for (size_t i = 0; i < L.size(); ++i) { std::fwrite(&L[i], 4, 1, f); std::fwrite(&R[i], 4, 1, f); }
    std::fclose(f);
}
int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const double sr = 48000.0;
    const bool ref = argc > 2; // render the keys of the reference recordings instead
    const std::vector<int> notes = ref ? std::vector<int>{ 26, 29, 34, 38, 44, 48, 53, 58, 60, 63, 66, 72, 75, 81, 86, 91, 96 }
                                       : std::vector<int>{ 21, 28, 36, 48, 60, 72, 84, 96, 108 };
    const std::vector<int> vels = ref ? std::vector<int>{ 95 } : std::vector<int>{ 30, 75, 115 };
    std::atomic<size_t> next{ 0 };
    auto work = [&] {
        aether::PianoEngine e;
        auto p = aether::getFactoryPresets()[0].params;
        p.reverbMix = 0.0f;
        e.setParams(p); e.prepare(sr);
        for (size_t i; (i = next++) < notes.size() * vels.size();) {
            const int note = notes[i / vels.size()], vel = vels[i % vels.size()];
            e.reset();
            const int n = (int) (sr * 6.0);
            std::vector<float> L(n), R(n);
            e.noteOn(note, vel / 127.0f);
            bool off = false;
            for (int t = 0; t < n; t += 128) {
                if (!off && t > sr * 5.0) { e.noteOff(note); off = true; }
                e.processBlock(&L[t], &R[t], std::min(128, n - t));
            }
            wav(out + "/n" + std::to_string(note) + "_v" + std::to_string(vel) + ".wav", L, R, (uint32_t) sr);
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u); ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();
}
