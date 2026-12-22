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

#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <fastdds/dds/log/Log.hpp>
#include <fastdds/rtps/transport/UDPv4TransportDescriptor.hpp>
#include <fastdds/rtps/transport/UDPv6TransportDescriptor.hpp>
#include <fastdds/utils/IPFinder.hpp>

#include "BlackboxTests.hpp"
#include "DatagramInjectionTransport.hpp"
#include "MaliciousNackFrag.hpp"
#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"
#include "UDPMessageSender.hpp"

using namespace eprosima::fastdds;
using namespace eprosima::fastdds::rtps;

namespace {
enum communication_type
{
    TRANSPORT
};
}  // namespace

class TransportUDP : public testing::TestWithParam<std::tuple<communication_type, bool>>
{
public:

    void SetUp() override
    {
        test_transport_.reset();
        use_udpv4 = std::get<1>(GetParam());
        if (use_udpv4)
        {
            test_transport_ = std::make_shared<UDPv4TransportDescriptor>();
        }
        else
        {
#ifdef __APPLE__
            // TODO: fix IPv6 issues related with zone ID
            GTEST_SKIP() << "UDPv6 tests are disabled in Mac";
#endif // ifdef __APPLE__
            test_transport_ = std::make_shared<UDPv6TransportDescriptor>();
        }
    }

    void TearDown() override
    {
        use_udpv4 = true;
    }

    void get_ip_address(
            LocatorList_t* loc)
    {
        if (use_udpv4)
        {
            eprosima::fastdds::rtps::IPFinder::getIP4Address(loc);
        }
        else
        {
            eprosima::fastdds::rtps::IPFinder::getIP6Address(loc);
        }
    }

    std::shared_ptr<UDPTransportDescriptor> test_transport_;
    std::string ip0;
    std::string ip1;
    std::string ip2;
};

TEST_P(TransportUDP, UDPTransportWrongConfigMaxMessageSize)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    test_transport_->maxMessageSize = 100000;

    writer.disable_builtin_transport().
            add_user_transport_to_pparams(test_transport_).init();

    ASSERT_FALSE(writer.isInitialized());
}

TEST_P(TransportUDP, UDPTransportWrongConfigSendBufferSize)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    test_transport_->sendBufferSize = 64000;

    writer.disable_builtin_transport().
            add_user_transport_to_pparams(test_transport_).init();

    ASSERT_FALSE(writer.isInitialized());
}

TEST_P(TransportUDP, UDPTransportWrongConfigReceiveBufferSize)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    test_transport_->receiveBufferSize = 64000;

    writer.disable_builtin_transport().
            add_user_transport_to_pparams(test_transport_).init();

    ASSERT_FALSE(writer.isInitialized());
}

// TODO - GASCO: UDPMaxInitialPeer tests should use static discovery through initial peers.
TEST_P(TransportUDP, UDPMaxInitialPeer_P0_4_P3)
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    // Disallow multicast discovery
    eprosima::fastdds::rtps::LocatorList_t loc;
    get_ip_address(&loc);

    if (!use_udpv4)
    {
        reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    }

    reader.participant_id(0).max_initial_peers_range(4).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(reader.isInitialized());

    writer.participant_id(3).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(writer.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());
}

TEST_P(TransportUDP, UDPMaxInitialPeer_P0_4_P4)
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    // Disallow multicast discovery
    eprosima::fastdds::rtps::LocatorList_t loc;
    get_ip_address(&loc);

    if (!use_udpv4)
    {
        reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    }

    reader.participant_id(0).max_initial_peers_range(4).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(reader.isInitialized());

    writer.participant_id(4).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(writer.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());
}

TEST_P(TransportUDP, UDPMaxInitialPeer_P5_4_P4)
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    // Disallow multicast discovery
    eprosima::fastdds::rtps::LocatorList_t loc;
    get_ip_address(&loc);

    if (!use_udpv4)
    {
        reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    }

    reader.participant_id(5).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(reader.isInitialized());

    writer.max_initial_peers_range(4).participant_id(4).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(writer.isInitialized());

    // Wait for discovery.
    writer.wait_discovery(std::chrono::seconds(3));

    ASSERT_FALSE(writer.is_matched());
    ASSERT_FALSE(reader.is_matched());
}

TEST_P(TransportUDP, UDPMaxInitialPeer_P5_6_P4)
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    // Disallow multicast discovery
    eprosima::fastdds::rtps::LocatorList_t loc;
    get_ip_address(&loc);

    if (!use_udpv4)
    {
        reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    }

    reader.participant_id(5).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(reader.isInitialized());

    writer.max_initial_peers_range(6).participant_id(4).metatraffic_unicast_locator_list(loc).initial_peers(loc).init();

    ASSERT_TRUE(writer.isInitialized());

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());
}

// Used to reproduce VPN environment issue with multicast.
TEST_P(TransportUDP, MulticastCommunicationBadReader)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    ip0 = use_udpv4 ? "127.0.0.1" : "::1";
    ip1 = use_udpv4 ? "239.255.1.4" : "ff1e::ffff:efff:104";
    ip2 = use_udpv4 ? "239.255.1.5" : "ff1e::ffff:efff:105";

    test_transport_->interfaceWhiteList.push_back(ip0);

    writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    writer.add_to_metatraffic_multicast_locator_list(ip2, global_port);
    writer.init();

    ASSERT_TRUE(writer.isInitialized());

    PubSubReader<HelloWorldPubSubType> readerMultiBad(TEST_TOPIC_NAME);
    readerMultiBad.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    readerMultiBad.add_to_metatraffic_multicast_locator_list(ip1, global_port);
    readerMultiBad.init();

    ASSERT_TRUE(readerMultiBad.isInitialized());

    // Wait for discovery.
    writer.wait_discovery(std::chrono::seconds(3));
    readerMultiBad.wait_discovery(std::chrono::seconds(3));
    ASSERT_FALSE(writer.is_matched());
    ASSERT_FALSE(readerMultiBad.is_matched());
}

