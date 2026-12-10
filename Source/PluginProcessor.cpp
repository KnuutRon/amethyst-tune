#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"
#include "Scales.h"
#include <cstring>

namespace
{
    using APF = juce::AudioParameterFloat;
    using APC = juce::AudioParameterChoice;

    juce::AudioParameterFloatAttributes fmt (const juce::String& suffix, int decimals)
    {
        return juce::AudioParameterFloatAttributes().withStringFromValueFunction (
            [suffix, decimals] (float v, int) { return juce::String (v, decimals) + suffix; });
    }

    juce::AudioParameterFloatAttributes fmtSigned (const juce::String& suffix, int decimals)
    {
        return juce::AudioParameterFloatAttributes().withStringFromValueFunction (
            [suffix, decimals] (float v, int)
            {
                const auto s = juce::String (v, decimals);
                return (v > 0.0f ? "+" + s : s) + suffix;
            });
    }

    const float kSyncBeats[] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
}

const juce::StringArray& AmethystTuneProcessor::syncNames()
{
    static const juce::StringArray names { "1/16", "1/8", "1/8 Dot", "1/4", "1/4 Dot", "1/2" };
    return names;
}

juce::AudioProcessorValueTreeState::ParameterLayout AmethystTuneProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    juce::StringArray keys, scaleNames;
    for (auto* k : scales::kKeyNames) keys.add (k);
    for (auto& s : scales::kScales) scaleNames.add (s.name);

    // Defaults match preset 0 ("Natural Polish")
    layout.add (std::make_unique<APC> (juce::ParameterID { "key", 1 }, "Key", keys, 0));
    layout.add (std::make_unique<APC> (juce::ParameterID { "scale", 1 }, "Scale", scaleNames, 2));
    layout.add (std::make_unique<APC> (juce::ParameterID { "keyMode", 1 }, "Key Mode",
                                       juce::StringArray { "Auto", "Manual" }, 0));

    layout.add (std::make_unique<APF> (juce::ParameterID { "retune", 1 }, "Retune Speed",
        juce::NormalisableRange<float> (0.0f, 200.0f, 0.1f, 0.4f), 40.0f, fmt (" ms", 1)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "humanize", 1 }, "Humanize",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 20.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "flex", 1 }, "Flex",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 30.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "protect", 1 }, "Consonant Protect",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 60.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "amount", 1 }, "Amount",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "formant", 1 }, "Formant",
        juce::NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f, fmtSigned (" st", 1)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "shift", 1 }, "Pitch",
        juce::NormalisableRange<float> (-12.0f, 12.0f, 1.0f), 0.0f, fmtSigned (" st", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "mix", 1 }, "Mix",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, fmt (" %", 0)));

    layout.add (std::make_unique<APF> (juce::ParameterID { "doubler", 1 }, "Doubler",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "drive", 1 }, "Drive",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "dlyMix", 1 }, "Delay",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "dlyFb", 1 }, "Feedback",
        juce::NormalisableRange<float> (0.0f, 90.0f, 0.1f), 30.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APC> (juce::ParameterID { "dlySync", 1 }, "Delay Time", syncNames(), 3));
    layout.add (std::make_unique<APF> (juce::ParameterID { "revMix", 1 }, "Reverb",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 10.0f, fmt (" %", 0)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "revSize", 1 }, "Room Size",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 40.0f, fmt (" %", 0)));
    // Not automatable: switching re-prepares the engine and changes the reported latency
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "lowLatency", 1 }, "Low Latency", false,
        juce::AudioParameterBoolAttributes().withAutomatable (false)));
    layout.add (std::make_unique<APF> (juce::ParameterID { "output", 1 }, "Output",
        juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, fmtSigned (" dB", 1)));

    return layout;
}

