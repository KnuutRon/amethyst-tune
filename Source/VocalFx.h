#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <cmath>

/* Post-tune vocal chain: doubler -> saturation -> ping-pong delay -> reverb -> output gain. */
class VocalFx
{
public:
    struct Params
    {
        float doubler = 0.0f;  // 0..1
        float drive = 0.0f;    // 0..1
        float dlyMix = 0.0f;   // 0..1
        float dlyFb = 0.3f;    // 0..0.9
        float dlyBeats = 1.0f; // delay length in quarter-note beats
        double bpm = 120.0;
        float revMix = 0.0f;   // 0..1
        float revSize = 0.5f;  // 0..1
        float outGainDb = 0.0f;
    };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        dblL.assign (kDblSize, 0.0f);
        dblR.assign (kDblSize, 0.0f);
        dlySize = (int) (sr * 4.0) + 4;
        dlyL.assign ((size_t) dlySize, 0.0f);
        dlyR.assign ((size_t) dlySize, 0.0f);
        reverb.setSampleRate (sr);
        fbCoef = (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 4500.0 / sr));
        reset();
    }

    void reset()
    {
        std::fill (dblL.begin(), dblL.end(), 0.0f);
        std::fill (dblR.begin(), dblR.end(), 0.0f);
        std::fill (dlyL.begin(), dlyL.end(), 0.0f);
        std::fill (dlyR.begin(), dlyR.end(), 0.0f);
        reverb.reset();
        dblPos = 0; dlyPos = 0;
        phA = 0.0; phB = 0.3;
        fbL = fbR = 0.0f;
        dlySmooth = -1.0f;
        gainSmooth = -1.0f;
    }

    void process (float* L, float* R, int numSamples, const Params& p)
    {
        const float twoPi = juce::MathConstants<float>::twoPi;
        const double incA = 0.35 / sr, incB = 0.27 / sr;
        const float g = 1.0f + p.drive * 9.0f;
        const float satNorm = 1.0f / std::pow (g, 0.6f);

        const double bpm = juce::jlimit (40.0, 300.0, p.bpm);
        const float dlyTarget = juce::jlimit (16.0f, (float) dlySize - 4.0f,
                                              (float) (p.dlyBeats * 60.0 / bpm * sr));
        if (dlySmooth < 0.0f) dlySmooth = dlyTarget;

        const float targetGain = juce::Decibels::decibelsToGain (p.outGainDb);
        if (gainSmooth < 0.0f) gainSmooth = targetGain;

        for (int i = 0; i < numSamples; ++i)
        {
            float l = L[i], r = R[i];

            // --- Doubler: two short modulated delays, panned wide
            if (p.doubler > 0.001f)
            {
                dblL[(size_t) dblPos] = l;
                dblR[(size_t) dblPos] = r;
                const float dA = (float) ((0.013 + 0.0025 * std::sin (twoPi * phA)) * sr);
                const float dB = (float) ((0.021 + 0.0030 * std::sin (twoPi * phB)) * sr);
                const float a = readFrac (dblR, kDblSize, dblPos, dA);
                const float b = readFrac (dblL, kDblSize, dblPos, dB);
                l += p.doubler * 0.6f * a;
                r += p.doubler * 0.6f * b;
            }
            phA += incA; if (phA >= 1.0) phA -= 1.0;
            phB += incB; if (phB >= 1.0) phB -= 1.0;
            dblPos = (dblPos + 1) % kDblSize;

            // --- Saturation
            if (p.drive > 0.001f)
            {
                l = std::tanh (g * l) * satNorm;
                r = std::tanh (g * r) * satNorm;
            }

            // --- Ping-pong delay
            dlySmooth += (dlyTarget - dlySmooth) * 0.0005f;
            const float dl = readFrac (dlyL, dlySize, dlyPos, dlySmooth);
            const float dr = readFrac (dlyR, dlySize, dlyPos, dlySmooth);
            fbL += fbCoef * (dl - fbL);
            fbR += fbCoef * (dr - fbR);
            const float send = 0.5f * (l + r) * (p.dlyMix > 0.001f ? 1.0f : 0.0f);
            dlyL[(size_t) dlyPos] = send + p.dlyFb * fbR;
            dlyR[(size_t) dlyPos] = p.dlyFb * fbL;
            dlyPos = (dlyPos + 1) % dlySize;
            l += p.dlyMix * dl;
            r += p.dlyMix * dr;

            L[i] = l;
            R[i] = r;
        }

        // --- Reverb
        if (p.revMix > 0.001f)
        {
            juce::Reverb::Parameters rp;
            rp.roomSize = 0.3f + 0.69f * p.revSize;
            rp.damping = 0.55f - 0.25f * p.revSize;
            rp.wetLevel = 0.45f * p.revMix;
            rp.dryLevel = 1.0f - 0.35f * p.revMix;
            rp.width = 1.0f;
            rp.freezeMode = 0.0f;
            reverb.setParameters (rp);
            reverb.processStereo (L, R, numSamples);
        }

        // --- Output gain
        for (int i = 0; i < numSamples; ++i)
        {
            gainSmooth += (targetGain - gainSmooth) * 0.002f;
            L[i] *= gainSmooth;
            R[i] *= gainSmooth;
        }
    }

private:
    // Wrap with integers. The old float version could round 'writePos - delay
    // + size' up to exactly 'size' on large buffers (a 4 s delay line is
    // ~384k samples at 96 kHz, where float steps are 1/32 sample) and read one
    // past the end: garbage that the feedback loop then recirculated.
    static float readFrac (const std::vector<float>& buf, int size, int writePos, float delay)
    {
        const double rp = (double) writePos - (double) delay;
        const double fl = std::floor (rp);
        const float fr = (float) (rp - fl);
        int i0 = (int) fl % size;
        if (i0 < 0) i0 += size;
        const int i1 = i0 + 1 < size ? i0 + 1 : 0;
        return buf[(size_t) i0] + fr * (buf[(size_t) i1] - buf[(size_t) i0]);
    }

    static constexpr int kDblSize = 16384;
    double sr = 44100.0;
    std::vector<float> dblL, dblR, dlyL, dlyR;
    int dblPos = 0, dlyPos = 0, dlySize = 1;
    double phA = 0.0, phB = 0.3;
    float fbL = 0.0f, fbR = 0.0f, fbCoef = 0.5f;
    float dlySmooth = -1.0f, gainSmooth = -1.0f;
    juce::Reverb reverb;
};
