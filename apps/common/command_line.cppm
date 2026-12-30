module;

#include <charconv>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

// Schalter der Kommandozeile als Tabelle (R6.1): Jede Anwendung meldet ihre Schalter mit Art und
// Ziel an, statt sie in einer langen Kette von Vergleichen zu lesen. Unbekannte Schalter und
// fehlende oder ungültige Werte kommen als Meldungen zurück; die Anwendung schreibt sie ins Log.
export module app.command_line;

import ngine.core;

namespace app {

using namespace ngine;

// Zahl aus Text, ganz oder gar nicht (kein Rest, kein Vorzeichen bei vorzeichenlosen Typen).
export template <typename T>
[[nodiscard]] std::optional<T> parse_number(std::string_view text) {
    static_assert(std::is_arithmetic_v<T>);
    T value{};
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc{} || ptr != end || text.empty()) {
        return std::nullopt;
    }
    return value;
}

export class CommandLine {
public:
    // Liest die Werte eines Schalters; false bei ungültigen Werten.
    using Handler = std::function<bool(std::span<const std::string_view> values)>;

    // --name ohne Wert.
    void flag(std::string_view name, std::function<void()> apply) {
        options_.push_back({std::string{name}, 0, false, [apply = std::move(apply)](auto) {
                                apply();
                                return true;
                            }});
    }
    void flag(std::string_view name, bool& target, bool value = true) {
        flag(name, [&target, value] { target = value; });
    }

    // --name <wert> (count Werte, mindestens einer).
    void values(std::string_view name, usize count, Handler apply) {
        options_.push_back({std::string{name}, count, false, std::move(apply)});
    }
    template <typename T>
    void value(std::string_view name, T& target) {
        values(name, 1, [&target](std::span<const std::string_view> values) {
            return assign(target, values[0]);
        });
    }

    // --name [wert]: Der folgende Text zählt nur als Wert, wenn apply ihn annimmt; sonst ruft
    // der Parser apply ohne Werte, und der Text ist der nächste Schalter.
    void optional(std::string_view name, Handler apply) {
        options_.push_back({std::string{name}, 1, true, std::move(apply)});
    }
    template <typename T>
    void optional_value(std::string_view name, std::optional<T>& target, T fallback) {
        optional(name, [&target, fallback](std::span<const std::string_view> values) {
            if (values.empty()) {
                target = fallback;
                return true;
            }
            return assign(target, values[0]);
        });
    }

    // Liest args (args[0] ist das Programm). Liefert Meldungen zu unbekannten Schaltern und
    // fehlenden oder ungültigen Werten, in der Reihenfolge der Kommandozeile.
    [[nodiscard]] std::vector<std::string> parse(std::span<const std::string_view> args) const {
        std::vector<std::string> problems;
        for (usize i = 1; i < args.size(); ++i) {
            const std::string_view arg = args[i];
            const Option* option = find(arg);
            if (option == nullptr) {
                problems.push_back("Unknown option: " + std::string{arg});
                continue;
            }
            if (option->optional) {
                if (i + 1 < args.size() && option->apply(args.subspan(i + 1, 1))) {
                    ++i;
                } else {
                    (void)option->apply({});
                }
                continue;
            }
            if (i + option->count >= args.size()) {
                problems.push_back(std::string{arg} + " expects " +
                                   (option->count == 1
                                        ? std::string{"a value"}
                                        : std::to_string(option->count) + " values"));
                // Die übrigen Argumente gehören zu dieser Option.
                break;
            }
            const auto values = args.subspan(i + 1, option->count);
            i += option->count;
            if (!option->apply(values)) {
                std::string text = "Invalid value for " + std::string{arg} + ":";
                for (const std::string_view value : values) {
                    text += " " + std::string{value};
                }
                problems.push_back(std::move(text));
            }
        }
        return problems;
    }

    [[nodiscard]] std::vector<std::string> parse(std::span<char*> args) const {
        std::vector<std::string_view> views;
        views.reserve(args.size());
        for (const char* arg : args) {
            views.emplace_back(arg);
        }
        return parse(std::span<const std::string_view>{views});
    }

    // --log-level trace|debug|info|warn|error|fatal|off: Vorgabe ist info.
    void log_level() {
        values("--log-level", 1, [](std::span<const std::string_view> values) {
            const auto level = log::parse_level(values[0]);
            if (level) {
                log::set_level(*level);
            }
            return level.has_value();
        });
    }

private:
    struct Option {
        std::string name;
        usize count = 0;
        bool optional = false;
        Handler apply;
    };

    template <typename T>
    static bool assign(T& target, std::string_view text) {
        if constexpr (std::is_same_v<T, std::string>) {
            target = std::string{text};
            return true;
        } else if constexpr (std::is_arithmetic_v<T>) {
            const auto value = parse_number<T>(text);
            if (value) {
                target = *value;
            }
            return value.has_value();
        } else {
            // std::optional<U>
            typename T::value_type value{};
            if (!assign(value, text)) {
                return false;
            }
            target = std::move(value);
            return true;
        }
    }

    [[nodiscard]] const Option* find(std::string_view name) const {
        for (const Option& option : options_) {
            if (option.name == name) {
                return &option;
            }
        }
        return nullptr;
    }

    std::vector<Option> options_;
};

} // namespace app
