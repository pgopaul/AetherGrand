#include "PluginEditor.h"

namespace {
const juce::Colour kBgDark      = juce::Colour(0xff0f1116);
const juce::Colour kPanelBg     = juce::Colour(0xff171a22);
const juce::Colour kPanelBorder = juce::Colour(0xff2a3040);
const juce::Colour kGoldAccent  = juce::Colour(0xffe2b262);
const juce::Colour kGoldGlow    = juce::Colour(0xfff5cf86);
const juce::Colour kTextPrimary = juce::Colour(0xfff0ece4);
const juce::Colour kTextMuted   = juce::Colour(0xff8e96a8);
}

AetherLookAndFeel::AetherLookAndFeel() {
    setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff1d212b));
    setColour(juce::ComboBox::textColourId, kTextPrimary);
    setColour(juce::ComboBox::outlineColourId, kPanelBorder);
    setColour(juce::ComboBox::arrowColourId, kGoldAccent);
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff181b24));
    setColour(juce::PopupMenu::textColourId, kTextPrimary);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, kGoldAccent.withAlpha(0.22f));
    setColour(juce::PopupMenu::highlightedTextColourId, kGoldGlow);
    setColour(juce::Slider::textBoxTextColourId, kGoldGlow);
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
}

void AetherLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                         float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                                         juce::Slider& /*slider*/) {
    const float radius = static_cast<float>(juce::jmin(width, height)) * 0.35f;
    const float cx = static_cast<float>(x) + static_cast<float>(width) * 0.5f;
    const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.52f;
    const float angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    // Outer recessed track arc
    juce::Path bgArc;
    bgArc.addCentredArc(cx, cy, radius + 4.5f, radius + 4.5f, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour(juce::Colour(0xff262c3a));
    g.strokePath(bgArc, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Active warm-gold arc
    if (sliderPos > 0.001f) {
        juce::Path valArc;
        valArc.addCentredArc(cx, cy, radius + 4.5f, radius + 4.5f, 0.0f, rotaryStartAngle, angle, true);
        g.setColour(kGoldAccent);
        g.strokePath(valArc, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Machined dark metal knob body with subtle top highlight
    juce::ColourGradient knobGrad(juce::Colour(0xff2c3242), cx, cy - radius,
                                  juce::Colour(0xff14171f), cx, cy + radius, false);
    g.setGradientFill(knobGrad);
    g.fillEllipse(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);

    g.setColour(juce::Colour(0xff3a4256));
    g.drawEllipse(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, 1.2f);

    // Brass indicator needle
    juce::Path pointer;
    const float pLen = radius * 0.68f;
    pointer.addRoundedRectangle(-1.4f, -radius + 3.0f, 2.8f, pLen, 1.4f);
    g.setColour(kGoldGlow);
    g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(cx, cy));
}

void AetherLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool /*isButtonDown*/,
                                     int /*buttonX*/, int /*buttonY*/, int /*buttonW*/, int /*buttonH*/,
                                     juce::ComboBox& box) {
    auto bounds = juce::Rectangle<float>(0.5f, 0.5f, static_cast<float>(width) - 1.0f, static_cast<float>(height) - 1.0f);
    g.setColour(box.findColour(juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle(bounds, 6.0f);
    g.setColour(kPanelBorder);
    g.drawRoundedRectangle(bounds, 6.0f, 1.0f);

    // Subtle gold chevron
    juce::Path arrow;
    const float ax = static_cast<float>(width) - 16.0f;
    const float ay = static_cast<float>(height) * 0.5f - 2.0f;
    arrow.startNewSubPath(ax - 4.0f, ay);
    arrow.lineTo(ax, ay + 4.5f);
    arrow.lineTo(ax + 4.0f, ay);
    g.setColour(kGoldAccent);
    g.strokePath(arrow, juce::PathStrokeType(1.6f));
}

void AetherLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                             const juce::Colour& /*backgroundColour*/,
                                             bool shouldDrawButtonAsHighlighted,
                                             bool /*shouldDrawButtonAsDown*/) {
    auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool toggled = button.getToggleState();

    g.setColour(toggled ? kGoldAccent.withAlpha(0.24f)
                        : (shouldDrawButtonAsHighlighted ? juce::Colour(0xff232836) : juce::Colour(0xff1a1e28)));
    g.fillRoundedRectangle(bounds, 6.0f);

    g.setColour(toggled ? kGoldAccent : kPanelBorder);
    g.drawRoundedRectangle(bounds, 6.0f, toggled ? 1.4f : 1.0f);
}

AetherGrandAudioProcessorEditor::AetherGrandAudioProcessorEditor(AetherGrandAudioProcessor& p)
    : AudioProcessorEditor(&p),
      processorRef(p),
      keyboardComponent(p.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel(&lookAndFeel);

    // Preset selector
    const auto& presets = aether::getFactoryPresets();
    for (int i = 0; i < static_cast<int>(presets.size()); ++i) {
        presetBox.addItem(presets[static_cast<size_t>(i)].name, i + 1);
    }
    presetBox.setSelectedId(processorRef.getCurrentProgram() + 1, juce::dontSendNotification);
    presetBox.onChange = [this]() {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0) processorRef.loadPreset(idx);
    };
    addAndMakeVisible(presetBox);

    // Sustain Pedal toggle button (interactive for mouse/computer-keyboard playing)
    sustainButton.setClickingTogglesState(true);
    sustainButton.setColour(juce::TextButton::textColourOffId, kTextMuted);
    sustainButton.setColour(juce::TextButton::textColourOnId, kGoldGlow);
    sustainButton.onClick = [this]() {
        processorRef.setUiSustainPedal(sustainButton.getToggleState());
    };
    addAndMakeVisible(sustainButton);

    // Group 1: Strings & Hammer Physics
    addKnob(stringKnobs, "hammerHardness",  "HAMMER");
    addKnob(stringKnobs, "inharmonicity",   "STIFFNESS");
    addKnob(stringKnobs, "unisonDetune",    "UNISON");
    addKnob(stringKnobs, "stretchTuning",   "STRETCH");
    addKnob(stringKnobs, "decayScale",      "SUSTAIN");

    // Group 2: Soundboard & Acoustic Mechanics
    addKnob(bodyKnobs, "lidPosition",       "LID OPEN");
    addKnob(bodyKnobs, "soundboardBody",    "SOUNDBOARD");
    addKnob(bodyKnobs, "sympatheticRes",    "SYMPATHETIC");
    addKnob(bodyKnobs, "mechanicalNoise",   "MECHANICS");
    addKnob(bodyKnobs, "dynamicRange",      "DYNAMICS");

    // Group 3: Concert Hall & Output
    addKnob(spaceKnobs, "reverbMix",        "HALL MIX");
    addKnob(spaceKnobs, "reverbSize",       "ROOM SIZE");
    addKnob(spaceKnobs, "stereoWidth",      "WIDTH");
    addKnob(spaceKnobs, "outputGain",       "MASTER");

    // On-screen clickable + computer-keyboard playable piano (C2 .. C7)
    keyboardComponent.setAvailableRange(36, 96);
    keyboardComponent.setKeyWidth(24.5f);
    keyboardComponent.setLowestVisibleKey(36);
    keyboardComponent.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xffece7dc));
    keyboardComponent.setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xff16181f));
    keyboardComponent.setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour(0xff2c303a));
    keyboardComponent.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, kGoldAccent.withAlpha(0.32f));
    keyboardComponent.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, kGoldAccent.withAlpha(0.85f));
    keyboardComponent.setColour(juce::MidiKeyboardComponent::textLabelColourId, juce::Colour(0xff777268));
    addAndMakeVisible(keyboardComponent);

    // Set size AFTER all child controls exist so resized() lays out every knob
    setSize(960, 610);

    startTimerHz(30);
}

