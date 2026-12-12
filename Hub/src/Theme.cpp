#include "Theme.h"

#include "imgui_internal.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

#ifndef SAGE_ASSET_DIR
#define SAGE_ASSET_DIR ""
#endif

namespace Hub::UI {

float   g_scale = 1.0f;
ImFont* g_body = nullptr;
ImFont* g_bold = nullptr;

namespace fs = std::filesystem;

// ---- fonts / style ------------------------------------------------------------------------------------------------
static std::string FindFont(const char* file) {
    std::error_code ec;
    if (const char* base = SDL_GetBasePath()) {
        const fs::path p = fs::path(base) / "Assets" / "Fonts" / file;
        if (fs::exists(p, ec)) return p.string();
    }
    const fs::path dev = fs::path(SAGE_ASSET_DIR) / "Fonts" / file;
    if (fs::exists(dev, ec)) return dev.string();
    return {};
}

bool LoadFonts(std::string* problem) {
    ImGuiIO& io = ImGui::GetIO();
    const std::string body = FindFont("DroidSans.ttf");
    const std::string bold = FindFont("Roboto-Medium.ttf");
    // Glyph coverage is boosted a little: unhinted grayscale text looks thin and soft next to macOS's own text rendering.
    ImFontConfig cfg;
    cfg.RasterizerMultiply = 1.3f;
    if (!body.empty()) g_body = io.Fonts->AddFontFromFileTTF(body.c_str(), 0.0f, &cfg);
    if (!bold.empty()) g_bold = io.Fonts->AddFontFromFileTTF(bold.c_str(), 0.0f, &cfg);
    if (!g_body) {
        if (problem) *problem = "Fonts not found (Assets/Fonts/DroidSans.ttf); using the built-in font.";
        g_body = io.Fonts->AddFontDefault();
    }
    if (!g_bold) g_bold = g_body;
    return !body.empty() && !bold.empty();
}

void ApplyStyle() {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowBorderSize = 0; st.WindowPadding = ImVec2(0, 0); st.WindowRounding = 0;
    st.ChildBorderSize = 0;  st.PopupBorderSize = 1;
    st.FramePadding = ImVec2(0, 0); st.ItemSpacing = ImVec2(0, 0); st.ItemInnerSpacing = ImVec2(S(6), 0);
    st.ScrollbarSize = S(9);  st.ScrollbarRounding = S(5); st.ScrollbarPadding = S(2);
    ImVec4* c = st.Colors;
    auto v = [](ImU32 u) { return ImGui::ColorConvertU32ToFloat4(u); };
    c[ImGuiCol_Text] = v(Col::Text);
    c[ImGuiCol_TextDisabled] = v(Col::Text3);
    c[ImGuiCol_WindowBg] = v(Col::WindowBg);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = v(Col::PopupBg);
    c[ImGuiCol_Border] = v(Col::FieldLine);
    c[ImGuiCol_FrameBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBgActive] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.16f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.28f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1, 1, 1, 0.38f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.07f, 0.42f, 0.79f, 0.55f);
    c[ImGuiCol_NavCursor] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.62f);
}

// ---- text ---------------------------------------------------------------------------------------------------------
void Text(ImFont* font, float dpSize, ImVec2 pos, ImU32 col, const std::string& text) {
    ImGui::GetWindowDrawList()->AddText(font, S(dpSize), pos, col, text.c_str());
}

ImVec2 TextSize(ImFont* font, float dpSize, const std::string& text) {
    return font->CalcTextSizeA(S(dpSize), FLT_MAX, 0.0f, text.c_str());
}

std::string Ellipsize(ImFont* font, float dpSize, const std::string& text, float maxWidthPx) {
    if (TextSize(font, dpSize, text).x <= maxWidthPx) return text;
    std::string s = text;
    while (!s.empty()) {
        // drop whole UTF-8 characters
        do { s.pop_back(); } while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
        if (TextSize(font, dpSize, s + "...").x <= maxWidthPx) return s + "...";
    }
    return "...";
}

void TextCentered(ImFont* font, float dpSize, ImVec2 min, ImVec2 max, ImU32 col, const std::string& text) {
    const ImVec2 ts = TextSize(font, dpSize, text);
    Text(font, dpSize, ImVec2(std::floor(min.x + (max.x - min.x - ts.x) * 0.5f), std::floor(min.y + (max.y - min.y - ts.y) * 0.5f)), col, text);
}

