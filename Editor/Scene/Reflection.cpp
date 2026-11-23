#include "Scene/Reflection.h"
#include "Core/Log.h"
#include "Scene/Components2D.h"

#include <mutex>

namespace Sage {

using nlohmann::json;

namespace {

template <class T>
T* At(void* object, size_t offset) { return reinterpret_cast<T*>(static_cast<char*>(object) + offset); }
template <class T>
const T* At(const void* object, size_t offset) { return reinterpret_cast<const T*>(static_cast<const char*>(object) + offset); }

bool ReadFloats(const json& in, float* out, size_t count) {
    if (!in.is_array() || in.size() < count) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!in[i].is_number()) return false;
        out[i] = in[i].get<float>();
    }
    return true;
}

} // namespace

void WriteField(const FieldDesc& field, const void* object, json& out) {
    switch (field.type) {
        case FieldType::Float:  out = *At<float>(object, field.offset); break;
        case FieldType::Int:    out = *At<int>(object, field.offset); break;
        case FieldType::Bool:   out = *At<bool>(object, field.offset); break;
        case FieldType::String: out = *At<std::string>(object, field.offset); break;
        case FieldType::Vec2: { const Vec2& v = *At<Vec2>(object, field.offset); out = json::array({ v.x, v.y }); break; }
        case FieldType::Vec3: { const Vec3& v = *At<Vec3>(object, field.offset); out = json::array({ v.x, v.y, v.z }); break; }
        case FieldType::Vec4: { const Vec4& v = *At<Vec4>(object, field.offset); out = json::array({ v.x, v.y, v.z, v.w }); break; }
        case FieldType::Quat: { const Quat& q = *At<Quat>(object, field.offset); out = json::array({ q.x, q.y, q.z, q.w }); break; }  // x y z w
        case FieldType::Guid:   out = At<Guid>(object, field.offset)->ToString(); break;
    }
}

void ReadField(const FieldDesc& field, void* object, const json& in) {
    bool ok = true;
    switch (field.type) {
        case FieldType::Float:  if ((ok = in.is_number()))         *At<float>(object, field.offset) = in.get<float>(); break;
        case FieldType::Int:    if ((ok = in.is_number_integer())) *At<int>(object, field.offset) = in.get<int>(); break;
        case FieldType::Bool:   if ((ok = in.is_boolean()))        *At<bool>(object, field.offset) = in.get<bool>(); break;
        case FieldType::String: if ((ok = in.is_string()))         *At<std::string>(object, field.offset) = in.get<std::string>(); break;
        case FieldType::Vec2: { float f[2]; if ((ok = ReadFloats(in, f, 2))) *At<Vec2>(object, field.offset) = Vec2(f[0], f[1]); break; }
        case FieldType::Vec3: { float f[3]; if ((ok = ReadFloats(in, f, 3))) *At<Vec3>(object, field.offset) = Vec3(f[0], f[1], f[2]); break; }
        case FieldType::Vec4: { float f[4]; if ((ok = ReadFloats(in, f, 4))) *At<Vec4>(object, field.offset) = Vec4(f[0], f[1], f[2], f[3]); break; }
        case FieldType::Quat: { float f[4]; if ((ok = ReadFloats(in, f, 4))) *At<Quat>(object, field.offset) = Quat(f[3], f[0], f[1], f[2]); break; }
        case FieldType::Guid: {
            ok = in.is_string();
            if (ok) {
                const Guid g = Guid::FromString(in.get<std::string>());
                ok = g.IsValid();
                if (ok) *At<Guid>(object, field.offset) = g;
            }
            break;
        }
    }
    if (!ok) SAGE_LOG_WARN("Field '%s' has the wrong type in the file; keeping its default", field.name);
}

ComponentRegistry& ComponentRegistry::Get() {
    static ComponentRegistry registry;
    return registry;
}

const ComponentInfo* ComponentRegistry::Find(std::string_view name) const {
    for (const ComponentInfo& info : m_infos)
        if (info.name == name) return &info;
    return nullptr;
}

void ComponentRegistry::RegisterWithWorld(flecs::world& world) const {
    for (const ComponentInfo& info : m_infos) info.addToWorld(world);
}

void RegisterBuiltinComponents() {
    static std::once_flag once;
    std::call_once(once, [] {
        ComponentRegistry& registry = ComponentRegistry::Get();
        registry.Register<Name>("Name", { SAGE_FIELD(Name, value) });
        registry.Register<Transform>("Transform", {
            SAGE_FIELD(Transform, position),
            SAGE_FIELD(Transform, rotation),
            SAGE_FIELD(Transform, scale),
        });
        RegisterComponents2D();
    });
}

} // namespace Sage