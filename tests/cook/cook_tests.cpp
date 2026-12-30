#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <expected>
#include <filesystem>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

import ngine.core;
import ngine.filesystem;
import ngine.jobs;
import ngine.math;
import ngine.asset;
import ngine.cook;
import ngine.world;
import ngine.terrain;

using namespace ngine;
using Catch::Matchers::WithinAbs;

namespace {

class TempDir {
public:
    TempDir() {
        std::random_device random;
        const auto base =
            std::filesystem::temp_directory_path() / ("ngine_cook_" + std::to_string(random()));
        const std::u8string text = base.u8string();
        path_.assign(text.begin(), text.end());
        static_cast<void>(filesystem::create_directories(path_));
    }
    ~TempDir() {
        static_cast<void>(filesystem::remove(path_));
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    [[nodiscard]] std::string file(std::string_view name) const {
        return filesystem::normalize(filesystem::join(path_, name));
    }
    [[nodiscard]] const std::string& path() const noexcept {
        return path_;
    }

private:
    std::string path_;
};

// Bild mit Verlauf, damit die Kodierung etwas zu tun hat.
asset::Image gradient(u32 width, u32 height) {
    asset::Image image{.name = "gradient", .width = width, .height = height, .pixels = {}};
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            image.pixels.push_back(static_cast<std::byte>(x * 255 / (width - 1)));
            image.pixels.push_back(static_cast<std::byte>(y * 255 / (height - 1)));
            image.pixels.push_back(std::byte{96});
            image.pixels.push_back(std::byte{255});
        }
    }
    return image;
}

void copy(const std::string& from, const std::string& to) {
    auto data = filesystem::read_file(from);
    REQUIRE(data);
    REQUIRE(filesystem::write_file(to, *data));
}

// Bilddatei (TGA, 24 Bit, unkomprimiert) mit einem Muster.
std::vector<std::byte> tga(u16 size) {
    std::vector<std::byte> data(18);
    data[2] = std::byte{2};
    for (const usize offset : {usize{12}, usize{14}}) {
        data[offset] = static_cast<std::byte>(size & 0xff);
        data[offset + 1] = static_cast<std::byte>(size >> 8);
    }
    data[16] = std::byte{24};
    for (u32 i = 0; i < u32{size} * size * 3; ++i) {
        data.push_back(static_cast<std::byte>(i * 37 % 251));
    }
    return data;
}

// Speichert während des Kochens eine neue Fassung von file, über die Dauer des Kochens verteilt.
// Hält der Cache das Ergebnis danach für aktuell, muss es die neue Fassung sein. cook() liefert
// die Breite des gekochten Bildes und die Stempel.
template <typename Cook>
void check_saving_while_cooking(const std::string& file, Cook&& cook) {
    constexpr u16 old_size = 256;
    constexpr u16 new_size = 64;
    REQUIRE(filesystem::write_file(file, tga(old_size)));
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(cook());
    const auto duration = std::chrono::steady_clock::now() - start;
    constexpr int steps = 12;
    for (int i = 0; i < steps; ++i) {
        CAPTURE(i);
        REQUIRE(filesystem::write_file(file, tga(old_size)));
        std::thread editor{[&] {
            std::this_thread::sleep_for(duration * i / steps);
            // Unter Windows scheitert das Ersetzen, solange das Kochen die Datei offen hat.
            while (!filesystem::write_file(file, tga(new_size))) {
                std::this_thread::yield();
            }
        }};
        auto cooked = cook();
        editor.join();
        if (cooked && asset::stamps_current(cooked->second)) {
            CHECK(cooked->first == new_size);
        }
    }
}

} // namespace

