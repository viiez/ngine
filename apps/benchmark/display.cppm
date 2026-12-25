module;

#include <algorithm>
#include <array>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

// Fenster des Benchmarks (R7.2): zeigt das Bild, das offscreen in der Auflösung der Vorgabe
// entsteht, verkleinert auf die Größe des Fensters, daneben den Stand der Messung. So laufen auch
// 1440p und mehr auf einem Monitor mit 1080p. Gezeichnet über die Editor-UI (ein Bild in einem
// Fenster), damit die RHI keinen eigenen Blit braucht; das kostet je Frame einen kleinen Pass,
// den die Messung mitzählt. Ohne Fenster (--headless) gibt es keine Display.
export module benchmark.display;

import ngine.core;
import ngine.editor_ui;
import ngine.platform;
import ngine.render;
import ngine.rhi;

namespace benchmark {

using namespace ngine;

export class Display {
    class Key {
        friend class Display;
        Key() = default;
    };

public:
    Display(Key /*key*/, platform::Window window) : window_{std::move(window)} {}
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;
    Display(Display&&) = delete;
    Display& operator=(Display&&) = delete;
    ~Display() {
        release_gpu();
    }

    [[nodiscard]] static std::expected<std::unique_ptr<Display>, std::string> create(u32 width,
                                                                                     u32 height) {
        auto window = platform::Window::create(
            {.title = "NGine Benchmark", .width = width, .height = height, .resizable = true});
        if (!window) {
            return std::unexpected(window.error());
        }
        return std::make_unique<Display>(Key{}, *std::move(window));
    }

    // Surface für das Device.
    [[nodiscard]] rhi::SurfaceDesc surface() const {
        const platform::Extent size = window_.framebuffer_size();
        return {.instance_extensions = window_.vulkan_instance_extensions(),
                .create_surface =
                    [this](void* instance) { return window_.create_vulkan_surface(instance); },
                .extent = {size.width, size.height}};
    }

    rhi::Result<void> create_gpu(rhi::Device& device) {
        auto renderer = editor_ui::UiRenderer::create(device, device.swapchain_format());
        if (!renderer) {
            return std::unexpected(renderer.error());
        }
        ui_renderer_ = *std::move(renderer);
        ui_.emplace(*ui_renderer_, editor_ui::ContextDesc{.ini_path = {},
                                                          .scale = window_.display_scale(),
                                                          .get_clipboard = {},
                                                          .set_clipboard = {}});
        return {};
    }

    void release_gpu() {
        ui_.reset();
        ui_renderer_.reset();
    }

    // Ereignisse des Fensters; false, wenn der Nutzer abbricht (Fenster zu oder Escape).
    [[nodiscard]] bool poll(rhi::Device& device) {
        bool running = true;
        for (const platform::Event& event : window_.poll_events()) {
            std::visit(
                [&](const auto& e) {
                    using T = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<T, platform::event::Quit>) {
                        running = false;
                    } else if constexpr (std::is_same_v<T, platform::event::Resized>) {
                        device.resize({e.framebuffer.width, e.framebuffer.height});
                    } else if constexpr (std::is_same_v<T, platform::event::KeyPressed>) {
                        running = running && e.key != platform::Key::Escape;
                    }
                },
                event);
        }
        return running;
    }

    // Zeigt image (im Graph, mit Sampled) verkleinert im Fenster, rechts daneben status. Braucht
    // create_gpu().
    void add_passes(render::RenderGraph& graph, render::TextureHandle image,
                    const rhi::Texture& image_texture, render::TextureHandle backbuffer,
                    std::string_view status, f32 dt) {
        if (!ui_) {
            verify(false, "Display::add_passes() without create_gpu()");
            return;
        }
        editor_ui::Context& ui = *ui_;
        const platform::Extent size = window_.framebuffer_size();
        ui.begin_frame(static_cast<f32>(size.width), static_cast<f32>(size.height), dt);
        editor_ui::dockspace({.center = {"Image"},
                              .left = {},
                              .right = {"Measurement"},
                              .bottom = {},
                              .left_ratio = 0.2f,
                              .right_ratio = 0.22f,
                              .bottom_ratio = 0.28f});
        if (editor_ui::begin_window("Image", nullptr,
                                    editor_ui::WindowFlags::NoPadding |
                                        editor_ui::WindowFlags::NoScrollbar)) {
            // Seitenverhältnis des Bilds behalten.
            const editor_ui::Size room = editor_ui::content_region_available();
            const rhi::Extent2D extent = image_texture.extent();
            const f32 scale = std::min(room.width / static_cast<f32>(extent.width),
                                       room.height / static_cast<f32>(extent.height));
            if (scale > 0.0f) {
                editor_ui::image(editor_ui::texture_id(image_texture),
                                 {static_cast<f32>(extent.width) * scale,
                                  static_cast<f32>(extent.height) * scale});
            }
        }
        editor_ui::end_window();
        if (editor_ui::begin_window("Measurement")) {
            editor_ui::text_wrapped(status);
        }
        editor_ui::end_window();
        const std::array reads{image};
        ui_renderer_->add_pass(graph, ui.end_frame(), backbuffer, reads,
                               rhi::Color{0.0f, 0.0f, 0.0f, 1.0f});
    }

private:
    platform::Window window_;
    std::unique_ptr<editor_ui::UiRenderer> ui_renderer_;
    std::optional<editor_ui::Context> ui_;
};

} // namespace benchmark
