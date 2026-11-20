#pragma once

#include "Core/Guid.h"
#include "Core/Math.h"
#include "Scene/Components.h"

#include <flecs.h>

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Sage {

// ============================================================================
//  Scene: a flecs world plus the rules the engine relies on.
//    * Every entity made through CreateEntity has Identity (GUID), Name, Transform, WorldTransform.
//    * Hierarchy is flecs' ChildOf relationship; destroying a parent destroys its children.
//    * GUID -> entity lookup is kept up to date by CreateEntity / DestroyEntity.
//  Not thread-safe: use from the main thread.
// ============================================================================
class Scene {
public:
    Scene();
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    flecs::world& World() { return m_world; }

    // Entities
    flecs::entity CreateEntity(std::string name = {}, flecs::entity parent = flecs::entity{});
    flecs::entity CreateEntityWithGuid(const Guid& guid, std::string name = {}, flecs::entity parent = flecs::entity{});
    void DestroyEntity(flecs::entity entity);   // and all its children
    void Clear();

    flecs::entity FindByGuid(const Guid& guid) const;     // id 0 if unknown
    flecs::entity FindByName(std::string_view name);      // first match, id 0 if none
    Guid          GetGuid(flecs::entity entity) const;
    size_t        EntityCount() const { return m_guidMap.size(); }

    // Hierarchy (children are sorted by name, then GUID, so editor lists stay stable)
    flecs::entity GetParent(flecs::entity entity) const;
    bool          SetParent(flecs::entity child, flecs::entity parent);   // parent id 0 = make root; false if it would create a cycle
    std::vector<flecs::entity> Children(flecs::entity parent);
    std::vector<flecs::entity> Roots();
    std::vector<flecs::entity> AllEntities();

    // Recomputes WorldTransform for the whole hierarchy (parents first).
    void UpdateTransforms();

private:
    void UpdateRecursive(flecs::entity entity, const Mat4& parentWorld);
    std::vector<flecs::entity> UnsortedChildren(flecs::entity parent) const;
    void SortStable(std::vector<flecs::entity>& list) const;

    flecs::world m_world;
    flecs::query<const Identity> m_all;
    flecs::query<const Identity> m_roots;
    std::unordered_map<Guid, flecs::entity_t> m_guidMap;
};

} // namespace Sage