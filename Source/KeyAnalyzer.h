#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <cmath>
#include "KeyDetector.h"

/*
    Beat key analysis (DSP core, no threading — the background thread in
    AutoKeyDetector.h feeds it; unit tests drive it directly).

    Pipeline per frame:
      full-rate mono -> anti-alias lowpass -> decimate to ~11025 Hz
      -> 4096-sample Hann frames, 50 % overlap -> FFT magnitudes
      -> log compression -> spectral-flux transient rejection (drum hits)
      -> adaptive spectral whitening (removes broadband noise floor)
      -> 12-bin chroma (A4 = 440 Hz, 60-5000 Hz, bass 60-250 Hz weighted x1.5)
      -> ~20 s exponential chroma history (+ separate bass chroma history)
      -> Krumhansl-Kessler (24 keys) + bass-tonic cue (see KeyDetector.h)
      -> hysteresis: a new key locks only after being best for >= 4 s of
         analysed (non-silent) audio with enough confidence.
*/
class KeyAnalyzer
{
public:
    static constexpr int kOrder = 12, kFftSize = 1 << kOrder, kHop = kFftSize / 2;
    static constexpr double kTargetRate = 11025.0;
    static constexpr double kMinHz = 60.0, kMaxHz = 5000.0, kBassMaxHz = 250.0, kBassWeight = 1.5;
    static constexpr double kHistorySeconds = 20.0;
    static constexpr double kHoldSeconds = 4.0;      // candidate must stay best this long
    static constexpr double kMinEvidenceSeconds = 8.0;  // ~one loop before the first lock
    static constexpr float  kConfidenceThreshold = 0.25f; // of confidence01()
    static constexpr float  kSilenceRms = 0.001f;    // -60 dBFS

    // Confidence shown to the user: winner-vs-runner-up correlation margin,
    // scaled so a margin of 0.10 (a very clear key) reads as 100 %.
    static float confidence01 (float margin) { return juce::jlimit (0.0f, 1.0f, margin / 0.10f); }

    void prepare (double inputSampleRate)
    {
        decim = juce::jmax (1, (int) std::lround (inputSampleRate / kTargetRate));
        rate = inputSampleRate / decim;
        const double cutoff = juce::jmin (kMaxHz, 0.45 * rate);
        lp1.coefficients = juce::dsp::IIR::Coefficients<float>::makeLowPass (inputSampleRate, cutoff, 0.5412);
        lp2.coefficients = juce::dsp::IIR::Coefficients<float>::makeLowPass (inputSampleRate, cutoff, 1.3066);

        window.resize ((size_t) kFftSize);
        for (int i = 0; i < kFftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) kFftSize);

        ring.assign ((size_t) kFftSize, 0.0f);
        fftData.assign ((size_t) kFftSize * 2, 0.0f);
        logMag.assign ((size_t) kFftSize / 2 + 1, 0.0f);
        prevLogMag.assign ((size_t) kFftSize / 2 + 1, 0.0f);
        prefix.assign ((size_t) kFftSize / 2 + 2, 0.0);

        binLo = juce::jmax (1, (int) std::ceil (kMinHz * kFftSize / rate));
        binHi = juce::jmin (kFftSize / 2 - 1, (int) std::floor (juce::jmin (kMaxHz, 0.45 * rate) * kFftSize / rate));
        bassBinHi = (int) std::floor (kBassMaxHz * kFftSize / rate);

        // Per-bin chroma mapping (pitch class + soft weight), precomputed
        binPc.assign ((size_t) kFftSize / 2 + 1, -1);
        binW.assign ((size_t) kFftSize / 2 + 1, 0.0f);
        for (int k = binLo; k <= binHi; ++k)
        {
            const double f = k * rate / kFftSize;
            const double midi = 69.0 + 12.0 * std::log2 (f / 440.0);
            const double n = std::round (midi);
            const double d = std::abs (midi - n);
            binPc[(size_t) k] = (((int) n % 12) + 12) % 12;
            binW[(size_t) k] = (float) ((1.0 - 2.0 * d) * (f <= kBassMaxHz ? kBassWeight : 1.0));
        }

