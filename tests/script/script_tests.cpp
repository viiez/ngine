#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

import ngine.core;
import ngine.asset;
import ngine.filesystem;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.reflect;
import ngine.world;
import ngine.scene;
import ngine.physics;
import ngine.audio;
import ngine.animation;
import ngine.platform;
import ngine.render;
import ngine.script;

// Diese Tests brauchen das .NET-SDK beim Bauen und .NET 10 zur Laufzeit. Fehlt beides, werden
// sie übersprungen; ist NGINE_REQUIRE_DOTNET gesetzt (CI), schlagen sie stattdessen fehl.

using namespace ngine;

namespace {

bool dotnet_required() {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* value = std::getenv("NGINE_REQUIRE_DOTNET");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    return value != nullptr && *value != '\0';
}

// Die Assemblies liegen im Ordner „dotnet“ neben dem Testprogramm (TD-12); ohne .NET-SDK gibt es
// keine.
const std::string& dotnet_directory() {
    static const std::string directory = [] {
#ifdef NGINE_WITH_DOTNET
        if (auto exe = filesystem::executable_dir()) {
            return filesystem::join(*exe, "dotnet");
        }
#endif
        return std::string{};
    }();
    return directory;
}

// Sammelt Logzeilen, um zu prüfen, dass C# über die Engine schreibt.
class CaptureSink final : public log::Sink {
public:
    void write(const log::Record& record) override {
        const std::scoped_lock lock{mutex_};
        lines_.emplace_back(record.message);
    }
    [[nodiscard]] bool contains(const std::string& text) {
        const std::scoped_lock lock{mutex_};
        for (const auto& line : lines_) {
            if (line.find(text) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

private:
    std::mutex mutex_;
    std::vector<std::string> lines_;
};

std::shared_ptr<CaptureSink> capture() {
    static const auto sink = [] {
        auto s = std::make_shared<CaptureSink>();
        log::add_sink(s);
        return s;
    }();
    return sink;
}

// .NET lässt sich im Prozess nur einmal starten; alle Tests teilen sich eine Laufzeit. Sie entsteht
// beim ersten Aufruf mit dynamischer Initialisierung: create() legt die statischen Kontexte der
// Engine vorher an, also baut das Programm die Laufzeit beim Beenden vor ihnen ab.
script::ScriptRuntime& runtime() {
    // Andere Tests (log_tests) ersetzen die Sinks; vor jedem Test wieder anhängen.
    log::remove_sink(capture());
    log::add_sink(capture());
    if (dotnet_directory().empty()) {
        if (dotnet_required()) {
            FAIL("Built without the .NET SDK (NGINE_WITH_DOTNET=OFF)");
        }
        SKIP("Built without the .NET SDK");
    }
    static const auto created = script::ScriptRuntime::create({.assembly_dir = dotnet_directory()});
    if (!created) {
        if (dotnet_required()) {
            FAIL(".NET runtime does not start: " + created.error());
        }
        SKIP(".NET runtime does not start: " + created.error());
    }
    return **created;
}

std::string test_scripts() {
    return dotnet_directory() + "/Tests.Scripts.dll";
}

} // namespace

TEST_CASE("C++ calls C# and gets the result", "[script]") {
    auto& rt = runtime();
    CHECK(rt.add(2, 3) == 5);
    CHECK(rt.add(-7, 7) == 0);
    CHECK(capture()->contains("C# runtime ready"));
}

TEST_CASE("There is only one runtime per process", "[script]") {
    (void)runtime();
    const auto second = script::ScriptRuntime::create({.assembly_dir = dotnet_directory()});
    REQUIRE_FALSE(second);
    CHECK(second.error().find("already") != std::string::npos);
}

TEST_CASE("Scripts load, log, change data and unload again", "[script]") {
    auto& rt = runtime();
    const auto count = rt.load_scripts(test_scripts());
    REQUIRE(count);
    // Greeter und Mover (D2), Bumper, Spawner, Spinner und Taenzer (Skript-Komponenten), nicht die
    // abstrakte Klasse.
    CHECK(*count == 6);

    REQUIRE(rt.start());
    CHECK(capture()->contains("Hello from C#"));

    std::vector<script::Position> positions(3);
    REQUIRE(rt.update(0.5f, positions));
    REQUIRE(rt.update(0.5f, positions));
    CHECK(positions[0].y == 1.0f);
    CHECK(positions[2].x == 4.0f);
    CHECK(positions[2].z == 0.0f);

    const auto unloaded = rt.unload_scripts();
    REQUIRE(unloaded);
    CHECK(*unloaded); // Der Kontext ist wirklich frei (Voraussetzung für Hot Reload)
    CHECK(capture()->contains("Goodbye from C#"));

    // Neu laden wie beim Hot Reload.
    const auto again = rt.load_scripts(test_scripts());
    REQUIRE(again);
    CHECK(*again == 6);
    REQUIRE(rt.unload_scripts());
}

TEST_CASE("Missing script assembly reports an error", "[script]") {
    auto& rt = runtime();
    const auto result = rt.load_scripts(dotnet_directory() + "/Does.Not.Exist.dll");
    CHECK_FALSE(result);
    // Danach lassen sich weiter Skripte laden.
    REQUIRE(rt.load_scripts(test_scripts()));
    REQUIRE(rt.unload_scripts());
}

TEST_CASE("Calls between C++ and C# are cheap", "[script]") {
    auto& rt = runtime();
    const f64 to_managed = rt.measure_calls_to_managed(100'000);
    const f64 to_native = rt.measure_calls_to_native(100'000);
    INFO("C++ -> C#: " << to_managed << " ns, C# -> C++: " << to_native << " ns");
    CHECK(to_managed > 0.0);
    CHECK(to_native > 0.0);
    // Großzügige Grenze, auch für Debug-Builds unter Last: ein Aufruf unter einer Mikrosekunde.
    CHECK(to_managed < 1000.0);
    CHECK(to_native < 1000.0);
}

namespace {

struct BindingSample {
    f32 speed = 2.5f;
    bool active = true;
    std::string label;
    math::Vec3 offset{0.0f, 1.0f, 0.0f};
    u8 mode = 3;
};

enum class BindingMode : u8 { Off, On };

void register_engine_types(reflect::TypeRegistry& types) {
    scene::register_types(types);
    physics::register_types(types);
    render::register_types(types);
    audio::register_types(types);
    animation::register_types(types);
}

// Kurzer Ton im Speicher als Klang für die Tests mit Audio (R4.5).
audio::Sound test_sound() {
    auto data = std::make_shared<audio::SoundData>();
    data->channels = 1;
    data->sample_rate = 48000;
    data->samples.assign(4800, 0.25f);
    audio::Sound sound;
    sound.info = {.channels = 1, .sample_rate = 48000, .frames = 4800};
    sound.data = std::move(data);
    return sound;
}

} // namespace

TEST_CASE("Bindings mirror the reflection layout with C++ defaults", "[script]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    types.add<BindingMode>("BindingMode")
        .value("Off", BindingMode::Off)
        .value("On", BindingMode::On);
    types.add<BindingSample>("BindingSample")
        .field("speed", &BindingSample::speed)
        .field("active", &BindingSample::active)
        .field("label", &BindingSample::label)
        .field("offset", &BindingSample::offset)
        .field("mode", &BindingSample::mode);
    const std::string source = script::generate_bindings(types);
    INFO(source);
    CHECK(source.find("public enum BindingMode : byte") != std::string::npos);
    CHECK(source.find("On = 1,") != std::string::npos);
    CHECK(source.find(std::format("[StructLayout(LayoutKind.Explicit, Size = {})]\npublic struct "
                                  "BindingSample : IComponent",
                                  sizeof(BindingSample))) != std::string::npos);
    CHECK(source.find(std::format("[FieldOffset({})] public float Speed;",
                                  offsetof(BindingSample, speed))) != std::string::npos);
    CHECK(source.find(std::format("[FieldOffset({})] public Vec3 Offset;",
                                  offsetof(BindingSample, offset))) != std::string::npos);
    CHECK(source.find("public byte Mode;") != std::string::npos);
    // Texte fehlen im Struct; der Typ ist nicht trivial.
    CHECK(source.find("public string") == std::string::npos);
    CHECK(source.find("Label") == std::string::npos);
    // Standardwerte aus C++.
    CHECK(source.find("Speed = 2.5f;") != std::string::npos);
    CHECK(source.find("Active = true;") != std::string::npos);
    CHECK(source.find("Offset.Y = 1f;") != std::string::npos);
    CHECK(source.find("Mode = (byte)3UL;") != std::string::npos);
    // Mathe-Typen bringt NGine.Scripting mit; ihre Anordnung wird trotzdem gemeldet.
    CHECK(source.find("public struct Vec3") == std::string::npos);
    CHECK(source.find("w.Type(\"Vec3\"") != std::string::npos);
    CHECK(source.find("public struct Transform : IComponent") != std::string::npos);

    // Mit einer Basis entstehen nur die neuen Typen.
    reflect::TypeRegistry base;
    scene::register_types(base);
    const std::string app = script::generate_bindings(types, {.name_space = "Game", .base = &base});
    CHECK(app.find("namespace Game;") != std::string::npos);
    CHECK(app.find("using NGine;") != std::string::npos);
    CHECK(app.find("public struct BindingSample") != std::string::npos);
    CHECK(app.find("public struct Transform") == std::string::npos);
}

TEST_CASE("C# reads and changes the world without copies", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    // Die erzeugten Structs passen Byte für Byte zur Reflection, und keiner fehlt.
    const auto verified = rt.verify_bindings(types, true);
    INFO((verified ? std::string{} : verified.error()));
    REQUIRE(verified);

    world::World w{types};
    world::Entity first = w.create("First");
    first.set(world::Transform{});
    w.create("Second").set(world::Transform{.position = {1.0, 0.0, 0.0}});
    REQUIRE(rt.load_scripts(test_scripts()));
    rt.bind_world(&w);

    REQUIRE(rt.invoke("Tests.Scripts.WorldTests.MoveAll"));
    CHECK(first.get<world::Transform>()->position.x == 1.0);
    CHECK(w.entity(w.entity_ids().back()).get<world::Transform>()->position.x == 2.0);
    CHECK(capture()->contains("WorldTests: moved 2 entities"));

    REQUIRE(rt.invoke("Tests.Scripts.WorldTests.EditOne"));
    CHECK(first.get<world::Transform>()->scale.x == 2.0f);
    CHECK(capture()->contains("WorldTests: name First"));
    // Neue Komponenten und Entities erst nach dem Befehlspuffer.
    CHECK_FALSE(first.has<physics::RigidBody>());
    const usize before = w.entity_count();
    rt.apply_commands();
    REQUIRE(first.has<physics::RigidBody>());
    CHECK(first.get<physics::RigidBody>()->mass == 5.0f);
    // Felder, die C# nicht setzt, haben die Standardwerte aus C++.
    CHECK(first.get<physics::RigidBody>()->friction == 0.5f);
    CHECK(first.get<physics::RigidBody>()->allow_sleep);
    CHECK(w.entity_count() == before + 1);
    world::Entity created{};
    w.each<const world::Name>([&](world::Entity e, const world::Name& name) {
        if (name.value == "FromCSharp") {
            created = e;
        }
    });
    REQUIRE(created);
    CHECK(created.parent() == first);
    CHECK(created.get<world::Transform>()->position.z == 9.0);
    CHECK(created.get<world::Transform>()->rotation.w == 1.0f);

    REQUIRE(rt.invoke("Tests.Scripts.WorldTests.RemoveBodies"));
    CHECK(first.get<physics::RigidBody>()->mass == 6.0f);
    rt.apply_commands();
    CHECK_FALSE(first.has<physics::RigidBody>());

    // Fehler im Skript und unbekannte Methoden melden sich, statt abzustürzen.
    CHECK_FALSE(rt.invoke("Tests.Scripts.WorldTests.Throws"));
    CHECK(capture()->contains("On purpose"));
    CHECK_FALSE(rt.invoke("Tests.Scripts.WorldTests.DoesNotExist"));

    rt.bind_world(nullptr);
    REQUIRE(rt.unload_scripts());
}

TEST_CASE("Scripts reach the world only from the engine thread", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    world::World w{types};
    world::Entity first = w.create("First");
    first.set(world::Transform{});
    REQUIRE(rt.load_scripts(test_scripts()));
    rt.bind_world(&w);

    REQUIRE(rt.invoke("Tests.Scripts.WorldTests.UseEngineFromTask"));
    CHECK(capture()->contains("WorldTests: refused 6 of 6 uses from a task"));

    // Der Fehler nach dem await gehört zu keinem Aufruf mehr: Er steht im Log, statt den Prozess
    // zu beenden.
    REQUIRE(rt.invoke("Tests.Scripts.WorldTests.MoveAfterAwait"));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (!capture()->contains("can only be used from its own thread") &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(capture()->contains("WorldTests: continued after await"));
    CHECK(capture()->contains("can only be used from its own thread"));

    rt.apply_commands();
    CHECK(first.alive());
    CHECK(first.get<world::Transform>()->position.x == 0.0);
    CHECK(w.entity_count() == 1);

    rt.bind_world(nullptr);
    REQUIRE(rt.unload_scripts());
}

namespace {

template <typename T>
T& field(void* data, const reflect::TypeInfo& type, std::string_view name) {
    const reflect::Field* f = type.find_field(name);
    REQUIRE(f != nullptr);
    return *reinterpret_cast<T*>(static_cast<std::byte*>(data) + f->offset);
}

} // namespace

TEST_CASE("Script classes become components with fields and a life cycle", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    rt.use_types(&types);
    REQUIRE(rt.load_scripts(test_scripts()));

    // Jede Skript-Klasse ist ein Typ der Registry, sortiert nach Namen.
    REQUIRE(rt.script_types().size() == 4);
    CHECK(rt.script_types()[0]->name == "Bumper");
    CHECK(rt.script_types()[1]->name == "Spawner");
    CHECK(rt.script_types()[2]->name == "Spinner");
    CHECK(rt.script_types()[3]->name == "Walker");
    const reflect::TypeInfo* spinner = types.find("Spinner");
    REQUIRE(spinner != nullptr);
    CHECK(spinner->fields.size() == 5); // ohne privates Feld
    CHECK(spinner->find_field("Speed")->range->max == 10.0);
    CHECK(spinner->find_field("Tint")->hint == reflect::Hint::Color);
    CHECK(spinner->find_field("Motion")->type == types.find("MotionType"));
    // Standardwerte aus den Feldinitialisierern in C#.
    void* prototype = reflect::TypeRegistry::composite_prototype(*spinner);
    CHECK(field<f32>(prototype, *spinner, "Speed") == 2.0f);
    CHECK(field<std::string>(prototype, *spinner, "Label") == "Spinner");
    CHECK(field<math::Vec3>(prototype, *spinner, "Tint").y == 0.5f);
    CHECK(field<physics::MotionType>(prototype, *spinner, "Motion") ==
          physics::MotionType::Kinematic);

    world::World w{types};
    world::Entity entity = w.create("Spinner");
    entity.set(world::Transform{});
    const world::ComponentId spinner_id = w.component(*spinner);
    field<std::string>(w.ensure(entity.id(), spinner_id), *spinner, "Label") = "First";
    world::Entity spawner = w.create("Spawner");
    (void)w.ensure(spawner.id(), w.component(*types.find("Spawner")));
    spawner.set(world::Transform{});
    rt.bind_world(&w);

    // OnValidate (außerhalb des Spiels) läuft auf frischen Instanzen, ohne Start.
    const usize before = w.entity_count();
    rt.validate();
    CHECK(spawner.get<world::Transform>()->scale.x == 2.0f);
    CHECK(w.entity_count() == before);
    CHECK(entity.get<world::Transform>()->position.x == 0.0);

    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.5f));
    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.5f));
    REQUIRE(rt.run(script::ScriptPhase::Frame, 0.016f));
    CHECK(entity.get<world::Transform>()->position.x == 2.0);
    // Start hat über den Befehlspuffer Entities angelegt.
    CHECK(w.entity_count() == before + 2);
    // Öffentliche Felder kommen erst auf Wunsch in die Komponente.
    CHECK(field<i32>(w.get_mut(entity.id(), spinner_id), *spinner, "Calls") == 0);
    rt.store_fields();
    CHECK(field<i32>(w.get_mut(entity.id(), spinner_id), *spinner, "Calls") == 1102);
    // Werte aus der Komponente zurück ins Skript (Inspector, Undo).
    field<f32>(w.get_mut(entity.id(), spinner_id), *spinner, "Speed") = 0.0f;
    rt.load_fields();
    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.5f));
    CHECK(entity.get<world::Transform>()->position.x == 2.0);

