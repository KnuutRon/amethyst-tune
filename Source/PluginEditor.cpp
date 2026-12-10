#include "PluginEditor.h"
#include "NoteEditorView.h"
#include "Presets.h"
#include "Scales.h"

using namespace juce;

//==============================================================================
// LookAndFeel
//==============================================================================
PurpleLookAndFeel::PurpleLookAndFeel()
{
    setColour (ResizableWindow::backgroundColourId, theme::bg0);
    setColour (Slider::textBoxTextColourId, theme::text);
    setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour (Slider::textBoxBackgroundColourId, Colours::transparentBlack);
    setColour (Slider::textBoxHighlightColourId, theme::accentDeep);
    setColour (ComboBox::textColourId, theme::text);
    setColour (ComboBox::arrowColourId, theme::accentHi);
    setColour (ComboBox::backgroundColourId, theme::panelHi);
    setColour (ComboBox::outlineColourId, theme::border);
    setColour (PopupMenu::backgroundColourId, theme::bg1);
    setColour (PopupMenu::textColourId, theme::text);
    setColour (PopupMenu::highlightedBackgroundColourId, theme::accentDeep);
    setColour (PopupMenu::highlightedTextColourId, Colours::white);
    setColour (TextButton::textColourOffId, theme::accentHi);
    setColour (TextButton::textColourOnId, Colours::white);
    setColour (Label::textColourId, theme::text);
    setColour (TextEditor::backgroundColourId, theme::bg1);
    setColour (TextEditor::textColourId, theme::text);
    setColour (TextEditor::highlightColourId, theme::accentDeep);
    setColour (CaretComponent::caretColourId, theme::accentHi);
}

void PurpleLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos,
                                          float startAngle, float endAngle, Slider& slider)
{
    const auto bounds = Rectangle<int> (x, y, w, h).toFloat().reduced (4.0f);
    const float radius = jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 4.0f;
    const float cx = bounds.getCentreX(), cy = bounds.getCentreY();
    const float angle = startAngle + pos * (endAngle - startAngle);
    const bool bipolar = (bool) slider.getProperties().getWithDefault ("bipolar", false);
    // Bipolar knobs draw their arc from the zero point (e.g. 0 dB on a -24..+12 range)
    const float zeroPos = (float) jlimit (0.0, 1.0, slider.valueToProportionOfLength (0.0));
    const float fromAngle = bipolar ? startAngle + zeroPos * (endAngle - startAngle) : startAngle;

    // Track
    Path trackArc;
    trackArc.addCentredArc (cx, cy, radius, radius, 0.0f, startAngle, endAngle, true);
    g.setColour (theme::track);
    g.strokePath (trackArc, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));

    // Value arc with glow
    if (std::abs (angle - fromAngle) > 0.001f)
    {
        Path valueArc;
        valueArc.addCentredArc (cx, cy, radius, radius, 0.0f, jmin (fromAngle, angle), jmax (fromAngle, angle), true);
        g.setColour (theme::accent.withAlpha (0.18f));
        g.strokePath (valueArc, PathStrokeType (11.0f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (theme::accent.withAlpha (0.35f));
        g.strokePath (valueArc, PathStrokeType (7.0f, PathStrokeType::curved, PathStrokeType::rounded));
        ColourGradient grad (theme::accentDeep, cx - radius, cy + radius, theme::pink, cx + radius, cy - radius, false);
        g.setGradientFill (grad);
        g.strokePath (valueArc, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));
    }

    // Knob body
    const float kr = radius * 0.70f;
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillEllipse (cx - kr, cy - kr + 3.0f, kr * 2.0f, kr * 2.0f);
    ColourGradient body (Colour (0xff2c2147), cx, cy - kr, Colour (0xff120c1e), cx, cy + kr, false);
    g.setGradientFill (body);
    g.fillEllipse (cx - kr, cy - kr, kr * 2.0f, kr * 2.0f);
    g.setColour (theme::border);
    g.drawEllipse (cx - kr, cy - kr, kr * 2.0f, kr * 2.0f, 1.2f);

    // Pointer
    Path pointer;
    pointer.addRoundedRectangle (-1.75f, -kr + 4.0f, 3.5f, kr * 0.45f, 1.75f);
    pointer.applyTransform (AffineTransform::rotation (angle).translated (cx, cy));
    g.setColour (theme::accentHi);
    g.fillPath (pointer);
}

