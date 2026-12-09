#pragma once
#include <cmath>
#include <initializer_list>

namespace scales
{
    struct Scale
    {
        const char* name;
        int mask; // bit N set = pitch class N semitones above the key is allowed
    };

    constexpr int bits (int a, int b = -1, int c = -1, int d = -1, int e = -1, int f = -1, int g = -1, int h = -1)
    {
        int m = 0;
        for (int v : { a, b, c, d, e, f, g, h })
            if (v >= 0) m |= (1 << v);
        return m;
    }

    // New scales are only ever appended: the Scale parameter stores the index,
    // so reordering would change the scale in saved projects. (Auto Key relies
    // on 1 = Major and 2 = Minor.)
    inline const Scale kScales[] = {
        { "Chromatic",        0xFFF },
        { "Major",            bits (0, 2, 4, 5, 7, 9, 11) },
        { "Minor",            bits (0, 2, 3, 5, 7, 8, 10) },
        { "Harmonic Minor",   bits (0, 2, 3, 5, 7, 8, 11) },
        { "Major Pentatonic", bits (0, 2, 4, 7, 9) },
        { "Minor Pentatonic", bits (0, 3, 5, 7, 10) },
        { "Blues",            bits (0, 3, 5, 6, 7, 10) },
        { "Dorian",           bits (0, 2, 3, 5, 7, 9, 10) },
        { "Phrygian",         bits (0, 1, 3, 5, 7, 8, 10) },
        { "Mixolydian",       bits (0, 2, 4, 5, 7, 9, 10) },
        // ---- added in 1.1
        { "Melodic Minor",    bits (0, 2, 3, 5, 7, 9, 11) },
        { "Lydian",           bits (0, 2, 4, 6, 7, 9, 11) },
        { "Locrian",          bits (0, 1, 3, 5, 6, 8, 10) },
        { "Phrygian Dominant",bits (0, 1, 4, 5, 7, 8, 10) },
        { "Major Blues",      bits (0, 2, 3, 4, 7, 9) },
        { "Harmonic Major",   bits (0, 2, 4, 5, 7, 8, 11) },
        { "Hungarian Minor",  bits (0, 2, 3, 6, 7, 8, 11) },
        { "Double Harmonic",  bits (0, 1, 4, 5, 7, 8, 11) },
        { "Neapolitan Minor", bits (0, 1, 3, 5, 7, 8, 11) },
        { "Japanese (In)",    bits (0, 1, 5, 7, 8) },
        { "Hirajoshi",        bits (0, 2, 3, 7, 8) },
        { "Egyptian",         bits (0, 2, 5, 7, 10) },
        { "Whole Tone",       bits (0, 2, 4, 6, 8, 10) },
        { "Diminished (W-H)", bits (0, 2, 3, 5, 6, 8, 9, 11) },
        { "Bebop Dominant",   bits (0, 2, 4, 5, 7, 9, 10, 11) },
        { "Root + 5th",       bits (0, 7) },   // hard robotic: only root and fifth
        { "Minor Triad",      bits (0, 3, 7) },
        { "Major Triad",      bits (0, 4, 7) },
    };
    constexpr int kNumScales = (int) (sizeof (kScales) / sizeof (kScales[0]));

    inline const char* kKeyNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    inline bool isAllowed (int note, int key, int mask)
    {
        const int pc = ((note - key) % 12 + 12) % 12;
        return ((mask >> pc) & 1) != 0;
    }

    // Nearest allowed MIDI note to 'midi'. Sticks to 'prev' unless another note is
    // clearly closer (hysteresis, in semitones) to avoid flapping between notes.
    inline int nearestNote (float midi, int key, int mask, int prev, float hysteresis)
    {
        const int base = (int) std::lround (midi);
        int best = base;
        float bestDist = 1.0e9f;
        for (int d = -6; d <= 6; ++d)
        {
            const int nn = base + d;
            if (isAllowed (nn, key, mask))
            {
                const float dist = std::abs (midi - (float) nn);
                if (dist < bestDist) { bestDist = dist; best = nn; }
            }
        }
        if (prev >= 0 && prev != best && isAllowed (prev, key, mask)
            && std::abs (midi - (float) prev) < bestDist + hysteresis)
            return prev;
        return best;
    }
}