AmethystTuneProcessor::AmethystTuneProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pKeyMode  = apvts.getRawParameterValue ("keyMode");
    apvts.addParameterListener ("key", this);
    apvts.addParameterListener ("scale", this);
    apvts.addParameterListener ("keyMode", this);
    apvts.addParameterListener ("lowLatency", this);
    pLowLatency = apvts.getRawParameterValue ("lowLatency");

    // Analysis thread -> message thread
    juce::WeakReference<AmethystTuneProcessor> weakThis (this);
    autoKey.onKeyLocked = [weakThis] (int key, float)
    {
        juce::MessageManager::callAsync ([weakThis, key]
        {
            if (auto* self = weakThis.get())
                self->applyDetectedKey (key);
        });
    };

    pKey      = apvts.getRawParameterValue ("key");
    pScale    = apvts.getRawParameterValue ("scale");
    pRetune   = apvts.getRawParameterValue ("retune");
    pHumanize = apvts.getRawParameterValue ("humanize");
    pAmount   = apvts.getRawParameterValue ("amount");
    pFlex     = apvts.getRawParameterValue ("flex");
    pProtect  = apvts.getRawParameterValue ("protect");
    pFormant  = apvts.getRawParameterValue ("formant");
    pShift    = apvts.getRawParameterValue ("shift");
    pMix      = apvts.getRawParameterValue ("mix");
    pDoubler  = apvts.getRawParameterValue ("doubler");
    pDrive    = apvts.getRawParameterValue ("drive");
    pDlyMix   = apvts.getRawParameterValue ("dlyMix");
    pDlyFb    = apvts.getRawParameterValue ("dlyFb");
    pDlySync  = apvts.getRawParameterValue ("dlySync");
    pRevMix   = apvts.getRawParameterValue ("revMix");
    pRevSize  = apvts.getRawParameterValue ("revSize");
    pOutput   = apvts.getRawParameterValue ("output");
}

AmethystTuneProcessor::~AmethystTuneProcessor()
{
    autoKey.stop();                // thread first, so it can't call the callback mid-teardown
    autoKey.onKeyLocked = nullptr;
    cancelPendingUpdate();
    apvts.removeParameterListener ("key", this);
    apvts.removeParameterListener ("scale", this);
    apvts.removeParameterListener ("keyMode", this);
    apvts.removeParameterListener ("lowLatency", this);
}

bool AmethystTuneProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    if (layouts.getMainInputChannelSet() != out)
        return false;

    // Optional sidechain: off, mono or stereo
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void AmethystTuneProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    sidechainSilentSeconds = 1.0e9;
    autoKey.prepare (sampleRate);
    engine.setLowLatency (pLowLatency->load() > 0.5f);
    engine.prepare (sampleRate);
    prepared = true;
    fx.prepare (sampleRate);
    notePreview.prepare (sampleRate);
    monoScratch.setSize (1, juce::jmax (512, samplesPerBlock));
    setLatencySamples (engine.getLatencySamples());
    vocalEdit.prepare (sampleRate, engine.getLatencySamples());
}

void AmethystTuneProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();
    for (int ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    const int numSamples = buffer.getNumSamples();
    if (numSamples == 0 || buffer.getNumChannels() == 0)
        return;

    // Safety: a single NaN/Inf from upstream would otherwise get stuck in the
    // filters, delay and reverb and turn into full-scale noise for good.
    for (int ch = 0; ch < std::min (numIn, buffer.getNumChannels()); ++ch)
    {
        float* d = buffer.getWritePointer (ch);
        for (int i = 0; i < numSamples; ++i)
        {
            const float v = d[i];
            if (! (std::abs (v) <= 8.0f)) // also catches NaN
                d[i] = std::isfinite (v) ? juce::jlimit (-8.0f, 8.0f, v) : 0.0f;
        }
    }

    TuneEngine::Params tp;
    tp.key = (int) pKey->load();
    tp.scale = (int) pScale->load();
    tp.retuneMs = pRetune->load();
    tp.humanize = pHumanize->load() * 0.01f;
    tp.amount = pAmount->load() * 0.01f;
    tp.flex = pFlex->load() * 0.01f;
    tp.protect = pProtect->load() * 0.01f;
    tp.formantSemis = pFormant->load();
    tp.shiftSemis = pShift->load();
    tp.mix = pMix->load() * 0.01f;

    VocalFx::Params fp;
    fp.doubler = pDoubler->load() * 0.01f;
    fp.drive = pDrive->load() * 0.01f;
    fp.dlyMix = pDlyMix->load() * 0.01f;
    fp.dlyFb = pDlyFb->load() * 0.01f;
    fp.dlyBeats = kSyncBeats[juce::jlimit (0, 5, (int) pDlySync->load())];
    fp.revMix = pRevMix->load() * 0.01f;
    fp.revSize = pRevSize->load() * 0.01f;
    fp.outGainDb = pOutput->load();
    fp.bpm = 120.0;
    int64_t hostPos = 0;
    bool hostPlaying = false, hostRecording = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm())
                fp.bpm = *bpm;
            if (auto t = pos->getTimeInSamples())
            {
                hostPos = *t;
                hostPlaying = pos->getIsPlaying();
                hostRecording = pos->getIsRecording();
            }
        }

    // ---- Auto key: feed the analysis FIFO (before the vocal gets processed) ----
    // Beat comes in on the sidechain. If the sidechain has been silent
    // (< -60 dBFS) for more than 2 s, analyse the vocal input instead.
    {
        auto mainIn = getBusBuffer (buffer, true, 0);
        int scChannels = 0;
        float scLevel = 0.0f;
        if (getBusCount (true) > 1)
            if (auto* scBus = getBus (true, 1); scBus != nullptr && scBus->isEnabled())
            {
                auto sc = getBusBuffer (buffer, true, 1);
                scChannels = sc.getNumChannels();
                for (int ch = 0; ch < scChannels; ++ch)
                    scLevel = juce::jmax (scLevel, sc.getRMSLevel (ch, 0, numSamples));
            }

        const bool scSignal = scChannels > 0 && scLevel > 0.001f;
        sidechainSilentSeconds = scSignal ? 0.0 : sidechainSilentSeconds + numSamples / currentSampleRate;
        const bool useSidechain = scChannels > 0 && sidechainSilentSeconds <= 2.0;
        sidechainHasSignal.store (scSignal, std::memory_order_relaxed);
        analysingSidechain.store (useSidechain, std::memory_order_relaxed);

        auto pushMono = [this, numSamples] (const juce::AudioBuffer<float>& src)
        {
            if (src.getNumChannels() == 0) return;
            const float* a = src.getReadPointer (0);
            const float* b = src.getNumChannels() > 1 ? src.getReadPointer (1) : a;
            autoKey.push (numSamples, [a, b] (int i) { return 0.5f * (a[i] + b[i]); });
        };
        if (useSidechain) pushMono (getBusBuffer (buffer, true, 1));
        else              pushMono (mainIn);
    }

    // Process the main bus only (the buffer also carries the sidechain channels)
    auto mainOut = getBusBuffer (buffer, false, 0);
    if (mainOut.getNumChannels() == 0)
        return;
    float* L = mainOut.getWritePointer (0);
    float* R = mainOut.getNumChannels() > 1 ? mainOut.getWritePointer (1) : nullptr;

    // Note editor: record the dry vocal, then (when active) replace the tuned
    // output inside the take with the offline-rendered edit
    vocalEdit.captureInput (L, R, numSamples, hostPos, hostPlaying, hostRecording);
    engine.process (L, R, numSamples, tp);
    vocalEdit.renderOutput (L, R, numSamples, hostPos, hostPlaying);

    if (R != nullptr)
    {
        fx.process (L, R, numSamples, fp);
    }
    else
    {
        // Mono: run the stereo FX on a copy, then fold back down
        float* S = monoScratch.getWritePointer (0);
        const int chunkMax = monoScratch.getNumSamples();
        for (int start = 0; start < numSamples; start += chunkMax)
        {
            const int len = juce::jmin (chunkMax, numSamples - start);
            std::copy (L + start, L + start + len, S);
            fx.process (L + start, S, len, fp);
            for (int i = 0; i < len; ++i)
                L[start + i] = 0.5f * (L[start + i] + S[i]);
        }
    }

    // Piano-key reference tone from the note editor: added after the FX so
    // it stays a clean, dry pitch reference
    notePreview.process (L, R, numSamples);

    protectOutput (L, R, numSamples);
}

// Last line of defence for ears and speakers: if anything inside ever goes
// non-finite or runs away, mute this block, reset all DSP state and fade back
// in. Normal audio (even well above 0 dBFS) passes untouched.
void AmethystTuneProcessor::protectOutput (float* L, float* R, int numSamples) noexcept
{
    constexpr float kRunaway = 16.0f; // +24 dBFS: never a legitimate vocal level
    constexpr float kCeiling = 4.0f;  // +12 dBFS hard safety ceiling

    bool bad = false;
    for (int i = 0; i < numSamples && ! bad; ++i)
    {
        if (! (std::abs (L[i]) < kRunaway)) bad = true;
        if (R != nullptr && ! (std::abs (R[i]) < kRunaway)) bad = true;
    }

    if (bad)
    {
        engine.reset();
        fx.reset();
        std::fill (L, L + numSamples, 0.0f);
        if (R != nullptr) std::fill (R, R + numSamples, 0.0f);
        safetyFade = 0.0f;
        safetyResets.fetch_add (1, std::memory_order_relaxed);
        return;
    }

    const float step = (float) (1.0 / (0.03 * currentSampleRate)); // 30 ms fade-in after a reset
    for (int i = 0; i < numSamples; ++i)
    {
        float g = 1.0f;
        if (safetyFade < 1.0f) { safetyFade = std::min (1.0f, safetyFade + step); g = safetyFade; }
        L[i] = juce::jlimit (-kCeiling, kCeiling, L[i] * g);
        if (R != nullptr) R[i] = juce::jlimit (-kCeiling, kCeiling, R[i] * g);
    }
}

