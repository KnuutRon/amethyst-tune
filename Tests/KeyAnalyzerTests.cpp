#include <juce_core/juce_core.h>
#include "KeyAnalyzer.h"
#include "TestSignals.h"

using namespace testsignals;

class KeyAnalyzerTests : public juce::UnitTest
{
public:
    KeyAnalyzerTests() : juce::UnitTest ("Key analyzer", "AutoKey") {}

    static constexpr double fs = 48000.0;

    static void analyse (KeyAnalyzer& a, const std::vector<float>& x, double rate)
    {
        a.prepare (rate);
        for (size_t i = 0; i < x.size(); i += 512)
            a.process (x.data() + i, (int) juce::jmin<size_t> (512, x.size() - i));
    }

    void expectKey (const juce::String& label, const std::vector<float>& x, const juce::String& expected,
                    bool acceptRelative = false, double rate = fs)
    {
        beginTest (label);
        KeyAnalyzer a;
        analyse (a, x, rate);
        const int want = keyIndex (expected), got = a.getLockedKey();
        const bool ok = got == want || (acceptRelative && got == relativeOf (want));
        logMessage ("  locked " + keyName (got) + "  confidence " + juce::String (juce::roundToInt (a.getLockedConfidence() * 100)) + "%"
                    + "  alt " + keyName (a.getAlternativeKey())
                    + "  frames accepted/rejected " + juce::String (a.getAcceptedFrames()) + "/" + juce::String (a.getRejectedFrames()));
        expect (ok, "expected " + expected + (acceptRelative ? " (or relative)" : "") + ", got " + keyName (got));
    }

    void runTest() override
    {
        BeatOptions tonic2;  tonic2.barsPerChord = { 2, 1, 1, 1 };   // tonic chord held 2 bars, like most loops
        BeatOptions loud;    loud.barsPerChord = { 2, 1, 1, 1 };   loud.drums = 1.8f;
        BeatOptions noisy;   noisy.barsPerChord = { 2, 1, 1, 1 };  noisy.noise = 0.05f;
        BeatOptions slow;    slow.bpm = 90.0;

        expectKey ("C-G-Am-F with drums -> C major",            makeBeat ({ "C", "G", "Am", "F" }, 16, fs), "C major");
        expectKey ("Am-F-C-G with drums -> A minor",            makeBeat ({ "Am", "F", "C", "G" }, 20, fs, tonic2), "A minor");
        expectKey ("F#m-D-A-E with drums -> F# minor",          makeBeat ({ "F#m", "D", "A", "E" }, 20, fs, tonic2), "F# minor");
        expectKey ("Cm-Ab-Eb-Bb, loud drums -> C minor",        makeBeat ({ "Cm", "Ab", "Eb", "Bb" }, 20, fs, loud), "C minor");
        expectKey ("Dm-Bb-F-C, drums + noise -> D minor",       makeBeat ({ "Dm", "Bb", "F", "C" }, 20, fs, noisy), "D minor");
        expectKey ("Bbm-Ebm-Fm-Bbm -> Bb minor",                makeBeat ({ "Bbm", "Ebm", "Fm", "Bbm" }, 16, fs), "A# minor");
        expectKey ("E-A-E-A at 90 bpm -> E major",              makeBeat ({ "E", "A", "E", "A" }, 12, fs, slow), "E major");
        expectKey ("44.1 kHz: C-G-Am-F -> C major",             makeBeat ({ "C", "G", "Am", "F" }, 16, 44100.0), "C major", false, 44100.0);
        expectKey ("96 kHz: Am-F-C-G -> A minor",               makeBeat ({ "Am", "F", "C", "G" }, 20, 96000.0, tonic2), "A minor", false, 96000.0);

        // With every chord exactly equal, Am-F-C-G is musically the same as
        // C major (identical notes => identical autotune scale): accept either.
        expectKey ("Am-F-C-G equal bars -> A minor or C major", makeBeat ({ "Am", "F", "C", "G" }, 16, fs), "A minor", true);
        expectKey ("F#m-D-A-E equal bars -> F# minor or A major", makeBeat ({ "F#m", "D", "A", "E" }, 16, fs), "F# minor", true);

        {
            beginTest ("Hysteresis: key change switches once, no flapping");
            auto x = makeBeat ({ "C", "G", "Am", "F" }, 16, fs);
            BeatOptions o; o.seed = 5;
            const auto y = makeBeat ({ "Am", "Dm", "Am", "E" }, 24, fs, o);
            x.insert (x.end(), y.begin(), y.end());

            KeyAnalyzer a;
            a.prepare (fs);
            std::vector<int> locks;
            int k; float c;
            for (size_t i = 0; i < x.size(); i += 512)
            {
                a.process (x.data() + i, (int) juce::jmin<size_t> (512, x.size() - i));
                if (a.consumeNewLock (k, c)) locks.push_back (k);
            }
            juce::String seq;
            for (int l : locks) seq << keyName (l) << " -> ";
            logMessage ("  lock sequence: " + seq);
            expectEquals ((int) locks.size(), 2, "expected exactly C major then A minor");
            if (locks.size() == 2)
            {
                expectEquals (locks[0], keyIndex ("C major"));
                expectEquals (locks[1], keyIndex ("A minor"));
            }
        }

        {
            beginTest ("Silence does not update the history or the lock");
            KeyAnalyzer a;
            a.prepare (fs);
            const auto x = makeBeat ({ "C", "G", "Am", "F" }, 16, fs);
            a.process (x.data(), (int) x.size());
            // The first second of silence still flushes the last audio out of
            // the analysis window; after that nothing may change.
            std::vector<float> silence ((size_t) (fs * 2.0), 0.0f);
            a.process (silence.data(), (int) silence.size());
            const int before = a.getLockedKey();
            const auto chroma = a.getChroma();
            const int silentBefore = a.getSilentFrames();
            silence.assign ((size_t) (fs * 30.0), 0.0f);
            a.process (silence.data(), (int) silence.size());
            expectEquals (a.getLockedKey(), before);
            expect (a.getChroma() == chroma, "chroma history changed during silence");
            expect (a.getSilentFrames() > silentBefore + 100);
            expectEquals (before, keyIndex ("C major"));
        }

        {
            beginTest ("Re-detect clears history and finds the new key");
            KeyAnalyzer a;
            a.prepare (fs);
            const auto x = makeBeat ({ "C", "G", "Am", "F" }, 16, fs);
            a.process (x.data(), (int) x.size());
            expectEquals (a.getLockedKey(), keyIndex ("C major"));
            a.resetHistory();
            expect (a.isRelocking());
            const auto y = makeBeat ({ "F#m", "D", "A", "E" }, 20, fs, tonic2);
            a.process (y.data(), (int) y.size());
            expectEquals (a.getLockedKey(), keyIndex ("F# minor"));
            expect (! a.isRelocking());
        }

        {
            beginTest ("No lock before ~one loop of evidence");
            KeyAnalyzer a;
            a.prepare (fs);
            const auto x = makeBeat ({ "C", "G", "Am", "F" }, 3, fs); // ~5 s
            a.process (x.data(), (int) x.size());
            expectEquals (a.getLockedKey(), -1);
        }
    }
};

static KeyAnalyzerTests keyAnalyzerTests;
