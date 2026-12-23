// Plays a timed event list through the engine and records it (32-bit float stereo WAV).
// usage: play_events events.txt out.wav seconds [param=value ...]
// events: "<seconds> on <note> <velocity 0-1>" | "<seconds> off <note>" | "<seconds> pedal <0-1>"
#define _CRT_SECURE_NO_WARNINGS
#include "dsp/PianoEngine.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <emmintrin.h>
#include <string>
#include <vector>
struct Ev { double t; int type, note; float v; };
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    _mm_setcsr(_mm_getcsr() | 0x8040);
    const double sr = 48000.0;
    std::vector<Ev> ev;
    FILE* f = std::fopen(argv[1], "r"); if (!f) return 2;
    char line[200], kind[16];
    while (std::fgets(line, sizeof line, f)) {
        double t; float a = 0, b = 0;
        if (std::sscanf(line, "%lf %15s %f %f", &t, kind, &a, &b) < 3) continue;
        if (!std::strcmp(kind, "on")) ev.push_back({ t, 1, (int) a, b });
        else if (!std::strcmp(kind, "off")) ev.push_back({ t, 0, (int) a, 0 });
        else ev.push_back({ t, 2, 0, a });
    }
    std::fclose(f);
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.t < b.t; });
    auto p = aether::getFactoryPresets()[0].params;
    const char* names[] = { "hammerHardness", "inharmonicity", "unisonDetune", "stretchTuning", "lidPosition", "soundboardBody",
        "sympatheticRes", "decayScale", "dynamicRange", "mechanicalNoise", "stereoWidth", "reverbMix", "reverbSize", "outputGain" };
    for (int i = 4; i < argc; ++i) {
        const char* eq = std::strchr(argv[i], '='); if (!eq) return 2;
        const std::string key(argv[i], (size_t) (eq - argv[i])); bool ok = false;
        for (int k = 0; k < 14; ++k) if (key == names[k]) { reinterpret_cast<float*>(&p)[k] = (float) std::atof(eq + 1); ok = true; }
        if (key == "preset") { p = aether::getFactoryPresets()[(size_t) std::atoi(eq + 1)].params; ok = true; }
        if (!ok) { std::printf("unknown parameter %s\n", key.c_str()); return 2; }
    }
    static aether::PianoEngine e; e.setParams(p); e.prepare(sr);
    const size_t n = (size_t) (std::atof(argv[3]) * sr);
    std::vector<float> L(n), R(n), out(2 * n);
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        for (; k < ev.size() && ev[k].t * sr <= (double) i; ++k) {
            if (ev[k].type == 1) e.noteOn(ev[k].note, ev[k].v);
            else if (ev[k].type == 0) e.noteOff(ev[k].note);
            else e.setSustainPedal(ev[k].v);
        }
        const int b = (int) std::min<size_t>(32, n - i);
        e.processBlock(&L[i], &R[i], b); i += b;
    }
    for (size_t i = 0; i < n; ++i) { out[2 * i] = L[i]; out[2 * i + 1] = R[i]; }
    f = std::fopen(argv[2], "wb"); if (!f) return 2;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); }; auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    const uint32_t d = (uint32_t) (n * 8);
    std::fwrite("RIFF", 1, 4, f); u32(36 + d); std::fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(3); u16(2);
    u32(48000); u32(384000); u16(8); u16(32); std::fwrite("data", 1, 4, f); u32(d);
    std::fwrite(out.data(), 4, out.size(), f); std::fclose(f);
}
