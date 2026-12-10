#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <vector>
#include "EditModel.h"

/*
    Note editor back end (capture / transfer mode).

      1. REC:   while the host plays, the dry vocal input is written into a
                preallocated mono buffer at (host position - origin).
      2. STOP:  a worker thread tracks the pitch, splits it into notes and
                FLAC-encodes the take for the project file.
      3. EDIT:  the UI changes notes through applyEdit() (undoable). Every
                change bumps a version; the worker re-renders the whole take
                offline (PSOLA, see EditRender.h) and swaps the result in.
      4. PLAY:  with the editor active, the plugin output inside the take is
                replaced by rendered[(hostPos - latency) - origin], so the
                result lines up on the timeline after the host's latency
                compensation. Outside the take the live engine plays as normal.

    Threads:
      audio thread   captureInput / renderOutput - try-locks only, no allocation
      message thread everything else (notes, undo, UI)
      worker thread  analysis, FLAC encode/decode, rendering

    AUTO REC: when on, a capture buffer is kept ready and the audio thread
    starts capturing in the first block where the host is recording, so the
    take always lines up with the clip the host records. A message-thread
    timer finishes the take when the host stops recording.
*/
class VocalEditor : public juce::ChangeBroadcaster,
                    private juce::Thread,
                    private juce::AsyncUpdater,
                    private juce::Timer
{
public:
    enum class Status { empty, recording, analysing, ready };

    VocalEditor();
    ~VocalEditor() override;

    // From prepareToPlay (not the audio thread)
    void prepare (double sampleRate, int latencySamples);

    // ---- message thread ------------------------------------------------------
    void startRecording();
    void stopRecording();
    void clearTake();
    void setActive (bool shouldBeActive);

    // AUTO REC: record a take automatically whenever the host records
    void setAutoRecord (bool shouldAutoRecord);
    bool isAutoRecord() const          { return autoRec.load(); }
    bool isAutoSession() const         { return autoSession.load(); } // current take was started by the host
    bool isActive() const              { return active.load(); }
    Status getStatus() const           { return status.load(); }
    float getProgress() const          { return progress.load(); }
    bool hasTake() const               { return status.load() == Status::ready; }

    // The take was recorded at a different sample rate than the host now runs at
    bool sampleRateMismatch() const;
    double getTakeSampleRate() const   { return takeSampleRate; }
    int64_t getTakeLength() const      { return audio != nullptr ? (int64_t) audio->size() : 0; }
    int64_t getOrigin() const          { return takeOrigin; }

    std::shared_ptr<const std::vector<float>> getAudio() const { return audio; }
    std::shared_ptr<const edit::PitchTrack> getTrack() const   { return track; }
    const std::vector<edit::Note>& getNotes() const            { return notes; }
    edit::Curves getCurves() const;   // for drawing the edited pitch curve

    // Undoable edit: replaces the note list in one step
    void applyEdit (std::vector<edit::Note> newNotes, const juce::String& actionName);

    // Drags: beginLiveEdit(), any number of setNotesLive(), endLiveEdit()
    // -> one undo step from the state at beginLiveEdit()
    void beginLiveEdit();
    void setNotesLive (std::vector<edit::Note> newNotes);
    void endLiveEdit (const juce::String& actionName);

    bool undo() { return undoManager.undo(); }
    bool redo() { return undoManager.redo(); }
    bool canUndo() const { return undoManager.canUndo(); }
    bool canRedo() const { return undoManager.canRedo(); }

    int allocateNoteId() { return nextNoteId++; }
    int& nextIdRef()     { return nextNoteId; }

    // Playhead in take samples (for the UI), and whether the host is playing
    int64_t getPlayheadTakeSample() const;
    bool isHostPlaying() const { return hostPlaying.load (std::memory_order_relaxed); }

    // Version counter of the rendered audio (UI can show "rendering…")
    bool isRenderPending() const { return renderedVersion.load() != editVersion.load(); }

    // ---- macros (pure functions, used by the UI and tests) --------------------
    static std::vector<edit::Note> snapToScale (std::vector<edit::Note> v, const std::vector<int>& ids,
                                                int key, int scaleMask);
    static std::vector<edit::Note> correctAll (std::vector<edit::Note> v, int key, int scaleMask,
                                               float pitchAmount01, float driftAmount01);

    // ---- state ----------------------------------------------------------------
    juce::ValueTree saveState() const;                // notes + take info (no audio)
    const juce::MemoryBlock& getAudioBlob() const { return flacBlob; } // FLAC of the take
    void restoreState (const juce::ValueTree& vt, const void* flacData, size_t flacSize);

    // Tests: wait for the worker and deliver its results on this thread
    bool waitUntilIdle (int timeoutMs);

    // ---- audio thread ---------------------------------------------------------
    void captureInput (const float* a, const float* b, int n, int64_t hostPos, bool playing,
                       bool hostRecording = false) noexcept;
    void renderOutput (float* L, float* R, int n, int64_t hostPos, bool playing) noexcept;

private:
    struct SnapshotAction;
    void setNotesInternal (std::vector<edit::Note> v);
    void requestRender();
    void run() override;
    void handleAsyncUpdate() override;
    void doAnalysis();
    void doRender();
    void timerCallback() override;   // AUTO REC start/stop/arm (message thread)
    void armAutoRecord();

    // configuration
    std::atomic<double> hostSampleRate { 0.0 };
    std::atomic<int> latency { 0 };

    // status
    std::atomic<Status> status { Status::empty };
    std::atomic<bool> active { false };
    std::atomic<float> progress { 0.0f };

    // capture (audio thread writes under captureLock)
    juce::SpinLock captureLock;
    std::vector<float> capture;
    std::atomic<bool> recording { false };
    int64_t captureOrigin = -1;
    int64_t capturedLength = 0;

    // take (message thread; the worker reads copies under workLock)
    std::shared_ptr<const std::vector<float>> audio;
    std::shared_ptr<const edit::PitchTrack> track;
    double takeSampleRate = 0.0;
    int64_t takeOrigin = 0;
    juce::MemoryBlock flacBlob;

    // notes (message thread)
    std::vector<edit::Note> notes, liveStartNotes;
    bool inLiveEdit = false;
    int nextNoteId = 1;
    juce::UndoManager undoManager { 200000, 60 };

    // worker hand-off
    juce::CriticalSection workLock;
    bool analyseRequested = false;
    std::shared_ptr<const std::vector<float>> workAudio;
    std::shared_ptr<const edit::PitchTrack> workTrack;
    std::vector<edit::Note> workNotes;
    double workSampleRate = 0.0;
    int64_t workOrigin = 0;
    uint32_t workGen = 0;                // take generation the hand-off belongs to
    juce::MemoryBlock workFlacIn;       // restore: decode this
    bool workHasSavedNotes = false;     // restore: keep these notes instead of segmenting
    std::vector<edit::Note> workSavedNotes;
    int workSavedNextId = 1;
    std::atomic<uint32_t> editVersion { 0 }, renderedVersion { 0 };

    // results from the worker for the message thread
    juce::CriticalSection resultLock;
    bool analysisReady = false;
    std::shared_ptr<const std::vector<float>> resultAudio;
    std::shared_ptr<const edit::PitchTrack> resultTrack;
    std::vector<edit::Note> resultNotes;
    int resultNextId = 1;
    juce::MemoryBlock resultFlac;
    double resultSampleRate = 0.0;
    uint32_t resultGen = 0;
    uint32_t takeGen = 0;                // message thread: bumped for every new/cleared take
    std::atomic<bool> restoreActive { false };
    std::atomic<bool> workerBusy { false };

    // playback (audio thread reads under playLock)
    juce::SpinLock playLock;
    std::unique_ptr<std::vector<float>> playBuffer;
    int64_t playOrigin = 0;
    double playSampleRate = 0.0;
    float playMix = 0.0f;

    std::atomic<int64_t> lastHostPos { 0 };
    std::atomic<bool> hostPlaying { false };

    // AUTO REC
    std::atomic<bool> autoRec { false };          // user setting
    std::atomic<bool> autoArmed { false };        // capture buffer is ready for the next host recording
    std::atomic<bool> autoSession { false };      // the running capture was started by the host
    std::atomic<bool> autoStartPending { false }; // audio thread started a take; UI state not updated yet
    std::atomic<bool> hostRecordingNow { false };
    std::atomic<juce::uint32> lastCaptureCallMs { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalEditor)
};
