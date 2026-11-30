#pragma once

// Put this file in Editor/UI/ImGuiStd.h
//
// InputText for std::string (the same helper that ships as imgui_stdlib in the ImGui repo, header only so the build
// does not need another source file).

#include "imgui.h"

#include <string>

namespace Sage {

inline int StdStringResizeCallback(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        std::string* str = static_cast<std::string*>(data->UserData);
        str->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = const_cast<char*>(str->c_str());
    }
    return 0;
}

inline bool InputTextStd(const char* label, std::string* str, ImGuiInputTextFlags flags = 0) {
    flags |= ImGuiInputTextFlags_CallbackResize;
    return ImGui::InputText(label, const_cast<char*>(str->c_str()), str->capacity() + 1, flags, StdStringResizeCallback, str);
}

inline bool InputTextMultilineStd(const char* label, std::string* str, const ImVec2& size, ImGuiInputTextFlags flags = 0) {
    flags |= ImGuiInputTextFlags_CallbackResize;
    return ImGui::InputTextMultiline(label, const_cast<char*>(str->c_str()), str->capacity() + 1, size, flags,
                                     StdStringResizeCallback, str);
}

} // namespace Sage
