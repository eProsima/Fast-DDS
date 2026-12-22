// Copyright 2019 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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

#include "BlackboxTests.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include <fastcdr/exceptions/NotEnoughMemoryException.h>
#include <fastdds/dds/core/policy/ParameterTypes.hpp>
#include <fastdds/dds/topic/TypeSupport.hpp>
#include <fastdds/rtps/common/CDRMessage_t.hpp>
#include <fastdds/rtps/common/InstanceHandle.hpp>
#include <fastdds/rtps/common/SerializedPayload.hpp>
#include <fastdds/rtps/transport/test_UDPv4TransportDescriptor.hpp>

#include "../types/HelloWorldPubSubTypes.hpp"
#include "../types/KeyedHelloWorldPubSubTypes.hpp"
#include "../types/KeyedStringPubSubTypes.hpp"
#include "../utils/filter_helpers.hpp"
#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"
#include "UDPMessageSender.hpp"

TEST(KeyedTopic, RegistrationNonKeyedFail)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_helloworld_data_generator(2);

    for (auto data_sample : data)
    {
        // Register instances
        EXPECT_EQ(writer.register_instance(data_sample), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
    }
}

TEST(KeyedTopic, RegistrationSuccess)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_keyedhelloworld_data_generator(2);

    for (auto data_sample : data)
    {
        // Register instances
        EXPECT_NE(writer.register_instance(data_sample), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
    }
}

TEST(KeyedTopic, RegistrationFail)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            resource_limits_max_instances(1).
            init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    EXPECT_NE(writer.register_instance(data.front()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
}

TEST(KeyedTopic, UnregistrationFail)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            resource_limits_max_instances(1).
            init();

    ASSERT_TRUE(writer.isInitialized());

    eprosima::fastdds::rtps::InstanceHandle_t handle;
    handle.value[0] = 1;

    auto data = default_keyedhelloworld_data_generator(1);

    ASSERT_FALSE(writer.unregister_instance(data.front(), handle));
}

TEST(KeyedTopic, DisposeFail)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            resource_limits_max_instances(1).
            init();

    ASSERT_TRUE(writer.isInitialized());

    eprosima::fastdds::rtps::InstanceHandle_t handle;
    handle.value[0] = 1;

    auto data = default_keyedhelloworld_data_generator(1);

    ASSERT_FALSE(writer.dispose(data.front(), handle));
}

TEST(KeyedTopic, RegistrationAfterUnregistration)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            resource_limits_max_instances(1).
            init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    EXPECT_NE(instance_handle_1, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.unregister_instance(data.front(), instance_handle_1));
    ASSERT_FALSE(writer.unregister_instance(data.front(), instance_handle_1));
    EXPECT_NE(writer.register_instance(data.back()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.front()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.unregister_instance(data.back(), eprosima::fastdds::rtps::c_InstanceHandle_Unknown));
    ASSERT_FALSE(writer.unregister_instance(data.back(), eprosima::fastdds::rtps::c_InstanceHandle_Unknown));
    EXPECT_NE(writer.register_instance(data.front()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
}

TEST(KeyedTopic, RegistrationAfterDispose)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            resource_limits_max_instances(1).
            init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    EXPECT_NE(instance_handle_1, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.dispose(data.front(), instance_handle_1));
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.unregister_instance(data.front(), instance_handle_1));
    EXPECT_NE(writer.register_instance(data.back()), eprosima::fastdds::rtps::c_InstanceHandle_Unknown);
}

TEST(KeyedTopic, UnregisterWhenHistoryKeepAll)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            history_kind(eprosima::fastdds::dds::KEEP_ALL_HISTORY_QOS).
            init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_keyedhelloworld_data_generator();

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    auto instance_handle_2 = writer.register_instance(*(++data.begin()));

    writer.send(data);
    // In this test all data should be sent.
    EXPECT_EQ(data.size(), static_cast<size_t>(0));

    data = default_keyedhelloworld_data_generator(2);

    ASSERT_TRUE(writer.unregister_instance(data.front(), instance_handle_1));
    ASSERT_TRUE(writer.unregister_instance(data.back(), instance_handle_2));
}

