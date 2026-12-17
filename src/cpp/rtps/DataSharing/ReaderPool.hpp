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
 * @file ReaderPool.hpp
 */

#ifndef FASTDDS_RTPS_DATASHARING__READERPOOL_HPP
#define FASTDDS_RTPS_DATASHARING__READERPOOL_HPP

#include <fastdds/rtps/attributes/ResourceManagement.hpp>
#include <fastdds/rtps/common/CacheChange.hpp>
#include <fastdds/dds/log/Log.hpp>
#include <rtps/DataSharing/DataSharingPayloadPool.hpp>

#include <chrono>
#include <memory>

namespace eprosima {
namespace fastdds {
namespace rtps {

class ReaderPool : public DataSharingPayloadPool
{

public:

    ReaderPool (
            bool is_volatile)
        : is_volatile_(is_volatile)
        , last_sn_(c_SequenceNumber_Unknown)
    {
    }

    bool get_payload(
            uint32_t /*size*/,
            SerializedPayload_t& /*payload*/) override
    {
        // Only WriterPool can return new payloads
        return false;
    }

    bool get_payload(
            const SerializedPayload_t& data,
            SerializedPayload_t& payload) override
    {
        if (data.payload_owner == this)
        {
            payload.data = data.data;
            payload.length = data.length;
            payload.max_size = data.length;
            payload.is_serialized_key = data.is_serialized_key;
            payload.payload_owner = this;
            return true;
        }
        return false;
    }

    /**
     * Prepares and fills the change in the datasharing protocol.
     *
     * If the payload is not owned by this pool, it is assumed to be an intraprocess writer and the
     * change is direclty read from the shared history.
     *
     * @param data The serialized payload data to be used.
     * @param cache_change The cache change to be prepared.
     *
     * @return true if the change was prepared, false if the payload is not a valid
     * DataSharing payload and must be discarded.
     */
    bool get_datasharing_change(
            SerializedPayload_t& data,
            CacheChange_t& cache_change)
    {
        if (!get_payload(data, cache_change.serializedPayload))
        {
            // If owner is not this, it must be an intraprocess datasharing writer. A payload without
            // a DataSharing owner cannot be reinterpreted as a PayloadNode and must be rejected instead.
            if (nullptr == dynamic_cast<DataSharingPayloadPool*>(data.payload_owner))
            {
                return false;
            }
            PayloadNode* payload = PayloadNode::get_from_data(data.data);

            // No need to check validity, on intraprocess there is no override of payloads
            read_from_shared_history(cache_change, payload);
        }
        return true;
    }

    bool release_payload(
            SerializedPayload_t& payload) override
    {
        assert(payload.payload_owner == this);

        return DataSharingPayloadPool::release_payload(payload);
    }

    template<typename T>
    bool init_shared_segment(
            const GUID_t& writer_guid,
            const std::string& shared_dir)
    {
        segment_id_ = writer_guid;
        segment_name_ = generate_segment_name(shared_dir, writer_guid);

        std::unique_ptr<T> local_segment;
        // Open the segment
        try
        {
            local_segment = std::unique_ptr<T>(
                new T(boost::interprocess::open_read_only,
                segment_name_.c_str()));
        }
        catch (const std::exception& e)
        {
            EPROSIMA_LOG_ERROR(HISTORY_DATASHARING_PAYLOADPOOL, "Failed to open segment " << segment_name_
                                                                                          << ": " << e.what());
            return false;
        }

        // Get the pool description
        descriptor_ = local_segment->get().template find<PoolDescriptor>(descriptor_chunk_name()).first;
        if (!descriptor_)
        {
            local_segment.reset();

            EPROSIMA_LOG_ERROR(HISTORY_DATASHARING_PAYLOADPOOL,
                    "Failed to open payload pool descriptor " << segment_name_);
            return false;
        }

        // Get the history
        history_ = local_segment->get().template find<Segment::Offset>(history_chunk_name()).first;
        if (!history_)
        {
            local_segment.reset();

            EPROSIMA_LOG_ERROR(HISTORY_DATASHARING_PAYLOADPOOL, "Failed to open payload history " << segment_name_);
            return false;
        }

        // Set the reading pointer
        next_payload_ = begin();
        segment_ = std::move(local_segment);
        if (is_volatile_)
        {
            CacheChange_t ch;
            SequenceNumber_t last_sequence = c_SequenceNumber_Unknown;
            uint64_t current_end = end();
            get_next_unread_payload(ch, last_sequence, current_end);
            while (ch.sequenceNumber != SequenceNumber_t::unknown() || next_payload_ != current_end)
            {
                current_end = end();
                advance(next_payload_);
                get_next_unread_payload(ch, last_sequence, current_end);
            }
            assert(next_payload_ == current_end);
        }

        return true;
    }

    bool init_shared_memory(
            const GUID_t& writer_guid,
            const std::string& shared_dir) override
    {
        if (shared_dir.empty())
        {
            return init_shared_segment<fastdds::rtps::SharedMemSegment>(writer_guid, shared_dir);
        }
        else
        {
            return init_shared_segment<fastdds::rtps::SharedFileSegment>(writer_guid, shared_dir);
        }
    }

    bool get_next_unread_payload(
            CacheChange_t& cache_change,
            SequenceNumber_t& last_sequence_number)
    {
        return get_next_unread_payload(cache_change, last_sequence_number, end());
    }

    /**
     * When the reader will stop waiting on its stale slots, and skip them.
     * Only meaningful after @ref get_next_unread_payload returned true.
     */
    std::chrono::steady_clock::time_point stale_until() const
    {
        return stale_until_;
    }

