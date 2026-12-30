module;

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

module ngine.platform;

import ngine.core;

namespace ngine::platform {

struct Window::Impl {
    SDL_Window* window = nullptr;
    // Systemzeiger nach Cursor, erst bei Bedarf erzeugt.
    std::array<SDL_Cursor*, 10> cursors{};
    Cursor cursor = Cursor::Arrow;
    std::function<void(Extent)> redraw;
    // Offene Gamepads nach ihrer Kennung bei SDL (SDL_JoystickID).
    std::map<u32, SDL_Gamepad*> gamepads;
    HeldKeys held_keys;
    bool watching = false;
    bool gamepad_subsystem = false;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    ~Impl() {
        if (watching) {
            SDL_RemoveEventWatch(&Impl::watch, this);
        }
        for (const auto& [id, gamepad] : gamepads) {
            SDL_CloseGamepad(gamepad);
        }
        if (gamepad_subsystem) {
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        for (SDL_Cursor* c : cursors) {
            if (c != nullptr) {
                SDL_DestroyCursor(c);
            }
        }
        if (window != nullptr) {
            SDL_DestroyWindow(window);
        }
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    // Läuft beim Eintreffen jedes Ereignisses, auch innerhalb der modalen Schleife von Windows.
    // SDL meldet dort Expose-Ereignisse mit data1 = 1 für das Zeichnen während des Ziehens.
    static bool SDLCALL watch(void* user, SDL_Event* event) {
        auto* impl = static_cast<Impl*>(user);
        if (event->type == SDL_EVENT_WINDOW_EXPOSED && event->window.data1 == 1 &&
            event->window.windowID == SDL_GetWindowID(impl->window) && impl->redraw) {
            int width = 0;
            int height = 0;
            SDL_GetWindowSizeInPixels(impl->window, &width, &height);
            impl->redraw({static_cast<u32>(width), static_cast<u32>(height)});
        }
        return true;
    }
};

std::expected<Window, std::string> Window::create(const WindowDesc& desc) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        return std::unexpected(std::format("Cannot start SDL video: {}", SDL_GetError()));
    }

    auto impl = std::make_unique<Impl>();

    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (desc.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    impl->window = SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.width),
                                    static_cast<int>(desc.height), flags);
    if (impl->window == nullptr) {
        return std::unexpected(std::format("Cannot create window: {}", SDL_GetError()));
    }

    log::info("Window opened: {}x{}, video driver {}", desc.width, desc.height,
              SDL_GetCurrentVideoDriver());

    // Gamepads (PLAT-02). Schon angesteckte meldet SDL beim ersten poll_events() als hinzugefügt.
    impl->gamepad_subsystem = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (!impl->gamepad_subsystem) {
        log::warn("Gamepads not available: {}", SDL_GetError());
    }
    return Window{std::move(impl)};
}

Window::Window(std::unique_ptr<Impl> impl) : impl_{std::move(impl)} {}
Window::Window(Window&&) noexcept = default;
Window& Window::operator=(Window&&) noexcept = default;
Window::~Window() = default;

