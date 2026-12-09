#pragma once
#include <juce_core/juce_core.h>
#include <map>
#include <string>
#include <vector>
#include <cmath>

/*
    Synthetic beats for the key detection tests: keys/pad chords (3 harmonics
    per note), an 808-style bass on the chord root, and drums on top
    (pitch-swept kick, noise snare, high-passed noise hats) plus optional
    broadband noise.
*/
namespace testsignals
{
    inline const std::map<std::string, std::vector<int>>& chords()
    {
        static const std::map<std::string, std::vector<int>> c {
            { "C", { 60, 64, 67 } },   { "G", { 55, 59, 62 } },   { "Am", { 57, 60, 64 } },  { "F", { 53, 57, 60 } },
            { "F#m", { 54, 57, 61 } }, { "D", { 50, 54, 57 } },   { "A", { 57, 61, 64 } },   { "E", { 52, 56, 59 } },
            { "Dm", { 50, 53, 57 } },  { "Bb", { 46, 50, 53 } },  { "Cm", { 48, 51, 55 } },  { "Ab", { 44, 48, 51 } },
            { "Eb", { 51, 55, 58 } },  { "Bbm", { 46, 49, 53 } }, { "Ebm", { 51, 54, 58 } }, { "Fm", { 53, 56, 60 } },
        };
        return c;
    }

    struct BeatOptions
    {
        double bpm = 140.0;
        float drums = 1.0f;
        float noise = 0.0f;
        unsigned seed = 1;
        std::vector<int> barsPerChord; // empty = 1 bar each
    };

    inline std::vector<float> makeBeat (const std::vector<std::string>& progression, int bars, double fs,
                                        const BeatOptions& o = {})
    {
        const double beat = 60.0 / o.bpm, bar = 4.0 * beat;
        const auto n = (size_t) (bars * bar * fs);
        std::vector<float> x (n, 0.0f);

        unsigned long long s = o.seed;
        auto rnd = [&s] { s = (s * 16807ULL) % 2147483647ULL; return (float) s / 2147483647.0f * 2.0f - 1.0f; };
        auto hz = [] (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); };

        std::vector<std::string> seq;
        for (size_t i = 0; i < progression.size(); ++i)
            for (int j = 0; j < (o.barsPerChord.empty() ? 1 : o.barsPerChord[i]); ++j)
                seq.push_back (progression[i]);

        for (int b = 0; b < bars; ++b)
        {
            const auto& notes = chords().at (seq[(size_t) b % seq.size()]);
            const int root = notes[0] % 12;
            const double bassF = hz (36 + root + (root > 7 ? -12 : 0) + 12);
            const auto start = (size_t) (b * bar * fs), len = (size_t) (bar * fs);
            for (size_t i = 0; i < len && start + i < n; ++i)
            {
                const double t = (double) i / fs;
                const double env = 0.6 + 0.4 * std::exp (-std::fmod (t, beat) * 3.0);
                double v = 0.0;
                for (int m : notes)
                {
                    const double f = hz (m + 12);
                    v += env * 0.08 * (std::sin (2 * juce::MathConstants<double>::pi * f * t)
                                       + 0.5 * std::sin (4 * juce::MathConstants<double>::pi * f * t)
                                       + 0.25 * std::sin (6 * juce::MathConstants<double>::pi * f * t));
                }
                v += 0.22 * std::sin (2 * juce::MathConstants<double>::pi * bassF * t)
                     * (0.5 + 0.5 * std::exp (-std::fmod (t, 2 * beat) * 2.0));
                x[start + i] += (float) v;
            }
        }

        if (o.drums > 0.0f)
        {
            const double twoPi = 2.0 * juce::MathConstants<double>::pi;
            float prevNoise = 0.0f;
            for (int q = 0; q < bars * 4; ++q)
            {
                const double t0 = q * beat;
                auto at = [&] (double t) { return (size_t) (t * fs); };
                if (q % 2 == 0) // kick
                    for (size_t i = 0, st = at (t0); i < (size_t) (0.35 * fs) && st + i < n; ++i)
                    {
                        const double t = (double) i / fs, f = 50.0 + 120.0 * std::exp (-t * 30.0);
                        x[st + i] += (float) (o.drums * 0.9 * std::sin (twoPi * f * t) * std::exp (-t * 8.0));
                    }
                if (q % 4 == 2) // snare
                    for (size_t i = 0, st = at (t0); i < (size_t) (0.2 * fs) && st + i < n; ++i)
                    {
                        const double t = (double) i / fs;
                        x[st + i] += (float) (o.drums * (0.5 * rnd() * std::exp (-t * 18.0)
                                                         + 0.2 * std::sin (twoPi * 190.0 * t) * std::exp (-t * 25.0)));
                    }
                for (int h = 0; h < 4; ++h) // hats
                    for (size_t i = 0, st = at (t0 + h * beat / 4); i < (size_t) (0.05 * fs) && st + i < n; ++i)
                    {
                        const float w = rnd();
                        x[st + i] += (float) (o.drums * 0.25 * (w - prevNoise) * std::exp (-(double) i / fs * 80.0));
                        prevNoise = w;
                    }
            }
        }

        if (o.noise > 0.0f)
            for (auto& v : x) v += o.noise * rnd();
        return x;
    }

    // "A minor" -> 21 etc. (0..11 major, 12..23 minor)
    inline int keyIndex (const juce::String& name)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const auto root = name.upToFirstOccurrenceOf (" ", false, false);
        for (int i = 0; i < 12; ++i)
            if (root == names[i]) return i + (name.endsWith ("minor") ? 12 : 0);
        return -1;
    }

    inline juce::String keyName (int k)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        if (k < 0 || k > 23) return "--";
        return juce::String (names[k % 12]) + (k >= 12 ? " minor" : " major");
    }

    // Relative major/minor share the same notes (C major <-> A minor)
    inline int relativeOf (int k) { return k < 12 ? ((k + 9) % 12) + 12 : ((k - 12 + 3) % 12); }
}
