#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "EditAnalysis.h"
#include "EditRender.h"
#include "AllocationCounter.h"
#include "NoteEditorView.h"

/*
    Note editor: analysis + render on a synthetic sung phrase, then the whole
    capture -> analyse -> edit -> playback path through the processor with a
    fake host playhead, undo/redo, macros, state round trip and allocation.
*/
namespace
{
    constexpr double fs = 48000.0;
    constexpr int blockSize = 512;

    struct Seg { double dur; std::function<double (double)> midi; bool voiced; };

    // Harmonic "voice" with two formant bumps; silence between segments
    std::vector<float> sing (const std::vector<Seg>& segs)
    {
        double total = 0.0;
        for (auto& s : segs) total += s.dur;
        std::vector<float> x ((size_t) (total * fs), 0.0f);
        size_t i = 0;
        double ph = 0.0;
        for (auto& s : segs)
        {
            const auto len = (size_t) (s.dur * fs);
            for (size_t k = 0; k < len && i < x.size(); ++k, ++i)
            {
                if (! s.voiced) { ph = 0.0; continue; }
                const double t = (double) k / fs;
                const double f = 440.0 * std::pow (2.0, (s.midi (t) - 69.0) / 12.0);
                ph += f / fs;
                ph -= std::floor (ph);
                const double env = std::min (1.0, t / 0.015) * std::min (1.0, (s.dur - t) / 0.015);
                double v = 0.0;
                for (int h = 1; h <= 16 && h * f < fs * 0.5; ++h)
                {
                    const double hf = h * f;
                    const double amp = 1.0 / (1.0 + std::pow ((hf - 700.0) / 300.0, 2.0))
                                     + 0.5 / (1.0 + std::pow ((hf - 1200.0) / 400.0, 2.0)) + 0.3 / h;
                    v += amp * std::sin (2.0 * juce::MathConstants<double>::pi * h * ph);
                }
                x[i] = (float) (0.12 * env * v);
            }
        }
        return x;
    }

    Seg note (double midi, double dur) { return { dur, [midi] (double) { return midi; }, true }; }
    Seg gap (double dur)                { return { dur, [] (double) { return 0.0; }, false }; }

    // Five notes: 59.7, 62.2, a drifting 64, a 65 with vibrato, then a legato 67
    std::vector<float> phrase()
    {
        return sing ({ gap (0.2), note (59.7, 0.45), gap (0.08), note (62.2, 0.40), gap (0.08),
                       { 0.5, [] (double t) { return 63.6 + 0.8 * t / 0.5; }, true }, gap (0.08),
                       { 0.6, [] (double t) { return 65.1 + 0.35 * std::sin (2.0 * juce::MathConstants<double>::pi * 5.5 * t); }, true },
                       note (67.0, 0.45), gap (0.3) });
    }

    // Normalised autocorrelation pitch with parabolic interpolation (MIDI)
    double measurePitch (const float* y, int len)
    {
        const int lo = (int) (fs / 1000.0), hi = (int) (fs / 60.0);
        std::vector<double> r ((size_t) hi + 2, 0.0);
        for (int lag = lo - 1; lag <= hi + 1; ++lag)
        {
            double a = 0, e1 = 0, e2 = 0;
            for (int i = 0; i + lag < len; ++i)
            {
                a += (double) y[i] * y[i + lag];
                e1 += (double) y[i] * y[i];
                e2 += (double) y[i + lag] * y[i + lag];
            }
            r[(size_t) lag] = a / std::sqrt (e1 * e2 + 1e-12);
        }
        double mx = 0.0;
        for (int lag = lo; lag <= hi; ++lag) mx = std::max (mx, r[(size_t) lag]);
        int best = lo;
        for (int lag = lo + 1; lag <= hi; ++lag)
            if (r[(size_t) lag] >= 0.97 * mx && r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1])
            { best = lag; break; }
        const double y0 = r[(size_t) best - 1], y1 = r[(size_t) best], y2 = r[(size_t) best + 1], den = y0 - 2 * y1 + y2;
        const double lf = best + (std::abs (den) > 1e-12 ? 0.5 * (y0 - y2) / den : 0.0);
        return 69.0 + 12.0 * std::log2 (fs / lf / 440.0);
    }

    double pitchSd (const std::vector<float>& y, int64_t a, int64_t b)
    {
        const auto t = edit::trackPitch (y.data() + a, b - a, fs);
        std::vector<double> v;
        for (int f = 0; f < t.numFrames(); ++f) if (t.voiced[(size_t) f]) v.push_back (t.midi[(size_t) f]);
        if (v.size() < 2) return 0.0;
        double m = 0; for (auto q : v) m += q; m /= (double) v.size();
        double s = 0; for (auto q : v) s += (q - m) * (q - m);
        return std::sqrt (s / (double) v.size());
    }

    struct FakePlayHead : public juce::AudioPlayHead
    {
        int64_t pos = 0;
        bool playing = false, recording = false;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setTimeInSamples (pos);
            info.setTimeInSeconds ((double) pos / fs);
            info.setIsPlaying (playing);
            info.setIsRecording (recording);
            info.setBpm (120.0);
            return info;
        }
    };
}

