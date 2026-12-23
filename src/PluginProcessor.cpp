#include "PluginProcessor.h"
#include "PluginEditor.h"

AetherGrandAudioProcessor::AetherGrandAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "AetherGrandState", createParameterLayout())
{
    pHammerHardness  = apvts.getRawParameterValue("hammerHardness");
    pInharmonicity   = apvts.getRawParameterValue("inharmonicity");
    pUnisonDetune    = apvts.getRawParameterValue("unisonDetune");
    pStretchTuning   = apvts.getRawParameterValue("stretchTuning");
    pLidPosition     = apvts.getRawParameterValue("lidPosition");
    pSoundboardBody  = apvts.getRawParameterValue("soundboardBody");
    pSympatheticRes  = apvts.getRawParameterValue("sympatheticRes");
    pDecayScale      = apvts.getRawParameterValue("decayScale");
    pDynamicRange    = apvts.getRawParameterValue("dynamicRange");
    pMechanicalNoise = apvts.getRawParameterValue("mechanicalNoise");
    pStereoWidth     = apvts.getRawParameterValue("stereoWidth");
    pReverbMix       = apvts.getRawParameterValue("reverbMix");
    pReverbSize      = apvts.getRawParameterValue("reverbSize");
    pOutputGain      = apvts.getRawParameterValue("outputGain");

    loadPreset(0);
}

juce::AudioProcessorValueTreeState::ParameterLayout AetherGrandAudioProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    const auto& def = aether::getFactoryPresets()[0].params;

    auto pctFmt = [](float v, int) { return juce::String(static_cast<int>(std::round(v * 100.0f))) + "%"; };

    auto addPct = [&](const char* id, const char* name, float defVal) {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ id, 1 }, name,
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), defVal,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt)));
    };

    addPct("hammerHardness",  "Hammer Hardness",   def.hammerHardness);
    addPct("inharmonicity",   "String Stiffness",  def.inharmonicity);
    addPct("unisonDetune",    "Unison Detune",     def.unisonDetune);
    addPct("stretchTuning",   "Stretch Tuning",    def.stretchTuning);
    addPct("lidPosition",     "Lid Position",      def.lidPosition);
    addPct("soundboardBody",  "Soundboard Body",   def.soundboardBody);
    addPct("sympatheticRes",  "Sympathetic Harp",  def.sympatheticRes);
    addPct("decayScale",      "Sustain Decay",     def.decayScale);
    addPct("dynamicRange",    "Dynamic Range",     def.dynamicRange);
    addPct("mechanicalNoise", "Mechanical Noise",  def.mechanicalNoise);
    addPct("stereoWidth",     "Stereo Width",      def.stereoWidth);
    addPct("reverbMix",       "Hall Reverb",       def.reverbMix);
    addPct("reverbSize",      "Hall Size",         def.reverbSize);

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "outputGain", 1 }, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.005f), def.outputGain,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(
            [](float v, int) {
                if (v < 0.001f) return juce::String("-inf dB");
                return juce::String(20.0f * std::log10(v), 1) + " dB";
            })));

    return { params.begin(), params.end() };
}

void AetherGrandAudioProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    syncParamsToEngine();
    engine.prepare(sampleRate);
    setLatencySamples(aether::PianoEngine::getLatencySamples());
    keyboardState.reset();
}

void AetherGrandAudioProcessor::releaseResources() {
    engine.reset();
}

bool AetherGrandAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto outSet = layouts.getMainOutputChannelSet();
    return (outSet == juce::AudioChannelSet::stereo() || outSet == juce::AudioChannelSet::mono());
}

void AetherGrandAudioProcessor::syncParamsToEngine() {
    aether::PianoParams p;
    p.hammerHardness  = pHammerHardness->load(std::memory_order_relaxed);
    p.inharmonicity   = pInharmonicity->load(std::memory_order_relaxed);
    p.unisonDetune    = pUnisonDetune->load(std::memory_order_relaxed);
    p.stretchTuning   = pStretchTuning->load(std::memory_order_relaxed);
    p.lidPosition     = pLidPosition->load(std::memory_order_relaxed);
    p.soundboardBody  = pSoundboardBody->load(std::memory_order_relaxed);
    p.sympatheticRes  = pSympatheticRes->load(std::memory_order_relaxed);
    p.decayScale      = pDecayScale->load(std::memory_order_relaxed);
    p.dynamicRange    = pDynamicRange->load(std::memory_order_relaxed);
    p.mechanicalNoise = pMechanicalNoise->load(std::memory_order_relaxed);
    p.stereoWidth     = pStereoWidth->load(std::memory_order_relaxed);
    p.reverbMix       = pReverbMix->load(std::memory_order_relaxed);
    p.reverbSize      = pReverbSize->load(std::memory_order_relaxed);
    p.outputGain      = pOutputGain->load(std::memory_order_relaxed);
    engine.setParams(p);
}

void AetherGrandAudioProcessor::handleMidiMessage(const juce::MidiMessage& msg) {
    if (msg.isNoteOn()) {
        engine.noteOn(msg.getNoteNumber(), msg.getFloatVelocity());
    } else if (msg.isNoteOff()) {
        engine.noteOff(msg.getNoteNumber());
    } else if (msg.isController()) {
        const int cc = msg.getControllerNumber();
        const float val01 = static_cast<float>(msg.getControllerValue()) / 127.0f;
        if (cc == 64) {
            uiSustainOverride.store(-1, std::memory_order_relaxed);
            engine.setSustainPedal(val01); // Supports full continuous half-pedaling!
        } else if (cc == 66) {
            engine.setSostenutoPedal(msg.getControllerValue() >= 64);
        } else if (cc == 67) {
            engine.setUnaCordaPedal(val01);
        } else if (cc == 120 || cc == 123) {
            engine.allNotesOff();
        }
    } else if (msg.isAllNotesOff() || msg.isAllSoundOff()) {
        engine.allNotesOff();
    }
}

void AetherGrandAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                             juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numOutChannels = buffer.getNumChannels();
    buffer.clear();
    if (numSamples <= 0 || numOutChannels <= 0) return;

    syncParamsToEngine();

    // Merge on-screen virtual keyboard MIDI events into incoming MIDI buffer
    keyboardState.processNextMidiBuffer(midiMessages, 0, numSamples, true);

    // Apply UI Sustain Pedal button toggle if triggered
    const int uiPed = uiSustainOverride.exchange(-1, std::memory_order_relaxed);
    if (uiPed == 0) engine.setSustainPedal(0.0f);
    else if (uiPed == 1) engine.setSustainPedal(1.0f);

    float* chL = buffer.getWritePointer(0);
    float* chR = (numOutChannels > 1) ? buffer.getWritePointer(1) : nullptr;

    // Temporary mono-safe right buffer if host uses mono bus
    std::array<float, 512> tempR{};

    // Sample-accurate MIDI event rendering loop
    int samplePos = 0;
    for (const auto metadata : midiMessages) {
        const int eventPos = juce::jlimit(0, numSamples, metadata.samplePosition);
        while (samplePos < eventPos) {
            const int chunk = std::min(eventPos - samplePos, 512);
            if (chR) {
                engine.processBlock(chL + samplePos, chR + samplePos, chunk);
            } else {
                engine.processBlock(chL + samplePos, tempR.data(), chunk);
                for (int i = 0; i < chunk; ++i) chL[samplePos + i] = 0.5f * (chL[samplePos + i] + tempR[i]);
            }
            samplePos += chunk;
        }
        handleMidiMessage(metadata.getMessage());
    }

    while (samplePos < numSamples) {
        const int chunk = std::min(numSamples - samplePos, 512);
        if (chR) {
            engine.processBlock(chL + samplePos, chR + samplePos, chunk);
        } else {
            engine.processBlock(chL + samplePos, tempR.data(), chunk);
            for (int i = 0; i < chunk; ++i) chL[samplePos + i] = 0.5f * (chL[samplePos + i] + tempR[i]);
        }
        samplePos += chunk;
    }
}

void AetherGrandAudioProcessor::setUiSustainPedal(bool down) {
    uiSustainOverride.store(down ? 1 : 0, std::memory_order_relaxed);
}

int AetherGrandAudioProcessor::getNumPrograms() {
    return static_cast<int>(aether::getFactoryPresets().size());
}

int AetherGrandAudioProcessor::getCurrentProgram() {
    return currentProgramIndex;
}

void AetherGrandAudioProcessor::setCurrentProgram(int index) {
    loadPreset(index);
}

const juce::String AetherGrandAudioProcessor::getProgramName(int index) {
    const auto& presets = aether::getFactoryPresets();
    if (index >= 0 && index < static_cast<int>(presets.size())) {
        return presets[static_cast<size_t>(index)].name;
    }
    return "Default";
}

void AetherGrandAudioProcessor::loadPreset(int index) {
    const auto& presets = aether::getFactoryPresets();
    if (index < 0 || index >= static_cast<int>(presets.size())) return;
    currentProgramIndex = index;
    const auto& p = presets[static_cast<size_t>(index)].params;

    auto setParam = [this](const char* id, float val) {
        if (auto* param = apvts.getParameter(id)) {
            param->setValueNotifyingHost(param->convertTo0to1(val));
        }
    };

    setParam("hammerHardness",  p.hammerHardness);
    setParam("inharmonicity",   p.inharmonicity);
    setParam("unisonDetune",    p.unisonDetune);
    setParam("stretchTuning",   p.stretchTuning);
    setParam("lidPosition",     p.lidPosition);
    setParam("soundboardBody",  p.soundboardBody);
    setParam("sympatheticRes",  p.sympatheticRes);
    setParam("decayScale",      p.decayScale);
    setParam("dynamicRange",    p.dynamicRange);
    setParam("mechanicalNoise", p.mechanicalNoise);
    setParam("stereoWidth",     p.stereoWidth);
    setParam("reverbMix",       p.reverbMix);
    setParam("reverbSize",      p.reverbSize);
    setParam("outputGain",      p.outputGain);
}

void AetherGrandAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts.copyState();
    state.setProperty("presetIndex", currentProgramIndex, nullptr);
    if (auto xml = state.createXml()) {
        copyXmlToBinary(*xml, destData);
    }
}

void AetherGrandAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (auto xml = getXmlFromBinary(data, sizeInBytes)) {
        if (xml->hasTagName(apvts.state.getType())) {
            auto tree = juce::ValueTree::fromXml(*xml);
            currentProgramIndex = static_cast<int>(tree.getProperty("presetIndex", 0));
            apvts.replaceState(tree);
        }
    }
}

juce::AudioProcessorEditor* AetherGrandAudioProcessor::createEditor() {
    return new AetherGrandAudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new AetherGrandAudioProcessor();
}