    // Szenen speichern Skripte wie Komponenten.
    rt.store_fields();
    const std::string scene = scene::save_scene(w);
    CHECK(scene.find("\"Spinner\"") != std::string::npos);
    CHECK(scene.find("\"Label\": \"First\"") != std::string::npos);

    // Komponente weg: Stop, privater Zustand bleibt bis dahin.
    w.remove(entity.id(), spinner_id);
    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.5f));
    CHECK(capture()->contains("Spinner First stops after 1103 calls (0)"));

    // Neu laden mit gleichen Feldern behält die Typen.
    rt.bind_world(nullptr);
    const auto unloaded = rt.unload_scripts();
    REQUIRE(unloaded);
    CHECK(*unloaded); // Auch mit Skript-Komponenten wird der Kontext frei.
    REQUIRE(rt.load_scripts(test_scripts()));
    CHECK(types.find("Spinner") == spinner);

    REQUIRE(rt.unload_scripts());
    rt.use_types(nullptr);
}

TEST_CASE("Scripts read input, query physics and get physics events", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    rt.use_types(&types);
    REQUIRE(rt.load_scripts(test_scripts()));

    // Eingabe: Aktionen aus dem ActionState des Spiels.
    input::ActionState actions{input::ActionMap::standard()};
    actions.begin_frame();
    actions.handle(platform::Event{platform::event::KeyPressed{platform::Key::Space}});
    actions.handle(platform::Event{platform::event::KeyPressed{platform::Key::D}});
    actions.end_frame(0.016f);
    CHECK_FALSE(rt.invoke("Tests.Scripts.GameTests.CheckInput")); // ohne Eingabe nichts gedrückt
    rt.bind_input(&actions);
    REQUIRE(rt.invoke("Tests.Scripts.GameTests.CheckInput"));
    CHECK(capture()->contains("GameTests: move 1"));

    // Physik: Abfragen wie in C++.
    world::World w{types};
    world::Entity box = w.create("Crate");
    box.set(world::Transform{.position = {0.0, 1.0, -5.0}})
        .set(physics::RigidBody{.motion = physics::MotionType::Static})
        .set(physics::Collider{.shape = physics::ShapeType::Box});
    world::Entity ball = w.create("Ball");
    ball.set(world::Transform{.position = {5.0, 1.0, 0.0}});
    (void)w.ensure(ball.id(), w.component(*types.find("Bumper")));
    jobs::JobSystem jobs{{.worker_count = 1}};
    physics::PhysicsWorld physics{w, jobs};
    physics.sync();
    events::EventBus bus;
    rt.bind_world(&w);
    rt.bind_physics(&physics, &bus);
    REQUIRE(rt.invoke("Tests.Scripts.GameTests.CheckPhysics"));
    CHECK(
        capture()->contains("GameTests: hit Crate at 4.50, without False, sphere 4.00, overlap 1"));

    // Ereignisse: gesammelt und vor FixedUpdate an die Skripte der beteiligten Entities.
    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.02f)); // Start
    bus.publish(physics::ContactBegan{.a = box.id(), .b = ball.id(), .normal = {0.0f, 1.0f, 0.0f}});
    bus.publish(physics::TriggerEntered{.sensor = box.id(), .other = ball.id()});
    bus.publish(physics::TriggerEntered{.sensor = ball.id(), .other = box.id()});
    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.02f));
    rt.store_fields();
    const reflect::TypeInfo* bumper = types.find("Bumper");
    void* data = w.get_mut(ball.id(), w.component(*bumper));
    CHECK(field<i32>(data, *bumper, "Touches") == 1);
    CHECK(field<i32>(data, *bumper, "Triggers") == 2);
    CHECK(field<f32>(data, *bumper, "LastNormalY") == -1.0f); // vom Skript zum anderen Körper
    // Ohne Bus kommen keine Ereignisse mehr an.
    rt.bind_physics(nullptr);
    bus.publish(physics::TriggerEntered{.sensor = box.id(), .other = ball.id()});
    REQUIRE(rt.run(script::ScriptPhase::Fixed, 0.02f));
    rt.store_fields();
    CHECK(field<i32>(w.get_mut(ball.id(), w.component(*bumper)), *bumper, "Triggers") == 2);

    rt.bind_input(nullptr);
    rt.bind_world(nullptr);
    REQUIRE(rt.unload_scripts());
    rt.use_types(nullptr);
}