void PurpleLookAndFeel::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& box)
{
    const auto r = Rectangle<int> (0, 0, w, h).toFloat().reduced (0.5f);
    ColourGradient grad (theme::panelHi, 0, 0, theme::bg1, 0, (float) h, false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (box.hasKeyboardFocus (true) || box.isMouseOver (true) ? theme::accent : theme::border);
    g.drawRoundedRectangle (r, 6.0f, 1.2f);

    Path arrow;
    const float ax = (float) w - 18.0f, ay = (float) h * 0.5f;
    arrow.startNewSubPath (ax - 5.0f, ay - 2.5f);
    arrow.lineTo (ax, ay + 2.5f);
    arrow.lineTo (ax + 5.0f, ay - 2.5f);
    g.setColour (theme::accentHi);
    g.strokePath (arrow, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
}

Font PurpleLookAndFeel::getComboBoxFont (ComboBox&)
{
    return Font (FontOptions (14.5f, Font::bold));
}

void PurpleLookAndFeel::positionComboBoxText (ComboBox& box, Label& label)
{
    label.setBounds (10, 1, box.getWidth() - 34, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

Font PurpleLookAndFeel::getTextButtonFont (TextButton&, int buttonHeight)
{
    return Font (FontOptions (jmin (13.5f, (float) buttonHeight * 0.52f), Font::bold));
}

void PurpleLookAndFeel::drawButtonBackground (Graphics& g, Button& b, const Colour&, bool hi, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (down ? theme::accentDeep
                      : b.getToggleState() ? theme::accentDeep.withAlpha (0.75f)
                                           : (hi ? theme::panelHi.brighter (0.15f) : theme::panelHi));
    g.fillRoundedRectangle (r, 6.0f);

    // Optional progress fill (property "progress" 0..1)
    const float progress = (float) (double) b.getProperties().getWithDefault ("progress", 0.0);
    if (progress > 0.0f)
    {
        ColourGradient grad (theme::accentDeep, r.getX(), 0, theme::pink, r.getRight(), 0, false);
        g.setGradientFill (grad);
        g.setOpacity (0.55f);
        g.fillRoundedRectangle (r.withWidth (jmax (12.0f, r.getWidth() * jmin (1.0f, progress))), 6.0f);
        g.setOpacity (1.0f);
    }

    g.setColour (hi || b.getToggleState() ? theme::accent : theme::border);
    g.drawRoundedRectangle (r, 6.0f, b.getToggleState() ? 1.8f : 1.2f);
}

void PurpleLookAndFeel::drawPopupMenuBackground (Graphics& g, int w, int h)
{
    g.fillAll (theme::bg1);
    g.setColour (theme::border);
    g.drawRect (0, 0, w, h, 1);
}

Label* PurpleLookAndFeel::createSliderTextBox (Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setColour (Label::textColourId, theme::textDim);
    l->setColour (Label::backgroundColourId, Colours::transparentBlack);
    l->setColour (Label::outlineColourId, Colours::transparentBlack);
    l->setFont (Font (FontOptions (12.5f)));
    return l;
}

//==============================================================================
// Knob / ChoiceBox
//==============================================================================
Knob::Knob (AudioProcessorValueTreeState& apvts, const String& paramId, const String& t, bool bipolar)
    : title (t)
{
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 90, 18);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.2f, MathConstants<float>::pi * 2.8f, true);
    slider.getProperties().set ("bipolar", bipolar);
    addAndMakeVisible (slider);
    attachment = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (apvts, paramId, slider);
}

void Knob::setTooltip (const String& text)
{
    SettableTooltipClient::setTooltip (text);   // the name above the knob
    slider.setTooltip (text);                   // the knob itself
    for (auto* c : slider.getChildren())        // the value under it
        if (auto* t = dynamic_cast<SettableTooltipClient*> (c))
            t->setTooltip (text);
}

void Knob::resized()
{
    slider.setBounds (getLocalBounds().withTrimmedTop (18));
}

void Knob::paint (Graphics& g)
{
    g.setColour (theme::text);
    g.setFont (Font (FontOptions (12.5f, Font::bold)));
    g.drawText (title.toUpperCase(), getLocalBounds().removeFromTop (18), Justification::centred);
}

ChoiceBox::ChoiceBox (AudioProcessorValueTreeState& apvts, const String& paramId, const String& t)
    : title (t)
{
    if (auto* p = dynamic_cast<AudioParameterChoice*> (apvts.getParameter (paramId)))
        box.addItemList (p->choices, 1);
    addAndMakeVisible (box);
    attachment = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, paramId, box);
}

void ChoiceBox::resized()
{
    auto r = getLocalBounds().withTrimmedTop (18);
    box.setBounds (r.withSizeKeepingCentre (jmin (r.getWidth() - 8, 150), jmin (r.getHeight(), 30)));
}

void ChoiceBox::paint (Graphics& g)
{
    g.setColour (theme::text);
    g.setFont (Font (FontOptions (12.5f, Font::bold)));
    g.drawText (title.toUpperCase(), getLocalBounds().removeFromTop (18), Justification::centred);
}

//==============================================================================
// Pitch display
//==============================================================================
void PitchDisplay::push (float detected, float corrected)
{
    det[(size_t) head] = detected;
    cor[(size_t) head] = corrected;
    head = (head + 1) % N;

    if (corrected > 0.0f)
        viewCentre += (corrected - viewCentre) * 0.04f;
    repaint();
}

void PitchDisplay::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    ColourGradient bgGrad (Colour (0xff120c1f), 0, 0, Colour (0xff0c0816), 0, r.getHeight(), false);
    g.setGradientFill (bgGrad);
    g.fillRoundedRectangle (r, 10.0f);

    const auto plot = r.reduced (10.0f).withTrimmedLeft (34.0f);
    const float range = 7.0f; // semitones above/below centre
    auto yFor = [&] (float midi)
    {
        return plot.getCentreY() - (midi - viewCentre) / range * plot.getHeight() * 0.5f;
    };

    // Note grid
    g.setFont (Font (FontOptions (11.0f)));
    const int lo = (int) std::floor (viewCentre - range), hi = (int) std::ceil (viewCentre + range);
    for (int nn = lo; nn <= hi; ++nn)
    {
        const float y = yFor ((float) nn);
        if (y < plot.getY() - 1.0f || y > plot.getBottom() + 1.0f) continue;
        const bool inScale = scales::isAllowed (nn, scaleKey, scaleMask);
        const bool isRoot = ((nn - scaleKey) % 12 + 12) % 12 == 0;
        g.setColour (isRoot ? theme::accent.withAlpha (0.35f)
                            : (inScale ? theme::border.withAlpha (0.9f) : theme::track.withAlpha (0.4f)));
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        if (inScale)
        {
            g.setColour (isRoot ? theme::accentHi : theme::textDim);
            const String name = String (scales::kKeyNames[(nn % 12 + 12) % 12]) + String (nn / 12 - 1);
            g.drawText (name, Rectangle<float> (r.getX() + 6.0f, y - 7.0f, 34.0f, 14.0f), Justification::centredLeft);
        }
    }

    // Traces
    auto buildPath = [&] (const std::array<float, N>& data)
    {
        Path p;
        bool drawing = false;
        for (int i = 0; i < N; ++i)
        {
            const float v = data[(size_t) ((head + i) % N)];
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) (N - 1);
            if (v <= 0.0f) { drawing = false; continue; }
            const float y = jlimit (plot.getY(), plot.getBottom(), yFor (v));
            if (! drawing) { p.startNewSubPath (x, y); drawing = true; }
            else           p.lineTo (x, y);
        }
        return p;
    };

    const Path detPath = buildPath (det);
    const Path corPath = buildPath (cor);

    g.setColour (theme::textDim.withAlpha (0.55f));
    g.strokePath (detPath, PathStrokeType (1.3f, PathStrokeType::curved, PathStrokeType::rounded));

    g.setColour (theme::accent.withAlpha (0.20f));
    g.strokePath (corPath, PathStrokeType (8.0f, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour (theme::pink.withAlpha (0.35f));
    g.strokePath (corPath, PathStrokeType (4.5f, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour (theme::accentHi);
    g.strokePath (corPath, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));

    // Legend
    g.setFont (Font (FontOptions (11.0f, Font::bold)));
    auto legend = r.reduced (14.0f, 10.0f).removeFromTop (14.0f).removeFromRight (190.0f);
    g.setColour (theme::textDim);
    g.drawText ("- INPUT", legend.removeFromLeft (80.0f), Justification::centredRight);
    g.setColour (theme::accentHi);
    g.drawText ("- TUNED", legend, Justification::centredRight);

    g.setColour (theme::border);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.2f);
}

//==============================================================================
// Editor
//==============================================================================
AmethystTuneEditor::AmethystTuneEditor (AmethystTuneProcessor& p)
    : AudioProcessorEditor (&p), proc (p),
      keyBox (p.apvts, "key", "Key"),
      scaleBox (p.apvts, "scale", "Scale"),
      retune (p.apvts, "retune", "Retune Speed"),
      humanize (p.apvts, "humanize", "Humanize"),
      flex (p.apvts, "flex", "Flex"),
      protect (p.apvts, "protect", "Protect"),
      amount (p.apvts, "amount", "Amount"),
      formant (p.apvts, "formant", "Formant", true),
      shift (p.apvts, "shift", "Pitch", true),
      mix (p.apvts, "mix", "Mix"),
      output (p.apvts, "output", "Output", true),
      doubler (p.apvts, "doubler", "Doubler"),
      drive (p.apvts, "drive", "Drive"),
      dlyMix (p.apvts, "dlyMix", "Delay"),
      dlyFb (p.apvts, "dlyFb", "Feedback"),
      revMix (p.apvts, "revMix", "Reverb"),
      revSize (p.apvts, "revSize", "Room Size"),
      syncBox (p.apvts, "dlySync", "Delay Time")
{
    setLookAndFeel (&lnf);

    for (int i = 0; i < presets::kNumPresets; ++i)
        presetBox.addItem (presets::kPresets[i].name, i + 1);
    presetBox.onChange = [this]
    {
        const int idx = presetBox.getSelectedItemIndex();
        if (idx >= 0 && idx != proc.getCurrentProgram())
            proc.loadPreset (idx);
    };
    prevBtn.onClick = [this]
    {
        const int n = presets::kNumPresets;
        proc.loadPreset ((proc.getCurrentProgram() - 1 + n) % n);
    };
    nextBtn.onClick = [this]
    {
        proc.loadPreset ((proc.getCurrentProgram() + 1) % presets::kNumPresets);
    };

    // Hover help for every control in the main window
    presetBox.setTooltip ("Presets set the tuning and the effects. Your Key and Scale stay as they are.");
    prevBtn.setTooltip ("Previous preset");
    nextBtn.setTooltip ("Next preset");
    keyBox.setTooltip ("The key of your beat. Sung notes are pulled to the notes of this key's scale. "
                       "Changing it by hand switches Auto Key to Manual.");
    scaleBox.setTooltip ("Which notes of the key are allowed. Every sung note is pulled to the nearest allowed one. "
                         "Chromatic = all 12 notes.");
    retune.setTooltip ("How fast notes are pulled to pitch. 0 ms = instant, robotic snap. Higher = slower, more natural.");
    humanize.setTooltip ("Slows the correction on long held notes so they keep some natural movement. Short notes still snap.");
    flex.setTooltip ("Leaves your voice alone while it slides or bends between notes, so it stays natural. "
                     "Steady notes are still moved to the key. 0 % = correct everything.");
    protect.setTooltip ("Consonant Protect: S, SH, T and F sounds and breaths skip the tuning, so they don't sound warbly. "
                        "Turns off while Pitch is shifted.");
    amount.setTooltip ("How far notes are moved to the right pitch. 100 % = all the way, 50 % = halfway.");
    formant.setTooltip ("Makes the voice sound deeper (-) or thinner (+) without changing the notes.");
    shift.setTooltip ("Moves the whole voice up or down in semitones, for adlibs and effect voices. 0 = off.");
    mix.setTooltip ("With Pitch at 0: how much of the correction is used. "
                    "With Pitch shifted: how loud the shifted voice is on top of your own voice.");
    output.setTooltip ("Final volume, after all the effects.");
    doubler.setTooltip ("Adds two short, slightly wobbling copies of the voice, left and right, "
                        "for a wider double-tracked sound.");
    drive.setTooltip ("Saturation: adds warmth and grit. Higher = more distorted.");
    dlyMix.setTooltip ("How loud the echo is. The echo bounces between left and right.");
    dlyFb.setTooltip ("How many times the echo repeats. Higher = longer echo tail.");
    syncBox.setTooltip ("Echo time, in step with the song's tempo.");
    revMix.setTooltip ("How much room sound (reverb) is added.");
    revSize.setTooltip ("How big the room sounds. Bigger = longer reverb tail.");

    autoBtn.setTooltip ("Detect the key from the beat (sidechain) and set Key + Scale automatically");
    manualBtn.setTooltip ("Keep your own Key + Scale (detection keeps running, but is not applied)");
    redetectBtn.setTooltip ("Forget what was heard and detect the key again from scratch");
    autoBtn.setClickingTogglesState (false);
    manualBtn.setClickingTogglesState (false);
    autoBtn.onClick     = [this] { proc.setKeyMode (AmethystTuneProcessor::keyModeAuto); };
    manualBtn.onClick   = [this] { proc.setKeyMode (AmethystTuneProcessor::keyModeManual); };
    redetectBtn.onClick = [this] { proc.requestRedetect(); };
    altBtn.onClick = [this] { if (altTarget >= 0) proc.useKey (altTarget); };
    addChildComponent (altBtn);

    editNotesBtn.setTooltip ("Open the note editor: record the vocal, then edit pitch, timing and more note by note");
    editNotesBtn.setClickingTogglesState (false);
    editNotesBtn.onClick = [this]
    {
        if (noteWindow == nullptr)
            noteWindow = std::make_unique<NoteEditorWindow> (proc, lnf);
        noteWindow->setVisible (true);
        noteWindow->toFront (true);
    };

    lowLatBtn.setClickingTogglesState (true);
    lowLatBtn.setTooltip ("Low latency: about 28 ms instead of 50 ms, for singing through the plugin while you record. "
                          "Notes below about 80 Hz (E2) aren't corrected, and big Formant drops can sound rougher. "
                          "Switching briefly interrupts the sound - set it before you record.");
    lowLatAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "lowLatency", lowLatBtn);

    for (Component* c : std::initializer_list<Component*> {
             &presetBox, &prevBtn, &nextBtn, &editNotesBtn, &lowLatBtn, &keyBox, &scaleBox, &autoBtn, &manualBtn, &redetectBtn, &display,
             &retune, &humanize, &flex, &protect, &amount, &formant, &shift, &mix,
             &doubler, &drive, &dlyMix, &dlyFb, &syncBox, &revMix, &revSize, &output })
        addAndMakeVisible (c);

    refreshPresetBox();
    setSize (980, 718);
    startTimerHz (30);
}

