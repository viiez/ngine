// Fuzzing der Serialisierung (R7.1): JSON, Szenen als Text und binär, Regionen der Terrain-Deltas.
// Szenen und Regionen kommen aus Dateien, die Spieler weitergeben (Spielstände, Mods); sie dürfen
// bei keiner Eingabe abstürzen oder über Grenzen lesen.
//
// Das erste Byte wählt den Teil, der Rest ist die Datei. Mit NGINE_FUZZ_SEEDS=<Ordner> schreibt das
// Ziel gültige Dateien als Startwerte und endet.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

import ngine.core;
import ngine.reflect;
import ngine.serialize;
import ngine.voxel;
import ngine.world;
import ngine.scene;
import fuzz.support;

using namespace ngine;

namespace {

struct Orbit {
    f64 radius = 0.0;
    f32 speed = 0.0f;
    f32 angle = 0.0f;
};

struct Planet {
    std::string kind;
    bool habitable = false;
};

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    scene::register_types(types);
    types.add<Orbit>("Orbit")
        .field("radius", &Orbit::radius)
        .field("speed", &Orbit::speed)
        .field("angle", &Orbit::angle);
    types.add<Planet>("Planet").field("kind", &Planet::kind).field("habitable", &Planet::habitable);
    return types;
}

const reflect::TypeRegistry& registry() {
    static const reflect::TypeRegistry instance = make_types();
    return instance;
}

// Auswahl über das erste Byte (Rest der Division durch Count).
enum class Part : u8 { Json, Scene, BinaryScene, Region, Count };

constexpr u8 selector(Part part) noexcept {
    return static_cast<u8>(part);
}

void write_seeds(const std::filesystem::path& directory) {
    world::World world{registry()};
    world::Entity sun = world.create("Sun");
    world::Entity earth = world.create("Earth");
    earth.set(Orbit{1.496e11, 0.01f, 0.5f}).set(Planet{"Rock", true}).set_parent(sun);
    world.create("Comet").set(Orbit{1e12, 0.001f, 0.0f});
    const std::string scene = scene::save_scene(world);
    const auto scene_bytes = std::as_bytes(std::span{scene});
    fuzz::write_seed(directory, "json", selector(Part::Json), scene_bytes);
    fuzz::write_seed(directory, "scene", selector(Part::Scene), scene_bytes);
    fuzz::write_seed(directory, "binary-scene", selector(Part::BinaryScene),
                     scene::save_scene_binary(world));
}

} // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    log::set_level(log::Level::Off);
    if (const auto directory = fuzz::seed_directory(); !directory.empty()) {
        write_seeds(directory);
        std::exit(0);
    }
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    const auto file = fuzz::bytes(data, size).subspan(1);
    switch (static_cast<Part>(data[0] % selector(Part::Count))) {
    case Part::Json: (void)json::parse(fuzz::text(file)); break;
    case Part::Scene: {
        // Jede Eingabe mit frischer Welt, damit Funde sich nachstellen lassen.
        world::World world{registry()};
        (void)scene::load_scene(world, fuzz::text(file));
        break;
    }
    case Part::BinaryScene: {
        world::World world{registry()};
        (void)scene::load_scene_binary(world, file);
        break;
    }
    case Part::Region:
    case Part::Count: {
        voxel::DeltaMap deltas;
        (void)voxel::decode_region({0, 0, 0}, file, deltas);
        break;
    }
    }
    return 0;
}