// Used to reproduce VPN environment issue with multicast.
TEST_P(TransportUDP, MulticastCommunicationOkReader)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    ip0 = use_udpv4 ? "127.0.0.1" : "::1";
    ip2 = use_udpv4 ? "239.255.1.5" : "ff1e::ffff:efff:105";

    // TODO(jlbueno) When announcing from localhost to multicast the RTPS packets are being sent (wireshark captures
    // them) but the packets are not received in the remote participant.
    // Using any other interface different from localhost, the test passes.
    // Disabling multicast and setting initial peers, the test also passes.
    if (use_udpv4)
    {
        test_transport_->interfaceWhiteList.push_back(ip0);

        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.add_to_metatraffic_multicast_locator_list(ip2, global_port);
        writer.init();

        ASSERT_TRUE(writer.isInitialized());

        PubSubReader<HelloWorldPubSubType> readerMultiOk(TEST_TOPIC_NAME);
        readerMultiOk.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        readerMultiOk.add_to_metatraffic_multicast_locator_list(ip2, global_port);
        readerMultiOk.init();

        ASSERT_TRUE(readerMultiOk.isInitialized());

        writer.wait_discovery();
        readerMultiOk.wait_discovery();
        ASSERT_TRUE(writer.is_matched());
        ASSERT_TRUE(readerMultiOk.is_matched());
    }
}

// #4420 Using whitelists in localhost sometimes UDP doesn't receive the release input channel message.
TEST_P(TransportUDP, whitelisting_udp_localhost_multi)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    ip0 = use_udpv4 ? "127.0.0.1" : "::1";

    // TODO(jlbueno) When announcing from localhost to multicast the RTPS packets are being sent (wireshark captures
    // them) but the packets are not received in the remote participant.
    // Using any other interface different from localhost, the test passes.
    // Disabling multicast and setting initial peers, the test also passes.
    if (use_udpv4)
    {
        test_transport_->interfaceWhiteList.push_back(ip0);

        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.init();

        ASSERT_TRUE(writer.isInitialized());

        for (int i = 0; i < 200; ++i)
        {
            PubSubReader<HelloWorldPubSubType> readerMultiOk(TEST_TOPIC_NAME);
            readerMultiOk.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
            readerMultiOk.init();

            ASSERT_TRUE(readerMultiOk.isInitialized());

            writer.wait_discovery();
            readerMultiOk.wait_discovery();
            ASSERT_TRUE(writer.is_matched());
            ASSERT_TRUE(readerMultiOk.is_matched());
        }
    }
}

// Checking correct copying of participant user data locators to the writers/readers
TEST_P(TransportUDP, DefaultMulticastLocatorsParticipant)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    size_t writer_samples = 5;

    ip1 = use_udpv4 ? "239.255.0.1" : "ff1e::ffff:efff:1";
    if (!use_udpv4)
    {
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    }

    writer.add_to_default_multicast_locator_list(ip1, 22222);
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.add_to_default_multicast_locator_list(ip1, 22222);
    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery(std::chrono::seconds(3));
    reader.wait_discovery(std::chrono::seconds(3));
    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());

    auto data = default_helloworld_data_generator(writer_samples);
    reader.startReception(data);
    // Send data
    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

// Checking correct copying of participant metatraffic locators to the datawriters/datatreaders
TEST_P(TransportUDP, MetatrafficMulticastLocatorsParticipant)
{
    eprosima::fastdds::dds::Log::SetVerbosity(eprosima::fastdds::dds::Log::Kind::Warning);

    size_t writer_samples = 5;

    ip1 = use_udpv4 ? "239.255.1.1" : "ff1e::ffff:efff:101";

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    writer.add_to_metatraffic_multicast_locator_list(ip1, 22222);
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    reader.add_to_metatraffic_multicast_locator_list(ip1, 22222);
    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery(std::chrono::seconds(3));
    reader.wait_discovery(std::chrono::seconds(3));
    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());

    auto data = default_helloworld_data_generator(writer_samples);
    reader.startReception(data);
    // Send data
    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

// Checking correct copying of participant user data locators to the writers/readers
TEST_P(TransportUDP, DefaultMulticastLocatorsParticipantZeroPort)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    size_t writer_samples = 5;

    ip1 = use_udpv4 ? "239.255.0.1" : "ff1e::ffff:efff:1";
    if (!use_udpv4)
    {
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    }

    writer.add_to_default_multicast_locator_list(ip1, 0);
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.add_to_default_multicast_locator_list(ip1, 0);
    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery(std::chrono::seconds(3));
    reader.wait_discovery(std::chrono::seconds(3));
    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());

    auto data = default_helloworld_data_generator(writer_samples);
    reader.startReception(data);
    // Send data
    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

