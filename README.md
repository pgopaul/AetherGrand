# AetherGrand

A physically modelled concert grand piano (VST3 and standalone app), built with JUCE. It contains no samples: every
sound is computed.

## Download and play (Windows)

You don't need to build anything. Get the ZIP from the [latest release](https://github.com/pgopaul/AetherGrand/releases/latest) and unzip it.

- **Just try it:** run `AetherGrand.exe` and click the on-screen keys, or play a MIDI keyboard.
- **In your music software (DAW):** copy the whole `AetherGrand.vst3` folder into `C:\Program Files\Common Files\VST3`, then rescan plugins.

The app is not code-signed, so Windows may show a warning the first time you run it. `READ ME FIRST.txt` in the ZIP explains this.

## How it works

1. **Hammer:** a nonlinear felt hammer is simulated striking the string, so brightness and attack follow from how hard you play.
2. **Strings:** one to three stiff strings per key are solved as one system coupled through the bridge, which gives the piano's fast early decay and slow, beating aftersound.
3. **Sympathetic strings:** all undamped strings resonate with the ones you strike.
4. **Soundboard:** a synthesised modal soundboard. All string sound passes through it; there is no direct string signal.
5. **Lid and hall:** lid filter and a feedback delay network reverb.

The model lives in `src/dsp`, which has no JUCE dependency.

## Build (Windows, Visual Studio, CMake, Ninja)

From a "x64 Native Tools" prompt:

```
git clone --recurse-submodules <this repository>
cd AetherGrand
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The results are in `build/AetherGrand_artefacts/Release`.

## Tests and tools

Each is a single C++ file; for example, `cl /O2 /EHsc /std:c++17 /I src tests\dsp_verify.cpp`.

- `tests/dsp_verify.cpp`: checks tuning, decay, dampers, presets, stability and CPU use. Give it a filename to render the demo.
- `tests/render_notes.cpp` and `tests/analyze_piano.py`: render single notes and measure their partials and decay.
- `tests/play_events.cpp`: plays a timed note list and records it to WAV.

`demo_concert_grand.wav` is a short demo rendered by the engine.

## Licence

Copyright (C) 2026 pgopaul

AetherGrand is free software: you can redistribute it and/or modify it under the terms of the
[GNU Affero General Public License, version 3](LICENSE). It is distributed without any warranty.

It is built with [JUCE](https://juce.com), used here under the AGPLv3, which includes the Steinberg VST3 SDK (MIT licence).
