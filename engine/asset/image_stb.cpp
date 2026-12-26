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

namespace {

// Wie viele Pixel ein Byte der Datei höchstens beschreibt. Reicht die Datei nicht für die Maße im
// Kopf, füllt stb_image den Rest auf, statt einen Fehler zu melden: Aus gut hundert Bytes entsteht
// sonst nach einer halben Sekunde ein Bild mit 39 Millionen Pixeln (Fund des Fuzzers).
u64 max_pixels_per_byte(std::span<const std::byte> data) {
    const auto starts_with = [&](u8 first, u8 second) {
        return data.size() >= 2 && std::to_integer<u8>(data[0]) == first &&
               std::to_integer<u8>(data[1]) == second;
    };
    if (starts_with(0x89, 'P')) {
        return u64{8} * 1032; // PNG: 1 Bit je Pixel, Deflate packt höchstens 1032 zu 1.
    }
    if (starts_with(0xFF, 0xD8)) {
        return u64{8} * 64; // JPEG: mindestens 1 Bit je Block von 8x8 Pixeln.
    }
    if (starts_with('B', 'M')) {
        return 8; // BMP: 1 Bit je Pixel, ohne Kompression.
    }
    return 64; // TGA: ein Lauf von 128 Pixeln braucht mindestens 2 Bytes.
}

} // namespace

Result<void> check_image_size(u32 width, u32 height) {
    if (width == 0 || height == 0) {
        return std::unexpected(std::format("Image without an area ({}x{} pixels)", width, height));
    }
    if (width > max_image_extent || height > max_image_extent ||
        u64{width} * height > max_image_pixels) {
        return std::unexpected(
            std::format("Image is too large ({}x{} pixels; at most {} per edge and {} in total)",
                        width, height, max_image_extent, max_image_pixels));
    }
    return {};
}

Result<Image> decode_image(std::span<const std::byte> data) {
    if (data.empty() || data.size() > static_cast<usize>(INT_MAX)) {
        return std::unexpected(std::format("Image: invalid size ({} bytes)", data.size()));
    }
    const auto* bytes = reinterpret_cast<const stbi_uc*>(data.data());
    const int size = static_cast<int>(data.size());
    int width = 0;
    int height = 0;
    int channels = 0;
    // Erst der Kopf: stb_image legt den Speicher nach den Maßen darin an, bevor es die Daten liest.
    if (stbi_info_from_memory(bytes, size, &width, &height, &channels) == 0) {
        return std::unexpected(std::format("Cannot decode image: {}", stbi_failure_reason()));
    }
    if (auto valid = check_image_size(static_cast<u32>(width), static_cast<u32>(height)); !valid) {
        return std::unexpected(valid.error());
    }
    if (static_cast<u64>(width) * static_cast<u64>(height) >
        data.size() * max_pixels_per_byte(data)) {
        return std::unexpected(std::format("Image is truncated ({} bytes for {}x{} pixels)",
                                           data.size(), width, height));
    }
    stbi_uc* pixels =
        stbi_load_from_memory(bytes, size, &width, &height, &channels, STBI_rgb_alpha);
    if (pixels == nullptr) {
        return std::unexpected(std::format("Cannot decode image: {}", stbi_failure_reason()));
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
