#pragma once

#include <array>
#include <string>

namespace aether {

struct PianoParams {
    // Tone & Hammer Physics
    float hammerHardness   = 0.55f; // 0.0 (soft felt) .. 1.0 (bright concert/tack)
    float inharmonicity    = 0.50f; // 0.0 (pure string) .. 1.0 (stiff upright/bell)
    float unisonDetune     = 0.38f; // 0.0 (pure) .. 1.0 (wide honky-tonk)
    float stretchTuning    = 0.65f; // 0.0 (equal temperament) .. 1.0 (concert Railsback)

    // Body & Acoustic Interactions
    float lidPosition      = 0.85f; // 0.0 (closed) .. 1.0 (full open concert stick)
    float soundboardBody   = 0.58f; // 0.0 (direct) .. 1.0 (rich wooden resonance)
    float sympatheticRes   = 0.48f; // 0.0 (dry) .. 1.0 (lush sympathetic harp)
    float decayScale       = 0.55f; // 0.0 (short/damped) .. 1.0 (long concert sustain)

    // Mechanics & Expression
    float dynamicRange     = 0.65f; // 0.0 (compressed/pop) .. 1.0 (wide classical)
    float mechanicalNoise  = 0.35f; // 0.0 (silent) .. 1.0 (tactile hammer/pedal noise)

    // Space & Output
    float stereoWidth      = 0.72f; // 0.0 (mono) .. 1.0 (wide player perspective)
    float reverbMix        = 0.24f; // 0.0 (dry) .. 1.0 (wet hall)
    float reverbSize       = 0.58f; // 0.0 (small room) .. 1.0 (large concert hall)
    float outputGain       = 0.80f; // 0.0 .. 1.5
};

struct PianoPreset {
    const char* name;
    const char* subtitle;
    PianoParams params;
};

inline const std::array<PianoPreset, 7>& getFactoryPresets() {
    static const std::array<PianoPreset, 7> presets = {{
        {
            "Concert Grand D",
            "Balanced 9-foot concert grand with warm singing sustain",
            { 0.55f, 0.50f, 0.36f, 0.68f, 0.85f, 0.58f, 0.50f, 0.62f, 0.68f, 0.32f, 0.75f, 0.24f, 0.60f, 0.82f }
        },
        {
            "Intimate Studio",
            "Close-miked warm tone with rich wood resonance",
            { 0.42f, 0.45f, 0.30f, 0.60f, 0.55f, 0.70f, 0.42f, 0.52f, 0.58f, 0.42f, 0.62f, 0.14f, 0.35f, 0.85f }
        },
        {
            "Soft Felt Upright",
            "Muted felt strip between hammers and strings for cinematic intimacy",
            { 0.14f, 0.62f, 0.44f, 0.55f, 0.28f, 0.76f, 0.36f, 0.44f, 0.52f, 0.68f, 0.48f, 0.26f, 0.48f, 0.96f }
        },
        {
            "Bright Stage Grand",
            "Crisp, cutting attack tailored for pop and jazz mixes",
            { 0.80f, 0.52f, 0.32f, 0.70f, 1.00f, 0.44f, 0.38f, 0.55f, 0.45f, 0.25f, 0.82f, 0.18f, 0.50f, 0.80f }
        },
        {
            "Vintage Saloon",
            "Wide unison detuning and lively upright stiffness",
            { 0.72f, 0.78f, 0.92f, 0.40f, 0.72f, 0.62f, 0.30f, 0.42f, 0.40f, 0.55f, 0.52f, 0.16f, 0.32f, 0.82f }
        },
        {
            "Cathedral Resonance",
            "Deep sympathetic bloom and expansive hall acoustics",
            { 0.48f, 0.42f, 0.34f, 0.72f, 0.90f, 0.64f, 0.88f, 0.82f, 0.74f, 0.24f, 0.88f, 0.52f, 0.88f, 0.76f }
        },
        {
            "Chopin Recital",
            "Dark, singing grand heard from the hall, matched to a real recital recording",
            { 0.42f, 0.50f, 0.36f, 0.68f, 0.18f, 0.58f, 0.50f, 0.62f, 0.76f, 0.24f, 0.75f, 0.16f, 0.55f, 1.25f }
        }
    }};
    return presets;
}

} // namespace aether