AmethystTuneEditor::~AmethystTuneEditor()
{
    stopTimer();
    noteWindow.reset();
    setLookAndFeel (nullptr);
}

void AmethystTuneEditor::refreshPresetBox()
{
    presetBox.setSelectedItemIndex (proc.getCurrentProgram(), dontSendNotification);
}

void AmethystTuneEditor::timerCallback()
{
    if (proc.presetChangeCounter.load() != lastPresetCounter)
    {
        lastPresetCounter = proc.presetChangeCounter.load();
        refreshPresetBox();
    }

    // Lit while the note editor's edited take replaces the live autotune
    editNotesBtn.setToggleState (proc.getVocalEditor().isActive(), juce::dontSendNotification);

    auto& eng = proc.getEngine();

    // Auto key panel
    {
        auto& ak = proc.getAutoKey();
        akLocked = ak.lockedKey.load();
        akAlt = ak.alternativeKey.load();
        akConfidence = ak.lockedConfidence.load();
        akListening = ak.listening.load();
        akAutoMode = proc.isAutoKeyMode();
        akScSignal = proc.sidechainHasSignal.load();
        akScActive = proc.analysingSidechain.load();
        ++akPulse;
        // Auto: the runner-up key. Manual: what the beat sounds like, unless it's what the user picked.
        const int userKey = (int) proc.apvts.getRawParameterValue ("key")->load();
        const int userScale = (int) proc.apvts.getRawParameterValue ("scale")->load();
        const int userAsKey = userScale == 1 ? userKey : userScale == 2 ? userKey + 12 : -1; // Major / Minor
        const int target = akAutoMode ? (akAlt != akLocked ? akAlt : -1)
                                      : (akLocked != userAsKey ? akLocked : -1);
        if (target != altTarget || akAutoMode != altForAuto)
        {
            altTarget = target;
            altForAuto = akAutoMode;
            if (target >= 0)
            {
                const String name = String (scales::kKeyNames[target % 12]) + (target >= 12 ? " minor" : " major");
                altBtn.setButtonText ((akAutoMode ? "alt: " : "beat: ") + name);
                altBtn.setTooltip (akAutoMode
                    ? "Detection's second choice. Click to use this key instead (switches to Manual). "
                      "Most mix-ups are between relative major/minor keys, which share the same notes."
                    : "The key the plugin hears in the beat. Click to use it instead of your own choice.");
            }
        }
        altBtn.setVisible (altTarget >= 0);
        autoBtn.setToggleState (akAutoMode, dontSendNotification);
        manualBtn.setToggleState (! akAutoMode, dontSendNotification);
        repaint (autoKeyArea);
    }

    shownProtect = eng.uiProtect.load();
    const float d = eng.uiDetectedMidi.load();
    const float c = eng.uiCorrectedMidi.load();
    const int key = (int) proc.apvts.getRawParameterValue ("key")->load();
    const int sc = jlimit (0, scales::kNumScales - 1, (int) proc.apvts.getRawParameterValue ("scale")->load());
    display.setScale (key, scales::kScales[sc].mask);
    display.push (d, c);

    if (c > 0.0f)
    {
        shownCorrected = c;
        shownDetected = d;
        shownNote = eng.uiTargetNote.load();
        holdFrames = 12;
    }
    else if (holdFrames > 0 && --holdFrames == 0)
    {
        shownNote = -1;
    }
    repaint (noteArea);
}

