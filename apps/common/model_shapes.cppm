module;

#include <map>
#include <optional>
#include <utility>

// Formen aus Modellen für die Physik-Welt (R4.2), für jede Spielwelt; ohne GPU.
export module app.model_shapes;

import ngine.core;
import ngine.asset;
import ngine.physics;

namespace app {

using namespace ngine;

// Dreiecke der Meshes von Modellen für ConvexHull und Mesh: erzeugte Modelle direkt, Modelle aus
// dem Asset-Ordner gekocht aus dem Cache oder aus der glTF-Quelle. Gelesen wird beim ersten Bedarf
// im Hauptthread und danach gemerkt; die Physik baut daraus ihre Formen einmal pro Skalierung.
export class ModelShapes {
public:
    ModelShapes() = default;
    // database und cache dürfen fehlen und müssen sonst die Formen überleben.
    ModelShapes(const asset::AssetDatabase* database, const asset::AssetCache* cache)
        : database_{database}, cache_{cache} {}

    // Erzeugtes Modell (z. B. der Spielplatz) unter seiner Kennung.
    void add(asset::AssetId id, asset::Model model) {
        models_[id] = std::move(model);
        meshes_.clear();
    }

    // Quelle für physics::PhysicsWorld::set_shape_source(); diese Formen müssen sie überleben.
    [[nodiscard]] physics::ShapeSource source() {
        return [this](u64 model, u32 mesh) { return find(model, mesh); };
    }

    [[nodiscard]] const physics::TriangleMesh* find_mesh(u64 model, u32 mesh) {
        const auto key = std::pair{model, mesh};
        if (const auto found = meshes_.find(key); found != meshes_.end()) {
            return found->second ? &*found->second : nullptr;
        }
        const asset::Model* source = load(model);
        std::optional<physics::TriangleMesh> result;
        if (source != nullptr && mesh < source->meshes.size()) {
            physics::TriangleMesh triangles;
            for (const asset::Primitive& primitive : source->meshes[mesh].primitives) {
                const auto base = static_cast<u32>(triangles.positions.size());
                for (const asset::Vertex& vertex : primitive.vertices) {
                    triangles.positions.push_back(vertex.position);
                }
                for (const u32 index : primitive.indices) {
                    triangles.indices.push_back(base + index);
                }
            }
            result = std::move(triangles);
        }
        const auto& stored = meshes_.emplace(key, std::move(result)).first->second;
        return stored ? &*stored : nullptr;
    }

private:
    std::optional<physics::TriangleMesh> find(u64 model, u32 mesh) {
        const physics::TriangleMesh* triangles = find_mesh(model, mesh);
        if (triangles == nullptr) {
            return std::nullopt;
        }
        return *triangles;
    }

    const asset::Model* load(asset::AssetId id) {
        if (const auto found = models_.find(id); found != models_.end()) {
            return &found->second;
        }
        if (failed_.contains(id) || database_ == nullptr) {
            return nullptr;
        }
        const asset::AssetInfo* info = database_->find(id);
        if (info == nullptr || info->type != asset::AssetType::Model) {
            failed_[id] = true;
            return nullptr;
        }
        if (cache_ != nullptr && cache_->enabled()) {
            if (auto cooked = cache_->load_model(id); cooked && *cooked) {
                return &(models_[id] = std::move((*cooked)->model));
            }
        }
        auto model = asset::load_gltf(info->file);
        if (!model) {
            log::warn("Physics: cannot read model {}: {}", info->path, model.error());
            failed_[id] = true;
            return nullptr;
        }
        return &(models_[id] = *std::move(model));
    }

    const asset::AssetDatabase* database_ = nullptr;
    const asset::AssetCache* cache_ = nullptr;
    std::map<asset::AssetId, asset::Model> models_;
    std::map<asset::AssetId, bool> failed_;
    std::map<std::pair<u64, u32>, std::optional<physics::TriangleMesh>> meshes_;
};

} // namespace app