// ---- icons --------------------------------------------------------------------------------------------------------
void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float px, ImU32 col, float thicknessDp) {
    const float h = px * 0.5f;
    const float t = std::max(1.0f, S(thicknessDp));
    auto P = [&](float x, float y) { return ImVec2(c.x + x * h, c.y + y * h); };
    auto poly = [&](std::initializer_list<ImVec2> pts, bool closed = false) {
        std::vector<ImVec2> v(pts);
        dl->AddPolyline(v.data(), int(v.size()), col, closed ? ImDrawFlags_Closed : ImDrawFlags_None, t);
    };

    switch (icon) {
    case Icon::Setup:
        dl->AddRect(P(-0.9f, -0.9f), P(0.9f, 0.9f), col, h * 0.35f, 0, t);
        poly({ P(-0.45f, 0.0f), P(-0.1f, 0.38f), P(0.5f, -0.35f) });
        break;
    case Icon::Folder:
        poly({ P(-0.95f, -0.62f), P(-0.3f, -0.62f), P(0.0f, -0.28f), P(0.95f, -0.28f), P(0.95f, 0.7f), P(-0.95f, 0.7f) }, true);
        break;
    case Icon::FolderOpen:
        poly({ P(-0.95f, 0.7f), P(-0.95f, -0.62f), P(-0.3f, -0.62f), P(0.0f, -0.28f), P(0.75f, -0.28f), P(0.75f, 0.0f) });
        poly({ P(-0.7f, 0.7f), P(-0.4f, 0.0f), P(1.0f, 0.0f), P(0.72f, 0.7f) }, true);
        break;
    case Icon::Grid:
        for (int i = 0; i < 4; ++i) {
            const float x = (i % 2 == 0) ? -0.9f : 0.12f, y = (i < 2) ? -0.9f : 0.12f;
            dl->AddRect(P(x, y), P(x + 0.78f, y + 0.78f), col, h * 0.18f, 0, t);
        }
        break;
    case Icon::Stack:
        dl->AddRect(P(-0.95f, -0.85f), P(0.95f, -0.1f), col, h * 0.22f, 0, t);
        dl->AddRect(P(-0.95f, 0.1f), P(0.95f, 0.85f), col, h * 0.22f, 0, t);
        dl->AddCircleFilled(P(-0.58f, -0.48f), h * 0.1f, col);
        dl->AddCircleFilled(P(-0.58f, 0.48f), h * 0.1f, col);
        break;
    case Icon::Gear: {
        dl->AddCircle(c, h * 0.28f, col, 0, t);
        dl->AddCircle(c, h * 0.62f, col, 0, t);
        for (int i = 0; i < 8; ++i) {
            const float a = float(i) * 3.14159265f / 4.0f, ca = std::cos(a), sa = std::sin(a);
            dl->AddLine(ImVec2(c.x + ca * h * 0.62f, c.y + sa * h * 0.62f), ImVec2(c.x + ca * h * 0.95f, c.y + sa * h * 0.95f), col, t * 1.5f);
        }
        break;
    }
    case Icon::Search:
        dl->AddCircle(P(-0.18f, -0.18f), h * 0.62f, col, 0, t);
        dl->AddLine(P(0.28f, 0.28f), P(0.92f, 0.92f), col, t);
        break;
    case Icon::Star:
    case Icon::StarFilled: {
        ImVec2 pts[10];
        for (int i = 0; i < 10; ++i) {
            const float a = -3.14159265f / 2 + float(i) * 3.14159265f / 5.0f, r = (i % 2 == 0) ? 1.0f : 0.42f;
            pts[i] = P(std::cos(a) * r, std::sin(a) * r + 0.06f);
        }
        if (icon == Icon::StarFilled) dl->AddConvexPolyFilled(pts, 10, col);
        dl->AddPolyline(pts, 10, col, ImDrawFlags_Closed, t);
        break;
    }
    case Icon::ChevronRight: poly({ P(-0.3f, -0.7f), P(0.4f, 0.0f), P(-0.3f, 0.7f) }); break;
    case Icon::ChevronDown:  poly({ P(-0.7f, -0.3f), P(0.0f, 0.4f), P(0.7f, -0.3f) }); break;
    case Icon::ChevronUp:    poly({ P(-0.7f, 0.3f), P(0.0f, -0.4f), P(0.7f, 0.3f) }); break;
    case Icon::UpDown:
        poly({ P(-0.45f, -0.25f), P(0.0f, -0.72f), P(0.45f, -0.25f) });
        poly({ P(-0.45f, 0.25f), P(0.0f, 0.72f), P(0.45f, 0.25f) });
        break;
    case Icon::Close:
        dl->AddLine(P(-0.62f, -0.62f), P(0.62f, 0.62f), col, t);
        dl->AddLine(P(0.62f, -0.62f), P(-0.62f, 0.62f), col, t);
        break;
    case Icon::Plus:
        dl->AddLine(P(-0.7f, 0.0f), P(0.7f, 0.0f), col, t);
        dl->AddLine(P(0.0f, -0.7f), P(0.0f, 0.7f), col, t);
        break;
    case Icon::Check: poly({ P(-0.7f, 0.05f), P(-0.2f, 0.55f), P(0.75f, -0.55f) }); break;
    case Icon::Ellipsis:
        for (int i = -1; i <= 1; ++i) dl->AddCircleFilled(P(float(i) * 0.62f, 0.0f), h * 0.14f, col);
        break;
    case Icon::ArrowLeft:
        dl->AddLine(P(-0.8f, 0.0f), P(0.85f, 0.0f), col, t);
        poly({ P(-0.1f, -0.7f), P(-0.8f, 0.0f), P(-0.1f, 0.7f) });
        break;
    case Icon::Cube: {
        const ImVec2 v0 = P(0, -1), v1 = P(0.87f, -0.5f), v2 = P(0.87f, 0.5f), v3 = P(0, 1), v4 = P(-0.87f, 0.5f), v5 = P(-0.87f, -0.5f), m = P(0, 0);
        dl->AddPolyline(std::vector<ImVec2>{ v0, v1, v2, v3, v4, v5 }.data(), 6, col, ImDrawFlags_Closed, t);
        dl->AddLine(m, v1, col, t); dl->AddLine(m, v5, col, t); dl->AddLine(m, v3, col, t);
        break;
    }
    case Icon::Ghost: {
        dl->PathArcTo(P(0, -0.15f), h * 0.8f, 3.14159265f, 6.2831853f, 20);
        dl->PathLineTo(P(0.8f, 0.9f)); dl->PathLineTo(P(0.4f, 0.62f)); dl->PathLineTo(P(0.0f, 0.9f));
        dl->PathLineTo(P(-0.4f, 0.62f)); dl->PathLineTo(P(-0.8f, 0.9f));
        dl->PathStroke(col, ImDrawFlags_Closed, t);
        dl->AddCircleFilled(P(-0.3f, -0.2f), h * 0.1f, col);
        dl->AddCircleFilled(P(0.3f, -0.2f), h * 0.1f, col);
        break;
    }
    case Icon::SidebarToggle:
        dl->AddRect(P(-0.95f, -0.78f), P(0.95f, 0.78f), col, h * 0.25f, 0, t);
        dl->AddLine(P(-0.3f, -0.78f), P(-0.3f, 0.78f), col, t);
        break;
    case Icon::External:
        poly({ P(0.15f, -0.85f), P(0.85f, -0.85f), P(0.85f, -0.15f) });
        dl->AddLine(P(0.85f, -0.85f), P(-0.1f, 0.1f), col, t);
        poly({ P(0.5f, 0.35f), P(0.5f, 0.85f), P(-0.85f, 0.85f), P(-0.85f, -0.5f), P(-0.35f, -0.5f) });
        break;
    case Icon::Info:
        dl->AddCircle(c, h * 0.92f, col, 0, t);
        dl->AddLine(P(0, -0.05f), P(0, 0.5f), col, t);
        dl->AddCircleFilled(P(0, -0.45f), h * 0.1f, col);
        break;
    case Icon::Warning:
        poly({ P(0, -0.92f), P(0.98f, 0.8f), P(-0.98f, 0.8f) }, true);
        dl->AddLine(P(0, -0.3f), P(0, 0.2f), col, t);
        dl->AddCircleFilled(P(0, 0.52f), h * 0.08f, col);
        break;
    }
}

