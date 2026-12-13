#include "Scene/Prefab.h"

#include "Scene/Components.h"
#include "Scene/Reflection.h"

#include <fstream>
#include <system_error>

namespace Sage::Prefab {

namespace {

constexpr int kMaxDepth = 32;

nlohmann::json NodeToJson(Scene& scene, flecs::entity e, int depth) {
    nlohmann::json node = nlohmann::json::object();
    nlohmann::json components = nlohmann::json::object();
    for (const ComponentInfo& info : ComponentRegistry::Get().All()) {
        if (info.name == "Identity" || info.name == "WorldTransform" || !info.has(e)) continue;
        nlohmann::json j;
        if (info.toJson(e, j)) components[info.name] = std::move(j);
    }
    node["components"] = std::move(components);
    nlohmann::json children = nlohmann::json::array();
    if (depth < kMaxDepth)
        for (flecs::entity c : scene.Children(e)) children.push_back(NodeToJson(scene, c, depth + 1));
    node["children"] = std::move(children);
    return node;
}

flecs::entity NodeInstantiate(Scene& scene, const nlohmann::json& node, flecs::entity parent, int depth) {
    if (!node.is_object() || depth > kMaxDepth) return flecs::entity{};
    flecs::entity e = scene.CreateEntity("", parent);
    if (node.contains("components") && node["components"].is_object())
        for (const auto& [name, value] : node["components"].items())
            if (const ComponentInfo* info = ComponentRegistry::Get().Find(name)) info->fromJson(e, value);   // unknown components are skipped
    if (node.contains("children") && node["children"].is_array())
        for (const nlohmann::json& c : node["children"]) NodeInstantiate(scene, c, e, depth + 1);
    return e;
}

} // namespace

nlohmann::json ToJson(Scene& scene, flecs::entity root) {
    nlohmann::json j;
    j["sagePrefab"] = 1;
    j["root"] = NodeToJson(scene, root, 0);
    return j;
}

flecs::entity Instantiate(Scene& scene, const nlohmann::json& prefab, flecs::entity parent, std::optional<Vec2> at) {
    if (!prefab.is_object() || !prefab.contains("root")) return flecs::entity{};
    flecs::entity e = NodeInstantiate(scene, prefab["root"], parent, 0);
    if (e.id() != 0 && at) {
        if (const Transform* t = e.try_get<Transform>()) {
            Transform next = *t;
            next.position = Vec3(at->x, at->y, t->position.z);
            e.set<Transform>(next);
        }
    }
    return e;
}

bool Save(Scene& scene, flecs::entity root, const std::filesystem::path& file) {
    if (root.id() == 0) return false;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    if (!out) return false;
    out << ToJson(scene, root).dump(2) << '\n';
    return static_cast<bool>(out);
}

flecs::entity InstantiateFile(Scene& scene, const std::filesystem::path& file, flecs::entity parent, std::optional<Vec2> at) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return flecs::entity{};
    nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_discarded()) return flecs::entity{};
    return Instantiate(scene, j, parent, at);
}

std::filesystem::path Find(const std::filesystem::path& assetRoot, const std::string& name) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (assetRoot.empty() || name.empty()) return {};
    const std::string withExt = name.size() > 7 && name.compare(name.size() - 7, 7, ".prefab") == 0 ? name : name + ".prefab";
    const fs::path direct = assetRoot / withExt;
    if (fs::is_regular_file(direct, ec)) return direct;
    if (name.find('/') != std::string::npos) return {};
    const std::string fileName = fs::path(withExt).filename().string();
    for (fs::recursive_directory_iterator it(assetRoot, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && it->path().filename().string() == fileName) return it->path();
    return {};
}

} // namespace Sage::Prefab
