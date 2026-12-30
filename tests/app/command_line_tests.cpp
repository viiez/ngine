#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import ngine.core;
import ngine.math;
import app.command_line;
import app.model_scene;

using namespace ngine;

namespace {

std::vector<std::string> parse(const app::CommandLine& cli, std::vector<std::string_view> args) {
    args.insert(args.begin(), "program");
    return cli.parse(std::span<const std::string_view>{args});
}

} // namespace

TEST_CASE("parse_number accepts only whole numbers", "[app]") {
    CHECK(app::parse_number<u32>("42") == 42u);
    CHECK_FALSE(app::parse_number<u32>("42x").has_value());
    CHECK_FALSE(app::parse_number<u32>("").has_value());
    CHECK_FALSE(app::parse_number<u32>("-1").has_value());
    CHECK(app::parse_number<f32>("2.5") == 2.5f);
    CHECK(app::parse_number<u16>("27020") == u16{27020});
    CHECK_FALSE(app::parse_number<u16>("70000").has_value());
}

TEST_CASE("CommandLine reads flags and values", "[app]") {
    bool headless = false;
    bool vsync = true;
    u32 seed = 1;
    std::optional<std::string> scene;
    std::optional<u64> frames;
    app::CommandLine cli;
    cli.flag("--headless", headless);
    cli.flag("--no-vsync", vsync, false);
    cli.value("--seed", seed);
    cli.value("--scene", scene);
    cli.value("--frames", frames);

    const auto problems = parse(
        cli, {"--headless", "--seed", "7", "--no-vsync", "--scene", "a b.json", "--frames", "300"});
    CHECK(problems.empty());
    CHECK(headless);
    CHECK_FALSE(vsync);
    CHECK(seed == 7);
    CHECK(scene == "a b.json");
    CHECK(frames == u64{300});
}

TEST_CASE("CommandLine sets the log level", "[app]") {
    const log::Level before = log::level();
    app::CommandLine cli;
    cli.log_level();
    CHECK(parse(cli, {"--log-level", "debug"}).empty());
    CHECK(log::level() == log::Level::Debug);
    CHECK(parse(cli, {"--log-level", "loud"}).size() == 1);
    CHECK(log::level() == log::Level::Debug);
    log::set_level(before);
}

TEST_CASE("CommandLine reports unknown options and bad values", "[app]") {
    u32 seed = 1;
    std::optional<std::string> scene;
    app::CommandLine cli;
    cli.value("--seed", seed);
    cli.value("--scene", scene);

    const auto problems = parse(cli, {"--seed", "abc", "--does-not-exist", "--scene"});
    REQUIRE(problems.size() == 3);
    CHECK(problems[0] == "Invalid value for --seed: abc");
    CHECK(problems[1] == "Unknown option: --does-not-exist");
    CHECK(problems[2] == "--scene expects a value");
    // Ungültige Werte lassen das Ziel, wie es war.
    CHECK(seed == 1);
    CHECK_FALSE(scene.has_value());
}

TEST_CASE("CommandLine optional values take the next argument only if it fits", "[app]") {
    std::optional<double> flight;
    bool headless = false;
    app::CommandLine cli;
    cli.optional_value("--flight", flight, 4000.0);
    cli.flag("--headless", headless);

    CHECK(parse(cli, {"--flight", "--headless"}).empty());
    CHECK(flight == 4000.0);
    CHECK(headless);

    flight.reset();
    CHECK(parse(cli, {"--flight", "250"}).empty());
    CHECK(flight == 250.0);
}

TEST_CASE("CommandLine passes several values to a handler", "[app]") {
    u32 lag = 0;
    f32 loss = 0.0f;
    app::CommandLine cli;
    cli.values("--net-sim", 2, [&](std::span<const std::string_view> values) {
        const auto a = app::parse_number<u32>(values[0]);
        const auto b = app::parse_number<f32>(values[1]);
        if (!a || !b) {
            return false;
        }
        lag = *a;
        loss = *b;
        return true;
    });
    CHECK(parse(cli, {"--net-sim", "150", "5"}).empty());
    CHECK(lag == 150);
    CHECK(loss == 5.0f);
    CHECK(parse(cli, {"--net-sim", "150"}) ==
          std::vector<std::string>{"--net-sim expects 2 values"});
}

TEST_CASE("FreeCamera flies along its view and clamps the pitch", "[app]") {
    app::FreeCamera camera{.position = {1.0, 2.0, 3.0}, .yaw = 0.0f, .pitch = 0.0f, .speed = 2.0f};
    // Vorwärts blickt die Kamera entlang -z.
    camera.update(0.5f, {.forward = 1.0f});
    CHECK(camera.position.x == Catch::Approx(1.0));
    CHECK(camera.position.z == Catch::Approx(2.0));
    // Shift: viermal so schnell; diagonal mit Tastatur nicht schneller als geradeaus.
    camera.update(0.5f, {.forward = 1.0f, .right = 1.0f, .fast = true});
    const math::DVec3 moved = camera.position - math::DVec3{1.0, 2.0, 2.0};
    CHECK(math::length(moved) == Catch::Approx(4.0));

    camera.update(0.0f, {.look_y = 10000.0f});
    CHECK(camera.pitch == Catch::Approx(-1.5f));

    camera.look_along(math::normalize(math::Vec3{1.0f, 0.0f, 0.0f}));
    const math::Vec3 forward = camera.rotation() * math::Vec3{0.0f, 0.0f, -1.0f};
    CHECK(forward.x == Catch::Approx(1.0f));
    CHECK(forward.y == Catch::Approx(0.0f).margin(1e-6));
}