TEST_CASE("MikkTSpace tangents follow the texture u direction", "[cook]") {
    // Quadrat in der xy-Ebene, u läuft entlang -x (gespiegelt), v entlang +y.
    asset::Primitive primitive;
    const math::Vec3 normal{0.0f, 0.0f, 1.0f};
    primitive.vertices = {
        {.position = {0, 0, 0}, .normal = normal, .tangent = {}, .uv = {1, 0}},
        {.position = {1, 0, 0}, .normal = normal, .tangent = {}, .uv = {0, 0}},
        {.position = {1, 1, 0}, .normal = normal, .tangent = {}, .uv = {0, 1}},
        {.position = {0, 1, 0}, .normal = normal, .tangent = {}, .uv = {1, 1}},
    };
    primitive.indices = {0, 1, 2, 0, 2, 3};
    primitive.generated_tangents = true;
    cook::generate_tangents(primitive);
    CHECK_FALSE(primitive.generated_tangents);
    // Keine Naht: Die Eckpunkte bleiben geteilt.
    CHECK(primitive.vertices.size() == 4);
    REQUIRE(primitive.indices.size() == 6);
    for (const asset::Vertex& vertex : primitive.vertices) {
        CHECK_THAT(vertex.tangent.x, WithinAbs(-1.0, 1e-4));
        CHECK_THAT(vertex.tangent.y, WithinAbs(0.0, 1e-4));
        CHECK_THAT(vertex.tangent.z, WithinAbs(0.0, 1e-4));
        // Bitangente = w · (N × T) = w · (0, -1, 0) muss entlang +v (+y) zeigen.
        CHECK(vertex.tangent.w == -1.0f);
    }
}

TEST_CASE("MikkTSpace splits vertices at mirrored texture seams", "[cook]") {
    // Zwei Dreiecke teilen eine Kante, das zweite hat gespiegelte u-Koordinaten.
    asset::Primitive primitive;
    const math::Vec3 normal{0.0f, 0.0f, 1.0f};
    primitive.vertices = {
        {.position = {0, 0, 0}, .normal = normal, .tangent = {}, .uv = {0, 0}},
        {.position = {1, 0, 0}, .normal = normal, .tangent = {}, .uv = {1, 0}},
        {.position = {0, 1, 0}, .normal = normal, .tangent = {}, .uv = {0, 1}},
        {.position = {-1, 0, 0}, .normal = normal, .tangent = {}, .uv = {1, 0}},
    };
    primitive.indices = {0, 1, 2, 0, 2, 3};
    cook::generate_tangents(primitive);
    // Eckpunkte 0 und 2 brauchen zwei verschiedene Tangenten.
    CHECK(primitive.vertices.size() == 6);
    for (const u32 index : primitive.indices) {
        REQUIRE(index < primitive.vertices.size());
        const math::Vec4 t = primitive.vertices[index].tangent;
        CHECK_THAT(std::abs(t.x), WithinAbs(1.0, 1e-4));
    }
}

TEST_CASE("KTX2 without Basis Universal keeps RGBA8 levels", "[cook]") {
    const asset::Image image = gradient(16, 8);
    auto encoded = cook::encode_ktx2(image, true, true, {.basis = false});
    REQUIRE(encoded);
    auto decoded = asset::decode_ktx2(*encoded, asset::TextureFormat::BC7);
    REQUIRE(decoded);
    // Unkomprimiert bleibt RGBA8, auch wenn BC7 gewünscht ist.
    CHECK(decoded->format == asset::TextureFormat::RGBA8);
    CHECK(decoded->srgb);
    CHECK(decoded->width == 16);
    CHECK(decoded->height == 8);
    CHECK(decoded->levels == 5);
    const asset::TextureData reference = asset::texture_from_image(image, true, true);
    CHECK(decoded->data == reference.data);
}

TEST_CASE("KTX2 with UASTC transcodes to BC7 and RGBA8", "[cook]") {
    const asset::Image image = gradient(32, 32);
    auto encoded = cook::encode_ktx2(image, false, true, {.uastc_level = 0, .threads = 1});
    REQUIRE(encoded);
    // zstd hält die Datei kleiner als die Rohdaten.
    CHECK(encoded->size() < 32 * 32 * 4);

    auto bc7 = asset::decode_ktx2(*encoded, asset::TextureFormat::BC7);
    REQUIRE(bc7);
    CHECK(bc7->format == asset::TextureFormat::BC7);
    CHECK_FALSE(bc7->srgb);
    CHECK(bc7->levels == 6);
    CHECK(bc7->data.size() == asset::texture_size(asset::TextureFormat::BC7, 32, 32, 6));

    auto rgba = asset::decode_ktx2(*encoded, asset::TextureFormat::RGBA8);
    REQUIRE(rgba);
    CHECK(rgba->format == asset::TextureFormat::RGBA8);
    REQUIRE(rgba->data.size() == asset::texture_size(asset::TextureFormat::RGBA8, 32, 32, 6));
    // Fast verlustfrei: Ecke oben rechts ist rot, unten links grün.
    const auto pixel = [&](u32 x, u32 y, u32 channel) {
        return std::to_integer<int>(rgba->data[(y * 32 + x) * 4 + channel]);
    };
    CHECK(std::abs(pixel(31, 0, 0) - 255) <= 16);
    CHECK(std::abs(pixel(0, 31, 1) - 255) <= 16);
    CHECK(std::abs(pixel(16, 16, 2) - 96) <= 16);
}