// Checking correct copying of participant metatraffic locators to the datawriters/datatreaders
TEST_P(TransportUDP, MetatrafficMulticastLocatorsParticipantZeroPort)
{
    eprosima::fastdds::dds::Log::SetVerbosity(eprosima::fastdds::dds::Log::Kind::Warning);

    size_t writer_samples = 5;

    ip1 = use_udpv4 ? "239.255.1.1" : "ff1e::ffff:efff:101";

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    writer.add_to_metatraffic_multicast_locator_list(ip1, 0);
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    reader.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
    reader.add_to_metatraffic_multicast_locator_list(ip1, 0);
    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    // Wait for discovery.
    writer.wait_discovery(std::chrono::seconds(3));
    reader.wait_discovery(std::chrono::seconds(3));
    ASSERT_TRUE(writer.is_matched());
    ASSERT_TRUE(reader.is_matched());

    auto data = default_helloworld_data_generator(writer_samples);
    reader.startReception(data);
    // Send data
    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

// #4420 Using whitelists in localhost sometimes UDP doesn't receive the release input channel message.
TEST_P(TransportUDP, whitelisting_udp_localhost_alone)
{
    ip0 = use_udpv4 ? "127.0.0.1" : "::1";

    test_transport_->interfaceWhiteList.push_back(ip0);

    for (int i = 0; i < 200; ++i)
    {
        PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
        writer.disable_builtin_transport().add_user_transport_to_pparams(test_transport_);
        writer.init();
        ASSERT_TRUE(writer.isInitialized());
    }
}

TEST(TransportUDP, DatagramInjection)
{
    using eprosima::fastdds::rtps::DatagramInjectionTransportDescriptor;
    using eprosima::fastdds::rtps::DatagramInjectionTransport;

    auto low_level_transport = std::make_shared<UDPv4TransportDescriptor>();
    auto transport = std::make_shared<DatagramInjectionTransportDescriptor>(low_level_transport);

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    writer.disable_builtin_transport().add_user_transport_to_pparams(transport).init();
    ASSERT_TRUE(writer.isInitialized());

    auto receivers = transport->get_receivers();
    ASSERT_FALSE(receivers.empty());

    DatagramInjectionTransport::deliver_datagram_from_file(receivers, "datagrams/16784.bin");
    DatagramInjectionTransport::deliver_datagram_from_file(receivers, "datagrams/20140.bin");
    DatagramInjectionTransport::deliver_datagram_from_file(receivers, "datagrams/20574.bin");
    DatagramInjectionTransport::deliver_datagram_from_file(receivers, "datagrams/20660.bin");
}

// Regression test for GHSA-pfrm-c2hm-5mrc.
// A participant that does not exist sends TypeLookup replies carrying the member `types` twice. The second copy is
// deserialized over the first one, and the discriminator of its TypeObject does not select any member. The one selected
// by the first copy was destroyed twice, corrupting the heap of the process.
TEST(TransportUDP, MaliciousTypeLookupReplyWithRepeatedTypes)
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    // The malicious messages are sent to a known metatraffic unicast locator of the reader
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = global_port;

    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();
    reader.disable_builtin_transport()
            .add_user_transport_to_pparams(udp_transport)
            .add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .init();
    ASSERT_TRUE(reader.isInitialized());

    // RTPS header of a participant that does not exist
    const std::vector<uint8_t> rtps_header = {
        'R', 'T', 'P', 'S', 0x02, 0x03, 0x01, 0x0f,
        0x01, 0x0f, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x03
    };

    // SPDP DATA(p) of that participant
    const std::vector<uint8_t> spdp_data = {
        // DATA, octetsToNextHeader = 140, octetsToInlineQos = 16, readerId, writerId, writerSN = 1
        0x15, 0x05, 0x8c, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x01, 0x00, 0xc7, 0x00, 0x01, 0x00, 0xc2,
        0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
        // PL_CDR_LE
        0x00, 0x03, 0x00, 0x00,
        // PID_PROTOCOL_VERSION
        0x15, 0x00, 0x04, 0x00, 0x02, 0x03, 0x00, 0x00,
        // PID_VENDORID
        0x16, 0x00, 0x04, 0x00, 0x01, 0x0f, 0x00, 0x00,
        // PID_PARTICIPANT_GUID
        0x50, 0x00, 0x10, 0x00,
        0x01, 0x0f, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x03, 0x00, 0x00, 0x01, 0xc1,
        // PID_METATRAFFIC_UNICAST_LOCATOR: UDPv4 127.0.0.1:7999
        0x32, 0x00, 0x18, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3f, 0x1f, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x01,
        // PID_DEFAULT_UNICAST_LOCATOR: UDPv4 127.0.0.1:7999
        0x31, 0x00, 0x18, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3f, 0x1f, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x01,
        // PID_PARTICIPANT_LEASE_DURATION: 100 s
        0x02, 0x00, 0x08, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // PID_BUILTIN_ENDPOINT_SET: SPDP and SEDP endpoints, and the TypeLookup reply writer
        0x58, 0x00, 0x04, 0x00, 0x3f, 0x40, 0x00, 0x00,
        // PID_SENTINEL
        0x01, 0x00, 0x00, 0x00
    };

    // TypeLookup reply. The second TypeObject only has its discriminator.
    auto type_lookup_reply = [](uint8_t sequence_number, uint8_t second_discriminator)
            {
                return std::vector<uint8_t>{
                // DATA, octetsToNextHeader = 193, octetsToInlineQos = 16, readerId, writerId, writerSN
                0x15, 0x05, 0xc1, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x03, 0x01, 0xc4, 0x00, 0x03, 0x01, 0xc3,
                0x00, 0x00, 0x00, 0x00, sequence_number, 0x00, 0x00, 0x00,
                // CDR2_LE
                0x00, 0x07, 0x00, 0x00,
                // ReplyHeader: relatedRequestId, remoteEx = REMOTE_EX_OK
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0x00, 0x00,
                // TypeLookup_Return: DHEADER, getTypes
                0x89, 0x00, 0x00, 0x00, 0xd3, 0x52, 0x82, 0x01,
                // TypeLookup_getTypes_Result: DHEADER, RETCODE_OK
                0x81, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                // TypeLookup_getTypes_Out: DHEADER
                0x79, 0x00, 0x00, 0x00,
                // First `types`: EMHEADER, NEXTINT, DHEADER, length = 1
                0xd1, 0x4a, 0x80, 0x42, 0x4c, 0x00, 0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
                // TypeIdentifier: EK_COMPLETE, hash
                0xf2, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x00,
                // TypeObject: DHEADER, EK_COMPLETE, TK_STRUCTURE, a struct with one int32 member
                0x30, 0x00, 0x00, 0x00, 0xf2, 0x51, 0x00, 0x00,
                0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 'P', 'o', 'c', 0x00,
                0x18, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x02, 0x00, 0x00, 0x00, 'a', 0x00, 0x00, 0x00,
                // Second `types`: EMHEADER, NEXTINT, DHEADER, length = 1
                0xd1, 0x4a, 0x80, 0x42, 0x1d, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
                // TypeIdentifier: EK_COMPLETE, hash
                0xf2, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x00,
                // TypeObject: DHEADER, discriminator
                0x01, 0x00, 0x00, 0x00, second_discriminator
                };
            };

    UDPMessageSender fake_msg_sender;
    auto send = [&](const std::vector<uint8_t>& submessage)
            {
                std::vector<uint8_t> datagram(rtps_header);
                datagram.insert(datagram.end(), submessage.begin(), submessage.end());

                CDRMessage_t msg(0);
                uint32_t msg_len = static_cast<uint32_t>(datagram.size());
                msg.init(datagram.data(), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, reader_locator);
            };

    // Announce the participant first, so the TypeLookup reply writer is matched
    for (int i = 0; i < 3; ++i)
    {
        send(spdp_data);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    // A discriminator that selects a member (EK_COMPLETE), and then one that does not
    send(type_lookup_reply(1, 0xf2));
    send(type_lookup_reply(2, 0x00));

    // Let the replies be processed
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // The participant is still alive: it discovers a writer and receives its samples.
    // The reader only listens on its metatraffic unicast locator, so the writer announces itself there.
    LocatorList_t writer_initial_peers;
    writer_initial_peers.push_back(reader_locator);
    writer.disable_builtin_transport()
            .add_user_transport_to_pparams(udp_transport)
            .initial_peers(writer_initial_peers)
            .init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    auto data = default_helloworld_data_generator();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());
    reader.block_for_all();
}

TEST(TransportUDP, MaliciousManipulatedDataOctetsToNextHeaderIgnore)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<UnboundedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<UnboundedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousManipulatedDataOctetsToNextHeader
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
                uint8_t flags = 0x04;
