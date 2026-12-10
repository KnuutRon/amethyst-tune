#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "TuneEngine.h"
#include "VocalFx.h"
#include "AutoKeyDetector.h"
#include "VocalEditor.h"
#include "NotePreview.h"

#ifndef JucePlugin_Name
 #define JucePlugin_Name "WRPD Tune" // for the unit-test build, which isn't a plugin target
#endif

class AmethystTuneProcessor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener,
                              private juce::AsyncUpdater
{
public:
    AmethystTuneProcessor();
    ~AmethystTuneProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 5.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Always applies the preset (used by the UI, so re-selecting resets tweaks)
    void loadPreset (int index);

    // ---- Auto key ----------------------------------------------------------
    enum KeyMode { keyModeAuto = 0, keyModeManual = 1 };
    bool isAutoKeyMode() const { return (int) pKeyMode->load() == keyModeAuto; }
    void setKeyMode (KeyMode mode);        // message thread
    void requestRedetect();                // message thread: clear history, back to Auto
    void useKey (int key);                 // message thread: apply key 0..23 by hand (-> Manual)
    AutoKeyDetector& getAutoKey() { return autoKey; }
    std::atomic<bool> sidechainHasSignal { false }; // sidechain above -60 dBFS right now
    std::atomic<bool> analysingSidechain { false }; // false = falling back to the vocal input

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static const juce::StringArray& syncNames();

    juce::AudioProcessorValueTreeState apvts;
    TuneEngine& getEngine() { return engine; }
    VocalEditor& getVocalEditor() { return vocalEdit; }
    NotePreview& getNotePreview() { return notePreview; } // piano-key reference tone
    std::atomic<int> presetChangeCounter { 0 };
    std::atomic<int> safetyResets { 0 }; // times the output guard had to step in

private:
    void protectOutput (float* L, float* R, int numSamples) noexcept;
    float safetyFade = 1.0f;
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;
    void applyDetectedKey (int key);       // message thread
    void applyLatencyMode();               // message thread: normal / low-latency engine
    void setParamWithGesture (const juce::String& id, float denormalisedValue);

    TuneEngine engine;
    VocalFx fx;
    AutoKeyDetector autoKey;
    VocalEditor vocalEdit;
    NotePreview notePreview;
    juce::AudioBuffer<float> monoScratch;
    int currentProgram = 0;
    double currentSampleRate = 44100.0;
    double sidechainSilentSeconds = 1.0e9;

    std::atomic<bool> applyingAutoKey { false }, restoringState { false };
    std::atomic<bool> pendingSwitchToManual { false }, pendingApplyLocked { false }, pendingLatencyMode { false };
    std::atomic<bool> prepared { false };  // prepareToPlay() has run at least once
    std::atomic<float>* pLowLatency = nullptr;

    std::atomic<float>* pKey = nullptr;
    std::atomic<float>* pScale = nullptr;
    std::atomic<float>* pKeyMode = nullptr;
    std::atomic<float>* pRetune = nullptr;
    std::atomic<float>* pHumanize = nullptr;
    std::atomic<float>* pAmount = nullptr;
    std::atomic<float>* pFlex = nullptr;
    std::atomic<float>* pProtect = nullptr;
    std::atomic<float>* pFormant = nullptr;
    std::atomic<float>* pShift = nullptr;
    std::atomic<float>* pMix = nullptr;
    std::atomic<float>* pDoubler = nullptr;
    std::atomic<float>* pDrive = nullptr;
    std::atomic<float>* pDlyMix = nullptr;
    std::atomic<float>* pDlyFb = nullptr;
    std::atomic<float>* pDlySync = nullptr;
    std::atomic<float>* pRevMix = nullptr;
    std::atomic<float>* pRevSize = nullptr;
    std::atomic<float>* pOutput = nullptr;

    JUCE_DECLARE_WEAK_REFERENCEABLE (AmethystTuneProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AmethystTuneProcessor)
};
