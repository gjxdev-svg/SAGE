#pragma once

// Put this file in Editor/UI/EditorPanels.h
//
// The editor's standard panels. Each one is a plain function that draws its contents (EditorShell supplies the window)
// and edits the scene only through EditorContext, so every change is undoable.

#include "UI/ConsolePanel.h"   // ConsoleLog
#include "UI/EditorContext.h"

#include <string>

namespace Sage {

	void DrawHierarchyPanel(EditorContext& ctx);
	void DrawInspectorPanel(EditorContext& ctx);
	void DrawAssetBrowserPanel(EditorContext& ctx);

} // namespace Sage