#else
                uint8_t flags = 0x05;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 0x30;
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x2d;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{100};
            };

            struct SerializedData
            {
                uint16_t encapsulation;
                uint16_t encapsulation_opts;
                octet data[24];
            };

            Header header;
            SerializedData payload;
        }
        data;

        uint8_t additional_bytes[8] {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    auto data = default_unbounded_helloworld_data_generator();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());

    // Send malicious data
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousManipulatedDataOctetsToNextHeader malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.data.header.writer_id = writer_guid.entityId;
        malicious_packet.data.header.reader_id = reader.datareader_guid().entityId;
        malicious_packet.data.payload.encapsulation = CDR_LE;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

/**
 * This is a regression test for redmine issue #21707.
 */
static void KeyOnlyBigPayloadIgnored(
        PubSubWriter<KeyedHelloWorldPubSubType>& writer,
        PubSubReader<KeyedHelloWorldPubSubType>& reader)
{
    struct KeyOnlyBigPayloadDatagram
    {
        struct RTPSHeader
        {
            std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
            std::array<uint8_t, 2> protocol_version{ {2, 3} };
            std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
            GuidPrefix_t sender_prefix{};
        }
        header;

        static_assert(sizeof(RTPSHeader) == RTPSMESSAGE_HEADER_SIZE, "Unexpected size for RTPS header");

        struct DataSubMsg
        {
            struct Header
            {
                uint8_t submessage_id = 0x15;
#if FASTDDS_IS_BIG_ENDIAN_TARGET
                uint8_t flags = 0x0A; // Serialized key, inline QoS
#else
                uint8_t flags = 0x0B; // Serialized key, inline QoS, endianness
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 0x48;
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x10;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{ 2 };
            };

            static_assert(sizeof(Header) == RTPSMESSAGE_DATA_MIN_LENGTH, "Unexpected size for DATA header");

            struct InlineQoS
            {
                // PID_STATUS_INFO (unregistered + disposed)
                struct StatusInfo
                {
                    uint16_t pid = 0x0071;
                    uint16_t length = 0x0004;
                    std::array<uint8_t, 4> status_value{ {0x00, 0x00, 0x00, 0x03} };
                };
                // PID_SENTINEL
                struct Sentinel
                {
                    uint16_t pid = 0x0001;
                    uint16_t length = 0x0000;
                };

                StatusInfo status_info;
                Sentinel sentinel;
            };

            static_assert(sizeof(InlineQoS) == 8 + 4, "Unexpected size for InlineQoS");

            struct SerializedData
            {
                std::array<uint8_t, 2> encapsulation {{0}};
                std::array<uint8_t, 2> encapsulation_opts {{0}};
                std::array<uint8_t, 0x24> data {{0}};
            };

            static_assert(sizeof(SerializedData) == 0x24 + 2 + 2, "Unexpected size for SerializedData");

            Header header;
            InlineQoS qos;
            SerializedData payload;
        }
        data;

        static_assert(
            sizeof(DataSubMsg) ==
            sizeof(DataSubMsg::Header) + sizeof(DataSubMsg::InlineQoS) + sizeof(DataSubMsg::SerializedData),
            "Unexpected size for DataSubMsg");
    };

    static_assert(
        sizeof(KeyOnlyBigPayloadDatagram) ==
        sizeof(KeyOnlyBigPayloadDatagram::RTPSHeader) + sizeof(KeyOnlyBigPayloadDatagram::DataSubMsg),
        "Unexpected size for KeyOnlyBigPayloadDatagram");

    UDPMessageSender fake_msg_sender;

    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_discovery();
    writer.wait_discovery();

    // Send one sample
    std::list<KeyedHelloWorld> data;
    KeyedHelloWorld sample;
    sample.key(0);
    sample.index(1);
    sample.message("KeyedHelloWorld 1 (key = 0)");
    data.push_back(sample);
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());

    // Wait for the reader to receive the sample
    reader.block_for_all();

    // Send unregister disposed without PID_KEY_HASH, and long key-only payload
    {
        auto writer_guid = writer.datawriter_guid();

        KeyOnlyBigPayloadDatagram malicious_packet{};
        malicious_packet.header.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.data.header.writer_id = writer_guid.entityId;
        malicious_packet.data.header.reader_id = reader.datareader_guid().entityId;
        malicious_packet.data.payload.encapsulation[1] = CDR_LE;
        malicious_packet.data.payload.data.fill(0x00);

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Wait some time to let the message be processed
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

}

TEST(TransportUDP, KeyOnlyBigPayloadIgnored_Reliable)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    // Set reliability
    reader.reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    KeyOnlyBigPayloadIgnored(writer, reader);
}

TEST(TransportUDP, KeyOnlyBigPayloadIgnored_BestEffort)
{
    PubSubWriter<KeyedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<KeyedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    // Set reliability
    reader.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
    writer.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);

    KeyOnlyBigPayloadIgnored(writer, reader);
}

// Regression test for redmine issue #23829
TEST(TransportUDP, MaliciousGapBigRange)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<UnboundedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<UnboundedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousGapBigRange
    {
        std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
        std::array<uint8_t, 2> protocol_version{ {2, 3} };
        std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
        GuidPrefix_t sender_prefix{};

        struct GapSubMsg
        {
            uint8_t submessage_id = 0x08;
#if FASTDDS_IS_BIG_ENDIAN_TARGET
            uint8_t flags = 0x00;
#else
            uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
            uint16_t octets_to_next_header = 28;
            EntityId_t reader_id{};
            EntityId_t writer_id{};
            SequenceNumber_t gap_start{ 10u };
            SequenceNumber_t gap_list_base{ std::numeric_limits<uint32_t>::max() };
            uint32_t num_longs_bitmap = 0;
        }
        gap;
    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    // Send 1 sample and wait for reception
    auto data = default_unbounded_helloworld_data_generator(1);
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());
    reader.block_for_all();

    // Send malicious data
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousGapBigRange malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.gap.writer_id = writer_guid.entityId;
        malicious_packet.gap.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Block for some time to let the message be processed
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
}

// Regression test for redmine issue #23830
TEST(TransportUDP, MaliciousDataFragUnalignedSizes)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<UnboundedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<UnboundedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousDataFragUnalignedSizes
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
                uint8_t flags = 0x00;
#else
                uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 0x22;
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x1c;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{100};
                uint32_t fragment_starting_num = 2;
                uint16_t fragments_in_submessage = 1;
                uint16_t fragment_size = 50002;
                uint32_t sample_size = 50003;
            };

            struct SerializedData
            {
                octet data[2] {0xAA, 0xAA};
            };

            Header header;
            SerializedData payload;
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    auto data = default_unbounded_helloworld_data_generator();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());

    // Send malicious data
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousDataFragUnalignedSizes malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.data.header.writer_id = writer_guid.entityId;
        malicious_packet.data.header.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

