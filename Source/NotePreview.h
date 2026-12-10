#pragma once
#include <atomic>
#include <cmath>

/*
    Reference tone for the note editor: clicking a piano key plays that note
    so you can hear where to drag a vocal note.

    The UI thread calls noteOn()/noteOff(); the audio thread mixes the tone
    into the plugin output in process(). Lock-free and allocation-free.

    Sound: a soft electric-piano-like tone (fundamental + a little 2nd and 3rd
    harmonic) with a quick attack, a gentle decay to a sustain level while the
    key is held, and a short release. Changing notes while one is sounding
    keeps the phase continuous, so dragging along the keys doesn't click.
*/
class NotePreview
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        attackStep = (float) (1.0 / (0.004 * sr));                       // 4 ms
        decayCoef = (float) (1.0 - std::exp (-1.0 / (0.35 * sr)));      // to sustain
        releaseCoef = (float) (1.0 - std::exp (-1.0 / (0.06 * sr)));     // 60 ms
        reset();
    }

    void reset() noexcept
    {
        phase = 0.0;
        env = 0.0f;
        attacking = false;
        playing = -1;
        lastWant = -1;
    }

    // ---- UI thread ----------------------------------------------------------
    void noteOn (int midiNote) noexcept { requested.store (midiNote, std::memory_order_relaxed); }
    void noteOff() noexcept             { requested.store (-1, std::memory_order_relaxed); }
    int  getRequestedNote() const noexcept { return requested.load (std::memory_order_relaxed); }

    // ---- audio thread -------------------------------------------------------
    // Adds the tone to L (and R if not null).
    void process (float* L, float* R, int numSamples) noexcept
    {
        const int want = requested.load (std::memory_order_relaxed);
        if (want < 0 && env <= 0.0f)
            return; // idle: no cost

        // New note, or the same key pressed again while it was still fading out
        if (want >= 0 && (want != playing || lastWant < 0))
        {
            playing = want;
            phaseInc = 2.0 * 3.14159265358979323846 * 440.0 * std::pow (2.0, (want - 69) / 12.0) / sr;
            attacking = true; // re-strike on every new note
        }
        lastWant = want;

        constexpr float kLevel = 0.16f;   // about -16 dBFS peak
        constexpr float kSustain = 0.55f;
        constexpr double twoPi = 2.0 * 3.14159265358979323846;

        for (int i = 0; i < numSamples; ++i)
        {
            if (want < 0)
            {
                env -= releaseCoef * env;
                if (env < 1.0e-4f) { env = 0.0f; playing = -1; break; }
            }
            else if (attacking)
            {
                env += attackStep;
                if (env >= 1.0f) { env = 1.0f; attacking = false; }
            }
            else
            {
                env += decayCoef * (kSustain - env);
            }

            const double p = phase;
            const float s = (float) (std::sin (p) + 0.35 * std::sin (2.0 * p) + 0.12 * std::sin (3.0 * p));
            const float y = kLevel * env * s;
            L[i] += y;
            if (R != nullptr) R[i] += y;

            phase += phaseInc;
            if (phase >= twoPi) phase -= twoPi;
        }
    }

private:
    std::atomic<int> requested { -1 };
    double sr = 44100.0, phase = 0.0, phaseInc = 0.0;
    float env = 0.0f, attackStep = 0.005f, decayCoef = 0.0001f, releaseCoef = 0.0004f;
    bool attacking = false;
    int playing = -1, lastWant = -1;
};
