#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

/*
    Note editor window (opened from EDIT NOTES in the main window).

      Toolbar   REC/STOP, EDIT ON, UNDO/REDO, SNAP TO SCALE, Correct All
                (pitch % + drift %), zoom, CLEAR
      Roll      piano keys, seconds ruler, scale-tinted rows, note bars,
                original pitch (dim) + edited pitch (bright), playhead
      Inspector per-note pitch, drift, vibrato, formant, gain, timing, split

    Mouse: click / shift-click / rubber band to select; drag a note up/down
    (snaps to semitones; hold Alt for free, 4x slower movement) or left/right
    (timing) - the axis is chosen after 4 px; a label shows the target note
    and cents while dragging. Double-click splits a note, M merges the
    selected neighbouring notes. Wheel scrolls, Cmd/Ctrl + wheel zooms time,
    Alt + wheel or the +/- buttons above the keys zoom pitch (row height).
    Click (and drag along) the piano keys to hear a reference tone.
    Keys: arrows nudge, Cmd+Z / Shift+Cmd+Z undo/redo, Cmd+A, S = snap,
    M = merge, Delete/Backspace = delete notes, R = reset selected notes,
    Esc = deselect.
*/
class NoteRoll : public juce::Component
{
public:
    NoteRoll (AmethystTuneProcessor&, VocalEditor&);
    ~NoteRoll() override;

    std::function<void()> onSelectionChanged;

    const std::vector<int>& getSelection() const { return selection; }
    void setSelection (std::vector<int> ids);
    bool isSelected (int id) const;

    void refresh();      // the note list / take changed
    void updatePlayhead(); // follows the host: redraws only the thin strip around the playhead
    juce::Rectangle<int> getPlayheadRepaintArea() const;
    void fitToTake();
    void zoomTime (float factor, float anchorX);
    void zoomPitch (float factor);
    double sampleAtX (float x) const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr int kKeysW = 52, kRulerH = 24;
    static constexpr int kBlackKeyW = 32; // black keys reach this far from the left edge, like a real keyboard

private:
    double sr() const;
    float xOfSample (double s) const;
    float yOfMidi (float m) const;
    int keyAt (juce::Point<float> p) const; // piano key under a point in the key strip
    void pressKey (int midi);   // reference tone on (-1 = off)
    juce::Rectangle<float> noteRect (const edit::Note&, bool original) const;
    int hitNote (juce::Point<float>) const;
    void clampView();
    void paintRows (juce::Graphics&, juce::Rectangle<float> roll);
    void paintRuler (juce::Graphics&, juce::Rectangle<float> roll);
    void paintKeys (juce::Graphics&);
    void paintNotes (juce::Graphics&, juce::Rectangle<float> roll);
    void paintCurves (juce::Graphics&, juce::Rectangle<float> roll);
    void paintOverlay (juce::Graphics&, juce::Rectangle<float> roll);

    AmethystTuneProcessor& proc;
    VocalEditor& ve;
    std::vector<int> selection;
    edit::Curves curves;
    bool hadTake = false;

    double viewStart = 0.0;   // seconds at the left edge of the roll
    double pxPerSec = 120.0;
    float topMidi = 76.0f;    // pitch at the top edge
    float rowH = 27.0f;       // pixels per semitone
    static constexpr float kMinRowH = 6.0f, kMaxRowH = 60.0f;
    juce::TextButton rowsInBtn { "+" }, rowsOutBtn { "-" }; // pitch zoom, in the corner above the keys

    enum class Drag { none, pending, pitch, time, rubber, keys };
    Drag drag = Drag::none;
    int pressedKey = -1;      // piano key currently held (for the highlight)
    float playheadX = -1.0f;  // where the playhead is drawn (-1 = hidden)
    juce::Point<float> downPos;
    std::vector<edit::Note> dragStartNotes;
    std::vector<int> rubberBase;
    juce::Rectangle<float> rubber;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteRoll)
};

class NoteEditorComponent : public juce::Component,
                            private juce::ChangeListener,
                            private juce::Timer
{
public:
    explicit NoteEditorComponent (AmethystTuneProcessor&);
    ~NoteEditorComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void updateButtons();
    void updateInspector();
    std::vector<edit::Note> withSelected (const std::function<void (edit::Note&)>& fn) const;
    void editSelected (const std::function<void (edit::Note&)>& fn, const juce::String& name);
    void splitSelected();
    void mergeSelected();
    void deleteSelected();      // notes go away: that audio plays as recorded (no tuning, no edits)
    void toggleMuteSelected();  // silence the selected notes (or un-silence if all are muted)
    void confirm (const juce::String& title, const juce::String& message, const juce::String& okText,
                  std::function<void()> onOk);
    int currentKey() const;
    int currentMask() const;
    juce::String statusText() const;

    AmethystTuneProcessor& proc;
    VocalEditor& ve;
    NoteRoll roll;

    juce::TextButton recBtn { "REC" }, autoRecBtn { "AUTO REC" }, editBtn { "EDIT ON" }, undoBtn { "UNDO" }, redoBtn { "REDO" },
                     snapBtn { "SNAP TO SCALE" }, correctBtn { "CORRECT ALL" }, clearBtn { "CLEAR" },
                     zoomInBtn { "+" }, zoomOutBtn { "-" }, fitBtn { "FIT" };
    juce::Slider corrPitch, corrDrift;

    enum Field { fPitch, fDrift, fVibrato, fFormant, fGain, fTime, kNumFields };
    juce::Slider fields[kNumFields];
    juce::TextButton splitBtn { "SPLIT" }, mergeBtn { "MERGE" }, muteBtn { "MUTE" }, deleteBtn { "DELETE" },
                     resetBtn { "RESET" };
    bool inspectorDragging = false;

    juce::Rectangle<int> toolbarArea, inspectorArea, statusArea, correctArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteEditorComponent)
};

class NoteEditorWindow : public juce::DocumentWindow
{
public:
    NoteEditorWindow (AmethystTuneProcessor&, juce::LookAndFeel&);
    ~NoteEditorWindow() override;
    void closeButtonPressed() override { setVisible (false); }

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteEditorWindow)
};
