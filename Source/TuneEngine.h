#pragma once
#include <vector>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include "Scales.h"

/*
    Real-time pitch correction engine.

    - Pitch detection: YIN on a band-limited, decimated (~11 kHz) mono signal.
    - Pitch shifting:  TD-PSOLA (pitch-synchronous overlap-add). Grains are two
      periods long and centred on pitch marks found at waveform peaks, so the
      vocal's formants are preserved. Formant shift resamples each grain.
    - Correction:      classic "retune speed" model. The correction amount
      (target note - sung pitch) is smoothed with a time constant, so 0 ms gives
      the hard robotic snap, larger values let natural movement through.
    - Flex:            leaves the voice alone while it is between notes, so
      slides, scoops and expressive bends pass through untouched. Steady notes
      are always moved to the scale, also when they're not in the key.
    - Consonant protection: sibilants (S/SH/T/F), breaths and other aperiodic
      sounds are detected, kept out of the pitch tracker (no "warbly S"), and
      crossfaded to the untouched dry signal.
*/
class TuneEngine
{
public:
    struct Params
    {
        int   key = 0;
        int   scale = 0;
        float retuneMs = 20.0f;
        float humanize = 0.0f;     // 0..1
        float amount = 1.0f;       // 0..1
        float flex = 0.0f;         // 0..1 (0 = always correct)
        float protect = 0.5f;      // 0..1 consonant protection
        float formantSemis = 0.0f; // -12..12
        float shiftSemis = 0.0f;   // -12..12
        float mix = 1.0f;          // 0..1
    };

    // Values for the UI (written on the audio thread, read by the editor)
    std::atomic<float> uiDetectedMidi { -1.0f };
    std::atomic<float> uiCorrectedMidi { -1.0f };
    std::atomic<int>   uiTargetNote { -1 };
    std::atomic<float> uiProtect { 0.0f };

    /*  Low-latency mode (call before prepare()): about 28 ms instead of ~50 ms.
        The lowest tracked pitch goes from 70 Hz up to 80 Hz, so every period
        and the look-ahead built from it get shorter:
          D (analysis look-ahead) 2.0 x longest period -> 1.25 x. Marks are only
            placed up to (now - period), so a grain never reads past 'now'.
          G (grain room)          1.5 x longest period -> 1.0 x. Grains that would
            be longer (formant shifted down) are clamped, which can sound rougher.
    */
    void setLowLatency (bool shouldBeLow) { lowLatency = shouldBeLow; }
    bool isLowLatency() const             { return lowLatency; }

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        decim = std::max (1, (int) std::lround (sr / 11025.0));
        detRate = sr / decim;

        const double minHz = lowLatency ? kMinHzLowLatency : kMinHz;
        Pmin = (float) (sr / kMaxHz);
        Pmax = (float) (sr / minHz);
        unvoicedP = (float) (sr / 180.0);
        D = (int) std::ceil ((lowLatency ? 1.25f : 2.0f) * Pmax) + 16;
        G = (int) std::ceil ((lowLatency ? 1.0f : 1.5f) * Pmax) + 4;

        tauMax = (int) std::ceil (detRate / minHz) + 2;
        tauMin = std::max (2, (int) std::floor (detRate / kMaxHz));
        frame.assign ((size_t) (kW + tauMax + 2), 0.0f);
        yin.assign ((size_t) (tauMax + 2), 0.0f);

        aa1.lowpass (sr, 0.38 * detRate, 0.5412);
        aa2.lowpass (sr, 0.38 * detRate, 1.3066);
        lpCoef = (float) (1.0 - std::exp (-2.0 * 3.14159265358979 * 900.0 / sr));
        protCoef = (float) (1.0 - std::exp (-1.0 / (0.004 * sr)));
        hfScale = (float) ((sr / 44100.0) * (sr / 44100.0)); // diff energy scales ~1/sr^2
        // The detection frame describes audio roughly this far in the past
        protOffset = ((kW + tauMax) / 2) * decim;

