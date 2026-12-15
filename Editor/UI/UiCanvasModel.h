#pragma once

// The data side of the UI canvas editor (Window > UI Editor): which widget types exist, which properties each one has and
// their defaults, and the layout rules. It mirrors the in-game UI library (Scripts/SageScriptCore/Api/UI), so what the editor
// arranges is what the game arranges. No ImGui in here: text is measured through a callback, which also keeps it testable.
//
// A canvas file is JSON:  { name, sortOrder, visible, opacity, scaleMode, scale, referenceHeight, widgets: [ widget ] }
// and a widget is        { type, props: { only what differs from a new widget }, children: [ widget ] }.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Sage::UiEdit {

    using json = nlohmann::json;

    struct V2 { float x = 0.0f, y = 0.0f; };
    struct R {
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        float Right() const { return x + w; }
        float Bottom() const { return y + h; }
        bool Contains(V2 p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
        R Inset(float a) const { return { x + a, y + a, std::max(0.0f, w - a * 2.0f), std::max(0.0f, h - a * 2.0f) }; }
    };
    inline R Intersect(const R& a, const R& b) {
        const float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
        const float r = std::min(a.Right(), b.Right()), t = std::min(a.Bottom(), b.Bottom());
        return { x, y, std::max(0.0f, r - x), std::max(0.0f, t - y) };
    }

    enum class Kind { Str, Bool, Int, Float, Vec2, Color, OptColor, Enum, StrList };

    struct PropDef {
        std::string name;
        Kind kind = Kind::Str;
        json def;                              // value of a new widget of this type
        std::vector<std::string> options;      // for Kind::Enum
        std::string group;                     // "Widget", "Placement", "Layout", "State"
    };

    inline const std::vector<std::string>& WidgetTypes() {
        static const std::vector<std::string> types = {
            "Panel", "Label", "Button", "Image", "ProgressBar", "Slider", "Toggle", "InputField", "Stepper", "Dropdown",
            "ListBox", "ScrollView", "TabView", "Separator", "Spacer", "Joystick" };
        return types;
    }

    inline const std::vector<std::string>& AnchorNames() {
        static const std::vector<std::string> v = { "TopLeft", "Top", "TopRight", "Left", "Center", "Right", "BottomLeft", "Bottom", "BottomRight", "Stretch" };
        return v;
    }

    namespace detail {
        inline PropDef P(const char* name, Kind kind, json def, const char* group, std::vector<std::string> options = {}) {
            return PropDef{ name, kind, std::move(def), std::move(options), group };
        }
        inline std::vector<PropDef> Common() {
            const std::vector<std::string> aligns = { "Start", "Center", "End" };
            return {
                P("Name", Kind::Str, "", "State"),
                P("Anchor", Kind::Enum, "TopLeft", "Placement", AnchorNames()),
                P("Offset", Kind::Vec2, json::array({ 0, 0 }), "Placement"),
                P("Size", Kind::Vec2, json::array({ 0, 0 }), "Placement"),
                P("MinSize", Kind::Vec2, json::array({ 0, 0 }), "Placement"),
                P("MaxSize", Kind::Vec2, json::array({ 0, 0 }), "Placement"),
                P("Layout", Kind::Enum, "None", "Layout", { "None", "Vertical", "Horizontal", "Grid" }),
                P("Spacing", Kind::Float, 6.0f, "Layout"),
                P("Padding", Kind::Float, 0.0f, "Layout"),
                P("GridColumns", Kind::Int, 2, "Layout"),
                P("ChildAlign", Kind::Enum, "Start", "Layout", aligns),
                P("Visible", Kind::Bool, true, "State"),
                P("Enabled", Kind::Bool, true, "State"),
                P("Opacity", Kind::Float, 1.0f, "State"),
                P("Order", Kind::Int, 0, "State"),
                P("Tooltip", Kind::Str, "", "State"),
                P("BlocksPointer", Kind::Bool, false, "State"),
                P("Script", Kind::Str, "", "Script"),
            };
        }
        inline std::vector<PropDef> Specific(const std::string& t) {
            const std::vector<std::string> aligns = { "Start", "Center", "End" };
            const json clear = json::array({ 0, 0, 0, 0 });
            if (t == "Panel") return { P("Fill", Kind::OptColor, clear, "Widget"), P("BorderColor", Kind::Color, clear, "Widget"),
                                       P("BorderThickness", Kind::Float, 1.0f, "Widget"), P("Picture", Kind::Str, "", "Widget") };
            if (t == "Label") return { P("Text", Kind::Str, "", "Widget"), P("FontSize", Kind::Float, 0.0f, "Widget"), P("TextColor", Kind::OptColor, clear, "Widget"),
                                       P("WrapWidth", Kind::Float, 0.0f, "Widget"), P("HAlign", Kind::Enum, "Start", "Widget", aligns) };
            if (t == "Button") return { P("Text", Kind::Str, "", "Widget"), P("FontSize", Kind::Float, 0.0f, "Widget"), P("Picture", Kind::Str, "", "Widget"),
                                        P("Color", Kind::OptColor, clear, "Widget"), P("TextColor", Kind::OptColor, clear, "Widget") };
            if (t == "Image") return { P("Source", Kind::Str, "", "Widget"), P("Cell", Kind::Int, 0, "Widget"), P("Tint", Kind::Color, json::array({ 1, 1, 1, 1 }), "Widget"),
                                       P("FlipX", Kind::Bool, false, "Widget"), P("Cooldown", Kind::Float, 0.0f, "Widget") };
            if (t == "ProgressBar") return { P("Value", Kind::Float, 0.0f, "Widget"), P("Min", Kind::Float, 0.0f, "Widget"), P("Max", Kind::Float, 1.0f, "Widget"),
                                             P("FillColor", Kind::OptColor, clear, "Widget"), P("BackColor", Kind::OptColor, clear, "Widget"),
                                             P("ShowText", Kind::Bool, false, "Widget"), P("Segments", Kind::Int, 0, "Widget"),
                                             P("Smooth", Kind::Bool, false, "Widget"), P("Vertical", Kind::Bool, false, "Widget") };
            if (t == "Slider") return { P("Min", Kind::Float, 0.0f, "Widget"), P("Max", Kind::Float, 1.0f, "Widget"), P("Value", Kind::Float, 0.0f, "Widget"),
                                        P("Step", Kind::Float, 0.0f, "Widget"), P("ShowValue", Kind::Bool, false, "Widget"), P("FillColor", Kind::OptColor, clear, "Widget") };
            if (t == "Toggle") return { P("Text", Kind::Str, "", "Widget"), P("FontSize", Kind::Float, 0.0f, "Widget"),
                                        P("Style", Kind::Enum, "Checkbox", "Widget", { "Checkbox", "Radio", "Switch" }), P("Group", Kind::Str, "", "Widget"),
                                        P("Checked", Kind::Bool, false, "Widget") };
            if (t == "InputField") return { P("Text", Kind::Str, "", "Widget"), P("Placeholder", Kind::Str, "", "Widget"), P("FontSize", Kind::Float, 0.0f, "Widget"),
                                            P("MaxLength", Kind::Int, 64, "Widget"), P("Password", Kind::Bool, false, "Widget"), P("NumbersOnly", Kind::Bool, false, "Widget") };
            if (t == "Stepper") return { P("Min", Kind::Float, 0.0f, "Widget"), P("Max", Kind::Float, 100.0f, "Widget"), P("Step", Kind::Float, 1.0f, "Widget"),
                                         P("Format", Kind::Str, "0.##", "Widget"), P("Value", Kind::Float, 0.0f, "Widget") };
            if (t == "Dropdown") return { P("Options", Kind::StrList, json::array(), "Widget"), P("Placeholder", Kind::Str, "Select...", "Widget"),
                                          P("FontSize", Kind::Float, 0.0f, "Widget"), P("SelectedIndex", Kind::Int, -1, "Widget") };
            if (t == "ListBox") return { P("Items", Kind::StrList, json::array(), "Widget"), P("FontSize", Kind::Float, 0.0f, "Widget"), P("SelectedIndex", Kind::Int, -1, "Widget") };
            if (t == "ScrollView") return { P("Fill", Kind::OptColor, clear, "Widget"), P("ShowBar", Kind::Bool, true, "Widget") };
            if (t == "TabView") return { P("Titles", Kind::StrList, json::array(), "Widget"), P("FontSize", Kind::Float, 0.0f, "Widget"), P("SelectedIndex", Kind::Int, 0, "Widget") };
            if (t == "Separator") return { P("Vertical", Kind::Bool, false, "Widget"), P("Thickness", Kind::Float, 1.0f, "Widget"), P("Color", Kind::OptColor, clear, "Widget") };
            return {};
        }
        // What the widget's constructor sets, which is what "not saved" means for it.
        inline void ApplyTypeDefaults(const std::string& t, std::vector<PropDef>& props) {
            auto set = [&](const char* name, json v) { for (PropDef& p : props) if (p.name == name) p.def = std::move(v); };
            if (t == "Panel") set("BlocksPointer", true);
            if (t == "ScrollView") { set("Layout", "Vertical"); set("BlocksPointer", true); set("Size", json::array({ 300, 200 })); }
            if (t == "TabView") { set("BlocksPointer", true); set("Size", json::array({ 400, 260 })); }
            if (t == "Separator") set("Anchor", "Stretch");
            if (t == "Stepper") { set("Layout", "Horizontal"); set("Spacing", 4.0f); set("ChildAlign", "Center"); }
        }
    }

    // Every property of a widget type, in the order the Inspector shows them (type-specific first).
    inline const std::vector<PropDef>& PropsFor(const std::string& type) {
        static std::map<std::string, std::vector<PropDef>> cache;
        auto it = cache.find(type);
        if (it != cache.end()) return it->second;
        std::vector<PropDef> all = detail::Specific(type);
        for (PropDef& p : detail::Common()) all.push_back(std::move(p));
        detail::ApplyTypeDefaults(type, all);
        return cache.emplace(type, std::move(all)).first->second;
    }

    inline const PropDef* FindProp(const std::string& type, const std::string& name) {
        for (const PropDef& p : PropsFor(type)) if (p.name == name) return &p;
        return nullptr;
    }

    // Reads a property with the type's default as the fallback.
    inline json Value(const json& widget, const std::string& type, const char* name) {
        if (widget.contains("props") && widget["props"].contains(name)) return widget["props"][name];
        const PropDef* d = FindProp(type, name);
        return d ? d->def : json();
    }
    inline float Num(const json& w, const std::string& t, const char* name) { json v = Value(w, t, name); return v.is_number() ? v.get<float>() : 0.0f; }
    inline bool Flag(const json& w, const std::string& t, const char* name) { json v = Value(w, t, name); return v.is_boolean() ? v.get<bool>() : false; }
    inline std::string Str(const json& w, const std::string& t, const char* name) { json v = Value(w, t, name); return v.is_string() ? v.get<std::string>() : std::string(); }
    inline V2 Vec(const json& w, const std::string& t, const char* name) {
        json v = Value(w, t, name);
        if (v.is_array() && v.size() >= 2) return { v[0].get<float>(), v[1].get<float>() };
        return {};
    }

    // Sets a property, or removes it when it equals the default so the file only holds what was changed.
    inline void SetProp(json& widget, const std::string& type, const std::string& name, const json& value) {
        const PropDef* d = FindProp(type, name);
        if (d && d->kind != Kind::OptColor && value == d->def) {
            if (widget.contains("props")) { widget["props"].erase(name); if (widget["props"].empty()) widget.erase("props"); }
            return;
        }
        widget["props"][name] = value;
    }
    inline void ResetProp(json& widget, const std::string& name) {
        if (!widget.contains("props")) return;
        widget["props"].erase(name);
        if (widget["props"].empty()) widget.erase("props");
    }

    inline json NewTabPage() {
        return { { "type", "Panel" }, { "props", { { "Fill", json::array({ 0, 0, 0, 0 }) }, { "Anchor", "Stretch" }, { "Layout", "Vertical" },
                                                   { "Padding", 8 }, { "BlocksPointer", false } } } };
    }

    // A new widget with some visible content, so it shows up in the preview.
    inline json NewWidget(const std::string& type) {
        json w = { { "type", type } };
        auto put = [&](const char* k, json v) { w["props"][k] = std::move(v); };
        if (type == "Label") put("Text", "Label");
        if (type == "Button") put("Text", "Button");
        if (type == "Toggle") put("Text", "Toggle");
        if (type == "InputField") put("Placeholder", "Type here");
        if (type == "Dropdown") put("Options", json::array({ "Option A", "Option B", "Option C" }));
        if (type == "ListBox") put("Items", json::array({ "Item 1", "Item 2", "Item 3", "Item 4" }));
        if (type == "ProgressBar") put("Value", 0.6f);
        if (type == "Slider") put("Value", 0.5f);
        if (type == "Panel") { put("Size", json::array({ 200, 120 })); }
        if (type == "Spacer") put("Size", json::array({ 20, 20 }));
        if (type == "TabView") {
            put("Titles", json::array({ "Tab 1", "Tab 2" }));
            for (int i = 0; i < 2; ++i) w["children"].push_back(NewTabPage());
        }
        return w;
    }

    // ------------------------------------------------------------------------------------------------------------------
    // Layout: the same rules as Widget.cs (anchors, Vertical / Horizontal / Grid, padding, content sizes).
    // ------------------------------------------------------------------------------------------------------------------

    using Measure = std::function<V2(const std::string& text, float size)>;   // size in UI units

    struct Item {
        const json* widget = nullptr;
        std::string type;
        std::vector<int> path;     // child indices from the canvas root
        R bounds;
        R clip;                    // what an ancestor scroll view lets through
        float opacity = 1.0f;
        int parent = -1;
    };

    class Layouter {
    public:
        explicit Layouter(Measure measure, float defaultFont = 18.0f, float row = 30.0f)
            : m_measure(std::move(measure)), m_font(defaultFont), m_row(row) {}

        // Fills `items` (parents before children, in draw order) for a canvas document of the given size.
        void Run(const json& canvas, V2 size, std::vector<Item>& items) {
            items.clear();
            m_items = &items;
            const json empty = json::array();
            const json& widgets = canvas.contains("widgets") ? canvas["widgets"] : empty;
            const R screen{ 0, 0, size.x, size.y };
            std::vector<int> path;
            Place(widgets, screen, screen, 1.0f, -1, path, std::string(), json());
        }

        float FontOf(const json& w, const std::string& t) const { const float f = Num(w, t, "FontSize"); return f > 0.0f ? f : m_font; }

        V2 Preferred(const json& w, const std::string& t) {
            V2 size = Vec(w, t, "Size");
            const json* kids = Children(w);
            const bool hasKids = kids && !kids->empty();
            const std::string layout = Str(w, t, "Layout");
            const float pad = Num(w, t, "Padding");
            if (size.x <= 0.0f || size.y <= 0.0f) {
                V2 content = ContentSize(w, t);
                if (hasKids) {
                    const V2 e = layout != "None" ? ChildrenExtent(w, t) : FreeExtent(w, t);
                    content = { std::max(content.x, e.x), std::max(content.y, e.y) };
                }
                const float extra = (layout != "None" || hasKids) ? pad * 2.0f : 0.0f;
                if (size.x <= 0.0f) size.x = content.x + extra;
                if (size.y <= 0.0f) size.y = content.y + extra;
            }
            const V2 mn = Vec(w, t, "MinSize"), mx = Vec(w, t, "MaxSize");
            if (mn.x > 0.0f) size.x = std::max(size.x, mn.x);
            if (mn.y > 0.0f) size.y = std::max(size.y, mn.y);
            if (mx.x > 0.0f) size.x = std::min(size.x, mx.x);
            if (mx.y > 0.0f) size.y = std::min(size.y, mx.y);
            return size;
        }

    private:
        Measure m_measure;
        float m_font, m_row;
        std::vector<Item>* m_items = nullptr;

        static const json* Children(const json& w) { return w.contains("children") && w["children"].is_array() ? &w["children"] : nullptr; }
        static std::string TypeOf(const json& w) { return w.value("type", std::string("Panel")); }

        bool IsVisible(const json& parent, const std::string& pt, int index, const json& child) const {
            if (pt == "TabView") return index == static_cast<int>(Num(parent, pt, "SelectedIndex"));
            return Flag(child, TypeOf(child), "Visible");
        }

        float HeaderHeight(const json& w, const std::string& t) const { return std::max(m_row, FontOf(w, t) + 12.0f); }

        V2 ContentSize(const json& w, const std::string& t) {
            const float f = FontOf(w, t);
            if (t == "Label") {
                const std::string text = Str(w, t, "Text");
                const float wrap = Num(w, t, "WrapWidth");
                const auto lines = Wrap(text, f, wrap);
                float width = 0.0f;
                for (const auto& l : lines) width = std::max(width, m_measure(l, f).x);
                return { width, static_cast<float>(lines.size()) * f * 1.2f };
            }
            if (t == "Button") { const V2 m = m_measure(Str(w, t, "Text"), f); return { m.x + 24.0f, std::max(m_row, m.y + 10.0f) }; }
            if (t == "Image") return { 64, 64 };
            if (t == "ProgressBar") return Flag(w, t, "Vertical") ? V2{ 20, 160 } : V2{ 200, 20 };
            if (t == "Slider") return { 200, 24 };
            if (t == "Toggle") {
                const std::string text = Str(w, t, "Text");
                const V2 m = m_measure(text, f);
                const float box = Str(w, t, "Style") == "Switch" ? 40.0f : 20.0f;
                return { box + (text.empty() ? 0.0f : 8.0f + m.x), std::max(22.0f, m.y) };
            }
            if (t == "InputField") return { 220, m_row };
            if (t == "Stepper") return { 30 + 4 + 64 + 4 + 30, m_row };
            if (t == "Dropdown") return { 200, m_row };
            if (t == "ListBox") return { 200, 150 };
            if (t == "Separator") { const float th = Num(w, t, "Thickness"); return Flag(w, t, "Vertical") ? V2{ th, 0 } : V2{ 0, th }; }
            if (t == "Joystick") return { 140, 140 };
            return { 0, 0 };
        }

    public:
        std::vector<std::string> Wrap(const std::string& text, float size, float width) const {
            std::vector<std::string> lines;
            size_t start = 0;
            while (true) {
                const size_t nl = text.find('\n', start);
                const std::string para = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
                if (width <= 0.0f) lines.push_back(para);
                else {
                    std::string line;
                    size_t p = 0;
                    while (p <= para.size()) {
                        const size_t sp = para.find(' ', p);
                        const std::string word = para.substr(p, sp == std::string::npos ? std::string::npos : sp - p);
                        const std::string trial = line.empty() ? word : line + " " + word;
                        if (!line.empty() && m_measure(trial, size).x > width) { lines.push_back(line); line = word; }
                        else line = trial;
                        if (sp == std::string::npos) break;
                        p = sp + 1;
                    }
                    lines.push_back(line);
                }
                if (nl == std::string::npos) break;
                start = nl + 1;
            }
            return lines;
        }

    private:
        // Visible children with their preferred sizes.
        struct Kid { const json* w; std::string type; V2 size; int index; };
        std::vector<Kid> VisibleKids(const json& w, const std::string& t) {
            std::vector<Kid> out;
            const json* kids = Children(w);
            if (!kids) return out;
            for (int i = 0; i < static_cast<int>(kids->size()); ++i) {
                const json& c = (*kids)[static_cast<size_t>(i)];
                if (!IsVisible(w, t, i, c)) continue;
                const std::string ct = TypeOf(c);
                out.push_back({ &c, ct, Preferred(c, ct), i });
            }
            return out;
        }

        V2 FreeExtent(const json& w, const std::string& t) {
            V2 e;
            for (const Kid& k : VisibleKids(w, t)) {
                if (Str(*k.w, k.type, "Anchor") == "Stretch") continue;
                const V2 off = Vec(*k.w, k.type, "Offset");
                e.x = std::max(e.x, std::max(0.0f, off.x) + k.size.x);
                e.y = std::max(e.y, std::max(0.0f, off.y) + k.size.y);
            }
            return e;
        }

        V2 GridCell(const std::vector<Kid>& kids) const {
            V2 c;
            for (const Kid& k : kids) { c.x = std::max(c.x, k.size.x); c.y = std::max(c.y, k.size.y); }
            return c;
        }

        V2 ChildrenExtent(const json& w, const std::string& t) {
            const auto kids = VisibleKids(w, t);
            const std::string layout = Str(w, t, "Layout");
            const float spacing = Num(w, t, "Spacing");
            if (layout == "Grid") {
                const int cols = std::max(1, static_cast<int>(Num(w, t, "GridColumns")));
                const V2 cell = GridCell(kids);
                const int rows = (static_cast<int>(kids.size()) + cols - 1) / cols;
                return { cols * cell.x + std::max(0, cols - 1) * spacing, rows * cell.y + std::max(0, rows - 1) * spacing };
            }
            float a = 0.0f, b = 0.0f;
            for (const Kid& k : kids) {
                if (layout == "Vertical") { a = std::max(a, k.size.x); b += k.size.y; }
                else { a += k.size.x; b = std::max(b, k.size.y); }
            }
            const float gaps = std::max(0, static_cast<int>(kids.size()) - 1) * spacing;
            return layout == "Vertical" ? V2{ a, b + gaps } : V2{ a + gaps, b };
        }

        static R PlaceFree(const Kid& c, const R& parent, const std::string& anchor, V2 off) {
            if (anchor == "Stretch") return { parent.x + off.x, parent.y + off.y, std::max(0.0f, parent.w - off.x * 2.0f), std::max(0.0f, parent.h - off.y * 2.0f) };
            const float ax = (anchor == "TopLeft" || anchor == "Left" || anchor == "BottomLeft") ? 0.0f : (anchor == "Top" || anchor == "Center" || anchor == "Bottom") ? 0.5f : 1.0f;
            const float ay = (anchor == "TopLeft" || anchor == "Top" || anchor == "TopRight") ? 0.0f : (anchor == "Left" || anchor == "Center" || anchor == "Right") ? 0.5f : 1.0f;
            return { parent.x + parent.w * ax - c.size.x * ax + off.x, parent.y + parent.h * ay - c.size.y * ay + off.y, c.size.x, c.size.y };
        }

        // The area children are laid out in (scroll view and tab view change it).
        R ChildArea(const json& w, const std::string& t, const R& inner) {
            if (t == "TabView") { const float h = HeaderHeight(w, t); return { inner.x, inner.y + h, inner.w, std::max(0.0f, inner.h - h) }; }
            if (t == "ScrollView") {
                const float contentH = ContentHeight(w, t);
                const bool scrolls = contentH > inner.h;
                return { inner.x, inner.y, scrolls && Flag(w, t, "ShowBar") ? inner.w - 8.0f : inner.w, inner.h };
            }
            return inner;
        }
        float ContentHeight(const json& w, const std::string& t) {
            const V2 e = Str(w, t, "Layout") == "None" ? FreeExtent(w, t) : ChildrenExtent(w, t);
            return e.y;
        }

        // Places `list` (an array of sibling widgets) inside `area`; used for the canvas root and, through PlaceChildren, for nested widgets.
        void Place(const json& list, const R& area, const R& clip, float opacity, int parentItem, std::vector<int>& path,
                   const std::string& parentType, const json& parentWidget) {
            (void)parentType; (void)parentWidget;
            std::vector<Kid> kids;
            for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                const json& c = list[static_cast<size_t>(i)];
                if (!Flag(c, TypeOf(c), "Visible")) continue;
                const std::string ct = TypeOf(c);
                kids.push_back({ &c, ct, Preferred(c, ct), i });
            }
            for (const Kid& k : kids) {
                const R b = PlaceFree(k, area, Str(*k.w, k.type, "Anchor"), Vec(*k.w, k.type, "Offset"));
                path.push_back(k.index);
                Emit(k, b, clip, opacity, parentItem, path);
                path.pop_back();
            }
        }

        void Emit(const Kid& k, const R& bounds, const R& clip, float parentOpacity, int parentItem, std::vector<int>& path) {
            const json& w = *k.w;
            const std::string& t = k.type;
            Item item;
            item.widget = &w; item.type = t; item.path = path; item.bounds = bounds; item.clip = clip;
            item.opacity = parentOpacity * std::max(0.0f, Num(w, t, "Opacity"));
            item.parent = parentItem;
            m_items->push_back(item);
            const int self = static_cast<int>(m_items->size()) - 1;

            const json* kidsJson = Children(w);
            if (!kidsJson || kidsJson->empty()) return;
            const float pad = Num(w, t, "Padding");
            const R inner = ChildArea(w, t, bounds.Inset(pad));
            const R childClip = t == "ScrollView" ? Intersect(clip, bounds) : clip;
            const std::string layout = Str(w, t, "Layout");
            auto kids = VisibleKids(w, t);
            // Draw order: by Order (stable).
            std::vector<Kid> drawOrder = kids;
            std::stable_sort(drawOrder.begin(), drawOrder.end(), [&](const Kid& a, const Kid& b) { return Num(*a.w, a.type, "Order") < Num(*b.w, b.type, "Order"); });

            auto emitKid = [&](const Kid& c, const R& cb) {
                path.push_back(c.index);
                Emit(c, cb, childClip, m_items->at(static_cast<size_t>(self)).opacity, self, path);
                path.pop_back();
            };

            if (layout == "None") {
                for (const Kid& c : drawOrder) emitKid(c, PlaceFree(c, inner, Str(*c.w, c.type, "Anchor"), Vec(*c.w, c.type, "Offset")));
                return;
            }
            const float spacing = Num(w, t, "Spacing");
            std::map<int, R> rects;
            if (layout == "Grid") {
                const int cols = std::max(1, static_cast<int>(Num(w, t, "GridColumns")));
                const V2 cell = GridCell(kids);
                int i = 0;
                for (const Kid& c : kids) {
                    rects[c.index] = { inner.x + (i % cols) * (cell.x + spacing), inner.y + (i / cols) * (cell.y + spacing), cell.x, cell.y };
                    ++i;
                }
            } else {
                const std::string align = Str(w, t, "ChildAlign");
                float x = inner.x, y = inner.y;
                for (const Kid& c : kids) {
                    const bool stretch = Str(*c.w, c.type, "Anchor") == "Stretch";
                    if (layout == "Vertical") {
                        const float cw = stretch ? inner.w : c.size.x;
                        const float cx = align == "Center" ? inner.x + (inner.w - cw) * 0.5f : align == "End" ? inner.Right() - cw : inner.x;
                        rects[c.index] = { cx, y, cw, c.size.y };
                        y += c.size.y + spacing;
                    } else {
                        const float ch = stretch ? inner.h : c.size.y;
                        const float cy = align == "Center" ? inner.y + (inner.h - ch) * 0.5f : align == "End" ? inner.Bottom() - ch : inner.y;
                        rects[c.index] = { x, cy, c.size.x, ch };
                        x += c.size.x + spacing;
                    }
                }
            }
            for (const Kid& c : drawOrder) emitKid(c, rects[c.index]);
        }
    };

    // The widget at a path, or nullptr.
    inline json* Resolve(json& canvas, const std::vector<int>& path) {
        if (path.empty() || !canvas.contains("widgets")) return nullptr;
        json* list = &canvas["widgets"];
        json* node = nullptr;
        for (int index : path) {
            if (!list || !list->is_array() || index < 0 || index >= static_cast<int>(list->size())) return nullptr;
            node = &(*list)[static_cast<size_t>(index)];
            list = node->contains("children") ? &(*node)["children"] : nullptr;
        }
        return node;
    }

    // The array a widget at `path` lives in (the canvas list for a top-level widget).
    inline json* SiblingList(json& canvas, const std::vector<int>& path) {
        if (path.empty()) return nullptr;
        if (path.size() == 1) return canvas.contains("widgets") ? &canvas["widgets"] : nullptr;
        std::vector<int> parent(path.begin(), path.end() - 1);
        json* p = Resolve(canvas, parent);
        return p && p->contains("children") ? &(*p)["children"] : nullptr;
    }

    inline json NewCanvas(const std::string& name) {
        return { { "name", name }, { "sortOrder", 0 }, { "widgets", json::array() } };
    }

    // ---- editing helpers (used by the UI editor's scene view and hierarchy) ----

    // Where the anchor sits inside the parent, 0..1 on each axis; a widget's pivot is its anchor. Stretch: not a point.
    inline bool AnchorFactors(const std::string& anchor, float& ax, float& ay) {
        static const struct { const char* name; float x, y; } k[] = {
            { "TopLeft", 0, 0 }, { "Top", 0.5f, 0 }, { "TopRight", 1, 0 }, { "Left", 0, 0.5f }, { "Center", 0.5f, 0.5f },
            { "Right", 1, 0.5f }, { "BottomLeft", 0, 1 }, { "Bottom", 0.5f, 1 }, { "BottomRight", 1, 1 } };
        for (const auto& a : k) if (anchor == a.name) { ax = a.x; ay = a.y; return true; }
        return false;
    }

    // Resize handles: which edges move.
    enum HandleBits { HandleLeft = 1, HandleRight = 2, HandleTop = 4, HandleBottom = 8 };

    // Drags the edges named by `handle` of a widget currently laid out at `bounds` by `delta` (canvas units). The widget's
    // Size becomes the new size and its Offset is corrected so the opposite edges stay where they are, whatever the anchor.
    // `snap` > 0 rounds the moved edges to that grid. Returns false for a stretched widget (its Offset is a margin: use the Inspector).
    inline bool ResizeWidget(json& w, const std::string& type, const R& bounds, int handle, V2 delta, float snap = 0.0f, float minSize = 4.0f) {
        float ax = 0, ay = 0;
        if (!AnchorFactors(Str(w, type, "Anchor"), ax, ay)) return false;
        float L = bounds.x, T = bounds.y, Rr = bounds.Right(), B = bounds.Bottom();
        auto sn = [&](float v) { return snap > 0.0f ? std::round(v / snap) * snap : std::round(v); };
        if (handle & HandleLeft)   L  = sn(L + delta.x);
        if (handle & HandleRight)  Rr = sn(Rr + delta.x);
        if (handle & HandleTop)    T  = sn(T + delta.y);
        if (handle & HandleBottom) B  = sn(B + delta.y);
        if (Rr - L < minSize) { if (handle & HandleLeft) L = Rr - minSize; else Rr = L + minSize; }
        if (B - T < minSize)  { if (handle & HandleTop)  T = B - minSize;  else B = T + minSize; }
        const float nw = Rr - L, nh = B - T;
        V2 off = Vec(w, type, "Offset");
        off.x += (L - bounds.x) + ax * (nw - bounds.w);
        off.y += (T - bounds.y) + ay * (nh - bounds.h);
        SetProp(w, type, "Size", json::array({ nw, nh }));
        SetProp(w, type, "Offset", json::array({ off.x, off.y }));
        return true;
    }

    // Moves the widget at `from` to be the last child of the widget at `into` (an empty `into`: the end of the canvas list).
    // Refuses to move a widget into itself or its own children. Returns the widget's new path (empty when refused).
    inline std::vector<int> ReparentWidget(json& canvas, const std::vector<int>& from, const std::vector<int>& into) {
        if (from.empty()) return {};
        if (into.size() >= from.size() && std::equal(from.begin(), from.end(), into.begin())) return {};   // into itself or a descendant
        json* src = Resolve(canvas, from);
        json* list = SiblingList(canvas, from);
        if (!src || !list) return {};
        json moving = *src;
        // `into` may pass through the list we remove from: later siblings shift up by one
        std::vector<int> target = into;
        if (target.size() >= from.size()) {
            const size_t level = from.size() - 1;
            if (std::equal(from.begin(), from.begin() + static_cast<long>(level), target.begin()) && target[level] > from.back()) --target[level];
        }
        list->erase(list->begin() + from.back());
        json* dest = nullptr;
        if (target.empty()) dest = &canvas["widgets"];
        else { json* parent = Resolve(canvas, target); if (!parent) return {}; dest = &(*parent)["children"]; }
        if (!dest->is_array()) *dest = json::array();
        dest->push_back(std::move(moving));
        std::vector<int> now = target;
        now.push_back(static_cast<int>(dest->size()) - 1);
        return now;
    }

    // True when the widget (or anything inside it) has `needle` in its type or Name. Case-insensitive; an empty needle matches.
    inline bool WidgetMatches(const json& w, const std::string& needle) {
        if (needle.empty()) return true;
        auto lower = [](std::string v) { for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return v; };
        const std::string type = w.value("type", std::string("Panel"));
        const std::string name = w.contains("props") && w["props"].contains("Name") && w["props"]["Name"].is_string() ? w["props"]["Name"].get<std::string>() : std::string();
        const std::string n = lower(needle);
        if (lower(type).find(n) != std::string::npos || lower(name).find(n) != std::string::npos) return true;
        if (w.contains("children") && w["children"].is_array())
            for (const json& c : w["children"]) if (WidgetMatches(c, n)) return true;
        return false;
    }

    // The class names that derive from UiScript in the given C# source text (for the Script picker in the Inspector).
    inline std::vector<std::string> FindUiScripts(const std::string& source) {
        std::vector<std::string> out;
        size_t at = 0;
        while ((at = source.find("class ", at)) != std::string::npos) {
            const bool wordStart = at == 0 || !(std::isalnum(static_cast<unsigned char>(source[at - 1])) || source[at - 1] == '_');
            at += 6;
            if (!wordStart) continue;
            size_t e = at;
            while (e < source.size() && (std::isalnum(static_cast<unsigned char>(source[e])) || source[e] == '_')) ++e;
            const std::string name = source.substr(at, e - at);
            while (e < source.size() && std::isspace(static_cast<unsigned char>(source[e]))) ++e;
            if (!name.empty() && e < source.size() && source[e] == ':') {
                ++e;
                while (e < source.size() && std::isspace(static_cast<unsigned char>(source[e]))) ++e;
                if (source.compare(e, 8, "UiScript") == 0 && (e + 8 >= source.size() || !(std::isalnum(static_cast<unsigned char>(source[e + 8])) || source[e + 8] == '_')))
                    out.push_back(name);
            }
        }
        return out;
    }

    // The C# file a new widget script starts from.
    inline std::string NewUiScriptSource(const std::string& className) {
        return "// Runs on one widget: write this class name in the widget's Script field (UI editor, Inspector).\n"
               "// `Widget` is the widget it sits on; Find<T>(\"name\") finds the others on the same canvas.\n"
               "public class " + className + " : UiScript\n{\n"
               "    public override void OnStart()\n    {\n"
               "        if (Widget is Button button) button.OnClick = () => Print(\"" + className + ": clicked\");\n"
               "    }\n\n"
               "    public override void OnUpdate(float dt)\n    {\n    }\n}\n";
    }

} // namespace Sage::UiEdit
