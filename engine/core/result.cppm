module;

#include <expected>
#include <string>

export module ngine.core:result;

export namespace ngine {

// Ergebnis oder lesbare Fehlermeldung: der übliche Rückgabewert für alles, was zur Laufzeit
// scheitern darf (Dateien, Netzwerk, GPU). Programmierfehler prüft verify().
template <typename T>
using Result = std::expected<T, std::string>;

} // namespace ngine
