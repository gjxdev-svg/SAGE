#pragma once

// Put this file in Editor/UI/EditorPanels.h
//
// The editor's standard panels. Each one is a plain function that draws its contents (EditorShell supplies the window)
// and edits the scene only through EditorContext, so every change is undoable.

#include "UI/ConsolePanel.h"   // ConsoleLog
#include "UI/EditorContext.h"

#include <filesystem>
#include <vector>
#include <string>

namespace Sage {

	void DrawHierarchyPanel(EditorContext& ctx);
	void DrawInspectorPanel(EditorContext& ctx);
	void DrawAssetBrowserPanel(EditorContext& ctx);

	// Shared editing actions (Hierarchy menu, Scene view shortcuts). Both are one undo step and do nothing while playing.
	bool DuplicateSelected(EditorContext& ctx);   // Ctrl+D: copies the selected object with its components and children, selects the copy
	bool DeleteSelected(EditorContext& ctx);      // Delete key

	// Prefabs: Hierarchy > Save as Prefab writes Assets/Prefabs/<name>.prefab; dropping a prefab (Project panel -> Scene view)
	// or choosing Instantiate makes a copy. Both are one undo step; the new object becomes the selection.
	bool SaveAsPrefab(EditorContext& ctx, const Guid& entity);

	// Ctrl+C / Ctrl+V. The copy is kept as text on the system clipboard, so it also pastes into another SAGE window.
	std::vector<Guid> SelectedTopLevel(EditorContext& ctx);   // the multi-selection without objects whose parent is selected too
	bool CopySelected(EditorContext& ctx);
	bool PasteClipboard(EditorContext& ctx, bool place = false, float x = 0.0f, float y = 0.0f);   // the pasted object becomes the selection
	bool CanPaste();
	bool InstantiatePrefabAsset(EditorContext& ctx, const std::filesystem::path& relativeToAssets, float x, float y, bool place);

} // namespace Sage