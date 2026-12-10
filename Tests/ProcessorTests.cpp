#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "AllocationCounter.h"
#include "TestSignals.h"

using namespace testsignals;

class ProcessorTests : public juce::UnitTest
{
public:
    ProcessorTests() : juce::UnitTest ("Processor", "AutoKey") {}

    static constexpr double fs = 48000.0;
    static constexpr int blockSize = 512;

    static void pump (int ms)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
    }

    // Main stereo in/out + stereo sidechain -> 4 input channels
    static void prepare (AmethystTuneProcessor& p)
    {
        auto layout = p.getBusesLayout();
        layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        if (layout.inputBuses.size() > 1)
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::stereo();
        p.setBusesLayout (layout);
        p.setRateAndBufferSizeDetails (fs, blockSize);
        p.prepareToPlay (fs, blockSize);
    }

    // Runs 'beat' through the sidechain (vocal input gets a quiet sine) in
    // real blocks, pausing so the analysis thread can keep up with the FIFO.
    static void feed (AmethystTuneProcessor& p, const std::vector<float>& beat, bool beatOnSidechain = true)
    {
        juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
        juce::MidiBuffer midi;
        size_t pos = 0;
        int blocks = 0;
        while (pos < beat.size())
        {
            const int n = (int) std::min<size_t> (blockSize, beat.size() - pos);
            buf.setSize (buf.getNumChannels(), n, false, false, true);
            buf.clear();
            for (int i = 0; i < n; ++i)
            {
                const float vocal = 0.05f * std::sin (2.0f * juce::MathConstants<float>::pi * 220.0f * (float) (pos + (size_t) i) / (float) fs);
                const float b = beat[pos + (size_t) i];
                buf.setSample (0, i, beatOnSidechain ? vocal : b);
                buf.setSample (1, i, beatOnSidechain ? vocal : b);
                if (buf.getNumChannels() >= 4)
                {
                    buf.setSample (2, i, beatOnSidechain ? b : 0.0f);
                    buf.setSample (3, i, beatOnSidechain ? b : 0.0f);
                }
            }
            p.processBlock (buf, midi);
            pos += (size_t) n;
            if (++blocks % 90 == 0) pump (15); // ~1 s of audio, then let the thread drain the FIFO
        }
    }

    static bool waitFor (std::function<bool()> cond, int timeoutMs = 8000)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        while (juce::Time::getMillisecondCounter() < end)
        {
            if (cond()) return true;
            pump (20);
        }
        return cond();
    }

    void runTest() override
    {
        {
            beginTest ("Sidechain bus is exposed and accepted");
            AmethystTuneProcessor p;
            expectEquals (p.getBusCount (true), 2);
            expect (p.getBus (true, 1)->getName() == "Sidechain");
            auto layout = p.getBusesLayout();
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::stereo();
            expect (p.checkBusesLayoutSupported (layout));
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::mono();
            expect (p.checkBusesLayoutSupported (layout));
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::disabled();
            expect (p.checkBusesLayoutSupported (layout));
            layout.inputBuses.getReference (1) = juce::AudioChannelSet::create5point1();
            expect (! p.checkBusesLayoutSupported (layout));
        }

        {
            beginTest ("processBlock() does not allocate (sidechain active, all FX on)");
            AmethystTuneProcessor p;
            prepare (p);
            for (auto* id : { "doubler", "drive", "dlyMix", "revMix" })
                if (auto* prm = p.apvts.getParameter (id))
                    prm->setValueNotifyingHost (0.6f);

            const auto beat = makeBeat ({ "C", "G", "Am", "F" }, 4, fs);
            juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
            juce::MidiBuffer midi;

            // Warm-up block outside the counter (first-call lazy init in the host side of things)
            buf.clear();
            p.processBlock (buf, midi);

            long allocations = 0;
            for (size_t pos = 0; pos + blockSize <= beat.size(); pos += blockSize)
            {
                for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                    buf.copyFrom (ch, 0, beat.data() + pos, blockSize);
                alloccount::Scoped counter;
                p.processBlock (buf, midi);
                allocations += counter.get();
            }
            expectEquals ((int) allocations, 0, "processBlock allocated memory");

            // Also with the sidechain silent (vocal fallback path) and mono sidechain data
            buf.clear();
            long fallbackAllocations = 0;
            {
                alloccount::Scoped counter;
                for (int i = 0; i < 300; ++i) p.processBlock (buf, midi);
                fallbackAllocations = counter.get();
            } // check after the scope: expectEquals builds Strings (heap) itself
            expectEquals ((int) fallbackAllocations, 0, "processBlock allocated memory (fallback path)");
        }

        {
            beginTest ("Silent sidechain falls back to the vocal after 2 s");
            AmethystTuneProcessor p;
            prepare (p);
            const auto beat = makeBeat ({ "C", "G", "Am", "F" }, 2, fs);
            feed (p, beat, true);
            expect (p.analysingSidechain.load(), "should analyse the sidechain while it has signal");
            expect (p.sidechainHasSignal.load());

            std::vector<float> silence ((size_t) (fs * 1.5), 0.0f);
            feed (p, silence, true);
            expect (p.analysingSidechain.load(), "should still wait (< 2 s of silence)");
            expect (! p.sidechainHasSignal.load());

            feed (p, silence, true);
            expect (! p.analysingSidechain.load(), "should fall back to the vocal input after > 2 s");
        }

        {
            beginTest ("End to end: beat on sidechain sets Key + Scale automatically (Auto mode)");
            AmethystTuneProcessor p;
            prepare (p);
            expect (p.isAutoKeyMode());
            BeatOptions o; o.barsPerChord = { 2, 1, 1, 1 };
            feed (p, makeBeat ({ "F#m", "D", "A", "E" }, 20, fs, o));
            const bool locked = waitFor ([&] { return p.getAutoKey().lockedKey.load() == keyIndex ("F# minor"); });
            expect (locked, "detected " + keyName (p.getAutoKey().lockedKey.load()));
            const bool applied = waitFor ([&] { return (int) p.apvts.getRawParameterValue ("key")->load() == 6; });
            expect (applied, "Key parameter was not set to F#");
            expectEquals ((int) p.apvts.getRawParameterValue ("scale")->load(), 2, "Scale should be Minor");
            expect (p.isAutoKeyMode(), "auto apply must not flip the mode to Manual");
        }

        {
            beginTest ("Changing Key by hand switches to Manual; detection no longer overrides it");
            AmethystTuneProcessor p;
            prepare (p);
            auto* key = p.apvts.getParameter ("key");
            key->beginChangeGesture();
            key->setValueNotifyingHost (key->convertTo0to1 (4.0f)); // user picks E
            key->endChangeGesture();
            expect (waitFor ([&] { return ! p.isAutoKeyMode(); }, 2000), "should switch to Manual");

            feed (p, makeBeat ({ "C", "G", "Am", "F" }, 16, fs));
            waitFor ([&] { return p.getAutoKey().lockedKey.load() >= 0; });
            pump (200);
            expectEquals ((int) p.apvts.getRawParameterValue ("key")->load(), 4, "Manual key was overridden");
        }

        {
            beginTest ("Switching back to Auto applies the detected key; Re-detect returns to Auto");
            AmethystTuneProcessor p;
            prepare (p);
            p.setKeyMode (AmethystTuneProcessor::keyModeManual);
            feed (p, makeBeat ({ "C", "G", "Am", "F" }, 16, fs));
            expect (waitFor ([&] { return p.getAutoKey().lockedKey.load() == keyIndex ("C major"); }));
            p.requestRedetect();
            expect (p.isAutoKeyMode());
            expect (waitFor ([&] { return (int) p.apvts.getRawParameterValue ("scale")->load() == 1; }, 2000),
                    "C major should be applied after returning to Auto");
            expectEquals ((int) p.apvts.getRawParameterValue ("key")->load(), 0);
        }

        {
            beginTest ("State: Key Mode, locked key and confidence survive save/load");
            juce::MemoryBlock state;
            {
                AmethystTuneProcessor p;
                prepare (p);
                feed (p, makeBeat ({ "C", "G", "Am", "F" }, 16, fs));
                expect (waitFor ([&] { return p.getAutoKey().lockedKey.load() >= 0; }));
                pump (100);
                p.getStateInformation (state);
            }
            AmethystTuneProcessor q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            pump (100);
            expectEquals (q.getAutoKey().lockedKey.load(), keyIndex ("C major"));
            expect (q.getAutoKey().lockedConfidence.load() > 0.0f);
            expect (q.isAutoKeyMode(), "loading a project must not count as a manual key change");
            expectEquals ((int) q.apvts.getRawParameterValue ("key")->load(), 0);
            expectEquals ((int) q.apvts.getRawParameterValue ("scale")->load(), 1);

            // Manual mode is restored too
            q.setKeyMode (AmethystTuneProcessor::keyModeManual);
            juce::MemoryBlock state2;
            q.getStateInformation (state2);
            AmethystTuneProcessor r;
            r.setStateInformation (state2.getData(), (int) state2.getSize());
            pump (100);
            expect (! r.isAutoKeyMode());
        }

        {
            beginTest ("Note editor piano keys: reference tone has the right pitch, stops on release, no allocation");
            AmethystTuneProcessor p;
            prepare (p);
            juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
            juce::MidiBuffer midi;
            buf.clear();
            p.processBlock (buf, midi); // warm-up

            // Goertzel power of 'x' at frequency f
            auto power = [] (const std::vector<float>& x, double f)
            {
                const double w = 2.0 * juce::MathConstants<double>::pi * f / fs, c = 2.0 * std::cos (w);
                double s1 = 0.0, s2 = 0.0;
                for (float v : x) { const double s0 = v + c * s1 - s2; s2 = s1; s1 = s0; }
                return s1 * s1 + s2 * s2 - c * s1 * s2;
            };
            auto run = [&] (int blocks, std::vector<float>* out)
            {
                long allocs = 0;
                for (int b = 0; b < blocks; ++b)
                {
                    buf.clear();
                    {
                        alloccount::Scoped counter;
                        p.processBlock (buf, midi);
                        allocs += counter.get();
                    }
                    if (out != nullptr)
                        out->insert (out->end(), buf.getReadPointer (0), buf.getReadPointer (0) + blockSize);
                }
                return allocs;
            };

            p.getNotePreview().noteOn (69); // A4 = 440 Hz
            long allocs = run (20, nullptr);   // let the attack settle
            std::vector<float> held;
            allocs += run (24, &held);         // ~0.25 s
            const double atA = power (held, 440.0), atBb = power (held, 466.16), atAb = power (held, 415.30);
            expect (atA > 50.0 * atBb && atA > 50.0 * atAb, "the tone should be A4 (440 Hz)");
            float peak = 0.0f;
            for (float v : held) peak = std::max (peak, std::abs (v));
            expect (peak > 0.03f && peak < 0.5f, "reference tone level: " + juce::String (peak));

            // Another key while held: the pitch follows
            p.getNotePreview().noteOn (60); // C4 = 261.63 Hz
            allocs += run (20, nullptr);
            std::vector<float> held2;
            allocs += run (24, &held2);
            expect (power (held2, 261.63) > 50.0 * power (held2, 440.0), "the tone should move to C4");

            // Release: silent again shortly after
            p.getNotePreview().noteOff();
            allocs += run (60, nullptr);       // ~0.64 s: the 60 ms release is below -80 dB by then
            std::vector<float> after;
            allocs += run (10, &after);
            float rest = 0.0f;
            for (float v : after) rest = std::max (rest, std::abs (v));
            expect (rest < 1.0e-4f, "tone should stop after release, peak " + juce::String (rest));
            expectEquals ((int) allocs, 0, "the reference tone must not allocate on the audio thread");
        }

        {
            beginTest ("Low latency: about 28 ms, still tunes a flat note to pitch, no allocation");
            AmethystTuneProcessor p;
            prepare (p);
            auto set = [&p] (const char* id, float v)
            {
                if (auto* prm = p.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
            };
            const int normal = p.getLatencySamples();
            expect (normal > (int) (0.045 * fs), "normal mode is about 50 ms");

            set ("lowLatency", 1.0f);
            pump (100); // the switch happens on the message thread
            const int low = p.getLatencySamples();
            expect (low < (int) (0.030 * fs) && low > (int) (0.020 * fs),
                    "low-latency mode latency: " + juce::String (1000.0 * low / fs, 1) + " ms");

            // Hard tune, chromatic, no FX: a note 30 cents flat of A4 should come out at 440 Hz
            set ("scale", 0.0f); set ("retune", 0.0f); set ("humanize", 0.0f); set ("flex", 0.0f);
            set ("protect", 0.0f); set ("amount", 100.0f); set ("mix", 100.0f);
            for (auto* id : { "doubler", "drive", "dlyMix", "revMix" }) set (id, 0.0f);
            pump (20);

            const double fIn = 440.0 * std::pow (2.0, -0.30 / 12.0);
            juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), blockSize);
            juce::MidiBuffer midi;
            std::vector<float> out;
            long allocs = 0;
            double ph = 0.0;
            for (int b = 0; b < 200; ++b) // ~2.1 s
            {
                buf.clear();
                for (int i = 0; i < blockSize; ++i)
                {
                    const float v = 0.3f * (float) std::sin (ph);
                    ph += 2.0 * juce::MathConstants<double>::pi * fIn / fs;
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
                {
                    alloccount::Scoped counter;
                    p.processBlock (buf, midi);
                    allocs += counter.get();
                }
                if (b >= 100) out.insert (out.end(), buf.getReadPointer (0), buf.getReadPointer (0) + blockSize);
            }
            expectEquals ((int) allocs, 0, "low-latency processing must not allocate");

            auto power = [] (const std::vector<float>& x, double f)
            {
                const double w = 2.0 * juce::MathConstants<double>::pi * f / fs, c = 2.0 * std::cos (w);
                double s1 = 0.0, s2 = 0.0;
                for (float v : x) { const double s0 = v + c * s1 - s2; s2 = s1; s1 = s0; }
                return s1 * s1 + s2 * s2 - c * s1 * s2;
            };
            expect (power (out, 440.0) > 10.0 * power (out, fIn), "output tuned up to 440 Hz in low-latency mode");

            set ("lowLatency", 0.0f);
            pump (100);
            expectEquals (p.getLatencySamples(), normal, "back to normal mode");
        }
    }
};

static ProcessorTests processorTests;
