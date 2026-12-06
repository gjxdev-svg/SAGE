#pragma once

// Put this file in Editor/UI/InfiniteDrag.h
//
// "Infinite" mouse drags, like Blender and Unity: while a number field is being scrubbed (or the Scene view is being
// panned) and the pointer reaches the edge of the window, it jumps to the opposite edge so the drag can go on forever.
//
// A widget calls Request() every frame it is being dragged. ImGuiRenderer::BeginFrame does the jump on the next frame.

namespace Sage::InfiniteDrag {

    inline bool g_requested = false;

    inline void Request() { g_requested = true; }

} // namespace Sage::InfiniteDrag
