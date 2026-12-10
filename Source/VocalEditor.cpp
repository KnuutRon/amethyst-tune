#include "VocalEditor.h"
#include "EditAnalysis.h"
#include "EditRender.h"

namespace
{
    constexpr double kMaxTakeSeconds = 360.0;   // 6 minutes
    constexpr double kMinTakeSeconds = 0.25;
    constexpr int kFlacBits = 24;

    juce::MemoryBlock encodeFlac (const std::vector<float>& x, double sr)
    {
        juce::MemoryBlock block;
        juce::FlacAudioFormat flac;
        auto* stream = new juce::MemoryOutputStream (block, false);
        std::unique_ptr<juce::AudioFormatWriter> writer (
            flac.createWriterFor (stream, sr, 1, kFlacBits, {}, 0));
        if (writer == nullptr)
        {
            delete stream; // not taken over on failure
            return {};
        }
        float* chans[1] = { const_cast<float*> (x.data()) };
        const juce::AudioBuffer<float> buf (chans, 1, (int) x.size());
        writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
        writer.reset(); // flushes into 'block'
        return block;
    }

    std::shared_ptr<const std::vector<float>> decodeFlac (const juce::MemoryBlock& data, double& srOut)
    {
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::AudioFormatReader> reader (
            flac.createReaderFor (new juce::MemoryInputStream (data, false), true));
        if (reader == nullptr || reader->lengthInSamples <= 0)
            return nullptr;
        const int n = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (kMaxTakeSeconds * 200000.0));
        juce::AudioBuffer<float> buf (1, n);
        reader->read (&buf, 0, n, 0, true, false);
        srOut = reader->sampleRate;
        auto v = std::make_shared<std::vector<float>> (buf.getReadPointer (0), buf.getReadPointer (0) + n);
        return v;
    }
}

// ============================================================== undo
struct VocalEditor::SnapshotAction : public juce::UndoableAction
{
    SnapshotAction (VocalEditor& e, std::vector<edit::Note> b, std::vector<edit::Note> a)
        : ed (e), before (std::move (b)), after (std::move (a)) {}

    bool perform() override { ed.setNotesInternal (after); return true; }
    bool undo() override    { ed.setNotesInternal (before); return true; }
    int getSizeInUnits() override { return (int) (before.size() + after.size()) + 1; }

    VocalEditor& ed;
    std::vector<edit::Note> before, after;
};

// ============================================================== lifecycle
VocalEditor::VocalEditor() : juce::Thread ("Amethyst note editor")
{
    startThread (juce::Thread::Priority::low);
    startTimerHz (20); // AUTO REC housekeeping
}

VocalEditor::~VocalEditor()
{
    stopTimer();
    signalThreadShouldExit();
    notify();
    stopThread (5000);
    cancelPendingUpdate();
    undoManager.clearUndoHistory();
}

void VocalEditor::prepare (double sampleRate, int latencySamples)
{
    hostSampleRate.store (sampleRate);
    latency.store (latencySamples);
}

bool VocalEditor::sampleRateMismatch() const
{
    const double hs = hostSampleRate.load();
    return takeSampleRate > 0.0 && hs > 0.0 && std::abs (takeSampleRate - hs) > 0.5;
}

// ============================================================== recording
void VocalEditor::startRecording()
{
    autoArmed = false; // a manual take uses its own fresh buffer
    if (recording.load()) return;
    autoSession = false;
    const double sr = hostSampleRate.load() > 0.0 ? hostSampleRate.load() : 48000.0;

    std::vector<float> fresh ((size_t) (sr * kMaxTakeSeconds), 0.0f); // allocate here, not on the audio thread
    {
        const juce::SpinLock::ScopedLockType sl (captureLock);
        capture.swap (fresh);
        captureOrigin = -1;
        capturedLength = 0;
    }
    active = false;
    status = Status::recording;
    recording = true;
    sendChangeMessage();
}

