module;

#include <string_view>

export module ngine.core:thread;

import :types;

export namespace ngine {

// Prüfungen wie ThreadOwner::check() laufen nur im Debug-Build: Sie stehen auch in Funktionen, die
// je Bild zehntausendfach laufen.
#if defined(NDEBUG)
inline constexpr bool thread_checks = false;
#else
inline constexpr bool thread_checks = true;
#endif

// Merkt sich den Thread, dem ein Objekt gehört (R7.4, TD-118). Wer die Regel „nur ein Thread“ hat,
// hält einen ThreadOwner und ruft check() am Anfang jeder Funktion auf.
//
// Der Thread allein genügt nicht: Wartet der Besitzer auf Jobs, rechnet er selbst welche mit. Ein
// verbotener Zugriff aus einem Job fiele dann nur manchmal auf. Deshalb ist auch der Besitzer
// gerade nicht zugriffsberechtigt, solange er einen Job ausführt (JobScope).
class ThreadOwner {
public:
    // Der aufrufende Thread wird Besitzer.
    ThreadOwner() noexcept;

    // Darf der Aufrufer zugreifen? Gilt in jedem Build.
    [[nodiscard]] bool here() const noexcept;

    // Übergibt an den aufrufenden Thread, z. B. wenn ein Objekt in einem anderen entsteht.
    void take() noexcept;

    // Meldet einen Zugriff von der falschen Stelle; what nennt das Objekt. Ohne
    // set_thread_violation_handler() endet das Programm wie bei verify(). constexpr, damit sie
    // inline ist: In einem Modul ist das keine Funktion von selbst, und im Release bliebe sonst ein
    // Aufruf, der nichts tut.
    constexpr void check([[maybe_unused]] std::string_view what) const {
        if constexpr (thread_checks) {
            if (!here()) {
                violation(what);
            }
        }
    }

private:
    static void violation(std::string_view what);

    u32 thread_ = 0;
};

// Für Tests: ruft statt des Abbruchs handler auf (nullptr: wieder abbrechen). Der Zugriff läuft
// danach weiter.
using ThreadViolationHandler = void (*)(std::string_view what);
void set_thread_violation_handler(ThreadViolationHandler handler) noexcept;

// Solange er lebt, führt dieser Thread einen Job aus. Nur für das Job-System.
class JobScope {
public:
    JobScope() noexcept;
    ~JobScope();
    JobScope(const JobScope&) = delete;
    JobScope& operator=(const JobScope&) = delete;
};

} // namespace ngine
