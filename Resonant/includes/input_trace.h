#pragma once

#ifdef TD_INPUT_LOG
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

struct TraceFlow
{
    volatile LONG incoming{};
    volatile LONG blocked{};
    volatile LONG dispatched{};
};

struct TraceEvent
{
    int64_t ms;
    DWORD thread;
    char* name;
    uint64_t value;
};

struct TraceEvents
{
    TraceEvent items[128]{};
    uint32_t size{};
    uint32_t dropped{};
};

enum TraceMask : uint32_t
{
    systemCommandMask = 0xFFF0,
};

// Debug only. The hot paths count messages by category, never by key or text.
inline volatile LONG tracePresents{}, traceTicks{}, traceSnapshots{}, traceWarps{}, traceDeferred{};
inline volatile HWND traceCursor{};
void traceNote(char* event, uint64_t value = 0);
void traceIncoming(UINT message);
void traceBlocked(UINT message);
void traceWatch(HWND window);
void traceSample(FILE* output);
void traceRun(char* build);

#define TD_TRACE(call) call
#else
#define TD_TRACE(call) ((void)0)
#endif
