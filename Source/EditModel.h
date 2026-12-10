#pragma once
#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include "Scales.h"

/*
    Data model for the note editor (capture/transfer mode).

    A take is a mono recording of the vocal, positioned on the host timeline
    at 'origin' (host sample position of take sample 0). Analysis produces a
    pitch track (one frame every kHop samples) and a list of notes. Each note
    carries its edits; rendering turns (audio, track, notes) into new audio.
*/
namespace edit
{
    constexpr int kHop = 256; // pitch-track frame spacing in samples (~5.3 ms @ 48 kHz)

    struct Note
    {
        int id = 0;
        int64_t start = 0, end = 0;   // take samples (source position, before timing edits)
        float center = 60.0f;         // detected pitch (median, MIDI)
        float pitchOffset = 0.0f;     // semitones
        float driftCorrection = 0.0f; // 0..1: flatten slow pitch drift inside the note
        float vibratoCorrection = 0.0f; // 0..1: flatten vibrato / fast wobble
        float formant = 0.0f;         // semitones
        float gainDb = 0.0f;
        bool muted = false;           // silenced (e.g. a breath), with short fades inside the note
        int64_t timeOffset = 0;       // samples (+ = later)

        float targetPitch() const { return center + pitchOffset; }
        int64_t outStart() const  { return start + timeOffset; }
        int64_t outEnd() const    { return end + timeOffset; }
        int64_t length() const    { return end - start; }

        bool isPitchEdited() const
        {
            return std::abs (pitchOffset) > 0.001f || driftCorrection > 0.001f
                || vibratoCorrection > 0.001f || std::abs (formant) > 0.01f;
        }

        bool operator== (const Note& o) const
        {
            return id == o.id && start == o.start && end == o.end && center == o.center
                && pitchOffset == o.pitchOffset && driftCorrection == o.driftCorrection
                && vibratoCorrection == o.vibratoCorrection && formant == o.formant
                && gainDb == o.gainDb && muted == o.muted && timeOffset == o.timeOffset;
        }
        bool operator!= (const Note& o) const { return ! (*this == o); }
    };

    struct PitchTrack
    {
        int hop = kHop;
        std::vector<float> midi;      // detected pitch per frame (valid where voiced)
        std::vector<uint8_t> voiced;
        std::vector<float> rms;

        int numFrames() const { return (int) midi.size(); }
        int frameOf (int64_t sample) const
        {
            return (int) std::clamp<int64_t> ((sample + hop / 2) / hop, 0, (int64_t) midi.size() - 1);
        }
    };

    // Per-frame edit curves used by the renderer (and to draw the edited pitch)
    struct Curves
    {
        std::vector<float> correction; // semitones to add to the detected pitch
        std::vector<float> formant;    // semitones
        std::vector<float> gainDb;
        std::vector<uint8_t> edited;   // frame needs the PSOLA path
    };

    inline float median (std::vector<float> v)
    {
        if (v.empty()) return 0.0f;
        const auto mid = v.begin() + (long) (v.size() / 2);
        std::nth_element (v.begin(), mid, v.end());
        return *mid;
    }

    // Median detected pitch over a sample range (voiced frames only)
    inline float medianPitch (const PitchTrack& t, int64_t start, int64_t end, float fallback)
    {
        if (t.numFrames() == 0) return fallback;
        std::vector<float> v;
        for (int f = t.frameOf (start); f <= t.frameOf (end - 1); ++f)
            if (t.voiced[(size_t) f]) v.push_back (t.midi[(size_t) f]);
        return v.empty() ? fallback : median (std::move (v));
    }

    inline int snapToScale (float midi, int key, int scaleMask)
    {
        return scales::nearestNote (midi, key, scaleMask, -1, 0.0f);
    }