void VocalEditor::stopRecording()
{
    if (! recording.exchange (false))
        return;
    autoSession = false;
    autoStartPending = false;

    std::vector<float> taken;
    int64_t origin = -1, len = 0;
    {
        const juce::SpinLock::ScopedLockType sl (captureLock); // waits for a block in progress
        taken.swap (capture);
        origin = captureOrigin;
        len = capturedLength;
    }

    const double sr = hostSampleRate.load() > 0.0 ? hostSampleRate.load() : 48000.0;
    if (origin < 0 || (double) len < kMinTakeSeconds * sr)
    {
        clearTake(); // nothing usable (host wasn't playing?)
        return;
    }

    taken.resize ((size_t) len);
    taken.shrink_to_fit();
    auto a = std::make_shared<const std::vector<float>> (std::move (taken));

    audio = a;
    track = nullptr;
    notes.clear();
    flacBlob.reset();
    takeOrigin = origin;
    takeSampleRate = sr;
    undoManager.clearUndoHistory();
    {
        const juce::ScopedLock sl (workLock);
        workAudio = a;
        workTrack = nullptr;
        workNotes.clear();
        workFlacIn.reset();
        workHasSavedNotes = false;
        workSampleRate = sr;
        workOrigin = origin;
        workGen = ++takeGen;
        analyseRequested = true;
    }
    {
        std::unique_ptr<std::vector<float>> old;
        const juce::SpinLock::ScopedLockType pl (playLock);
        std::swap (old, playBuffer);
    }
    progress = 0.0f;
    status = Status::analysing;
    notify();
    sendChangeMessage();
}

void VocalEditor::clearTake()
{
    recording = false;
    autoArmed = false;     // the capture buffer is freed below; the timer re-arms if AUTO REC is on
    autoSession = false;
    autoStartPending = false;
    {
        std::vector<float> old;
        const juce::SpinLock::ScopedLockType sl (captureLock);
        capture.swap (old);
        captureOrigin = -1;
        capturedLength = 0;
    }
    std::unique_ptr<std::vector<float>> oldPlay;
    {
        const juce::SpinLock::ScopedLockType pl (playLock);
        std::swap (oldPlay, playBuffer);
    }
    {
        const juce::ScopedLock sl (workLock);
        workAudio = nullptr;
        workTrack = nullptr;
        workNotes.clear();
        workFlacIn.reset();
        workGen = ++takeGen;
        analyseRequested = false;
        ++editVersion;
        renderedVersion = editVersion.load();
    }
    audio = nullptr;
    track = nullptr;
    notes.clear();
    flacBlob.reset();
    takeSampleRate = 0.0;
    takeOrigin = 0;
    undoManager.clearUndoHistory();
    active = false;
    status = Status::empty;
    sendChangeMessage();
}

void VocalEditor::setActive (bool shouldBeActive)
{
    active = shouldBeActive && status.load() == Status::ready;
    sendChangeMessage();
}

// ============================================================== AUTO REC
void VocalEditor::setAutoRecord (bool shouldAutoRecord)
{
    if (autoRec.exchange (shouldAutoRecord) == shouldAutoRecord)
        return;

    if (shouldAutoRecord)
    {
        if (! recording.load()) armAutoRecord();
    }
    else if (autoArmed.exchange (false) && ! recording.load())
    {
        // Free the waiting buffer. (A take the host already started still finishes normally.)
        std::vector<float> old;
        const juce::SpinLock::ScopedLockType sl (captureLock);
        if (! recording.load()) capture.swap (old);
    }
    sendChangeMessage();
}

void VocalEditor::armAutoRecord()
{
    const double sr = hostSampleRate.load() > 0.0 ? hostSampleRate.load() : 48000.0;
    std::vector<float> fresh ((size_t) (sr * kMaxTakeSeconds), 0.0f); // allocate here, not on the audio thread
    {
        const juce::SpinLock::ScopedLockType sl (captureLock);
        if (recording.load()) return; // a take started meanwhile
        capture.swap (fresh);
        captureOrigin = -1;
        capturedLength = 0;
    }
    autoArmed.store (true, std::memory_order_release);
}

