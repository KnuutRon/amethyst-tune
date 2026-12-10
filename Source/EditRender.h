#pragma once
#include <vector>
#include <cmath>
#include <algorithm>
#include "EditModel.h"

/*
    Offline render of an edited take. Because the whole take is known, the
    renderer can use the exact pitch track, look ahead freely and has no
    latency, so it's cleaner than the real-time path.

    Stage A (pitch/formant): TD-PSOLA over the take. Analysis marks are found
      from the pitch track (snapped to waveform peaks); each synthesis grain
      gets the ratio 2^(correction/12) and formant factor of its frame.
      Frames that aren't edited keep the original audio bit-for-bit
      (10 ms crossfades between original and PSOLA output).
    Stage B (gain + timing): per-note gain, then notes with a time offset are
      cut out (5 ms fades) and pasted at their new position; the destination
      region of the underlying audio is ducked so it doesn't double up.
*/
namespace edit
{
    struct Mark { int64_t pos; float period; bool voiced; };

    inline std::vector<Mark> findMarks (const float* x, int64_t n, double sr, const PitchTrack& t)
    {
        // Light lowpass for stable peak picking
        std::vector<float> lp ((size_t) n);
        const float a = (float) (1.0 - std::exp (-2.0 * 3.14159265358979 * 900.0 / sr));
        float s = 0.0f;
        for (int64_t i = 0; i < n; ++i) { s += a * (x[i] - s); lp[(size_t) i] = s; }

        const float unvoicedP = (float) (sr / 180.0);
        std::vector<Mark> marks;
        double pos = 0.0;
        while (pos < (double) n)
        {
            const int f = t.frameOf ((int64_t) pos);
            const bool voiced = t.numFrames() > 0 && t.voiced[(size_t) f];
            const float P = voiced ? (float) (sr / (440.0 * std::pow (2.0, (t.midi[(size_t) f] - 69.0) / 12.0))) : unvoicedP;
            int64_t c = (int64_t) std::llround (pos);
            if (voiced && ! marks.empty())
            {
                const int r = (int) (0.25f * P);
                float best = -1e9f; int64_t bp = c;
                for (int64_t j = std::max<int64_t> (0, c - r); j <= std::min<int64_t> (n - 1, c + r); ++j)
                    if (lp[(size_t) j] > best) { best = lp[(size_t) j]; bp = j; }
                c = bp;
            }
            marks.push_back ({ c, P, voiced });
            pos = (double) c + P;
        }
        return marks;
    }

    // Stage A: pitch + formant (returns a buffer the same length as the take)
    inline std::vector<float> renderPitch (const std::vector<float>& x, double sr, const PitchTrack& t, const Curves& cv)
    {
        const int64_t n = (int64_t) x.size();
        std::vector<float> out (x);
        bool any = false;
        for (auto e : cv.edited) if (e) { any = true; break; }
        if (! any || n == 0) return out;

        const auto marks = findMarks (x.data(), n, sr, t);
        std::vector<float> ola ((size_t) n, 0.0f), wsum ((size_t) n, 0.0f);
        const float maxHalf = (float) (sr / 70.0 * 1.6);
        constexpr float pi = 3.14159265358979f;

        size_t mi = 0;
        double ts = 0.0;
        while (ts < (double) n)
        {
            const int64_t sm = (int64_t) ts;
            while (mi + 1 < marks.size() && std::llabs (marks[mi + 1].pos - sm) <= std::llabs (marks[mi].pos - sm)) ++mi;
            const Mark& m = marks[mi];
            const int f = t.frameOf (sm);
            const bool voiced = m.voiced;
            const float ratio = voiced ? std::clamp (std::pow (2.0f, cv.correction[(size_t) f] / 12.0f), 0.25f, 4.0f) : 1.0f;
            const float ff = std::pow (2.0f, std::clamp (cv.formant[(size_t) f], -12.0f, 12.0f) / 12.0f);
            const int64_t a = voiced ? m.pos : sm;
            const float half = std::min (m.period / ff, maxHalf);
            const int h = std::max (1, (int) half);

            if (cv.edited[(size_t) f])
            {
                for (int k = -h; k <= h; ++k)
                {
                    const int64_t o = sm + k;
                    if (o < 0 || o >= n) continue;
                    const double src = (double) a + (double) k * ff;
                    const int64_t i0 = (int64_t) std::floor (src);
                    if (i0 < 0 || i0 + 1 >= n) continue;
                    const float fr = (float) (src - (double) i0);
                    const float w = 0.5f + 0.5f * std::cos (pi * (float) k / half);
                    ola[(size_t) o] += w * (x[(size_t) i0] + fr * (x[(size_t) i0 + 1] - x[(size_t) i0]));
                    wsum[(size_t) o] += w;
                }
            }
            ts += std::max (8.0, (double) (m.period / ratio));
        }

        // Crossfade original <-> PSOLA by the per-frame 'edited' flag (10 ms ramps)
        const float rampStep = (float) (1.0 / (0.010 * sr));
        float mix = 0.0f;
        for (int64_t i = 0; i < n; ++i)
        {
            const float target = cv.edited[(size_t) t.frameOf (i)] ? 1.0f : 0.0f;
            mix = target > mix ? std::min (target, mix + rampStep) : std::max (target, mix - rampStep);
            if (mix > 0.0f)
            {
                const float y = ola[(size_t) i] / std::max (wsum[(size_t) i], 0.3f);
                out[(size_t) i] = x[(size_t) i] + mix * (y - x[(size_t) i]);
            }
        }
        return out;
    }

