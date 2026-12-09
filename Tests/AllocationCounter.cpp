#include "AllocationCounter.h"
#include <cstdlib>
#include <new>
#include <cstdio>
#include <juce_core/juce_core.h>

namespace alloccount
{
    std::atomic<long> count { 0 };
    thread_local bool enabled = false;
}

static void* countedAlloc (std::size_t size)
{
    if (alloccount::enabled)
    {
        ++alloccount::count;
        // Set AMETHYST_ALLOC_TRACE=1 to print where a counted allocation came from
        static const bool trace = std::getenv ("AMETHYST_ALLOC_TRACE") != nullptr;
        if (trace)
        {
            alloccount::enabled = false; // the backtrace itself allocates
            std::printf ("\n--- allocation of %zu bytes on the audio thread ---\n%s\n", size,
                         juce::SystemStats::getStackBacktrace().toRawUTF8());
            alloccount::enabled = true;
        }
    }
    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc();
}

void* operator new (std::size_t size)                                { return countedAlloc (size); }
void* operator new[] (std::size_t size)                              { return countedAlloc (size); }
void* operator new (std::size_t size, const std::nothrow_t&) noexcept
{
    try { return countedAlloc (size); } catch (...) { return nullptr; }
}
void* operator new[] (std::size_t size, const std::nothrow_t&) noexcept
{
    try { return countedAlloc (size); } catch (...) { return nullptr; }
}
void operator delete (void* p) noexcept                              { std::free (p); }
void operator delete[] (void* p) noexcept                            { std::free (p); }
void operator delete (void* p, std::size_t) noexcept                 { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept               { std::free (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept       { std::free (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept     { std::free (p); }