namespace {

Key to_key(SDL_Scancode key) {
    // Buchstaben, Ziffern und F-Tasten liegen in SDL und in Key jeweils am Stück.
    if (key >= SDL_SCANCODE_A && key <= SDL_SCANCODE_Z) {
        return static_cast<Key>(static_cast<int>(Key::A) +
                                (static_cast<int>(key) - static_cast<int>(SDL_SCANCODE_A)));
    }
    if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_9) {
        return static_cast<Key>(static_cast<int>(Key::Num1) +
                                (static_cast<int>(key) - static_cast<int>(SDL_SCANCODE_1)));
    }
    if (key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12) {
        return static_cast<Key>(static_cast<int>(Key::F1) +
                                (static_cast<int>(key) - static_cast<int>(SDL_SCANCODE_F1)));
    }
    switch (key) {
    case SDL_SCANCODE_0: return Key::Num0;
    case SDL_SCANCODE_ESCAPE: return Key::Escape;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: return Key::Enter;
    case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
    case SDL_SCANCODE_INSERT: return Key::Insert;
    case SDL_SCANCODE_DELETE: return Key::Delete;
    case SDL_SCANCODE_HOME: return Key::Home;
    case SDL_SCANCODE_END: return Key::End;
    case SDL_SCANCODE_PAGEUP: return Key::PageUp;
    case SDL_SCANCODE_PAGEDOWN: return Key::PageDown;
    case SDL_SCANCODE_LEFT: return Key::Left;
    case SDL_SCANCODE_RIGHT: return Key::Right;
    case SDL_SCANCODE_UP: return Key::Up;
    case SDL_SCANCODE_DOWN: return Key::Down;
    case SDL_SCANCODE_SPACE: return Key::Space;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: return Key::Shift;
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL: return Key::Ctrl;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT: return Key::Alt;
    case SDL_SCANCODE_LGUI:
    case SDL_SCANCODE_RGUI: return Key::Super;
    case SDL_SCANCODE_LEFTBRACKET: return Key::LeftBracket;
    case SDL_SCANCODE_RIGHTBRACKET: return Key::RightBracket;
    case SDL_SCANCODE_COMMA: return Key::Comma;
    case SDL_SCANCODE_PERIOD: return Key::Period;
    case SDL_SCANCODE_MINUS:
    case SDL_SCANCODE_KP_MINUS: return Key::Minus;
    case SDL_SCANCODE_EQUALS:
    case SDL_SCANCODE_KP_PLUS: return Key::Equals;
    default: return Key::Unknown;
    }
}

SDL_SystemCursor to_system_cursor(Cursor cursor) {
    switch (cursor) {
    case Cursor::TextInput: return SDL_SYSTEM_CURSOR_TEXT;
    case Cursor::ResizeAll: return SDL_SYSTEM_CURSOR_MOVE;
    case Cursor::ResizeNS: return SDL_SYSTEM_CURSOR_NS_RESIZE;
    case Cursor::ResizeEW: return SDL_SYSTEM_CURSOR_EW_RESIZE;
    case Cursor::ResizeNESW: return SDL_SYSTEM_CURSOR_NESW_RESIZE;
    case Cursor::ResizeNWSE: return SDL_SYSTEM_CURSOR_NWSE_RESIZE;
    case Cursor::Hand: return SDL_SYSTEM_CURSOR_POINTER;
    case Cursor::NotAllowed: return SDL_SYSTEM_CURSOR_NOT_ALLOWED;
    default: return SDL_SYSTEM_CURSOR_DEFAULT;
    }
}

std::optional<GamepadButton> to_gamepad_button(Uint8 button) {
    switch (static_cast<SDL_GamepadButton>(button)) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return GamepadButton::South;
    case SDL_GAMEPAD_BUTTON_EAST: return GamepadButton::East;
    case SDL_GAMEPAD_BUTTON_WEST: return GamepadButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH: return GamepadButton::North;
    case SDL_GAMEPAD_BUTTON_BACK: return GamepadButton::Back;
    case SDL_GAMEPAD_BUTTON_GUIDE: return GamepadButton::Guide;
    case SDL_GAMEPAD_BUTTON_START: return GamepadButton::Start;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return GamepadButton::LeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return GamepadButton::RightStick;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return GamepadButton::LeftShoulder;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return GamepadButton::RightShoulder;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return GamepadButton::DpadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return GamepadButton::DpadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return GamepadButton::DpadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return GamepadButton::DpadRight;
    default: return std::nullopt;
    }
}