    /**
     * Gets the next unread payload, up to @c until.
     *
     * On a stale slot (one holding a sample older than the last one read), it stops reading and stays on that slot,
     * expecting the writer to refill it soon. If the reader has been stopped on stale slots for longer than
     * a short timeout, it skips them instead, so it reaches @c until even if the writer stopped writing.
     *
     * @return true if reading stopped early on a stale slot, with no payload returned, and should be retried
     *         (see @ref stale_until).
     *         false otherwise (a payload was returned, or there is nothing else to read up to @c until).
     */
    bool get_next_unread_payload(
            CacheChange_t& cache_change,
            SequenceNumber_t& last_sequence_number,
            uint64_t until)
    {
        // How long to wait on a stale slot for the writer to refill it, before skipping it
        constexpr std::chrono::milliseconds stale_slot_timeout{10};

        bool retry = false;
        last_sequence_number = last_sn_;

        while (next_payload_ < until)
        {
            // First ensure we are not too far behind
            // This may move the next_payload_ past the until value
            if (!ensure_reading_reference_is_in_bounds() && next_payload_ >= until)
            {
                break;
            }

            // history_[next_payload_] contains the offset to the payload
            PayloadNode* payload = static_cast<PayloadNode*>(
                segment_->get_address_from_offset(history_[static_cast<uint32_t>(next_payload_)]));
            if (!read_from_shared_history(cache_change, payload))
            {
                // Overriden while retrieving. Discard and continue
                advance(next_payload_);
                EPROSIMA_LOG_WARNING(RTPS_READER, "Dirty data detected on datasharing writer " << writer());
                continue;
            }

            if (last_sn_ != c_SequenceNumber_Unknown && last_sn_ > cache_change.sequenceNumber)
            {
                // Sequence number went backwards: a payload we read earlier was a recycled node already
                // holding a newer sample.
                auto now = std::chrono::steady_clock::now();
                if (!stopped_on_stale_)
                {
                    stopped_on_stale_ = true;
                    stale_until_ = now + stale_slot_timeout;
                }

                if (now >= stale_until_)
                {
                    // The writer did not refill it in time, it may have stopped writing.
                    // Skip this slot, so the reader always makes progress.
                    advance(next_payload_);
                    continue;
                }

                // Stop reading and let the writer progress. The caller should retry later.
                retry = true;
                break;
            }

            if (!ensure_reading_reference_is_in_bounds())
            {
                // We may have been taken over and read a payload that is too far forward. Discard and continue
                continue;
            }

            last_sn_ = cache_change.sequenceNumber;
            stopped_on_stale_ = false;

            return false;
        }

        if (!retry)
        {
            // Nothing else to read up to until
            stopped_on_stale_ = false;
        }

        // Reset the data (may cause errors later on)
        cache_change.sequenceNumber = c_SequenceNumber_Unknown;
        cache_change.serializedPayload.data = nullptr;
        cache_change.serializedPayload.payload_owner = nullptr;
        return retry;
    }

    bool read_from_shared_history(
            CacheChange_t& cache_change,
            PayloadNode* payload)
    {
        // The sequence number can be unknown already, but we defer the check to the end
        cache_change.sequenceNumber = payload->sequence_number();

        cache_change.serializedPayload.data = payload->data();
        cache_change.serializedPayload.max_size = payload->data_length();
        cache_change.serializedPayload.length = payload->data_length();

        cache_change.kind = static_cast<ChangeKind_t>(payload->status());
        cache_change.writerGUID = payload->writer_GUID();
        cache_change.instanceHandle = payload->instance_handle();
        cache_change.sourceTimestamp = payload->source_timestamp();
        cache_change.write_params.sample_identity(payload->related_sample_identity());

        SequenceNumber_t check = payload->sequence_number();
        if (check == c_SequenceNumber_Unknown || check != cache_change.sequenceNumber)
        {
            // data override while processing
            cache_change.serializedPayload.data = nullptr;
            return false;
        }

        cache_change.serializedPayload.payload_owner = this;
        return true;
    }

    const SequenceNumber_t& get_last_read_sequence_number()
    {
        return last_sn_;
    }

    bool advance_to_next_payload()
    {
        if (next_payload_ < end())
        {
            advance(next_payload_);
            return true;
        }
        return false;
    }

protected:

    bool ensure_reading_reference_is_in_bounds()
    {
        constexpr std::uint64_t loop_overlap = static_cast<std::uint64_t>(1) << 32;
        auto notified_end = end();
        // Check if the next payload is too far behind, which means we have been overrun by the writer
        if (next_payload_ + loop_overlap <= notified_end)
        {
            EPROSIMA_LOG_WARNING(RTPS_READER, "Writer " << writer() << " overtook reader in datasharing pool."
                                                        << " Some changes will be missing.");

            // Point the next payload one loop behind the writer, so we can continue reading from there
            next_payload_ = notified_end - loop_overlap;
            advance(next_payload_);
            return false;
        }
        return true;
    }

private:

    using DataSharingPayloadPool::init_shared_memory;

    bool is_volatile_;              //< Whether the reader is volatile or not
    uint64_t next_payload_;         //< Index of the next history position to read
    SequenceNumber_t last_sn_;      //< Sequence number of the last read payload
    bool stopped_on_stale_ = false; //< Whether reading is stopped on stale slots
    std::chrono::steady_clock::time_point stale_until_; //< Until when to stop on stale slots before skipping them
};

}  // namespace rtps
}  // namespace fastdds
}  // namespace eprosima

#endif  // FASTDDS_RTPS_DATASHARING__READERPOOL_HPP
