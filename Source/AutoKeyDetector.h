#pragma once
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <functional>
#include <vector>
#include "KeyAnalyzer.h"

/*
    Real-time-safe bridge between the audio thread and KeyAnalyzer.

    Audio thread:   pushSample()/beginPush()/endPush() write mono samples into a
                    lock-free single-producer/single-consumer ring (AbstractFifo).
                    No allocation, no locks, no FFT.
    Background:     a juce::Thread drains the ring, runs the analysis and
                    publishes results through atomics. When a new key locks, it
                    calls onKeyLocked (the processor forwards that to the message
                    thread with MessageManager::callAsync).
*/
class AutoKeyDetector : private juce::Thread
{
public:
    AutoKeyDetector() : juce::Thread ("Amethyst key detection") {}
    ~AutoKeyDetector() override { stop(); }

    // Called with the newly locked key (0..23) and confidence 0..1, on the analysis thread
    std::function<void (int, float)> onKeyLocked;

    // Published results (read by UI / processor)
    std::atomic<int>   lockedKey { -1 };
    std::atomic<float> lockedConfidence { 0.0f };
    std::atomic<int>   alternativeKey { -1 };
    std::atomic<bool>  listening { true };   // true until a key has been found (after start / Re-detect)
    std::atomic<float> analysedSeconds { 0.0f };

    void prepare (double sampleRate)
    {
        stop();
        fifo.reset();
        buffer.assign ((size_t) kFifoSize, 0.0f);
        readBuf.assign ((size_t) kReadChunk, 0.0f);
        analyzer.prepare (sampleRate);

        const int restored = lockedKey.load();
        if (restored >= 0)
        {
            analyzer.setLocked (restored, lockedConfidence.load());
            listening = false;
        }
        startThread (juce::Thread::Priority::low);
    }

    void stop()
    {
        if (isThreadRunning())
            stopThread (2000);
    }

    // ---- Audio thread API (lock-free, allocation-free) ---------------------
    // Write n samples produced by 'get(i)' (i = 0..n-1). Drops samples if the
    // analysis thread has fallen behind (the ring holds ~10 s at 48 kHz).
    template <typename Fn>
    void push (int n, Fn&& get)
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) buffer[(size_t) (s1 + i)] = get (i);
        for (int i = 0; i < n2; ++i) buffer[(size_t) (s2 + i)] = get (n1 + i);
        fifo.finishedWrite (n1 + n2);
    }

    // ---- Any thread ---------------------------------------------------------
    void requestRedetect()
    {
        redetectRequested = true;
        listening = true;
        notify();
    }

    // Restore from saved state (call before prepare(), or any time)
    void restoreLocked (int key, float confidence)
    {
        lockedKey = key;
        lockedConfidence = confidence;
        listening = key < 0;
        restorePending = true;
    }

private:
    static constexpr int kFifoSize = 1 << 19;
    static constexpr int kReadChunk = 4096;

    void run() override
    {
        while (! threadShouldExit())
        {
            if (redetectRequested.exchange (false))
                analyzer.resetHistory();

            if (restorePending.exchange (false) && lockedKey.load() >= 0)
                analyzer.setLocked (lockedKey.load(), lockedConfidence.load());

            bool didWork = false;
            while (fifo.getNumReady() > 0 && ! threadShouldExit())
            {
                int s1, n1, s2, n2;
                fifo.prepareToRead (juce::jmin (kReadChunk, fifo.getNumReady()), s1, n1, s2, n2);
                std::copy (buffer.begin() + s1, buffer.begin() + s1 + n1, readBuf.begin());
                std::copy (buffer.begin() + s2, buffer.begin() + s2 + n2, readBuf.begin() + n1);
                fifo.finishedRead (n1 + n2);
                analyzer.process (readBuf.data(), n1 + n2);
                didWork = true;
            }

            if (didWork)
            {
                int key; float conf;
                const bool newLock = analyzer.consumeNewLock (key, conf);

                lockedKey = analyzer.getLockedKey();
                lockedConfidence = analyzer.getLockedConfidence();
                alternativeKey = analyzer.getAlternativeKey();
                analysedSeconds = (float) analyzer.getAnalysedSeconds();
                listening = analyzer.isRelocking() || analyzer.getLockedKey() < 0;

                if (newLock && onKeyLocked)
                    onKeyLocked (key, conf);
            }

            wait (40);
        }
    }

    juce::AbstractFifo fifo { kFifoSize };
    std::vector<float> buffer = std::vector<float> ((size_t) kFifoSize, 0.0f);
    std::vector<float> readBuf = std::vector<float> ((size_t) kReadChunk, 0.0f);
    KeyAnalyzer analyzer;
    std::atomic<bool> redetectRequested { false }, restorePending { false };
};