// Regression test for redmine issue #20239
TEST(KeyedTopic, DataWriterAlwaysSendTheSerializedKeyViaInlineQoS)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    auto test_transport = std::make_shared<eprosima::fastdds::rtps::test_UDPv4TransportDescriptor>();

    bool writer_sends_inline_qos = true;
    bool writer_sends_pid_key_hash = true;

    test_transport->drop_data_messages_filter_ = [&writer_sends_inline_qos,
                    &writer_sends_pid_key_hash](eprosima::fastdds::rtps::CDRMessage_t& msg) -> bool
            {
                // Check for inline_qos
                uint8_t flags = msg.buffer[msg.pos - 3];
                auto old_pos = msg.pos;

                // Skip extraFlags, read octetsToInlineQos, and calculate inline qos position.
                msg.pos += 2;
                uint16_t to_inline_qos = eprosima::fastdds::helpers::cdr_parse_u16(
                    (char*)&msg.buffer[msg.pos]);
                msg.pos += 2;

                uint32_t inline_qos_pos = msg.pos + to_inline_qos;

                // Filters are only applied to user data
                // no need to check if the packets comer from a builtin

                writer_sends_inline_qos &= static_cast<bool>((flags & (1 << 1)));

                // Stop seeking if inline qos are not present
                // Fail the test afterwards
                if (!writer_sends_inline_qos)
                {
                    return false;
                }
                else
                {
                    // Process inline qos
                    msg.pos = inline_qos_pos;
                    bool key_hash_was_found = false;
                    while (msg.pos < msg.length)
                    {
                        uint16_t pid = eprosima::fastdds::helpers::cdr_parse_u16(
                            (char*)&msg.buffer[msg.pos]);
                        msg.pos += 2;
                        uint16_t plen = eprosima::fastdds::helpers::cdr_parse_u16(
                            (char*)&msg.buffer[msg.pos]);
                        msg.pos += 2;
                        uint32_t next_pos = msg.pos + plen;

                        if (pid == eprosima::fastdds::dds::PID_KEY_HASH)
                        {
                            key_hash_was_found = true;
                        }
                        else if (pid == eprosima::fastdds::dds::PID_SENTINEL)
                        {
                            break;
                        }

                        msg.pos = next_pos;
                    }

                    writer_sends_pid_key_hash &= key_hash_was_found;
                    msg.pos = old_pos;
                }

                // Do not drop the packet in any case
                return false;
            };

    writer.
            disable_builtin_transport().
            add_user_transport_to_pparams(test_transport).
            init();

    ASSERT_TRUE(writer.isInitialized());

    reader.
            expect_inline_qos(false).
            init();

    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_keyedhelloworld_data_generator(5);

    reader.startReception(data);
    writer.send(data);

    // In this test all data should be sent.
    EXPECT_TRUE(data.empty());
    reader.block_for_all();

    EXPECT_TRUE(writer_sends_inline_qos);
    EXPECT_TRUE(writer_sends_pid_key_hash);
}

