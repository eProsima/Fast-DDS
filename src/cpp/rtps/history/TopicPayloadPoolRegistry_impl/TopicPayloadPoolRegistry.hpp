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

/**
 * @file TopicPayloadPoolRegistry.hpp
 */

#ifndef RTPS_HISTORY_TOPICPAYLOADPOOLREGISTRY_IMPL_TOPICPAYLOADPOOLREGISTRY_HPP
#define RTPS_HISTORY_TOPICPAYLOADPOOLREGISTRY_IMPL_TOPICPAYLOADPOOLREGISTRY_HPP

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace eprosima {
namespace fastdds {
namespace rtps {
namespace detail {

class TopicPayloadPoolRegistry
{
private:

    TopicPayloadPoolRegistry() = default;

public:

    /// @return reference to singleton instance
    static const std::shared_ptr<TopicPayloadPoolRegistry>& instance()
    {
        static std::shared_ptr<TopicPayloadPoolRegistry> pool_registry_instance(new TopicPayloadPoolRegistry());
        return pool_registry_instance;
    }

    /**
     * Get the pool of a topic for the memory policy of a configuration.
     *
     * A live pool of the topic is shared, except for a preallocated pool whose payloads are
     * smaller than @c config.payload_initial_size, which is replaced by a new one.
     *
     * @param topic_name  name of the topic.
     * @param config      pool configuration of the requesting endpoint.
     *
     * @return pool for the requesting endpoint, or nullptr for an unknown memory policy.
     */
    std::shared_ptr<TopicPayloadPoolProxy> get(
            const std::string& topic_name,
            const BasicPoolConfig& config)
    {
        // Declared before the lock, so that a pool which is not reused is released after
        // mutex_ is unlocked: this may be its last reference, and releasing it calls
        // release(), which locks mutex_.
        std::shared_ptr<TopicPayloadPoolProxy> existing_pool;
        std::lock_guard<std::mutex> lock(mutex_);

        auto it = pool_map_.find(topic_name);
        if (it == pool_map_.end())
        {
            it = pool_map_.emplace(topic_name, TopicPayloadPoolRegistryEntry()).first;
        }

        switch (config.memory_policy)
        {
            case PREALLOCATED_MEMORY_MODE:
                // A preallocated pool hands out payloads of the size it was created with, so
                // it is only reused when they are large enough for the requesting endpoint.
                // Otherwise a new pool takes its place in the entry, and the endpoints already
                // using the smaller one keep it.
                existing_pool = it->second.pool_for_preallocated.lock();
                if (existing_pool && existing_pool->payload_size() < config.payload_initial_size)
                {
                    it->second.pool_for_preallocated.reset();
                }
                return do_get(it->second.pool_for_preallocated, topic_name, config);
            case PREALLOCATED_WITH_REALLOC_MEMORY_MODE:
                return do_get(it->second.pool_for_preallocated_realloc, topic_name, config);
            case DYNAMIC_RESERVE_MEMORY_MODE:
                return do_get(it->second.pool_for_dynamic, topic_name, config);
            case DYNAMIC_REUSABLE_MEMORY_MODE:
                return do_get(it->second.pool_for_dynamic_reusable, topic_name, config);
        }

        return nullptr;
    }

    /**
     * @return number of topics with an entry in the registry.
     */
    size_t size()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return pool_map_.size();
    }

private:

    std::shared_ptr<TopicPayloadPoolProxy> do_get(
            std::weak_ptr<TopicPayloadPoolProxy>& ptr,
            const std::string& topic_name,
            const BasicPoolConfig& config)
    {
        // Lock first: expired() followed by lock() is a race by construction, because the
        // owners of a proxy release their references without holding mutex_. A proxy whose
        // last owner is being destroyed right here would answer 'alive' to expired() and
        // then hand out an empty pointer. Replacing such a proxy with a fresh one is
        // harmless: two pools for the same topic coexist only for as long as it takes the
        // old one to finish dying, and every proxy is self-contained.
        std::shared_ptr<TopicPayloadPoolProxy> existing_pool = ptr.lock();
        if (existing_pool)
        {
            return existing_pool;
        }

        // When the last reference to the proxy goes away, remove the entry of its
        // topic if no other pool uses it, so that entries do not pile up for topics
        // that are no longer in use.
        std::weak_ptr<TopicPayloadPoolRegistry> registry = instance();
        std::shared_ptr<TopicPayloadPoolProxy> new_ptr(
            new TopicPayloadPoolProxy(topic_name, config),
            [registry, topic_name](TopicPayloadPoolProxy* proxy)
            {
                delete proxy;
                std::shared_ptr<TopicPayloadPoolRegistry> instance = registry.lock();
                if (instance)
                {
                    instance->release(topic_name);
                }
            });
        ptr = new_ptr;
        return new_ptr;
    }

    /**
     * Remove the entry of a topic when none of its pools is in use anymore.
     *
     * Called when the last reference to a pool of the topic is released.
     *
     * @param topic_name name of the topic whose pool was released.
     */
    void release(
            const std::string& topic_name)
    {
        std::lock_guard<std::mutex> lock(mutex_);

        auto it = pool_map_.find(topic_name);
        if (it != pool_map_.end() &&
                it->second.pool_for_preallocated.expired() &&
                it->second.pool_for_preallocated_realloc.expired() &&
                it->second.pool_for_dynamic.expired() &&
                it->second.pool_for_dynamic_reusable.expired())
        {
            pool_map_.erase(it);
        }
    }

    std::mutex mutex_;
    std::unordered_map<std::string, TopicPayloadPoolRegistryEntry> pool_map_;

};

}  // namespace detail
}  // namespace rtps
}  // namespace fastdds
}  // namespace eprosima

#endif  // RTPS_HISTORY_TOPICPAYLOADPOOLREGISTRY_IMPL_TOPICPAYLOADPOOLREGISTRY_HPP
