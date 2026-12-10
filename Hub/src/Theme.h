#pragma once

// Look of the Hub: palette, fonts, hand-drawn icons and the few widgets the Hub needs. Everything is drawn straight
// into ImGui draw lists (no images), so it stays sharp at any scale.

#include "imgui.h"

#include <string>

namespace Hub::UI {

// ---- scale: all sizes in the code are in "dp" and go through S() ----
extern float g_scale;
inline float S(float dp) { return dp * g_scale; }

// ---- palette ----
namespace Col {
    inline ImU32 C(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
    inline const ImU32 WindowBg   = IM_COL32(19, 19, 19, 255);
    inline const ImU32 Panel      = IM_COL32(24, 24, 24, 255);
    inline const ImU32 PanelHi    = IM_COL32(30, 30, 30, 255);
    inline const ImU32 Border     = IM_COL32(44, 44, 44, 255);
    inline const ImU32 Line       = IM_COL32(42, 42, 42, 255);
    inline const ImU32 TableHead  = IM_COL32(34, 34, 34, 255);
    inline const ImU32 Field      = IM_COL32(30, 30, 30, 255);
    inline const ImU32 FieldLine  = IM_COL32(62, 62, 62, 255);
    inline const ImU32 NavSelect  = IM_COL32(49, 49, 49, 255);
    inline const ImU32 NavHover   = IM_COL32(36, 36, 36, 255);
    inline const ImU32 Text       = IM_COL32(236, 236, 236, 255);
    inline const ImU32 Text2      = IM_COL32(168, 168, 168, 255);
    inline const ImU32 Text3      = IM_COL32(120, 120, 120, 255);
    inline const ImU32 Blue       = IM_COL32(17, 107, 202, 255);
    inline const ImU32 BlueHover  = IM_COL32(28, 124, 224, 255);
    inline const ImU32 BlueDown   = IM_COL32(12, 90, 172, 255);
    inline const ImU32 Green      = IM_COL32(49, 136, 91, 255);
    inline const ImU32 Yellow     = IM_COL32(242, 194, 48, 255);
    inline const ImU32 Red        = IM_COL32(229, 83, 75, 255);
    inline const ImU32 Chip       = IM_COL32(49, 49, 49, 255);
    inline const ImU32 ChipText   = IM_COL32(200, 200, 200, 255);
    inline const ImU32 Outline    = IM_COL32(112, 112, 112, 255);
    inline const ImU32 PopupBg    = IM_COL32(35, 35, 35, 255);
}

// ---- fonts ----
extern ImFont* g_body;   // regular
extern ImFont* g_bold;   // medium weight, used for headings and buttons
bool LoadFonts(std::string* problem);
void ApplyStyle();

// ---- text ----
void   Text(ImFont* font, float dpSize, ImVec2 pos, ImU32 col, const std::string& text);
ImVec2 TextSize(ImFont* font, float dpSize, const std::string& text);
std::string Ellipsize(ImFont* font, float dpSize, const std::string& text, float maxWidthPx);
void   TextCentered(ImFont* font, float dpSize, ImVec2 min, ImVec2 max, ImU32 col, const std::string& text);

// ---- icons ----
enum class Icon {
    Setup, Folder, Grid, Stack, Gear, Search, Star, StarFilled, ChevronRight, ChevronDown, ChevronUp, UpDown,
    Close, Plus, Check, Ellipsis, ArrowLeft, Cube, Ghost, SidebarToggle, External, Info, Warning, FolderOpen
};
void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float pxSize, ImU32 col, float thickness = 1.5f);

// ---- widgets. 'pos' and 'size' are in pixels. ids must be unique inside the current ImGui ID scope ----
enum class ButtonStyle { Primary, Outline, Quiet };
float ButtonWidth(const std::string& label, float padDp = 14.0f);
bool  Button(const char* id, const std::string& label, ImVec2 pos, ImVec2 size, ButtonStyle style, bool enabled = true);
bool  IconButton(const char* id, Icon icon, ImVec2 pos, float box, float iconDp, bool* hovered = nullptr, bool enabled = true);
// An invisible hit area: returns true when clicked. 'hovered' is optional.
bool  Hit(const char* id, ImVec2 pos, ImVec2 size, bool* hovered = nullptr, bool* held = nullptr);
void  Frame(ImVec2 pos, ImVec2 size, ImU32 fill, ImU32 border, float radiusDp);
// Search-style text field with a hint; returns true when the text changed.
bool  TextField(const char* id, char* buf, size_t cap, ImVec2 pos, ImVec2 size, const char* hint, Icon leading = Icon::Gear, bool useLeading = false,
                bool* editing = nullptr);
// Drop-down button showing 'value'. Returns true when clicked (open your popup then).
bool  DropdownButton(const char* id, const std::string& value, ImVec2 pos, ImVec2 size, bool enabled = true, bool open = false);
bool  Checkbox(const char* id, const std::string& label, ImVec2 pos, bool* value);
void  Chip(ImDrawList* dl, ImVec2 pos, const std::string& label, float* widthOut, ImU32 fill = Col::Chip, ImU32 text = Col::ChipText);

// ---- popups ----
bool BeginMenuPopup(const char* id, ImVec2 pos, float widthPx, float minHeightPx = 0);
void EndMenuPopup();
bool MenuItem(const char* label, bool selected = false, bool enabled = true, bool danger = false);
void MenuSeparator();

} // namespace Hub::UI
