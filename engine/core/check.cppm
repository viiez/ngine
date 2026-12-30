module;

#include <source_location>
#include <string_view>

export module ngine.core:check;

export namespace ngine {

// Prüft eine Bedingung, die nie falsch sein darf. Ist sie falsch, schreibt verify()
// eine Fatal-Meldung mit Datei und Zeile ins Log und bricht das Programm ab.
// Bleibt auch in Release-Builds aktiv.
void verify(bool condition, std::string_view message,
            std::source_location location = std::source_location::current());

// Schreibt ab jetzt jede Ausnahme, die niemand fängt (auch in noexcept-Funktionen und Threads), als
// Fatal-Meldung ins Log, bevor das Programm abbricht. Für main() jeder Anwendung.
void log_unhandled_exceptions() noexcept;

} // namespace ngine
