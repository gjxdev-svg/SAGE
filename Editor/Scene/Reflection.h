#pragma once

#include "Core/Guid.h"
#include "Core/Math.h"
#include "Scene/Components.h"

#include <flecs.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Sage {

    // ============================================================================
    //  Component reflection: one description per component drives scene saving/loading
    //  today, and the editor inspector and C# bindings later.
    //
    //      struct Health { float current = 100.0f; float max = 100.0f; };
    //
    //      ComponentRegistry::Get().Register<Health>("Health", {
    //          SAGE_FIELD(Health, current),
    //          SAGE_FIELD(Health, max),
    //      });
    //
    //  Rules for saved data:
    //    * Fields missing from a file keep their default value (adding a field needs no migration).
    //    * Unknown fields / components in a file are ignored with a warning.
    //    * Renaming or retyping a field DOES need a migration step (see FormatMigrator).
    // ============================================================================

    enum class FieldType { Float, Int, Bool, String, Vec2, Vec3, Vec4, Quat, Guid };

    struct FieldDesc {
        const char* name;
        FieldType   type;
        size_t      offset;
    };

    template <class T> struct FieldTypeOf;
    template <> struct FieldTypeOf<float> { static constexpr FieldType value = FieldType::Float; };
    template <> struct FieldTypeOf<int> { static constexpr FieldType value = FieldType::Int; };
    template <> struct FieldTypeOf<bool> { static constexpr FieldType value = FieldType::Bool; };
    template <> struct FieldTypeOf<std::string> { static constexpr FieldType value = FieldType::String; };
    template <> struct FieldTypeOf<Vec2> { static constexpr FieldType value = FieldType::Vec2; };
    template <> struct FieldTypeOf<Vec3> { static constexpr FieldType value = FieldType::Vec3; };
    template <> struct FieldTypeOf<Vec4> { static constexpr FieldType value = FieldType::Vec4; };
    template <> struct FieldTypeOf<Quat> { static constexpr FieldType value = FieldType::Quat; };
    template <> struct FieldTypeOf<Guid> { static constexpr FieldType value = FieldType::Guid; };

#define SAGE_FIELD(Type, member) \
    ::Sage::FieldDesc{ #member, ::Sage::FieldTypeOf<decltype(Type::member)>::value, offsetof(Type, member) }

    // Read / write one field of a component object (object points at the component struct).
    void WriteField(const FieldDesc& field, const void* object, nlohmann::json& out);
    void ReadField(const FieldDesc& field, void* object, const nlohmann::json& in);

    struct ComponentInfo {
        std::string             name;
        std::vector<FieldDesc>  fields;

        std::function<bool(flecs::entity)>                       has;
        std::function<bool(flecs::entity, nlohmann::json&)>      toJson;     // false if the entity lacks it
        std::function<void(flecs::entity, const nlohmann::json&)> fromJson;  // starts from the current value, applies present fields
        std::function<void* (flecs::entity)>                      access;     // mutable pointer or nullptr (call modified() after editing)
        std::function<void(flecs::entity)>                       modified;
        std::function<void(flecs::entity)>                       remove;     // removes the component from the entity
        std::function<void(flecs::world&)>                       addToWorld;
    };

    class ComponentRegistry {
    public:
        static ComponentRegistry& Get();

        template <class T>
        void Register(const char* name, std::vector<FieldDesc> fields) {
            if (Find(name)) return;   // idempotent

            ComponentInfo info;
            info.name = name;
            info.fields = fields;

            info.has = [](flecs::entity e) { return e.try_get<T>() != nullptr; };

            info.toJson = [fields](flecs::entity e, nlohmann::json& out) {
                const T* component = e.try_get<T>();
                if (!component) return false;
                out = nlohmann::json::object();
                for (const FieldDesc& f : fields) WriteField(f, component, out[f.name]);
                return true;
                };

            info.fromJson = [fields](flecs::entity e, const nlohmann::json& in) {
                const T* current = e.try_get<T>();
                T value = current ? *current : T{};
                for (const FieldDesc& f : fields) {
                    if (in.is_object() && in.contains(f.name)) ReadField(f, &value, in[f.name]);
                }
                e.set<T>(std::move(value));
                };

            info.access = [](flecs::entity e) -> void* { return e.try_get_mut<T>(); };
            info.modified = [](flecs::entity e) { e.modified<T>(); };
            info.remove = [](flecs::entity e) { e.remove<T>(); };
            info.addToWorld = [](flecs::world& w) { w.component<T>(); };

            m_infos.push_back(std::move(info));
        }

        const std::vector<ComponentInfo>& All() const { return m_infos; }
        const ComponentInfo* Find(std::string_view name) const;
        void RegisterWithWorld(flecs::world& world) const;

    private:
        std::vector<ComponentInfo> m_infos;
    };

    // Name and Transform. Called by Scene's constructor.
    void RegisterBuiltinComponents();

} // namespace Sage