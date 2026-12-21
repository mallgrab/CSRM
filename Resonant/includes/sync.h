#pragma once

#include <windows.h>
#include <stdint.h>

// Keep the lock local to the block, including early exits.
struct ScopedLock
{
    SRWLOCK& mutex;

    explicit ScopedLock(SRWLOCK& lock) : mutex(lock)
    {
        AcquireSRWLockExclusive(&mutex);
    }

    ~ScopedLock()
    {
        ReleaseSRWLockExclusive(&mutex);
    }
};

inline double seconds()
{
    LARGE_INTEGER counter;
    LARGE_INTEGER frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
}