int AmethystTuneProcessor::getNumPrograms() { return presets::kNumPresets; }

const juce::String AmethystTuneProcessor::getProgramName (int index)
{
    if (index < 0 || index >= presets::kNumPresets) return {};
    return presets::kPresets[index].name;
}

void AmethystTuneProcessor::setCurrentProgram (int index)
{
    // Some hosts call setCurrentProgram(current) after restoring a session;
    // skip that so saved tweaks aren't overwritten.
    if (index == currentProgram) return;
    loadPreset (index);
}

void AmethystTuneProcessor::loadPreset (int index)
{
    if (index < 0 || index >= presets::kNumPresets) return;
    currentProgram = index;
    const auto& pr = presets::kPresets[index];

    auto set = [this] (const char* id, float value)
    {
        if (auto* p = apvts.getParameter (id))
            p->setValueNotifyingHost (p->convertTo0to1 (value));
    };

    set ("retune", pr.retune);
    set ("humanize", pr.humanize);
    set ("amount", pr.amount);
    set ("formant", pr.formant);
    set ("shift", pr.shift);
    set ("doubler", pr.doubler);
    set ("drive", pr.drive);
    set ("dlyMix", pr.dlyMix);
    set ("dlyFb", pr.dlyFb);
    set ("dlySync", (float) pr.dlySync);
    set ("revMix", pr.revMix);
    set ("revSize", pr.revSize);
    set ("mix", pr.mix);
    set ("output", pr.output);
    set ("flex", pr.flex);
    set ("protect", pr.protect);

    ++presetChangeCounter;
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

// ============================================================== Auto key
void AmethystTuneProcessor::setParamWithGesture (const juce::String& id, float denormalisedValue)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (denormalisedValue));
        p->endChangeGesture();
    }
}

void AmethystTuneProcessor::applyDetectedKey (int key)
{
    jassert (juce::MessageManager::getInstance()->isThisTheMessageThread());
    if (key < 0 || ! isAutoKeyMode())
        return;

    applyingAutoKey = true; // so parameterChanged() knows this isn't the user
    setParamWithGesture ("key", (float) (key % 12));
    setParamWithGesture ("scale", key >= 12 ? 2.0f : 1.0f); // Scales.h: 1 = Major, 2 = Minor
    applyingAutoKey = false;
}

void AmethystTuneProcessor::useKey (int key)
{
    if (key < 0 || key > 23) return;
    setKeyMode (keyModeManual); // first, so detection can't immediately override it
    setParamWithGesture ("key", (float) (key % 12));
    setParamWithGesture ("scale", key >= 12 ? 2.0f : 1.0f);
}

void AmethystTuneProcessor::setKeyMode (KeyMode mode)
{
    setParamWithGesture ("keyMode", (float) mode);
}

void AmethystTuneProcessor::requestRedetect()
{
    autoKey.requestRedetect();
    if (! isAutoKeyMode())
        setKeyMode (keyModeAuto);
}

// Can be called from any thread (UI, host automation, audio thread)
void AmethystTuneProcessor::parameterChanged (const juce::String& id, float newValue)
{
    if (id == "lowLatency")
    {
        // Also when a project is loaded: re-prepare on the message thread
        pendingLatencyMode = true;
        triggerAsyncUpdate();
        return;
    }

    if (restoringState.load() || applyingAutoKey.load())
        return;

    if ((id == "key" || id == "scale") && isAutoKeyMode())
    {
        // The user picked a key by hand: stop auto detection from overriding it
        pendingSwitchToManual = true;
        triggerAsyncUpdate();
    }
    else if (id == "keyMode" && (int) newValue == keyModeAuto)
    {
        // Back to Auto: apply the current detection straight away
        pendingApplyLocked = true;
        triggerAsyncUpdate();
    }
}