// Regression test for redmine issue #24030
TEST(TransportUDP, MaliciousDataFragLastFragment)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<UnboundedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<UnboundedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousDataFragInconsistentLastFragmentLength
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
                uint8_t flags = 0x00;
#else
                uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 0x24;
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x1c;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{100};
                uint32_t fragment_starting_num = 1;
                uint16_t fragments_in_submessage = 8;
                uint16_t fragment_size = 65504;
                uint32_t sample_size = 65504 * 8;
            };

            struct SerializedData
            {
                octet data[4] {0xA0, 0xA1, 0xA2, 0xA3};
            };

            Header header;
            SerializedData payload;
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    auto data = default_unbounded_helloworld_data_generator();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());

    // Send malicious data
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousDataFragInconsistentLastFragmentLength malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.data.header.writer_id = writer_guid.entityId;
        malicious_packet.data.header.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

// Regression test for redmine issue #23917
TEST(TransportUDP, MaliciousHeartbeatBigStart)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<UnboundedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<UnboundedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousHeartbeatBigStart
    {
        std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
        std::array<uint8_t, 2> protocol_version{ {2, 3} };
        std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
        GuidPrefix_t sender_prefix{};

        struct HeartbeatSubMsg
        {
            uint8_t submessage_id = 0x07;
#if FASTDDS_IS_BIG_ENDIAN_TARGET
            uint8_t flags = 0x00;
#else
            uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
            uint16_t octets_to_next_header = 28;
            EntityId_t reader_id{};
            EntityId_t writer_id{};
            SequenceNumber_t first_sn{ 1, 0u };
            SequenceNumber_t last_sn{ 1, 1u };
            uint32_t hb_count = 0x7fffffffu;
        }
        hb;
    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    // Send 10 samples
    auto data = default_unbounded_helloworld_data_generator(10);
    auto expected_data = data;
    writer.send(data);
    ASSERT_TRUE(data.empty());

    auto start = std::chrono::steady_clock::now();

    // Send malicious heartbeat before taking samples
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousHeartbeatBigStart malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.hb.writer_id = writer_guid.entityId;
        malicious_packet.hb.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Start reception of expected data
    reader.startReception(expected_data);
    EXPECT_EQ(reader.block_for_all(std::chrono::seconds(10)), expected_data.size());
    reader.destroy();

    // Ensure that the test does not take too long
    auto end = std::chrono::steady_clock::now();
    EXPECT_LT(end - start, std::chrono::seconds(15));
}

// Regression test issue #24365: a sequence-number gap larger than INT32_MAX between two DATA submessages
// must not overflow DataReaderImpl::SampleLostStatus::total_count. The expected behavior is saturation at INT32_MAX.
TEST(TransportUDP, MaliciousDataLargeSequenceNumberGap)
{
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousData
    {
        std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
        std::array<uint8_t, 2> protocol_version{ {2, 3} };
        std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
        GuidPrefix_t sender_prefix{};

        struct DataSubMsg
        {
            uint8_t submessage_id = 0x15; // DATA
#if FASTDDS_IS_BIG_ENDIAN_TARGET
            uint8_t flags = 0x04;         // D=1
#else
            uint8_t flags = 0x05;         // E=1, D=1
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
            uint16_t octets_to_next_header = 24;
            uint16_t extra_flags = 0;
            uint16_t octets_to_inline_qos = 16;
            EntityId_t reader_id{};
            EntityId_t writer_id{};
            SequenceNumber_t sn{ 0, 1u };
            // Minimal serialized payload: just the CDR_LE encapsulation header.
            std::array<uint8_t, 4> serialized_payload{ {0x00, 0x01, 0x00, 0x00} };
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10)
            .reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);

    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = global_port;
    reader.add_to_unicast_locator_list("127.0.0.1", global_port);

    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    auto send_data_with_sn = [&](const SequenceNumber_t& sn)
            {
                auto writer_guid = writer.datawriter_guid();

                MaliciousData malicious_packet{};
                malicious_packet.sender_prefix = writer_guid.guidPrefix;
                malicious_packet.data.writer_id = writer_guid.entityId;
                malicious_packet.data.reader_id = reader.datareader_guid().entityId;
                malicious_packet.data.sn = sn;

                CDRMessage_t msg(0);
                uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
                msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, reader_locator);
            };

    // Packet 1: establish baseline (SN = 1).
    send_data_with_sn(SequenceNumber_t{ 0, 1u });
    // Packet 2: small gap (SN = 3) -> total_count becomes 1.
    send_data_with_sn(SequenceNumber_t{ 0, 3u });
    // Packet 3: SN = 0x80000004 -> per-event lost saturates at INT32_MAX.
    // Without saturation in update_sample_lost_status, total_count = 1 + INT32_MAX overflows.
    send_data_with_sn(SequenceNumber_t{ 0, 0x80000004u });

    // Allow the reader thread to drain the three injected packets.
    std::this_thread::sleep_for(std::chrono::seconds(1));

    // If the previous step did not abort the process under UBSan, the counter must remain
    // non-negative (no wrap) and within int32_t range (saturated, not overflowed).
    // auto status = reader.get_sample_lost_status();
    // EXPECT_GE(status.total_count, 0);
    // EXPECT_LE(status.total_count, std::numeric_limits<int32_t>::max());

    reader.destroy();
}

/**
 * Send two samples on behalf of a matched reliable writer, with a jump in their sequence numbers, and then tell the
 * reader that the samples in between are not available, so the second one can be delivered.
 *
 * @param second_sn        Sequence number of the second sample. The first one has sequence number 1.
 * @param use_gap          Whether to skip the samples in between with a GAP instead of a HEARTBEAT.
 * @param max_samples      Value for the max_samples resource limit of the reader.
 * @param second_accepted  Whether the reader should deliver the second sample.
 */