    // Stage B: gain, then timing moves
    inline std::vector<float> renderTimingAndGain (const std::vector<float>& a, double sr, const PitchTrack& t,
                                                   const Curves& cv, const std::vector<Note>& notes)
    {
        const int64_t n = (int64_t) a.size();
        std::vector<float> g (a);
        if (t.numFrames() > 0)
            for (int64_t i = 0; i < n; ++i)
            {
                const float db = cv.gainDb[(size_t) t.frameOf (i)];
                if (db != 0.0f) g[(size_t) i] *= std::pow (10.0f, db / 20.0f);
            }

        const int64_t fade = std::max<int64_t> (16, (int64_t) (0.005 * sr));
        auto fadeShape = [fade] (int64_t i, int64_t len)
        {
            const float in = std::min (1.0f, (float) i / (float) fade);
            const float out = std::min (1.0f, (float) (len - 1 - i) / (float) fade);
            return std::max (0.0f, std::min (in, out));
        };

        // Muted notes: silence, with 5 ms fades inside the note so neighbours are untouched
        for (const auto& nt : notes)
        {
            if (! nt.muted) continue;
            const int64_t len = nt.length();
            for (int64_t i = 0; i < len; ++i)
            {
                const int64_t s = nt.start + i;
                if (s >= 0 && s < n) g[(size_t) s] *= 1.0f - fadeShape (i, len);
            }
        }

        bool anyMove = false;
        for (const auto& nt : notes) if (nt.timeOffset != 0) { anyMove = true; break; }
        if (! anyMove) return g;

        // Duck the source and destination regions of every moved note
        std::vector<float> keep ((size_t) n, 1.0f);
        auto duck = [&] (int64_t s, int64_t e)
        {
            for (int64_t i = std::max<int64_t> (0, s); i < std::min (n, e); ++i)
                keep[(size_t) i] = std::min (keep[(size_t) i], 1.0f - fadeShape (i - s, e - s));
        };
        for (const auto& nt : notes)
            if (nt.timeOffset != 0) { duck (nt.start, nt.end); duck (nt.outStart(), nt.outEnd()); }

        std::vector<float> y ((size_t) n);
        for (int64_t i = 0; i < n; ++i) y[(size_t) i] = g[(size_t) i] * keep[(size_t) i];

        for (const auto& nt : notes)
        {
            if (nt.timeOffset == 0) continue;
            const int64_t len = nt.length();
            for (int64_t i = 0; i < len; ++i)
            {
                const int64_t src = nt.start + i, dst = nt.outStart() + i;
                if (src < 0 || src >= n || dst < 0 || dst >= n) continue;
                y[(size_t) dst] += g[(size_t) src] * fadeShape (i, len);
            }
        }
        return y;
    }

    inline std::vector<float> render (const std::vector<float>& x, double sr, const PitchTrack& t, const std::vector<Note>& notes)
    {
        const auto cv = computeCurves (t, notes);
        return renderTimingAndGain (renderPitch (x, sr, t, cv), sr, t, cv, notes);
    }
}