void AmethystTuneProcessor::handleAsyncUpdate()
{
    if (pendingSwitchToManual.exchange (false))
        setKeyMode (keyModeManual);

    if (pendingApplyLocked.exchange (false))
        applyDetectedKey (autoKey.lockedKey.load());

    if (pendingLatencyMode.exchange (false))
        applyLatencyMode();
}

// Message thread. Switches the tuning engine between normal (~50 ms) and
// low-latency (~28 ms) mode: audio is paused for the moment it takes to
// re-prepare, then the host is told the new latency.
void AmethystTuneProcessor::applyLatencyMode()
{
    const bool low = pLowLatency->load() > 0.5f;
    if (low == engine.isLowLatency())
        return;

    if (! prepared)
    {
        engine.setLowLatency (low); // prepareToPlay() will set it up
        return;
    }

    suspendProcessing (true); // waits for a block in progress
    engine.setLowLatency (low);
    engine.prepare (currentSampleRate);
    vocalEdit.prepare (currentSampleRate, engine.getLatencySamples());
    suspendProcessing (false);
    setLatencySamples (engine.getLatencySamples());
}

/*
    State: without a note-editor take this is plain JUCE XML-in-binary (as in
    earlier versions). With a take:  'AMT1' | int32 xmlSize | XML blob |
    int64 flacSize | FLAC of the mono take. Notes live in the XML (VocalEdit).
*/
static constexpr char kStateMagic[4] = { 'A', 'M', 'T', '1' };

void AmethystTuneProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram, nullptr);
    state.setProperty ("autoKeyLocked", autoKey.lockedKey.load(), nullptr);
    state.setProperty ("autoKeyConfidence", autoKey.lockedConfidence.load(), nullptr);
    state.removeChild (state.getChildWithName ("VocalEdit"), nullptr);
    state.appendChild (vocalEdit.saveState(), nullptr);

    juce::MemoryBlock xmlBlock;
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, xmlBlock);

    const auto& flac = vocalEdit.getAudioBlob();
    if (flac.getSize() == 0)
    {
        destData = xmlBlock;
        return;
    }

    destData.reset();
    juce::MemoryOutputStream out (destData, false);
    out.write (kStateMagic, 4);
    out.writeInt ((int) xmlBlock.getSize());
    out.write (xmlBlock.getData(), xmlBlock.getSize());
    out.writeInt64 ((juce::int64) flac.getSize());
    out.write (flac.getData(), flac.getSize());
}

void AmethystTuneProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const char* bytes = static_cast<const char*> (data);
    const void* xmlData = data;
    int xmlSize = sizeInBytes;
    const void* flacData = nullptr;
    size_t flacSize = 0;

    if (sizeInBytes >= 8 && std::memcmp (bytes, kStateMagic, 4) == 0)
    {
        juce::MemoryInputStream in (data, (size_t) sizeInBytes, false);
        in.skipNextBytes (4);
        const int xs = in.readInt();
        if (xs <= 0 || 8 + (juce::int64) xs > sizeInBytes)
            return; // corrupt
        xmlData = bytes + 8;
        xmlSize = xs;
        if ((juce::int64) sizeInBytes >= 16 + (juce::int64) xs)
        {
            in.setPosition (8 + xs);
            const auto fs = in.readInt64();
            if (fs > 0 && 16 + (juce::int64) xs + fs <= (juce::int64) sizeInBytes)
            {
                flacData = bytes + 16 + xs;
                flacSize = (size_t) fs;
            }
        }
    }

    if (auto xml = getXmlFromBinary (xmlData, xmlSize))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto state = juce::ValueTree::fromXml (*xml);
            currentProgram = juce::jlimit (0, presets::kNumPresets - 1, (int) state.getProperty ("program", 0));

            auto editState = state.getChildWithName ("VocalEdit");
            state.removeChild (editState, nullptr);

            restoringState = true; // loading a project is not a manual key change
            apvts.replaceState (state);
            restoringState = false;

            autoKey.restoreLocked (juce::jlimit (-1, 23, (int) state.getProperty ("autoKeyLocked", -1)),
                                   (float) (double) state.getProperty ("autoKeyConfidence", 0.0));
            vocalEdit.restoreState (editState, flacData, flacSize);
            ++presetChangeCounter;
        }
    }
}

juce::AudioProcessorEditor* AmethystTuneProcessor::createEditor()
{
    return new AmethystTuneEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AmethystTuneProcessor();
}