TEST_CASE("Scripts play sounds and change bus volumes", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    rt.use_types(&types);
    REQUIRE(rt.load_scripts(test_scripts()));

    audio::AudioEngine engine{{.mode = audio::DeviceMode::Manual}};
    asset::ResourceManager resources;
    static_cast<void>(resources.add(4242, test_sound()));
    audio::AudioSystem system{engine, resources};
    world::TerrainMaterials materials = world::standard_terrain_materials();
    materials.materials[1].footstep_sounds = 777;
    // Ohne Audio tut nichts etwas, und es gibt keine Schritte.
    REQUIRE(rt.invoke("Tests.Scripts.GameTests.CheckAudio"));
    CHECK(capture()->contains("GameTests: sound False False, effects 0.00, footsteps 0"));

    rt.bind_audio(&system, &engine, &materials);
    REQUIRE(rt.invoke("Tests.Scripts.GameTests.CheckAudio"));
    CHECK(capture()->contains("GameTests: sound True True, effects 0.25, footsteps 777"));
    CHECK(engine.bus_volume(audio::AudioBus::Effects) == 0.25f);
    world::World w{types};
    system.update(w, 1.0 / 60.0);
    CHECK(system.stats().one_shots == 2);
    REQUIRE(engine.manual_device() != nullptr);
    engine.manual_device()->render(1024);
    CHECK(engine.stats().mixer.active == 2);

    rt.bind_audio(nullptr, nullptr);
    REQUIRE(rt.unload_scripts());
    rt.use_types(nullptr);
}