        hopSeconds = kHop / rate;
        emaAlpha = 1.0 - std::exp (-hopSeconds / kHistorySeconds);
        prepared = true;
        resetHistory();
        lockedKey = -1; lockedConfidence = 0.0f;
    }

    // Clears the chroma history and starts detection from scratch (Re-detect).
    // The locked key stays until a new one is found.
    void resetHistory()
    {
        lp1.reset(); lp2.reset();
        std::fill (ring.begin(), ring.end(), 0.0f);
        std::fill (prevLogMag.begin(), prevLogMag.end(), 0.0f);
        history.fill (0.0);
        bassHistory.fill (0.0);
        ringPos = 0; filled = 0; sinceHop = 0; decimCount = 0;
        fluxMean = 0.0; fluxVar = 0.0; fluxFrames = 0;
        analysedSeconds = 0.0; candidate = -1; candidateSince = 0.0;
        current = {};
        acceptedFrames = rejectedFrames = silentFrames = 0;
        relock = true;
    }

    // Restore a previously locked key (from the saved project)
    void setLocked (int key, float confidence)
    {
        lockedKey = key;
        lockedConfidence = confidence;
        relock = false;
    }

    // Feed full-rate mono audio. Not real-time safe — background thread only.
    void process (const float* x, int n)
    {
        jassert (prepared);
        for (int i = 0; i < n; ++i)
        {
            const float y = lp2.processSample (lp1.processSample (x[i]));
            if (++decimCount < decim) continue;
            decimCount = 0;

            ring[(size_t) ringPos] = y;
            ringPos = (ringPos + 1) % kFftSize;
            if (filled < kFftSize) ++filled;
            if (++sinceHop >= kHop && filled >= kFftSize)
            {
                sinceHop = 0;
                analyseFrame();
            }
        }
    }

    // Returns true once per newly locked key
    bool consumeNewLock (int& key, float& confidence)
    {
        if (! newLock) return false;
        newLock = false;
        key = lockedKey;
        confidence = lockedConfidence;
        return true;
    }

    int getLockedKey() const              { return lockedKey; }
    float getLockedConfidence() const     { return lockedConfidence; }
    const keydetect::Result& getCurrent() const { return current; }
    float getCurrentConfidence() const    { return confidence01 (current.margin); }
    double getAnalysedSeconds() const     { return analysedSeconds; }
    bool isRelocking() const              { return relock; } // after reset, until the first lock
    int getAcceptedFrames() const { return acceptedFrames; }
    int getRejectedFrames() const { return rejectedFrames; }
    int getSilentFrames() const   { return silentFrames; }
    const std::array<double, 12>& getChroma() const { return history; }

    // Most likely key other than the locked one (often the relative major/minor)
    int getAlternativeKey() const
    {
        if (lockedKey < 0) return current.second;
        return current.best != lockedKey ? current.best : current.second;
    }