    /*
        Edited pitch inside a note:
            slow(t)  = ~150 ms moving average of the detected pitch p(t)
            drift    = slow - center         (scaled by 1 - driftCorrection)
            vibrato  = p - slow              (scaled by 1 - vibratoCorrection)
            edited   = center + pitchOffset + drift' + vibrato'
        correction = edited - p. Outside notes the correction is 0. Curves are
        lightly smoothed (~35 ms) so note boundaries don't click.
    */
    inline Curves computeCurves (const PitchTrack& t, const std::vector<Note>& notes)
    {
        const int nf = t.numFrames();
        Curves c;
        c.correction.assign ((size_t) nf, 0.0f);
        c.formant.assign ((size_t) nf, 0.0f);
        c.gainDb.assign ((size_t) nf, 0.0f);
        c.edited.assign ((size_t) nf, 0);
        if (nf == 0) return c;

        constexpr int kSlowHalf = 13; // ±13 frames ≈ ±70 ms
        for (const auto& n : notes)
        {
            const int fa = t.frameOf (n.start), fb = t.frameOf (n.end - 1);
            const bool pitchEdit = n.isPitchEdited();
            for (int f = fa; f <= fb; ++f)
            {
                c.gainDb[(size_t) f] = n.gainDb;
                c.formant[(size_t) f] = n.formant;
                c.edited[(size_t) f] = pitchEdit ? 1 : 0;
                if (! pitchEdit) continue;

                if (! t.voiced[(size_t) f]) { c.correction[(size_t) f] = n.pitchOffset; continue; }

                double sum = 0.0; int cnt = 0;
                for (int g = std::max (fa, f - kSlowHalf); g <= std::min (fb, f + kSlowHalf); ++g)
                    if (t.voiced[(size_t) g]) { sum += t.midi[(size_t) g]; ++cnt; }
                const float p = t.midi[(size_t) f];
                const float slow = cnt > 0 ? (float) (sum / cnt) : p;
                const float drift = (slow - n.center) * (1.0f - n.driftCorrection);
                const float vib = (p - slow) * (1.0f - n.vibratoCorrection);
                c.correction[(size_t) f] = (n.center + n.pitchOffset + drift + vib) - p;
            }
        }

        // Smooth curves (±3 frames) to soften note boundaries
        auto smooth = [nf] (std::vector<float>& v)
        {
            std::vector<float> s ((size_t) nf);
            for (int f = 0; f < nf; ++f)
            {
                double sum = 0.0; int cnt = 0;
                for (int g = std::max (0, f - 3); g <= std::min (nf - 1, f + 3); ++g) { sum += v[(size_t) g]; ++cnt; }
                s[(size_t) f] = (float) (sum / cnt);
            }
            v.swap (s);
        };
        smooth (c.correction);
        smooth (c.formant);
        smooth (c.gainDb);

        // Widen the 'edited' flag by the smoothing span so ramps are rendered too
        std::vector<uint8_t> e = c.edited;
        for (int f = 0; f < nf; ++f)
            if (c.edited[(size_t) f])
                for (int g = std::max (0, f - 4); g <= std::min (nf - 1, f + 4); ++g) e[(size_t) g] = 1;
        c.edited.swap (e);
        return c;
    }

    // Split a note at a source sample position; returns false if too close to an edge
    inline bool splitNote (std::vector<Note>& notes, int noteId, int64_t at, const PitchTrack& t, int& nextId,
                           int64_t minLen)
    {
        for (size_t i = 0; i < notes.size(); ++i)
        {
            if (notes[i].id != noteId) continue;
            Note a = notes[i];
            if (at - a.start < minLen || a.end - at < minLen) return false;
            Note b = a;
            a.end = at;
            b.start = at;
            b.id = nextId++;
            // Keep each half's target pitch where it was (offset follows the new center)
            const float target = a.targetPitch();
            a.center = medianPitch (t, a.start, a.end, a.center);
            b.center = medianPitch (t, b.start, b.end, b.center);
            if (std::abs (a.pitchOffset) > 0.001f) { a.pitchOffset = target - a.center; b.pitchOffset = target - b.center; }
            notes[i] = a;
            notes.insert (notes.begin() + (long) i + 1, b);
            return true;
        }
        return false;
    }

    // Merges the notes in 'ids' into one note spanning the first one's start to
    // the last one's end (source positions). The notes must be neighbours: no
    // other note may start in between. The merged note keeps the first note's
    // id, settings and target pitch. Returns false (and changes nothing) if
    // fewer than two notes are given or they aren't neighbours.
    inline bool mergeNotes (std::vector<Note>& notes, const std::vector<int>& ids, const PitchTrack& t)
    {
        std::vector<size_t> idx;
        for (size_t i = 0; i < notes.size(); ++i)
            if (std::find (ids.begin(), ids.end(), notes[i].id) != ids.end())
                idx.push_back (i);
        if (idx.size() < 2) return false;

        std::sort (idx.begin(), idx.end(), [&] (size_t a, size_t b) { return notes[a].start < notes[b].start; });
        const size_t firstIdx = idx.front();
        const int64_t s = notes[firstIdx].start;
        int64_t e = s;
        for (size_t i : idx) e = std::max (e, notes[i].end);

        // Neighbours only: an unselected note starting inside the span blocks the merge
        for (size_t i = 0; i < notes.size(); ++i)
            if (std::find (idx.begin(), idx.end(), i) == idx.end() && notes[i].start >= s && notes[i].start < e)
                return false;

        Note m = notes[firstIdx];
        const float target = m.targetPitch();
        m.start = s;
        m.end = e;
        m.center = medianPitch (t, s, e, m.center);
        m.pitchOffset = std::abs (m.pitchOffset) > 0.001f ? target - m.center : 0.0f;

        std::vector<Note> out;
        out.reserve (notes.size() - idx.size() + 1);
        for (size_t i = 0; i < notes.size(); ++i)
        {
            if (i == firstIdx) out.push_back (m);
            else if (std::find (idx.begin(), idx.end(), i) == idx.end()) out.push_back (notes[i]);
        }
        notes = std::move (out);
        return true;
    }
}