void VocalEditor::timerCallback()
{
    // The audio thread started a take: switch the UI state over
    if (autoStartPending.exchange (false) && recording.load())
    {
        active = false;
        status = Status::recording;
        sendChangeMessage();
    }

    // The host stopped recording (or stopped calling us): finish the take
    if (autoSession.load() && recording.load())
    {
        const auto sinceLastBlock = juce::Time::getMillisecondCounter() - lastCaptureCallMs.load();
        if (! hostRecordingNow.load() || sinceLastBlock > 1000)
            stopRecording();
    }

    // Keep a buffer ready for the next host recording
    if (autoRec.load() && ! recording.load() && ! autoArmed.load())
        armAutoRecord();
}

int64_t VocalEditor::getPlayheadTakeSample() const
{
    return lastHostPos.load (std::memory_order_relaxed) - latency.load() - takeOrigin;
}

edit::Curves VocalEditor::getCurves() const
{
    if (track == nullptr) return {};
    return edit::computeCurves (*track, notes);
}

// ============================================================== editing
void VocalEditor::setNotesInternal (std::vector<edit::Note> v)
{
    notes = std::move (v);
    requestRender();
    sendChangeMessage();
}

void VocalEditor::requestRender()
{
    {
        const juce::ScopedLock sl (workLock);
        workNotes = notes;
        ++editVersion;
    }
    notify();
}

void VocalEditor::applyEdit (std::vector<edit::Note> newNotes, const juce::String& actionName)
{
    if (status.load() != Status::ready || newNotes == notes)
        return;
    undoManager.beginNewTransaction (actionName);
    undoManager.perform (new SnapshotAction (*this, notes, std::move (newNotes)));
}

void VocalEditor::beginLiveEdit()
{
    liveStartNotes = notes;
    inLiveEdit = true;
}

void VocalEditor::setNotesLive (std::vector<edit::Note> newNotes)
{
    if (status.load() != Status::ready || newNotes == notes)
        return;
    setNotesInternal (std::move (newNotes));
}

void VocalEditor::endLiveEdit (const juce::String& actionName)
{
    if (! inLiveEdit) return;
    inLiveEdit = false;
    if (liveStartNotes == notes) return;
    undoManager.beginNewTransaction (actionName);
    undoManager.perform (new SnapshotAction (*this, std::move (liveStartNotes), notes));
    liveStartNotes.clear();
}

std::vector<edit::Note> VocalEditor::snapToScale (std::vector<edit::Note> v, const std::vector<int>& ids,
                                                  int key, int scaleMask)
{
    for (auto& n : v)
    {
        if (! ids.empty() && std::find (ids.begin(), ids.end(), n.id) == ids.end())
            continue;
        n.pitchOffset = (float) edit::snapToScale (n.targetPitch(), key, scaleMask) - n.center;
    }
    return v;
}

std::vector<edit::Note> VocalEditor::correctAll (std::vector<edit::Note> v, int key, int scaleMask,
                                                 float pitchAmount01, float driftAmount01)
{
    pitchAmount01 = juce::jlimit (0.0f, 1.0f, pitchAmount01);
    driftAmount01 = juce::jlimit (0.0f, 1.0f, driftAmount01);
    for (auto& n : v)
    {
        const float target = (float) edit::snapToScale (n.center, key, scaleMask);
        n.pitchOffset = (target - n.center) * pitchAmount01;
        n.driftCorrection = driftAmount01;
    }
    return v;
}