class NoteEditorTests : public juce::UnitTest
{
public:
    NoteEditorTests() : juce::UnitTest ("Note editor", "NoteEditor") {}

    static void prepare (AmethystTuneProcessor& p)
    {
        auto layout = p.getBusesLayout();
        layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        p.setBusesLayout (layout);
        p.setRateAndBufferSizeDetails (fs, blockSize);
        p.prepareToPlay (fs, blockSize);

        // FX off so the output is just the (edited) vocal
        for (auto id : { "doubler", "drive", "dlyMix", "revMix", "output" })
            if (auto* prm = p.apvts.getParameter (id))
                prm->setValueNotifyingHost (prm->convertTo0to1 (0.0f));
    }

    // Plays 'input' (or silence) through the processor from host position 'start';
    // returns channel 0 of the output and counts allocations on this thread.
    static std::vector<float> play (AmethystTuneProcessor& p, FakePlayHead& ph, int64_t start, int64_t length,
                                    const std::vector<float>* input, long& allocations)
    {
        juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
        juce::MidiBuffer midi;
        std::vector<float> out ((size_t) length, 0.0f);
        ph.playing = true;
        allocations = 0;
        for (int64_t pos = 0; pos < length; pos += blockSize)
        {
            const int n = (int) std::min<int64_t> (blockSize, length - pos);
            buf.setSize (buf.getNumChannels(), n, false, false, true);
            buf.clear();
            if (input != nullptr)
                for (int i = 0; i < n; ++i)
                {
                    const auto j = (size_t) (pos + i);
                    const float v = j < input->size() ? (*input)[j] : 0.0f;
                    for (int ch = 0; ch < juce::jmin (2, buf.getNumChannels()); ++ch) buf.setSample (ch, i, v);
                }
            ph.pos = start + pos;
            {
                alloccount::Scoped counter;
                p.processBlock (buf, midi);
                allocations += counter.get();
            }
            for (int i = 0; i < n; ++i) out[(size_t) (pos + i)] = buf.getSample (0, i);
        }
        ph.playing = false;
        return out;
    }

