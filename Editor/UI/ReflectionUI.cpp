#include "UI/InfiniteDrag.h"
#include "UI/ReflectionUI.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

namespace {

    // Unity style: one row, a small coloured letter in front of each number (X Y Z W).
    bool DragVec(const char* id, float* v, int n, float speed) {
        static const char* names[4] = { "X", "Y", "Z", "W" };
        static const ImVec4 colors[4] = { ImVec4(0.90f, 0.42f, 0.42f, 1), ImVec4(0.55f, 0.82f, 0.42f, 1), ImVec4(0.42f, 0.64f, 0.95f, 1), ImVec4(0.72f, 0.72f, 0.72f, 1) };
        const float inner = 3.0f, gap = ImGui::GetStyle().ItemInnerSpacing.x;
        const float letterW = ImGui::CalcTextSize("X").x + inner;
        const float fieldW = std::max(20.0f, (ImGui::GetContentRegionAvail().x - gap * (n - 1) - letterW * n) / n);
        bool changed = false;
        ImGui::PushID(id);   // every row has the same X Y Z widgets: the row's own id keeps them apart
        for (int i = 0; i < n; ++i) {
            if (i) ImGui::SameLine(0.0f, gap);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(colors[i], "%s", names[i]);
            ImGui::SameLine(0.0f, inner);
            ImGui::SetNextItemWidth(fieldW);
            ImGui::PushID(i);
            changed |= ImGui::DragFloat("##v", &v[i], speed, 0.0f, 0.0f, "%g");
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) Sage::InfiniteDrag::Request();
            ImGui::PopID();
        }
        ImGui::PopID();
        return changed;
    }

    bool IsColorName(const char* name) {
        std::string n = name;
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return n.find("color") != std::string::npos || n.find("tint") != std::string::npos;
    }

} // namespace

bool DrawFieldEditor(const Sage::FieldDesc& field, void* object) {
    char* base = static_cast<char*>(object) + field.offset;

    // Unity layout: the name on the left, the editor filling the right side. The widgets get a hidden "##" label.
    const float x0 = ImGui::GetCursorPosX();
    const float labelWidth = ImGui::GetContentRegionAvail().x * 0.38f;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(field.name);
    ImGui::SameLine(x0 + std::max(labelWidth, 70.0f));
    ImGui::SetNextItemWidth(-1.0f);
    const std::string hidden = std::string("##") + field.name;
    const char* label = hidden.c_str();

    switch (field.type) {
        case Sage::FieldType::Float:
        {
            const bool changed = ImGui::DragFloat(label, reinterpret_cast<float*>(base), 0.01f);
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) Sage::InfiniteDrag::Request();
            return changed;
        }
        case Sage::FieldType::Int:
        {
            const bool changed = ImGui::DragInt(label, reinterpret_cast<int*>(base));
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) Sage::InfiniteDrag::Request();
            return changed;
        }
        case Sage::FieldType::Bool:
            return ImGui::Checkbox(label, reinterpret_cast<bool*>(base));
        case Sage::FieldType::String: {
            auto* value = reinterpret_cast<std::string*>(base);
            char buffer[256];
            std::strncpy(buffer, value->c_str(), sizeof(buffer) - 1);
            buffer[sizeof(buffer) - 1] = '\0';
            if (ImGui::InputText(label, buffer, sizeof(buffer))) { *value = buffer; return true; }
            return false;
        }
        case Sage::FieldType::Vec2:
            return DragVec(label, &reinterpret_cast<Sage::Vec2*>(base)->x, 2, 0.01f);
        case Sage::FieldType::Vec3:
            return DragVec(label, &reinterpret_cast<Sage::Vec3*>(base)->x, 3, 0.01f);
        case Sage::FieldType::Vec4:
            if (IsColorName(field.name))
                return ImGui::ColorEdit4(label, &reinterpret_cast<Sage::Vec4*>(base)->x, ImGuiColorEditFlags_AlphaPreviewHalf);
            return DragVec(label, &reinterpret_cast<Sage::Vec4*>(base)->x, 4, 0.01f);
        case Sage::FieldType::Quat: {   // edited as Euler angles in degrees
            auto* q = reinterpret_cast<Sage::Quat*>(base);
            Sage::Vec3 euler = glm::degrees(glm::eulerAngles(*q)) + Sage::Vec3(0.0f);   // + 0 turns -0 into 0
            if (DragVec(label, &euler.x, 3, 0.5f)) {
                *q = Sage::Quat(glm::radians(euler));
                return true;
            }
            return false;
        }
        case Sage::FieldType::Guid:
            ImGui::LabelText(label, "%s", reinterpret_cast<Sage::Guid*>(base)->ToString().c_str());
            return false;
    }
    return false;
}