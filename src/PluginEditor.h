#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include <array>
#include <memory>
#include <vector>

class AetherLookAndFeel : public juce::LookAndFeel_V4 {
public:
    AetherLookAndFeel();

    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                          float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                          juce::Slider& slider) override;

    void drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                      int buttonX, int buttonY, int buttonW, int buttonH,
                      juce::ComboBox& box) override;

    void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;
};

class AetherGrandAudioProcessorEditor : public juce::AudioProcessorEditor,
                                        private juce::Timer {
public:
    explicit AetherGrandAudioProcessorEditor(AetherGrandAudioProcessor&);
    ~AetherGrandAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    struct KnobControl {
        std::unique_ptr<juce::Slider> slider;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void addKnob(std::vector<KnobControl>& group, const char* paramId, const char* title);

    AetherGrandAudioProcessor& processorRef;
    AetherLookAndFeel lookAndFeel;

    juce::ComboBox presetBox;
    juce::TextButton sustainButton{ "SUSTAIN PEDAL" };
    juce::MidiKeyboardComponent keyboardComponent;

    std::vector<KnobControl> stringKnobs;
    std::vector<KnobControl> bodyKnobs;
    std::vector<KnobControl> spaceKnobs;

    std::array<float, aether::PianoEngine::kScopeSize> scopeData{};
    int displayedVoices = 0;
    float displayedPeak = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AetherGrandAudioProcessorEditor)
};