// ---- widgets ------------------------------------------------------------------------------------------------------
static ImU32 WithAlpha(ImU32 c, float a) {
    const ImU32 alpha = ImU32(float((c >> 24) & 0xFF) * a);
    return (c & 0x00FFFFFF) | (alpha << 24);
}

bool Hit(const char* id, ImVec2 pos, ImVec2 size, bool* hovered, bool* held) {
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, size.x), std::max(1.0f, size.y)));
    if (hovered) *hovered = ImGui::IsItemHovered();
    if (held) *held = ImGui::IsItemActive();
    return clicked;
}

void Frame(ImVec2 pos, ImVec2 size, ImU32 fill, ImU32 border, float radiusDp) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(pos.x + size.x, pos.y + size.y);
    if ((fill >> 24) != 0) dl->AddRectFilled(pos, max, fill, S(radiusDp));
    if ((border >> 24) != 0) dl->AddRect(ImVec2(pos.x + 0.5f, pos.y + 0.5f), ImVec2(max.x - 0.5f, max.y - 0.5f), border, S(radiusDp), 0, 1.0f);
}

float ButtonWidth(const std::string& label, float padDp) {
    return TextSize(g_bold, 14, label).x + S(padDp) * 2.0f;
}

bool Button(const char* id, const std::string& label, ImVec2 pos, ImVec2 size, ButtonStyle style, bool enabled) {
    bool hovered = false, held = false, clicked = false;
    ImGui::BeginDisabled(!enabled);
    clicked = Hit(id, pos, size, &hovered, &held);
    ImGui::EndDisabled();
    hovered = hovered && enabled; held = held && enabled;

    ImU32 fill = 0, border = 0, text = Col::Text;
    switch (style) {
    case ButtonStyle::Primary:
        fill = held ? Col::BlueDown : hovered ? Col::BlueHover : Col::Blue;
        break;
    case ButtonStyle::Outline:
        fill = held ? IM_COL32(48, 48, 48, 255) : hovered ? IM_COL32(40, 40, 40, 255) : 0;
        border = hovered ? IM_COL32(150, 150, 150, 255) : Col::Outline;
        break;
    case ButtonStyle::Quiet:
        fill = held ? IM_COL32(52, 52, 52, 255) : hovered ? IM_COL32(42, 42, 42, 255) : 0;
        break;
    }
    if (!enabled) { fill = WithAlpha(fill, 0.45f); border = WithAlpha(border, 0.45f); text = WithAlpha(text, 0.4f); }
    Frame(pos, size, fill, border, 6);
    TextCentered(g_bold, 14, pos, ImVec2(pos.x + size.x, pos.y + size.y), text, label);
    if (hovered && enabled) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return clicked && enabled;
}