// Check that compute_key is called with a key-only payload when KEY_HASH is not present
TEST(KeyedTopic, key_only_payload)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    struct TestTypeSupport : public KeyedHelloWorldPubSubType
    {
        typedef KeyedHelloWorldPubSubType::type type;

        bool compute_key(
                eprosima::fastdds::rtps::SerializedPayload_t& payload,
                eprosima::fastdds::rtps::InstanceHandle_t& ihandle,
                bool force_md5 = false) override
        {
            if (payload.is_serialized_key)
            {
                // Count the number of times compute_key is called with a key-only payload
                std::lock_guard<std::mutex> lock(mtx_);
                key_only_payload_count_++;
                cv_.notify_all();
            }

            return KeyedHelloWorldPubSubType::compute_key(payload, ihandle, force_md5);
        }

        bool compute_key(
                const void* const data,
                eprosima::fastdds::rtps::InstanceHandle_t& ihandle,
                bool force_md5 = false) override
        {
            return KeyedHelloWorldPubSubType::compute_key(data, ihandle, force_md5);
        }

        uint32_t nb_of_times_called_with_key_only_payload() const
        {
            std::lock_guard<std::mutex> lock(mtx_);
            return key_only_payload_count_;
        }

        void wait_for_key_only_payload(
                std::uint32_t min_value)
        {
            std::unique_lock<std::mutex> lock(mtx_);
            cv_.wait(lock, [this, min_value]()
                    {
                        return key_only_payload_count_ >= min_value;
                    });
        }

    private:

        mutable std::mutex mtx_;
        std::condition_variable cv_;
        std::uint32_t key_only_payload_count_ = 0;
    };

    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<TestTypeSupport> writer(TEST_TOPIC_NAME);
    PubSubReader<TestTypeSupport> reader(TEST_TOPIC_NAME);

    // Set custom reader locator so we can send hand-crafted data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    reader.disable_builtin_transport().
            add_user_transport_to_pparams(udp_transport).
            init();
    ASSERT_TRUE(reader.isInitialized());

    writer.disable_builtin_transport().
            add_user_transport_to_pparams(udp_transport).
            init();
    ASSERT_TRUE(writer.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_keyedhelloworld_data_generator(2);
    reader.startReception(data);
    // Send data
    writer.send(data);
    EXPECT_TRUE(data.empty());
    reader.block_for_all();

    // Check that compute_key was not called with a key-only payload when KEY_HASH is present
    auto ts = std::dynamic_pointer_cast<TestTypeSupport>(reader.get_type_support());
    ASSERT_TRUE(ts != nullptr);
    EXPECT_EQ(ts->nb_of_times_called_with_key_only_payload(), 0u);

    UDPMessageSender fake_msg_sender;

    // Send hand-crafted data
    {
        auto writer_guid = writer.datawriter_guid();

        struct KeyOnlyPayloadPacket
        {
            std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
            std::array<uint8_t, 2> protocol_version{ {2, 3} };
            std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
            GuidPrefix_t sender_prefix{};

            struct DataSubMsg
            {
                struct Header
                {
                    uint8_t submessage_id = 0x15;
    #if FASTDDS_IS_BIG_ENDIAN_TARGET
                    uint8_t flags = 0x08;
    #else
                    uint8_t flags = 0x09;
    #endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                    uint16_t octets_to_next_header = 28;
                    uint16_t extra_flags = 0;
                    uint16_t octets_to_inline_qos = 16;
                    EntityId_t reader_id{};
                    EntityId_t writer_id{};
                    SequenceNumber_t sn{ 3 };
                };

                struct SerializedData
                {
                    uint8_t encapsulation[2] = {0x00, CDR_LE};
                    uint8_t encapsulation_opts[2] = {0x00, 0x00};
                    uint8_t data[4] = {0x0A, 0x00, 0x00, 0x00};
                };

                Header header;
                SerializedData payload;
            }
            data;
        };

        KeyOnlyPayloadPacket key_only_packet{};
        key_only_packet.sender_prefix = writer_guid.guidPrefix;
        key_only_packet.data.header.writer_id = writer_guid.entityId;
        key_only_packet.data.header.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(key_only_packet));
        msg.init(reinterpret_cast<octet*>(&key_only_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Wait for key-only compute key to be called
    ts->wait_for_key_only_payload(1);

    // Send hand-crafted data frags
    {
        auto writer_guid = writer.datawriter_guid();

        struct KeyOnlyPayloadTwoFragmentsPacket
        {
            std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
            std::array<uint8_t, 2> protocol_version{ {2, 3} };
            std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
            GuidPrefix_t sender_prefix{};

            struct DataFragSubMsg
            {
                struct Header
                {
                    uint8_t submessage_id = 0x16;
    #if FASTDDS_IS_BIG_ENDIAN_TARGET
                    uint8_t flags = 0x04;
    #else
                    uint8_t flags = 0x05;
    #endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                    uint16_t octets_to_next_header = 36;
                    uint16_t extra_flags = 0;
                    uint16_t octets_to_inline_qos = 28;
                    EntityId_t reader_id{};
                    EntityId_t writer_id{};
                    SequenceNumber_t sn{ 4 };
                    uint32_t fragment_starting_num = 1;
                    uint16_t fragments_in_submessage = 1;
                    uint16_t fragment_size = 4;
                    uint32_t sample_size = 8;
                };

                struct SerializedData
                {
                    uint8_t data[4] = {0x00, 0x00, 0x00, 0x00};
                };

                Header header;
                SerializedData payload;
            }
            data[2];
        };

        KeyOnlyPayloadTwoFragmentsPacket fragments_packet{};
        fragments_packet.sender_prefix = writer_guid.guidPrefix;

        // First fragment with encapsulation header
        fragments_packet.data[0].header.writer_id = writer_guid.entityId;
        fragments_packet.data[0].header.reader_id = reader.datareader_guid().entityId;
        fragments_packet.data[0].header.fragment_starting_num = 1;
        fragments_packet.data[0].payload.data[1] = CDR_LE;

        // Second fragment with serialized key
        fragments_packet.data[1].header.writer_id = writer_guid.entityId;
        fragments_packet.data[1].header.reader_id = reader.datareader_guid().entityId;
        fragments_packet.data[1].header.fragment_starting_num = 2;
        fragments_packet.data[1].payload.data[0] = 0x0B;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(fragments_packet));
        msg.init(reinterpret_cast<octet*>(&fragments_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Wait for key-only compute key to be called
    ts->wait_for_key_only_payload(2);
}

/**
 * @test Regression test for redmine issue #25927
 *
 * The type support reuses its key buffer between calls to compute_key(). A string key moves the alignment padding of
 * the key member that follows it, and Fast CDR skips that padding without writing it. If the key buffer is not
 * cleared, the padding keeps bytes of previously serialized keys, so the same key can get a different instance handle
 * each time it is written, and a KEEP_LAST writer keeps more than one sample of the same key.
 *
 * The writer writes two keys with strings of different lengths, twice. A late joining reader must only receive the
 * last sample of each key.
 */
TEST(KeyedTopic, instance_handle_does_not_depend_on_previous_keys)
{
    PubSubWriter<KeyedStringPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedStringPubSubType> reader(TEST_TOPIC_NAME);

    writer.
            reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).
            durability_kind(eprosima::fastdds::dds::TRANSIENT_LOCAL_DURABILITY_QOS).
            history_kind(eprosima::fastdds::dds::KEEP_LAST_HISTORY_QOS).
            history_depth(1).
            init();
    ASSERT_TRUE(writer.isInitialized());

    auto make_sample = [](
        const std::string& name,
        int32_t id,
        uint32_t index)
            {
                KeyedString sample;
                sample.name(name);
                sample.id(id);
                sample.index(index);
                return sample;
            };

    std::list<KeyedString> data {
        make_sample("short key", 1, 1),
        make_sample("a much longer key", 1, 2),
        make_sample("short key", 1, 3),
        make_sample("a much longer key", 1, 4)
    };
    std::list<KeyedString> expected(std::next(data.begin(), 2), data.end());

    writer.send(data);
    ASSERT_TRUE(data.empty());

    reader.
            reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).
            durability_kind(eprosima::fastdds::dds::TRANSIENT_LOCAL_DURABILITY_QOS).
            history_kind(eprosima::fastdds::dds::KEEP_ALL_HISTORY_QOS).
            init();
    ASSERT_TRUE(reader.isInitialized());

    reader.wait_discovery();

    // The reader fails the test if it receives a sample that is not expected, such as the first sample of a key.
    reader.startReception(expected);
    EXPECT_EQ(expected.size(), reader.block_for_all(std::chrono::seconds(5)));
    EXPECT_TRUE(reader.data_not_received().empty());
}

namespace {

using eprosima::fastdds::rtps::octet;

KeyedString make_keyed_string(
        std::size_t key_length,
        uint32_t index)
{
    KeyedString sample;
    sample.name(std::string(key_length, 'K'));
    sample.id(1);
    sample.index(index);
    return sample;
}

/**
 * Sends samples of type KeyedString to a DataReader on behalf of a matched DataWriter, without the KEY_HASH parameter.
 * The DataReader has to compute the key from the payload.
 */
class NoKeyHashSender
{
public:

    NoKeyHashSender(
            const eprosima::fastdds::rtps::GUID_t& writer_guid,
            const eprosima::fastdds::rtps::GUID_t& reader_guid,
            const eprosima::fastdds::rtps::Locator_t& reader_locator)
        : writer_guid_(writer_guid)
        , reader_guid_(reader_guid)
        , reader_locator_(reader_locator)
    {
    }

    //! Send the sample in a DATA submessage
    void send_data(
            const KeyedString& sample,
            uint32_t sequence_number)
    {
        std::vector<octet> payload = serialize(sample);

        std::vector<octet> msg = rtps_header();
        // Flags: payload contains data, and there is no inline QoS
        append_submessage_header(msg, 0x15, 0x04, static_cast<uint16_t>(20 + payload.size()));
        append_entities(msg, 16, sequence_number);
        msg.insert(msg.end(), payload.begin(), payload.end());
        send(msg);
    }

    //! Send the sample in several DATA_FRAG submessages, each one in its own RTPS message
    void send_data_frags(
            const KeyedString& sample,
            uint32_t sequence_number)
    {
        constexpr uint16_t fragment_size = 128;

        std::vector<octet> payload = serialize(sample);
        uint32_t sample_size = static_cast<uint32_t>(payload.size());
        ASSERT_GT(sample_size, fragment_size);

        uint32_t fragment_number = 1;
        for (uint32_t pos = 0; pos < sample_size; pos += fragment_size)
        {
            uint32_t length = (std::min)(static_cast<uint32_t>(fragment_size), sample_size - pos);

            std::vector<octet> msg = rtps_header();
            // Flags: payload contains data, and there is no inline QoS
            append_submessage_header(msg, 0x16, 0x00, static_cast<uint16_t>(32 + length));
            append_entities(msg, 28, sequence_number);
            append(msg, fragment_number++);
            append(msg, static_cast<uint16_t>(1));
            append(msg, fragment_size);
            append(msg, sample_size);
            msg.insert(msg.end(), payload.begin() + pos, payload.begin() + pos + length);
            send(msg);
        }
    }

private:

    template<typename T>
    static void append(
            std::vector<octet>& msg,
            const T& value)
    {
        const octet* begin = reinterpret_cast<const octet*>(&value);
        msg.insert(msg.end(), begin, begin + sizeof(T));
    }

    static std::vector<octet> serialize(
            const KeyedString& sample)
    {
        KeyedStringPubSubType type;
        eprosima::fastdds::rtps::SerializedPayload_t payload(
            type.calculate_serialized_size(&sample, eprosima::fastdds::dds::XCDR_DATA_REPRESENTATION));
        EXPECT_TRUE(type.serialize(&sample, payload, eprosima::fastdds::dds::XCDR_DATA_REPRESENTATION));
        std::vector<octet> ret(payload.data, payload.data + payload.length);
        // Submessages are aligned to 4 bytes
        ret.resize((ret.size() + 3u) & ~static_cast<std::size_t>(3u), 0);
        return ret;
    }

    std::vector<octet> rtps_header() const
    {
        std::vector<octet> msg{ 'R', 'T', 'P', 'S', 2, 3, 0x01, 0x0F };
        msg.insert(msg.end(), writer_guid_.guidPrefix.value, writer_guid_.guidPrefix.value + 12);
        return msg;
    }

    static void append_submessage_header(
            std::vector<octet>& msg,
            octet id,
            octet flags,
            uint16_t length)
    {
#if !FASTDDS_IS_BIG_ENDIAN_TARGET
        flags |= 0x01;
#endif  // !FASTDDS_IS_BIG_ENDIAN_TARGET
        msg.push_back(id);
        msg.push_back(flags);
        append(msg, length);
    }

    void append_entities(
            std::vector<octet>& msg,
            uint16_t octets_to_inline_qos,
            uint32_t sequence_number) const
    {
        append(msg, static_cast<uint16_t>(0));
        append(msg, octets_to_inline_qos);
        msg.insert(msg.end(), reader_guid_.entityId.value, reader_guid_.entityId.value + 4);
        msg.insert(msg.end(), writer_guid_.entityId.value, writer_guid_.entityId.value + 4);
        append(msg, static_cast<int32_t>(0));
        append(msg, sequence_number);
    }

    void send(
            std::vector<octet>& msg)
    {
        eprosima::fastdds::rtps::CDRMessage_t cdr_msg(0);
        uint32_t length = static_cast<uint32_t>(msg.size());
        cdr_msg.init(msg.data(), length);
        cdr_msg.length = length;
        cdr_msg.pos = length;
        sender_.send(cdr_msg, reader_locator_);
    }

    eprosima::fastdds::rtps::GUID_t writer_guid_;
    eprosima::fastdds::rtps::GUID_t reader_guid_;
    eprosima::fastdds::rtps::Locator_t reader_locator_;
    UDPMessageSender sender_;
};

//! Create a DataWriter and a DataReader that receives in a known UDP port, and wait until they match.
template<typename ReaderType>
void init_no_key_hash_test(
        PubSubWriter<KeyedStringPubSubType>& writer,
        PubSubReader<ReaderType>& reader,
        eprosima::fastdds::dds::ReliabilityQosPolicyKind reliability,
        eprosima::fastdds::rtps::Locator_t& reader_locator)
{
    auto udp_transport = std::make_shared<eprosima::fastdds::rtps::UDPv4TransportDescriptor>();

    ASSERT_TRUE(eprosima::fastdds::rtps::IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = global_port;

    reader.
            reliability(reliability).
            add_to_unicast_locator_list("127.0.0.1", global_port).
            disable_builtin_transport().
            add_user_transport_to_pparams(udp_transport).
            init();
    ASSERT_TRUE(reader.isInitialized());

    writer.
            reliability(reliability).
            disable_builtin_transport().
            add_user_transport_to_pparams(udp_transport).
            init();
    ASSERT_TRUE(writer.isInitialized());

    writer.wait_discovery();
    reader.wait_discovery();
}

/**
 * The maximum key size of the generated types counts an unbounded string as 255 characters. Check that a DataReader
 * receives samples without KEY_HASH whose string key is at that limit, just above it, and well above it.
 */
void test_long_string_key_without_key_hash(
        eprosima::fastdds::dds::ReliabilityQosPolicyKind reliability)
{
    PubSubWriter<KeyedStringPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedStringPubSubType> reader(TEST_TOPIC_NAME);
    eprosima::fastdds::rtps::Locator_t reader_locator;
    ASSERT_NO_FATAL_FAILURE(init_no_key_hash_test(writer, reader, reliability, reader_locator));

    NoKeyHashSender sender(writer.datawriter_guid(), reader.datareader_guid(), reader_locator);

    uint32_t sequence_number = 0;
    for (std::size_t key_length : {10u, 255u, 256u, 300u, 5000u})
    {
        KeyedString sample = make_keyed_string(key_length, ++sequence_number);
        reader.startReception(std::list<KeyedString>{sample});
        sender.send_data(sample, sequence_number);
        EXPECT_EQ(1u, reader.block_for_all(std::chrono::seconds(5))) << "Key of " << key_length << " characters";
    }

    // The same long key in a fragmented sample
    KeyedString sample = make_keyed_string(300u, ++sequence_number);
    reader.startReception(std::list<KeyedString>{sample});
    sender.send_data_frags(sample, sequence_number);
    EXPECT_EQ(1u, reader.block_for_all(std::chrono::seconds(5))) << "Fragmented sample";
}

struct ThrowNotEnoughMemory
{
    static void raise()
    {
        throw eprosima::fastcdr::exception::NotEnoughMemoryException(
                  eprosima::fastcdr::exception::NotEnoughMemoryException::NOT_ENOUGH_MEMORY_MESSAGE_DEFAULT);
    }

};

struct ThrowStdException
{
    static void raise()
    {
        throw std::length_error("Key too long");
    }

};

/**
 * Type support whose compute_key_ctx() throws when the key is long, like the one generated by the versions of
 * Fast DDS-Gen that serialize the key into a buffer of fixed size without catching the exceptions of Fast CDR.
 */
template<typename Thrower>
struct ThrowingKeyTypeSupport : public KeyedStringPubSubType
{
    typedef KeyedStringPubSubType::type type;
    using KeyedStringPubSubType::compute_key_ctx;

    bool compute_key_ctx(
            const std::shared_ptr<eprosima::fastdds::dds::TopicDataType::Context>& context,
            eprosima::fastdds::rtps::SerializedPayload_t& payload,
            eprosima::fastdds::rtps::InstanceHandle_t& handle,
            bool force_md5) override
    {
        if (payload.length > max_serialized_type_size)
        {
            Thrower::raise();
        }
        return KeyedStringPubSubType::compute_key_ctx(context, payload, handle, force_md5);
    }

};

/**
 * Check that a DataReader drops the samples without KEY_HASH whose key cannot be computed because the type support
 * throws, and that it keeps receiving the following ones.
 */
template<typename Thrower>
void test_compute_key_throws(
        eprosima::fastdds::dds::ReliabilityQosPolicyKind reliability)
{
    PubSubWriter<KeyedStringPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<ThrowingKeyTypeSupport<Thrower>> reader(TEST_TOPIC_NAME);
    eprosima::fastdds::rtps::Locator_t reader_locator;
    ASSERT_NO_FATAL_FAILURE(init_no_key_hash_test(writer, reader, reliability, reader_locator));

    NoKeyHashSender sender(writer.datawriter_guid(), reader.datareader_guid(), reader_locator);

    // The reader fails the test if it receives a sample that is not in this list, such as the ones with a long key
    KeyedString first = make_keyed_string(10u, 1);
    KeyedString last = make_keyed_string(10u, 4);
    reader.startReception(std::list<KeyedString>{first, last});

    sender.send_data(first, 1);
    sender.send_data(make_keyed_string(300u, 2), 2);
    sender.send_data_frags(make_keyed_string(300u, 3), 3);
    sender.send_data(last, 4);

    EXPECT_EQ(2u, reader.block_for_all(std::chrono::seconds(5)));
    EXPECT_TRUE(reader.data_not_received().empty());
}

} // namespace

/*
 * Regression tests for GHSA-qfxv-qf7x-8mg8
 *
 * The generated compute_key() serialized the key into a buffer that counts an unbounded string as 255 characters.
 * With a longer key, the exception thrown by Fast CDR was not caught on the reception thread when the DataReader
 * computed the key of a sample without KEY_HASH, and the process was terminated.
 */
TEST(KeyedTopic, long_string_key_without_key_hash_best_effort)
{
    test_long_string_key_without_key_hash(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
}

TEST(KeyedTopic, long_string_key_without_key_hash_reliable)
{
    test_long_string_key_without_key_hash(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
}

/*
 * Regression tests for GHSA-qfxv-qf7x-8mg8
 *
 * Applications can keep using type supports generated before the fix of Fast DDS-Gen, or written by hand.
 */
TEST(KeyedTopic, compute_key_throws_fastcdr_exception_best_effort)
{
    test_compute_key_throws<ThrowNotEnoughMemory>(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
}

TEST(KeyedTopic, compute_key_throws_fastcdr_exception_reliable)
{
    test_compute_key_throws<ThrowNotEnoughMemory>(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
}

TEST(KeyedTopic, compute_key_throws_std_exception_best_effort)
{
    test_compute_key_throws<ThrowStdException>(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
}

TEST(KeyedTopic, compute_key_throws_std_exception_reliable)
{
    test_compute_key_throws<ThrowStdException>(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
}

/* Uncomment when DDS API supports NO_WRITERS_ALIVE
   TEST(KeyedTopic, WriteSamplesBestEffort)
   {
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    writer.
    resource_limits_max_instances(1).
    reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(writer.isInitialized());

    reader.
    resource_limits_max_instances(1).
    reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    EXPECT_NE(instance_handle_1, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    reader.startReception(data);
    // Send data
    writer.send(data);
    // In this test all data should be sent.
    EXPECT_EQ(data.size(), static_cast<size_t>(1));
    // Block reader until reception finished or timeout.
    reader.block_for_at_least(1);

    auto data2 = default_keyedhelloworld_data_generator(2);

    ASSERT_TRUE(writer.unregister_instance(data2.front(), instance_handle_1));

    auto instance_handle_2 = writer.register_instance(data.back());
    EXPECT_NE(instance_handle_2, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());
    // Block reader until reception finished or timeout.
    reader.block_for_at_least(1);
   }

   TEST(KeyedTopic, WriteSamplesReliable)
   {
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    writer.
    resource_limits_max_instances(1).
    reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(writer.isInitialized());

    reader.
    resource_limits_max_instances(1).
    reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    EXPECT_NE(instance_handle_1, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    reader.startReception(data);
    // Send data
    writer.send(data);
    // In this test all data should be sent.
    EXPECT_EQ(data.size(), static_cast<size_t>(1));
    // Block reader until reception finished or timeout.
    reader.block_for_at_least(1);

    auto data2 = default_keyedhelloworld_data_generator(2);
    ASSERT_TRUE(writer.unregister_instance(data2.front(), instance_handle_1));

    auto instance_handle_2 = writer.register_instance(data.back());
    // Is it deterministic?
    EXPECT_EQ(instance_handle_2, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    writer.waitForAllAcked(std::chrono::milliseconds(100));

    instance_handle_2 = writer.register_instance(data.back());
    EXPECT_NE(instance_handle_2, eprosima::fastdds::rtps::c_InstanceHandle_Unknown);

    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());
    // Block reader until reception finished or timeout.
    reader.block_for_at_least(1);
   }
 */