AetherGrandAudioProcessorEditor::~AetherGrandAudioProcessorEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void AetherGrandAudioProcessorEditor::addKnob(std::vector<KnobControl>& group,
                                              const char* paramId,
                                              const char* title) {
    KnobControl kc;
    kc.slider = std::make_unique<juce::Slider>(juce::Slider::RotaryHorizontalVerticalDrag,
                                               juce::Slider::TextBoxBelow);
    kc.slider->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 64, 16);
    kc.slider->setPopupDisplayEnabled(false, false, this);
    addAndMakeVisible(*kc.slider);

    kc.label = std::make_unique<juce::Label>("", title);
    kc.label->setJustificationType(juce::Justification::centred);
    kc.label->setFont(juce::FontOptions(10.5f, juce::Font::bold));
    kc.label->setColour(juce::Label::textColourId, kTextMuted);
    addAndMakeVisible(*kc.label);

    kc.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), paramId, *kc.slider);

    group.push_back(std::move(kc));
}

void AetherGrandAudioProcessorEditor::timerCallback() {
    processorRef.getEngine().copyScopeData(scopeData);
    displayedVoices = processorRef.getEngine().getActiveVoiceCount();
    displayedPeak = processorRef.getEngine().getPeakLevel();

    const bool midiPed = processorRef.isSustainPedalDown();
    if (sustainButton.getToggleState() != midiPed) {
        sustainButton.setToggleState(midiPed, juce::dontSendNotification);
    }
    repaint(0, 0, getWidth(), 185);
}

