// Copyright 2020 Proyectos y Sistemas de Mantenimiento SL (eProsima).
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

#include <rtps/history/TopicPayloadPoolRegistry.hpp>
#include <rtps/history/TopicPayloadPool.hpp>
#include <rtps/history/TopicPayloadPoolRegistry_impl/TopicPayloadPoolProxy.hpp>
#include <rtps/history/TopicPayloadPoolRegistry_impl/TopicPayloadPoolRegistryEntry.hpp>
#include <rtps/history/TopicPayloadPoolRegistry_impl/TopicPayloadPoolRegistry.hpp>

using namespace eprosima::fastdds::rtps;
using namespace ::testing;
using namespace std;

TEST(TopicPayloadPoolRegistryTests, basic_checks)
{
    PoolConfig cfg{ PREALLOCATED_MEMORY_MODE, 4u, 4u, 4u };

    // Same topic, same config should result on same pool
    auto pool_a1 = TopicPayloadPoolRegistry::get("topic_a", cfg);
    auto pool_a2 = TopicPayloadPoolRegistry::get("topic_a", cfg);
    EXPECT_EQ(pool_a1, pool_a2);

    // Same topic, same config should result on same pool
    auto pool_b1 = TopicPayloadPoolRegistry::get("topic_b", cfg);
    auto pool_b2 = TopicPayloadPoolRegistry::get("topic_b", cfg);
    EXPECT_EQ(pool_b1, pool_b2);

    // Different topics should be different pools
    EXPECT_NE(pool_a1, pool_b1);

    cfg.memory_policy = DYNAMIC_RESERVE_MEMORY_MODE;

    // Same topic, different policy should result on different pool.
    auto pool_a3 = TopicPayloadPoolRegistry::get("topic_a", cfg);
    EXPECT_NE(pool_a1, pool_a3);
    // And be different from the other topic.
    EXPECT_NE(pool_b1, pool_a3);

    // Releasing all references to a topic pool should automatically release the entry
    std::weak_ptr<ITopicPayloadPool> pool_wa = pool_a1;
    std::weak_ptr<ITopicPayloadPool> pool_wa3 = pool_a3;
    std::weak_ptr<ITopicPayloadPool> pool_wb = pool_b1;
    pool_a1.reset();
    pool_a2.reset();
    pool_a3.reset();
    EXPECT_TRUE(pool_wa.expired());

    // Only the pools of topic_a should have been destroyed
    EXPECT_TRUE(pool_wa3.expired());
    EXPECT_FALSE(pool_wb.expired());
}

// get() used to answer an empty pool when the last reference to the proxy of the topic
// was released on another thread between expired() and lock().
TEST(TopicPayloadPoolRegistryTests, get_while_another_thread_releases_the_pool)
{
    static constexpr uint32_t num_threads = 4u;
    static constexpr uint32_t gets_per_thread = 5000u;

    PoolConfig cfg{ PREALLOCATED_MEMORY_MODE, 4u, 4u, 4u };

    // Each thread drops its reference on every iteration, so the proxy is created and
    // destroyed continuously and the race window is walked often enough to be seen.
    std::vector<std::thread> threads;
    std::atomic<uint32_t> empty_results(0u);

    for (uint32_t i = 0; i < num_threads; i++)
    {
        threads.emplace_back([&]
                {
                    for (uint32_t j = 0; j < gets_per_thread; j++)
                    {
                        if (!TopicPayloadPoolRegistry::get("race_topic", cfg))
                        {
                            empty_results.fetch_add(1);
                        }
                    }
                });
    }

    for (std::thread& thread : threads)
    {
        thread.join();
    }

    EXPECT_EQ(empty_results.load(), 0u);
}

