#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "dsp/PianoEngine.h"

class AetherGrandAudioProcessor : public juce::AudioProcessor {
public:
    AetherGrandAudioProcessor();
    ~AetherGrandAudioProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "AetherGrand"; }

    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    juce::MidiKeyboardState& getKeyboardState() { return keyboardState; }
    aether::PianoEngine& getEngine() { return engine; }

    void loadPreset(int index);
    void setUiSustainPedal(bool down);
    bool isSustainPedalDown() const { return engine.getSustainPedal() >= 0.5f; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    void syncParamsToEngine();
    void handleMidiMessage(const juce::MidiMessage& msg);

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;
    aether::PianoEngine engine;

    int currentProgramIndex = 0;
    std::atomic<int> uiSustainOverride{ -1 }; // -1 = MIDI controls, 0 = off, 1 = on

    // Cached atomic parameter pointers for lock-free audio-thread reading
    std::atomic<float>* pHammerHardness  = nullptr;
    std::atomic<float>* pInharmonicity   = nullptr;
    std::atomic<float>* pUnisonDetune    = nullptr;
    std::atomic<float>* pStretchTuning   = nullptr;
    std::atomic<float>* pLidPosition     = nullptr;
    std::atomic<float>* pSoundboardBody  = nullptr;
    std::atomic<float>* pSympatheticRes  = nullptr;
    std::atomic<float>* pDecayScale      = nullptr;
    std::atomic<float>* pDynamicRange    = nullptr;
    std::atomic<float>* pMechanicalNoise = nullptr;
    std::atomic<float>* pStereoWidth     = nullptr;
    std::atomic<float>* pReverbMix       = nullptr;
    std::atomic<float>* pReverbSize      = nullptr;
    std::atomic<float>* pOutputGain      = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AetherGrandAudioProcessor)
};