// ============================================================== state
juce::ValueTree VocalEditor::saveState() const
{
    juce::ValueTree vt ("VocalEdit");
    vt.setProperty ("active", active.load(), nullptr);
    vt.setProperty ("autoRec", autoRec.load(), nullptr);
    if (flacBlob.getSize() == 0)
        return vt;

    vt.setProperty ("origin", (juce::int64) takeOrigin, nullptr);
    vt.setProperty ("sampleRate", takeSampleRate, nullptr);
    vt.setProperty ("nextId", nextNoteId, nullptr);
    for (const auto& n : notes)
    {
        juce::ValueTree c ("Note");
        c.setProperty ("id", n.id, nullptr);
        c.setProperty ("start", (juce::int64) n.start, nullptr);
        c.setProperty ("end", (juce::int64) n.end, nullptr);
        c.setProperty ("center", n.center, nullptr);
        c.setProperty ("pitch", n.pitchOffset, nullptr);
        c.setProperty ("drift", n.driftCorrection, nullptr);
        c.setProperty ("vibrato", n.vibratoCorrection, nullptr);
        c.setProperty ("formant", n.formant, nullptr);
        c.setProperty ("gain", n.gainDb, nullptr);
        if (n.muted) c.setProperty ("mute", true, nullptr);
        c.setProperty ("time", (juce::int64) n.timeOffset, nullptr);
        vt.appendChild (c, nullptr);
    }
    return vt;
}

void VocalEditor::restoreState (const juce::ValueTree& vt, const void* flacData, size_t flacSize)
{
    clearTake();
    setAutoRecord (vt.isValid() && (bool) vt.getProperty ("autoRec", false));
    if (! vt.isValid() || flacData == nullptr || flacSize == 0)
        return;

    std::vector<edit::Note> saved;
    for (const auto& c : vt)
    {
        if (! c.hasType ("Note")) continue;
        edit::Note n;
        n.id = (int) c.getProperty ("id", 0);
        n.start = (int64_t) (juce::int64) c.getProperty ("start", 0);
        n.end = (int64_t) (juce::int64) c.getProperty ("end", 0);
        n.center = (float) c.getProperty ("center", 60.0);
        n.pitchOffset = (float) c.getProperty ("pitch", 0.0);
        n.driftCorrection = (float) c.getProperty ("drift", 0.0);
        n.vibratoCorrection = (float) c.getProperty ("vibrato", 0.0);
        n.formant = (float) c.getProperty ("formant", 0.0);
        n.gainDb = (float) c.getProperty ("gain", 0.0);
        n.muted = (bool) c.getProperty ("mute", false);
        n.timeOffset = (int64_t) (juce::int64) c.getProperty ("time", 0);
        if (n.end > n.start) saved.push_back (n);
    }

    takeOrigin = (int64_t) (juce::int64) vt.getProperty ("origin", 0);
    takeSampleRate = (double) vt.getProperty ("sampleRate", 0.0);
    nextNoteId = juce::jmax (1, (int) vt.getProperty ("nextId", 1));
    for (const auto& n : saved) nextNoteId = juce::jmax (nextNoteId, n.id + 1);
    notes = saved;                         // so a save before analysis finishes keeps them
    flacBlob.replaceAll (flacData, flacSize);
    const bool wantActive = (bool) vt.getProperty ("active", false);

    {
        const juce::ScopedLock sl (workLock);
        workFlacIn = flacBlob;
        workHasSavedNotes = true;
        workSavedNotes = std::move (saved);
        workSavedNextId = nextNoteId;
        workSampleRate = takeSampleRate;
        workOrigin = takeOrigin;
        workGen = ++takeGen;
        analyseRequested = true;
    }
    restoreActive = wantActive;
    progress = 0.0f;
    status = Status::analysing;
    notify();
    sendChangeMessage();
}

// ============================================================== worker
void VocalEditor::run()
{
    while (! threadShouldExit())
    {
        bool analyse = false;
        {
            const juce::ScopedLock sl (workLock);
            analyse = analyseRequested;
            analyseRequested = false;
        }

        if (analyse)
            doAnalysis();
        else if (editVersion.load() != renderedVersion.load())
        {
            wait (25); // coalesce bursts of edits (drags)
            if (threadShouldExit()) break;
            doRender();
        }
        else
            wait (250);
    }
}

