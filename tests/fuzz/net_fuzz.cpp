// Fuzzing der Nachrichten aus dem Netz (R7.1): Alles, was ein Client oder Server über das Netz
// bekommt, geht durch diese Decoder, bevor das Spiel es sieht. Sie dürfen bei keiner Eingabe
// abstürzen, über Grenzen lesen oder unbegrenzt Speicher anfordern.
//
// Das erste Byte wählt den Decoder, der Rest ist die Nachricht. Teil 8 spielt eine Folge von
// Schnappschüssen in einen Spiegel (je zwei Bytes Länge, Little Endian, dann die Nutzdaten), damit
// auch Deltas gegen frühere Stände geprüft werden.
//
// Mit NGINE_FUZZ_SEEDS=<Ordner> schreibt das Ziel gültige Nachrichten als Startwerte und endet.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

import ngine.core;
import ngine.input;
import ngine.math;
import ngine.reflect;
import ngine.replication;
import ngine.world;
import fuzz.support;

using namespace ngine;

namespace {

struct Position {
    f32 x = 0.0f;
    f32 y = 0.0f;
};

// Verweist auf eine andere Entity (reflect::Hint::Entity).
struct Follow {
    u64 target = 0;
};

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    world::register_types(types);
    replication::register_types(types);
    types.add<Position>("Position").replicated().field("x", &Position::x).field("y", &Position::y);
    types.add<Follow>("Follow")
        .replicated()
        .field("target", &Follow::target)
        .hint(reflect::Hint::Entity);
    return types;
}

// Prüfsumme der Belegung, gegen die decode_commands prüft; beliebig, aber fest.
constexpr u32 map_hash = 0x4e47494eu;

// Auswahl über das erste Byte (Rest der Division durch Count).
enum class Part : u8 {
    Commands,
    Possess,
    Owner,
    Event,
    Sound,
    Terrain,
    Ack,
    Welcome,
    Snapshots,
    Count
};

constexpr u8 selector(Part part) noexcept {
    return static_cast<u8>(part);
}

struct Client {
    reflect::TypeRegistry types = make_types();
    replication::Schema schema{types};
    world::World scene{types};
    replication::Mirror mirror{scene, schema};
};

Client& client() {
    static Client instance;
    return instance;
}

void apply_snapshots(std::span<const std::byte> data) {
    Client& c = client();
    while (data.size() >= 2) {
        const usize length =
            std::to_integer<usize>(data[0]) | (std::to_integer<usize>(data[1]) << 8);
        data = data.subspan(2);
        const usize n = std::min(length, data.size());
        if (!c.mirror.apply(data.first(n))) {
            break;
        }
        c.mirror.interpolate(1.0 / replication::snapshot_rate);
        data = data.subspan(n);
    }
    // Jede Eingabe beginnt mit einem leeren Spiegel, damit Funde sich nachstellen lassen.
    c.mirror.clear();
}

// Hängt einen Schnappschuss ohne das Byte MessageKind mit Längenpräfix an.
void append_frame(std::vector<std::byte>& out, const std::vector<std::byte>& message) {
    const usize length = message.size() - 1;
    out.push_back(static_cast<std::byte>(length & 0xffu));
    out.push_back(static_cast<std::byte>((length >> 8) & 0xffu));
    out.insert(out.end(), message.begin() + 1, message.end());
}

void write_seeds(const std::filesystem::path& directory) {
    replication::Command command;
    command.number = 7;
    command.yaw = 0.5f;
    command.actions = {input::ActionValue{.x = 1.0f, .y = 0.0f, .down = true}};
    const std::vector<replication::Command> commands{command, command};
    fuzz::write_seed(directory, "commands", selector(Part::Commands),
                     replication::encode_commands(map_hash, commands));
    fuzz::write_seed(directory, "possess", selector(Part::Possess),
                     replication::encode_possess(42));
    replication::OwnerState state;
    state.command = 7;
    state.position = {1.0, 2.0, 3.0};
    fuzz::write_seed(directory, "owner", selector(Part::Owner), replication::encode_owner(state));
    fuzz::write_seed(
        directory, "event", selector(Part::Event),
        replication::encode_event({.tick = 3, .entity = 42, .value = 1.0f, .name = "Tür"}));
    replication::NetSound sound;
    sound.sound = 99;
    sound.position = math::DVec3{1.0, 0.0, 0.0};
    fuzz::write_seed(directory, "sound", selector(Part::Sound), replication::encode_sound(sound));
    fuzz::write_seed(
        directory, "terrain", selector(Part::Terrain),
        replication::encode_terrain({.terrain = 5, .acknowledged = 7, .complete = true}));
    fuzz::write_seed(directory, "ack", selector(Part::Ack), replication::encode_ack(12));
    fuzz::write_seed(directory, "welcome", selector(Part::Welcome),
                     replication::encode_welcome(client().schema));

    // Drei Schnappschüsse: neu, Delta mit Änderungen, Delta mit entfernter Entity.
    Client& c = client();
    world::World server{c.types};
    replication::SnapshotEncoder encoder{server, c.schema};
    encoder.add_client(1);
    world::Entity player = server.create("Spieler");
    player.set(Position{1.0f, 2.0f});
    world::Entity pet = server.create("Begleiter");
    pet.set(Follow{player.id()}).set_parent(player);
    std::vector<std::byte> frames;
    for (u32 tick = 1; tick <= 3; ++tick) {
        if (tick == 2) {
            player.set(Position{3.0f, 4.0f});
        }
        if (tick == 3) {
            pet.destroy();
        }
        world::update_transforms(server);
        encoder.capture(tick);
        append_frame(frames, encoder.encode(1));
        encoder.acknowledge(1, tick);
    }
    fuzz::write_seed(directory, "snapshots", selector(Part::Snapshots), frames);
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
    const auto message = fuzz::bytes(data, size).subspan(1);
    switch (static_cast<Part>(data[0] % selector(Part::Count))) {
    case Part::Commands: (void)replication::decode_commands(message, map_hash); break;
    case Part::Possess: (void)replication::decode_possess(message); break;
    case Part::Owner: (void)replication::decode_owner(message); break;
    case Part::Event: (void)replication::decode_event(message); break;
    case Part::Sound: (void)replication::decode_sound(message); break;
    case Part::Terrain: (void)replication::decode_terrain(message); break;
    case Part::Ack: (void)replication::decode_ack(message); break;
    case Part::Welcome: (void)replication::check_welcome(message, client().schema); break;
    case Part::Snapshots:
    case Part::Count: apply_snapshots(message); break;
    }
    return 0;
}
