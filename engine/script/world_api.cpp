module;

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

module ngine.script;

import ngine.core;
import ngine.reflect;
import ngine.world;
import :world_api;

namespace ngine::script {

namespace {

// Eine Abfrage aus C#, zwischengespeichert nach ihren Typen.
struct CachedQuery {
    world::detail::QueryBase query;
    std::vector<world::detail::Chunk> chunks;
    std::vector<NativeChunk> native;
};

struct Context {
    world::World* world = nullptr;
    std::optional<world::Commands> commands;
    // Komponente pro Index in der Registry; 0 heißt noch nicht nachgeschlagen.
    std::vector<world::ComponentId> components;
    std::map<std::vector<i32>, std::unique_ptr<CachedQuery>> queries;
    // Skripte eines Clients (R5.5): Schreiben in replizierte Komponenten warnt einmal pro Typ.
    bool client = false;
    std::set<u32> warned;
};

u32 active_domain = 0;
// Während store_fields() und dem Entladen schreiben die Skripte ihre eigenen Komponenten; das
// zählt nicht als Schreiben eines Client-Skripts.
bool storing_fields = false;

// Zustand pro Skript-Welt; Knoten einer std::map bewegen sich nicht, Verweise bleiben gültig.
std::map<u32, Context>& contexts() {
    static std::map<u32, Context> instances;
    return instances;
}

Context& context() {
    return contexts()[active_domain];
}

std::string_view text(const u8* data, i32 length) {
    return {reinterpret_cast<const char*>(data), static_cast<usize>(length < 0 ? 0 : length)};
}

const reflect::TypeInfo* type_at(i32 index) {
    const Context& c = context();
    if (c.world == nullptr || index < 0) {
        return nullptr;
    }
    const auto types = c.world->types().types();
    return static_cast<usize>(index) < types.size() ? types[static_cast<usize>(index)] : nullptr;
}

world::ComponentId component_at(i32 index) {
    Context& c = context();
    const reflect::TypeInfo* type = type_at(index);
    if (type == nullptr || type->kind != reflect::Kind::Struct) {
        return 0;
    }
    if (c.components.size() <= static_cast<usize>(index)) {
        c.components.resize(static_cast<usize>(index) + 1, 0);
    }
    world::ComponentId& id = c.components[static_cast<usize>(index)];
    if (id == 0) {
        id = c.world->component(*type);
    }
    return id;
}

// Lebt die Entity, und ist sie keine vorläufige aus dem Befehlspuffer?
bool live(u64 entity) {
    const Context& c = context();
    return c.world != nullptr && entity != 0 && !world::Commands::is_pending(entity) &&
           c.world->alive(entity);
}

// Ob die Entity Ziel eines Befehls sein kann (lebt oder ist im Puffer angelegt).
bool addressable(u64 entity) {
    const Context& c = context();
    return c.world != nullptr && entity != 0 &&
           (world::Commands::is_pending(entity) || c.world->alive(entity));
}

// Kopiert die Felder, die C# sieht (alles außer Texten), von source nach target.
void copy_visible(const reflect::TypeInfo& type, std::byte* target, const std::byte* source) {
    if (type.trivial) {
        std::memcpy(target, source, type.size);
        return;
    }
    for (const reflect::Field& field : type.fields) {
        if (!csharp_visible(field)) {
            continue;
        }
        copy_visible(*field.type, target + field.offset, source + field.offset);
    }
}

// --- Funktionen für C# ---------------------------------------------------------------------

i32 api_type_index(const u8* name, i32 length) {
    const Context& c = context();
    if (c.world == nullptr) {
        return -1;
    }
    const reflect::TypeInfo* type = c.world->types().find(text(name, length));
    return type != nullptr ? static_cast<i32>(type->index) : -1;
}

// Ein Client-Skript schreibt eine replizierte Komponente: Der Server bestimmt sie, der nächste
// geänderte Stand überschreibt den Wert (R5.5). Einmal pro Typ ins Log.
void check_client_write(i32 type) {
    Context& c = context();
    if (!c.client || storing_fields) {
        return;
    }
    const reflect::TypeInfo* info = type_at(type);
    if (info == nullptr || !info->replicated || !c.warned.insert(info->index).second) {
        return;
    }
    log::warn("Client script writes {} (replicated): the server owns the value, its next state "
              "overwrites it",
              info->name);
}

void* api_get(u64 entity, i32 type, i32 write) {
    if (!live(entity)) {
        return nullptr;
    }
    const world::ComponentId component = component_at(type);
    if (component == 0 || !context().world->has(entity, component)) {
        return nullptr;
    }
    world::World& w = *context().world;
    if (write == 0) {
        return const_cast<void*>(w.get(entity, component));
    }
    check_client_write(type);
    void* data = w.get_mut(entity, component);
    w.modified(entity, component);
    return data;
}

i32 api_has(u64 entity, i32 type) {
    if (!live(entity)) {
        return 0;
    }
    const world::ComponentId component = component_at(type);
    return component != 0 && context().world->has(entity, component) ? 1 : 0;
}

i32 api_set(u64 entity, i32 type, const void* value) {
    Context& c = context();
    const reflect::TypeInfo* info = type_at(type);
    const world::ComponentId component = component_at(type);
    if (info == nullptr || component == 0 || value == nullptr || !addressable(entity)) {
        return -1;
    }
    const auto* source = static_cast<const std::byte*>(value);
    if (live(entity) && c.world->has(entity, component)) {
        check_client_write(type);
        copy_visible(*info, static_cast<std::byte*>(c.world->get_mut(entity, component)), source);
        c.world->modified(entity, component);
        return 0;
    }
    // Neu an der Entity: über den Befehlspuffer, damit Referenzen aus Get gültig bleiben.
    if (info->trivial) {
        c.commands->set(c.world->entity(entity), *info, value);
        return 0;
    }
    // Typen mit Texten: Standardwert, darauf die Felder aus C#.
    auto storage = std::make_unique<std::byte[]>(info->size + info->alignment);
    void* raw = storage.get();
    usize space = info->size + info->alignment;
    void* aligned = std::align(info->alignment, info->size, raw, space);
    info->construct(aligned);
    copy_visible(*info, static_cast<std::byte*>(aligned), source);
    c.commands->set(c.world->entity(entity), *info, aligned);
    info->destroy(aligned);
    return 0;
}

i32 api_remove(u64 entity, i32 type) {
    Context& c = context();
    const reflect::TypeInfo* info = type_at(type);
    if (info == nullptr || component_at(type) == 0 || !addressable(entity)) {
        return -1;
    }
    c.commands->remove(c.world->entity(entity), *info);
    return 0;
}

u64 api_create(const u8* name, i32 length) {
    Context& c = context();
    if (c.world == nullptr) {
        return 0;
    }
    return length > 0 ? c.commands->create(text(name, length)).id() : c.commands->create().id();
}

i32 api_destroy(u64 entity) {
    Context& c = context();
    if (!addressable(entity)) {
        return -1;
    }
    c.commands->destroy(c.world->entity(entity));
    return 0;
}

i32 api_alive(u64 entity) {
    return live(entity) ? 1 : 0;
}

u64 api_parent(u64 entity) {
    return live(entity) ? context().world->parent(entity) : 0;
}

i32 api_set_parent(u64 child, u64 parent) {
    Context& c = context();
    if (!addressable(child) || (parent != 0 && !addressable(parent))) {
        return -1;
    }
    c.commands->set_parent(c.world->entity(child),
                           parent != 0 ? c.world->entity(parent) : world::Entity{});
    return 0;
}

i32 api_children(u64 entity, u64* out, i32 capacity) {
    if (!live(entity)) {
        return 0;
    }
    const std::vector<u64> children = context().world->children(entity);
    const usize count = std::min(children.size(), static_cast<usize>(capacity < 0 ? 0 : capacity));
    if (out != nullptr && count > 0) {
        std::memcpy(out, children.data(), count * sizeof(u64));
    }
    return static_cast<i32>(children.size());
}

i32 api_name(u64 entity, const u8** out) {
    if (!live(entity)) {
        return -1;
    }
    const auto* name = context().world->entity(entity).get<world::Name>();
    if (name == nullptr) {
        return -1;
    }
    *out = reinterpret_cast<const u8*>(name->value.data());
    return static_cast<i32>(name->value.size());
}

i32 api_set_name(u64 entity, const u8* name, i32 length) {
    Context& c = context();
    if (!addressable(entity)) {
        return -1;
    }
    c.commands->set(c.world->entity(entity), world::Name{std::string{text(name, length)}});
    return 0;
}

u64 api_find(const u8* name, i32 length) {
    Context& c = context();
    if (c.world == nullptr) {
        return 0;
    }
    const std::string_view wanted = text(name, length);
    u64 found = 0;
    c.world->each<const world::Name>([&](world::Entity entity, const world::Name& n) {
        if (n.value == wanted && (found == 0 || entity.id() < found)) {
            found = entity.id();
        }
    });
    return found;
}

i32 api_query(const i32* types, i32 count, const NativeChunk** out) {
    Context& c = context();
    if (c.world == nullptr || count <= 0 || static_cast<usize>(count) > world::max_query_terms) {
        return -1;
    }
    std::vector<i32> key(types, types + count);
    auto& cached = c.queries[key];
    if (!cached) {
        std::vector<world::detail::Term> terms;
        for (const i32 type : key) {
            const world::ComponentId component = component_at(type);
            if (component == 0) {
                c.queries.erase(key);
                return -1;
            }
            terms.push_back({.component = component, .size = type_at(type)->size});
        }
        cached = std::make_unique<CachedQuery>(
            CachedQuery{.query = world::detail::QueryBase{*c.world, terms}});
    }
    cached->chunks.clear();
    cached->query.collect(cached->chunks);
    cached->native.resize(cached->chunks.size());
    for (usize i = 0; i < cached->chunks.size(); ++i) {
        const world::detail::Chunk& chunk = cached->chunks[i];
        NativeChunk& native = cached->native[i];
        native = {.count = chunk.count, .entities = chunk.entities};
        for (usize term = 0; term < world::max_query_terms; ++term) {
            native.columns[term] = chunk.columns[term];
        }
    }
    *out = cached->native.data();
    return static_cast<i32>(cached->native.size());
}

} // namespace

WorldApi make_world_api() {
    return WorldApi{
        .type_index = api_type_index,
        .get = api_get,
        .has = api_has,
        .set = api_set,
        .remove = api_remove,
        .create = api_create,
        .destroy = api_destroy,
        .alive = api_alive,
        .parent = api_parent,
        .set_parent = api_set_parent,
        .children = api_children,
        .name = api_name,
        .set_name = api_set_name,
        .find = api_find,
        .query = api_query,
    };
}

void bind_script_world(world::World* world) {
    Context& c = context();
    if (c.commands && !c.commands->empty()) {
        log::warn("Scripts: {} commands discarded because the world is changing",
                  c.commands->size());
    }
    c.queries.clear();
    c.components.clear();
    c.commands.reset();
    c.world = world;
    if (world != nullptr) {
        c.commands.emplace(*world);
    }
}

world::World* script_world() noexcept {
    return context().world;
}

void apply_script_commands() {
    Context& c = context();
    if (c.commands) {
        c.commands->apply();
    }
}

u32 script_domain() noexcept {
    return active_domain;
}

void set_script_domain(u32 domain) noexcept {
    active_domain = domain;
}

void set_script_client(bool client) noexcept {
    context().client = client;
}

void set_script_storing(bool storing) noexcept {
    storing_fields = storing;
}

usize script_write_warnings() noexcept {
    return context().warned.size();
}

void drop_world_domain(u32 domain) {
    if (domain != 0) {
        contexts().erase(domain);
    }
}

} // namespace ngine::script