void VocalEditor::doAnalysis()
{
    std::shared_ptr<const std::vector<float>> a;
    juce::MemoryBlock flacIn;
    bool hasSaved = false;
    std::vector<edit::Note> saved;
    int savedNextId = 1;
    double sr = 0.0;
    uint32_t gen = 0;
    {
        const juce::ScopedLock sl (workLock);
        gen = workGen;
        a = workAudio;
        flacIn = workFlacIn;
        workFlacIn.reset();
        hasSaved = workHasSavedNotes;
        saved = workSavedNotes;
        savedNextId = workSavedNextId;
        sr = workSampleRate;
    }

    juce::MemoryBlock flacOut;
    if (flacIn.getSize() > 0)
    {
        double fileRate = sr;
        a = decodeFlac (flacIn, fileRate);
        if (fileRate > 0.0) sr = fileRate;
        flacOut = std::move (flacIn);
    }
    else if (a != nullptr)
    {
        flacOut = encodeFlac (*a, sr);
    }

    std::shared_ptr<const edit::PitchTrack> t;
    std::vector<edit::Note> found;
    int nextId = savedNextId;
    if (a != nullptr && ! a->empty() && sr > 0.0 && ! threadShouldExit())
    {
        auto pt = std::make_shared<edit::PitchTrack> (edit::trackPitch (a->data(), (int64_t) a->size(), sr, &progress));
        if (hasSaved)
            found = std::move (saved);
        else
        {
            nextId = 1;
            found = edit::segmentNotes (*pt, sr, nextId);
        }
        t = pt;
    }

    {
        const juce::ScopedLock rl (resultLock);
        analysisReady = true;
        resultAudio = t != nullptr ? a : nullptr;
        resultTrack = t;
        resultNotes = std::move (found);
        resultNextId = nextId;
        resultFlac = std::move (flacOut);
        resultSampleRate = sr;
        resultGen = gen;
    }
    triggerAsyncUpdate();
}

void VocalEditor::handleAsyncUpdate()
{
    std::shared_ptr<const std::vector<float>> a;
    std::shared_ptr<const edit::PitchTrack> t;
    std::vector<edit::Note> n;
    juce::MemoryBlock flac;
    int nid = 1;
    double sr = 0.0;
    uint32_t gen = 0;
    {
        const juce::ScopedLock rl (resultLock);
        if (! analysisReady) return;
        analysisReady = false;
        a = std::move (resultAudio);
        t = std::move (resultTrack);
        n = std::move (resultNotes);
        flac = std::move (resultFlac);
        nid = resultNextId;
        sr = resultSampleRate;
        gen = resultGen;
    }

    if (status.load() != Status::analysing || gen != takeGen) // cleared or re-recorded meanwhile
        return;

    if (a == nullptr || t == nullptr)
    {
        clearTake();
        return;
    }

    audio = a;
    track = t;
    takeSampleRate = sr;
    flacBlob = std::move (flac);
    nextNoteId = juce::jmax (nextNoteId, nid);
    notes = std::move (n);
    undoManager.clearUndoHistory();
    {
        const juce::ScopedLock sl (workLock);
        workAudio = a;
        workTrack = t;
        workSampleRate = sr;
    }
    status = Status::ready;
    progress = 1.0f;
    if (restoreActive.exchange (false))
        active = true;
    requestRender();
    sendChangeMessage();
}

void VocalEditor::doRender()
{
    std::shared_ptr<const std::vector<float>> a;
    std::shared_ptr<const edit::PitchTrack> t;
    std::vector<edit::Note> n;
    double sr = 0.0;
    int64_t origin = 0;
    uint32_t version = 0;
    {
        const juce::ScopedLock sl (workLock);
        a = workAudio;
        t = workTrack;
        n = workNotes;
        sr = workSampleRate;
        origin = workOrigin;
        version = editVersion.load();
    }

    std::unique_ptr<std::vector<float>> out;
    if (a != nullptr && t != nullptr && sr > 0.0)
        out = std::make_unique<std::vector<float>> (edit::render (*a, sr, *t, n));

    {
        const juce::SpinLock::ScopedLockType pl (playLock);
        std::swap (playBuffer, out);
        playOrigin = origin;
        playSampleRate = sr;
    }
    out.reset(); // the old buffer is freed here, on the worker
    renderedVersion = version;
}

