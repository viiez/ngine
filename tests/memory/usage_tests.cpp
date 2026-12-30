#include <catch2/catch_test_macros.hpp>

#include <thread>
#include <vector>

import ngine.core;
import ngine.memory;

using namespace ngine;
using memory::Category;

TEST_CASE("Usage counts allocations and peak per category", "[memory]") {
    const auto before = memory::stats(Category::Audio);
    memory::record_allocation(Category::Audio, 100);
    memory::record_allocation(Category::Audio, 50);
    memory::record_deallocation(Category::Audio, 100);

    const auto after = memory::stats(Category::Audio);
    CHECK(after.current == before.current + 50);
    CHECK(after.peak >= before.current + 150);
    CHECK(after.allocations == before.allocations + 2);
    memory::record_deallocation(Category::Audio, 50);
}

TEST_CASE("Usage counters are thread safe", "[memory]") {
    const auto before = memory::stats(Category::Scripting);
    constexpr int threads = 4;
    constexpr int iterations = 10'000;
    {
        std::vector<std::jthread> workers;
        for (int t = 0; t < threads; ++t) {
            workers.emplace_back([] {
                for (int i = 0; i < iterations; ++i) {
                    memory::record_allocation(Category::Scripting, 16);
                    memory::record_deallocation(Category::Scripting, 16);
                }
            });
        }
    }
    const auto after = memory::stats(Category::Scripting);
    CHECK(after.current == before.current);
    CHECK(after.allocations == before.allocations + threads * iterations);
}