// SDL meldet Achsen als -32768 bis 32767, Y nach unten positiv, Trigger 0 bis 32767.
std::optional<std::pair<GamepadAxis, f32>> to_gamepad_axis(Uint8 axis, Sint16 raw) {
    const f32 value = std::max(static_cast<f32>(raw) / 32767.0f, -1.0f);
    switch (static_cast<SDL_GamepadAxis>(axis)) {
    case SDL_GAMEPAD_AXIS_LEFTX: return std::pair{GamepadAxis::LeftX, value};
    case SDL_GAMEPAD_AXIS_LEFTY: return std::pair{GamepadAxis::LeftY, -value};
    case SDL_GAMEPAD_AXIS_RIGHTX: return std::pair{GamepadAxis::RightX, value};
    case SDL_GAMEPAD_AXIS_RIGHTY: return std::pair{GamepadAxis::RightY, -value};
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
        return std::pair{GamepadAxis::LeftTrigger, std::max(value, 0.0f)};
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        return std::pair{GamepadAxis::RightTrigger, std::max(value, 0.0f)};
    default: return std::nullopt;
    }
}

MouseButton to_button(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return MouseButton::Left;
    case SDL_BUTTON_MIDDLE: return MouseButton::Middle;
    case SDL_BUTTON_RIGHT: return MouseButton::Right;
    default: return MouseButton::Other;
    }
}

} // namespace

