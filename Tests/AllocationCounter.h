#pragma once
#include <atomic>

// Global operator new/delete are replaced in AllocationCounter.cpp. While a
// ScopedAllocationCounter is alive, every heap allocation made on *this*
// thread is counted (other threads, e.g. the analysis thread, are ignored).
namespace alloccount
{
    extern std::atomic<long> count;
    extern thread_local bool enabled;

    struct Scoped
    {
        Scoped()  { count = 0; enabled = true; }
        ~Scoped() { enabled = false; }
        long get() const { return count.load(); }
    };
}