private:
    void analyseFrame()
    {
        // Linearise the ring (oldest first) and window it
        double energy = 0.0;
        for (int i = 0; i < kFftSize; ++i)
        {
            const float s = ring[(size_t) ((ringPos + i) % kFftSize)];
            energy += (double) s * s;
            fftData[(size_t) i] = s * window[(size_t) i];
        }
        std::fill (fftData.begin() + kFftSize, fftData.end(), 0.0f);

        // Silence (stopped transport, gaps): no update at all
        if (std::sqrt (energy / kFftSize) < kSilenceRms) { ++silentFrames; return; }

        fft.performFrequencyOnlyForwardTransform (fftData.data());

        // Log-compressed magnitudes (a full-scale sine ~ 1.0 before compression)
        const float norm = 4.0f / (float) kFftSize;
        for (int k = 0; k <= kFftSize / 2; ++k)
            logMag[(size_t) k] = std::log1p (100.0f * fftData[(size_t) k] * norm);

        // Spectral flux (positive changes only) in the analysis band
        double flux = 0.0;
        for (int k = binLo; k <= binHi; ++k)
            flux += juce::jmax (0.0f, logMag[(size_t) k] - prevLogMag[(size_t) k]);
        flux /= (binHi - binLo + 1);
        std::copy (logMag.begin(), logMag.end(), prevLogMag.begin());

        analysedSeconds += hopSeconds;

        const double sd = std::sqrt (fluxVar);
        const bool transient = fluxFrames >= 8 && flux > fluxMean + 2.5 * sd + 0.02;
        // Update flux statistics (clamped so one huge hit doesn't skew them)
        const double fClamped = fluxFrames >= 8 ? juce::jmin (flux, fluxMean + 3.0 * sd + 0.02) : flux;
        const double a = fluxFrames < 8 ? 1.0 / (fluxFrames + 1) : 0.05;
        const double delta = fClamped - fluxMean;
        fluxMean += a * delta;
        fluxVar = (1.0 - a) * (fluxVar + a * delta * delta);
        ++fluxFrames;

        if (transient) { ++rejectedFrames; updateDecision(); return; }

        // Adaptive whitening: subtract a local mean whose width grows with
        // frequency (~±12 % of f), keep only what sticks out (tonal peaks)
        prefix[0] = 0.0;
        for (int k = 0; k <= kFftSize / 2; ++k)
            prefix[(size_t) k + 1] = prefix[(size_t) k] + logMag[(size_t) k];

        std::array<double, 12> chroma {}, bassChroma {};
        for (int k = binLo; k <= binHi; ++k)
        {
            const int w = juce::jmax (3, (int) (k * 0.12));
            const int lo = juce::jmax (0, k - w), hi = juce::jmin (kFftSize / 2, k + w);
            const double localMean = (prefix[(size_t) hi + 1] - prefix[(size_t) lo]) / (hi - lo + 1);
            const double e = logMag[(size_t) k] - localMean;
            if (e > 0.0 && binW[(size_t) k] > 0.0f)
            {
                chroma[(size_t) binPc[(size_t) k]] += e * binW[(size_t) k];
                if (k <= bassBinHi)
                    bassChroma[(size_t) binPc[(size_t) k]] += e * binW[(size_t) k];
            }
        }

        double bassSum = 0.0;
        for (double c : bassChroma) bassSum += c;
        if (bassSum > 1e-9)
            for (int i = 0; i < 12; ++i)
                bassHistory[(size_t) i] += emaAlpha * (bassChroma[(size_t) i] / bassSum - bassHistory[(size_t) i]);

        double sum = 0.0;
        for (double c : chroma) sum += c;
        if (sum > 1e-9)
        {
            for (int i = 0; i < 12; ++i)
                history[(size_t) i] += emaAlpha * (chroma[(size_t) i] / sum - history[(size_t) i]);
            ++acceptedFrames;
        }

        updateDecision();
    }

    void updateDecision()
    {
        if (acceptedFrames == 0) return;
        current = keydetect::detect (history.data(), bassHistory.data());
        const float conf = confidence01 (current.margin);

        // Confidence of the key that is actually set: its lead over everything else
        if (lockedKey >= 0)
            lockedConfidence = confidence01 (keydetect::marginOf (current, lockedKey));

        if (current.best != candidate)
        {
            candidate = current.best;
            candidateSince = analysedSeconds;
        }

        const bool enoughEvidence = acceptedFrames * hopSeconds >= kMinEvidenceSeconds;

        if (current.best == lockedKey)
        {
            if (enoughEvidence) relock = false; // Re-detect confirmed the same key
            return;
        }

        const bool heldLongEnough = analysedSeconds - candidateSince >= kHoldSeconds;
        if (enoughEvidence && heldLongEnough && conf >= kConfidenceThreshold)
        {
            lockedKey = current.best;
            lockedConfidence = conf;
            newLock = true;
            relock = false;
        }
    }

    juce::dsp::FFT fft { kOrder };
    juce::dsp::IIR::Filter<float> lp1, lp2;
    std::vector<float> window, ring, fftData, logMag, prevLogMag, binW;
    std::vector<double> prefix;
    std::vector<int> binPc;
    std::array<double, 12> history {}, bassHistory {};

    bool prepared = false;
    int decim = 4, decimCount = 0;
    double rate = kTargetRate, hopSeconds = kHop / kTargetRate, emaAlpha = 0.01;
    int binLo = 1, binHi = 100, bassBinHi = 90;
    int ringPos = 0, filled = 0, sinceHop = 0;

    double fluxMean = 0.0, fluxVar = 0.0;
    int fluxFrames = 0;

    double analysedSeconds = 0.0, candidateSince = 0.0;
    int candidate = -1;
    keydetect::Result current;
    int lockedKey = -1;
    float lockedConfidence = 0.0f;
    bool newLock = false, relock = true;
    int acceptedFrames = 0, rejectedFrames = 0, silentFrames = 0;
};
