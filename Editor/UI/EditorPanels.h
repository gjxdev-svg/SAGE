#pragma once

// Put this file in Editor/UI/EditorPanels.h
//
// The editor's standard panels. Each one is a plain function that draws its contents (EditorShell supplies the window)
// and edits the scene only through EditorContext, so every change is undoable.

#include "Core/Log.h"
#include "UI/EditorContext.h"

#include <deque>
#include <mutex>
#include <string>

namespace Sage {

void DrawHierarchyPanel(EditorContext& ctx);
void DrawInspectorPanel(EditorContext& ctx);
void DrawAssetBrowserPanel(EditorContext& ctx);

// Collects log lines (engine, script build output, C# Log.Info ...). Thread-safe: Add() may be called from any thread.
class ConsoleLog {
public:
    void Add(LogLevel level, const std::string& line);
    void Clear();
    void Draw();

private:
    struct Line { LogLevel level; std::string text; };

    std::mutex        m_mutex;
    std::deque<Line>  m_lines;
    bool m_showInfo = true, m_showWarn = true, m_showError = true;
    bool m_autoScroll = true;
    char m_filter[64] = {};
};

} // namespace Sage
