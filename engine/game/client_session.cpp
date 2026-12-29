module;

#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

module ngine.game;

import ngine.core;
import ngine.animation;
import ngine.input;
import ngine.net;
import ngine.physics;
import ngine.replication;

namespace ngine::game {

std::expected<std::unique_ptr<ClientSession>, std::string>
ClientSession::connect(GameWorld& game, input::ActionState& actions, std::string_view address) {
    std::unique_ptr<ClientSession> session{new ClientSession{game, actions}};
    auto net = NetClient::connect(game.world(), *session->schema_, address);
    if (!net) {
        return std::unexpected(net.error());
    }
    session->adopt(std::move(*net));
    return session;
}

std::expected<std::unique_ptr<ClientSession>, std::string>
ClientSession::connect_local(GameWorld& game, input::ActionState& actions, net::Transport& server) {
    std::unique_ptr<ClientSession> session{new ClientSession{game, actions}};
    auto net = NetClient::connect_local(game.world(), *session->schema_, server);
    if (!net) {
        return std::unexpected(net.error());
    }
    session->adopt(std::move(*net));
    return session;
}

ClientSession::ClientSession(GameWorld& game, input::ActionState& actions)
    : game_{&game}, actions_{&actions} {
    replication::register_types(game.types());
    schema_ = std::make_unique<replication::Schema>(game.types());
}

ClientSession::~ClientSession() {
    if (net_ == nullptr) {
        return;
    }
    net_->disconnect();
    prediction_.reset();
    game_->physics().set_remote(false);
    game_->animation().set_parameter_sync(animation::ParameterSync::None);
    game_->set_clock(true);
}

void ClientSession::adopt(std::unique_ptr<NetClient> net) {
    net_ = std::move(net);
    net_->set_scripts(game_->scripts());
    // Der Server zählt die Tageszeit und steuert die Automaten fremder Figuren.
    game_->set_clock(false);
    game_->animation().set_parameter_sync(animation::ParameterSync::Follow);
    // Stellt die Physik auf fremde Körper um.
    prediction_ = std::make_unique<PlayerPrediction>(
        *game_, *actions_,
        [client = net_.get()](std::span<const std::byte> data) { client->send_game(data); });
    prediction_->set_terrain(&net_->terrain());
}

std::expected<void, std::string> ClientSession::receive(f64 dt) {
    if (auto polled = net_->poll(); !polled) {
        return polled;
    }
    if (net_->disconnected()) {
        return std::unexpected("no connection to the server");
    }
    replication::Mirror& mirror = net_->client().mirror();
    prediction_->set_figure(net_->figure(), net_->figure_on_server(), mirror);
    for (const replication::OwnerState& owner : net_->owner_states()) {
        prediction_->handle_owner(owner);
    }
    mirror.interpolate(dt);
    net_->deliver();
    return {};
}

void ClientSession::simulate(f32 dt, const std::function<void()>& world) {
    prediction_->look(*actions_);
    world();
    prediction_->update(dt);
}

f64 ClientSession::server_time() const noexcept {
    return net_->client().mirror().render_tick() / replication::snapshot_rate;
}

} // namespace ngine::game