TEST_CASE("Scripts drive an animator and get its clip events", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    rt.use_types(&types);
    REQUIRE(rt.load_scripts(test_scripts()));

    // Ein Knoten, ein Clip von einer Sekunde; der Automat geht ab Tempo 0,5 von Stehen zu Gehen,
    // und Gehen meldet zur Hälfte „Fuss“.
    asset::Model model;
    model.nodes.push_back({.name = "Root"});
    model.roots = {0};
    asset::Animation clip;
    clip.name = "Sway";
    clip.duration = 1.0f;
    clip.channels.push_back({.node = 0,
                             .path = asset::AnimationPath::Translation,
                             .interpolation = asset::Interpolation::Linear,
                             .times = {0.0f, 1.0f},
                             .values = {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}});
    model.animations.push_back(clip);
    auto rig = animation::make_rig(model);
    REQUIRE(rig);
    auto graph = animation::parse_anim_graph(R"({
      "format": "ngine.animgraph", "version": 1, "model": 31, "initial": "Idle",
      "parameters": [ { "name": "Speed", "type": "float", "value": 0 } ],
      "states": [ { "name": "Idle", "clip": "Sway" },
                  { "name": "Walk", "clip": "Sway",
                    "events": [ { "time": 0.5, "name": "Foot" } ] } ],
      "transitions": [ { "from": "Idle", "to": "Walk", "duration": 0.1,
                         "conditions": [ { "parameter": "Speed", "op": "gt", "value": 0.5 } ] } ] })");
    REQUIRE(graph);
    asset::ResourceManager resources;
    resources.add<animation::Rig>(31, *rig);
    resources.add<animation::AnimGraph>(32, *graph);

    world::World w{types};
    world::Entity dancer = w.create("Figure");
    dancer.set(world::Transform{});
    const reflect::TypeInfo* type = types.find("Walker");
    REQUIRE(type != nullptr);
    (void)w.ensure(dancer.id(), w.component(*type));
    world::Entity body = w.create("Mannequin");
    body.set(world::Transform{}).set(animation::Animator{.graph = 32}).set_parent(dancer);

    events::EventBus bus;
    animation::AnimationSystem system{resources};
    system.set_events(&bus);
    system.set_rendering(false);
    rt.bind_world(&w);
    rt.bind_physics(nullptr, &bus);
    rt.bind_animation(&system);
    // Zwei Sekunden: Update setzt Tempo, das System spielt danach (Phase::Late), Ereignisse kommen
    // vor dem nächsten Update an.
    for (int frame = 0; frame < 120; ++frame) {
        REQUIRE(rt.run(script::ScriptPhase::Frame, 1.0f / 60.0f));
        system.update(w, 1.0 / 60.0);
    }
    CHECK(system.state(body.id()) == "Walk");
    rt.store_fields();
    void* data = w.get_mut(dancer.id(), w.component(*type));
    CHECK(field<i32>(data, *type, "Walking") == 1);
    CHECK(field<i32>(data, *type, "Unknown") == 0);
    CHECK(field<i32>(data, *type, "Events") >= 1);
    CHECK(field<i32>(data, *type, "Events") <= 2);

    rt.bind_animation(nullptr);
    rt.bind_physics(nullptr);
    rt.bind_world(nullptr);
    REQUIRE(rt.unload_scripts());
    rt.use_types(nullptr);
}

TEST_CASE("Script values from a scene loaded before the scripts are kept and adopted", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    world::World w{types};
    // Szene vor den Skripten (Editor startet, Bau läuft noch): Werte bleiben als JSON.
    REQUIRE(scene::load_scene(w, R"({
        "format": "ngine.scene", "version": 1,
        "entities": [ {"id": 1, "components": {
            "Name": {"value": "Old"}, "Spinner": {"Speed": 5, "Label": "From the scene"} } } ]
    })"));
    rt.bind_world(&w);
    rt.use_types(&types);
    REQUIRE(rt.load_scripts(test_scripts()));
    const reflect::TypeInfo* spinner = types.find("Spinner");
    REQUIRE(spinner != nullptr);
    usize found = 0;
    w.each<const world::Name>([&](world::Entity e, const world::Name&) {
        void* data = w.get_mut(e.id(), w.component(*spinner));
        REQUIRE(data != nullptr);
        CHECK(field<f32>(data, *spinner, "Speed") == 5.0f);
        CHECK(field<std::string>(data, *spinner, "Label") == "From the scene");
        CHECK(field<i32>(data, *spinner, "Calls") == 0); // Standardwert für Fehlendes
        CHECK_FALSE(e.has<scene::UnknownComponents>());
        ++found;
    });
    CHECK(found == 1);

    rt.bind_world(nullptr);
    REQUIRE(rt.unload_scripts());
    rt.use_types(nullptr);
}