void AetherGrandAudioProcessorEditor::paint(juce::Graphics& g) {
    // Rich dark obsidian studio background
    juce::ColourGradient bg(juce::Colour(0xff13161e), 0.0f, 0.0f,
                            juce::Colour(0xff0b0d12), 0.0f, static_cast<float>(getHeight()), false);
    g.setGradientFill(bg);
    g.fillAll();

    // --- Header Bar ---
    auto headerArea = juce::Rectangle<float>(16.0f, 12.0f, static_cast<float>(getWidth()) - 32.0f, 56.0f);
    g.setColour(kPanelBg);
    g.fillRoundedRectangle(headerArea, 10.0f);
    g.setColour(kPanelBorder);
    g.drawRoundedRectangle(headerArea, 10.0f, 1.0f);

    // Stylized vector grand piano harp emblem
    const float ex = 34.0f, ey = 25.0f;
    g.setColour(kGoldAccent);
    for (int i = 0; i < 5; ++i) {
        const float lx = ex + static_cast<float>(i) * 4.2f;
        const float lh = 26.0f - static_cast<float>(i) * 3.0f;
        g.drawLine(lx, ey + 28.0f, lx, ey + 28.0f - lh, 1.6f);
    }
    g.drawLine(ex - 2.0f, ey + 28.0f, ex + 20.0f, ey + 28.0f, 2.0f);

    // Title & subtitle
    g.setColour(kTextPrimary);
    g.setFont(juce::FontOptions(20.0f, juce::Font::bold));
    g.drawText("AETHERGRAND", 66, 17, 220, 26, juce::Justification::centredLeft);

    g.setColour(kGoldAccent.withAlpha(0.85f));
    g.setFont(juce::FontOptions(10.5f, juce::Font::plain));
    g.drawText("PHYSICAL MODELING CONCERT GRAND  •  ZERO SAMPLES", 67, 42, 310, 16, juce::Justification::centredLeft);

    // Voice counter & peak meter badge
    const float meterX = 760.0f, meterY = 23.0f;
    g.setColour(kTextMuted);
    g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    g.drawText("VOICES  " + juce::String(displayedVoices) + " / 64",
               static_cast<int>(meterX), static_cast<int>(meterY), 165, 14, juce::Justification::centredRight);

    auto meterBar = juce::Rectangle<float>(meterX + 12.0f, meterY + 19.0f, 152.0f, 8.0f);
    g.setColour(juce::Colour(0xff0d0f14));
    g.fillRoundedRectangle(meterBar, 4.0f);
    const float fillW = meterBar.getWidth() * juce::jlimit(0.0f, 1.0f, displayedPeak * 1.15f);
    if (fillW > 1.0f) {
        juce::ColourGradient mGrad(kGoldAccent, meterBar.getX(), 0.0f,
                                   juce::Colour(0xffe8744a), meterBar.getRight(), 0.0f, false);
        g.setGradientFill(mGrad);
        g.fillRoundedRectangle(meterBar.withWidth(fillW), 4.0f);
    }

    // --- Live String Vibration Oscilloscope ---
    auto scopeBox = juce::Rectangle<float>(16.0f, 80.0f, static_cast<float>(getWidth()) - 32.0f, 94.0f);
    g.setColour(juce::Colour(0xff10131a));
    g.fillRoundedRectangle(scopeBox, 10.0f);
    g.setColour(kPanelBorder);
    g.drawRoundedRectangle(scopeBox, 10.0f, 1.0f);

    // Subtle acoustic grid lines
    const float midY = scopeBox.getCentreY();
    g.setColour(juce::Colour(0xff1d222e));
    g.drawHorizontalLine(static_cast<int>(midY), scopeBox.getX() + 10.0f, scopeBox.getRight() - 10.0f);
    g.drawHorizontalLine(static_cast<int>(midY - 22.0f), scopeBox.getX() + 10.0f, scopeBox.getRight() - 10.0f);
    g.drawHorizontalLine(static_cast<int>(midY + 22.0f), scopeBox.getX() + 10.0f, scopeBox.getRight() - 10.0f);

    g.setColour(kTextMuted.withAlpha(0.55f));
    g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    g.drawText("SOUNDBOARD BRIDGE VIBRATION", static_cast<int>(scopeBox.getX()) + 14,
               static_cast<int>(scopeBox.getY()) + 7, 220, 14, juce::Justification::centredLeft);

    // Draw glowing stereo string wave
    juce::Path wave;
    const float sx0 = scopeBox.getX() + 12.0f;
    const float sw = scopeBox.getWidth() - 24.0f;
    const float sh = scopeBox.getHeight() * 0.42f;
    for (size_t i = 0; i < scopeData.size(); ++i) {
        const float px = sx0 + (static_cast<float>(i) / static_cast<float>(scopeData.size() - 1)) * sw;
        const float py = midY - juce::jlimit(-1.0f, 1.0f, scopeData[i] * 1.45f) * sh;
        if (i == 0) wave.startNewSubPath(px, py);
        else wave.lineTo(px, py);
    }
    g.setColour(kGoldAccent.withAlpha(0.20f));
    g.strokePath(wave, juce::PathStrokeType(5.0f, juce::PathStrokeType::curved));
    g.setColour(kGoldGlow);
    g.strokePath(wave, juce::PathStrokeType(1.75f, juce::PathStrokeType::curved));

    // --- 3 Physics Control Section Cards ---
    auto drawSection = [&](juce::Rectangle<float> r, const char* title) {
        g.setColour(kPanelBg);
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(kPanelBorder);
        g.drawRoundedRectangle(r, 10.0f, 1.0f);

        g.setColour(kGoldAccent);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawText(title, static_cast<int>(r.getX()) + 14, static_cast<int>(r.getY()) + 10,
                   static_cast<int>(r.getWidth()) - 28, 16, juce::Justification::centredLeft);
        g.setColour(kPanelBorder.withAlpha(0.7f));
        g.drawHorizontalLine(static_cast<int>(r.getY()) + 30, r.getX() + 12.0f, r.getRight() - 12.0f);
    };

    const float panelY = 186.0f;
    const float panelH = 292.0f;
    drawSection({ 16.0f,  panelY, 338.0f, panelH }, "STRINGS & HAMMER PHYSICS");
    drawSection({ 366.0f, panelY, 338.0f, panelH }, "SOUNDBOARD & MECHANICS");
    drawSection({ 716.0f, panelY, 228.0f, panelH }, "CONCERT HALL & OUTPUT");

    // Keyboard bezel
    g.setColour(juce::Colour(0xff090a0e));
    g.fillRoundedRectangle(14.0f, 488.0f, static_cast<float>(getWidth()) - 28.0f, 110.0f, 8.0f);
}