        reset();
    }

    void reset()
    {
        std::fill (inL.begin(), inL.end(), 0.0f);
        std::fill (inR.begin(), inR.end(), 0.0f);
        std::fill (monoLP.begin(), monoLP.end(), 0.0f);
        std::fill (olaL.begin(), olaL.end(), 0.0f);
        std::fill (olaR.begin(), olaR.end(), 0.0f);
        std::fill (wsum.begin(), wsum.end(), 0.0f);
        std::fill (detBuf.begin(), detBuf.end(), 0.0f);
        aa1.clear(); aa2.clear();
        lpState = 0.0f;
        n = 0; detN = 0; decimCount = 0; hopCount = 0;
        curVoiced = false; curPeriod = unvoicedP; histCount = 0;
        markHead = 0; markCount = 0; haveMark = false; lastMarkVoiced = false; lastMark = 0; lastMarkF = 0.0;
        nextSynth = 0.0; lastSynthPos = 0;
        smCorr = 0.0f; lastTarget = -1; heldTime = 0.0f; wasVoiced = false;
        uiDetectedMidi = -1.0f; uiCorrectedMidi = -1.0f; uiTargetNote = -1;
        std::fill (protRing.begin(), protRing.end(), 1.0f);
        protTarget = 1.0f; protSmooth = 1.0f;
        prevMono = 0.0f; hfAcc = 0.0; eAcc = 0.0;
    }

    int getLatencySamples() const { return D + G; }

    // In-place processing. R may be nullptr for mono.
    void process (float* L, float* R, int numSamples, const Params& params)
    {
        // Mix: blending the untuned vocal with a slightly different-pitched copy
        // of itself comb-filters ("gurgle"/chorus). When not transposing, Mix
        // therefore scales how much correction is applied (phase-coherent) and
        // only the last bit near 0 % crossfades to the dry signal. With a pitch
        // shift it stays a parallel blend (layering an octave adlib on the dry).
        Params p = params;
        float outMix = p.mix;
        if (std::abs (p.shiftSemis) < 0.5f)
        {
            p.amount *= p.mix;
            outMix = juce_clamp (p.mix * 4.0f, 0.0f, 1.0f);
        }

        const float formantF = std::pow (2.0f, juce_clamp (p.formantSemis, -12.0f, 12.0f) / 12.0f);

        // Dry consonants only make sense when the vocal isn't being transposed;
        // for pitched adlibs (|shift| >= 1) we still keep sibilants out of the
        // tracker, but don't blend in the untransposed dry signal.
        const float protectAmt = std::abs (p.shiftSemis) < 0.5f ? juce_clamp (p.protect, 0.0f, 1.0f) : 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float xl = L[i];
            const float xr = R != nullptr ? R[i] : xl;
            const int idx = (int) (n & kMask);
            inL[(size_t) idx] = xl;
            inR[(size_t) idx] = xr;

            const float mono = 0.5f * (xl + xr);
            lpState += lpCoef * (mono - lpState);
            monoLP[(size_t) idx] = lpState;

            // Full-band features for consonant detection
            const float diff = mono - prevMono;
            prevMono = mono;
            hfAcc += (double) diff * diff;
            eAcc += (double) mono * mono;
            protRing[(size_t) idx] = protTarget;

            // Band-limit + decimate for pitch detection
            const float f = aa2.process (aa1.process (mono));
            if (++decimCount >= decim)
            {
                decimCount = 0;
                detBuf[(size_t) (detN & kDetMask)] = f;
                ++detN;
                if (++hopCount >= kHop)
                {
                    hopCount = 0;
                    runDetection();
                }
            }

            generateMarks();

            const int64_t v = n - D; // synthesis time (input domain)
            while (nextSynth <= (double) v)
                placeGrain (p, formantF);

            const int64_t t = v - G; // output time
            const size_t o = (size_t) (t & kMask);
            // Only normalise where grains pile up (pitch raised). Where they
            // overlap less than 100 % (pitch lowered, formants raised) the Hann
            // tapers must stay tapers: dividing by a small window sum turned
            // them into rectangles -> clicks and crackle.
            const float w = std::max (wsum[o], 1.0f);
            const float yl = olaL[o] / w;
            const float yr = olaR[o] / w;
            olaL[o] = 0.0f; olaR[o] = 0.0f; wsum[o] = 0.0f;

            const float dl = inL[o], dr = inR[o]; // dry, latency-aligned

            // Consonant protection: crossfade tuned -> dry on unvoiced sounds
            protSmooth += protCoef * (protRing[(size_t) ((t + protOffset) & kMask)] - protSmooth);
            const float k = protSmooth * protectAmt;
            const float wl = yl + k * (dl - yl);
            const float wr = yr + k * (dr - yr);

            L[i] = dl + outMix * (wl - dl);
            if (R != nullptr)
                R[i] = dr + outMix * (wr - dr);

            ++n;
        }
        uiProtect = protSmooth * protectAmt;
    }