static void malicious_sequence_number_jump_test(
        const SequenceNumber_t& second_sn,
        bool use_gap,
        int32_t max_samples,
        bool second_accepted)
{
#if FASTDDS_IS_BIG_ENDIAN_TARGET
    constexpr octet endianness_flag = 0x00;
#else
    constexpr octet endianness_flag = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET

    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    // The writer does not send any sample by itself
    writer.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .datasharing_off()
            .reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
            .init();
    EXPECT_TRUE(writer.isInitialized());

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    EXPECT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = global_port;
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .datasharing_off()
            .reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
            .history_kind(eprosima::fastdds::dds::KEEP_LAST_HISTORY_QOS)
            .history_depth(10)
            .resource_limits_max_samples(max_samples)
            .add_to_unicast_locator_list("127.0.0.1", global_port)
            .init();
    EXPECT_TRUE(reader.isInitialized());

    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_helloworld_data_generator(2);
    auto expected_data = data;
    if (!second_accepted)
    {
        expected_data.pop_back();
    }
    reader.startReception(expected_data);

    UDPMessageSender fake_msg_sender;
    const GUID_t writer_guid = writer.datawriter_guid();
    const EntityId_t reader_id = reader.datareader_guid().entityId;
    std::vector<octet> body;
    auto append = [&body](const void* value, size_t size)
            {
                const octet* bytes = static_cast<const octet*>(value);
                body.insert(body.end(), bytes, bytes + size);
            };
    auto append_uint32 = [&append](uint32_t value)
            {
                append(&value, sizeof(value));
            };
    auto append_sn = [&append_uint32](const SequenceNumber_t& sn)
            {
                append_uint32(static_cast<uint32_t>(sn.high));
                append_uint32(sn.low);
            };
    auto send_submessage = [&](octet kind, octet flags)
            {
                const uint16_t length = static_cast<uint16_t>(body.size());
                std::vector<octet> datagram = {'R', 'T', 'P', 'S', 0x02, 0x03, 0x01, 0x0f};
                datagram.insert(datagram.end(), writer_guid.guidPrefix.value,
                        writer_guid.guidPrefix.value + GuidPrefix_t::size);
                datagram.push_back(kind);
                datagram.push_back(static_cast<octet>(flags | endianness_flag));
                const octet* length_bytes = reinterpret_cast<const octet*>(&length);
                datagram.insert(datagram.end(), length_bytes, length_bytes + sizeof(length));
                datagram.insert(datagram.end(), body.begin(), body.end());
                body.clear();

                CDRMessage_t msg(0);
                const uint32_t msg_len = static_cast<uint32_t>(datagram.size());
                msg.init(datagram.data(), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, reader_locator);
            };
    auto send_sample = [&](const SequenceNumber_t& sn, HelloWorld& sample)
            {
                HelloWorldPubSubType type;
                SerializedPayload_t payload(type.calculate_serialized_size(&sample,
                        eprosima::fastdds::dds::DEFAULT_DATA_REPRESENTATION));
                EXPECT_TRUE(type.serialize(&sample, payload, eprosima::fastdds::dds::DEFAULT_DATA_REPRESENTATION));

                const uint16_t extra_flags_and_octets_to_inline_qos[2] = {0, 16};
                append(extra_flags_and_octets_to_inline_qos, sizeof(extra_flags_and_octets_to_inline_qos));
                append(reader_id.value, EntityId_t::size);
                append(writer_guid.entityId.value, EntityId_t::size);
                append_sn(sn);
                append(payload.data, payload.length);
                while (0 != body.size() % 4)
                {
                    body.push_back(0);
                }
                send_submessage(0x15, 0x04);
            };

    const SequenceNumber_t first_sn(0, 1u);
    send_sample(first_sn, data.front());
    send_sample(second_sn, data.back());

    // Skip the samples in between
    append(reader_id.value, EntityId_t::size);
    append(writer_guid.entityId.value, EntityId_t::size);
    if (use_gap)
    {
        append_sn(first_sn + 1);      // gapStart
        append_sn(second_sn);         // gapList.base
        append_uint32(0);             // gapList.numBits
        send_submessage(0x08, 0x00);
    }
    else
    {
        append_sn(second_sn + 1);     // firstSN
        append_sn(second_sn + 2);     // lastSN
        append_uint32(0x7fffffffu);   // count
        send_submessage(0x07, 0x02);  // Final flag
    }

    EXPECT_EQ(reader.block_for_all(std::chrono::seconds(5)), expected_data.size());

    // When the second sample is not expected, give it some time to be wrongly processed
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    EXPECT_EQ(reader.getReceivedCount(), expected_data.size());

    // This needs the mutex of the reader
    reader.destroy();
    writer.destroy();
}

/**
 * @test Regression for GHSA-5p67-m5f6-wqqh.
 *
 * A reliable reader should process a jump in the sequence numbers of a writer without blocking, no matter how big the
 * jump is, and should only accept the sample after the jump when max_samples leaves room for the missing ones.
 */
TEST(TransportUDP, MaliciousSequenceNumberJump)
{
    const int32_t unlimited = eprosima::fastdds::dds::LENGTH_UNLIMITED;
    const SequenceNumber_t small_jump(0, 3u);
    const SequenceNumber_t huge_jump(0x01000000, 3u);  // 2^56 + 3
    const SequenceNumber_t highest_sn(0x7FFFFFFF, 0xFFFFFFFFu);  // 2^63 - 1

    // Small jump skipped by a HEARTBEAT: both samples are delivered
    {
        SCOPED_TRACE("Small jump, HEARTBEAT, unlimited samples");
        malicious_sequence_number_jump_test(small_jump, false, unlimited, true);
    }

    // Small jump skipped by a GAP: both samples are delivered
    {
        SCOPED_TRACE("Small jump, GAP, unlimited samples");
        malicious_sequence_number_jump_test(small_jump, true, unlimited, true);
    }

    // Small jump with room for the missing sample in max_samples: both samples are delivered
    {
        SCOPED_TRACE("Small jump, HEARTBEAT, limited samples");
        malicious_sequence_number_jump_test(small_jump, false, 5000, true);
    }

    // Huge jump skipped by a HEARTBEAT: both samples are delivered
    {
        SCOPED_TRACE("Huge jump, HEARTBEAT, unlimited samples");
        malicious_sequence_number_jump_test(huge_jump, false, unlimited, true);
    }

    // Huge jump skipped by a GAP: both samples are delivered
    {
        SCOPED_TRACE("Huge jump, GAP, unlimited samples");
        malicious_sequence_number_jump_test(huge_jump, true, unlimited, true);
    }

    // Huge jump without room for the missing samples in max_samples: the second sample is rejected
    {
        SCOPED_TRACE("Huge jump, HEARTBEAT, limited samples");
        malicious_sequence_number_jump_test(huge_jump, false, 5000, false);
    }

    // Jump to the highest sequence number, skipped by a HEARTBEAT: both samples are delivered.
    // Sequence numbers saturate, so firstSN and lastSN are also the highest one.
    {
        SCOPED_TRACE("Jump to the highest sequence number, HEARTBEAT, unlimited samples");
        malicious_sequence_number_jump_test(highest_sn, false, unlimited, true);
    }

    // Jump to the highest sequence number, skipped by a GAP: both samples are delivered
    {
        SCOPED_TRACE("Jump to the highest sequence number, GAP, unlimited samples");
        malicious_sequence_number_jump_test(highest_sn, true, unlimited, true);
    }
}