TEST_CASE("Compiler messages become diagnostics with file and line", "[script]") {
    const std::string output =
        "/game/Lantern.cs(12,5): error CS1002: ; expected [/game/Scripts.csproj]\n"
        "/game/Lantern.cs(12,5): error CS1002: ; expected [/game/Scripts.csproj]\n"
        "C:\\game\\Door.cs(3,17): warning CS0168: Die Variable \"x\" ist deklariert, wird aber nie "
        "verwendet. [C:\\game\\Scripts.csproj]\n"
        "MSBUILD : error MSB1009: Projektdatei ist nicht vorhanden.\n"
        "Erstellen erfolgreich.\n";
    const auto diagnostics = script::parse_diagnostics(output);
    REQUIRE(diagnostics.size() == 3);
    CHECK(diagnostics[0].file == "/game/Lantern.cs");
    CHECK(diagnostics[0].line == 12);
    CHECK(diagnostics[0].column == 5);
    CHECK(diagnostics[0].code == "CS1002");
    CHECK(diagnostics[0].message == "; expected");
    CHECK(diagnostics[0].error);
    CHECK(diagnostics[1].file == "C:\\game\\Door.cs");
    CHECK_FALSE(diagnostics[1].error);
    CHECK(diagnostics[1].message.ends_with("nie verwendet."));
    CHECK(diagnostics[2].file == "MSBUILD");
    CHECK(diagnostics[2].line == 0);
    CHECK(diagnostics[2].code == "MSB1009");
}

namespace {

// Eigenes Skript-Projekt in einem leeren Ordner, wie assets/scripts.
struct ScriptProject {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                std::format("ngine_scripts_{}", std::random_device{}());

    ScriptProject() {
        std::filesystem::create_directories(dir / "sources");
        write("sources/Game.csproj", R"(<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net10.0</TargetFramework>
    <Nullable>enable</Nullable>
  </PropertyGroup>
  <ItemGroup>
    <Reference Include="NGine.Scripting">
      <HintPath>$(NgineScriptingDir)/NGine.Scripting.dll</HintPath>
      <Private>false</Private>
    </Reference>
  </ItemGroup>
</Project>
)");
    }
    ~ScriptProject() {
        std::error_code ignored;
        std::filesystem::remove_all(dir, ignored);
    }
    ScriptProject(const ScriptProject&) = delete;
    ScriptProject& operator=(const ScriptProject&) = delete;

    void write(const std::string& name, const std::string& text) const {
        REQUIRE(filesystem::write_text((dir / name).string(), text));
    }
    [[nodiscard]] std::string project() const {
        return (dir / "sources" / "Game.csproj").string();
    }
    [[nodiscard]] std::string cache() const {
        return (dir / "cache").string();
    }
};

std::string counter_script(std::string_view body, std::string_view extra = "") {
    return std::format(R"(using NGine;
public class Counter : Script
{{
    public int Step = 1;
    public int Total;
    {}
    public override void FixedUpdate()
    {{
        {}
    }}
}}
)",
                       extra, body);
}

} // namespace

TEST_CASE("Scripts build in the background and reload with their field values", "[script]") {
    auto& rt = runtime();
    ScriptProject project;
    project.write("sources/Counter.cs", counter_script("Total += Step;"));

    reflect::TypeRegistry types;
    register_engine_types(types);
    world::World w{types};
    jobs::JobSystem jobs{{.worker_count = 1}};
    world::Simulation simulation{w, jobs};
    auto system = std::make_unique<script::ScriptSystem>(
        rt, types,
        script::ScriptSystemDesc{.project = project.project(), .cache_dir = project.cache()});
    system->start(true);
    const auto& status = system->status();
    REQUIRE(status.last_build.has_value());
    if (status.last_build->sdk_missing) {
        system.reset();
        if (dotnet_required()) {
            FAIL(".NET SDK is missing: " + status.last_build->output);
        }
        SKIP(".NET SDK is missing");
    }
    INFO(status.last_build->output);
    REQUIRE(status.last_build->ok);
    REQUIRE(status.generation == 1);
    CHECK(status.classes == std::vector<std::string>{"Counter"});
    CHECK(filesystem::exists(project.cache() + "/Game.dll"));
    CHECK(filesystem::exists(project.cache() + "/ngine.props"));

    const reflect::TypeInfo* counter = types.find("Counter");
    REQUIRE(counter != nullptr);
    world::Entity entity = w.create("Counter");
    (void)w.ensure(entity.id(), w.component(*counter));
    system->bind(&w);
    system->add_to(simulation);
    const auto step = [&] { simulation.advance(1.0 / 60.0 + 1e-6); };
    const auto value = [&](std::string_view name) -> i32& {
        return field<i32>(w.get_mut(entity.id(), w.component(*types.find("Counter"))),
                          *types.find("Counter"), name);
    };

    step();
    step();
    rt.store_fields();
    CHECK(value("Total") == 2);
    // Wert aus dem Inspector.
    value("Step") = 5;
    rt.load_fields();
    step();
    rt.store_fields();
    CHECK(value("Total") == 7);

    // Datei ändern: Neubau im Hintergrund, die Skripte laufen weiter, danach gilt der neue Code
    // mit den alten Werten; das neue Feld bekommt seinen Standardwert.
    project.write("sources/Counter.cs",
                  counter_script("Total += Step * 100;", "public float Extra = 2.5f;"));
    const auto wait_for = [&](auto&& done) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
        while (!done() && std::chrono::steady_clock::now() < deadline) {
            system->update();
            step();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    };
    wait_for([&] { return status.generation == 2; });
    REQUIRE(status.generation == 2);
    rt.store_fields();
    const i32 before = value("Total");
    CHECK(value("Step") == 5);
    CHECK(before >= 7);
    const reflect::TypeInfo* changed = types.find("Counter");
    REQUIRE(changed != counter); // neue Felder, neuer Typ
    CHECK(field<f32>(w.get_mut(entity.id(), w.component(*changed)), *changed, "Extra") == 2.5f);
    step();
    rt.store_fields();
    CHECK(value("Total") == before + 500);

    // Fehler im Skript: Meldung mit Datei und Zeile, die alten Skripte laufen weiter.
    project.write("sources/Counter.cs",
                  counter_script("Total += Step * 100", "public float Extra = 2.5f;"));
    wait_for([&] { return status.last_build && !status.last_build->ok; });
    REQUIRE(status.last_build.has_value());
    REQUIRE_FALSE(status.last_build->ok);
    CHECK(status.generation == 2);
    REQUIRE_FALSE(status.last_build->diagnostics.empty());
    const script::Diagnostic& error = status.last_build->diagnostics.front();
    CHECK(error.error);
    CHECK(error.file.ends_with("Counter.cs"));
    CHECK(error.line == 9);
    CHECK(error.code == "CS1002");
    rt.store_fields();
    const i32 still = value("Total");
    step();
    rt.store_fields();
    CHECK(value("Total") == still + 500);

    // Inaktiv (Editor ohne Spielmodus): Stop, danach läuft nichts.
    system->set_active(false);
    step();
    rt.store_fields();
    CHECK(value("Total") == still + 500);

    system->bind(nullptr);
    system.reset();
    CHECK_FALSE(rt.scripts_loaded());
}

