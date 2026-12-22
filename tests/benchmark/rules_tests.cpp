#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

import ngine.core;
import ngine.serialize;
import benchmark.rules;

using Catch::Approx;
using ngine::f64;
namespace json = ngine::json;

TEST_CASE("Benchmark runs aggregate by median, mean or best", "[benchmark]") {
    const std::vector<f64> runs{100.0, 90.0, 120.0};
    CHECK(benchmark::aggregate(runs, benchmark::Aggregate::Median, true) == Approx(100.0));
    CHECK(benchmark::aggregate(runs, benchmark::Aggregate::Mean, true) == Approx(310.0 / 3.0));
    // Best: höchste Bilder pro Sekunde, aber kürzeste Bildzeit.
    CHECK(benchmark::aggregate(runs, benchmark::Aggregate::Best, true) == Approx(120.0));
    CHECK(benchmark::aggregate(runs, benchmark::Aggregate::Best, false) == Approx(90.0));
    // Gerade Zahl: Mittel der beiden mittleren.
    const std::vector<f64> even{4.0, 1.0, 3.0, 2.0};
    CHECK(benchmark::aggregate(even, benchmark::Aggregate::Median, true) == Approx(2.5));
    CHECK(benchmark::aggregate({}, benchmark::Aggregate::Median, true) == 0.0);
}

TEST_CASE("Benchmark spread is the sample standard deviation", "[benchmark]") {
    const std::vector<f64> runs{2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0};
    // Mittel 5, Summe der Quadrate 32, geteilt durch n - 1 = 7.
    CHECK(benchmark::spread(runs) == Approx(std::sqrt(32.0 / 7.0)));
    CHECK(benchmark::spread(std::vector<f64>{3.0}) == 0.0);
}

TEST_CASE("Benchmark rules round-trip through JSON and reject mistakes", "[benchmark]") {
    const benchmark::Rules rules{.warmup_seconds = 5.0,
                                 .runs = 5,
                                 .aggregate = benchmark::Aggregate::Best,
                                 .threshold = 0.05,
                                 .spread_factor = 3.0};
    const auto parsed = benchmark::rules_from_json(benchmark::to_json(rules));
    REQUIRE(parsed.has_value());
    CHECK(*parsed == rules);

    // Fehlende Felder behalten die Werte der Basis.
    const auto partial = json::parse(R"({"runs": 7})");
    REQUIRE(partial.has_value());
    const auto merged = benchmark::rules_from_json(*partial, rules);
    REQUIRE(merged.has_value());
    CHECK(merged->runs == 7);
    CHECK(merged->aggregate == benchmark::Aggregate::Best);

    for (const char* text : {R"({"runs": 0})", R"({"aggregate": "max"})", R"({"threshold": -1})",
                             R"({"tresholds": 0.1})", R"([1, 2])"}) {
        const auto value = json::parse(text);
        REQUIRE(value.has_value());
        CHECK_FALSE(benchmark::rules_from_json(*value).has_value());
    }
}
