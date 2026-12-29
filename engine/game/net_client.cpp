module;

#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module ngine.game;

import ngine.core;
import ngine.audio;
import ngine.input;
import ngine.net;
import ngine.replication;
import ngine.world;

namespace ngine::game {

std::string game_address(std::string_view address) {
    return address.find(':') == std::string_view::npos
               ? std::format("{}:{}", address, default_game_port)
               : std::string{address};
}

std::expected<std::unique_ptr<NetClient>, std::string>
NetClient::connect(world::World& world, const replication::Schema& schema,
                   std::string_view address) {
    auto transport = net::Transport::create();
    if (!transport) {
        return std::unexpected(transport.error());
    }
    auto client = std::unique_ptr<NetClient>{new NetClient{std::move(*transport), world, schema}};
    const std::string target = game_address(address);
    if (auto result = client->client_.connect(target); !result) {
        return std::unexpected(result.error());
    }
    client->address_ = target;
    log::info("Connecting to {}", target);
    return client;
}

std::expected<std::unique_ptr<NetClient>, std::string>
NetClient::connect_local(world::World& world, const replication::Schema& schema,
                         net::Transport& server) {
    auto transport = net::Transport::create();
    if (!transport) {
        return std::unexpected(transport.error());
    }
    auto client = std::unique_ptr<NetClient>{new NetClient{std::move(*transport), world, schema}};
    if (auto result = client->client_.connect_local(server); !result) {
        return std::unexpected(result.error());
    }
    client->address_ = "memory";
    return client;
}

std::expected<void, std::string> NetClient::poll() {
    received_.clear();
    // Werte der laufenden Skripte in ihre Komponenten, damit der Schnappschuss nur die
    // replizierten Felder überschreibt; danach zurück in die Instanzen.
    if (scripts_ != nullptr) {
        scripts_->store_fields();
    }
    auto polled = client_.poll(received_);
    if (scripts_ != nullptr) {
        scripts_->load_fields();
    }
    if (!polled) {
        return polled;
    }
    owner_states_.clear();
    for (const replication::Received& message : received_) {
        const auto kind = replication::game_message(message.data);
        if (kind == replication::GameMessage::Possess) {
            if (auto possessed = replication::decode_possess(message.data)) {
                figure_ = *possessed;
                log::info("Client: controlling character {} of the server", figure_);
            }
        } else if (kind == replication::GameMessage::Owner) {
            if (auto owner = replication::decode_owner(message.data)) {
                owner_states_.push_back(*owner);
            }
        } else if (kind == replication::GameMessage::Terrain) {
            if (!apply_terrain_) {
                terrain_bytes_ += message.data.size();
            } else if (auto result = terrain_.receive(message.data);
                       !result && terrain_errors_++ == 0) {
                log::warn("Client: {}", result.error());
            }
        } else if (kind == replication::GameMessage::Event) {
            if (auto event = replication::decode_event(message.data)) {
                events_.push_back(std::move(*event));
                ++event_stats_.received;
            }
        } else if (kind == replication::GameMessage::Sound) {
            if (auto sound = replication::decode_sound(message.data)) {
                sounds_.push_back(*sound);
                ++event_stats_.sounds;
            }
        }
    }
    if (apply_terrain_) {
        // Deltas für Terrains, die der Spiegel kennt und die gebaut sind (R5.4).
        (void)terrain_.apply(*world_, client_.mirror());
        for (const replication::OwnerState& owner : owner_states_) {
            terrain_.expire(*world_, owner.command);
        }
    }
    return {};
}

void NetClient::deliver() {
    const f64 now = client_.mirror().render_tick();
    time_of_day_.follow(*world_, client_.mirror().last_tick(), now, replication::snapshot_rate);
    const auto due = [&](u32 tick) { return static_cast<f64>(tick) <= now; };
    while (!sounds_.empty() && due(sounds_.front().tick)) {
        const replication::NetSound& sound = sounds_.front();
        if (audio_ != nullptr) {
            (void)audio_->play_at(
                sound.sound, sound.position,
                audio::OneShotParams{.bus = static_cast<audio::AudioBus>(
                                         std::min<u32>(sound.bus, audio::bus_count - 1)),
                                     .volume = sound.volume,
                                     .pitch = sound.pitch});
        }
        sounds_.pop_front();
    }
    while (!events_.empty() && due(events_.front().tick)) {
        const replication::NetEvent& event = events_.front();
        const u64 local = client_.mirror().local_id(event.entity);
        if (local == 0) {
            if (now < static_cast<f64>(event.tick) + event_patience) {
                // Reihenfolge bleibt: Spätere warten mit.
                break;
            }
            ++event_stats_.dropped;
        } else if (scripts_ != nullptr) {
            scripts_->deliver_net_event(local, event.name, event.value);
            ++event_stats_.delivered;
        }
        events_.pop_front();
    }
}

void NetClient::send_game(std::span<const std::byte> data) {
    if (ready()) {
        (void)client_.send(data, net::Delivery::Unreliable);
    }
}

void NetClient::send_command(const input::ActionState& actions) {
    if (!ready()) {
        return;
    }
    const input::ActionMap& map = actions.map();
    replication::Command command{.number = next_command_++,
                                 .yaw = 0.0f,
                                 .pitch = 0.0f,
                                 .actions = std::vector<input::ActionValue>(
                                     actions.values().begin(), actions.values().end())};
    if (const auto look = map.find("look"); look && *look < command.actions.size()) {
        yaw_ -= command.actions[*look].x * 0.0025f;
        pitch_ = std::clamp(pitch_ - command.actions[*look].y * 0.0025f, -1.55f, 1.55f);
        command.actions[*look] = {};
    }
    command.yaw = yaw_;
    command.pitch = pitch_;
    recent_.push_back(std::move(command));
    while (recent_.size() > replication::commands_per_message) {
        recent_.erase(recent_.begin());
    }
    send_game(replication::encode_commands(map.hash(), recent_));
}

std::string NetClient::report() const {
    const replication::ClientStats stats = client_.stats();
    return std::format(
        "Network: ping {} ms, loss {}, {} snapshots/s with {:.1f} KB/s (last {} B, at most {} "
        "B), received {:.1f} KB/s, sent {:.1f} KB/s; {} entities, buffer {:.1f} ticks, {} "
        "interpolated, {} without baseline, {} late; events {} ({} delivered, {} discarded), "
        "sounds {}; terrain {:.1f} KB{}",
        stats.ping_ms,
        stats.loss >= 0.0f ? std::format("{:.1f} %", stats.loss * 100.0f) : std::string{"?"},
        stats.snapshots_per_second, static_cast<f64>(stats.snapshot_bytes_per_second) / 1024.0,
        stats.last_snapshot_bytes, stats.largest_snapshot_bytes,
        stats.receive_bytes_per_second / 1024.0f, stats.send_bytes_per_second / 1024.0f,
        client_.mirror().entity_count(), stats.mirror.buffer_ticks, stats.mirror.interpolated,
        stats.mirror.missing_base, stats.mirror.stale, event_stats_.received,
        event_stats_.delivered, event_stats_.dropped, event_stats_.sounds,
        static_cast<f64>(terrain_bytes()) / 1024.0,
        apply_terrain_
            ? std::format(" in {} chunks, surroundings {}, brushes {} pending, {} confirmed, "
                          "{} differing, {} expired",
                          terrain_.stats().chunks, terrain_.complete() ? "complete" : "missing",
                          terrain_.stats().predicted, terrain_.stats().confirmed,
                          terrain_.stats().mismatched, terrain_.stats().expired)
            : std::string{});
}

} // namespace ngine::game
