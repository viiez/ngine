// Voreinstellungen von AddressSanitizer für alle Fuzzing-Ziele (R7.1): beim Fuzzing, in den
// Regressionstests und beim Nachstellen eines Funds. ASAN_OPTIONS aus der Umgebung ergänzt sie.
//
// allocator_may_return_null=1: malloc liefert bei unmöglichen Größen nullptr wie ohne Sanitizer,
// statt das Programm zu beenden. C-Bibliotheken wie stb_vorbis prüfen das; eine riesige Länge aus
// einer kaputten Datei endet dort als Fehler beim Lesen. operator new beendet das Programm
// weiterhin, eigener C++-Code mit solchen Größen fällt also auf. OSS-Fuzz fuzzt ebenso.

// Den Namen gibt der Sanitizer vor.
#pragma clang diagnostic ignored "-Wreserved-identifier"

extern "C" const char* __asan_default_options();

extern "C" const char* __asan_default_options() {
    return "allocator_may_return_null=1";
}