TEST_CASE("KTX2 with ETC1S encodes and transcodes", "[cook]") {
    const asset::Image image = gradient(16, 16);
    auto encoded =
        cook::encode_ktx2(image, true, false, {.uastc = false, .etc1s_quality = 64, .threads = 1});
    REQUIRE(encoded);
    auto rgba = asset::decode_ktx2(*encoded, asset::TextureFormat::RGBA8);
    REQUIRE(rgba);
    CHECK(rgba->srgb);
    CHECK(rgba->levels == 1);
    CHECK(rgba->data.size() == 16 * 16 * 4);
    // Abgeschnitten: gültige Kennung, aber unvollständiger Kopf bzw. fehlende Daten (R7.1).
    for (const usize size : {usize{12}, usize{40}, encoded->size() / 2}) {
        CHECK_FALSE(
            asset::decode_ktx2(std::span{encoded->data(), size}, asset::TextureFormat::RGBA8));
    }
}

TEST_CASE("KTX2 with false dimensions in the header is rejected", "[cook]") {
    // Breite und Höhe stehen nach Kennung (12 Bytes), Format und Größe des Typs (je 4).
    constexpr usize width_offset = 20;
    const auto with_size = [](std::vector<std::byte> file, u32 width, u32 height) {
        std::memcpy(file.data() + width_offset, &width, sizeof(width));
        std::memcpy(file.data() + width_offset + sizeof(width), &height, sizeof(height));
        return file;
    };
    const asset::Image image = gradient(16, 16);
    const auto raw = cook::encode_ktx2(image, true, false, {.basis = false});
    const auto basis = cook::encode_ktx2(image, true, false, {.uastc_level = 0, .threads = 1});
    REQUIRE(raw);
    REQUIRE(basis);
    REQUIRE(asset::decode_ktx2(with_size(*raw, 16, 16), asset::TextureFormat::RGBA8));
    for (const auto* file : {&*raw, &*basis}) {
        // Innerhalb der Grenzen, aber mehr als die Datei enthält; dann jenseits der Grenzen.
        CHECK_FALSE(asset::decode_ktx2(with_size(*file, 8192, 8192), asset::TextureFormat::RGBA8));
        CHECK_FALSE(
            asset::decode_ktx2(with_size(*file, 60000, 60000), asset::TextureFormat::RGBA8));
    }
}

TEST_CASE("Cooking a glTF model stores geometry, KTX2 textures and stamps", "[cook]") {
    const TempDir dir;
    for (const char* name : {"crate.gltf", "crate.bin", "crate.png"}) {
        copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", name), dir.file(name));
    }
    auto cooked = cook::cook_model(dir.file("crate.gltf"), {.textures = {.uastc_level = 0}});
    REQUIRE(cooked);
    REQUIRE(cooked->model.meshes.size() == 1);
    const asset::Primitive& primitive = cooked->model.meshes[0].primitives[0];
    CHECK_FALSE(primitive.vertices.empty());
    CHECK_FALSE(primitive.generated_tangents);
    // Bilder ohne Pixel, dafür als KTX2.
    REQUIRE(cooked->model.images.size() == 1);
    CHECK(cooked->model.images[0].pixels.empty());
    REQUIRE(cooked->textures.size() == 1);
    CHECK(cooked->textures[0].srgb);
    CHECK(asset::decode_ktx2(cooked->textures[0].ktx2, asset::TextureFormat::RGBA8));
    // Die BC7-Fassung liegt schon fertig bei.
    const asset::TextureData& bc7 = cooked->textures[0].bc7;
    CHECK(bc7.format == asset::TextureFormat::BC7);
    CHECK(bc7.width == cooked->model.images[0].width);
    CHECK(bc7.levels > 1);
    CHECK(bc7.data.size() ==
          asset::texture_size(asset::TextureFormat::BC7, bc7.width, bc7.height, bc7.levels));
    // Stempel für glTF, Puffer und Bild.
    CHECK(cooked->sources.size() == 3);
    CHECK(asset::stamps_current(cooked->sources));
    CHECK_FALSE(cook::cook_model(dir.file("missing.gltf")));
}

