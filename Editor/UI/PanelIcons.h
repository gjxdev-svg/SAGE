#pragma once

// Small hand-drawn icons for the Project and Hierarchy panels: folders, one page icon per kind of file, and one tile per
// kind of object. They are drawn with ImGui's draw list, so they need no image files and stay sharp at any size.

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <string>

namespace Sage::PanelIcons {

    inline ImU32 Rgb(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
    inline ImU32 Lighter(ImU32 c, float k) {
        const int r = int(c & 0xFF), g = int((c >> 8) & 0xFF), b = int((c >> 16) & 0xFF), a = int((c >> 24) & 0xFF);
        auto up = [&](int v) { return std::min(255, int(v + (255 - v) * k)); };
        return IM_COL32(up(r), up(g), up(b), a);
    }
    inline ImU32 Darker(ImU32 c, float k) {
        const int r = int(c & 0xFF), g = int((c >> 8) & 0xFF), b = int((c >> 16) & 0xFF), a = int((c >> 24) & 0xFF);
        return IM_COL32(int(r * (1 - k)), int(g * (1 - k)), int(b * (1 - k)), a);
    }

    // ---- files ------------------------------------------------------------------------------------------------------
    enum class FileKind { Image, Scene, Prefab, Script, Audio, Font, Ui, Data, Text, Other };

    inline std::string LowerExt(const std::string& ext) {
        std::string e = ext;
        for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return e;
    }
    inline FileKind KindOf(const std::string& extension) {
        const std::string e = LowerExt(extension);
        if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".tga") return FileKind::Image;
        if (e == ".scene") return FileKind::Scene;
        if (e == ".prefab") return FileKind::Prefab;
        if (e == ".cs") return FileKind::Script;
        if (e == ".wav" || e == ".mp3" || e == ".flac" || e == ".ogg") return FileKind::Audio;
        if (e == ".ttf" || e == ".otf") return FileKind::Font;
        if (e == ".ui") return FileKind::Ui;
        if (e == ".asset" || e == ".json" || e == ".input" || e == ".layout") return FileKind::Data;
        if (e == ".txt" || e == ".map" || e == ".md") return FileKind::Text;
        return FileKind::Other;
    }
    inline ImU32 ColorOf(FileKind k) {
        switch (k) {
        case FileKind::Image:  return Rgb(70, 160, 110);
        case FileKind::Scene:  return Rgb(70, 130, 205);
        case FileKind::Prefab: return Rgb(150, 100, 205);
        case FileKind::Script: return Rgb(90, 170, 90);
        case FileKind::Audio:  return Rgb(215, 140, 60);
        case FileKind::Font:   return Rgb(130, 135, 150);
        case FileKind::Ui:     return Rgb(60, 160, 170);
        case FileKind::Data:   return Rgb(180, 165, 80);
        case FileKind::Text:   return Rgb(125, 130, 145);
        default:               return Rgb(105, 110, 124);
        }
    }
    inline const char* NameOf(FileKind k) {
        switch (k) {
        case FileKind::Image: return "Image";   case FileKind::Scene: return "Scene";  case FileKind::Prefab: return "Prefab";
        case FileKind::Script: return "Script"; case FileKind::Audio: return "Sound";  case FileKind::Font: return "Font";
        case FileKind::Ui: return "UI screen";  case FileKind::Data: return "Data";    case FileKind::Text: return "Text";
        default: return "File";
        }
    }

    inline void Folder(ImDrawList* dl, ImVec2 p, float s, bool dim = false) {
        const ImU32 back = dim ? Rgb(150, 125, 70) : Rgb(205, 165, 75), front = dim ? Rgb(175, 148, 90) : Rgb(240, 200, 100);
        auto P = [&](float x, float y) { return ImVec2(p.x + s * x, p.y + s * y); };
        dl->AddRectFilled(P(.04f, .18f), P(.42f, .36f), back, s * 0.06f);
        dl->AddRectFilled(P(.04f, .28f), P(.96f, .84f), back, s * 0.09f);
        dl->AddRectFilled(P(.04f, .40f), P(.96f, .86f), front, s * 0.09f);
    }

    // a left arrow on a round button: "up one folder"
    inline void Back(ImDrawList* dl, ImVec2 p, float s) {
        auto P = [&](float x, float y) { return ImVec2(p.x + s * x, p.y + s * y); };
        dl->AddRectFilled(P(.06f, .1f), P(.94f, .9f), Rgb(92, 98, 116), s * 0.2f);
        const float th = std::max(1.2f, s * 0.1f);
        dl->AddLine(P(.7f, .5f), P(.3f, .5f), Rgb(240, 242, 248), th);
        dl->AddLine(P(.46f, .32f), P(.3f, .5f), Rgb(240, 242, 248), th);
        dl->AddLine(P(.46f, .68f), P(.3f, .5f), Rgb(240, 242, 248), th);
    }