void AetherGrandAudioProcessorEditor::resized() {
    // Top bar controls
    presetBox.setBounds(390, 24, 210, 32);
    sustainButton.setBounds(614, 24, 130, 32);

    // Helper to lay out a 2-row grid of knobs inside a section card
    auto layoutGrid = [](std::vector<KnobControl>& knobs, int x0, int y0, int cardW, int cols) {
        const int cellW = cardW / cols;
        const int cellH = 122;
        for (size_t i = 0; i < knobs.size(); ++i) {
            const int row = static_cast<int>(i) / cols;
            const int col = static_cast<int>(i) % cols;
            // Center second row cleanly if it has fewer items than cols
            const int itemsInRow = std::min(cols, static_cast<int>(knobs.size()) - row * cols);
            const int rowOffsetX = (cardW - itemsInRow * cellW) / 2;

            const int kx = x0 + rowOffsetX + col * cellW;
            const int ky = y0 + row * cellH;
            knobs[i].label->setBounds(kx, ky + 2, cellW, 16);
            knobs[i].slider->setBounds(kx + (cellW - 84) / 2, ky + 18, 84, 92);
        }
    };

    layoutGrid(stringKnobs, 22,  224, 326, 3);
    layoutGrid(bodyKnobs,   372, 224, 326, 3);
    layoutGrid(spaceKnobs,  722, 224, 216, 2);

    // On-screen keyboard at bottom
    keyboardComponent.setBounds(18, 492, getWidth() - 36, 102);
}