TEST_CASE("Cooking a folder only regenerates what changed", "[cook]") {
    const TempDir dir;
    for (const char* name : {"crate.gltf", "crate.bin", "crate.png"}) {
        copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", name), dir.file(name));
    }
    auto database = asset::AssetDatabase::open(dir.path());
    REQUIRE(database);
    const asset::AssetCache cache{asset::default_cache_dir(database->root())};
    const cook::CookSettings settings{.textures = {.uastc_level = 0}};

    const cook::CookReport first = cook::cook_all(*database, cache, settings);
    CHECK(first.cooked == 1);
    CHECK(first.failed == 0);
    const asset::AssetId id = database->find_path("crate.gltf")->id;
    CHECK(cache.model_current(id));

    const cook::CookReport second = cook::cook_all(*database, cache, settings);
    CHECK(second.cooked == 0);
    CHECK(second.current == 1);

    // Die Textur ändert sich: Das Modell wird neu gekocht.
    auto png = filesystem::read_file(dir.file("crate.png"));
    REQUIRE(png);
    png->push_back(std::byte{0});
    REQUIRE(filesystem::write_file(dir.file("crate.png"), *png));
    CHECK_FALSE(cache.model_current(id));
    const cook::CookReport third = cook::cook_all(*database, cache, settings);
    CHECK(third.cooked == 1);

    const cook::CookReport forced = cook::cook_all(*database, cache, settings, true);
    CHECK(forced.cooked == 1);
    CHECK(forced.current == 0);
}

TEST_CASE("Saving a source while it is cooked never marks the old version as current", "[cook]") {
    using Cooked = std::optional<std::pair<u32, std::vector<asset::SourceStamp>>>;
    const TempDir dir;
    const cook::CookSettings settings{.textures = {.uastc_level = 0}};
    SECTION("texture") {
        check_saving_while_cooking(dir.file("image.tga"), [&]() -> Cooked {
            auto cooked = cook::cook_image(dir.file("image.tga"), true, settings);
            if (!cooked) {
                return std::nullopt;
            }
            return std::pair{cooked->texture.bc7.width, std::move(cooked->sources)};
        });
    }
    SECTION("texture of a model") {
        for (const char* name : {"crate.gltf", "crate.bin"}) {
            copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", name), dir.file(name));
        }
        check_saving_while_cooking(dir.file("crate.png"), [&]() -> Cooked {
            auto cooked = cook::cook_model(dir.file("crate.gltf"), settings);
            if (!cooked || cooked->textures.empty()) {
                return std::nullopt;
            }
            return std::pair{cooked->textures[0].bc7.width, std::move(cooked->sources)};
        });
    }
}

TEST_CASE("Cooking everything in the background reports progress", "[cook]") {
    const TempDir dir;
    for (const char* name : {"crate.gltf", "crate.bin", "crate.png"}) {
        copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", name), dir.file(name));
    }
    auto database = asset::AssetDatabase::open(dir.path());
    REQUIRE(database);
    const asset::AssetCache cache{asset::default_cache_dir(database->root())};
    const cook::CookSettings settings{.textures = {.uastc_level = 0}};
    jobs::JobSystem jobs{{.worker_count = 2}};

    {
        // Der aufrufende Thread bleibt frei, gekocht wird in einem Job.
        cook::BackgroundCook cooking{jobs, *database, cache, settings};
        CHECK(cooking.progress().total == 1);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes{5};
        while (!cooking.done() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        }
        REQUIRE(cooking.done());
        CHECK(cooking.progress().finished == 1);
        CHECK(cooking.progress().failed == 0);
        const cook::CookReport report = cooking.report();
        CHECK(report.cooked == 1);
        CHECK(report.failed == 0);
        CHECK(cache.model_current(database->find_path("crate.gltf")->id));
    }
    {
        // Abbrechen vor dem Start: Der Destruktor wartet, nichts bleibt halb.
        cook::BackgroundCook cooking{jobs, *database, cache, settings, true};
        cooking.cancel();
    }
    CHECK(cache.model_current(database->find_path("crate.gltf")->id));
}