// Test for ==operator UDPTransportDescriptor is not required as it is an abstract class and in UDPv4 is same method
// Test for copy UDPTransportDescriptor is not required as it is an abstract class and in UDPv4 is same method

// Test == operator for UDPv4
TEST(BlackBox, UDPv4_equal_operator)
{
    // UDPv4TransportDescriptor
    UDPv4TransportDescriptor udpv4_transport_1;
    UDPv4TransportDescriptor udpv4_transport_2;

    // Compare equal in defult values
    ASSERT_EQ(udpv4_transport_1, udpv4_transport_2);

    // Modify some default values in 1
    udpv4_transport_1.non_blocking_send = !udpv4_transport_1.non_blocking_send; // change default value
    udpv4_transport_1.m_output_udp_socket = udpv4_transport_1.m_output_udp_socket + 10; // change default value

    ASSERT_FALSE(udpv4_transport_1 == udpv4_transport_2); // operator== != operator!=, using operator== == false instead

    // Modify default values in 2
    udpv4_transport_2.non_blocking_send = !udpv4_transport_2.non_blocking_send; // change default value
    udpv4_transport_2.m_output_udp_socket = udpv4_transport_2.m_output_udp_socket + 10; // change default value

    ASSERT_EQ(udpv4_transport_1, udpv4_transport_2);
}

// Test copy constructor and copy assignment for UDPv4
TEST(BlackBox, UDPv4_copy)
{
    UDPv4TransportDescriptor udpv4_transport;
    udpv4_transport.non_blocking_send = !udpv4_transport.non_blocking_send; // change default value
    udpv4_transport.m_output_udp_socket = udpv4_transport.m_output_udp_socket + 10; // change default value

    // Copy constructor
    UDPv4TransportDescriptor udpv4_transport_copy_constructor(udpv4_transport);
    EXPECT_EQ(udpv4_transport, udpv4_transport_copy_constructor);

    // Copy assignment
    UDPv4TransportDescriptor udpv4_transport_copy = udpv4_transport;
    EXPECT_EQ(udpv4_transport_copy, udpv4_transport);
}

// Test == operator for UDPv6
TEST(BlackBox, UDPv6_equal_operator)
{
    // UDPv6TransportDescriptor
    eprosima::fastdds::rtps::UDPv6TransportDescriptor udpv6_transport_1;
    eprosima::fastdds::rtps::UDPv6TransportDescriptor udpv6_transport_2;

    // Compare equal in defult values
    ASSERT_EQ(udpv6_transport_1, udpv6_transport_2);

    // Modify some default values in 1
    udpv6_transport_1.non_blocking_send = !udpv6_transport_1.non_blocking_send; // change default value
    udpv6_transport_1.m_output_udp_socket = udpv6_transport_1.m_output_udp_socket + 10; // change default value

    ASSERT_FALSE(udpv6_transport_1 == udpv6_transport_2); // operator== != operator!=, using operator== == false instead


    // Modify some default values in 2
    udpv6_transport_2.non_blocking_send = !udpv6_transport_2.non_blocking_send; // change default value
    udpv6_transport_2.m_output_udp_socket = udpv6_transport_2.m_output_udp_socket + 10; // change default value

    ASSERT_EQ(udpv6_transport_1, udpv6_transport_2);
}

// Test copy constructor and copy assignment for UDPv6
TEST(BlackBox, UDPv6_copy)
{
    // Change some varibles in order to check the non default cretion
    eprosima::fastdds::rtps::UDPv6TransportDescriptor udpv6_transport;
    udpv6_transport.non_blocking_send = !udpv6_transport.non_blocking_send; // change default value
    udpv6_transport.m_output_udp_socket = udpv6_transport.m_output_udp_socket + 10; // change default value

    // Copy constructor
    eprosima::fastdds::rtps::UDPv6TransportDescriptor udpv6_transport_copy_constructor(udpv6_transport);
    EXPECT_EQ(udpv6_transport, udpv6_transport_copy_constructor);

    // Copy assignment
    eprosima::fastdds::rtps::UDPv6TransportDescriptor udpv6_transport_copy = udpv6_transport;
    EXPECT_EQ(udpv6_transport_copy, udpv6_transport);
}

TEST(TransportUDP, MaliciousDataFragSubmsgLengthUnderflowIgnore)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<UnboundedHelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<UnboundedHelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousDataFragSubmsgLengthUnderflow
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
                uint8_t flags = 0x00;
#else
                uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 0x1C;
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x1C;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{ 1 };
                uint32_t fragment_starting_num = 1;
                uint16_t fragments_in_submessage = 8;
                uint16_t fragment_size = 65500;
                uint32_t sample_size = 500000;
            };

            Header header;
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    reader.startReception(1);

    // Send malicious data
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousDataFragSubmsgLengthUnderflow malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.data.header.writer_id = writer_guid.entityId;
        malicious_packet.data.header.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Malicious message should have been skipped.
    EXPECT_EQ(0u, reader.block_for_all(std::chrono::milliseconds(500)));
}

