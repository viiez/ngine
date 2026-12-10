#include <catch2/catch_test_macros.hpp>

#include <optional>

import ngine.core;
import ngine.render;

// Qualitätsstufen des Renderers (R6.1), ohne GPU geprüft.

using namespace ngine;
using namespace ngine::render;

TEST_CASE("Quality levels grow from low to ultra", "[render][settings]") {
    u32 previous = 0;
    for (u32 i = 0; i < quality_count; ++i) {
        const auto quality = static_cast<Quality>(i);
        const RenderSettings settings = quality_settings(quality);
        CHECK(settings.quality == quality);
        CHECK(settings.shadow_resolution > previous);
        previous = settings.shadow_resolution;
        // Der Name führt zur selben Stufe zurück.
        CHECK(parse_quality(quality_name(quality)) == quality);
    }
    // Die Vorgabe des Renderers ist die Stufe hoch.
    CHECK(quality_settings(Quality::High).shadow_resolution == RenderSettings{}.shadow_resolution);
}

TEST_CASE("Quality names in German, English or as a number", "[render][settings]") {
    CHECK(parse_quality("Niedrig") == Quality::Low);
    CHECK(parse_quality("medium") == Quality::Medium);
    CHECK(parse_quality("2") == Quality::High);
    CHECK(parse_quality("ULTRA") == Quality::Ultra);
    CHECK_FALSE(parse_quality("episch").has_value());
}
