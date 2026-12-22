module;

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>

export module fuzz.support;

// Gemeinsames der Fuzzing-Ziele unter tests/fuzz (R7.1).
export namespace ngine::fuzz {

// Eingabe von libFuzzer als Bytes.
[[nodiscard]] std::span<const std::byte> bytes(const std::uint8_t* data, std::size_t size) {
    return std::as_bytes(std::span{data, size});
}

[[nodiscard]] std::string_view text(std::span<const std::byte> data) {
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

// Ordner, in den ein Ziel statt zu fuzzen seine Startwerte schreibt (Umgebungsvariable
// NGINE_FUZZ_SEEDS), oder leer.
[[nodiscard]] std::filesystem::path seed_directory() {
    const char* directory = std::getenv("NGINE_FUZZ_SEEDS");
    return directory != nullptr ? std::filesystem::path{directory} : std::filesystem::path{};
}

// Schreibt einen Startwert: das Byte, das den Teil des Ziels wählt, dann die Nutzdaten.
void write_seed(const std::filesystem::path& directory, std::string_view name,
                std::uint8_t selector, std::span<const std::byte> payload) {
    std::filesystem::create_directories(directory);
    std::ofstream file{directory / std::string{name}, std::ios::binary};
    file.put(static_cast<char>(selector));
    file.write(reinterpret_cast<const char*>(payload.data()),
               static_cast<std::streamsize>(payload.size()));
}

} // namespace ngine::fuzz
