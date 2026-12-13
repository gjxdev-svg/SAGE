#include "Scene/Scene.h"
#include "Scene/Reflection.h"
#include "Core/Log.h"
#include "Profiler.h"

#include <algorithm>

namespace Sage {

Scene::Scene()
    : m_all(m_world.query<const Identity>()),
      m_roots(m_world.query_builder<const Identity>().without(flecs::ChildOf, flecs::Wildcard).build()) {
    RegisterBuiltinComponents();
    m_world.component<Identity>();
    m_world.component<WorldTransform>();
    ComponentRegistry::Get().RegisterWithWorld(m_world);
}

Scene::~Scene() = default;

flecs::entity Scene::CreateEntity(std::string name, flecs::entity parent) {
    return CreateEntityWithGuid(Guid::Generate(), std::move(name), parent);
}

flecs::entity Scene::CreateEntityWithGuid(const Guid& guid, std::string name, flecs::entity parent) {
    if (!guid.IsValid() || m_guidMap.count(guid)) {
        SAGE_LOG_ERROR("CreateEntityWithGuid: invalid or duplicate GUID %s", guid.ToString().c_str());
        return flecs::entity{};
    }

    flecs::entity e = m_world.entity();
    e.set<Identity>(Identity{ guid });
    e.set<Name>(Name{ std::move(name) });
    e.set<Transform>(Transform{});
    e.set<WorldTransform>(WorldTransform{});
    if (parent.id() != 0) e.child_of(parent);

    m_guidMap[guid] = e.id();
    return e;
}

void Scene::DestroyEntity(flecs::entity entity) {
    if (entity.id() == 0 || !entity.is_alive()) return;

    for (flecs::entity child : UnsortedChildren(entity)) DestroyEntity(child);

    if (const Identity* identity = entity.try_get<Identity>()) m_guidMap.erase(identity->guid);
    entity.destruct();
}

void Scene::Clear() {
    for (flecs::entity root : Roots()) DestroyEntity(root);
    m_guidMap.clear();
}

flecs::entity Scene::FindByGuid(const Guid& guid) const {
    const auto it = m_guidMap.find(guid);
    if (it == m_guidMap.end()) return flecs::entity{};
    return flecs::entity(const_cast<flecs::world&>(m_world).c_ptr(), it->second);
}

flecs::entity Scene::FindByName(std::string_view name) {
    flecs::entity found{};
    m_all.each([&](flecs::entity e, const Identity&) {
        if (found.id() != 0) return;
        const Name* n = e.try_get<Name>();
        if (n && n->value == name) found = e;
    });
    return found;
}

Guid Scene::GetGuid(flecs::entity entity) const {
    const Identity* identity = entity.try_get<Identity>();
    return identity ? identity->guid : Guid{};
}

flecs::entity Scene::GetParent(flecs::entity entity) const {
    return entity.parent();
}

bool Scene::SetParent(flecs::entity child, flecs::entity parent) {
    if (child.id() == 0) return false;
    if (parent.id() == 0) {
        child.remove(flecs::ChildOf, flecs::Wildcard);
        return true;
    }
    // Refuse cycles: the new parent must not be the child or one of its descendants.
    for (flecs::entity p = parent; p.id() != 0; p = p.parent())
        if (p.id() == child.id()) return false;

    child.child_of(parent);
    return true;
}

std::vector<flecs::entity> Scene::UnsortedChildren(flecs::entity parent) const {
    std::vector<flecs::entity> out;
    parent.children([&](flecs::entity child) { out.push_back(child); });
    return out;
}

void Scene::SortStable(std::vector<flecs::entity>& list) const {
    std::sort(list.begin(), list.end(), [](flecs::entity a, flecs::entity b) {
        const Name* na = a.try_get<Name>();
        const Name* nb = b.try_get<Name>();
        const std::string sa = na ? na->value : std::string();
        const std::string sb = nb ? nb->value : std::string();
        if (sa != sb) return sa < sb;
        const Identity* ia = a.try_get<Identity>();
        const Identity* ib = b.try_get<Identity>();
        return (ia ? ia->guid : Guid{}) < (ib ? ib->guid : Guid{});
    });
}

std::vector<flecs::entity> Scene::Children(flecs::entity parent) {
    std::vector<flecs::entity> out = UnsortedChildren(parent);
    out.erase(std::remove_if(out.begin(), out.end(), [](flecs::entity e) { return !e.has<Identity>(); }), out.end());
    SortStable(out);
    return out;
}

std::vector<flecs::entity> Scene::Roots() {
    std::vector<flecs::entity> out;
    m_roots.each([&](flecs::entity e, const Identity&) { out.push_back(e); });
    SortStable(out);
    return out;
}

std::vector<flecs::entity> Scene::AllEntities() {
    std::vector<flecs::entity> out;
    m_all.each([&](flecs::entity e, const Identity&) { out.push_back(e); });
    return out;
}

void Scene::UpdateTransforms() {
    SAGE_ZONE();
    // Collect first, then write: never change components while a query / children iteration runs.
    std::vector<flecs::entity> roots;
    m_roots.each([&](flecs::entity e, const Identity&) { roots.push_back(e); });
    for (flecs::entity root : roots) UpdateRecursive(root, Mat4(1.0f));
}

void Scene::UpdateRecursive(flecs::entity entity, const Mat4& parentWorld) {
    const Transform* local = entity.try_get<Transform>();
    const Mat4 world = parentWorld * (local ? local->ToMatrix() : Mat4(1.0f));
    entity.set<WorldTransform>(WorldTransform{ world });

    for (flecs::entity child : UnsortedChildren(entity)) UpdateRecursive(child, world);
}

} // namespace Sage