namespace
{
    String keyName (int key)
    {
        if (key < 0 || key > 23) return "--";
        return String (scales::kKeyNames[key % 12]) + (key >= 12 ? " minor" : " major");
    }
}

void AmethystTuneEditor::paintAutoKeyPanel (Graphics& g)
{
    const auto r = autoKeyArea.toFloat();
    ColourGradient grad (theme::panel, 0, r.getY(), theme::bg1, 0, r.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.2f);

    auto inner = r.reduced (10.0f, 8.0f);
    inner.removeFromTop (26.0f + 6.0f); // buttons row (components)

    // Detected key + confidence
    auto keyRow = inner.removeFromTop (30.0f);
    const bool hasKey = akLocked >= 0;

    if (! akAutoMode)
    {
        // Manual: the key + scale the user picked (detection is the small "beat:" button below)
        const int key = jlimit (0, 11, (int) proc.apvts.getRawParameterValue ("key")->load());
        const int sc = jlimit (0, scales::kNumScales - 1, (int) proc.apvts.getRawParameterValue ("scale")->load());
        g.setColour (theme::text);
        g.setFont (Font (FontOptions (21.0f, Font::bold)));
        g.drawFittedText (String (scales::kKeyNames[key]) + " " + scales::kScales[sc].name, keyRow.toNearestInt(),
                          Justification::centredLeft, 1, 0.6f);
    }
    else
    {
        g.setColour (hasKey ? theme::accentHi : theme::textDim);
        g.setFont (Font (FontOptions (21.0f, Font::bold)));
        g.drawText (hasKey ? keyName (akLocked) : String ("--"), keyRow.removeFromLeft (150.0f), Justification::centredLeft);
    }

    if (hasKey && akAutoMode)
    {
        g.setColour (theme::text);
        g.setFont (Font (FontOptions (15.0f, Font::bold)));
        g.drawText (String (roundToInt (akConfidence * 100.0f)) + " %", keyRow, Justification::centredRight);
        g.setColour (theme::textDim);
        g.setFont (Font (FontOptions (9.5f, Font::bold)));
        g.drawText ("CONFIDENCE", keyRow.translated (0.0f, -12.0f), Justification::centredRight);
    }

    // Status + runner-up + sidechain indicator
    auto status = inner.removeFromTop (18.0f);
    auto sc = status.removeFromRight (92.0f);

    String stateText;
    Colour stateColour;
    if (! akAutoMode)                    { stateText = "Manual";       stateColour = theme::textDim; }
    else if (akListening || ! hasKey)    { stateText = "Listening...";
                                           stateColour = theme::accent.withAlpha (0.55f + 0.45f * std::abs (std::sin ((float) akPulse * 0.12f))); }
    else                                 { stateText = "Detected";     stateColour = theme::accent; }

    g.setColour (stateColour);
    g.setFont (Font (FontOptions (12.0f, Font::bold)));
    const float stateW = GlyphArrangement::getStringWidth (g.getCurrentFont(), stateText) + 8.0f;
    g.drawText (stateText, status.removeFromLeft (stateW), Justification::centredLeft);

    // (the runner-up key is the clickable altBtn component in this row)

    // Sidechain indicator: lit when beat is coming in; "VOCAL" when falling back
    const bool lit = akScSignal;
    g.setColour (lit ? theme::pink : theme::track.brighter (0.3f));
    g.fillEllipse (sc.getX() + 4.0f, sc.getCentreY() - 3.5f, 7.0f, 7.0f);
    if (lit)
    {
        g.setColour (theme::pink.withAlpha (0.25f));
        g.fillEllipse (sc.getX() + 1.0f, sc.getCentreY() - 6.5f, 13.0f, 13.0f);
    }
    g.setColour (lit ? theme::text : theme::textDim);
    g.setFont (Font (FontOptions (10.0f, Font::bold)));
    g.drawText (akScActive ? "SIDECHAIN" : "VOCAL IN", sc.withTrimmedLeft (16.0f), Justification::centredLeft);
}

