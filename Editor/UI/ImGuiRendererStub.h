#pragma once

// Stands in for ImGuiRenderer in builds without Dear ImGui (the exported game's player). Application only creates the
// real renderer when ApplicationConfig::enableImGui is set, and the player never sets it, so none of this runs.

#include "RHI/RHI.h"

#include <SDL3/SDL.h>

class ImGuiRenderer {
public:
    ImGuiRenderer(SDL_Window*, RHI::Device&) {}
    bool IsValid() const { return false; }
    bool WantCaptureKeyboard() const { return false; }
    bool WantCaptureMouse() const { return false; }
    void ProcessEvent(const SDL_Event&) {}
    void BeginFrame() {}
    void EndFrame(RHI::CommandList*) {}
};
