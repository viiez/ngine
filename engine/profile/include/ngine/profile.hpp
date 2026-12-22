// Makros für Profiling-Zonen. Module können keine Makros exportieren, deshalb liegen sie in
// diesem Header (ADR 0016). Er enthält nur Makros und darf im globalen Modulfragment stehen;
// wer ihn nutzt, braucht zusätzlich `import ngine.profile;`.
//
//   void update() {
//       NGINE_PROFILE_ZONE("update");
//       ...
//   }
//
// NGINE_PROFILE_SECTION misst ohne Tracy die CPU-Zeit für den Benchmark (R7.2),
// NGINE_PROFILE_SYSTEM setzt Zone und Abschnitt zugleich.
#pragma once

#define NGINE_PROFILE_CONCAT_IMPL(a, b) a##b
#define NGINE_PROFILE_CONCAT(a, b) NGINE_PROFILE_CONCAT_IMPL(a, b)

#if NGINE_WITH_TRACY

// Zone mit Namen und Farbe (0xRRGGBB) bis zum Ende des Blocks.
#define NGINE_PROFILE_ZONE_COLOR(zone_name, zone_color)                                            \
    static const ::ngine::profile::SourceLocation NGINE_PROFILE_CONCAT(                            \
        ngine_profile_location_, __LINE__){zone_name, __func__, __FILE__,                          \
                                           static_cast<::ngine::u32>(__LINE__), zone_color};       \
    const ::ngine::profile::Zone NGINE_PROFILE_CONCAT(ngine_profile_zone_, __LINE__) {             \
        NGINE_PROFILE_CONCAT(ngine_profile_location_, __LINE__)                                    \
    }

#else

#define NGINE_PROFILE_ZONE_COLOR(zone_name, zone_color) static_cast<void>(0)

#endif

// Zone mit Namen bis zum Ende des Blocks.
#define NGINE_PROFILE_ZONE(zone_name) NGINE_PROFILE_ZONE_COLOR(zone_name, 0)

// CPU-Zeit eines Abschnitts bis zum Ende des Blocks, auch ohne Tracy (R7.2). Der Benchmark liest
// die Summen je Frame (profile::take_section_times()); ausgeschaltet kostet es nur einen Schalter.
#define NGINE_PROFILE_SECTION(section_name)                                                        \
    static const ::ngine::profile::SectionId NGINE_PROFILE_CONCAT(                                 \
        ngine_profile_section_id_, __LINE__) = ::ngine::profile::register_section(section_name);   \
    const ::ngine::profile::SectionScope NGINE_PROFILE_CONCAT(ngine_profile_section_, __LINE__) {  \
        NGINE_PROFILE_CONCAT(ngine_profile_section_id_, __LINE__)                                  \
    }

// Zone für Tracy und Abschnitt für den Benchmark zugleich: für Systeme und andere große Schritte
// eines Frames, deren Zeit der Bericht des Benchmarks aufschlüsselt.
#define NGINE_PROFILE_SYSTEM(name)                                                                 \
    NGINE_PROFILE_ZONE(name);                                                                      \
    NGINE_PROFILE_SECTION(name)