bool IconButton(const char* id, Icon icon, ImVec2 pos, float box, float iconDp, bool* hoveredOut, bool enabled) {
    bool hovered = false, held = false;
    const bool clicked = Hit(id, pos, ImVec2(box, box), &hovered, &held);
    if (hovered && enabled) {
        Frame(pos, ImVec2(box, box), held ? IM_COL32(58, 58, 58, 255) : IM_COL32(42, 42, 42, 255), 0, 6);
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(pos.x + box * 0.5f, pos.y + box * 0.5f), S(iconDp), hovered ? Col::Text : Col::Text2);
    if (hoveredOut) *hoveredOut = hovered;
    return clicked && enabled;
}

bool TextField(const char* id, char* buf, size_t cap, ImVec2 pos, ImVec2 size, const char* hint, Icon leading, bool useLeading, bool* editing) {
    const ImGuiID wid = ImGui::GetID(id);
    const bool active = ImGui::GetActiveID() == wid;
    const bool hovered = ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + size.x, pos.y + size.y)) && ImGui::IsWindowHovered();
    Frame(pos, size, Col::Field, active ? Col::Blue : hovered ? IM_COL32(90, 90, 90, 255) : Col::FieldLine, 6);

    float left = S(10);
    if (useLeading) {
        DrawIcon(ImGui::GetWindowDrawList(), leading, ImVec2(pos.x + S(18), pos.y + size.y * 0.5f), S(13), Col::Text3);
        left = S(32);
    }
    const float fontPx = S(14);
    ImGui::SetCursorScreenPos(ImVec2(pos.x + left, pos.y + (size.y - fontPx) * 0.5f));
    ImGui::SetNextItemWidth(size.x - left - S(10));
    ImGui::PushFont(g_body, fontPx);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImGui::ColorConvertU32ToFloat4(Col::Text3));
    const bool changed = ImGui::InputTextWithHint(id, hint, buf, cap);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    if (editing) *editing = ImGui::IsItemActive();
    return changed;
}