namespace {

// Stellvertreter für app::PlayerInput (apps/common): dieselben Namen, die PlayerController.cs
// benutzt. Die Tests bauen ohne die Anwendungen.
enum class TestCameraView : u8 { FirstPerson, Shoulder };
struct TestPlayerInput {
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;
    TestCameraView view = TestCameraView::FirstPerson;
    f32 eye_height = 1.6f;
    f32 dig_radius = 0.8f;
    f32 dig_reach = 6.0f;
    f32 look_speed = 0.0025f;
};

void register_player_stand_in(reflect::TypeRegistry& types) {
    types.add<TestCameraView>("CameraView")
        .value("FirstPerson", TestCameraView::FirstPerson)
        .value("Shoulder", TestCameraView::Shoulder);
    types.add<TestPlayerInput>("PlayerInput")
        .field("yaw", &TestPlayerInput::yaw)
        .field("pitch", &TestPlayerInput::pitch)
        .field("view", &TestPlayerInput::view)
        .field("eye_height", &TestPlayerInput::eye_height)
        .field("dig_radius", &TestPlayerInput::dig_radius)
        .field("dig_reach", &TestPlayerInput::dig_reach)
        .field("look_speed", &TestPlayerInput::look_speed);
}

} // namespace

TEST_CASE("Game scripts steer the player and switch the lantern", "[script]") {
    auto& rt = runtime();
    reflect::TypeRegistry types;
    register_engine_types(types);
    register_player_stand_in(types);
    const std::filesystem::path cache = std::filesystem::temp_directory_path() /
                                        std::format("ngine_gamescripts_{}", std::random_device{}());
    world::World w{types};
    jobs::JobSystem jobs{{.worker_count = 1}};
    world::Simulation simulation{w, jobs};
    input::ActionState actions{input::ActionMap::standard()};
    auto system = std::make_unique<script::ScriptSystem>(
        rt, types,
        script::ScriptSystemDesc{.project = NGINE_ASSET_SOURCE_DIR "/scripts/Scripts.csproj",
                                 .cache_dir = cache.string(),
                                 .watch = false});
    events::EventBus bus;
    system->bind(&w, &actions, nullptr, &bus);
    // Schritte (R4.5): Material 1 hat den Klang 4242, Körper (Material 0) den Klang 4343.
    audio::AudioEngine engine{{.mode = audio::DeviceMode::Manual}};
    asset::ResourceManager resources;
    static_cast<void>(resources.add(4242, test_sound()));
    static_cast<void>(resources.add(4343, test_sound()));
    audio::AudioSystem sounds{engine, resources};
    world::TerrainMaterials materials = world::standard_terrain_materials();
    materials.materials[1].footstep_sounds = 4242;
    system->bind_audio(&sounds, &engine, &materials);
    system->start(true);
    const auto& status = system->status();
    REQUIRE(status.last_build.has_value());
    if (status.last_build->sdk_missing) {
        system.reset();
        if (dotnet_required()) {
            FAIL(".NET SDK is missing: " + status.last_build->output);
        }
        SKIP(".NET SDK is missing");
    }
    INFO(status.last_build->output);
    REQUIRE(status.last_build->ok);
    CHECK(status.classes == std::vector<std::string>{"Danger", "FlashlightSwitch", "Footsteps",
                                                     "Lantern", "PlayerController", "Stroll"});
    system->add_to(simulation);
    simulation.set_after_fixed_step([&] { actions.end_fixed_step(); });

    // Laterne mit Licht als Kind wie prefabs/lantern.prefab, Figur einen Meter daneben.
    world::Entity lantern = w.create("Lantern");
    lantern.set(world::Transform{});
    (void)w.ensure(lantern.id(), w.component(*types.find("Lantern")));
    world::Entity light = w.create("Light");
    light.set(world::Transform{.position = {0.0, 3.0, 0.0}})
        .set(render::PointLight{.intensity = 6.0f});
    w.set_parent(light.id(), lantern.id());
    world::Entity player = w.create("Player");
    player.set(world::Transform{.position = {1.0, 0.0, 0.0}})
        .set(TestPlayerInput{})
        .set(physics::CharacterController{})
        .set(physics::CharacterMotion{});
    (void)w.ensure(player.id(), w.component(*types.find("PlayerController")));
    // Taschenlampe (R6.3) als Kind wie in prefabs/player.prefab, aus.
    (void)w.ensure(player.id(), w.component(*types.find("FlashlightSwitch")));
    world::Entity flashlight = w.create("Flashlight");
    flashlight.set(world::Transform{.position = {0.3, 1.35, -0.4}})
        .set(render::SpotLight{.active = false, .cast_shadows = true, .shadow_priority = true});
    w.set_parent(flashlight.id(), player.id());
    const reflect::TypeInfo* steps = types.find("Footsteps");
    REQUIRE(steps != nullptr);
    field<u64>(w.ensure(player.id(), w.component(*steps)), *steps, "OnBodies") = 4343;

    const auto frame = [&](std::vector<platform::Event> events = {}) {
        actions.begin_frame();
        for (const platform::Event& event : events) {
            actions.handle(event);
        }
        actions.end_frame(1.0f / 60.0f);
        simulation.advance(1.0 / 60.0 + 1e-6);
    };
    frame();
    frame();
    // Die Laterne flackert seit R6.3 im Renderer (TD-67): Das Skript setzt nur Flicker und Active,
    // die Helligkeit bleibt.
    const auto* point = light.get<render::PointLight>();
    CHECK(point->active);
    CHECK(point->intensity == 6.0f);
    CHECK(point->flicker == Catch::Approx(0.15f));
    frame();
    CHECK(light.get<render::PointLight>()->intensity == 6.0f);

    // F schaltet die Laterne in Reichweite aus.
    frame({platform::event::KeyPressed{platform::Key::F}});
    CHECK_FALSE(light.get<render::PointLight>()->active);
    frame({platform::event::KeyReleased{platform::Key::F}});
    CHECK(capture()->contains("Lantern: off"));

    // T schaltet die Taschenlampe an und wieder aus.
    CHECK_FALSE(flashlight.get<render::SpotLight>()->active);
    frame({platform::event::KeyPressed{platform::Key::T}});
    CHECK(flashlight.get<render::SpotLight>()->active);
    frame({platform::event::KeyReleased{platform::Key::T}});
    CHECK(flashlight.get<render::SpotLight>()->active);
    CHECK(capture()->contains("Player: flashlight on"));
    frame({platform::event::KeyPressed{platform::Key::T}});
    frame({platform::event::KeyReleased{platform::Key::T}});
    CHECK_FALSE(flashlight.get<render::SpotLight>()->active);

    // W vorwärts, die Maus dreht um 100 Pixel nach rechts, Leertaste springt.
    frame({platform::event::KeyPressed{platform::Key::W},
           platform::event::MouseMoved{.x = 0.0f, .y = 0.0f, .dx = 100.0f},
           platform::event::KeyPressed{platform::Key::Space}});
    frame();
    const auto* input = player.get<TestPlayerInput>();
    CHECK(input->yaw == -0.25f);
    const auto* motion = player.get<physics::CharacterMotion>();
    // Nach rechts gedreht: vorwärts zeigt nach −z und etwas nach +x.
    CHECK(motion->move.z < -0.9f);
    CHECK(motion->move.x > 0.2f);
    CHECK(motion->jump);
    CHECK_FALSE(motion->run);

    // Ein Schritt auf Material 1 und einer auf einem Körper spielen je ihren Klang; Landen aus
    // geringer Höhe bleibt still.
    bus.publish(physics::CharacterStep{.entity = player.id(), .position = {1.0, 0.0, 0.0},
                                       .material = 1, .run = false});
    bus.publish(physics::CharacterStep{.entity = player.id(), .position = {1.0, 0.0, 0.0},
                                       .material = 0, .run = true});
    bus.publish(physics::CharacterLanded{.entity = player.id(), .height = 0.2f, .material = 1});
    frame();
    sounds.update(w, 1.0 / 60.0);
    CHECK(sounds.stats().one_shots == 2);

    // Ohne das Skript bleibt das Licht, wie es war.
    w.remove(lantern.id(), w.component(*types.find("Lantern")));
    frame();
    CHECK(light.get<render::PointLight>()->intensity == 6.0f);
    CHECK_FALSE(light.get<render::PointLight>()->active);

    // Gefahr (R6.8): Die Figur steht in der Zone, das Bild der Kamera wird unscharf, körnig und
    // dunkel am Rand; ohne die Zone kommt das alte PostProcess zurück.
    world::Entity camera = w.create("Camera");
    camera.set(world::Transform{.position = {0.0, 2.0, 5.0}})
        .set(render::Camera{})
        .set(render::PostProcess{.vignette = 0.2f});
    world::Entity danger = w.create("Danger");
    danger.set(world::Transform{.position = {1.0, 0.0, 0.5}});
    const reflect::TypeInfo* zone = types.find("Danger");
    REQUIRE(zone != nullptr);
    field<f32>(w.ensure(danger.id(), w.component(*zone)), *zone, "Speed") = 20.0f;
    for (int i = 0; i < 20; ++i) {
        frame();
    }
    const auto* post = camera.get<render::PostProcess>();
    CHECK(post->dof_blur > 0.01f);
    CHECK(post->film_grain > 0.5f);
    CHECK(post->vignette > 0.6f);
    CHECK(post->chromatic_aberration > 0.5f);
    CHECK(post->focus_distance == Catch::Approx(1.5f));
    w.remove(danger.id(), w.component(*zone));
    frame();
    post = camera.get<render::PostProcess>();
    CHECK(post->dof_blur == 0.0f);
    CHECK(post->film_grain == 0.0f);
    CHECK(post->vignette == 0.2f);
    CHECK(post->focus_distance == 10.0f);
    // Beim Entladen mit laufender Zone ist keine Welt mehr gebunden: kein Fehler.
    (void)w.ensure(danger.id(), w.component(*zone));
    frame();

    system->bind_audio(nullptr, nullptr);
    system->bind(nullptr);
    system.reset();
    CHECK_FALSE(capture()->contains("Error in Danger"));
    std::error_code ignored;
    std::filesystem::remove_all(cache, ignored);
}