// A preallocated pool used to be shared with any endpoint of the same topic, even when the
// endpoint needed larger payloads than the ones the pool was created for.
TEST(TopicPayloadPoolRegistryTests, preallocated_pool_fits_larger_payloads)
{
    PoolConfig small_cfg{ PREALLOCATED_MEMORY_MODE, 16u, 4u, 4u };
    PoolConfig large_cfg{ PREALLOCATED_MEMORY_MODE, 3000u, 4u, 4u };

    auto small_pool = TopicPayloadPoolRegistry::get("topic_sizes", small_cfg);
    auto large_pool = TopicPayloadPoolRegistry::get("topic_sizes", large_cfg);
    ASSERT_TRUE(small_pool);
    ASSERT_TRUE(large_pool);
    EXPECT_NE(small_pool, large_pool);

    ASSERT_TRUE(large_pool->reserve_history(large_cfg, false));
    SerializedPayload_t payload;
    ASSERT_TRUE(large_pool->get_payload(3000u, payload));
    EXPECT_GE(payload.max_size, 3000u);
    EXPECT_TRUE(large_pool->release_payload(payload));
    EXPECT_TRUE(large_pool->release_history(large_cfg, false));

    // Endpoints with payloads that fit in the larger pool share it
    auto other_small_pool = TopicPayloadPoolRegistry::get("topic_sizes", small_cfg);
    auto other_large_pool = TopicPayloadPoolRegistry::get("topic_sizes", large_cfg);
    EXPECT_EQ(other_small_pool, large_pool);
    EXPECT_EQ(other_large_pool, large_pool);
}

// Replacing a smaller preallocated pool must not release it while the registry is locked,
// as it may have lost its last other owner on another thread in the meantime.
TEST(TopicPayloadPoolRegistryTests, replace_pool_while_another_thread_releases_it)
{
    static constexpr uint32_t num_threads = 4u;
    static constexpr uint32_t gets_per_thread = 5000u;

    PoolConfig small_cfg{ PREALLOCATED_MEMORY_MODE, 16u, 4u, 4u };
    PoolConfig large_cfg{ PREALLOCATED_MEMORY_MODE, 3000u, 4u, 4u };

    std::vector<std::thread> threads;
    std::atomic<uint32_t> empty_results(0u);

    for (uint32_t i = 0; i < num_threads; i++)
    {
        const PoolConfig cfg = (0u == i % 2u) ? small_cfg : large_cfg;
        threads.emplace_back([cfg, &empty_results]
                {
                    for (uint32_t j = 0; j < gets_per_thread; j++)
                    {
                        if (!TopicPayloadPoolRegistry::get("replace_topic", cfg))
                        {
                            empty_results.fetch_add(1);
                        }
                    }
                });
    }

    for (std::thread& thread : threads)
    {
        thread.join();
    }

    EXPECT_EQ(empty_results.load(), 0u);
}

TEST(TopicPayloadPoolRegistryTests, entries_released_with_last_pool)
{
    const auto& registry = detail::TopicPayloadPoolRegistry::instance();
    const size_t initial_size = registry->size();

    PoolConfig cfg{ PREALLOCATED_MEMORY_MODE, 4u, 4u, 4u };
    auto pool_preallocated = TopicPayloadPoolRegistry::get("topic_released", cfg);
    cfg.memory_policy = DYNAMIC_RESERVE_MEMORY_MODE;
    auto pool_dynamic = TopicPayloadPoolRegistry::get("topic_released", cfg);
    EXPECT_EQ(registry->size(), initial_size + 1u);

    // The entry is kept while any pool of the topic is in use
    pool_preallocated.reset();
    EXPECT_EQ(registry->size(), initial_size + 1u);

    // and removed when the last one is released
    pool_dynamic.reset();
    EXPECT_EQ(registry->size(), initial_size);

    // Topics used once do not accumulate entries
    for (int i = 0; i < 100; ++i)
    {
        auto pool = TopicPayloadPoolRegistry::get("topic_" + std::to_string(i), cfg);
        EXPECT_TRUE(pool);
    }
    EXPECT_EQ(registry->size(), initial_size);
}
