#pragma once
#include <cmath>

/*
    Krumhansl-Kessler key profiles + Pearson correlation over all 24 keys.
    Key index convention used across the plugin:
        0..11  = C..B major
        12..23 = C..B minor
*/
namespace keydetect
{
    struct Result
    {
        int best = -1;          // 0..23
        int second = -1;        // 0..23 (often the relative major/minor)
        float bestScore = 0.0f; // Pearson r of the winner
        float margin = 0.0f;    // best - second
        float scores[24] = {};  // combined score of every key
    };

    // Weight of the bass-tonic cue. Pitch-class profiles alone can't separate
    // relative keys (Am-F-C-G has exactly the notes of C major); the bass /
    // 808 sitting on the tonic is what tells them apart in real beats.
    constexpr double kBassTonicWeight = 0.5;

    // Margin of a given key over the best of all the others (negative if it isn't the best)
    inline float marginOf (const Result& r, int key)
    {
        if (key < 0 || key > 23) return 0.0f;
        float other = -1e9f;
        for (int k = 0; k < 24; ++k)
            if (k != key) other = r.scores[k] > other ? r.scores[k] : other;
        return r.scores[key] - other;
    }

    inline int root (int keyIndex)    { return keyIndex % 12; }
    inline bool isMinor (int keyIndex) { return keyIndex >= 12; }

    inline float correlate (const double* chroma, const double* profile, int rotation)
    {
        double mc = 0, mp = 0;
        for (int i = 0; i < 12; ++i) { mc += chroma[i]; mp += profile[i]; }
        mc /= 12.0; mp /= 12.0;
        double num = 0, dc = 0, dp = 0;
        for (int i = 0; i < 12; ++i)
        {
            const double c = chroma[(i + rotation) % 12] - mc;
            const double p = profile[i] - mp;
            num += c * p; dc += c * c; dp += p * p;
        }
        return dc > 0 && dp > 0 ? (float) (num / std::sqrt (dc * dp)) : 0.0f;
    }

    // chroma: normalised pitch-class energy; bassChroma: same for 60-250 Hz
    // (may be nullptr). Score = Pearson r + kBassTonicWeight * (bass share of
    // the key's tonic - 1/12).
    inline Result detect (const double* chroma, const double* bassChroma = nullptr)
    {
        static const double major[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        static const double minor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

        Result r;
        float s1 = -2.0f, s2 = -2.0f;
        for (int k = 0; k < 24; ++k)
        {
            float s = correlate (chroma, k < 12 ? major : minor, k % 12);
            if (bassChroma != nullptr)
                s += (float) (kBassTonicWeight * (bassChroma[k % 12] - 1.0 / 12.0));
            r.scores[k] = s;
            if (s > s1)      { s2 = s1; r.second = r.best; s1 = s; r.best = k; }
            else if (s > s2) { s2 = s; r.second = k; }
        }
        r.bestScore = s1;
        r.margin = s1 - s2;
        return r;
    }
}