TEST(TransportUDP, MaliciousDataFragZeroFragmentSizeStaleMemory)
{
    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousDataFragZeroFragmentSize
    {
        std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
        std::array<uint8_t, 2> protocol_version{ {2, 3} };
        std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
        GuidPrefix_t sender_prefix{};

        struct DataFragSubMsg
        {
            uint8_t submessage_id = 0x16;
#if FASTDDS_IS_BIG_ENDIAN_TARGET
            uint8_t flags = 0x00;
#else
            uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
            uint16_t octets_to_next_header = 36;
            uint16_t extra_flags = 0;
            uint16_t octets_to_inline_qos = 0x1C;
            EntityId_t reader_id{};
            EntityId_t writer_id{};
            SequenceNumber_t sn{ 2 };
            uint32_t fragment_starting_num = 1;
            uint16_t fragments_in_submessage = 1;
            uint16_t fragment_size = 0;
            uint32_t sample_size = 25;
            std::array<uint8_t, 4> payload{ {0, 0, 0, 0} };
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    // Set common QoS. PREALLOCATED forces reuse of the buffer freed by the legitimate sample
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .mem_policy(eprosima::fastdds::rtps::PREALLOCATED_MEMORY_MODE)
            .datasharing_off()
            .history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    // A second sample would be a leaked duplicate
    reader.startReception(2);

    // Seed the payload pool with a recognizable sample and let it be consumed and released
    auto data = default_helloworld_data_generator(1);
    writer.send(data);
    ASSERT_TRUE(data.empty());
    reader.block_for_at_least(1);

    // Send malicious data
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousDataFragZeroFragmentSize malicious_packet{};
        malicious_packet.sender_prefix = writer_guid.guidPrefix;
        malicious_packet.data.writer_id = writer_guid.entityId;
        malicious_packet.data.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(malicious_packet));
        msg.init(reinterpret_cast<octet*>(&malicious_packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Leaked sample should not have been delivered.
    EXPECT_EQ(1u, reader.block_for_all(std::chrono::milliseconds(500)));
}

// Regression for the StatelessReader fragment-reuse heap overflow. Detected by AddressSanitizer.
TEST(TransportUDP, MaliciousDataFragReuseHeapOverflow)
{
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousDataFrag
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
                uint8_t flags = 0x00;
#else
                uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 532;   // 32-byte DATA_FRAG header + 500-byte payload
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x1C;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{ 1 };
                uint32_t fragment_starting_num = 1;
                uint16_t fragments_in_submessage = 1;
                uint16_t fragment_size = 500;
                uint32_t sample_size = 1000;
            };

            Header header;
            std::array<uint8_t, 500> payload{};
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    // BEST_EFFORT selects the StatelessReader; DYNAMIC_RESERVE sizes the buffer to sample_size
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .mem_policy(eprosima::fastdds::rtps::DYNAMIC_RESERVE_MEMORY_MODE)
            .datasharing_off()
            .reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
    writer.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);

    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    reader.startReception(1);

    auto writer_guid = writer.datawriter_guid();

    auto send_fragment = [&](const SequenceNumber_t& sn, uint16_t fragment_size)
            {
                MaliciousDataFrag packet{};
                packet.sender_prefix = writer_guid.guidPrefix;
                packet.data.header.writer_id = writer_guid.entityId;
                packet.data.header.reader_id = reader.datareader_guid().entityId;
                packet.data.header.sn = sn;
                packet.data.header.fragment_size = fragment_size;

                CDRMessage_t msg(0);
                uint32_t msg_len = static_cast<uint32_t>(sizeof(packet));
                msg.init(reinterpret_cast<octet*>(&packet), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, reader_locator);
            };

    // First fragment leaves a pending change; the second reuses its buffer
    send_fragment({ 0, 1 }, 500);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    send_fragment({ 0, 2 }, 999);

    // Reuse must not overflow the buffer.
    EXPECT_EQ(0u, reader.block_for_all(std::chrono::milliseconds(500)));
}

// Regression for the single-fragment tiny-sample heap overflow. Detected by AddressSanitizer.
TEST(TransportUDP, MaliciousDataFragTinySampleHeapOverflow)
{
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);

    struct MaliciousDataFrag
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
                uint8_t flags = 0x00;
#else
                uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 35;    // 32-byte DATA_FRAG header + 3-byte payload
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x1C;
                EntityId_t reader_id{};
                EntityId_t writer_id{};
                SequenceNumber_t sn{ 1 };
                uint32_t fragment_starting_num = 1;
                uint16_t fragments_in_submessage = 1;
                uint16_t fragment_size = 3;
                uint32_t sample_size = 3;
            };

            Header header;
            std::array<uint8_t, 3> payload{};
        }
        data;
    };

    UDPMessageSender fake_msg_sender;

    // DYNAMIC_RESERVE sizes the buffer to sample_size, yielding a sub-4-byte reassembly buffer
    reader.disable_builtin_transport().add_user_transport_to_pparams(udp_transport)
            .mem_policy(eprosima::fastdds::rtps::DYNAMIC_RESERVE_MEMORY_MODE)
            .datasharing_off()
            .reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
    writer.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);

    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    reader.startReception(1);

    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousDataFrag packet{};
        packet.sender_prefix = writer_guid.guidPrefix;
        packet.data.header.writer_id = writer_guid.entityId;
        packet.data.header.reader_id = reader.datareader_guid().entityId;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(packet));
        msg.init(reinterpret_cast<octet*>(&packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Reserving a tiny buffer must not overflow it.
    EXPECT_EQ(0u, reader.block_for_all(std::chrono::milliseconds(500)));
}

/**
 * @test Regression for GHSA-59r6-wqgr-c8gj.
 *
 * A writer should ignore a NACK_FRAG requesting fragment 0, which does not exist, and keep on working.
 */
TEST(TransportUDP, MaliciousNackFragZeroFragment)
{
    malicious_nack_frag_test(std::make_shared<UDPv4TransportDescriptor>(), 0u, 1u, {0x80000000u});
}

/**
 * @test Regression for GHSA-59r6-wqgr-c8gj.
 *
 * A writer should ignore a NACK_FRAG whose only requested fragment, base (0xFFFFFF02) + 255, wraps around to
 * fragment 1, and keep on working.
 */
TEST(TransportUDP, MaliciousNackFragWrapsAroundToValidFragment)
{
    malicious_nack_frag_test(std::make_shared<UDPv4TransportDescriptor>(), 0xFFFFFF02u, 256u,
            {0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u});
}

#ifdef INSTANTIATE_TEST_SUITE_P
#define GTEST_INSTANTIATE_TEST_MACRO(x, y, z, w) INSTANTIATE_TEST_SUITE_P(x, y, z, w)
#else
#define GTEST_INSTANTIATE_TEST_MACRO(x, y, z, w) INSTANTIATE_TEST_CASE_P(x, y, z, w)
#endif // ifdef INSTANTIATE_TEST_SUITE_P

GTEST_INSTANTIATE_TEST_MACRO(TransportUDP,
        TransportUDP,
        testing::Combine(testing::Values(TRANSPORT), testing::Values(false, true)),
        [](const testing::TestParamInfo<TransportUDP::ParamType>& info)
        {
            bool udpv4 = std::get<1>(info.param);
            std::string suffix = udpv4 ? "UDPv4" : "UDPv6";
            switch (std::get<0>(info.param))
            {
                case TRANSPORT:
                default:
                    return "Transport" + suffix;
            }

        });
