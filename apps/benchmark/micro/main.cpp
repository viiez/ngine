#include <catch2/benchmark/catch_benchmark_all.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <cstdio>
#include <expected>
#include <string>
#include <utility>

import ngine.core;
import ngine.filesystem;
import ngine.platform;
import benchmark.micro;
import benchmark.report;

// ngine_bench (R7.2): Mikrobenchmarks der CPU-Systeme mit Catch2. Eigenes Programm, damit die Tests
// der PRs nicht warten müssen. Alle Schalter von Catch2 gelten (--benchmark-samples, Auswahl nach
// Tag wie "[voxel]"), dazu --json und --markdown für einen Bericht mit Rechner und Commit: Der
// JSON-Reporter von Catch2 lässt Benchmarks aus.

using namespace ngine;

namespace {

benchmark::MicroReport& collected() {
    static benchmark::MicroReport report;
    return report;
}

// Sammelt die Messungen neben der Ausgabe von Catch2 auf der Konsole.
class Collector : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;

    void testCaseStarting(const Catch::TestCaseInfo& test) override {
        group_ = test.name;
    }

    void benchmarkEnded(const Catch::BenchmarkStats<>& stats) override {
        collected().results.push_back({.group = group_,
                                       .name = stats.info.name,
                                       .mean_ns = stats.mean.point.count(),
                                       .low_ns = stats.mean.lower_bound.count(),
                                       .high_ns = stats.mean.upper_bound.count(),
                                       .deviation_ns = stats.standardDeviation.point.count(),
                                       .samples = static_cast<u32>(stats.samples.size())});
    }

    void benchmarkFailed(Catch::StringRef error) override {
        log::error("Messung fehlgeschlagen in \"{}\": {}", group_, std::string{error});
    }

private:
    std::string group_;
};

bool written(const std::expected<void, std::string>& result) {
    if (!result) {
        log::error("{}", result.error());
    }
    return result.has_value();
}

} // namespace

CATCH_REGISTER_LISTENER(Collector)

int main(int argc, char* argv[]) {
    Catch::Session session;
    std::string json_path;
    std::string markdown_path;
    session.cli(
        session.cli() |
        Catch::Clara::Opt(json_path, "datei")["--json"]("Bericht als JSON schreiben") |
        Catch::Clara::Opt(markdown_path, "datei")["--markdown"]("Bericht als Markdown schreiben"));
    if (const int code = session.applyCommandLine(argc, argv); code != 0) {
        return code;
    }
    const int code = session.run();
    benchmark::MicroReport& report = collected();
    report.engine_version = benchmark::version_text(NGINE_BENCHMARK_COMMIT);
    report.system = platform::system_info();
    bool ok = true;
    if (!json_path.empty()) {
        ok = written(benchmark::write_micro(json_path, report));
    }
    if (!markdown_path.empty()) {
        ok = written(filesystem::write_text(markdown_path, benchmark::to_markdown(report))) && ok;
    }
    return code != 0 ? code : ok ? 0 : 1;
}
