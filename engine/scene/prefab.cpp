module;

#include <new>

#include <algorithm>
#include <expected>
#include <format>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

module ngine.scene;

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.serialize;
import ngine.filesystem;

namespace ngine::scene {

namespace {

// Daten einer Komponente type an entity, nullptr ohne. Über die Besucher-Schnittstelle, damit es
// auch auf einer konstanten Welt geht.
const void* find_component(const world::World& world, u64 entity, const reflect::TypeInfo* type) {
    if (type == nullptr) {
        return nullptr;
    }
    struct Search {
        const reflect::TypeInfo* type;
        const void* found = nullptr;
    } search{.type = type};
    world.for_each_component(entity,
                             world::ComponentVisitor{
                                 .context = &search,
                                 .visit =
                                     [](void* context, const reflect::TypeInfo& info,
                                        world::ComponentId /*component*/, const void* data) {
                                         auto& s = *static_cast<Search*>(context);
                                         if (&info == s.type) {
                                             s.found = data;
                                         }
                                     },
                             });
    return search.found;
}

const PrefabInstance* instance_of(const world::World& world, u64 entity) {
    return static_cast<const PrefabInstance*>(
        find_component(world, entity, world.types().find<PrefabInstance>()));
}

const PrefabNode* node_of(const world::World& world, u64 entity) {
    return static_cast<const PrefabNode*>(
        find_component(world, entity, world.types().find<PrefabNode>()));
}

// Knoten der Instanz unterhalb von entity (Tiefensuche, Eltern vor Kindern). Eine verschachtelte
// Instanz gehört nicht dazu.
void collect_nodes(const world::World& world, u64 entity, std::vector<std::pair<u32, u64>>& out) {
    const PrefabNode* node = node_of(world, entity);
    if (node == nullptr) {
        return;
    }
    out.emplace_back(node->node, entity);
    for (const u64 child : world.children(entity)) {
        if (instance_of(world, child) == nullptr) {
            collect_nodes(world, child, out);
        }
    }
}

// Komponente als JSON-Objekt, leer wenn sie fehlt.
const json::Value* member(const json::Value& object, std::string_view key) {
    return object.object() != nullptr ? object.find(key) : nullptr;
}

// Felder von current, die von base abweichen (base nullptr: alle).
json::Value changed_fields(const json::Value& current, const json::Value* base) {
    json::Value result{json::Object{}};
    if (current.object() == nullptr) {
        return current;
    }
    for (const json::Member& field : *current.object()) {
        const json::Value* before = base != nullptr ? member(*base, field.key) : nullptr;
        if (before == nullptr || !(*before == field.value)) {
            result[field.key] = field.value;
        }
    }
    return result;
}

// Wert einer Komponente, wie ihn die Vorlage setzt: Standardwert des Typs mit den Feldern aus
// partial, wieder als JSON. So vergleichen Überschreibungen gleich geschriebene Werte, auch wenn
// die Vorlage Felder auslässt oder Zahlen anders schreibt (6 statt 6.0).
json::Value effective_value(const reflect::TypeInfo& type, const json::Value& partial) {
    void* data = ::operator new(type.size, std::align_val_t{type.alignment});
    type.construct(data);
    json::Value result =
        serialize::from_json(partial, data, type) ? serialize::to_json(data, type) : partial;
    type.destroy(data);
    ::operator delete(data, std::align_val_t{type.alignment});
    return result;
}

// Überschreibungen eines Knotens: Komponente → abweichende Felder.
json::Value node_overrides(const world::World& world, u64 entity, const Prefab::Node* node) {
    const json::Value current = components_to_json(world, entity);
    json::Value result{json::Object{}};
    for (const json::Member& component : *current.object()) {
        const json::Value* partial =
            node != nullptr ? member(node->components, component.key) : nullptr;
        const reflect::TypeInfo* type = world.types().find(component.key);
        json::Value effective;
        if (partial != nullptr && type != nullptr) {
            effective = effective_value(*type, *partial);
        }
        const json::Value* base = partial != nullptr && type != nullptr ? &effective : partial;
        json::Value fields = changed_fields(component.value, base);
        const bool whole = base == nullptr;
        if (whole || (fields.object() != nullptr && !fields.object()->empty())) {
            result[component.key] = whole ? component.value : std::move(fields);
        }
    }
    return result;
}

// Eintrag der Überschreibungen für einen Knoten (Format von prefab_overrides()).
struct NodeOverride {
    const json::Value* components = nullptr;
    const json::Value* removed_components = nullptr;
    const json::Value* overrides = nullptr;
    bool removed = false;
};

// Überschreibungen aus dem Format von prefab_overrides() als Knoten → Eintrag.
std::unordered_map<u32, NodeOverride> overrides_by_node(const json::Value* overrides) {
    std::unordered_map<u32, NodeOverride> result;
    if (overrides == nullptr || overrides->array() == nullptr) {
        return result;
    }
    for (const json::Value& entry : *overrides->array()) {
        const json::Value* node = member(entry, "node");
        const auto id = node != nullptr ? node->to_u64() : std::nullopt;
        if (!id || *id == 0 || *id > 0xFFFFFFFFu) {
            continue;
        }
        NodeOverride& target = result[static_cast<u32>(*id)];
        if (const json::Value* components = member(entry, "components");
            components != nullptr && components->object() != nullptr) {
            target.components = components;
        }
        if (const json::Value* removed = member(entry, "removed_components");
            removed != nullptr && removed->array() != nullptr) {
            target.removed_components = removed;
        }
        if (const json::Value* nested = member(entry, "overrides");
            nested != nullptr && nested->array() != nullptr) {
            target.overrides = nested;
        }
        if (const json::Value* removed = member(entry, "removed");
            removed != nullptr && removed->to_bool().value_or(false)) {
            target.removed = true;
        }
    }
    return result;
}

const NodeOverride* find_override(const std::unordered_map<u32, NodeOverride>& by_node, u32 node) {
    const auto it = by_node.find(node);
    return it != by_node.end() ? &it->second : nullptr;
}

// Entfernt die Komponenten aus removed (Array von Namen), auch unbekannte.
void remove_components(world::World& world, u64 entity, const json::Value* removed) {
    if (removed == nullptr || removed->array() == nullptr) {
        return;
    }
    for (const json::Value& name : *removed->array()) {
        if (name.string() == nullptr) {
            continue;
        }
        if (const reflect::TypeInfo* type = world.types().find(*name.string());
            type != nullptr && type->kind == reflect::Kind::Struct) {
            world.remove(entity, world.component(*type));
            continue;
        }
        const reflect::TypeInfo* unknown_type = world.types().find<UnknownComponents>();
        if (unknown_type == nullptr) {
            continue;
        }
        const world::ComponentId unknown = world.component(*unknown_type);
        auto* stored = static_cast<UnknownComponents*>(world.get_mut(entity, unknown));
        if (stored == nullptr) {
            continue;
        }
        if (auto parsed = json::parse(stored->json); parsed && parsed->object() != nullptr) {
            json::Value rest{json::Object{}};
            for (json::Member& entry : *parsed->object()) {
                if (entry.key != *name.string()) {
                    rest[entry.key] = std::move(entry.value);
                }
            }
            if (rest.object()->empty()) {
                world.remove(entity, unknown);
            } else {
                stored->json = json::write(rest);
                world.modified(entity, unknown);
            }
        }
    }
}

// Knoten, die eine Instanz nicht hat: entfernt oder unter einem entfernten Knoten.
std::vector<bool> removed_nodes(const Prefab& prefab,
                                const std::unordered_map<u32, NodeOverride>& by_node) {
    std::vector<bool> removed(prefab.nodes.size(), false);
    for (usize i = 1; i < prefab.nodes.size(); ++i) {
        const Prefab::Node& node = prefab.nodes[i];
        const NodeOverride* entry = find_override(by_node, node.id);
        removed[i] = (entry != nullptr && entry->removed) || (node.parent && removed[*node.parent]);
    }
    return removed;
}

// Höchste Tiefe verschachtelter Instanzen; schützt vor Vorlagen, die sich selbst enthalten.
constexpr u32 max_nesting = 8;

template <typename T>
void set_value(world::World& world, u64 entity, const T& value) {
    world::Entity{world, entity}.set(value);
}

// Warnt einmal pro Name; danach nur noch zur Fehlersuche (z. B. Skripte, die noch bauen).
void warn_unknown(std::string_view context, const std::string& name) {
    static std::mutex mutex;
    static std::set<std::string, std::less<>> warned;
    bool first = false;
    {
        const std::scoped_lock lock{mutex};
        first = warned.insert(name).second;
    }
    if (first) {
        log::warn("{}: component '{}' is unknown and is kept as JSON", context, name);
    } else {
        log::debug("{}: component '{}' is unknown and is kept as JSON", context, name);
    }
}

} // namespace

json::Value components_to_json(const world::World& world, u64 entity) {
    // Reihenfolge der Registrierung statt der Anmeldung in der Welt: Welten, die Komponenten in
    // anderer Reihenfolge angemeldet haben, schreiben so denselben Text.
    std::vector<std::pair<const reflect::TypeInfo*, const void*>> found;
    auto visit = [&](const reflect::TypeInfo& type, world::ComponentId /*component*/,
                     const void* data) {
        if (!type.transient) {
            found.emplace_back(&type, data);
        }
    };
    world.for_each_component(entity, world::ComponentVisitor{
                                         .context = &visit,
                                         .visit =
                                             [](void* context, const reflect::TypeInfo& type,
                                                world::ComponentId component, const void* data) {
                                                 (*static_cast<decltype(visit)*>(context))(
                                                     type, component, data);
                                             },
                                     });
    std::ranges::sort(found, {}, [](const auto& entry) { return entry.first->index; });
    json::Value components{json::Object{}};
    for (const auto& [type, data] : found) {
        components[type->name] = serialize::to_json(data, *type);
    }
    // Unbekannte Komponenten unverändert dahinter, in ihrer Reihenfolge.
    if (const auto* unknown = static_cast<const UnknownComponents*>(
            find_component(world, entity, world.types().find<UnknownComponents>()));
        unknown != nullptr && !unknown->json.empty()) {
        if (auto parsed = json::parse(unknown->json); parsed && parsed->object() != nullptr) {
            for (json::Member& member : *parsed->object()) {
                if (components.find(member.key) == nullptr) {
                    components[member.key] = std::move(member.value);
                }
            }
        }
    }
    return components;
}

usize adopt_unknown_components(world::World& world) {
    const reflect::TypeInfo* unknown_type = world.types().find<UnknownComponents>();
    if (unknown_type == nullptr) {
        return 0;
    }
    const world::ComponentId unknown = world.component(*unknown_type);
    std::vector<std::pair<u64, std::string>> stored;
    world.each<const UnknownComponents>([&](world::Entity entity, const UnknownComponents& value) {
        stored.emplace_back(entity.id(), value.json);
    });
    usize adopted = 0;
    for (auto& [entity, text] : stored) {
        auto parsed = json::parse(text);
        if (!parsed || parsed->object() == nullptr) {
            continue;
        }
        json::Value rest{json::Object{}};
        for (json::Member& member : *parsed->object()) {
            const reflect::TypeInfo* type = world.types().find(member.key);
            if (type == nullptr || type->kind != reflect::Kind::Struct || type->retired) {
                rest[member.key] = std::move(member.value);
                continue;
            }
            const world::ComponentId component = world.component(*type);
            void* data = world.ensure(entity, component);
            if (auto result = serialize::from_json(member.value, data, *type); !result) {
                log::warn("Entity {}: component '{}' no longer matches: {}", entity, member.key,
                          result.error());
            }
            world.modified(entity, component);
            ++adopted;
        }
        if (rest.object()->empty()) {
            world.remove(entity, unknown);
        } else {
            static_cast<UnknownComponents*>(world.get_mut(entity, unknown))->json =
                json::write(rest);
            world.modified(entity, unknown);
        }
    }
    return adopted;
}

Result<void> components_from_json(world::World& world, u64 entity, const json::Value& components,
                                  std::string_view context) {
    if (components.object() == nullptr) {
        return std::unexpected(std::format("{}: \"components\" is not an object", context));
    }
    json::Value unknown{json::Object{}};
    for (const json::Member& member : *components.object()) {
        const reflect::TypeInfo* type = world.types().find(member.key);
        if (type == nullptr || type->kind != reflect::Kind::Struct || type->retired) {
            warn_unknown(context, member.key);
            unknown[member.key] = member.value;
            continue;
        }
        const world::ComponentId component = world.component(*type);
        void* data = world.ensure(entity, component);
        if (auto result = serialize::from_json(member.value, data, *type); !result) {
            return std::unexpected(std::format("{}: {}", context, result.error()));
        }
        world.modified(entity, component);
    }
    if (!unknown.object()->empty()) {
        // Zu schon vorhandenen unbekannten Komponenten dazu (Überschreibungen einer Vorlage).
        const world::ComponentId component = world.component<UnknownComponents>();
        auto* stored = static_cast<UnknownComponents*>(world.ensure(entity, component));
        if (auto parsed = json::parse(stored->json); parsed && parsed->object() != nullptr) {
            for (json::Member& member : *unknown.object()) {
                (*parsed)[member.key] = std::move(member.value);
            }
            unknown = *std::move(parsed);
        }
        stored->json = json::write(unknown);
        world.modified(entity, component);
    }
    return {};
}

Result<Prefab> parse_prefab(std::string_view text) {
    auto parsed = json::parse(text);
    if (!parsed) {
        return std::unexpected(std::format("Prefab is not valid JSON (line {}, column {}): {}",
                                           parsed.error().line, parsed.error().column,
                                           parsed.error().message));
    }
    const json::Value* format = parsed->find("format");
    if (format == nullptr || format->string() == nullptr || *format->string() != prefab_format) {
        return std::unexpected(
            std::string{"Not an NGine prefab (\"format\" is missing or does not match)"});
    }
    // Version 1 kennt keine verschachtelten Instanzen, liest sich sonst gleich.
    const json::Value* version = parsed->find("version");
    const auto number = version != nullptr ? version->to_i64() : std::nullopt;
    if (!number || *number < 1 || *number > prefab_version) {
        return std::unexpected(
            std::format("Prefab version is not supported (expected 1 to {})", prefab_version));
    }
    const json::Value* entities = parsed->find("entities");
    if (entities == nullptr || entities->array() == nullptr || entities->array()->empty()) {
        return std::unexpected(std::string{"Prefab without entities"});
    }
    Prefab prefab;
    std::unordered_map<u64, usize> index;
    for (const json::Value& object : *entities->array()) {
        const json::Value* id_value = object.find("id");
        const auto id = id_value != nullptr ? id_value->to_u64() : std::nullopt;
        if (!id || *id == 0 || *id > 0xFFFFFFFFu || index.contains(*id)) {
            return std::unexpected(
                std::string{"Prefab: entity without a valid \"id\" or with a duplicate one"});
        }
        Prefab::Node node{.id = static_cast<u32>(*id)};
        if (const json::Value* parent = object.find("parent")) {
            const auto parent_id = parent->to_u64();
            const auto it = parent_id ? index.find(*parent_id) : index.end();
            if (it == index.end()) {
                return std::unexpected(std::format(
                    "Prefab, entity {}: parent is missing or comes after the child", *id));
            }
            if (prefab.nodes[it->second].prefab != 0) {
                return std::unexpected(
                    std::format("Prefab, entity {}: parent is a nested instance", *id));
            }
            node.parent = it->second;
        } else if (!prefab.nodes.empty()) {
            return std::unexpected(std::string{"Prefab has more than one root"});
        }
        if (prefab.nodes.empty() && node.parent) {
            return std::unexpected(std::string{"The first entity of a prefab must be the root"});
        }
        if (const json::Value* components = object.find("components")) {
            if (components->object() == nullptr) {
                return std::unexpected(
                    std::format("Prefab, entity {}: \"components\" is not an object", *id));
            }
            node.components = *components;
        }
        if (const json::Value* nested = object.find("prefab")) {
            const auto nested_id = nested->to_u64();
            if (!nested_id || *nested_id == 0 || prefab.nodes.empty()) {
                return std::unexpected(std::format(
                    "Prefab, entity {}: \"prefab\" is not an ID or is at the root", *id));
            }
            node.prefab = *nested_id;
            if (const json::Value* overrides = object.find("overrides")) {
                if (overrides->array() == nullptr) {
                    return std::unexpected(
                        std::format("Prefab, entity {}: \"overrides\" is not an array", *id));
                }
                node.overrides = *overrides;
            }
        }
        index.emplace(*id, prefab.nodes.size());
        prefab.nodes.push_back(std::move(node));
    }
    return prefab;
}

Result<Prefab> load_prefab_file(std::string_view path) {
    auto text = filesystem::read_text(path);
    if (!text) {
        return std::unexpected(std::move(text.error()));
    }
    auto prefab = parse_prefab(*text);
    if (!prefab) {
        return std::unexpected(std::format("{}: {}", path, prefab.error()));
    }
    return prefab;
}

std::string write_prefab(const Prefab& prefab) {
    json::Array entities;
    for (const Prefab::Node& node : prefab.nodes) {
        json::Value object;
        object["id"] = node.id;
        if (node.parent) {
            object["parent"] = prefab.nodes[*node.parent].id;
        }
        if (node.prefab != 0) {
            object["prefab"] = node.prefab;
            if (node.overrides.array() != nullptr && !node.overrides.array()->empty()) {
                object["overrides"] = node.overrides;
            }
        } else {
            object["components"] = node.components;
        }
        entities.push_back(std::move(object));
    }
    json::Value root;
    root["format"] = prefab_format;
    root["version"] = prefab_version;
    root["entities"] = json::Value{std::move(entities)};
    return json::write(root);
}

std::vector<PrefabLayoutNode> prefab_layout(const world::World& world, u64 root,
                                            const PrefabLookup& prefabs) {
    // Ist root eine Instanz, behalten ihre Knoten die IDs: Überschreibungen in Szenen beziehen
    // sich darauf. Neue Entities zählen danach weiter.
    std::unordered_map<u64, u32> kept;
    u32 next = 1;
    if (instance_of(world, root) != nullptr) {
        for (const auto& [node, entity] : instance_nodes(world, root)) {
            kept.emplace(entity, node);
            next = std::max(next, node + 1);
        }
        for (const auto& [node, entity] : nested_instances(world, root)) {
            kept.emplace(entity, node);
            next = std::max(next, node + 1);
        }
    }
    std::vector<PrefabLayoutNode> layout;
    const auto visit = [&](auto& self, u64 entity, std::optional<usize> parent) -> void {
        const PrefabInstance* instance = entity != root ? instance_of(world, entity) : nullptr;
        const bool nested = instance != nullptr && prefabs && prefabs(instance->prefab) != nullptr;
        const auto it = kept.find(entity);
        const u32 id = it != kept.end() ? it->second : next++;
        const usize index = layout.size();
        layout.push_back({.entity = entity, .node = id, .parent = parent, .nested = nested});
        if (nested) {
            // Verschachtelte Knoten haben keine Kinder in der Vorlage; Fremdes darunter fehlt.
            for (const auto& [node, member] : instance_nodes(world, entity)) {
                for (const u64 child : world.children(member)) {
                    if (node_of(world, child) == nullptr) {
                        log::warn("Prefab: entity {} below the nested instance {} does not go into "
                                  "the prefab",
                                  child, entity);
                    }
                }
            }
            return;
        }
        for (const u64 child : world.children(entity)) {
            self(self, child, index);
        }
    };
    visit(visit, root, std::nullopt);
    return layout;
}

Prefab make_prefab(const world::World& world, u64 root, const PrefabLookup& prefabs) {
    Prefab prefab;
    for (const PrefabLayoutNode& entry : prefab_layout(world, root, prefabs)) {
        Prefab::Node node{.id = entry.node, .parent = entry.parent};
        if (entry.nested) {
            const PrefabInstance* instance = instance_of(world, entry.entity);
            node.prefab = instance->prefab;
            node.overrides =
                prefab_overrides(world, entry.entity, *prefabs(instance->prefab), prefabs);
        } else {
            node.components = components_to_json(world, entry.entity);
        }
        prefab.nodes.push_back(std::move(node));
    }
    // Die Wurzel in den Ursprung: Wo eine Instanz steht, sagt ihre Überschreibung.
    if (json::Value* transform = prefab.nodes.front().components.object() != nullptr
                                     ? &prefab.nodes.front().components["Transform"]
                                     : nullptr;
        transform != nullptr && transform->object() != nullptr) {
        (*transform)["position"] = serialize::to_json(math::DVec3{0.0, 0.0, 0.0}, world.types());
    }
    return prefab;
}

u64 instance_root(const world::World& world, u64 entity) {
    while (entity != 0 && world.alive(entity)) {
        if (instance_of(world, entity) != nullptr) {
            return entity;
        }
        if (node_of(world, entity) == nullptr) {
            return 0;
        }
        entity = world.parent(entity);
    }
    return 0;
}

std::vector<std::pair<u32, u64>> instance_nodes(const world::World& world, u64 root) {
    std::vector<std::pair<u32, u64>> nodes;
    if (instance_of(world, root) == nullptr) {
        return nodes;
    }
    const PrefabNode* node = node_of(world, root);
    nodes.emplace_back(node != nullptr ? node->node : 0, root);
    for (const u64 child : world.children(root)) {
        if (instance_of(world, child) == nullptr) {
            collect_nodes(world, child, nodes);
        }
    }
    return nodes;
}

std::vector<std::pair<u32, u64>> nested_instances(const world::World& world, u64 root) {
    std::vector<std::pair<u32, u64>> nested;
    for (const auto& [node, entity] : instance_nodes(world, root)) {
        for (const u64 child : world.children(entity)) {
            if (const PrefabInstance* instance = instance_of(world, child);
                instance != nullptr && instance->nested != 0) {
                nested.emplace_back(instance->nested, child);
            }
        }
    }
    return nested;
}

json::Value prefab_overrides(const world::World& world, u64 root, const Prefab& prefab,
                             const PrefabLookup& prefabs) {
    std::unordered_map<u32, u64> present;
    for (const auto& [node, entity] : instance_nodes(world, root)) {
        present.emplace(node, entity);
    }
    std::unordered_map<u32, u64> nested;
    for (const auto& [node, entity] : nested_instances(world, root)) {
        nested.emplace(node, entity);
    }
    // Die Wurzel ist immer da, auch wenn sich ihre ID in der Vorlage geändert hat.
    if (!prefab.nodes.empty()) {
        present[prefab.nodes.front().id] = root;
    }
    std::vector<bool> exists(prefab.nodes.size(), false);
    json::Array result;
    for (usize i = 0; i < prefab.nodes.size(); ++i) {
        const Prefab::Node& node = prefab.nodes[i];
        json::Value entry;
        entry["node"] = node.id;
        const auto& map = node.prefab != 0 ? nested : present;
        const auto it = map.find(node.id);
        if (it == map.end()) {
            // Nur den obersten entfernten Knoten nennen; was darunter hing, fehlt mit ihm.
            if (node.parent && exists[*node.parent]) {
                entry["removed"] = true;
                result.push_back(std::move(entry));
            }
            continue;
        }
        exists[i] = true;
        if (node.prefab != 0) {
            json::Value current{json::Array{}};
            if (const Prefab* template_ = prefabs ? prefabs(node.prefab) : nullptr) {
                current = prefab_overrides(world, it->second, *template_, prefabs);
            } else if (const auto* stored = static_cast<const PrefabOverrides*>(find_component(
                           world, it->second, world.types().find<PrefabOverrides>()));
                       stored != nullptr && !stored->json.empty()) {
                if (auto parsed = json::parse(stored->json); parsed && parsed->array() != nullptr) {
                    current = *std::move(parsed);
                }
            } else {
                continue; // Ohne Vorlage und ohne gespeicherten Stand nichts zu vergleichen.
            }
            if (!(current == node.overrides)) {
                entry["overrides"] = std::move(current);
                result.push_back(std::move(entry));
            }
            continue;
        }
        json::Value components = node_overrides(world, it->second, &node);
        json::Array removed;
        if (node.components.object() != nullptr) {
            const json::Value current = components_to_json(world, it->second);
            for (const json::Member& component : *node.components.object()) {
                if (current.find(component.key) == nullptr) {
                    removed.emplace_back(component.key);
                }
            }
        }
        if (components.object()->empty() && removed.empty()) {
            continue;
        }
        if (!components.object()->empty()) {
            entry["components"] = std::move(components);
        }
        if (!removed.empty()) {
            entry["removed_components"] = json::Value{std::move(removed)};
        }
        result.push_back(std::move(entry));
    }
    return json::Value{std::move(result)};
}

namespace {

// Legt die verschachtelte Instanz eines Knotens unter parent an; ohne Vorlage (oder zu tief) nur
// ihre Wurzel mit den Überschreibungen als Text.
Result<u64> create_nested(world::World& world, const Prefab::Node& node,
                          const json::Value* overrides, u64 parent, const PrefabLookup& prefabs,
                          u32 depth) {
    const Prefab* nested = prefabs ? prefabs(node.prefab) : nullptr;
    if (nested != nullptr && depth < max_nesting) {
        auto instance =
            instantiate_at(world, *nested, node.prefab, overrides, parent, 0, prefabs, depth + 1);
        if (!instance) {
            return std::unexpected(std::move(instance.error()));
        }
        set_value(world, instance->id(), PrefabInstance{.prefab = node.prefab, .nested = node.id});
        return instance->id();
    }
    if (nested != nullptr) {
        log::error("Prefab {}: nested too deeply (does it contain itself?)", node.prefab);
    } else if (prefabs) {
        log::error("Nested prefab {} does not exist", node.prefab);
    }
    const u64 entity = world.create().id();
    if (parent != 0) {
        world.set_parent(entity, parent);
    }
    set_value(world, entity, PrefabInstance{.prefab = node.prefab, .nested = node.id});
    set_value(world, entity, PrefabNode{.node = 1});
    if (overrides != nullptr) {
        set_value(world, entity, PrefabOverrides{.json = json::write(*overrides)});
    }
    return entity;
}

} // namespace

Result<world::Entity> instantiate(world::World& world, const Prefab& prefab, u64 prefab_id,
                                  const json::Value* overrides, u64 parent,
                                  const PrefabLookup& prefabs) {
    return instantiate_at(world, prefab, prefab_id, overrides, parent, 0, prefabs);
}

Result<world::Entity> instantiate_at(world::World& world, const Prefab& prefab, u64 prefab_id,
                                     const json::Value* overrides, u64 parent, u64 root,
                                     const PrefabLookup& prefabs, u32 depth) {
    if (prefab.nodes.empty()) {
        if (root != 0) {
            world.destroy(root);
        }
        return std::unexpected(std::string{"Prefab without entities"});
    }
    const auto by_node = overrides_by_node(overrides);
    const std::vector<bool> removed = removed_nodes(prefab, by_node);
    std::vector<u64> created(prefab.nodes.size(), 0);
    std::vector<u64> order;
    const auto fail = [&](std::string message) -> Result<world::Entity> {
        for (auto it = order.rbegin(); it != order.rend(); ++it) {
            if (world.alive(*it)) {
                world.destroy(*it);
            }
        }
        return std::unexpected(std::move(message));
    };
    for (usize i = 0; i < prefab.nodes.size(); ++i) {
        if (removed[i]) {
            continue;
        }
        const Prefab::Node& node = prefab.nodes[i];
        const u64 node_parent = node.parent ? created[*node.parent] : parent;
        const NodeOverride* entry = find_override(by_node, node.id);
        if (node.prefab != 0) {
            const json::Value* nested = entry != nullptr && entry->overrides != nullptr
                                            ? entry->overrides
                                            : &node.overrides;
            auto made = create_nested(world, node, nested, node_parent, prefabs, depth);
            if (!made) {
                return fail(
                    std::format("Prefab {}, node {}: {}", prefab_id, node.id, made.error()));
            }
            created[i] = *made;
            order.push_back(*made);
            continue;
        }
        const u64 entity = order.empty() && root != 0 ? root : world.create().id();
        created[i] = entity;
        order.push_back(entity);
        if (node_parent != 0) {
            world.set_parent(entity, node_parent);
        }
        const std::string context = std::format("Prefab {}, node {}", prefab_id, node.id);
        if (auto result = components_from_json(world, entity, node.components, context); !result) {
            return fail(result.error());
        }
        if (entry != nullptr) {
            if (entry->components != nullptr) {
                if (auto result = components_from_json(world, entity, *entry->components, context);
                    !result) {
                    return fail(result.error());
                }
            }
            remove_components(world, entity, entry->removed_components);
        }
        set_value(world, entity, PrefabNode{.node = node.id});
    }
    set_value(world, created.front(), PrefabInstance{.prefab = prefab_id});
    return world::Entity{world, created.front()};
}

usize update_instances(world::World& world, u64 prefab_id, const Prefab& before,
                       const Prefab& after, const PrefabLookup& prefabs) {
    if (after.nodes.empty()) {
        return 0;
    }
    std::vector<u64> roots;
    for (const u64 entity : world.entity_ids()) {
        if (const PrefabInstance* instance = instance_of(world, entity);
            instance != nullptr && instance->prefab == prefab_id) {
            roots.push_back(entity);
        }
    }
    for (const u64 root : roots) {
        // Erst die Abweichungen vom alten Stand festhalten, dann auf den neuen Stand bringen.
        const json::Value overrides = prefab_overrides(world, root, before, prefabs);
        const auto by_node = overrides_by_node(&overrides);
        const std::vector<bool> removed = removed_nodes(after, by_node);
        const u32 nested_in = instance_of(world, root)->nested;
        std::unordered_map<u32, u64> entities;
        std::vector<u64> old_entities;
        for (const auto& [node, entity] : instance_nodes(world, root)) {
            if (entity != root) {
                entities.emplace(node, entity);
            }
            old_entities.push_back(entity);
        }
        std::unordered_map<u32, u64> nested;
        for (const auto& [node, entity] : nested_instances(world, root)) {
            nested.emplace(node, entity);
            old_entities.push_back(entity);
        }
        // Die Wurzel bleibt dieselbe Entity, auch wenn sich ihre ID in der Vorlage ändert.
        entities[after.nodes.front().id] = root;
        std::vector<u64> current(after.nodes.size(), 0);
        for (usize i = 0; i < after.nodes.size(); ++i) {
            if (removed[i]) {
                continue;
            }
            const Prefab::Node& node = after.nodes[i];
            const u64 parent = node.parent ? current[*node.parent] : world.parent(root);
            const NodeOverride* override = find_override(by_node, node.id);
            if (node.prefab != 0) {
                const bool own = override != nullptr && override->overrides != nullptr;
                const Prefab::Node* old = before.find(node.id);
                const auto it = nested.find(node.id);
                const bool unchanged = it != nested.end() && world.alive(it->second) &&
                                       old != nullptr && old->prefab == node.prefab &&
                                       (own || old->overrides == node.overrides);
                if (unchanged) {
                    current[i] = it->second;
                    if (world.parent(it->second) != parent) {
                        world.set_parent(it->second, parent);
                    }
                    continue;
                }
                auto made = create_nested(world, node, own ? override->overrides : &node.overrides,
                                          parent, prefabs, 1);
                if (made) {
                    current[i] = *made;
                } else {
                    log::error("Prefab {}, node {}: {}", prefab_id, node.id, made.error());
                }
                continue;
            }
            u64 entity = 0;
            if (const auto it = entities.find(node.id);
                it != entities.end() && world.alive(it->second)) {
                entity = it->second;
                entities.erase(it);
                if (i != 0 && world.parent(entity) != parent) {
                    world.set_parent(entity, parent);
                }
            } else {
                entity = world.create().id();
                if (parent != 0) {
                    world.set_parent(entity, parent);
                }
                set_value(world, entity, PrefabNode{.node = node.id});
            }
            current[i] = entity;
            const std::string context = std::format("Prefab {}, node {}", prefab_id, node.id);
            const json::Value* own = override != nullptr ? override->components
                                                         : static_cast<const json::Value*>(nullptr);
            // Komponenten, die die alte Vorlage hatte und die neue nicht mehr, fallen weg, wenn
            // die Instanz sie nicht überschreibt.
            if (const Prefab::Node* old = before.find(node.id);
                old != nullptr && old->components.object() != nullptr) {
                for (const json::Member& component : *old->components.object()) {
                    const bool kept = member(node.components, component.key) != nullptr ||
                                      (own != nullptr && member(*own, component.key) != nullptr);
                    const reflect::TypeInfo* type = world.types().find(component.key);
                    if (!kept && type != nullptr) {
                        world.remove(entity, world.component(*type));
                    }
                }
            }
            if (auto result = components_from_json(world, entity, node.components, context);
                !result) {
                log::error("{}", result.error());
            }
            if (own != nullptr) {
                if (auto result = components_from_json(world, entity, *own, context); !result) {
                    log::error("{}", result.error());
                }
            }
            if (override != nullptr) {
                remove_components(world, entity, override->removed_components);
            }
            if (node_of(world, entity)->node != node.id) {
                set_value(world, entity, PrefabNode{.node = node.id});
            }
        }
        // Eine verschachtelte Wurzel bleibt es auch nach dem Nachziehen.
        if (nested_in != 0) {
            set_value(world, root, PrefabInstance{.prefab = prefab_id, .nested = nested_in});
        }
        // Knoten, die die Vorlage nicht mehr hat oder die neu entstanden sind (mit allem, was
        // darunter hängt).
        for (const u64 entity : old_entities) {
            if (std::ranges::find(current, entity) == current.end() && world.alive(entity)) {
                world.destroy(entity);
            }
        }
    }
    return roots.size();
}

void unpack_instance(world::World& world, u64 root) {
    const auto nodes = instance_nodes(world, root);
    const auto nested = nested_instances(world, root);
    const world::ComponentId node_component = world.component<PrefabNode>();
    for (const auto& [node, entity] : nodes) {
        world.remove(entity, node_component);
    }
    // Verschachtelte Instanzen stehen danach für sich.
    for (const auto& [node, entity] : nested) {
        const PrefabInstance instance = *instance_of(world, entity);
        set_value(world, entity, PrefabInstance{.prefab = instance.prefab, .nested = 0});
    }
    world.remove(root, world.component<PrefabInstance>());
    world.remove(root, world.component<PrefabOverrides>());
}

void register_types(reflect::TypeRegistry& types) {
    world::register_terrain_types(types);
    if (types.find<PrefabInstance>() == nullptr) {
        types.add<PrefabInstance>("PrefabInstance")
            .transient()
            .field("prefab", &PrefabInstance::prefab)
            .hint(reflect::Hint::Asset)
            .field("nested", &PrefabInstance::nested);
    }
    if (types.find<PrefabNode>() == nullptr) {
        types.add<PrefabNode>("PrefabNode").transient().field("node", &PrefabNode::node);
    }
    if (types.find<PrefabOverrides>() == nullptr) {
        types.add<PrefabOverrides>("PrefabOverrides")
            .transient()
            .field("json", &PrefabOverrides::json);
    }
    if (types.find<UnknownComponents>() == nullptr) {
        types.add<UnknownComponents>("UnknownComponents")
            .transient()
            .field("json", &UnknownComponents::json);
    }
}

} // namespace ngine::scene
