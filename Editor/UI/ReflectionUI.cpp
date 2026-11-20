#include "UI/ReflectionUI.h"

#include "imgui.h"

#include <cstring>
#include <string>

bool DrawFieldEditor(const Sage::FieldDesc& field, void* object) {
    char* base = static_cast<char*>(object) + field.offset;

    switch (field.type) {
        case Sage::FieldType::Float:
            return ImGui::DragFloat(field.name, reinterpret_cast<float*>(base), 0.01f);
        case Sage::FieldType::Int:
            return ImGui::DragInt(field.name, reinterpret_cast<int*>(base));
        case Sage::FieldType::Bool:
            return ImGui::Checkbox(field.name, reinterpret_cast<bool*>(base));
        case Sage::FieldType::String: {
            auto* value = reinterpret_cast<std::string*>(base);
            char buffer[256];
            std::strncpy(buffer, value->c_str(), sizeof(buffer) - 1);
            buffer[sizeof(buffer) - 1] = '\0';
            if (ImGui::InputText(field.name, buffer, sizeof(buffer))) { *value = buffer; return true; }
            return false;
        }
        case Sage::FieldType::Vec2:
            return ImGui::DragFloat2(field.name, &reinterpret_cast<Sage::Vec2*>(base)->x, 0.01f);
        case Sage::FieldType::Vec3:
            return ImGui::DragFloat3(field.name, &reinterpret_cast<Sage::Vec3*>(base)->x, 0.01f);
        case Sage::FieldType::Vec4:
            return ImGui::DragFloat4(field.name, &reinterpret_cast<Sage::Vec4*>(base)->x, 0.01f);
        case Sage::FieldType::Quat: {   // edited as Euler angles in degrees
            auto* q = reinterpret_cast<Sage::Quat*>(base);
            Sage::Vec3 euler = glm::degrees(glm::eulerAngles(*q));
            if (ImGui::DragFloat3(field.name, &euler.x, 0.5f)) {
                *q = Sage::Quat(glm::radians(euler));
                return true;
            }
            return false;
        }
        case Sage::FieldType::Guid:
            ImGui::LabelText(field.name, "%s", reinterpret_cast<Sage::Guid*>(base)->ToString().c_str());
            return false;
    }
    return false;
}