void AmethystTuneEditor::drawSection (Graphics& g, Rectangle<int> area, const String& title)
{
    const auto r = area.toFloat();
    ColourGradient grad (theme::panel, 0, r.getY(), theme::bg1, 0, r.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.2f);

    g.setColour (theme::accent);
    g.fillRoundedRectangle (r.getX() + 14.0f, r.getY() + 11.0f, 3.0f, 12.0f, 1.5f);
    g.setColour (theme::accentHi);
    g.setFont (Font (FontOptions (12.0f, Font::bold)));
    g.drawText (title, Rectangle<float> (r.getX() + 22.0f, r.getY() + 8.0f, 200.0f, 18.0f), Justification::centredLeft);
}

void AmethystTuneEditor::paint (Graphics& g)
{
    // Background
    ColourGradient bg (theme::bg1, 0, 0, theme::bg0, 0, (float) getHeight(), false);
    g.setGradientFill (bg);
    g.fillAll();

    // Soft purple glow in the top-left
    ColourGradient glow (theme::accentDeep.withAlpha (0.28f), 120.0f, 20.0f,
                         Colours::transparentBlack, 520.0f, 260.0f, true);
    g.setGradientFill (glow);
    g.fillRect (getLocalBounds());

    // Header
    auto h = headerArea.toFloat();
    g.setColour (theme::border);
    g.drawHorizontalLine ((int) h.getBottom(), 16.0f, (float) getWidth() - 16.0f);

    // Logo: a small diamond gem
    const float gx = 34.0f, gy = h.getCentreY();
    Path gem;
    gem.startNewSubPath (gx, gy - 13.0f);
    gem.lineTo (gx + 11.0f, gy - 3.0f);
    gem.lineTo (gx, gy + 14.0f);
    gem.lineTo (gx - 11.0f, gy - 3.0f);
    gem.closeSubPath();
    ColourGradient gemGrad (theme::pink, gx, gy - 13.0f, theme::accentDeep, gx, gy + 14.0f, false);
    g.setGradientFill (gemGrad);
    g.fillPath (gem);
    g.setColour (Colours::white.withAlpha (0.5f));
    g.drawLine (gx - 11.0f, gy - 3.0f, gx + 11.0f, gy - 3.0f, 1.0f);

    const Font titleFont (FontOptions (24.0f, Font::bold));
    const float titleW = GlyphArrangement::getStringWidth (titleFont, "WRPD ");
    g.setFont (titleFont);
    g.setColour (theme::text);
    g.drawText ("WRPD", Rectangle<float> (56.0f, h.getY(), titleW + 10.0f, h.getHeight()), Justification::centredLeft);
    g.setColour (theme::accent);
    g.drawText ("TUNE", Rectangle<float> (56.0f + titleW, h.getY(), 100.0f, h.getHeight()), Justification::centredLeft);

    g.setColour (theme::textDim);
    g.setFont (Font (FontOptions (11.5f, Font::bold)));
    g.drawText ("PRESET", Rectangle<float> (presetBox.getX() - 110.0f, h.getY(), 60.0f, h.getHeight()),
                Justification::centredRight);

    // Note readout panel
    {
        auto readout = noteArea.toFloat();
        ColourGradient grad (theme::panel, 0, readout.getY(), theme::bg1, 0, readout.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (readout, 10.0f);
        g.setColour (theme::border);
        g.drawRoundedRectangle (readout.reduced (0.5f), 10.0f, 1.2f);

        String noteName = "--";
        if (shownNote >= 0)
            noteName = String (scales::kKeyNames[shownNote % 12]) + String (shownNote / 12 - 1);

        auto inner = readout.reduced (12.0f);
        g.setColour (theme::textDim);
        g.setFont (Font (FontOptions (11.0f, Font::bold)));
        g.drawText ("NOTE", inner.removeFromTop (14.0f), Justification::centredLeft);

        g.setColour (shownNote >= 0 ? theme::accentHi : theme::textDim);
        g.setFont (Font (FontOptions (44.0f, Font::bold)));
        g.drawText (noteName, inner.removeFromTop (52.0f), Justification::centred);

        // Cents meter: how far the singer was from the target before correction
        const float cents = shownNote >= 0 ? jlimit (-50.0f, 50.0f, (shownDetected - (float) shownNote) * 100.0f) : 0.0f;
        auto meter = inner.removeFromTop (12.0f).reduced (6.0f, 2.0f);
        g.setColour (theme::track);
        g.fillRoundedRectangle (meter, 4.0f);
        const float mid = meter.getCentreX();
        const float px = mid + cents / 50.0f * meter.getWidth() * 0.5f;
        g.setColour (theme::accent);
        g.fillRoundedRectangle (Rectangle<float> (jmin (mid, px), meter.getY(), std::abs (px - mid) + 1.0f, meter.getHeight()), 4.0f);
        g.setColour (theme::text);
        g.fillRect (mid - 0.5f, meter.getY() - 2.0f, 1.0f, meter.getHeight() + 4.0f);

        g.setColour (theme::textDim);
        g.setFont (Font (FontOptions (11.0f)));
        const String centsText = shownNote >= 0 ? (String (cents > 0 ? "+" : "") + String ((int) std::lround (cents)) + " cents off")
                                                : String ("waiting for vocal");
        g.drawText (centsText, inner.removeFromTop (20.0f), Justification::centred);

        // Consonant-protection indicator
        auto led = inner.removeFromBottom (18.0f).withSizeKeepingCentre (150.0f, 18.0f);
        const float lit = jlimit (0.0f, 1.0f, shownProtect * 1.5f);
        g.setColour (theme::track.interpolatedWith (theme::accentDeep, lit));
        g.fillRoundedRectangle (led, 9.0f);
        g.setColour (theme::pink.withAlpha (0.25f + 0.75f * lit));
        g.fillEllipse (led.getX() + 8.0f, led.getCentreY() - 3.5f, 7.0f, 7.0f);
        g.setColour (lit > 0.3f ? theme::text : theme::textDim);
        g.setFont (Font (FontOptions (10.5f, Font::bold)));
        g.drawText ("CONSONANT PROTECT", led.withTrimmedLeft (14.0f), Justification::centred);
    }

    paintAutoKeyPanel (g);
    drawSection (g, tuneArea, "TUNE");
    drawSection (g, fxArea, "VOCAL FX");
}

void AmethystTuneEditor::resized()
{
    auto area = getLocalBounds().reduced (16, 0);

    headerArea = area.removeFromTop (64);
    {
        auto h = headerArea.reduced (0, 16);
        nextBtn.setBounds (h.removeFromRight (32));
        h.removeFromRight (6);
        presetBox.setBounds (h.removeFromRight (250));
        h.removeFromRight (6);
        prevBtn.setBounds (h.removeFromRight (32));
        h.removeFromRight (78);            // "PRESET" label
        editNotesBtn.setBounds (h.removeFromRight (118));
        h.removeFromRight (8);
        lowLatBtn.setBounds (h.removeFromRight (128));
    }

    area.removeFromTop (12);
    auto middle = area.removeFromTop (308);
    auto left = middle.removeFromLeft (250);
    {
        auto row = left.removeFromTop (54);
        keyBox.setBounds (row.removeFromLeft (86));
        scaleBox.setBounds (row);
    }
    left.removeFromTop (6);
    autoKeyArea = left.removeFromTop (100);
    {
        auto row = autoKeyArea.reduced (10, 8).removeFromTop (26);
        autoBtn.setBounds (row.removeFromLeft (62));
        manualBtn.setBounds (row.removeFromLeft (72).withTrimmedLeft (4));
        redetectBtn.setBounds (row.removeFromRight (92));

        // Status row: [state text][alt button][sidechain indicator 92]
        auto status = autoKeyArea.reduced (10, 8).withTrimmedTop (26 + 6 + 30).removeFromTop (18);
        status.removeFromRight (92);
        status.removeFromLeft (76);
        altBtn.setBounds (status);
    }
    left.removeFromTop (8);
    noteArea = left;
    middle.removeFromLeft (12);
    display.setBounds (middle);

    area.removeFromTop (12);
    tuneArea = area.removeFromTop (148);
    area.removeFromTop (10);
    fxArea = area.removeFromTop (148);

    auto layoutRow = [] (Rectangle<int> section, std::initializer_list<Component*> comps)
    {
        auto r = section.reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (8);
        const int w = r.getWidth() / (int) comps.size();
        for (auto* c : comps)
            c->setBounds (r.removeFromLeft (w).reduced (4, 0));
    };

    layoutRow (tuneArea, { &retune, &humanize, &flex, &protect, &amount, &formant, &shift, &mix });
    layoutRow (fxArea,   { &doubler, &drive, &dlyMix, &dlyFb, &syncBox, &revMix, &revSize, &output });
}
