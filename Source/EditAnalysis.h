#pragma once
#include <vector>
#include <cmath>
#include <atomic>
#include <algorithm>
#include "EditModel.h"

/*
    Offline analysis for the note editor.

    trackPitch(): YIN on a band-limited ~11 kHz copy of the take, one frame
    every edit::kHop samples. Same detector settings as the real-time engine.

    segmentNotes(): turns the pitch track into notes:
      1. fill short unvoiced gaps (< 30 ms) inside sung phrases
      2. ~50 ms median filter of the pitch
      3. inside each voiced run, start a new note when the pitch settles on
         a different semitone (>= 0.65 st away, stable for ~35 ms) or when
         the level re-attacks (+9 dB after a dip, i.e. a new syllable)
      4. merge fragments shorter than ~60 ms into a neighbour
      5. note center = median of the raw pitch
*/
namespace edit
{
    struct AnalysisBiquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void lowpass (double fs, double fc, double q)
        {
            const double w0 = 2.0 * 3.14159265358979 * std::min (fc, 0.45 * fs) / fs;
            const double cw = std::cos (w0), al = std::sin (w0) / (2.0 * q), a0 = 1.0 + al;
            b0 = (1.0 - cw) * 0.5 / a0; b1 = (1.0 - cw) / a0; b2 = b0; a1 = -2.0 * cw / a0; a2 = (1.0 - al) / a0;
        }
        double process (double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    inline PitchTrack trackPitch (const float* x, int64_t n, double sr, std::atomic<float>* progress = nullptr)
    {
        PitchTrack t;
        t.hop = kHop;
        const int nf = (int) (n / kHop) + 1;
        t.midi.assign ((size_t) nf, 0.0f);
        t.voiced.assign ((size_t) nf, 0);
        t.rms.assign ((size_t) nf, 0.0f);

        const int decim = std::max (1, (int) std::lround (sr / 11025.0));
        const double rate = sr / decim;
        AnalysisBiquad lp1, lp2;
        lp1.lowpass (sr, 0.38 * rate, 0.5412);
        lp2.lowpass (sr, 0.38 * rate, 1.3066);
        std::vector<float> xd ((size_t) (n / decim + 2), 0.0f);
        for (int64_t i = 0, j = 0; i < n; ++i)
        {
            const double y = lp2.process (lp1.process (x[i]));
            if (i % decim == 0 && j < (int64_t) xd.size()) xd[(size_t) j++] = (float) y;
        }

        constexpr int W = 256;
        const int tauMax = (int) std::ceil (rate / 70.0) + 2;
        const int tauMin = std::max (2, (int) std::floor (rate / 1000.0));
        std::vector<float> d ((size_t) tauMax + 2);
        const int64_t nd = (int64_t) xd.size();

        for (int f = 0; f < nf; ++f)
        {
            if (progress != nullptr && (f & 255) == 0) progress->store ((float) f / (float) nf);

            // Level over ±256 samples at full rate
            const int64_t c = (int64_t) f * kHop;
            double e = 0.0; int cnt = 0;
            for (int64_t i = std::max<int64_t> (0, c - 256); i < std::min<int64_t> (n, c + 256); ++i) { e += (double) x[i] * x[i]; ++cnt; }
            t.rms[(size_t) f] = cnt > 0 ? (float) std::sqrt (e / cnt) : 0.0f;
            if (t.rms[(size_t) f] < 0.003f) continue;

            // YIN frame centred on c (decimated domain)
            const int64_t start = c / decim - (W + tauMax) / 2;
            if (start < 0 || start + W + tauMax >= nd) continue;
            const float* fr = xd.data() + start;
            d[0] = 1.0f;
            double running = 0.0;
            for (int tau = 1; tau <= tauMax; ++tau)
            {
                float s = 0.0f;
                for (int j = 0; j < W; ++j) { const float q = fr[j] - fr[j + tau]; s += q * q; }
                running += s;
                d[(size_t) tau] = running > 0.0 ? (float) (s * tau / running) : 1.0f;
            }
            int best = -1;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (d[(size_t) tau] < 0.15f)
                {
                    while (tau + 1 < tauMax && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                    best = tau;
                    break;
                }
            if (best < 0)
            {
                float mn = 1e9f;
                for (int tau = tauMin; tau < tauMax; ++tau) if (d[(size_t) tau] < mn) { mn = d[(size_t) tau]; best = tau; }
                if (mn > 0.3f) continue;
            }
            float tauF = (float) best;
            if (best > 1 && best < tauMax - 1)
            {
                const float y0 = d[(size_t) best - 1], y1 = d[(size_t) best], y2 = d[(size_t) best + 1];
                const float den = y0 - 2.0f * y1 + y2;
                if (std::abs (den) > 1e-9f) tauF += std::clamp (0.5f * (y0 - y2) / den, -0.5f, 0.5f);
            }
            const double hz = rate / tauF;
            t.midi[(size_t) f] = (float) (69.0 + 12.0 * std::log2 (hz / 440.0));
            t.voiced[(size_t) f] = 1;
        }

        // Median-of-3 on voiced runs removes isolated octave glitches
        std::vector<float> m = t.midi;
        for (int f = 1; f + 1 < nf; ++f)
            if (t.voiced[(size_t) f - 1] && t.voiced[(size_t) f] && t.voiced[(size_t) f + 1])
            {
                const float a = t.midi[(size_t) f - 1], b = t.midi[(size_t) f], cc = t.midi[(size_t) f + 1];
                m[(size_t) f] = std::max (std::min (a, b), std::min (std::max (a, b), cc));
            }
        t.midi.swap (m);
        if (progress != nullptr) progress->store (1.0f);
        return t;
    }

    inline std::vector<Note> segmentNotes (PitchTrack& t, double sr, int& nextId)
    {
        const int nf = t.numFrames();
        const double frameSec = (double) t.hop / sr;
        const int gapFill = std::max (1, (int) std::lround (0.030 / frameSec));
        const int medHalf = std::max (1, (int) std::lround (0.025 / frameSec));
        const int stableFrames = std::max (2, (int) std::lround (0.035 / frameSec));
        const int minFrames = std::max (3, (int) std::lround (0.060 / frameSec));
        const int dipLook = std::max (2, (int) std::lround (0.035 / frameSec));

        // 1. fill short gaps (interpolate pitch), so a quick consonant doesn't split a phrase
        std::vector<uint8_t> v = t.voiced;
        std::vector<float> p = t.midi;
        for (int f = 0; f < nf;)
        {
            if (v[(size_t) f]) { ++f; continue; }
            int g = f;
            while (g < nf && ! v[(size_t) g]) ++g;
            if (f > 0 && g < nf && g - f <= gapFill)
                for (int k = f; k < g; ++k)
                {
                    const float a = p[(size_t) f - 1], b = p[(size_t) g];
                    p[(size_t) k] = a + (b - a) * (float) (k - f + 1) / (float) (g - f + 1);
                    v[(size_t) k] = 1;
                }
            f = g;
        }

        // 2. median filter inside voiced runs
        std::vector<float> pm = p;
        for (int f = 0; f < nf; ++f)
        {
            if (! v[(size_t) f]) continue;
            std::vector<float> w;
            for (int g = std::max (0, f - medHalf); g <= std::min (nf - 1, f + medHalf); ++g)
                if (v[(size_t) g]) w.push_back (p[(size_t) g]);
            pm[(size_t) f] = median (std::move (w));
        }

        // 3. segment each voiced run
        struct Seg { int a, b; };
        std::vector<Seg> segs;
        for (int f = 0; f < nf;)
        {
            if (! v[(size_t) f]) { ++f; continue; }
            int b = f;
            while (b < nf && v[(size_t) b]) ++b;

            int segStart = f;
            float q = std::round (pm[(size_t) f]);
            for (int k = f + 1; k < b; ++k)
            {
                bool split = false;
                if (std::abs (pm[(size_t) k] - q) >= 0.65f)
                {
                    const float q2 = std::round (pm[(size_t) k]);
                    bool stable = k + stableFrames <= b;
                    for (int j = k; stable && j < k + stableFrames; ++j)
                        if (std::abs (pm[(size_t) j] - q2) > 0.5f) stable = false;
                    if (stable) { split = true; q = q2; }
                }
                // syllable re-attack: level rises +9 dB from a recent dip
                if (! split && k - segStart > minFrames && k >= dipLook)
                {
                    float mn = 1e9f;
                    for (int j = k - dipLook; j < k; ++j) mn = std::min (mn, t.rms[(size_t) j]);
                    if (t.rms[(size_t) k] > 2.8f * mn && mn < 0.5f * t.rms[(size_t) k])
                    {
                        float peakBefore = 0.0f;
                        for (int j = std::max (segStart, k - 4 * dipLook); j < k - dipLook; ++j) peakBefore = std::max (peakBefore, t.rms[(size_t) j]);
                        if (mn < 0.5f * peakBefore) { split = true; q = std::round (pm[(size_t) k]); }
                    }
                }
                if (split) { segs.push_back ({ segStart, k }); segStart = k; }
            }
            segs.push_back ({ segStart, b });
            f = b;
        }

        // 4. merge short fragments into the neighbour with the closest pitch
        auto segPitch = [&] (const Seg& s)
        {
            std::vector<float> w;
            for (int f = s.a; f < s.b; ++f) w.push_back (pm[(size_t) f]);
            return median (std::move (w));
        };
        bool merged = true;
        while (merged)
        {
            merged = false;
            for (size_t i = 0; i < segs.size(); ++i)
            {
                if (segs[i].b - segs[i].a >= minFrames) continue;
                const bool prevAdj = i > 0 && segs[i - 1].b == segs[i].a;
                const bool nextAdj = i + 1 < segs.size() && segs[i + 1].a == segs[i].b;
                if (! prevAdj && ! nextAdj) continue; // isolated blip: keep (dropped below if tiny)
                const float ps = segPitch (segs[i]);
                const bool toPrev = prevAdj && (! nextAdj || std::abs (segPitch (segs[i - 1]) - ps) <= std::abs (segPitch (segs[i + 1]) - ps));
                if (toPrev) { segs[i - 1].b = segs[i].b; segs.erase (segs.begin() + (long) i); }
                else        { segs[i + 1].a = segs[i].a; segs.erase (segs.begin() + (long) i); }
                merged = true;
                break;
            }
        }

        // 5. notes
        std::vector<Note> notes;
        const int64_t half = t.hop / 2;
        for (const auto& s : segs)
        {
            if (s.b - s.a < std::max (2, minFrames / 2)) continue;
            Note n;
            n.id = nextId++;
            n.start = std::max<int64_t> (0, (int64_t) s.a * t.hop - half);
            n.end = (int64_t) s.b * t.hop - half;
            std::vector<float> w;
            for (int f = s.a; f < s.b; ++f) if (t.voiced[(size_t) f]) w.push_back (t.midi[(size_t) f]);
            n.center = w.empty() ? segPitch (s) : median (std::move (w));
            notes.push_back (n);
        }
        return notes;
    }
}
