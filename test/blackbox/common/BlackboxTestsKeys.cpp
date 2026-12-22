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
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <fastcdr/exceptions/NotEnoughMemoryException.h>

#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"
#include "UDPMessageSender.hpp"

#include <fastrtps/transport/test_UDPv4TransportDescriptor.h>

TEST(KeyedTopic, RegistrationNonKeyedFail)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.init();

    ASSERT_TRUE(writer.isInitialized());

    auto data = default_helloworld_data_generator(2);

    for (auto data_sample : data)
    {
        // Register instances
        EXPECT_EQ(writer.register_instance(data_sample), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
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
        EXPECT_NE(writer.register_instance(data_sample), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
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
    EXPECT_NE(writer.register_instance(data.front()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
}

TEST(KeyedTopic, UnregistrationFail)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            resource_limits_max_instances(1).
            init();

    ASSERT_TRUE(writer.isInitialized());

    eprosima::fastrtps::rtps::InstanceHandle_t handle;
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

    eprosima::fastrtps::rtps::InstanceHandle_t handle;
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
    EXPECT_NE(instance_handle_1, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.unregister_instance(data.front(), instance_handle_1));
    ASSERT_FALSE(writer.unregister_instance(data.front(), instance_handle_1));
    EXPECT_NE(writer.register_instance(data.back()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.front()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.unregister_instance(data.back(), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown));
    ASSERT_FALSE(writer.unregister_instance(data.back(), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown));
    EXPECT_NE(writer.register_instance(data.front()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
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
    EXPECT_NE(instance_handle_1, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.dispose(data.front(), instance_handle_1));
    EXPECT_EQ(writer.register_instance(data.back()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

    ASSERT_TRUE(writer.unregister_instance(data.front(), instance_handle_1));
    EXPECT_NE(writer.register_instance(data.back()), eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);
}

TEST(KeyedTopic, UnregisterWhenHistoryKeepAll)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    writer.
            history_kind(eprosima::fastrtps::KEEP_ALL_HISTORY_QOS).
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

    auto testTransport = std::make_shared<eprosima::fastdds::rtps::test_UDPv4TransportDescriptor>();

    bool writer_sends_inline_qos = true;
    bool writer_sends_pid_key_hash = true;

    testTransport->drop_data_messages_filter_ = [&writer_sends_inline_qos,
                    &writer_sends_pid_key_hash](eprosima::fastrtps::rtps::CDRMessage_t& msg) -> bool
            {
                // Check for inline_qos
                uint8_t flags = msg.buffer[msg.pos - 3];
                auto old_pos = msg.pos;

                // Skip extraFlags, read octetsToInlineQos, and calculate inline qos position.
                msg.pos += 2;
                uint16_t to_inline_qos = 0;
                eprosima::fastrtps::rtps::CDRMessage::readUInt16(&msg, &to_inline_qos);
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
                        uint16_t pid = 0;
                        uint16_t plen = 0;

                        eprosima::fastrtps::rtps::CDRMessage::readUInt16(&msg, &pid);
                        eprosima::fastrtps::rtps::CDRMessage::readUInt16(&msg, &plen);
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
            add_user_transport_to_pparams(testTransport).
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

namespace {

using eprosima::fastrtps::rtps::octet;

//! Key for which ThrowingKeyTypeSupport throws
constexpr uint16_t throwing_key = 0xFFFF;

KeyedHelloWorld make_keyed_sample(
        uint16_t key,
        uint16_t index)
{
    KeyedHelloWorld sample;
    sample.key(key);
    sample.index(index);
    // Long enough to be sent in several fragments
    sample.message(std::string(100, 'A'));
    return sample;
}

/**
 * Sends samples of type KeyedHelloWorld to a DataReader on behalf of a matched DataWriter, without the KEY_HASH
 * parameter. The DataReader has to compute the key from the payload.
 */
class NoKeyHashSender
{
public:

    NoKeyHashSender(
            const eprosima::fastrtps::rtps::GUID_t& writer_guid,
            const eprosima::fastrtps::rtps::GUID_t& reader_guid,
            const eprosima::fastrtps::rtps::Locator_t& reader_locator)
        : writer_guid_(writer_guid)
        , reader_guid_(reader_guid)
        , reader_locator_(reader_locator)
    {
    }

    //! Send the sample in a DATA submessage
    void send_data(
            const KeyedHelloWorld& sample,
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
            const KeyedHelloWorld& sample,
            uint32_t sequence_number)
    {
        const uint16_t fragment_size = 64;

        std::vector<octet> payload = serialize(sample);
        uint32_t sample_size = static_cast<uint32_t>(payload.size());
        ASSERT_GT(sample_size, static_cast<uint32_t>(fragment_size));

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
            KeyedHelloWorld sample)
    {
        KeyedHelloWorldPubSubType type;
        eprosima::fastrtps::rtps::SerializedPayload_t payload(type.m_typeSize);
        EXPECT_TRUE(type.serialize(&sample, &payload));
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
        eprosima::fastrtps::rtps::CDRMessage_t cdr_msg(0);
        uint32_t length = static_cast<uint32_t>(msg.size());
        cdr_msg.init(msg.data(), length);
        cdr_msg.length = length;
        cdr_msg.pos = length;
        sender_.send(cdr_msg, reader_locator_);
    }

    eprosima::fastrtps::rtps::GUID_t writer_guid_;
    eprosima::fastrtps::rtps::GUID_t reader_guid_;
    eprosima::fastrtps::rtps::Locator_t reader_locator_;
    UDPMessageSender sender_;
};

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
 * Type support whose getKey() throws for a specific key, like the one generated by the versions of Fast DDS-Gen that
 * serialize the key into a buffer of fixed size without catching the exceptions of Fast CDR.
 */
template<typename Thrower>
struct ThrowingKeyTypeSupport : public KeyedHelloWorldPubSubType
{
    typedef KeyedHelloWorldPubSubType::type type;

    bool getKey(
            void* data,
            eprosima::fastrtps::rtps::InstanceHandle_t* handle,
            bool force_md5 = false) override
    {
        if (throwing_key == static_cast<KeyedHelloWorld*>(data)->key())
        {
            Thrower::raise();
        }
        return KeyedHelloWorldPubSubType::getKey(data, handle, force_md5);
    }

};

/**
 * Check that a DataReader drops the samples without KEY_HASH whose key cannot be computed because the type support
 * throws, and that it keeps receiving the following ones.
 */
template<typename Thrower>
void test_get_key_throws(
        eprosima::fastrtps::ReliabilityQosPolicyKind reliability)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<ThrowingKeyTypeSupport<Thrower>> reader(TEST_TOPIC_NAME);

    // The samples are sent to a known unicast locator of the reader
    eprosima::fastrtps::rtps::Locator_t reader_locator;
    ASSERT_TRUE(eprosima::fastrtps::rtps::IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = global_port;

    auto udp_transport = std::make_shared<eprosima::fastdds::rtps::UDPv4TransportDescriptor>();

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

    NoKeyHashSender sender(writer.datawriter_guid(), reader.datareader_guid(), reader_locator);

    // The reader fails the test if it receives a sample that is not in this list, such as the ones with throwing_key
    KeyedHelloWorld first = make_keyed_sample(1, 1);
    KeyedHelloWorld last = make_keyed_sample(1, 4);
    std::list<KeyedHelloWorld> expected_samples{first, last};
    reader.startReception(expected_samples);

    sender.send_data(first, 1);
    sender.send_data(make_keyed_sample(throwing_key, 2), 2);
    sender.send_data_frags(make_keyed_sample(throwing_key, 3), 3);
    sender.send_data(last, 4);

    EXPECT_EQ(2u, reader.block_for_all(std::chrono::seconds(5)));
    EXPECT_TRUE(reader.data_not_received().empty());
}

} // namespace

/**
 * @test Regression test for GHSA-qfxv-qf7x-8mg8
 *
 * The generated getKey() serializes the key into a buffer that counts an unbounded string as 255 characters. With a
 * longer key, the exception thrown by Fast CDR was not caught on the reception thread when a best effort DataReader
 * computed the key of a sample without KEY_HASH, and the process was terminated.
 */
TEST(KeyedTopic, get_key_throws_fastcdr_exception_best_effort)
{
    test_get_key_throws<ThrowNotEnoughMemory>(eprosima::fastrtps::BEST_EFFORT_RELIABILITY_QOS);
}

/**
 * @test Regression test for GHSA-qfxv-qf7x-8mg8. Fast CDR exception on a reliable DataReader.
 */
TEST(KeyedTopic, get_key_throws_fastcdr_exception_reliable)
{
    test_get_key_throws<ThrowNotEnoughMemory>(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);
}

/**
 * @test Regression test for GHSA-qfxv-qf7x-8mg8. Standard exception on a best effort DataReader.
 */
TEST(KeyedTopic, get_key_throws_std_exception_best_effort)
{
    test_get_key_throws<ThrowStdException>(eprosima::fastrtps::BEST_EFFORT_RELIABILITY_QOS);
}

/**
 * @test Regression test for GHSA-qfxv-qf7x-8mg8. Standard exception on a reliable DataReader.
 */
TEST(KeyedTopic, get_key_throws_std_exception_reliable)
{
    test_get_key_throws<ThrowStdException>(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);
}

/* Uncomment when DDS API supports NO_WRITERS_ALIVE
   TEST(KeyedTopic, WriteSamplesBestEffort)
   {
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    writer.
    resource_limits_max_instances(1).
    reliability(eprosima::fastrtps::BEST_EFFORT_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(writer.isInitialized());

    reader.
    resource_limits_max_instances(1).
    reliability(eprosima::fastrtps::BEST_EFFORT_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    EXPECT_NE(instance_handle_1, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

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
    EXPECT_NE(instance_handle_2, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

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
    reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(writer.isInitialized());

    reader.
    resource_limits_max_instances(1).
    reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
    init();

    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_keyedhelloworld_data_generator(2);

    // Register instances.
    auto instance_handle_1 = writer.register_instance(data.front());
    EXPECT_NE(instance_handle_1, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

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
    EXPECT_EQ(instance_handle_2, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

    writer.waitForAllAcked(std::chrono::milliseconds(100));

    instance_handle_2 = writer.register_instance(data.back());
    EXPECT_NE(instance_handle_2, eprosima::fastrtps::rtps::c_InstanceHandle_Unknown);

    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());
    // Block reader until reception finished or timeout.
    reader.block_for_at_least(1);
   }
 */