std::vector<Event> Window::poll_events() {
    std::vector<Event> events;
    // SDL meldet Mauspositionen in Fensterkoordinaten; bei hoher Pixeldichte sind Pixel kleiner.
    const float density = SDL_GetWindowPixelDensity(impl_->window);
    SDL_Event sdl_event;
    while (SDL_PollEvent(&sdl_event)) {
        switch (sdl_event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: events.emplace_back(event::Quit{}); break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            events.emplace_back(event::Resized{{static_cast<u32>(sdl_event.window.data1),
                                                static_cast<u32>(sdl_event.window.data2)}});
            break;
        case SDL_EVENT_KEY_DOWN:
            if (const Key key = to_key(sdl_event.key.scancode);
                !sdl_event.key.repeat && impl_->held_keys.press(key)) {
                events.emplace_back(event::KeyPressed{key});
            }
            break;
        case SDL_EVENT_KEY_UP:
            // Verliert das Fenster den Fokus, meldet SDL alle gehaltenen Tasten als losgelassen.
            if (const Key key = to_key(sdl_event.key.scancode); impl_->held_keys.release(key)) {
                events.emplace_back(event::KeyReleased{key});
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            events.emplace_back(event::MouseMoved{
                sdl_event.motion.x * density, sdl_event.motion.y * density,
                sdl_event.motion.xrel * density, sdl_event.motion.yrel * density});
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            events.emplace_back(event::MouseButtonPressed{to_button(sdl_event.button.button),
                                                          sdl_event.button.x * density,
                                                          sdl_event.button.y * density});
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            events.emplace_back(event::MouseButtonReleased{to_button(sdl_event.button.button),
                                                           sdl_event.button.x * density,
                                                           sdl_event.button.y * density});
            break;
        case SDL_EVENT_MOUSE_WHEEL: {
            const float sign = sdl_event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
            events.emplace_back(
                event::MouseWheel{sdl_event.wheel.y * sign, sdl_event.wheel.x * sign});
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            if (sdl_event.text.text != nullptr) {
                events.emplace_back(event::TextInput{sdl_event.text.text});
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED: events.emplace_back(event::FocusChanged{true}); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: events.emplace_back(event::FocusChanged{false}); break;
        case SDL_EVENT_GAMEPAD_ADDED: {
            const SDL_JoystickID id = sdl_event.gdevice.which;
            if (impl_->gamepads.contains(id)) {
                break;
            }
            SDL_Gamepad* gamepad = SDL_OpenGamepad(id);
            if (gamepad == nullptr) {
                log::warn("Cannot open gamepad: {}", SDL_GetError());
                break;
            }
            impl_->gamepads.emplace(id, gamepad);
            const char* name = SDL_GetGamepadName(gamepad);
            events.emplace_back(event::GamepadAdded{id, name != nullptr ? name : "Gamepad"});
            break;
        }
        case SDL_EVENT_GAMEPAD_REMOVED: {
            const SDL_JoystickID id = sdl_event.gdevice.which;
            if (const auto it = impl_->gamepads.find(id); it != impl_->gamepads.end()) {
                SDL_CloseGamepad(it->second);
                impl_->gamepads.erase(it);
                events.emplace_back(event::GamepadRemoved{id});
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (const auto button = to_gamepad_button(sdl_event.gbutton.button)) {
                if (sdl_event.gbutton.down) {
                    events.emplace_back(
                        event::GamepadButtonPressed{sdl_event.gbutton.which, *button});
                } else {
                    events.emplace_back(
                        event::GamepadButtonReleased{sdl_event.gbutton.which, *button});
                }
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (const auto axis = to_gamepad_axis(sdl_event.gaxis.axis, sdl_event.gaxis.value)) {
                events.emplace_back(
                    event::GamepadAxisMoved{sdl_event.gaxis.which, axis->first, axis->second});
            }
            break;
        default: break;
        }
    }
    return events;
}

Extent Window::framebuffer_size() const {
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(impl_->window, &width, &height);
    return {static_cast<u32>(width), static_cast<u32>(height)};
}

bool Window::minimized() const {
    return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0;
}

void Window::set_relative_mouse(bool enabled) {
    if (!SDL_SetWindowRelativeMouseMode(impl_->window, enabled)) {
        log::warn("Relative mouse mode not available: {}", SDL_GetError());
    }
}

void Window::set_cursor(Cursor cursor) {
    if (cursor == impl_->cursor) {
        return;
    }
    impl_->cursor = cursor;
    if (cursor == Cursor::Hidden) {
        SDL_HideCursor();
        return;
    }
    SDL_Cursor*& system = impl_->cursors[static_cast<usize>(cursor)];
    if (system == nullptr) {
        system = SDL_CreateSystemCursor(to_system_cursor(cursor));
    }
    if (system != nullptr) {
        SDL_SetCursor(system);
    }
    SDL_ShowCursor();
}

void Window::set_text_input(bool enabled) {
    if (enabled == SDL_TextInputActive(impl_->window)) {
        return;
    }
    const bool done =
        enabled ? SDL_StartTextInput(impl_->window) : SDL_StopTextInput(impl_->window);
    if (!done) {
        log::warn("Cannot toggle text input: {}", SDL_GetError());
    }
}

void Window::set_title(const std::string& title) {
    if (!SDL_SetWindowTitle(impl_->window, title.c_str())) {
        log::warn("Cannot set window title: {}", SDL_GetError());
    }
}

std::string Window::clipboard_text() const {
    char* text = SDL_GetClipboardText();
    if (text == nullptr) {
        return {};
    }
    std::string result{text};
    SDL_free(text);
    return result;
}

void Window::set_clipboard_text(const std::string& text) {
    if (!SDL_SetClipboardText(text.c_str())) {
        log::warn("Cannot set clipboard: {}", SDL_GetError());
    }
}

f32 Window::display_scale() const {
    const float scale = SDL_GetWindowDisplayScale(impl_->window);
    return scale > 0.0f ? scale : 1.0f;
}

void Window::set_redraw_callback(std::function<void(Extent framebuffer)> callback) {
    impl_->redraw = std::move(callback);
    if (!impl_->watching && impl_->redraw) {
        impl_->watching = SDL_AddEventWatch(&Impl::watch, impl_.get());
    }
}

std::vector<const char*> Window::vulkan_instance_extensions() const {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (names == nullptr) {
        return {};
    }
    return {names, names + count};
}

u64 Window::create_vulkan_surface(void* vk_instance) const {
    static_assert(sizeof(VkSurfaceKHR) == sizeof(u64), "Only 64-bit platforms are supported");
    VkSurfaceKHR surface{};
    if (!SDL_Vulkan_CreateSurface(impl_->window, static_cast<VkInstance>(vk_instance), nullptr,
                                  &surface)) {
        log::error("Cannot create Vulkan surface: {}", SDL_GetError());
        return 0;
    }
    return std::bit_cast<u64>(surface);
}

} // namespace ngine::platform
