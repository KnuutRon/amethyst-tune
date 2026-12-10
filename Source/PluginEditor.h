#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

class NoteEditorWindow;

namespace theme
{
    const juce::Colour bg0       { 0xff0a0711 };
    const juce::Colour bg1       { 0xff140e22 };
    const juce::Colour panel     { 0xff19122b };
    const juce::Colour panelHi   { 0xff221838 };
    const juce::Colour border    { 0xff33255a };
    const juce::Colour track     { 0xff2a1f47 };
    const juce::Colour accent    { 0xffa855f7 };
    const juce::Colour accentHi  { 0xffd8b4fe };
    const juce::Colour accentDeep{ 0xff6d28d9 };
    const juce::Colour pink      { 0xffe879f9 };
    const juce::Colour text      { 0xffece6ff };
    const juce::Colour textDim   { 0xff8f82b8 };
}

class PurpleLookAndFeel : public juce::LookAndFeel_V4
{
public:
    PurpleLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh,
                       juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&,
                               bool highlighted, bool down) override;
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
};

class Knob : public juce::Component, public juce::SettableTooltipClient
{
public:
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& title,
          bool bipolar = false);
    void resized() override;
    void setTooltip (const juce::String& text) override; // also on the knob and its value
    void paint (juce::Graphics&) override;

private:
    juce::Slider slider;
    juce::String title;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

class ChoiceBox : public juce::Component, public juce::SettableTooltipClient
{
public:
    ChoiceBox (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& title);
    void resized() override;
    void setTooltip (const juce::String& text) override { SettableTooltipClient::setTooltip (text); box.setTooltip (text); }
    void paint (juce::Graphics&) override;
    juce::ComboBox box;

private:
    juce::String title;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
};

class PitchDisplay : public juce::Component
{
public:
    void push (float detected, float corrected);
    void setScale (int key, int mask) { scaleKey = key; scaleMask = mask; }
    void paint (juce::Graphics&) override;

private:
    static constexpr int N = 220;
    std::array<float, N> det {}, cor {};
    int head = 0;
    float viewCentre = 60.0f;
    int scaleKey = 0, scaleMask = 0xFFF;
};

class AmethystTuneEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit AmethystTuneEditor (AmethystTuneProcessor&);
    ~AmethystTuneEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshPresetBox();
    void paintAutoKeyPanel (juce::Graphics&);
    void drawSection (juce::Graphics&, juce::Rectangle<int>, const juce::String& title);

    AmethystTuneProcessor& proc;
    PurpleLookAndFeel lnf;

    juce::ComboBox presetBox;
    juce::TextButton prevBtn { "<" }, nextBtn { ">" };
    juce::TextButton editNotesBtn { "EDIT NOTES" };
    juce::TextButton lowLatBtn { "LOW LATENCY" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> lowLatAttachment;
    std::unique_ptr<NoteEditorWindow> noteWindow; // after lnf: destroyed first

    ChoiceBox keyBox, scaleBox;
    PitchDisplay display;

    Knob retune, humanize, flex, protect, amount, formant, shift, mix, output;
    Knob doubler, drive, dlyMix, dlyFb, revMix, revSize;
    ChoiceBox syncBox;
    juce::TextButton autoBtn { "AUTO" }, manualBtn { "MANUAL" }, redetectBtn { "RE-DETECT" };
    juce::TextButton altBtn;           // "alt: A minor" - click to use the runner-up key
    juce::TooltipWindow tooltips { this, 600 };

    juce::Rectangle<int> headerArea, noteArea, autoKeyArea, tuneArea, fxArea;

    int lastPresetCounter = -1;
    float shownCorrected = -1.0f, shownDetected = -1.0f;
    int shownNote = -1;
    int holdFrames = 0;
    float shownProtect = 0.0f;

    // Auto key panel state (polled from the processor at 30 Hz)
    int akLocked = -1, akAlt = -1;
    int altTarget = -1;
    bool altForAuto = true;   // key the small button under the key name applies (alt in Auto, the beat's key in Manual)
    float akConfidence = 0.0f;
    bool akListening = true, akAutoMode = true, akScSignal = false, akScActive = false;
    int akPulse = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AmethystTuneEditor)
};