TEST_CASE("Cooking in the background lets other background jobs in between", "[cook]") {
    const TempDir dir;
    for (const char* name : {"crate.gltf", "crate.bin", "crate.png"}) {
        copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", name), dir.file(name));
    }
    copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", "crate.gltf"), dir.file("second.gltf"));
    auto database = asset::AssetDatabase::open(dir.path());
    REQUIRE(database);
    const asset::AssetCache cache{asset::default_cache_dir(database->root())};
    jobs::JobSystem jobs{{.worker_count = 1}};

    // Der einzige Worker ist belegt, bis beide Jobs in der Schlange stehen: erst das Kochen, dann
    // ein fremder. Der kommt nach dem ersten Modell an die Reihe, nicht nach allen.
    std::atomic<bool> release{false};
    jobs.run_background([&release] { release.wait(false); });
    cook::BackgroundCook cooking{jobs, *database, cache, {.textures = {.uastc_level = 0}}};
    std::atomic<usize> finished{0};
    jobs::Counter other;
    jobs.run_background([&] { finished = cooking.progress().finished; }, &other);
    release = true;
    release.notify_all();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes{5};
    while (!cooking.done() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    REQUIRE(cooking.done());
    REQUIRE(other.done());
    CHECK(cooking.report().cooked == 2);
    CHECK(finished == 1);
}

TEST_CASE("Cooking everything includes the textures of terrain material tables", "[cook]") {
    const TempDir dir;
    copy(filesystem::join(NGINE_ASSET_SOURCE_DIR "/models", "crate.png"), dir.file("crate.png"));
    auto database = asset::AssetDatabase::open(dir.path());
    REQUIRE(database);
    const asset::AssetId png = database->find_path("crate.png")->id;
    terrain::TerrainMaterials table = terrain::standard_terrain_materials();
    table.materials[1].albedo = png;
    table.materials[2].albedo = png;
    table.materials[2].normal = png;
    REQUIRE(terrain::save_terrain_materials_file(table, dir.file("default.terrain-materials")));
    REQUIRE(database->refresh());
    const asset::AssetCache cache{asset::default_cache_dir(database->root())};
    const cook::CookSettings settings{.textures = {.uastc_level = 0}};

    // Dieselbe Textur zweimal als Grundfarbe zählt einmal, als Normalen ein zweites Mal (linear).
    const cook::CookReport first = cook::cook_all(*database, cache, settings);
    CHECK(first.cooked == 2);
    CHECK(first.failed == 0);
    auto color = cache.load_texture(png, true);
    REQUIRE(color);
    CHECK(color->has_value());
    auto normal = cache.load_texture(png, false);
    REQUIRE(normal);
    CHECK(normal->has_value());

    const cook::CookReport second = cook::cook_all(*database, cache, settings);
    CHECK(second.cooked == 0);
    CHECK(second.current == 2);
}

TEST_CASE("Cooking a single texture stores KTX2, BC7 and a stamp in the cache", "[cook]") {
    const TempDir dir;
    copy(NGINE_ASSET_SOURCE_DIR "/models/crate.png", dir.file("image.png"));
    auto cooked = cook::cook_image(dir.file("image.png"), false, {.textures = {.uastc_level = 0}});
    REQUIRE(cooked);
    CHECK_FALSE(cooked->texture.srgb);
    CHECK(asset::decode_ktx2(cooked->texture.ktx2, asset::TextureFormat::RGBA8));
    const asset::TextureData& bc7 = cooked->texture.bc7;
    CHECK(bc7.format == asset::TextureFormat::BC7);
    CHECK(bc7.levels > 1);
    REQUIRE(cooked->sources.size() == 1);

    // Über den Cache: je Farbraum eine Datei, veraltet, sobald sich das Bild ändert.
    const asset::AssetCache cache{dir.file("cache")};
    REQUIRE(cache.store_texture(42, false, *cooked));
    auto loaded = cache.load_texture(42, false);
    REQUIRE(loaded);
    REQUIRE(loaded->has_value());
    CHECK((*loaded)->texture.ktx2 == cooked->texture.ktx2);
    CHECK((*loaded)->texture.bc7.data == bc7.data);
    auto other = cache.load_texture(42, true);
    REQUIRE(other);
    CHECK_FALSE(other->has_value());
    copy(NGINE_ASSET_SOURCE_DIR "/textures/terrain/sand_color.jpg", dir.file("image.png"));
    auto stale = cache.load_texture(42, false);
    REQUIRE(stale);
    CHECK_FALSE(stale->has_value());
    CHECK_FALSE(cook::cook_image(dir.file("missing.png"), true));
}
