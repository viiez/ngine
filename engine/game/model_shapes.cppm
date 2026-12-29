module;

#include <map>
#include <optional>
#include <utility>

// Formen aus Modellen für die Physik-Welt (R4.2), für jede Spielwelt; ohne GPU.
export module ngine.game:model_shapes;

import ngine.core;
import ngine.asset;
import ngine.physics;

export namespace ngine::game {

// Dreiecke der Meshes von Modellen für ConvexHull und Mesh: erzeugte Modelle direkt, Modelle aus
// dem Asset-Ordner gekocht aus dem Cache oder aus der glTF-Quelle. Gelesen wird beim ersten Bedarf
// im Hauptthread und danach gemerkt; die Physik baut daraus ihre Formen einmal pro Skalierung.
class ModelShapes {
public:
    ModelShapes() = default;
    // database und cache dürfen fehlen und müssen sonst die Formen überleben.
    ModelShapes(const asset::AssetDatabase* database, const asset::AssetCache* cache)
        : database_{database}, cache_{cache} {}

    // Erzeugtes Modell (z. B. der Spielplatz) unter seiner Kennung.
    void add(asset::AssetId id, asset::Model model);

    // Quelle für physics::PhysicsWorld::set_shape_source(); diese Formen müssen sie überleben.
    [[nodiscard]] physics::ShapeSource source() {
        return [this](u64 model, u32 mesh) { return find(model, mesh); };
    }

    [[nodiscard]] const physics::TriangleMesh* find_mesh(u64 model, u32 mesh);

private:
    std::optional<physics::TriangleMesh> find(u64 model, u32 mesh);

    const asset::Model* load(asset::AssetId id);

    const asset::AssetDatabase* database_ = nullptr;
    const asset::AssetCache* cache_ = nullptr;
    std::map<asset::AssetId, asset::Model> models_;
    std::map<asset::AssetId, bool> failed_;
    std::map<std::pair<u64, u32>, std::optional<physics::TriangleMesh>> meshes_;
};

} // namespace ngine::game