private:
    static constexpr double kMinHz = 70.0;
    static constexpr double kMinHzLowLatency = 80.0;
    bool lowLatency = false;
    static constexpr double kMaxHz = 1000.0;
    static constexpr int kRing = 32768, kMask = kRing - 1;
    static constexpr int kDetRing = 2048, kDetMask = kDetRing - 1;
    static constexpr int kW = 256;   // YIN window at detection rate (~22 ms)
    static constexpr int kHop = 64;  // detection every ~5.5 ms
    static constexpr int kMarks = 256;

    template <typename T> static T juce_clamp (T v, T lo, T hi) { return std::min (hi, std::max (lo, v)); }

    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void lowpass (double fs, double fc, double q)
        {
            const double w0 = 2.0 * 3.14159265358979 * std::min (fc, 0.45 * fs) / fs;
            const double cw = std::cos (w0), alpha = std::sin (w0) / (2.0 * q);
            const double a0 = 1.0 + alpha;
            b0 = (float) ((1.0 - cw) * 0.5 / a0);
            b1 = (float) ((1.0 - cw) / a0);
            b2 = b0;
            a1 = (float) (-2.0 * cw / a0);
            a2 = (float) ((1.0 - alpha) / a0);
        }
        void clear() { z1 = z2 = 0; }
        float process (float x)
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    struct Mark { int64_t pos; float period; bool voiced; };

    // ---------------------------------------------------------------- detection
    void runDetection()
    {
        // Sibilance: energy of the first difference vs. total energy over this hop.
        // Vowels are dominated by low harmonics (ratio ~0.01-0.05); S/SH/T/F noise
        // sits at 4-10 kHz (ratio 0.3-2).
        const double fullE = eAcc, hfE = hfAcc;
        const float hfRatio = (float) (hfE / (fullE + 1e-12)) * hfScale;
        const float sibilance = juce_clamp ((hfRatio - 0.10f) / 0.20f, 0.0f, 1.0f);
        const double fullRms = std::sqrt (fullE / (double) (kHop * decim));
        hfAcc = 0.0; eAcc = 0.0;

        const int N = kW + tauMax;
        if (detN < N) return;

        for (int j = 0; j < N; ++j)
            frame[(size_t) j] = detBuf[(size_t) ((detN - N + j) & kDetMask)];

        double energy = 0.0;
        for (int j = 0; j < N; ++j) energy += (double) frame[(size_t) j] * frame[(size_t) j];
        const double rms = std::sqrt (energy / N);

        // Quiet hop (silence / breath tail): nothing to tune, keep it dry
        if (rms < 0.0025 && fullRms < 0.004) { protTarget = 1.0f; setUnvoiced(); return; }

        // Strong sibilant: keep it out of the tracker entirely
        if (sibilance > 0.5f) { protTarget = sibilance; setUnvoiced(); return; }

        if (rms < 0.0025) { protTarget = 1.0f; setUnvoiced(); return; }

        // YIN cumulative-mean-normalised difference
        yin[0] = 1.0f;
        double running = 0.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            float s = 0.0f;
            const float* a = frame.data();
            const float* b = frame.data() + tau;
            for (int j = 0; j < kW; ++j)
            {
                const float d = a[j] - b[j];
                s += d * d;
            }
            running += s;
            yin[(size_t) tau] = running > 0.0 ? (float) (s * tau / running) : 1.0f;
        }

        int best = -1;
        for (int tau = tauMin; tau < tauMax; ++tau)
        {
            if (yin[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < tauMax && yin[(size_t) tau + 1] < yin[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0)
        {
            float mn = 1e9f;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (yin[(size_t) tau] < mn) { mn = yin[(size_t) tau]; best = tau; }
            if (mn > 0.3f) { protTarget = 1.0f; setUnvoiced(); return; }
        }

        // Voiced frames stay tuned. Only clearly noisy ones (voiced fricatives,
        // very breathy onsets) lean towards dry: blending the dry vocal into a
        // sustained, re-pitched note phases against it and sounds gurgly.
        const float aperiodicity = yin[(size_t) best];
        protTarget = std::max (juce_clamp ((sibilance - 0.25f) / 0.25f, 0.0f, 1.0f),
                               juce_clamp ((aperiodicity - 0.22f) / 0.08f, 0.0f, 1.0f));

        // Parabolic interpolation
        float tauF = (float) best;
        if (best > 1 && best < tauMax - 1)
        {
            const float y0 = yin[(size_t) best - 1], y1 = yin[(size_t) best], y2 = yin[(size_t) best + 1];
            const float den = y0 - 2.0f * y1 + y2;
            if (std::abs (den) > 1e-9f)
                tauF += juce_clamp (0.5f * (y0 - y2) / den, -0.5f, 0.5f);
        }

        const float period = juce_clamp (tauF * (float) decim, Pmin, Pmax);

        // Median of the last 3 estimates kills isolated octave jumps
        hist[(size_t) (histCount % 3)] = period;
        ++histCount;
        if (histCount >= 3)
        {
            float a = hist[0], b = hist[1], c = hist[2];
            curPeriod = std::max (std::min (a, b), std::min (std::max (a, b), c));
        }
        else
        {
            curPeriod = period;
        }
        curVoiced = true;
    }

    void setUnvoiced()
    {
        curVoiced = false;
        histCount = 0;
    }

    // ---------------------------------------------------------------- pitch marks
    void pushMark (int64_t pos, float period, bool voiced)
    {
        marks[(size_t) markHead] = { pos, period, voiced };
        markHead = (markHead + 1) & (kMarks - 1);
        markCount = std::min (markCount + 1, kMarks);
    }

    void generateMarks()
    {
        const float P = curVoiced ? curPeriod : unvoicedP;
        // Leave room for the alignment search (+-0.2 P) and its one-period window
        const int64_t limit = n - (int64_t) P - 2;

        if (! haveMark || lastMark < limit - 4 * (int64_t) Pmax)
        {
            haveMark = true;
            lastMark = limit;
            lastMarkF = (double) limit;
            lastMarkVoiced = false;
            pushMark (limit, P, curVoiced);
            return;
        }

        // Mark positions are tracked with sub-sample precision (lastMarkF). Grains are
        // still cut at the nearest whole sample, but each mark is aligned to the exact
        // position of the previous one. Aligning whole sample to whole sample let the
        // rounding pile up (e.g. a 135.49-sample period always matched at 135): the
        // grain content then slipped in phase and the tuned note came out up to ~6
        // cents off.
        while (lastMarkF + (double) P <= (double) limit)
        {
            double cF = lastMarkF + (double) P;
            if (curVoiced)
            {
                // First voiced mark: snap to the waveform peak. After that, place
                // each mark where the waveform best matches the previous period.
                // Peak picking alone flips between similar peaks in a period,
                // which makes uneven grains -> the rough, "phlegmy" PSOLA sound.
                cF = lastMarkVoiced ? alignToPrevious (lastMarkF, (int64_t) std::llround (cF), P)
                                    : (double) snapToPeak ((int64_t) std::llround (cF), P);
            }
            const int64_t c = (int64_t) std::llround (cF);
            pushMark (c, P, curVoiced);
            lastMark = c;
            lastMarkF = cF;
            lastMarkVoiced = curVoiced;
        }
    }

    int64_t snapToPeak (int64_t c, float P) const
    {
        const int r = (int) (0.25f * P);
        float bestV = -1e9f;
        int64_t bp = c;
        for (int64_t j = c - r; j <= c + r; ++j)
        {
            const float vv = monoLP[(size_t) (j & kMask)];
            if (vv > bestV) { bestV = vv; bp = j; }
        }
        return bp;
    }

    // Normalised cross-correlation of one period around the previous mark with
    // candidates around 'c' (coarse search on a stride, then refine to the sample,
    // then to a fraction of a sample). Returns the new mark's exact position:
    // prevF + the measured period, so rounding never accumulates.
    double alignToPrevious (double prevF, int64_t c, float P) const
    {
        const int64_t prev = (int64_t) std::llround (prevF);
        const int r = std::max (1, (int) (0.2f * P));
        const int halfWin = std::max (4, (int) (0.5f * P));
        const int s = std::max (1, (int) (P / 48.0f));

        auto scoreStride = [&] (int64_t cand, int stride)
        {
            double xy = 0.0, yy = 1.0e-12;
            for (int j = -halfWin; j <= halfWin; j += stride)
            {
                const float x = monoLP[(size_t) ((prev + j) & kMask)];
                const float y = monoLP[(size_t) ((cand + j) & kMask)];
                xy += (double) x * y;
                yy += (double) y * y;
            }
            return xy / std::sqrt (yy);
        };
        auto score = [&] (int64_t cand) { return scoreStride (cand, s); };

        int64_t best = c;
        double bestS = -1.0e300;
        for (int d = -r; d <= r; d += s)
        {
            const double sc = score (c + d);
            if (sc > bestS) { bestS = sc; best = c + d; }
        }
        if (s > 1)
        {
            const int64_t coarse = best;
            for (int d = -s + 1; d < s; ++d)
            {
                if (d == 0) continue;
                const double sc = score (coarse + d);
                if (sc > bestS) { bestS = sc; best = coarse + d; }
            }
        }

        // Sub-sample: parabola through the full-resolution scores around the best lag
        const double y0 = scoreStride (best - 1, 1), y1 = scoreStride (best, 1), y2 = scoreStride (best + 1, 1);
        const double den = y0 - 2.0 * y1 + y2;
        double frac = 0.0;
        if (den < -1.0e-12) // a real peak
            frac = std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5);

        // 'best' was matched against the window at the rounded 'prev'; keep prevF's fraction
        return prevF + ((double) (best - prev) + frac);
    }

    // ---------------------------------------------------------------- correction
    float computeRatio (const Params& p, float P, bool voiced, double dt)
    {
        const float shiftRatio = std::pow (2.0f, p.shiftSemis / 12.0f);
        if (! voiced)
        {
            wasVoiced = false;
            uiDetectedMidi = -1.0f;
            uiCorrectedMidi = -1.0f;
            return shiftRatio;
        }

        const float det = 69.0f + 12.0f * std::log2 ((float) (sr / P) / 440.0f);
        const float shifted = det + p.shiftSemis;
        const int scaleIdx = juce_clamp (p.scale, 0, scales::kNumScales - 1);
        // Hysteresis: the target only switches once the pitch is 25 cents past the
        // midpoint between notes, so it doesn't flicker on held notes
        const int target = scales::nearestNote (shifted, p.key, scales::kScales[scaleIdx].mask, lastTarget, 0.25f);

        if (target != lastTarget) { lastTarget = target; heldTime = 0.0f; }
        else                      { heldTime += (float) dt; }

        // Flex: correction fades out while the voice is between notes (slides, scoops,
        // bends). "Between notes" is measured from the nearest semitone, NOT from the
        // scale target: a steady note that isn't in the key is a whole semitone from
        // its target and must still be moved there, or the key would have no effect.
        // flex 0 -> always correct; flex 1 -> only notes already within ~5 cents of a semitone.
        const float dev = std::abs (std::round (shifted) - shifted);
        float flexWeight = 1.0f;
        if (p.flex > 0.001f)
        {
            const float threshold = 0.5f * (1.0f - p.flex);
            flexWeight = juce_clamp ((threshold - dev) / 0.1f + 0.5f, 0.0f, 1.0f);
        }

        const float corr = ((float) target - shifted) * flexWeight;
        if (! wasVoiced)
        {
            smCorr = p.retuneMs < 1.0f ? corr : 0.0f;
            wasVoiced = true;
        }

        const float held = std::min (1.0f, heldTime / 0.3f);
        const float tau = p.retuneMs * 0.001f * (1.0f + p.humanize * 4.0f * held);
        if (tau < 0.0005f) smCorr = corr;
        else               smCorr += (corr - smCorr) * (1.0f - std::exp ((float) -dt / tau));

        const float outMidi = shifted + p.amount * smCorr;
        uiDetectedMidi = shifted;
        uiCorrectedMidi = outMidi;
        uiTargetNote = target;

        return juce_clamp (std::pow (2.0f, (outMidi - det) / 12.0f), 0.4f, 2.5f);
    }

    // ---------------------------------------------------------------- synthesis
    void placeGrain (const Params& p, float formantF)
    {
        const int64_t sm = (int64_t) std::floor (nextSynth);

        // Nearest analysis mark (scan newest -> oldest)
        float P = unvoicedP;
        bool voiced = false;
        int64_t a = sm;
        int64_t bestDist = INT64_MAX;
        int bestIdx = -1;
        for (int k = 0; k < markCount; ++k)
        {
            const int mi = (markHead - 1 - k) & (kMarks - 1);
            const int64_t d = std::llabs (marks[(size_t) mi].pos - sm);
            if (d < bestDist) { bestDist = d; bestIdx = mi; }
            else if (marks[(size_t) mi].pos < sm) break;
        }
        if (bestIdx >= 0 && (float) bestDist <= marks[(size_t) bestIdx].period)
        {
            const Mark& m = marks[(size_t) bestIdx];
            P = m.period; voiced = m.voiced;
            // Voiced grains snap to the pitch mark; unvoiced (noise) grains stay
            // exactly in place so consonants reconstruct transparently.
            a = voiced ? m.pos : sm;
        }

        float half = std::min (P / formantF, (float) G - 2.0f);
        // Never read input that hasn't arrived yet
        if ((double) a + half * formantF + 2.0 >= (double) n)
        {
            a = sm; P = unvoicedP; voiced = false;
            half = std::min (P / formantF, (float) G - 2.0f);
        }

        const double dt = (double) (sm - lastSynthPos) / sr;
        lastSynthPos = sm;
        const float ratio = computeRatio (p, P, voiced, dt);

        // Grains spaced wider than they are long (pitch lowered / formants
        // raised) leave the classic PSOLA gaps between periods; keep the
        // loudness about the same by compensating the energy lost to them.
        const float hop = voiced ? std::max (P / ratio, 8.0f) : std::max (half, 8.0f);
        const float cover = half / hop;
        const float gain = cover < 1.0f ? std::min (2.0f, 1.0f / std::sqrt (cover)) : 1.0f;

        const int h = std::max (1, (int) half);
        const float invHalf = 1.0f / half;
        constexpr float pi = 3.14159265358979f;
        for (int k = -h; k <= h; ++k)
        {
            const float w = 0.5f + 0.5f * std::cos (pi * (float) k * invHalf);
            const double pos = (double) a + (double) k * formantF;
            const int64_t ip = (int64_t) std::floor (pos);
            const float fr = (float) (pos - (double) ip);
            const size_t i0 = (size_t) (ip & kMask), i1 = (size_t) ((ip + 1) & kMask);
            const float sL = inL[i0] + fr * (inL[i1] - inL[i0]);
            const float sR = inR[i0] + fr * (inR[i1] - inR[i0]);
            const size_t o = (size_t) ((sm + k) & kMask);
            olaL[o] += w * gain * sL;
            olaR[o] += w * gain * sR;
            wsum[o] += w;
        }

        // Voiced: one grain per output period (that's what sets the pitch).
        // Unvoiced noise has no pitch: keep a 50 % overlap (constant-sum Hann)
        // so breaths and consonants come through smooth instead of chopped.
        nextSynth += (double) hop;
    }

    // ---------------------------------------------------------------- state
    double sr = 44100.0, detRate = 11025.0;
    int decim = 4;
    float Pmin = 44.0f, Pmax = 630.0f, unvoicedP = 245.0f;
    int D = 1300, G = 1000;
    int tauMin = 11, tauMax = 160;

    std::vector<float> inL = std::vector<float> (kRing, 0.0f);
    std::vector<float> inR = std::vector<float> (kRing, 0.0f);
    std::vector<float> monoLP = std::vector<float> (kRing, 0.0f);
    std::vector<float> olaL = std::vector<float> (kRing, 0.0f);
    std::vector<float> olaR = std::vector<float> (kRing, 0.0f);
    std::vector<float> wsum = std::vector<float> (kRing, 0.0f);
    std::vector<float> detBuf = std::vector<float> (kDetRing, 0.0f);
    std::vector<float> frame, yin;

    Biquad aa1, aa2;
    float lpCoef = 0.1f, lpState = 0.0f;

    int64_t n = 0, detN = 0;
    int decimCount = 0, hopCount = 0;

    bool curVoiced = false;
    float curPeriod = 245.0f;
    std::array<float, 3> hist {};
    int histCount = 0;

    std::array<Mark, kMarks> marks {};
    int markHead = 0, markCount = 0;
    bool haveMark = false, lastMarkVoiced = false;
    int64_t lastMark = 0;
    double lastMarkF = 0.0;   // exact (sub-sample) position of the last mark

    double nextSynth = 0.0;
    int64_t lastSynthPos = 0;

    float smCorr = 0.0f, heldTime = 0.0f;
    int lastTarget = -1;
    bool wasVoiced = false;

    // Consonant protection
    std::vector<float> protRing = std::vector<float> (kRing, 1.0f);
    float protTarget = 1.0f, protSmooth = 1.0f, protCoef = 0.005f;
    int protOffset = 800;
    float prevMono = 0.0f, hfScale = 1.0f;
    double hfAcc = 0.0, eAcc = 0.0;
};
