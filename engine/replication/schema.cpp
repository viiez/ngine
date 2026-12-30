module;

#include <optional>
#include <string>
#include <string_view>
#include <vector>

module ngine.replication;

import ngine.core;
import ngine.reflect;
import ngine.world;

namespace ngine::replication {

Schema::Schema(const reflect::TypeRegistry& types) {
    const reflect::TypeInfo* transform = types.find<world::Transform>();
    Fnv1a hash;
    hash.add(u64{protocol_version});
    // Null als Trenner, damit "ab"+"c" und "a"+"bc" verschieden sind.
    const auto add_name = [&hash](std::string_view name) { hash.add(name).step(0); };
    for (const reflect::TypeInfo* type : types.types()) {
        if (!type->replicated || type->retired || type->kind != reflect::Kind::Struct) {
            continue;
        }
        verify(components_.size() < 0xFFFF, "At most 65535 replicated components");
        SchemaComponent component{.type = type, .codec = Codec::Fields, .fields = {}, .parts = 0};
        add_name(type->name);
        if (type == transform) {
            component.codec = Codec::Transform;
            component.parts = 3;
            transform_ = static_cast<u16>(components_.size());
            add_name("codec:transform");
        } else {
            for (const reflect::Field& field : type->fields) {
                if (field.local) {
                    continue;
                }
                component.fields.push_back(&field);
                add_name(field.name);
                add_name(field.type->name);
            }
            component.parts = static_cast<u32>(component.fields.size());
        }
        if (component.parts == 0 || component.parts > 64) {
            log::fatal("Replication: {} has {} replicated fields (1 to 64 allowed)", type->name,
                       component.parts);
            verify(false, "Replicated component with the wrong number of fields");
        }
        components_.push_back(std::move(component));
    }
    hash_ = hash.value();
}

std::optional<u16> Schema::index_of(const reflect::TypeInfo& type) const noexcept {
    for (usize i = 0; i < components_.size(); ++i) {
        if (components_[i].type == &type) {
            return static_cast<u16>(i);
        }
    }
    return std::nullopt;
}

std::string Schema::describe() const {
    std::string text;
    for (const SchemaComponent& component : components_) {
        if (!text.empty()) {
            text += ", ";
        }
        text += component.type->name;
    }
    return text;
}

} // namespace ngine::replication
