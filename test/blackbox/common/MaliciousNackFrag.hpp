// Copyright 2026 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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
 * @file MaliciousNackFrag.hpp
 */

#ifndef _TEST_BLACKBOX_MALICIOUSNACKFRAG_HPP_
#define _TEST_BLACKBOX_MALICIOUSNACKFRAG_HPP_

#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <fastdds/rtps/common/Guid.h>
#include <fastdds/rtps/common/Locator.h>
#include <fastdds/rtps/transport/TransportDescriptorInterface.h>
#include <fastdds/rtps/transport/TransportReceiverInterface.h>

#include "BlackboxTests.hpp"
#include "DatagramInjectionTransport.hpp"
#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"

/**
 * Send a NACK_FRAG with a chosen FragmentNumberSet to a reliable writer whose samples are fragmented.
 *
 * The NACK_FRAG is sent on behalf of a matched reader that has not acknowledged the sample. The writer has to ignore
 * it, and keep on working.
 *
 * @param low_level_transport  Transport used by the endpoints.
 * @param bitmap_base          Base of the FragmentNumberSet.
 * @param num_bits             Number of bits of the FragmentNumberSet.
 * @param bitmap               Bitmap of the FragmentNumberSet. The most significant bit of the first word is the base.
 */
inline void malicious_nack_frag_test(
        std::shared_ptr<eprosima::fastdds::rtps::TransportDescriptorInterface> low_level_transport,
        uint32_t bitmap_base,
        uint32_t num_bits,
        const std::vector<uint32_t>& bitmap)
{
    using namespace eprosima::fastrtps::rtps;
    using eprosima::fastdds::rtps::DatagramInjectionTransportDescriptor;
    using eprosima::fastdds::rtps::TransportReceiverInterface;

#if FASTDDS_IS_BIG_ENDIAN_TARGET
    constexpr octet endianness_flag = 0x00;
#else
    constexpr octet endianness_flag = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET

    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);

    auto writer_transport = std::make_shared<DatagramInjectionTransportDescriptor>(low_level_transport);
    writer.disable_builtin_transport()
            .add_user_transport_to_pparams(writer_transport)
            .datasharing_off()
            .reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
            .history_depth(10)
            .init();
    EXPECT_TRUE(writer.isInitialized());

    reader.disable_builtin_transport()
            .add_user_transport_to_pparams(low_level_transport)
            .datasharing_off()
            .reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
            .history_depth(10)
            .init();
    EXPECT_TRUE(reader.isInitialized());

    writer.wait_discovery();
    reader.wait_discovery();

    // Make the writer ignore (by turning them into PAD submessages) the ACKNACKs it receives, so the sample is
    // never acknowledged
    const EntityId_t writer_id = writer.datawriter_guid().entityId;
    writer_transport->set_datagram_mutator([writer_id](std::vector<uint8_t>& datagram)
            {
                size_t pos = 20;
                while (pos + 12 <= datagram.size())
                {
                    uint16_t length = 0;
                    std::memcpy(&length, &datagram[pos + 2], sizeof(length));
                    if (0x06 == datagram[pos] && 0 == std::memcmp(writer_id.value, &datagram[pos + 8], 4))
                    {
                        datagram[pos] = 0x01;
                    }
                    if (0 == length)
                    {
                        break;
                    }
                    pos += 4u + length;
                }
            });

    // Send a fragmented sample, which is received but not acknowledged
    auto data = default_data300kb_data_generator(1);
    reader.startReception(data);
    writer.send(data);
    EXPECT_TRUE(data.empty());
    reader.block_for_all();
    EXPECT_FALSE(writer.waitForAllAcked(std::chrono::milliseconds(100)));

    // Send the NACK_FRAG
    std::vector<octet> datagram = {'R', 'T', 'P', 'S', 0x02, 0x03, 0x01, 0x0f};
    auto append = [&datagram](const void* value, size_t size)
            {
                const octet* bytes = static_cast<const octet*>(value);
                datagram.insert(datagram.end(), bytes, bytes + size);
            };
    auto append_uint32 = [&append](uint32_t value)
            {
                append(&value, sizeof(value));
            };
    const GUID_t reader_guid = reader.datareader_guid();
    append(reader_guid.guidPrefix.value, GuidPrefix_t::size);
    const octet submessage[2] = {0x12, endianness_flag};
    append(submessage, sizeof(submessage));
    const uint16_t submessage_length = static_cast<uint16_t>(28 + 4 * bitmap.size());
    append(&submessage_length, sizeof(submessage_length));
    append(reader_guid.entityId.value, EntityId_t::size);
    append(writer_id.value, EntityId_t::size);
    append_uint32(0);            // writerSN.high
    append_uint32(1);            // writerSN.low
    append_uint32(bitmap_base);
    append_uint32(num_bits);
    for (uint32_t word : bitmap)
    {
        append_uint32(word);
    }
    append_uint32(1);            // count

    Locator_t locator;
    for (TransportReceiverInterface* receiver : writer_transport->get_receivers())
    {
        receiver->OnDataReceived(datagram.data(), static_cast<uint32_t>(datagram.size()), locator, locator);
    }

    // Let the writer answer it
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // The writer still works, and all its samples are acknowledged once it processes the ACKNACKs
    data = default_data300kb_data_generator(1);
    reader.startReception(data);
    writer.send(data);
    EXPECT_TRUE(data.empty());
    reader.block_for_all();
    writer_transport->set_datagram_mutator(nullptr);
    EXPECT_TRUE(writer.waitForAllAcked(std::chrono::seconds(10)));
}

#endif // _TEST_BLACKBOX_MALICIOUSNACKFRAG_HPP_
