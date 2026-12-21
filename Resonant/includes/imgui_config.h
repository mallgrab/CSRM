#pragma once

// Luau builds its widgets on the fixed-update thread. DXGI can present on
// another thread, so one context must never replace the other's current one.
struct ImGuiContext;
inline thread_local ImGuiContext* resonantContext = nullptr;
#define GImGui resonantContext