bool VocalEditor::waitUntilIdle (int timeoutMs)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (juce::Time::getMillisecondCounter() < end)
    {
        handleUpdateNowIfNeeded();
        if (status.load() != Status::analysing && ! isRenderPending())
            return true;
        juce::Thread::sleep (5);
    }
    return false;
}

// ============================================================== audio thread
void VocalEditor::captureInput (const float* a, const float* b, int n, int64_t hostPos, bool playing,
                                bool hostRecording) noexcept
{
    hostRecordingNow.store (hostRecording && playing, std::memory_order_relaxed);
    lastCaptureCallMs.store (juce::Time::getMillisecondCounter(), std::memory_order_relaxed);

    if (! recording.load (std::memory_order_acquire))
    {
        // AUTO REC: the host just started recording -> capture from this block on
        // (the buffer was allocated in advance on the message thread)
        if (! (hostRecording && playing && autoRec.load (std::memory_order_relaxed)
               && autoArmed.load (std::memory_order_acquire)))
            return;
        autoArmed.store (false, std::memory_order_relaxed);
        autoSession.store (true, std::memory_order_relaxed);
        autoStartPending.store (true, std::memory_order_relaxed);
        recording.store (true, std::memory_order_release);
    }
    else if (autoSession.load (std::memory_order_relaxed) && ! hostRecording)
    {
        return; // the host stopped recording; the timer finishes the take
    }

    if (! playing || a == nullptr)
        return;
    const juce::SpinLock::ScopedTryLockType tl (captureLock);
    if (! tl.isLocked())
        return;

    if (captureOrigin < 0)
        captureOrigin = hostPos;
    const int64_t cap = (int64_t) capture.size();
    const int64_t off = hostPos - captureOrigin;
    if (off + n <= 0 || off >= cap)
        return;

    for (int i = 0; i < n; ++i)
    {
        const int64_t j = off + i;
        if (j < 0 || j >= cap) continue;
        capture[(size_t) j] = b != nullptr ? 0.5f * (a[i] + b[i]) : a[i];
    }
    capturedLength = std::max (capturedLength, std::min (cap, off + n));
}

void VocalEditor::renderOutput (float* L, float* R, int n, int64_t hostPos, bool playing) noexcept
{
    lastHostPos.store (hostPos, std::memory_order_relaxed);
    hostPlaying.store (playing, std::memory_order_relaxed);

    const bool want = active.load (std::memory_order_relaxed) && playing;
    if (! want && playMix <= 0.0f)
        return;

    const juce::SpinLock::ScopedTryLockType tl (playLock);
    if (! tl.isLocked())
        return; // the worker is swapping buffers this instant; keep the live signal

    const double hs = hostSampleRate.load (std::memory_order_relaxed);
    const float* buf = playBuffer != nullptr ? playBuffer->data() : nullptr;
    const int64_t len = playBuffer != nullptr ? (int64_t) playBuffer->size() : 0;
    const bool rateOk = hs > 0.0 && std::abs (playSampleRate - hs) < 0.5;
    const float step = hs > 0.0 ? (float) (1.0 / (0.005 * hs)) : 0.01f;
    const int64_t base = hostPos - latency.load (std::memory_order_relaxed) - playOrigin;

    for (int i = 0; i < n; ++i)
    {
        const int64_t p = base + i;
        const bool inTake = buf != nullptr && p >= 0 && p < len;
        const float target = (want && rateOk && inTake) ? 1.0f : 0.0f;
        playMix = target > playMix ? std::min (target, playMix + step) : std::max (target, playMix - step);
        if (playMix <= 0.0f) continue;

        const float y = inTake ? buf[(size_t) p] : 0.0f;
        L[i] += playMix * (y - L[i]);
        if (R != nullptr) R[i] += playMix * (y - R[i]);
    }
}
