module;

// Einzige Übersetzungseinheit, die stb_image kennt (ADR 0027).
#include <climits>
#include <cstddef>
#include <cstring>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO // Dateien liest ngine.filesystem
// Nur die Formate der Asset-Datenbank. Die übrigen (GIF, HDR, PSD, PIC, PNM) nutzt niemand; sie
// brauchen je Pixel ein Vielfaches an Speicher und Zeit.
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#define STBI_FAILURE_USERMSG
#include <stb_image.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

module ngine.asset;

import ngine.core;
import ngine.filesystem;

namespace ngine::asset {

Result<void> check_image_size(u32 width, u32 height) {
    if (width == 0 || height == 0) {
        return std::unexpected(std::format("Bild ohne Fläche ({}x{} Pixel)", width, height));
    }
    if (width > max_image_extent || height > max_image_extent ||
        u64{width} * height > max_image_pixels) {
        return std::unexpected(
            std::format("Bild ist zu groß ({}x{} Pixel; höchstens {} je Kante und {} insgesamt)",
                        width, height, max_image_extent, max_image_pixels));
    }
    return {};
}

Result<Image> decode_image(std::span<const std::byte> data) {
    if (data.empty() || data.size() > static_cast<usize>(INT_MAX)) {
        return std::unexpected(std::format("Bild: ungültige Größe ({} Bytes)", data.size()));
    }
    const auto* bytes = reinterpret_cast<const stbi_uc*>(data.data());
    const int size = static_cast<int>(data.size());
    int width = 0;
    int height = 0;
    int channels = 0;
    // Erst der Kopf: stb_image legt den Speicher nach den Maßen darin an, bevor es die Daten liest.
    if (stbi_info_from_memory(bytes, size, &width, &height, &channels) == 0) {
        return std::unexpected(
            std::format("Bild lässt sich nicht dekodieren: {}", stbi_failure_reason()));
    }
    if (auto valid = check_image_size(static_cast<u32>(width), static_cast<u32>(height)); !valid) {
        return std::unexpected(valid.error());
    }
    stbi_uc* pixels =
        stbi_load_from_memory(bytes, size, &width, &height, &channels, STBI_rgb_alpha);
    if (pixels == nullptr) {
        return std::unexpected(
            std::format("Bild lässt sich nicht dekodieren: {}", stbi_failure_reason()));
    }
    Image image;
    image.width = static_cast<u32>(width);
    image.height = static_cast<u32>(height);
    image.pixels.resize(static_cast<usize>(width) * static_cast<usize>(height) * 4);
    std::memcpy(image.pixels.data(), pixels, image.pixels.size());
    stbi_image_free(pixels);
    return image;
}

Result<Image> load_image(std::string_view path) {
    auto bytes = filesystem::read_file(path);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    auto image = decode_image(*bytes);
    if (!image) {
        return std::unexpected(std::format("{}: {}", path, image.error()));
    }
    return image;
}

} // namespace ngine::asset