bool DropdownButton(const char* id, const std::string& value, ImVec2 pos, ImVec2 size, bool enabled, bool open) {
    bool hovered = false, held = false;
    ImGui::BeginDisabled(!enabled);
    const bool clicked = Hit(id, pos, size, &hovered, &held);
    ImGui::EndDisabled();
    hovered = hovered && enabled;
    const ImU32 border = open ? Col::Blue : hovered ? IM_COL32(100, 100, 100, 255) : Col::FieldLine;
    Frame(pos, size, Col::Field, border, 6);
    const std::string shown = Ellipsize(g_body, 14, value, size.x - S(40));
    Text(g_body, 14, ImVec2(pos.x + S(10), pos.y + (size.y - S(14)) * 0.5f - S(1)), enabled ? Col::Text : Col::Text3, shown);
    DrawIcon(ImGui::GetWindowDrawList(), Icon::ChevronDown, ImVec2(pos.x + size.x - S(16), pos.y + size.y * 0.5f), S(11), Col::Text2);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return clicked && enabled;
}

bool Checkbox(const char* id, const std::string& label, ImVec2 pos, bool* value) {
    const float box = S(18);
    const ImVec2 ts = TextSize(g_body, 14, label);
    bool hovered = false;
    const bool clicked = Hit(id, pos, ImVec2(box + S(10) + ts.x, box), &hovered);
    if (clicked) *value = !*value;
    Frame(pos, ImVec2(box, box), *value ? Col::Blue : Col::Field, *value ? Col::Blue : (hovered ? IM_COL32(120, 120, 120, 255) : Col::Outline), 4);
    if (*value) DrawIcon(ImGui::GetWindowDrawList(), Icon::Check, ImVec2(pos.x + box * 0.5f, pos.y + box * 0.5f), S(12), IM_COL32(255, 255, 255, 255), 1.8f);
    Text(g_body, 14, ImVec2(pos.x + box + S(10), pos.y + (box - ts.y) * 0.5f), Col::Text, label);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return clicked;
}

void Chip(ImDrawList* dl, ImVec2 pos, const std::string& label, float* widthOut, ImU32 fill, ImU32 text) {
    const ImVec2 ts = TextSize(g_bold, 11.5f, label);
    const float w = ts.x + S(14), h = S(20);
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), fill, S(5));
    dl->AddText(g_bold, S(11.5f), ImVec2(pos.x + S(7), pos.y + (h - ts.y) * 0.5f), text, label.c_str());
    if (widthOut) *widthOut = w;
}

// ---- popups -------------------------------------------------------------------------------------------------------
bool BeginMenuPopup(const char* id, ImVec2 pos, float widthPx, float minHeightPx) {
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(widthPx, minHeightPx));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6), S(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(9));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, S(2)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(Col::PopupBg));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(IM_COL32(68, 68, 68, 255)));
    const bool open = ImGui::BeginPopup(id, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    if (!open) { ImGui::PopStyleColor(2); ImGui::PopStyleVar(4); }
    return open;
}

void EndMenuPopup() {
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(4);
}

bool MenuItem(const char* label, bool selected, bool enabled, bool danger) {
    const float w = ImGui::GetContentRegionAvail().x, h = S(30);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    bool hovered = false;
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton(label, ImVec2(w, h));
    hovered = ImGui::IsItemHovered();
    ImGui::EndDisabled();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered && enabled) dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), IM_COL32(62, 62, 62, 255), S(6));
    const ImU32 col = !enabled ? Col::Text3 : danger ? Col::Red : Col::Text;
    const ImVec2 ts = TextSize(g_body, 14, label);
    dl->AddText(g_body, S(14), ImVec2(pos.x + S(10), pos.y + (h - ts.y) * 0.5f), col, label);
    if (selected) DrawIcon(dl, Icon::Check, ImVec2(pos.x + w - S(16), pos.y + h * 0.5f), S(11), Col::Text2);
    return clicked && enabled;
}

void MenuSeparator() {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy(ImVec2(w, S(9)));
    ImGui::GetWindowDrawList()->AddLine(ImVec2(pos.x + S(4), pos.y + S(4.5f)), ImVec2(pos.x + w - S(4), pos.y + S(4.5f)), IM_COL32(68, 68, 68, 255));
}

} // namespace Hub::UI
