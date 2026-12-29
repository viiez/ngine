module;

#include <expected>
#include <format>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

module ngine.edit;

import ngine.core;
import ngine.math;
import ngine.world;
import ngine.scene;

namespace ngine::edit {

namespace {

// Ein Knoten einer Instanz im Dokument; nested: Wurzel einer verschachtelten Instanz.
struct LinkedNode {
    EntityId entity = 0;
    u32 node = 0;
    bool nested = false;
};

// Setzt bzw. entfernt die Verknüpfung einer Instanz.
void link(SceneDocument& document, const std::vector<LinkedNode>& nodes, u64 prefab,
          const std::string& overrides) {
    world::World& world = document.world();
    for (const LinkedNode& node : nodes) {
        const u64 entity = document.entity_of(node.entity);
        if (entity == 0) {
            continue;
        }
        if (!node.nested) {
            world.entity(entity).set(scene::PrefabNode{.node = node.node});
        } else if (const auto* nested = world.entity(entity).get<scene::PrefabInstance>()) {
            world.entity(entity).set(
                scene::PrefabInstance{.prefab = nested->prefab, .nested = node.node});
        }
    }
    if (const u64 root = document.entity_of(nodes.front().entity); root != 0) {
        world.entity(root).set(scene::PrefabInstance{.prefab = prefab});
        if (!overrides.empty()) {
            world.entity(root).set(scene::PrefabOverrides{.json = overrides});
        }
    }
    document.notify(EntityChanged{.entity = nodes.front().entity});
}

void unlink(SceneDocument& document, const std::vector<LinkedNode>& nodes) {
    if (const u64 root = document.entity_of(nodes.front().entity); root != 0) {
        scene::unpack_instance(document.world(), root);
    }
    document.notify(EntityChanged{.entity = nodes.front().entity});
}

class LinkPrefab final : public Command {
public:
    LinkPrefab(std::vector<LinkedNode> nodes, u64 prefab)
        : nodes_{std::move(nodes)}, prefab_{prefab} {}

    [[nodiscard]] std::string label() const override {
        return "Create prefab";
    }
    [[nodiscard]] Result<void> apply(SceneDocument& document) override {
        if (!document.exists(nodes_.front().entity)) {
            return std::unexpected(std::string{"The entity no longer exists"});
        }
        link(document, nodes_, prefab_, {});
        return {};
    }
    void revert(SceneDocument& document) override {
        unlink(document, nodes_);
    }

private:
    std::vector<LinkedNode> nodes_;
    u64 prefab_;
};

class UnpackPrefab final : public Command {
public:
    UnpackPrefab(std::vector<LinkedNode> nodes, u64 prefab, std::string overrides)
        : nodes_{std::move(nodes)}, prefab_{prefab}, overrides_{std::move(overrides)} {}

    [[nodiscard]] std::string label() const override {
        return "Unpack prefab";
    }
    [[nodiscard]] Result<void> apply(SceneDocument& document) override {
        if (!document.exists(nodes_.front().entity)) {
            return std::unexpected(std::string{"The entity no longer exists"});
        }
        unlink(document, nodes_);
        return {};
    }
    void revert(SceneDocument& document) override {
        link(document, nodes_, prefab_, overrides_);
    }

private:
    std::vector<LinkedNode> nodes_;
    u64 prefab_;
    std::string overrides_;
};

} // namespace

Result<std::unique_ptr<Command>> link_prefab(SceneDocument& document, EntityId root, u64 prefab_id,
                                             const scene::PrefabLookup& prefabs) {
    const u64 entity = document.entity_of(root);
    if (entity == 0) {
        return std::unexpected(std::string{"No entity selected"});
    }
    if (prefab_id == 0) {
        return std::unexpected(std::string{"Prefab without an ID"});
    }
    if (scene::instance_root(document.world(), entity) != 0) {
        return std::unexpected(
            std::string{"The entity already belongs to a prefab instance; unpack it first"});
    }
    std::vector<LinkedNode> nodes;
    for (const scene::PrefabLayoutNode& node :
         scene::prefab_layout(document.world(), entity, prefabs)) {
        nodes.push_back(
            {.entity = document.id_of(node.entity), .node = node.node, .nested = node.nested});
    }
    return std::unique_ptr<Command>{new LinkPrefab{std::move(nodes), prefab_id}};
}

Result<std::unique_ptr<Command>> unpack_prefab(SceneDocument& document, EntityId root) {
    const u64 entity = document.entity_of(root);
    world::World& world = document.world();
    const auto* instance =
        entity != 0 ? world.entity(entity).get<scene::PrefabInstance>() : nullptr;
    if (instance == nullptr) {
        return std::unexpected(std::string{"The entity is not a prefab instance"});
    }
    std::vector<LinkedNode> nodes;
    for (const auto& [node, member] : scene::instance_nodes(world, entity)) {
        nodes.push_back({.entity = document.id_of(member), .node = node});
    }
    for (const auto& [node, member] : scene::nested_instances(world, entity)) {
        nodes.push_back({.entity = document.id_of(member), .node = node, .nested = true});
    }
    const auto* stored = world.entity(entity).get<scene::PrefabOverrides>();
    return std::unique_ptr<Command>{new UnpackPrefab{
        std::move(nodes), instance->prefab, stored != nullptr ? stored->json : std::string{}}};
}

Result<EntitySnapshot> prefab_snapshot(SceneDocument& document, const scene::Prefab& prefab,
                                       u64 prefab_id, math::DVec3 position, EntityId parent,
                                       const scene::PrefabLookup& prefabs) {
    // In einer leeren Welt mit denselben Typen anlegen und von dort festhalten.
    world::World scratch{document.types()};
    auto root = scene::instantiate(scratch, prefab, prefab_id, nullptr, 0, prefabs);
    if (!root) {
        return std::unexpected(std::move(root.error()));
    }
    world::Transform transform;
    if (const auto* current = root->get<world::Transform>()) {
        transform = *current;
    }
    transform.position = position;
    root->set(transform);
    SceneDocument source{scratch};
    EntitySnapshot result = snapshot(source, source.id_of(root->id()));
    // Kennungen auf freie des Dokuments umschreiben.
    std::unordered_map<EntityId, EntityId> ids;
    for (EntitySnapshot::Node& node : result.nodes) {
        const EntityId fresh = document.reserve_id();
        ids.emplace(node.id, fresh);
        node.id = fresh;
    }
    for (usize i = 0; i < result.nodes.size(); ++i) {
        EntitySnapshot::Node& node = result.nodes[i];
        node.parent = i == 0 ? parent : ids.at(node.parent);
    }
    return result;
}

} // namespace ngine::edit