    inline void Glyph(ImDrawList* dl, ImVec2 p, float s, FileKind k, ImU32 ink) {
        auto P = [&](float x, float y) { return ImVec2(p.x + s * x, p.y + s * y); };
        const float th = std::max(1.0f, s * 0.07f);
        auto text = [&](const char* t, float size) {
            const float fs = s * size;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, t);
            dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + (s - ts.x) * 0.5f, p.y + s * 0.62f - ts.y * 0.5f), ink, t);
        };
        switch (k) {
        case FileKind::Image:
            dl->AddTriangleFilled(P(.26f, .78f), P(.45f, .5f), P(.64f, .78f), ink);
            dl->AddTriangleFilled(P(.5f, .78f), P(.64f, .6f), P(.78f, .78f), ink);
            dl->AddCircleFilled(P(.65f, .42f), s * 0.07f, ink);
            break;
        case FileKind::Scene:
            dl->AddRect(P(.26f, .44f), P(.74f, .8f), ink, 0.0f, 0, th);
            dl->AddLine(P(.26f, .56f), P(.74f, .56f), ink, th);
            dl->AddLine(P(.36f, .44f), P(.42f, .56f), ink, th);
            dl->AddLine(P(.5f, .44f), P(.56f, .56f), ink, th);
            break;
        case FileKind::Prefab:
            dl->AddRect(P(.3f, .5f), P(.62f, .8f), ink, 0.0f, 0, th);
            dl->AddRect(P(.38f, .42f), P(.7f, .72f), ink, 0.0f, 0, th);
            break;
        case FileKind::Script:
            dl->AddLine(P(.42f, .46f), P(.28f, .62f), ink, th * 1.3f); dl->AddLine(P(.28f, .62f), P(.42f, .78f), ink, th * 1.3f);
            dl->AddLine(P(.58f, .46f), P(.72f, .62f), ink, th * 1.3f); dl->AddLine(P(.72f, .62f), P(.58f, .78f), ink, th * 1.3f);
            break;
        case FileKind::Audio:
            dl->AddCircleFilled(P(.4f, .74f), s * 0.09f, ink);
            dl->AddLine(P(.48f, .74f), P(.48f, .44f), ink, th * 1.2f);
            dl->AddLine(P(.48f, .44f), P(.66f, .5f), ink, th * 1.2f);
            break;
        case FileKind::Font: text("Aa", 0.34f); break;
        case FileKind::Ui:
            dl->AddRect(P(.26f, .44f), P(.74f, .8f), ink, s * 0.03f, 0, th);
            dl->AddLine(P(.26f, .54f), P(.74f, .54f), ink, th);
            dl->AddRectFilled(P(.34f, .62f), P(.56f, .72f), ink);
            break;
        case FileKind::Data: text("{ }", 0.3f); break;
        default:
            for (float y : { .48f, .6f, .72f }) dl->AddLine(P(.28f, y), P(y == .72f ? .52f : .72f, y), ink, th);
            break;
        }
    }

    // a page with a folded corner, coloured by kind, with a small picture on it
    inline void File(ImDrawList* dl, ImVec2 p, float s, FileKind k) {
        const ImU32 col = ColorOf(k);
        auto P = [&](float x, float y) { return ImVec2(p.x + s * x, p.y + s * y); };
        const ImVec2 poly[5] = { P(.16f, .04f), P(.62f, .04f), P(.84f, .26f), P(.84f, .96f), P(.16f, .96f) };
        dl->AddConvexPolyFilled(poly, 5, col);
        const ImVec2 fold[3] = { P(.62f, .04f), P(.62f, .26f), P(.84f, .26f) };
        dl->AddConvexPolyFilled(fold, 3, Lighter(col, 0.45f));
        Glyph(dl, p, s, k, Rgb(255, 255, 255, 235));
    }

    // ---- scene objects ------------------------------------------------------------------------------------------------
    enum class EntityKind { Empty, Group, Sprite, Physics, Collider, Audio, Script, Canvas };

    inline ImU32 ColorOf(EntityKind k) {
        switch (k) {
        case EntityKind::Group:    return Rgb(88, 100, 140);
        case EntityKind::Sprite:   return Rgb(215, 135, 55);
        case EntityKind::Physics:  return Rgb(80, 165, 95);
        case EntityKind::Collider: return Rgb(60, 160, 165);
        case EntityKind::Audio:    return Rgb(70, 150, 205);
        case EntityKind::Script:   return Rgb(125, 105, 205);
        case EntityKind::Canvas:   return Rgb(205, 95, 140);
        default:                   return Rgb(98, 102, 114);
        }
    }
    inline const char* NameOf(EntityKind k) {
        switch (k) {
        case EntityKind::Group: return "Holds other objects";     case EntityKind::Sprite: return "Shows a picture";
        case EntityKind::Physics: return "Moves with physics";    case EntityKind::Collider: return "Solid (collider)";
        case EntityKind::Audio: return "Plays a sound";           case EntityKind::Script: return "Runs a script";
        case EntityKind::Canvas: return "Shows a UI screen";
        default: return "Empty object";
        }
    }

    inline void Entity(ImDrawList* dl, ImVec2 p, float s, EntityKind k, bool dim = false, bool flat = false) {
        ImU32 col = ColorOf(k);
        if (dim) col = Darker(col, 0.45f);
        // flat: just the drawing in the kind's colour, no tile behind it (used by the Hierarchy)
        const ImU32 ink = flat ? (dim ? Darker(col, 0.8f) : col) : (dim ? Rgb(255, 255, 255, 140) : Rgb(255, 255, 255, 240));
        auto P = [&](float x, float y) { return ImVec2(p.x + s * x, p.y + s * y); };
        const float th = std::max(1.0f, s * 0.09f);
        if (!flat) dl->AddRectFilled(p, ImVec2(p.x + s, p.y + s), col, s * 0.22f);
        switch (k) {
        case EntityKind::Empty:
            dl->AddRect(P(.3f, .3f), P(.7f, .7f), ink, s * 0.04f, 0, th);
            break;
        case EntityKind::Group:
            dl->AddRect(P(.24f, .24f), P(.62f, .62f), ink, s * 0.04f, 0, th);
            dl->AddRect(P(.38f, .38f), P(.76f, .76f), ink, s * 0.04f, 0, th);
            break;
        case EntityKind::Sprite:
            dl->AddTriangleFilled(P(.2f, .76f), P(.42f, .42f), P(.64f, .76f), ink);
            dl->AddTriangleFilled(P(.5f, .76f), P(.66f, .54f), P(.82f, .76f), ink);
            dl->AddCircleFilled(P(.68f, .32f), s * 0.09f, ink);
            break;
        case EntityKind::Physics:
            dl->AddCircle(P(.5f, .4f), s * 0.2f, ink, 0, th);
            dl->AddLine(P(.5f, .66f), P(.5f, .84f), ink, th);
            dl->AddLine(P(.5f, .84f), P(.4f, .74f), ink, th); dl->AddLine(P(.5f, .84f), P(.6f, .74f), ink, th);
            break;
        case EntityKind::Collider:
            dl->AddRect(P(.22f, .28f), P(.78f, .72f), ink, 0.0f, 0, th);
            for (float x : { .22f, .78f }) for (float y : { .28f, .72f }) dl->AddRectFilled(P(x - .06f, y - .06f), P(x + .06f, y + .06f), ink);
            break;
        case EntityKind::Audio:
            dl->AddRectFilled(P(.22f, .4f), P(.38f, .6f), ink);
            dl->AddTriangleFilled(P(.38f, .4f), P(.38f, .6f), P(.56f, .76f), ink);
            dl->AddTriangleFilled(P(.38f, .4f), P(.56f, .24f), P(.56f, .76f), ink);
            dl->AddBezierQuadratic(P(.64f, .38f), P(.74f, .5f), P(.64f, .62f), ink, th);
            break;
        case EntityKind::Canvas:   // a screen with a button on it
            dl->AddRect(P(.2f, .26f), P(.8f, .74f), ink, s * 0.05f, 0, th);
            dl->AddRectFilled(P(.32f, .5f), P(.58f, .62f), ink, s * 0.03f);
            dl->AddRectFilled(P(.32f, .36f), P(.5f, .42f), ink);
            break;
        case EntityKind::Script:
            dl->AddLine(P(.42f, .3f), P(.26f, .5f), ink, th * 1.2f); dl->AddLine(P(.26f, .5f), P(.42f, .7f), ink, th * 1.2f);
            dl->AddLine(P(.58f, .3f), P(.74f, .5f), ink, th * 1.2f); dl->AddLine(P(.74f, .5f), P(.58f, .7f), ink, th * 1.2f);
            break;
        }
    }

} // namespace Sage::PanelIcons