    void runTest() override
    {
        const auto x = phrase();
        const double expectedCenters[] = { 59.7, 62.2, 64.0, 65.1, 67.0 };

        // ------------------------------------------------------------ model
        beginTest ("Analysis splits the phrase into notes at the right pitches");
        auto track = edit::trackPitch (x.data(), (int64_t) x.size(), fs);
        int nextId = 1;
        const auto notes = edit::segmentNotes (track, fs, nextId);
        expectEquals ((int) notes.size(), 5);
        if (notes.size() == 5)
            for (size_t i = 0; i < 5; ++i)
                expectWithinAbsoluteError ((double) notes[i].center, expectedCenters[i], 0.2,
                                           "note " + juce::String ((int) i + 1));
        if (notes.size() != 5) return;

        auto mid = [] (const edit::Note& n) { return (int64_t) ((n.start + n.end) / 2 - (int64_t) (0.1 * fs)); };
        const int win = (int) (0.2 * fs);

        beginTest ("Render: no edits leaves the audio bit-identical");
        {
            const auto y = edit::render (x, fs, track, notes);
            float maxDiff = 0.0f;
            for (size_t i = 0; i < x.size(); ++i) maxDiff = std::max (maxDiff, std::abs (y[i] - x[i]));
            expectEquals (maxDiff, 0.0f);
        }

        beginTest ("Mute silences a note; deleting a note plays it exactly as recorded");
        {
            auto m = notes;
            m[1].muted = true;
            const auto y = edit::render (x, fs, track, m);
            const auto& n1 = notes[1];
            const int64_t fadeLen = (int64_t) (0.005 * fs);
            float inside = 0.0f, outside = 0.0f;
            for (int64_t i = n1.start + fadeLen; i < n1.end - fadeLen; ++i) inside = std::max (inside, std::abs (y[(size_t) i]));
            for (size_t i = 0; i < x.size(); ++i)
                if ((int64_t) i < n1.start || (int64_t) i >= n1.end) outside = std::max (outside, std::abs (y[i] - x[i]));
            expectLessThan (inside, 1.0e-6f, "muted note is silent");
            expectEquals (outside, 0.0f, "the other notes are untouched");

            // An edited note, then deleted: its audio is the original again
            auto d = notes;
            d[1].pitchOffset = 2.0f;
            d.erase (d.begin() + 1);
            const auto z = edit::render (x, fs, track, d);
            float diff = 0.0f;
            for (int64_t i = n1.start; i < n1.end; ++i) diff = std::max (diff, std::abs (z[(size_t) i] - x[(size_t) i]));
            expectEquals (diff, 0.0f, "deleted note plays as recorded");
        }

        beginTest ("Render: pitch move, formant, drift, vibrato, gain, timing");
        {
            auto e = notes; e[1].pitchOffset = 2.0f;
            auto y = edit::render (x, fs, track, e);
            expectWithinAbsoluteError (measurePitch (y.data() + mid (notes[1]), win), 64.2, 0.05, "pitch +2");
            float d = 0.0f;
            for (int64_t i = mid (notes[0]); i < mid (notes[0]) + win; ++i) d = std::max (d, std::abs (y[(size_t) i] - x[(size_t) i]));
            expectEquals (d, 0.0f, "neighbour note untouched");

            e = notes; e[1].formant = 3.0f;
            y = edit::render (x, fs, track, e);
            expectWithinAbsoluteError (measurePitch (y.data() + mid (notes[1]), win), 62.2, 0.05, "formant keeps pitch");

            e = notes; e[2].driftCorrection = 1.0f;
            y = edit::render (x, fs, track, e);
            const auto a = notes[2].start + 2400, b = notes[2].end - 2400;
            expectLessThan (pitchSd (y, a, b), 0.35 * pitchSd (x, a, b), "drift flattened");

            e = notes; e[3].driftCorrection = 1.0f; e[3].vibratoCorrection = 1.0f;
            y = edit::render (x, fs, track, e);
            const auto c = notes[3].start + 2400, dd = notes[3].end - 2400;
            expectLessThan (pitchSd (y, c, dd), 0.35 * pitchSd (x, c, dd), "vibrato straightened");

            e = notes; e[0].gainDb = -6.0f;
            y = edit::render (x, fs, track, e);
            double e0 = 0, e1 = 0;
            for (int64_t i = mid (notes[0]); i < mid (notes[0]) + win; ++i) { e0 += x[(size_t) i] * x[(size_t) i]; e1 += y[(size_t) i] * y[(size_t) i]; }
            expectWithinAbsoluteError (10.0 * std::log10 (e1 / e0), -6.0, 0.2, "gain");

            const auto off = (int64_t) (0.06 * fs);
            e = notes; e[1].timeOffset = off;
            y = edit::render (x, fs, track, e);
            double head = 0, headOrig = 0;
            for (int64_t i = notes[1].start + 200; i < notes[1].start + off - 200; ++i)
            { head += y[(size_t) i] * y[(size_t) i]; headOrig += x[(size_t) i] * x[(size_t) i]; }
            expectLessThan (head, 0.05 * headOrig, "old position cleared");
            float moved = 0.0f;
            const auto s = notes[1].start + off + (int64_t) (0.1 * fs);
            for (int64_t i = 0; i < (int64_t) (0.15 * fs); ++i)
                moved = std::max (moved, std::abs (y[(size_t) (s + i)] - x[(size_t) (s - off + i)]));
            expectLessThan (moved, 1.0e-6f, "moved audio is the original note");
        }

        beginTest ("Split keeps each half at the note's target pitch");
        {
            auto e = notes;
            e[2].pitchOffset = 1.0f;
            const float target = e[2].targetPitch();
            int nid = nextId;
            expect (edit::splitNote (e, e[2].id, e[2].start + e[2].length() / 2, track, nid, (int64_t) (0.04 * fs)));
            expectEquals ((int) e.size(), 6);
            expectWithinAbsoluteError (e[2].targetPitch(), target, 0.001f);
            expectWithinAbsoluteError (e[3].targetPitch(), target, 0.001f);
            expect (e[2].end == e[3].start && e[2].id != e[3].id);

            beginTest ("Merge joins neighbouring notes and keeps the first note's target pitch");
            const auto firstId = e[2].id;
            expect (edit::mergeNotes (e, { e[3].id, e[2].id }, track), "merge the two halves back");
            expectEquals ((int) e.size(), 5);
            expect (e[2].id == firstId, "merged note keeps the first id");
            expect (e[2].start == notes[2].start && e[2].end == notes[2].end, "spans both halves");
            expectWithinAbsoluteError (e[2].targetPitch(), target, 0.001f);
            expect (std::abs (e[2].center - notes[2].center) < 0.15f, "center re-measured over the whole note");

            // Notes 1 and 2 are neighbours (only a gap between): allowed
            auto g = notes;
            expect (edit::mergeNotes (g, { g[1].id, g[2].id }, track));
            expectEquals ((int) g.size(), 4);
            expect (g[1].start == notes[1].start && g[1].end == notes[2].end);

            // Notes 0 and 2 have note 1 in between: refused, nothing changes
            auto h = notes;
            expect (! edit::mergeNotes (h, { h[0].id, h[2].id }, track));
            expect (h == notes, "unchanged after a refused merge");
            expect (! edit::mergeNotes (h, { h[0].id }, track), "one note can't be merged");
        }

        beginTest ("Correct All / Snap to scale use the key and scale");
        {
            const int cMajor = scales::kScales[1].mask;
            auto c = VocalEditor::correctAll (notes, 0, cMajor, 1.0f, 0.5f);
            expectWithinAbsoluteError (c[0].targetPitch(), 60.0f, 0.001f);  // 59.7 -> C
            expectWithinAbsoluteError (c[1].targetPitch(), 62.0f, 0.001f);  // 62.2 -> D
            expectWithinAbsoluteError (c[0].driftCorrection, 0.5f, 0.001f);
            auto h = VocalEditor::correctAll (notes, 0, cMajor, 0.5f, 0.0f);
            expectWithinAbsoluteError (h[0].pitchOffset, 0.5f * (60.0f - notes[0].center), 0.001f);
            auto s = VocalEditor::snapToScale (notes, { notes[1].id }, 0, cMajor);
            expectWithinAbsoluteError (s[1].targetPitch(), 62.0f, 0.001f);
            expectEquals (s[0].pitchOffset, 0.0f, "unselected note left alone");
        }

        // ------------------------------------------------------------ processor
        const int64_t origin = (int64_t) (3.0 * fs); // the vocal clip starts at 3 s in the song
        juce::MemoryBlock savedState;
        std::vector<edit::Note> savedNotes;
        {
            AmethystTuneProcessor p;
            FakePlayHead ph;
            p.setPlayHead (&ph);
            prepare (p);
            auto& ve = p.getVocalEditor();
            long allocs = 0;

            beginTest ("Capture: recording through processBlock doesn't allocate");
            ve.startRecording();
            expect (ve.getStatus() == VocalEditor::Status::recording);
            play (p, ph, origin, (int64_t) x.size(), &x, allocs);
            expectEquals ((int) allocs, 0, "allocations while recording");
            ve.stopRecording();
            expect (ve.waitUntilIdle (30000), "analysis finished");
            expect (ve.hasTake());
            expect (ve.getOrigin() == origin, "take starts where playback started");
            expect (std::abs (ve.getTakeLength() - (int64_t) x.size()) < blockSize);
            expectEquals ((int) ve.getNotes().size(), 5, "notes found in the captured take");
            if (ve.getNotes().size() != 5) return;

            beginTest ("Undo / redo of edits and drags");
            auto e = ve.getNotes();
            e[1].pitchOffset = 2.0f;
            ve.applyEdit (e, "Move pitch");
            expect (ve.canUndo());
            ve.undo();
            expectEquals (ve.getNotes()[1].pitchOffset, 0.0f);
            ve.redo();
            expectEquals (ve.getNotes()[1].pitchOffset, 2.0f);

            ve.beginLiveEdit();
            for (int step = 1; step <= 5; ++step)
            {
                auto d = ve.getNotes();
                d[0].gainDb = -1.0f * (float) step;
                ve.setNotesLive (d);
            }
            ve.endLiveEdit ("Gain");
            expectEquals (ve.getNotes()[0].gainDb, -5.0f);
            ve.undo(); // the whole drag is one step
            expectEquals (ve.getNotes()[0].gainDb, 0.0f);
            expectEquals (ve.getNotes()[1].pitchOffset, 2.0f, "earlier edit still there");

            beginTest ("Playback: the edited take replaces the output, in time, without allocating");
            expect (ve.waitUntilIdle (30000), "render finished");
            ve.setActive (true);
            const int latency = p.getLatencySamples();
            // The host plays 'latency' samples early so the output lines up on the timeline
            const auto y = play (p, ph, origin + latency, (int64_t) x.size(), nullptr, allocs);
            expectEquals ((int) allocs, 0, "allocations during playback");
            const auto& n1 = ve.getNotes()[1];
            expectWithinAbsoluteError (measurePitch (y.data() + mid (n1), win), 64.2, 0.06, "edited note plays +2 st");
            const auto& n0 = ve.getNotes()[0];
            expectWithinAbsoluteError (measurePitch (y.data() + mid (n0), win), 59.7, 0.06, "unedited note as sung");
            float err = 0.0f;
            for (int64_t i = mid (n0); i < mid (n0) + win; ++i) err = std::max (err, std::abs (y[(size_t) i] - x[(size_t) i]));
            expectLessThan (err, 1.0e-4f, "sample-aligned with the timeline");

            ve.setActive (false);
            const auto live = play (p, ph, origin + latency, (int64_t) (0.5 * fs), nullptr, allocs);
            float peak = 0.0f;
            for (int64_t i = (int64_t) (0.05 * fs); i < (int64_t) live.size(); ++i) peak = std::max (peak, std::abs (live[(size_t) i]));
            expectLessThan (peak, 1.0e-3f, "EDIT off: the live path plays again (silent input)");

            beginTest ("State: save");
            ve.setActive (true);
            p.getStateInformation (savedState);
            savedNotes = ve.getNotes();
            expect (savedState.getSize() > 16 && std::memcmp (savedState.getData(), "AMT1", 4) == 0);
            p.setPlayHead (nullptr);
        }

        beginTest ("State: load restores the take, notes and edits");
        {
            AmethystTuneProcessor p2;
            prepare (p2);
            p2.setStateInformation (savedState.getData(), (int) savedState.getSize());
            auto& ve = p2.getVocalEditor();
            expect (ve.waitUntilIdle (30000));
            expect (ve.hasTake());
            expect (ve.getOrigin() == origin);
            expect (std::abs (ve.getTakeLength() - (int64_t) x.size()) < blockSize);
            expect (ve.isActive(), "EDIT state restored");
            expectEquals ((int) ve.getNotes().size(), (int) savedNotes.size());
            bool same = ve.getNotes().size() == savedNotes.size();
            for (size_t i = 0; same && i < savedNotes.size(); ++i)
                same = ve.getNotes()[i].id == savedNotes[i].id && ve.getNotes()[i].start == savedNotes[i].start
                    && std::abs (ve.getNotes()[i].pitchOffset - savedNotes[i].pitchOffset) < 1.0e-4f;
            expect (same, "notes and edits identical");

            // A project saved again before/after loading keeps the take
            juce::MemoryBlock again;
            p2.getStateInformation (again);
            expect (again.getSize() > 16 && std::memcmp (again.getData(), "AMT1", 4) == 0);
        }

        beginTest ("State: without a take the format stays plain XML (older versions can read it)");
        {
            AmethystTuneProcessor p3;
            prepare (p3);
            juce::MemoryBlock plain;
            p3.getStateInformation (plain);
            expect (plain.getSize() > 8 && std::memcmp (plain.getData(), "AMT1", 4) != 0);
            AmethystTuneProcessor p4;
            prepare (p4);
            p4.setStateInformation (plain.getData(), (int) plain.getSize());
            expect (p4.getVocalEditor().getStatus() == VocalEditor::Status::empty);
        }

        beginTest ("AUTO REC: recording in the host captures a take that lines up with it, without allocating");
        {
            auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
            AmethystTuneProcessor p;
            FakePlayHead ph;
            p.setPlayHead (&ph);
            prepare (p);
            auto& ve = p.getVocalEditor();
            long allocs = 0;

            ve.setAutoRecord (true);
            expect (ve.isAutoRecord());
            expect (ve.getStatus() == VocalEditor::Status::empty);

            // Host plays without recording: nothing is captured
            play (p, ph, 0, (int64_t) (0.5 * fs), &x, allocs);
            pump (150);
            expect (ve.getStatus() == VocalEditor::Status::empty, "playing alone doesn't record");

            // Host records from 'origin'
            ph.recording = true;
            play (p, ph, origin, (int64_t) x.size(), &x, allocs);
            expectEquals ((int) allocs, 0, "allocations while AUTO REC captures");
            pump (150);
            expect (ve.getStatus() == VocalEditor::Status::recording, "the take started with the host");
            expect (ve.isAutoSession());

            // Host stops: one more (stopped) block, then the timer finishes the take
            ph.recording = false;
            {
                juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
                juce::MidiBuffer midi;
                buf.clear();
                p.processBlock (buf, midi);
            }
            pump (250);
            expect (ve.waitUntilIdle (30000), "analysis finished");
            expect (ve.hasTake());
            expect (ve.getOrigin() == origin, "take lines up with where the host recorded");
            expectEquals ((int) ve.getNotes().size(), 5, "notes found in the auto take");

            // The next host recording replaces the take (AUTO REC re-armed itself)
            const int64_t origin2 = origin + (int64_t) (10.0 * fs);
            pump (150);
            ph.recording = true;
            play (p, ph, origin2, (int64_t) x.size(), &x, allocs);
            expectEquals ((int) allocs, 0, "allocations on the second AUTO REC take");
            ph.recording = false;
            {
                juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
                juce::MidiBuffer midi;
                buf.clear();
                p.processBlock (buf, midi);
            }
            pump (250);
            expect (ve.waitUntilIdle (30000));
            expect (ve.getOrigin() == origin2, "second recording replaced the take");

            // The setting is saved with the project
            juce::MemoryBlock st;
            p.getStateInformation (st);
            AmethystTuneProcessor q;
            prepare (q);
            q.setStateInformation (st.getData(), (int) st.getSize());
            expect (q.getVocalEditor().isAutoRecord(), "AUTO REC restored");
            expect (q.getVocalEditor().waitUntilIdle (30000));
            p.setPlayHead (nullptr);
        }

        beginTest ("Drawing a 3-minute take while the song plays stays fast (the UI must not freeze)");
        {
            AmethystTuneProcessor p;
            prepare (p);
            auto& ve = p.getVocalEditor();

            // ~3 minutes of singing, captured straight into the editor
            std::vector<float> song;
            while ((double) song.size() < 180.0 * fs) song.insert (song.end(), x.begin(), x.end());
            ve.startRecording();
            for (size_t pos = 0; pos < song.size(); pos += 4096)
            {
                const int n = (int) std::min<size_t> (4096, song.size() - pos);
                ve.captureInput (song.data() + pos, nullptr, n, (int64_t) pos, true, false);
            }
            ve.stopRecording();
            expect (ve.waitUntilIdle (180000), "analysis of the long take finished");
            expect (ve.getNotes().size() > 200, "a long take has many notes");

            NoteRoll roll (p, ve);
            roll.setSize (1290, 620);
            roll.refresh(); // fits the whole take in view, like opening the editor

            // The host is playing in the middle of the take
            float dummy[1] = { 0.0f };
            const int64_t mid = (int64_t) (90.0 * fs);
            ve.renderOutput (dummy, nullptr, 1, mid, true);
            roll.updatePlayhead();

            juce::Image img (juce::Image::RGB, roll.getWidth(), roll.getHeight(), true);
            auto timeMs = [&] (std::function<void (juce::Graphics&)> clip)
            {
                double best = 1.0e9;
                for (int i = 0; i < 4; ++i)
                {
                    juce::Graphics g (img);
                    clip (g);
                    const auto t0 = juce::Time::getMillisecondCounterHiRes();
                    roll.paintEntireComponent (g, false);
                    best = std::min (best, juce::Time::getMillisecondCounterHiRes() - t0);
                }
                return best;
            };

            const double full = timeMs ([] (juce::Graphics&) {});
            const auto strip = roll.getPlayheadRepaintArea();
            expect (! strip.isEmpty(), "the playhead is on screen");
            expect (strip.getWidth() < 40, "only a thin strip is redrawn for the playhead");
            const double playhead = timeMs ([strip] (juce::Graphics& g) { g.reduceClipRegion (strip); });
            logMessage ("  full redraw " + juce::String (full, 1) + " ms, playhead strip "
                        + juce::String (playhead, 1) + " ms (Debug build)");
            expect (full < 25.0, "full redraw of a 3-minute take: " + juce::String (full, 1) + " ms");
            expect (playhead < 8.0, "playhead redraw: " + juce::String (playhead, 1) + " ms");
        }
    }
};

static NoteEditorTests noteEditorTests;
