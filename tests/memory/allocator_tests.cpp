#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

import ngine.core;
import ngine.memory;

using namespace ngine;
using memory::Category;

namespace {

bool is_aligned(const void* pointer, usize alignment) {
    return reinterpret_cast<std::uintptr_t>(pointer) % alignment == 0;
}

} // namespace

TEST_CASE("align_up rounds to the next multiple", "[memory][align]") {
    STATIC_REQUIRE(memory::align_up(0, 16) == 0);
    STATIC_REQUIRE(memory::align_up(1, 16) == 16);
    STATIC_REQUIRE(memory::align_up(16, 16) == 16);
    STATIC_REQUIRE(memory::align_up(17, 8) == 24);
    STATIC_REQUIRE(memory::is_power_of_two(64));
    STATIC_REQUIRE_FALSE(memory::is_power_of_two(48));
}

TEST_CASE("PoolAllocator reuses freed blocks", "[memory][pool]") {
    memory::PoolAllocator pool{24, 8, 4, Category::General};
    CHECK(pool.block_size() >= 24);

    std::vector<void*> blocks;
    for (int i = 0; i < 10; ++i) {
        blocks.push_back(pool.allocate_block());
        CHECK(is_aligned(blocks.back(), 8));
    }
    CHECK(pool.blocks_in_use() == 10);
    CHECK(pool.capacity() == 12);

    void* freed = blocks[3];
    pool.deallocate_block(freed);
    CHECK(pool.allocate_block() == freed);

    for (void* block : blocks) {
        pool.deallocate_block(block);
    }
    CHECK(pool.blocks_in_use() == 0);
    CHECK(pool.capacity() == 12);
}

TEST_CASE("ObjectPool constructs and destroys objects", "[memory][pool]") {
    struct Counted {
        explicit Counted(int& counter) : counter_{counter} {
            ++counter_;
        }
        ~Counted() {
            --counter_;
        }
        Counted(const Counted&) = delete;
        Counted& operator=(const Counted&) = delete;
        int& counter_;
        alignas(32) u8 payload[40]{};
    };

    int alive = 0;
    memory::ObjectPool<Counted> pool{8};
    std::vector<Counted*> objects;
    for (int i = 0; i < 20; ++i) {
        objects.push_back(pool.create(alive));
        CHECK(is_aligned(objects.back(), 32));
    }
    CHECK(alive == 20);
    CHECK(pool.size() == 20);
    for (Counted* object : objects) {
        pool.destroy(object);
    }
    CHECK(alive == 0);
    CHECK(pool.size() == 0);
}
