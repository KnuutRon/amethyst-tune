#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "Presets.h"
#include "TestSignals.h"
#include <random>

/*
    Robustness: whatever the host does (preset switches mid-song, odd and
    changing block sizes, different sample rates, a whole beat instead of a
    vocal), the output must stay finite and never blow up.
*/
class EngineStressTests : public juce::UnitTest
{
public:
    EngineStressTests() : juce::UnitTest ("Engine stress", "Engine") {}

    // Sung-ish vocal: glottal pulse train through two formant resonators,
    // notes off the grid with vibrato and slides, breath noise, "S" bursts
    // and gaps.
    static std::vector<float> makeVocal (double fs, double seconds, unsigned seed = 3)
    {
        const auto n = (size_t) (seconds * fs);
        std::vector<float> x (n, 0.0f);
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
        const double notes[] = { 57.3, 60.2, 62.6, 64.1, 59.7, 55.4, 67.2, 52.1 };

        auto reson = [fs] (double f, double bw, double& z1, double& z2, double in)
        {
            const double r = std::exp (-juce::MathConstants<double>::pi * bw / fs);
            const double a1 = -2.0 * r * std::cos (2.0 * juce::MathConstants<double>::pi * f / fs), a2 = r * r;
            const double y = in - a1 * z1 - a2 * z2;
            z2 = z1; z1 = y;
            return y * (1.0 - r);
        };

        double phase = 0.0, f1a = 0, f1b = 0, f2a = 0, f2b = 0;
        const size_t seg = (size_t) (0.45 * fs);
        for (size_t i = 0; i < n; ++i)
        {
            const size_t s = i / seg, inSeg = i % seg;
            const double t = (double) i / fs;
            const double target = notes[s % 8], prev = notes[(s + 7) % 8];
            const double glide = std::min (1.0, (double) inSeg / (0.06 * fs));
            const double midi = prev + (target - prev) * glide + 0.3 * std::sin (2 * juce::MathConstants<double>::pi * 5.5 * t);
            const double f0 = 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);

            phase += f0 / fs;
            double pulse = 0.0;
            if (phase >= 1.0) { phase -= 1.0; pulse = 1.0; }

            const double frac = (double) inSeg / (double) seg;
            double v = 0.0;
            if (frac < 0.78)        // voiced
            {
                const double src = pulse * 6.0 + 0.02 * uni (rng);
                v = reson (700.0, 110.0, f1a, f1b, src) * 3.0 + reson (1200.0, 140.0, f2a, f2b, src) * 2.0;
            }
            else if (frac < 0.88)   // "S"
                v = 0.15 * uni (rng);
            // else: gap
            x[i] = (float) juce::jlimit (-0.9, 0.9, v * 0.5);
        }
        return x;
    }

    struct Result { bool finite = true; float peak = 0.0f; float inPeak = 0.0f; int badBlock = -1; };

    // Runs 'input' through the processor in randomly sized blocks, switching
    // presets every 'switchEvery' blocks (in random order).
    static Result run (const std::vector<float>& input, double fs, int switchEvery, unsigned seed,
                       bool randomBlocks = true)
    {
        AmethystTuneProcessor p;
        auto layout = p.getBusesLayout();
        layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        p.setBusesLayout (layout);
        p.setRateAndBufferSizeDetails (fs, 1024);
        p.prepareToPlay (fs, 1024);

        std::mt19937 rng (seed);
        std::uniform_int_distribution<int> blockDist (1, 1024), presetDist (0, presets::kNumPresets - 1);

        juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), 1024);
        juce::MidiBuffer midi;
        Result r;
        size_t pos = 0;
        int blocks = 0;
        while (pos < input.size())
        {
            const int want = randomBlocks ? blockDist (rng) : 512;
            const int len = (int) std::min<size_t> ((size_t) want, input.size() - pos);
            buf.setSize (buf.getNumChannels(), len, false, false, true);
            buf.clear();
            for (int i = 0; i < len; ++i)
            {
                const float v = input[pos + (size_t) i];
                r.inPeak = std::max (r.inPeak, std::abs (v));
                for (int ch = 0; ch < std::min (2, buf.getNumChannels()); ++ch)
                    buf.setSample (ch, i, v);
            }

            if (switchEvery > 0 && blocks % switchEvery == switchEvery - 1)
                p.loadPreset (presetDist (rng));

            p.processBlock (buf, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < len; ++i)
                {
                    const float y = buf.getSample (ch, i);
                    if (! std::isfinite (y)) { if (r.finite) r.badBlock = blocks; r.finite = false; }
                    else r.peak = std::max (r.peak, std::abs (y));
                }
            pos += (size_t) len;
            ++blocks;
        }
        return r;
    }

    void runTest() override
    {
        const double rates[] = { 44100.0, 48000.0, 96000.0 };

        for (double fs : rates)
        {
            beginTest ("Vocal, preset switches mid-song @ " + juce::String (fs));
            const auto vocal = makeVocal (fs, 12.0);
            for (unsigned seed = 1; seed <= 3; ++seed)
            {
                const auto r = run (vocal, fs, 9, seed);
                expect (r.finite, "non-finite output (block " + juce::String (r.badBlock) + ", seed " + juce::String (seed) + ")");
                expect (r.peak < 4.0f, "output blew up: peak " + juce::String (r.peak) + " (input " + juce::String (r.inPeak) + ")");
            }
        }

        for (double fs : rates)
        {
            beginTest ("Whole beat through the plugin, preset switches @ " + juce::String (fs));
            testsignals::BeatOptions o;
            auto beat = testsignals::makeBeat ({ "Am", "F", "C", "G" }, 6, fs, o);
            for (unsigned seed = 1; seed <= 2; ++seed)
            {
                const auto r = run (beat, fs, 7, seed + 10);
                expect (r.finite, "non-finite output (block " + juce::String (r.badBlock) + ")");
                expect (r.peak < 6.0f, "output blew up: peak " + juce::String (r.peak) + " (input " + juce::String (r.inPeak) + ")");
            }
        }

        {
            beginTest ("Each preset alone, switched in while the vocal plays");
            const double fs = 44100.0;
            const auto vocal = makeVocal (fs, 6.0);
            for (int pr = 0; pr < presets::kNumPresets; ++pr)
            {
                AmethystTuneProcessor p;
                p.setRateAndBufferSizeDetails (fs, 512);
                p.prepareToPlay (fs, 512);
                juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), 512);
                juce::MidiBuffer midi;
                float peak = 0.0f;
                bool finite = true;
                for (size_t pos = 0, b = 0; pos + 512 <= vocal.size(); pos += 512, ++b)
                {
                    if (b == 100) p.loadPreset (pr);
                    buf.clear();
                    for (int ch = 0; ch < std::min (2, buf.getNumChannels()); ++ch)
                        buf.copyFrom (ch, 0, vocal.data() + pos, 512);
                    p.processBlock (buf, midi);
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 512; ++i)
                        {
                            const float y = buf.getSample (ch, i);
                            if (! std::isfinite (y)) finite = false; else peak = std::max (peak, std::abs (y));
                        }
                }
                expect (finite, juce::String (presets::kPresets[pr].name) + ": non-finite output");
                expect (peak < 3.0f, juce::String (presets::kPresets[pr].name) + ": peak " + juce::String (peak));
            }
        }

        {
            beginTest ("Recovers from garbage input (NaN / huge values)");
            const double fs = 48000.0;
            AmethystTuneProcessor p;
            p.setRateAndBufferSizeDetails (fs, 512);
            p.prepareToPlay (fs, 512);
            p.loadPreset (presets::kNumPresets - 1);
            const auto vocal = makeVocal (fs, 4.0);
            juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), 512);
            juce::MidiBuffer midi;
            bool finiteAfter = true;
            float peakAfter = 0.0f;
            for (size_t pos = 0, b = 0; pos + 512 <= vocal.size(); pos += 512, ++b)
            {
                buf.clear();
                for (int ch = 0; ch < std::min (2, buf.getNumChannels()); ++ch)
                    buf.copyFrom (ch, 0, vocal.data() + pos, 512);
                if (b == 40) { buf.setSample (0, 100, std::numeric_limits<float>::quiet_NaN()); buf.setSample (1, 200, 1.0e30f); }
                p.processBlock (buf, midi);
                if (b > 60)
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 512; ++i)
                        {
                            const float y = buf.getSample (ch, i);
                            if (! std::isfinite (y)) finiteAfter = false; else peakAfter = std::max (peakAfter, std::abs (y));
                        }
            }
            expect (finiteAfter, "still producing NaN/Inf after a bad input block");
            expect (peakAfter < 3.0f, "still loud after a bad input block: peak " + juce::String (peakAfter));
        }
    }
};

static EngineStressTests engineStressTests;
