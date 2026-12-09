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
            const int n = (int) juce::jmin<size_t> (blockSize, beat.size() - pos);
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
    }
};

static ProcessorTests processorTests;