namespace {

// Skripte für Server und Client (R5.5): ohne Attribut nur auf dem Server, [Client] nur auf dem
// Client, [Everywhere] auf beiden.
std::string net_scripts(std::string_view server_step) {
    return std::format(R"(using NGine;
public class Relay : Script
{{
    public int Turns;
    public int LightPresses;
    public override void FixedUpdate()
    {{
        Turns += {};
        if (Turns == 2)
        {{
            Net.Broadcast(Entity, "two", 2.5f);
            Net.Send(Entity, Entity, "private", 1.0f);
            Audio.Play(77, new DVec3(1.0, 2.0, 3.0), AudioBus.Effects, 0.5f);
        }}
        if (Input.For(Entity).Pressed("light"))
        {{
            LightPresses += 1;
        }}
    }}
}}

[Replicated]
public class Gate : Script
{{
    public int Open = 1;
    [Local] public int Secret = 2;
}}

[Client]
public class Display : Script
{{
    public int Runs;
    public int Events;
    public float Value;
    public override void FixedUpdate()
    {{
        Runs += 1;
        // Writes a replicated component: warning in the log.
        Get<Transform>().Position = new DVec3(Runs, 0.0, 0.0);
    }}
    public override void OnNetEvent(string name, float value)
    {{
        Events += 1;
        Value = value;
    }}
}}

[Everywhere]
public class OnBoth : Script
{{
    public int Server;
    public int Client;
    public override void FixedUpdate()
    {{
        if (Net.IsServer) Server += 1;
        if (Net.IsClient) Client += 1;
    }}
}}
)",
                       server_step);
}

struct SentEvent {
    u64 entity = 0;
    u64 player = 0;
    std::string name;
    f32 value = 0.0f;
};

} // namespace

