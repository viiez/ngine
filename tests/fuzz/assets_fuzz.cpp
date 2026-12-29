// Fuzzing der Asset-Formate (R7.1): Bilder, KTX2, gekochte Modelle und Texturen, Klänge und die
// Textformate der Engine. Assets kommen auch von außen (Mods, geteilte Welten); kein Lader darf bei
// einer Datei abstürzen, über Grenzen lesen oder unbegrenzt Speicher anfordern. Das gilt auch für
// die Adapter der Fremdbibliotheken (stb_image, KTX-Software, miniaudio, stb_vorbis).
//
// Das erste Byte wählt den Lader, der Rest ist die Datei. Mit NGINE_FUZZ_SEEDS=<Ordner> schreibt
// das Ziel Startwerte und endet; mit NGINE_FUZZ_ASSETS=<Ordner> nimmt es dazu die passenden Dateien
// bis 64 KiB aus diesem Ordner (z. B. assets/).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.audio;
import ngine.input;
import ngine.render;
import ngine.world;
import ngine.terrain;
import ngine.scene;
import fuzz.support;

using namespace ngine;

namespace {

// Auswahl über das erste Byte (Rest der Division durch Count).
enum class Part : u8 {
    Image,
    Ktx2,
    CookedModel,
    CookedImage,
    Meta,
    AnimGraph,
    Sound,
    SoundSet,
    Prefab,
    TerrainMaterials,
    Vegetation,
    Input,
    Ies,
    Count
};

constexpr u8 selector(Part part) noexcept {
    return static_cast<u8>(part);
}

// Lader für eine Dateiendung aus dem Asset-Ordner.
std::optional<Part> part_for(const std::filesystem::path& path) {
    const std::string extension = path.extension().string();
    if (extension == ".png" || extension == ".jpg") {
        return Part::Image;
    }
    if (extension == ".ktx2") {
        return Part::Ktx2;
    }
    if (extension == ".meta") {
        return Part::Meta;
    }
    if (extension == ".animgraph") {
        return Part::AnimGraph;
    }
    if (extension == ".wav" || extension == ".ogg" || extension == ".flac" || extension == ".mp3") {
        return Part::Sound;
    }
    if (extension == ".soundset") {
        return Part::SoundSet;
    }
    if (extension == ".prefab") {
        return Part::Prefab;
    }
    if (extension == ".terrain-materials") {
        return Part::TerrainMaterials;
    }
    if (extension == ".vegetation") {
        return Part::Vegetation;
    }
    if (extension == ".input") {
        return Part::Input;
    }
    if (extension == ".ies") {
        return Part::Ies;
    }
    return std::nullopt;
}

std::vector<std::byte> read_file(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    const std::vector<char> chars{std::istreambuf_iterator<char>{file},
                                  std::istreambuf_iterator<char>{}};
    const auto bytes = std::as_bytes(std::span{chars});
    return std::vector<std::byte>(bytes.begin(), bytes.end());
}

// Kleines Profil nach LM-63-2002 (wie in tests/render/effects_tests.cpp).
constexpr std::string_view sample_ies = R"(IESNA:LM-63-2002
[TEST] Test
TILT=NONE
1 1000 1 3 2 1 2 0.1 0.1 0.0
1.0 1.0 50
0 45 90
0 90
1000 500 0
800 400 0
)";

void write_seeds(const std::filesystem::path& directory) {
    fuzz::write_seed(directory, "ies", selector(Part::Ies), std::as_bytes(std::span{sample_ies}));
    fuzz::write_seed(directory, "cooked-image", selector(Part::CookedImage),
                     asset::write_cooked_image({}));
    fuzz::write_seed(directory, "cooked-model-empty", selector(Part::CookedModel),
                     asset::write_cooked_model({}));

    const char* assets = std::getenv("NGINE_FUZZ_ASSETS");
    if (assets == nullptr) {
        return;
    }
    constexpr std::uintmax_t max_size = 64 * 1024;
    for (const auto& entry : std::filesystem::recursive_directory_iterator{assets}) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::filesystem::path& path = entry.path();
        // Gekochte Modelle aus den glTF-Dateien als Startwerte für das Binärformat.
        if (path.extension() == ".gltf") {
            if (auto model = asset::load_gltf(path.string())) {
                asset::CookedModel cooked;
                cooked.model = std::move(*model);
                fuzz::write_seed(directory, "cooked-" + path.stem().string(),
                                 selector(Part::CookedModel), asset::write_cooked_model(cooked));
            }
            continue;
        }
        const auto part = part_for(path);
        if (!part || entry.file_size() > max_size) {
            continue;
        }
        const std::string name = std::filesystem::relative(path, assets).generic_string();
        std::string flat;
        for (const char c : name) {
            flat.push_back(c == '/' ? '_' : c);
        }
        fuzz::write_seed(directory, flat, selector(*part), read_file(path));
    }
}

// Beginnt die Datei wie eine Ogg-Datei (Kennung der ersten Seite)?
[[nodiscard]] bool starts_with_ogg(std::span<const std::byte> file) {
    constexpr std::string_view capture = "OggS";
    return file.size() >= capture.size() &&
           std::equal(capture.begin(), capture.end(), file.begin(),
                      [](char c, std::byte b) { return static_cast<std::byte>(c) == b; });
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
    const auto text = fuzz::text(file);
    switch (static_cast<Part>(data[0] % selector(Part::Count))) {
    case Part::Image: (void)asset::decode_image(file); break;
    case Part::Ktx2: (void)asset::decode_ktx2(file, asset::TextureFormat::RGBA8); break;
    case Part::CookedModel: (void)asset::read_cooked_model(file); break;
    case Part::CookedImage: (void)asset::read_cooked_image(file); break;
    case Part::Meta: (void)asset::parse_meta(text); break;
    case Part::AnimGraph: (void)animation::parse_anim_graph(text); break;
    case Part::Sound:
        // Ogg Vorbis nicht: stb_vorbis ist bekannt schwach gegen kaputte Dateien (Lecks, riesige
        // Allokationen, Sekunden für ein Codebuch) und wird ersetzt (TD-104). Bis dahin fände jeder
        // Lauf nur weitere Varianten davon. Mit dem Ersatz fällt diese Ausnahme weg.
        if (!starts_with_ogg(file)) {
            (void)audio::decode_sound(file);
        }
        break;
    case Part::SoundSet: (void)audio::parse_sound_set(text); break;
    case Part::Prefab: (void)scene::parse_prefab(text); break;
    case Part::TerrainMaterials: (void)terrain::parse_terrain_materials(text); break;
    case Part::Vegetation: (void)terrain::parse_vegetation(text); break;
    case Part::Input: (void)input::ActionMap::parse(text); break;
    case Part::Ies:
    case Part::Count: (void)render::parse_ies(text); break;
    }
    return 0;
}