TEST_CASE("Server and client script worlds share one runtime with roles", "[script]") {
    auto& rt = runtime();
    ScriptProject project;
    project.write("sources/Net.cs", net_scripts("1"));

    jobs::JobSystem jobs{{.worker_count = 1}};
    reflect::TypeRegistry server_types;
    register_engine_types(server_types);
    world::World server_world{server_types};
    world::Simulation server_simulation{server_world, jobs};
    auto server = std::make_unique<script::ScriptSystem>(
        rt, server_types,
        script::ScriptSystemDesc{.project = project.project(),
                                 .cache_dir = project.cache(),
                                 .watch = true,
                                 .role = script::ScriptRole::Server});
    server->start(true);
    const auto& status = server->status();
    REQUIRE(status.last_build.has_value());
    if (status.last_build->sdk_missing) {
        server.reset();
        if (dotnet_required()) {
            FAIL(".NET SDK is missing: " + status.last_build->output);
        }
        SKIP(".NET SDK is missing");
    }
    INFO(status.last_build->output);
    REQUIRE(status.last_build->ok);
    CHECK(server->role() == script::ScriptRole::Server);

    // Der Client lädt dieselbe Assembly in seine eigene Registry, ohne selbst zu bauen.
    reflect::TypeRegistry client_types;
    register_engine_types(client_types);
    world::World client_world{client_types};
    world::Simulation client_simulation{client_world, jobs};
    auto client = std::make_unique<script::ScriptSystem>(
        rt, client_types,
        script::ScriptSystemDesc{.project = project.project(),
                                 .cache_dir = project.cache(),
                                 .build = false,
                                 .watch = false,
                                 .role = script::ScriptRole::Client});
    client->start(true);
    CHECK(client->role() == script::ScriptRole::Client);
    CHECK(client->status().classes == status.classes);
    for (const char* name : {"Display", "Gate", "OnBoth", "Relay"}) {
        REQUIRE(server_types.find(name) != nullptr);
        REQUIRE(client_types.find(name) != nullptr);
        // Gleiche Reihenfolge, gleiches Schema.
        CHECK(server_types.find(name)->index == client_types.find(name)->index);
    }
    // [Replicated] und Klassen, die auf Clients laufen, gehen mit; [Local] nimmt ein Feld aus.
    CHECK(server_types.find("Gate")->replicated);
    CHECK(server_types.find("Display")->replicated);
    CHECK(server_types.find("OnBoth")->replicated);
    CHECK_FALSE(server_types.find("Relay")->replicated);
    CHECK_FALSE(server_types.find("Gate")->find_field("Open")->local);
    CHECK(server_types.find("Gate")->find_field("Secret")->local);

    const auto add_all = [](world::World& w) {
        world::Entity entity = w.create("Gate");
        entity.set(world::Transform{});
        for (const char* name : {"Display", "Gate", "OnBoth", "Relay"}) {
            (void)w.ensure(entity.id(), w.component(*w.types().find(name)));
        }
        return entity;
    };
    world::Entity on_server = add_all(server_world);
    world::Entity on_client = add_all(client_world);

    std::vector<SentEvent> events;
    std::vector<std::pair<u64, std::optional<math::DVec3>>> sounds;
    script::ScriptNet net{
        .event = [&](u64 entity, u64 player, std::string_view name,
                     f32 value) { events.push_back({entity, player, std::string{name}, value}); },
        .sound = [&](u64 sound, std::optional<math::DVec3> position, audio::AudioBus, f32,
                     f32) { sounds.emplace_back(sound, position); }};
    input::ActionState figure_actions{input::ActionMap::standard()};
    server->bind(&server_world);
    server->bind_net(&net);
    server->bind_input(on_server.id(), &figure_actions);
    server->add_to(server_simulation);
    client->bind(&client_world);
    client->add_to(client_simulation);

    const auto frame = [&](std::vector<platform::Event> input = {}) {
        figure_actions.begin_frame();
        for (const platform::Event& event : input) {
            figure_actions.handle(event);
        }
        figure_actions.end_frame(1.0f / 60.0f);
        server_simulation.advance(1.0 / 60.0 + 1e-6);
        client_simulation.advance(1.0 / 60.0 + 1e-6);
        figure_actions.end_fixed_step();
    };
    const auto value = [](world::World& w, world::Entity entity, std::string_view type,
                          std::string_view name) -> i32 {
        const reflect::TypeInfo& info = *w.types().find(type);
        return field<i32>(w.get_mut(entity.id(), w.component(info)), info, name);
    };
    for (int i = 0; i < 3; ++i) {
        frame();
    }
    server->store_fields();
    client->store_fields();
    CHECK(value(server_world, on_server, "Relay", "Turns") == 3);
    CHECK(value(server_world, on_server, "OnBoth", "Server") == 3);
    CHECK(value(server_world, on_server, "OnBoth", "Client") == 0);
    CHECK(value(server_world, on_server, "Display", "Runs") == 0);
    CHECK(value(client_world, on_client, "Relay", "Turns") == 0);
    CHECK(value(client_world, on_client, "OnBoth", "Client") == 3);
    CHECK(value(client_world, on_client, "OnBoth", "Server") == 0);
    CHECK(value(client_world, on_client, "Display", "Runs") == 3);
    // Einmal gewarnt, obwohl das Skript in jedem Schritt schreibt.
    CHECK(capture()->contains("Client script writes Transform (replicated)"));
    CHECK(on_client.get<world::Transform>()->position.x == 3.0);

    // Net.Broadcast, Net.Send und Audio.Play ohne Audio gehen ans Netz.
    REQUIRE(events.size() == 2);
    CHECK(events[0].entity == on_server.id());
    CHECK(events[0].player == 0);
    CHECK(events[0].name == "two");
    CHECK(events[0].value == 2.5f);
    CHECK(events[1].player == on_server.id());
    CHECK(events[1].name == "private");
    REQUIRE(sounds.size() == 1);
    CHECK(sounds[0].first == 77);
    REQUIRE(sounds[0].second.has_value());
    CHECK(sounds[0].second->z == 3.0);

    // OnNetEvent auf dem Client.
    client->deliver_net_event(on_client.id(), "two", 2.5f);
    client->store_fields();
    CHECK(value(client_world, on_client, "Display", "Events") == 1);
    {
        const reflect::TypeInfo& info = *client_types.find("Display");
        CHECK(field<f32>(client_world.get_mut(on_client.id(), client_world.component(info)), info,
                         "Value") == 2.5f);
    }

    // Input.For: Die Laterne auf dem Server sieht die Taste des Spielers der Figur (TD-66).
    frame({platform::event::KeyPressed{platform::Key::F}});
    frame({platform::event::KeyReleased{platform::Key::F}});
    server->store_fields();
    CHECK(value(server_world, on_server, "Relay", "LightPresses") == 1);

    // Hot Reload: Der Server baut neu, beide Welten bekommen die neuen Klassen mit ihren Werten.
    project.write("sources/Net.cs", net_scripts("10"));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
    while (status.generation < 2 && std::chrono::steady_clock::now() < deadline) {
        server->update();
        client->update();
        frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    REQUIRE(status.generation == 2);
    // Das Sichern der Felder beim Neuladen zählt nicht als Schreiben.
    CHECK_FALSE(capture()->contains("Client script writes Display"));
    server->store_fields();
    client->store_fields();
    const i32 zug = value(server_world, on_server, "Relay", "Turns");
    const i32 seen = value(client_world, on_client, "OnBoth", "Client");
    frame();
    server->store_fields();
    client->store_fields();
    CHECK(value(server_world, on_server, "Relay", "Turns") == zug + 10);
    CHECK(value(client_world, on_client, "OnBoth", "Client") == seen + 1);
    CHECK(value(client_world, on_client, "Relay", "Turns") == 0);

    server->bind_net(nullptr);
    client->bind(nullptr);
    server->bind(nullptr);
    client.reset();
    server.reset();
}
