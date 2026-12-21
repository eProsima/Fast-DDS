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

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <fastdds/dds/core/policy/ParameterTypes.hpp>
#include <fastdds/dds/core/policy/QosPolicies.hpp>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/domain/DomainParticipantListener.hpp>
#include <fastdds/dds/domain/qos/DomainParticipantQos.hpp>
#include <fastdds/rtps/attributes/PropertyPolicy.hpp>
#include <fastdds/rtps/builtin/data/ParticipantBuiltinTopicData.hpp>
#include <fastdds/rtps/common/CDRMessage_t.hpp>
#include <fastdds/rtps/common/Locator.hpp>
#include <fastdds/rtps/common/Property.hpp>
#include <fastdds/rtps/participant/ParticipantDiscoveryInfo.hpp>
#include <fastdds/rtps/reader/ReaderDiscoveryStatus.hpp>
#include <fastdds/rtps/writer/WriterDiscoveryStatus.hpp>
#include <fastdds/rtps/transport/test_UDPv4TransportDescriptor.hpp>
#include <fastdds/utils/IPFinder.hpp>

#include <gtest/gtest.h>

#include "../utils/filter_helpers.hpp"
#include "BlackboxTests.hpp"
#include "PubSubParticipant.hpp"
#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"
#include "UDPMessageSender.hpp"


// Regression test for redmine issue 11857
TEST(DDSDiscovery, IgnoreParticipantFlags)
{
    // This participant is created with:
    // - ignoreParticipantFlags = FILTER_SAME_PROCESS (will avoid discovery of p2)
    // - metatrafficUnicastLocatorList = 127.0.0.1:7399, 127.0.0.1:7398 (to ensure two listening threads are created)
    PubSubReader<HelloWorldPubSubType> p1(TEST_TOPIC_NAME);
    p1.set_xml_filename("discovery_participant_flags_profile.xml");
    p1.set_participant_profile("participant_1");
    p1.init();
    EXPECT_TRUE(p1.isInitialized());

    // This participant is created with initialPeersList = 127.0.0.1:7399
    // When the announcements of this participant arrive to p1, they will be ignored, and thus p1 will not
    // announce itself back to p2.
    PubSubReader<HelloWorldPubSubType> p2(TEST_TOPIC_NAME);
    p2.set_xml_filename("discovery_participant_flags_profile.xml");
    p2.set_participant_profile("participant_2");
    p2.init();
    EXPECT_TRUE(p2.isInitialized());
    EXPECT_FALSE(p2.wait_participant_discovery(1, std::chrono::seconds(1)));
    EXPECT_FALSE(p1.wait_participant_discovery(1, std::chrono::seconds(1)));

    // This participant is created with:
    // - initialPeersList = 127.0.0.1:7398
    // - a custom guid prefix
    // The announcements of this participant will arrive to p1 on a different listening thread.
    // Due to the custom prefix, they should not be ignored, and mutual discovery should happen
    PubSubReader<HelloWorldPubSubType> p3(TEST_TOPIC_NAME);
    p3.set_xml_filename("discovery_participant_flags_profile.xml");
    p3.set_participant_profile("participant_3");
    p3.init();
    EXPECT_TRUE(p1.wait_participant_discovery());
    EXPECT_TRUE(p3.wait_participant_discovery());
}

/**
 * This test checks that adding servers to the Discovery Server list results in discovering those participants.
 * It does so by:
 *    1. Creating two servers and one client that is only connected to one server. At this point check discovery
 *       state.
 *    2. Then, connect the client to the other server and check discovery again.
 *    3. Finally connect the two servers by adding one of them to the others list
 */
TEST(DDSDiscovery, AddDiscoveryServerToListUDP)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    char* value = nullptr;
    std::string W_UNICAST_PORT_RANDOM_NUMBER_STR;

    /* Get random port from the environment */
    value = std::getenv("W_UNICAST_PORT_RANDOM_NUMBER");
    if (value != nullptr)
    {
        W_UNICAST_PORT_RANDOM_NUMBER_STR = value;
    }
    else
    {
        W_UNICAST_PORT_RANDOM_NUMBER_STR = "11811";
    }

    /* Create first server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_1_qos;
    server_1_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    // Generate server's listening locator
    Locator_t locator_server_1;
    IPLocator::setIPv4(locator_server_1, 127, 0, 0, 1);
    uint32_t server_1_port = stoi(W_UNICAST_PORT_RANDOM_NUMBER_STR);
    locator_server_1.port = server_1_port;
    server_1_qos.builtin.metatrafficUnicastLocatorList.push_back(locator_server_1);
    // Init server
    ASSERT_TRUE(server_1.wire_protocol(server_1_qos).init_participant());

    /* Create second server */
    PubSubParticipant<HelloWorldPubSubType> server_2(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_2_qos;
    server_2_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    // Generate server's listening locator
    Locator_t locator_server_2;
    IPLocator::setIPv4(locator_server_2, 127, 0, 0, 1);
    uint32_t server_2_port = stoi(W_UNICAST_PORT_RANDOM_NUMBER_STR) + 1;
    locator_server_2.port = server_2_port;
    server_2_qos.builtin.metatrafficUnicastLocatorList.push_back(locator_server_2);
    // Init server
    ASSERT_TRUE(server_2.wire_protocol(server_2_qos).init_participant());

    /* Create a client that connects to the first server from the beginning */
    PubSubParticipant<HelloWorldPubSubType> client(0u, 0u, 0u, 0u);
    // Set participant as client
    WireProtocolConfigQos client_qos;
    client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    // Connect to first server
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);
    // Init client
    ASSERT_TRUE(client.wire_protocol(client_qos).init_participant());

    /**
     * Check that server_1 and client_1 only know each other, and that server_2 does has not
     * discovered anyone
     */
    server_1.wait_discovery(std::chrono::seconds::zero(), 1, true);
    client.wait_discovery(std::chrono::seconds::zero(), 1, true);
    server_2.wait_discovery(std::chrono::seconds::zero(), 0, true);

    /* Add server_2 to client */
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_2);
    // Update client's servers list
    ASSERT_TRUE(client.update_wire_protocol(client_qos));

    /* Check that the servers only know about the client and that the client knows about both servers */
    server_1.wait_discovery(std::chrono::seconds::zero(), 1, true);
    client.wait_discovery(std::chrono::seconds::zero(), 2, true);
    server_2.wait_discovery(std::chrono::seconds::zero(), 1, true);

    /* Add server_2 to server_1 */
    server_1_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_2);
    ASSERT_TRUE(server_1.update_wire_protocol(server_1_qos));

    /* Check that they all know each other */
    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true);
    client.wait_discovery(std::chrono::seconds::zero(), 2, true);
    server_2.wait_discovery(std::chrono::seconds::zero(), 2, true);
}

/**
 * This test checks that adding servers to the Discovery Server list results in discovering those participants.
 * It does so by:
 *    1. Creating two servers and two clients that are only connected to the first server. Discovery is checked
 *       at this state.
 *    2. Then, connect client_1 to the second server and check discovery again.
 *    3. Finally connect the two servers by adding one of them to the others list and check disvoery again.
 */
TEST(DDSDiscovery, AddDiscoveryServerToListTCP)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    // TCP default DS port
    constexpr uint16_t W_UNICAST_PORT_RANDOM_NUMBER_STR = 42100;

    /* Create first server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_1_qos;
    uint16_t server_1_port = W_UNICAST_PORT_RANDOM_NUMBER_STR;
    Locator_t locator_server_1;
    // Add TCP transport
    auto descriptor_1 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_1->add_listener_port(server_1_port);

    // Init server
    ASSERT_TRUE(server_1.fill_server_qos(server_1_qos, locator_server_1, server_1_port, LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_1)
                    .init_participant());

    /* Create second server */
    PubSubParticipant<HelloWorldPubSubType> server_2(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_2_qos;
    Locator_t locator_server_2;
    uint16_t server_2_port = server_1_port + 1;
    // Add TCP transport
    auto descriptor_2 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_2->add_listener_port(server_2_port);

    // Init server
    ASSERT_TRUE(server_2.fill_server_qos(server_2_qos, locator_server_2, server_2_port, LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_2)
                    .init_participant());


    /* Create a client that connects to the first server from the beginning with higher listening_port*/
    PubSubParticipant<HelloWorldPubSubType> client_1(0u, 0u, 0u, 0u);
    // Set participant as client
    WireProtocolConfigQos client_qos_1;
    client_qos_1.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    // Connect to first server
    client_qos_1.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);
    auto descriptor_3 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    uint16_t client_1_port = server_1_port + 10;
    descriptor_3->add_listener_port(client_1_port);
    // Init client
    ASSERT_TRUE(client_1.wire_protocol(client_qos_1)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_3)
                    .init_participant());

    /* Create a client that connects to the first server from the beginning with lower listening_port*/
    PubSubParticipant<HelloWorldPubSubType> client_2(0u, 0u, 0u, 0u);
    // Set participant as client
    WireProtocolConfigQos client_qos_2;
    client_qos_2.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    // Connect to first server
    client_qos_2.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);
    auto descriptor_4 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    uint16_t client_2_port = server_1_port - 10;
    descriptor_4->add_listener_port(client_2_port);
    // Init client
    ASSERT_TRUE(client_2.wire_protocol(client_qos_2)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_4)
                    .init_participant());

    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows client1 and client2
    client_1.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    client_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    server_2.wait_discovery(std::chrono::seconds::zero(), 0, true); // Knows no one

    /* Add server_2 to client */
    client_qos_1.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_2);
    // Update client_1's servers list
    ASSERT_TRUE(client_1.update_wire_protocol(client_qos_1));

    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows client1 and client2
    client_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server2
    client_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    server_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows client1

    /* Add server_2 to server_1 */
    server_1_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_2);
    ASSERT_TRUE(server_1.update_wire_protocol(server_1_qos));

    server_1.wait_discovery(std::chrono::seconds::zero(), 3, true); // Knows client1, client2 and server2
    client_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server2
    client_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    server_2.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows client1 and server1
}

TEST(DDSDiscovery, ServersConnectionTCP)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    // TCP default DS port
    constexpr uint16_t W_UNICAST_PORT_RANDOM_NUMBER_STR = 41100;

    /* Create first server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_1_qos;
    Locator_t locator_server_1;
    uint16_t server_1_port = W_UNICAST_PORT_RANDOM_NUMBER_STR;
    // Add TCP transport
    auto descriptor_1 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_1->add_listener_port(server_1_port);
    // Init server
    ASSERT_TRUE(server_1.fill_server_qos(server_1_qos, locator_server_1, server_1_port, LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_1)
                    .init_participant());

    /* Create second server */
    PubSubParticipant<HelloWorldPubSubType> server_2(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_2_qos;
    Locator_t locator_server_2;
    uint16_t server_2_port = server_1_port + 1;
    // Add TCP transport
    auto descriptor_2 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_2->add_listener_port(server_2_port);

    // Connect to first server
    server_2_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);

    // Init server
    ASSERT_TRUE(server_2.fill_server_qos(server_2_qos, locator_server_2, server_2_port, LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_2)
                    .init_participant());

    /* Create third server */
    PubSubParticipant<HelloWorldPubSubType> server_3(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_3_qos;
    Locator_t locator_server_3;
    uint16_t server_3_port = server_1_port - 1;
    // Add TCP transport
    auto descriptor_3 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_3->add_listener_port(server_3_port);
    // Connect to first server
    server_3_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);

    // Init server
    ASSERT_TRUE(server_3.fill_server_qos(server_3_qos, locator_server_3, server_3_port, LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_3)
                    .init_participant());

    // Check adding servers before initialization
    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server2 and server3
    server_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    server_3.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1

    /* Add server_3 to server_2 */
    server_2_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_3);
    ASSERT_TRUE(server_2.update_wire_protocol(server_2_qos));

    // Check adding servers after initialization
    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server2 and server3
    server_2.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server3
    server_3.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server2
}

/*
 * This tests checks that DataReader::get_subscription_matched_status() and
 * DataWriter::get_publication_matched_status() return the correct last_publication_handle
 * and last_subscription_handle respectively; that is, the handle to the last DataWriter/DataReader which
 * discovery/un-discovery triggered a change in the DataReader/DataWriter MatchedStatus.
 *
 * It does so by creating two pairs of DataReader-DataWriter at different times, waiting for matching/unmatching
 * and check the last_publication_handle and last_subscription_handle respectively:
 *
 * 1. Create a DR and DW in the same partition and wait for discovery
 * 2. Check that the last_*_handle is the correct one
 * 3. Create another DR and DW in the same partition and wait for discovery
 * 4. Check that old DR and DW report the new DW and DR as last_*_handle
 * 5. Change old DW to a different partition and wait for undiscovery
 * 6. Check that both DR report the old DW as last_publication_handle
 * 7. Change old DR to a partition different than the other two and wait for undiscovery
 * 8. Check that old DR and new DW report each other as last_*_handle
 */
TEST(DDSDiscovery, UpdateMatchedStatus)
{
    /* Create DataReaders and DataWriters */
    PubSubWriter<HelloWorldPubSubType> datawriter_1(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> datareader_1(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> datawriter_2(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> datareader_2(TEST_TOPIC_NAME);

    /* Init first pair of DataReader-DataWriter */
    datareader_1
            .partition("A")
            .init();
    ASSERT_TRUE(datareader_1.isInitialized());

    datawriter_1
            .partition("A")
            .init();
    ASSERT_TRUE(datawriter_1.isInitialized());

    /* Wait for discovery */
    datareader_1.wait_discovery(std::chrono::seconds(3), 1);
    datawriter_1.wait_discovery(1, std::chrono::seconds(3));
    ASSERT_EQ(datareader_1.get_matched(), 1u);
    ASSERT_EQ(datawriter_1.get_matched(), 1u);

    /* Check that the reported last_*_handle are correct */
    ASSERT_EQ(datareader_1.get_subscription_matched_status().last_publication_handle,
            datawriter_1.datawriter_ihandle());
    ASSERT_EQ(datawriter_1.get_publication_matched_status().last_subscription_handle,
            datareader_1.datareader_ihandle());

    /* Init second pair of DataReader-DataWriter */
    datareader_2
            .partition("A")
            .init();
    ASSERT_TRUE(datareader_2.isInitialized());

    datawriter_2
            .partition("A")
            .init();
    ASSERT_TRUE(datawriter_2.isInitialized());

    /*
     * Wait for discovery:
     *   - DR_1: DW_1, DW_2
     *   - DR_2: DW_1, DW_2
     *   - DW_1: DR_1, DR_2
     *   - DW_2: DR_1, DR_2
     */
    datareader_1.wait_discovery(std::chrono::seconds(3), 2);
    datawriter_1.wait_discovery(2, std::chrono::seconds(3));
    datareader_2.wait_discovery(std::chrono::seconds(3), 2);
    datawriter_2.wait_discovery(2, std::chrono::seconds(3));

    ASSERT_EQ(datareader_1.get_matched(), 2u);
    ASSERT_EQ(datawriter_1.get_matched(), 2u);
    ASSERT_EQ(datareader_2.get_matched(), 2u);
    ASSERT_EQ(datawriter_2.get_matched(), 2u);

    /* Check that the reported last_*_handle are correct */
    ASSERT_EQ(datareader_1.get_subscription_matched_status().last_publication_handle,
            datawriter_2.datawriter_ihandle());
    ASSERT_EQ(datawriter_1.get_publication_matched_status().last_subscription_handle,
            datareader_2.datareader_ihandle());

    /*
     * Change DW_1's partition and wait for undiscovery:
     *   - DR_1: DW_2
     *   - DR_2: DW_2
     *   - DW_1:
     *   - DW_2: DR_1, DR_2
     */
    datawriter_1.update_partition("B");
    datawriter_1.wait_reader_undiscovery(0);
    datareader_1.wait_writer_undiscovery(1);
    datareader_2.wait_writer_undiscovery(1);

    /* Check that the reported last_*_handle are correct */
    ASSERT_EQ(datareader_1.get_subscription_matched_status().last_publication_handle,
            datawriter_1.datawriter_ihandle());
    ASSERT_EQ(datareader_2.get_subscription_matched_status().last_publication_handle,
            datawriter_1.datawriter_ihandle());

    /*
     * Change DR_1 partition and wait for undiscovery:
     *   - DR_1:
     *   - DR_2: DW_2
     *   - DW_1:
     *   - DW_2: DR_2
     */
    datareader_1.update_partition("C");
    datareader_1.wait_writer_undiscovery(0);
    datawriter_2.wait_reader_undiscovery(1);

    /* Check that the reported last_*_handle are correct */
    ASSERT_EQ(datareader_1.get_subscription_matched_status().last_publication_handle,
            datawriter_2.datawriter_ihandle());
    ASSERT_EQ(datawriter_2.get_publication_matched_status().last_subscription_handle,
            datareader_1.datareader_ihandle());

    /* Clean up entities */
    datareader_1.destroy();
    datareader_2.destroy();
    datawriter_1.destroy();
    datawriter_2.destroy();
}

/*
 * This is a regression test for redmine issue 21355.
 *
 * In order to check that the on_publication_matched() and on_subscription_matched() callbacks are always called with
 * either +1 or -1 as the current_count_change, this test creates and destroys multiple DataReaders and DataWriters in
 * different threads, with a listener that counts the number of times on_publication_matched() and
 * on_subscription_matched() are called with current_count_change different than 1 or -1.
 *
 * The test fails if any of the calls to on_publication_matched() or on_subscription_matched() is made with a
 * current_count_change different than 1 or -1.
 */
TEST(DDSDiscovery, MatchedCallbackListenerMultithread)
{
    constexpr size_t NUM_THREADS = 25;

    struct TestListener
        : public eprosima::fastdds::dds::DataReaderListener
        , public eprosima::fastdds::dds::DataWriterListener
    {
        std::atomic<uint32_t> reader_other_calls{ 0 };
        std::atomic<uint32_t> writer_other_calls{ 0 };

        void on_publication_matched(
                eprosima::fastdds::dds::DataWriter*,
                const eprosima::fastdds::dds::PublicationMatchedStatus& info) override
        {
            if ((info.current_count_change != 1) && (info.current_count_change != -1))
            {
                ++writer_other_calls;
            }
        }

        void on_subscription_matched(
                eprosima::fastdds::dds::DataReader*,
                const eprosima::fastdds::dds::SubscriptionMatchedStatus& info) override
        {
            if ((info.current_count_change != 1) && (info.current_count_change != -1))
            {
                ++reader_other_calls;
            }
        }

    };

    std::ostringstream t;
    t << TEST_TOPIC_NAME << "_" << asio::ip::host_name() << "_" << GET_PID();
    std::string topic_name = t.str();
    TestListener listener;
    eprosima::fastdds::dds::TypeSupport type(new HelloWorldPubSubType());

    auto create_entities = [&listener, &topic_name, &type]()
            {
                using namespace eprosima::fastdds::dds;

                uint32_t domain_id = static_cast<uint32_t>(GET_PID()) % 100;
                auto factory = DomainParticipantFactory::get_shared_instance();
                DomainParticipantQos participant_qos;
                factory->get_default_participant_qos(participant_qos);
                participant_qos.setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4);
                participant_qos.wire_protocol().builtin.discovery_config.leaseDuration.seconds = 0;
                participant_qos.wire_protocol().builtin.discovery_config.leaseDuration.nanosec = 100000000;
                participant_qos.wire_protocol().builtin.discovery_config.leaseDuration_announcementperiod.seconds = 0;
                participant_qos.wire_protocol().builtin.discovery_config.leaseDuration_announcementperiod.nanosec =
                        50000000;

                auto participant = factory->create_participant(domain_id, participant_qos);
                ASSERT_NE(participant, nullptr);

                type.register_type(participant);
                auto topic = participant->create_topic(topic_name, type.get_type_name(), TOPIC_QOS_DEFAULT);
                ASSERT_NE(topic, nullptr);

                auto publisher = participant->create_publisher(PUBLISHER_QOS_DEFAULT);
                ASSERT_NE(publisher, nullptr);

                DataWriterQos datawriter_qos;
                publisher->get_default_datawriter_qos(datawriter_qos);
                datawriter_qos.data_sharing().off();
                auto datawriter = publisher->create_datawriter(topic, datawriter_qos, &listener);
                ASSERT_NE(datawriter, nullptr);

                auto subscriber = participant->create_subscriber(SUBSCRIBER_QOS_DEFAULT);
                ASSERT_NE(subscriber, nullptr);

                DataReaderQos datareader_qos;
                subscriber->get_default_datareader_qos(datareader_qos);
                datareader_qos.data_sharing().off();
                auto datareader = subscriber->create_datareader(topic, datareader_qos, &listener);
                ASSERT_NE(datareader, nullptr);

                HelloWorld msg;
                msg.index(1);
                datawriter->write(&msg);

                SampleInfo info;
                datareader->take_next_sample(&msg, &info);

                participant->delete_contained_entities();
                factory->delete_participant(participant);

                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            };

    std::vector<std::thread> threads;
    threads.reserve(NUM_THREADS);
    for (size_t i = 0; i < NUM_THREADS; ++i)
    {
        threads.emplace_back(create_entities);
    }

    for (auto& thread : threads)
    {
        thread.join();
    }

    EXPECT_EQ(listener.reader_other_calls.load(), 0u);
    EXPECT_EQ(listener.writer_other_calls.load(), 0u);
}

TEST(DDSDiscovery, EndpointMatchingCallbackAlwaysTrue)
{
    using namespace std::chrono_literals;

    std::atomic_uint32_t writer_calls {0};
    std::atomic_uint32_t reader_calls {0};

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    writer.set_should_endpoints_match_function(
        [&](const eprosima::fastdds::dds::SubscriptionBuiltinTopicData&,
        const eprosima::fastdds::dds::PublicationBuiltinTopicData&)
        {
            ++writer_calls;
            return true;
        });

    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    reader.set_should_endpoints_match_function(
        [&](const eprosima::fastdds::dds::SubscriptionBuiltinTopicData&,
        const eprosima::fastdds::dds::PublicationBuiltinTopicData&)
        {
            ++reader_calls;
            return true;
        });

    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery(3s, 1u);
    writer.wait_discovery(1u, 3s);

    ASSERT_EQ(reader.get_matched(), 1u);
    ASSERT_EQ(writer.get_matched(), 1u);
    ASSERT_GE(reader_calls.load(), 1u);
    ASSERT_GE(writer_calls.load(), 1u);
}

TEST(DDSDiscovery, EndpointMatchingCallbackAlwaysFalse)
{
    using namespace std::chrono_literals;

    std::atomic_uint32_t writer_calls {0};
    std::atomic_uint32_t reader_calls {0};

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    writer.set_should_endpoints_match_function(
        [&](const eprosima::fastdds::dds::SubscriptionBuiltinTopicData&,
        const eprosima::fastdds::dds::PublicationBuiltinTopicData&)
        {
            ++writer_calls;
            return false;
        });

    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    reader.set_should_endpoints_match_function(
        [&](const eprosima::fastdds::dds::SubscriptionBuiltinTopicData&,
        const eprosima::fastdds::dds::PublicationBuiltinTopicData&)
        {
            ++reader_calls;
            return false;
        });

    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery(2s, 1u);
    writer.wait_discovery(1u, 2s);

    ASSERT_FALSE(reader.is_matched());
    ASSERT_FALSE(writer.is_matched());
    ASSERT_GE(reader_calls.load(), 1u);
    ASSERT_GE(writer_calls.load(), 1u);
    ASSERT_EQ(reader.get_matched(), 0u);
    ASSERT_EQ(writer.get_matched(), 0u);
}

TEST(DDSDiscovery, EndpointMatchingCallbackSelectivelyMatchesOneWriter)
{
    using namespace std::chrono_literals;

    // Writer that will be matched
    PubSubWriter<HelloWorldPubSubType> allowed_writer(TEST_TOPIC_NAME);
    allowed_writer.setPublisherIDs(1u, 1u);
    allowed_writer.init();
    ASSERT_TRUE(allowed_writer.isInitialized());

    // Writer that wont be matched due to the callback
    PubSubWriter<HelloWorldPubSubType> rejected_writer(TEST_TOPIC_NAME);
    rejected_writer.setPublisherIDs(2u, 2u);
    rejected_writer.init();
    ASSERT_TRUE(rejected_writer.isInitialized());

    const auto allowed_entity_id = allowed_writer.datawriter_guid().entityId;

    std::atomic_uint32_t reader_calls {0};


    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    reader.set_should_endpoints_match_function(
        [&, allowed_entity_id](
            const eprosima::fastdds::dds::SubscriptionBuiltinTopicData&,
            const eprosima::fastdds::dds::PublicationBuiltinTopicData& writer_info)
        {
            // Simple callback that will only accept the allowed_writer
            ++reader_calls;
            return writer_info.guid.entityId == allowed_entity_id;
        });
    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    reader.wait_discovery(3s, 1u);
    allowed_writer.wait_discovery(1u, 3s);

    // Check that only the allowed writer is matched from the reader's perspective
    ASSERT_EQ(reader.get_matched(), 1u);
    ASSERT_GE(reader_calls.load(), 1u);

    // NOTE: Beware, the rejected_writer hasn't rejected the reader, so it believes it is matched.
}

/**
 * This test checks that the physical properties are correctly sent on the DATA[p], and that the
 * ParticipantProxyData on the receiver side has the correct values.
 *
 * This is done by creating two different participants, one of them overloading
 * DomainParticipantListener::on_participant_discovery(). This callback is used to check the
 * ParticipantProxyData from the other participant, asserting that the received physical information
 * is the same as the one in the sending participant.
 *
 * Additionally, it checks that whenever the properties are not in the QoS, they are not in the
 * received ParticipantProxyData either.
 *
 */
TEST(DDSDiscovery, ParticipantProxyPhysicalData)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    class CustomDomainParticipantListener : public DomainParticipantListener
    {
    public:

        CustomDomainParticipantListener(
                std::condition_variable* cv,
                std::mutex* mtx,
                std::atomic<bool>* found)
            : remote_participant_info(nullptr)
            , cv_(cv)
            , mtx_(mtx)
            , found_(found)
        {
        }

        ~CustomDomainParticipantListener()
        {
            if (nullptr != remote_participant_info)
            {
                delete remote_participant_info;
            }
            remote_participant_info = nullptr;
            cv_ = nullptr;
            mtx_ = nullptr;
            found_ = nullptr;
        }

        void on_participant_discovery(
                DomainParticipant* participant,
                eprosima::fastdds::rtps::ParticipantDiscoveryStatus status,
                const eprosima::fastdds::dds::ParticipantBuiltinTopicData& info,
                bool& should_be_ignored)
        {
            static_cast<void>(should_be_ignored);
            std::unique_lock<std::mutex> lck(*mtx_);
            if (status ==
                    eprosima::fastdds::rtps::ParticipantDiscoveryStatus::DISCOVERED_PARTICIPANT)
            {
                static_cast<void>(participant);
                if (nullptr != remote_participant_info)
                {
                    delete remote_participant_info;
                }
                remote_participant_info = new ParticipantBuiltinTopicData(info);
                found_->store(true);
                cv_->notify_one();
            }
        }

        eprosima::fastdds::dds::ParticipantBuiltinTopicData* remote_participant_info;

    private:

        using DomainParticipantListener::on_participant_discovery;

        std::condition_variable* cv_;

        std::mutex* mtx_;

        std::atomic<bool>* found_;
    };

    int domain_id = std::rand() % 100;

    std::vector<std::string> physical_property_names =
    {
        parameter_policy_physical_data_host,
        parameter_policy_physical_data_user,
        parameter_policy_physical_data_process
    };

    DomainParticipantQos qos;
#ifndef FASTDDS_STATISTICS
    // Make sure the physical properties are there even when there are no statistics
    for (auto physical_property_name : physical_property_names)
    {
        qos.properties().properties().emplace_back(physical_property_name, "");
    }
#endif // ifndef FASTDDS_STATISTICS

    std::atomic<bool> participant_found = {false};
    std::condition_variable cv;
    std::mutex listener_mutex;
    CustomDomainParticipantListener listener(&cv, &listener_mutex, &participant_found);

    /* Positive case, i.e. the properties are in the QoS and thus in the ParticipantProxyData */
    DomainParticipant* part_1 = DomainParticipantFactory::get_instance()->create_participant(domain_id, qos);
    DomainParticipant* part_2 = DomainParticipantFactory::get_instance()->create_participant(domain_id, qos, &listener);

    // This loops runs until part_2 receives a on_participant_discovery holding information about part_1
    while (true)
    {
        // Wait until some participant is found
        std::unique_lock<std::mutex> lck(listener_mutex);
        cv.wait(lck, [&]
                {
                    return participant_found.load() == true;
                });
        // Reset participant found flag
        participant_found.store(false);

        // Prevent assertion on spurious discovery of a participant from elsewhere
        if (part_1->guid() == listener.remote_participant_info->guid)
        {
            // Check that all three properties are present in the ParticipantProxyData, and that their value
            // is that of the property in part_1 (the original property value)
            for (auto physical_property_name : physical_property_names)
            {
                // Find property in ParticipantProxyData
                auto received_property = std::find_if(
                    listener.remote_participant_info->properties.begin(),
                    listener.remote_participant_info->properties.end(),
                    [&](const ParameterProperty_t& property)
                    {
                        return property.first() == physical_property_name;
                    });
                ASSERT_NE(received_property, listener.remote_participant_info->properties.end());

                // Find property in first participant
                auto part_1_property = PropertyPolicyHelper::find_property(
                    part_1->get_qos().properties(), physical_property_name);
                ASSERT_NE(nullptr, part_1_property);

                // Check that the property in the first participant has the same value as the one in
                // the ParticipantProxyData representing the first participant in the second one
                ASSERT_EQ(received_property->second(), *part_1_property);
            }
            break;
        }
    }

    DomainParticipantFactory::get_instance()->delete_participant(part_1);
    DomainParticipantFactory::get_instance()->delete_participant(part_2);

    /* Negative case, i.e. the properties are in not the QoS and thus not in the ParticipantProxyData */
    // Remove properties from QoS
    qos.properties().properties().clear();
    part_1 = DomainParticipantFactory::get_instance()->create_participant(domain_id, qos);
    part_2 = DomainParticipantFactory::get_instance()->create_participant(domain_id, qos, &listener);

    // Check that first participant does not have the properties
    for (auto physical_property_name : physical_property_names)
    {
        // Find property in first participant
        auto part_1_property = PropertyPolicyHelper::find_property(
            part_1->get_qos().properties(), physical_property_name);
        ASSERT_EQ(nullptr, part_1_property);
    }

    // This loops runs until part_2 receives a on_participant_discovery holding information about part_1
    while (true)
    {
        // Wait until some participant is found
        std::unique_lock<std::mutex> lck(listener_mutex);
        cv.wait(lck, [&]
                {
                    return participant_found.load() == true;
                });
        // Reset participant found flag
        participant_found.store(false);

        // Prevent assertion on spurious discovery of a participant from elsewhere
        if (part_1->guid() == listener.remote_participant_info->guid)
        {
            // Check that none of the three properties are present in the ParticipantProxyData.
            for (auto physical_property_name : physical_property_names)
            {
                // Look for property in ParticipantProxyData
                auto received_property = std::find_if(
                    listener.remote_participant_info->properties.begin(),
                    listener.remote_participant_info->properties.end(),
                    [&](const ParameterProperty_t& property)
                    {
                        return property.first() == physical_property_name;
                    });
                ASSERT_EQ(received_property, listener.remote_participant_info->properties.end());
            }
            break;
        }
    }

    DomainParticipantFactory::get_instance()->delete_participant(part_1);
    DomainParticipantFactory::get_instance()->delete_participant(part_2);
}

/**
 * This is a regression test for readmine issue #16104.
 *
 * It first creates a participant with an external locator on IP address 8.8.8.8 and a custom listener that keeps
 * the locators information of the last discovered participant.
 *
 * It then creates participants with different addresses on their external locators, and checks the corresponding
 * ones are selected.
 */
TEST(DDSDiscovery, DDSDiscoveryDoesNotDropUDPLocator)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    struct CustomDomainParticipantListener : public DomainParticipantListener
    {
        using DomainParticipantListener::on_participant_discovery;

        std::mutex mtx;
        std::condition_variable cv;
        GUID_t guid;
        RemoteLocatorList metatraffic;

        void on_participant_discovery(
                DomainParticipant* /*participant*/,
                ParticipantDiscoveryStatus status,
                const ParticipantBuiltinTopicData& info,
                bool& should_be_ignored) override
        {
            static_cast<void>(should_be_ignored);
            if (status == ParticipantDiscoveryStatus::DISCOVERED_PARTICIPANT)
            {
                std::lock_guard<std::mutex> guard(mtx);
                guid = info.guid;
                metatraffic = info.metatraffic_locators;
                cv.notify_all();
            }
        }

    };

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();

    CustomDomainParticipantListener listener;

    eprosima::fastdds::rtps::LocatorWithMask loc;
    loc.port = 1234;
    loc.mask(24);

    DomainParticipantQos qos1;
    IPLocator::setIPv4(loc, "8.8.8.8");
    qos1.allocation().locators.max_unicast_locators = 100;
    qos1.wire_protocol().builtin.metatraffic_external_unicast_locators[1][0].push_back(loc);
    DomainParticipant* part1 = factory->create_participant(0, qos1, &listener, StatusMask::none());

    auto perform_check = [&](const char* address, bool shold_be_local)
            {
                DomainParticipantQos qos2;
                IPLocator::setIPv4(loc, address);
                qos2.allocation().locators.max_unicast_locators = 100;
                qos2.wire_protocol().builtin.metatraffic_external_unicast_locators[1][0].push_back(loc);

                {
                    DomainParticipant* part2 = factory->create_participant(0, qos2, nullptr, StatusMask::none());
                    auto part2_guid = part2->guid();
                    {
                        std::unique_lock<std::mutex> lock(listener.mtx);
                        listener.cv.wait(lock, [&]
                                {
                                    return listener.guid == part2_guid;
                                });
                    }
                    factory->delete_participant(part2);

                    std::cout << listener.metatraffic << std::endl;
                    if (shold_be_local)
                    {
                        EXPECT_NE(listener.metatraffic.unicast[0], loc);
                    }
                    else
                    {
                        EXPECT_EQ(listener.metatraffic.unicast[0], loc);
                    }
                }
            };

    perform_check("8.8.8.8", true);
    perform_check("8.8.8.9", false);

    factory->delete_participant(part1);
}

/**
 * This is a regression test for #1929
 * Checks that the disposal of an matched Endpoint is correctly received
 * by a remote participant when DYNAMIC_REUSABLE memory mode is used
 */
TEST(DDSDiscovery, WriterAndReaderMatchUsingDynamicReusableMemoryMode)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    WireProtocolConfigQos qos;

    qos.builtin.readerHistoryMemoryPolicy = eprosima::fastdds::rtps::DYNAMIC_REUSABLE_MEMORY_MODE;

    PubSubWriter<HelloWorldPubSubType> writer("test");
    PubSubReader<HelloWorldPubSubType> reader("test");

    writer.set_wire_protocol_qos(qos).init();
    ASSERT_TRUE(writer.isInitialized());

    reader.set_wire_protocol_qos(qos).init();
    ASSERT_TRUE(reader.isInitialized());

    writer.wait_discovery();
    reader.wait_discovery();

    ASSERT_TRUE(reader.is_matched());
    ASSERT_TRUE(writer.is_matched());

    reader.delete_datareader();

    ASSERT_TRUE(writer.wait_reader_undiscovery(std::chrono::seconds(3)));

}

/**
 * This test checks the missing file case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckMissingFileXmlStaticDiscoveryFile)
{
    std::string file = "MissingFile.xml";
    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the correct data case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_OK
 */
TEST(DDSDiscovery, CheckCorrectXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_OK);
}

/**
 * This test checks the incorrect <staticdiscovery> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectStaticdiscoveryXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscoveryBROKEN>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect <participant> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectParticipantXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participantBROKEN>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect <reader> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</readerBROKEN>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <userId> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderUserIDXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userIdBROKEN>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}
/**
 * This test checks the incorrect reader <entityID> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderEntityIDXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityIDBROKEN>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <topicName> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderTopicNameXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicNameBROKEN>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect data case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderTopicDataTypeXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataTypeBROKEN>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <topicKind> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderTopicKindXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKindBROKEN>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <partitionQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderPartitionQosXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQosBROKEN>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <reliabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderReliabilityQosXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQosBROKEN>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <durabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderDurabilityQosXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQosBROKEN>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <multicastLocator> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectReaderMulticastLocatorXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" BROKEN/>" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect <writer> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writerBROKEN>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <userId> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterUserIDXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userIdBROKEN>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <entityID> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterEntityIDXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityIDBROKEN>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <topicName> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterTopicNameXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicNameBROKEN>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <topicDataType> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterTopicDataTypeXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataTypeBROKEN>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <topicKind> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterTopicKindXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKindBROKEN>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <partitionQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterPartitionQosXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQosBROKEN>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <reliabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterReliabilityQosXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQosBROKEN>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <durabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns eprosima::fastdds::dds::RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckIncorrectWriterDurabilityQosXmlStaticDiscoveryFile)
{
    std::string file = "data://<?xml version=\"1.0\" encoding=\"utf-8\"?>" \
            "<staticdiscovery>" \
            "<participant>" \
            "<name>SPMDEETISS10_DefaultPartition</name>" \
            "<reader>" \
            "<userId>11</userId>" \
            "<entityID>11</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQos>" \
            "<multicastLocator address=\"239.255.0.1\" port=\"7401\" />" \
            "</reader>" \
            "<writer>" \
            "<userId>12</userId>" \
            "<entityID>12</entityID>" \
            "<topicName>topic1</topicName>" \
            "<topicDataType>Topic1</topicDataType>" \
            "<topicKind>WITH_KEY</topicKind>" \
            "<partitionQos>DefaultPartition</partitionQos>" \
            "<reliabilityQos>RELIABLE_RELIABILITY_QOS</reliabilityQos>" \
            "<durabilityQos>TRANSIENT_LOCAL_DURABILITY_QOS</durabilityQosBROKEN>" \
            "</writer>" \
            "</participant>" \
            "</staticdiscovery>";

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), eprosima::fastdds::dds::RETCODE_ERROR);
}

/**
 * Regression test for redmine issue #17919
 */
static void test_DDSDiscovery_WaitSetMatchedStatus(
        bool with_listener)
{
    using namespace eprosima;

    auto factory = fastdds::dds::DomainParticipantFactory::get_instance();
    fastdds::dds::DomainParticipantQos pqos;
    factory->get_default_participant_qos(pqos);
    uint32_t ignore_flags =
            fastdds::rtps::ParticipantFilteringFlags::FILTER_DIFFERENT_HOST |
            fastdds::rtps::ParticipantFilteringFlags::FILTER_DIFFERENT_PROCESS;
    pqos.wire_protocol().builtin.discovery_config.ignoreParticipantFlags =
            static_cast<fastdds::rtps::ParticipantFilteringFlags>(ignore_flags);

    fastdds::dds::DomainParticipantListener listener;
    auto listener_to_use = with_listener ? &listener : nullptr;

    fastdds::dds::DomainParticipant* participant = factory->create_participant(0, pqos, listener_to_use);
    ASSERT_NE(participant, nullptr);

    fastdds::dds::TypeSupport type(new HelloWorldPubSubType());
    EXPECT_EQ(type.register_type(participant), eprosima::fastdds::dds::RETCODE_OK);

    auto topic = participant->create_topic(TEST_TOPIC_NAME, type->get_name(), fastdds::dds::TOPIC_QOS_DEFAULT);
    ASSERT_NE(topic, nullptr);

    auto publisher = participant->create_publisher(fastdds::dds::PUBLISHER_QOS_DEFAULT);
    ASSERT_NE(publisher, nullptr);

    auto data_writer = publisher->create_datawriter(topic, fastdds::dds::DATAWRITER_QOS_DEFAULT);
    ASSERT_NE(data_writer, nullptr);

    auto thread_run = [data_writer]()
            {
                fastdds::dds::WaitSet wait_set;
                fastdds::dds::ConditionSeq triggered_conditions;

                fastdds::dds::StatusCondition& condition = data_writer->get_statuscondition();
                condition.set_enabled_statuses(fastdds::dds::StatusMask::publication_matched());
                wait_set.attach_condition(condition);

                fastdds::dds::PublicationMatchedStatus matched_status{};
                while (1 > matched_status.current_count)
                {
                    ReturnCode_t ret_code = wait_set.wait(triggered_conditions, fastdds::dds::c_TimeInfinite);
                    if (eprosima::fastdds::dds::RETCODE_OK != ret_code)
                    {
                        continue;
                    }

                    for (fastdds::dds::Condition* cond : triggered_conditions)
                    {
                        fastdds::dds::StatusCondition* status_cond = dynamic_cast<fastdds::dds::StatusCondition*>(cond);
                        if (nullptr != status_cond)
                        {
                            EXPECT_EQ(status_cond, &condition);
                            fastdds::dds::Entity* entity = status_cond->get_entity();
                            EXPECT_EQ(entity, data_writer);
                            fastdds::dds::StatusMask changed_statuses = entity->get_status_changes();

                            if (changed_statuses.is_active(fastdds::dds::StatusMask::publication_matched()))
                            {
                                data_writer->get_publication_matched_status(matched_status);
                            }
                        }
                    }
                }
            };

    std::thread waiting_thread(thread_run);

    auto subscriber = participant->create_subscriber(fastdds::dds::SUBSCRIBER_QOS_DEFAULT);
    ASSERT_NE(subscriber, nullptr);

    auto data_reader = subscriber->create_datareader(topic, fastdds::dds::DATAREADER_QOS_DEFAULT);
    ASSERT_NE(data_reader, nullptr);

    waiting_thread.join();

    participant->delete_contained_entities();
    factory->delete_participant(participant);
}

TEST(DDSDiscovery, WaitSetMatchedStatus)
{
    test_DDSDiscovery_WaitSetMatchedStatus(false);
    test_DDSDiscovery_WaitSetMatchedStatus(true);
}

// Regression test for redmine issue 20409
TEST(DDSDiscovery, DataracePDP)
{
    using namespace eprosima;
    using namespace eprosima::fastdds;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    class CustomDomainParticipantListener : public DomainParticipantListener
    {
    public:

        using DomainParticipantListener::on_participant_discovery;

        CustomDomainParticipantListener()
            : DomainParticipantListener()
            , discovery_future(discovery_promise.get_future())
            , destruction_future(destruction_promise.get_future())
            , undiscovery_future(undiscovery_promise.get_future())
        {
        }

        void on_participant_discovery(
                DomainParticipant* /*participant*/,
                ParticipantDiscoveryStatus status,
                const ParticipantBuiltinTopicData& /*info*/,
                bool& /*should_be_ignored*/) override
        {
            if (status == eprosima::fastdds::rtps::ParticipantDiscoveryStatus::DISCOVERED_PARTICIPANT)
            {
                try
                {
                    discovery_promise.set_value();
                }
                catch (std::future_error&)
                {
                    // do nothing
                }
                destruction_future.wait();
            }
            else if (status == eprosima::fastdds::rtps::ParticipantDiscoveryStatus::REMOVED_PARTICIPANT ||
                    status == eprosima::fastdds::rtps::ParticipantDiscoveryStatus::DROPPED_PARTICIPANT)
            {
                try
                {
                    undiscovery_promise.set_value();
                }
                catch (std::future_error&)
                {
                    // do nothing
                }
            }
        }

        std::promise<void> discovery_promise;
        std::future<void> discovery_future;

        std::promise<void> destruction_promise;
        std::future<void> destruction_future;

        std::promise<void> undiscovery_promise;
        std::future<void> undiscovery_future;
    };

    // Disable intraprocess
    LibrarySettings settings;
    DomainParticipantFactory::get_instance()->get_library_settings(settings);
    auto prev_intraprocess_delivery = settings.intraprocess_delivery;
    settings.intraprocess_delivery = INTRAPROCESS_OFF;
    DomainParticipantFactory::get_instance()->set_library_settings(settings);

    // DDS Domain Id
    const unsigned int DOMAIN_ID = (uint32_t)GET_PID() % 230;

    // This is a non deterministic test, so we will run it several times to increase probability of data race detection
    // if it exists.
    const unsigned int N_ITER = 10;
    unsigned int iter_idx = 0;
    while (iter_idx < N_ITER)
    {
        iter_idx++;

        DomainParticipantQos qos;
        qos.transport().use_builtin_transports = false;
        auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();
        qos.transport().user_transports.push_back(udp_transport);

        // Create discoverer participant (the one where a data race on PDP might occur)
        CustomDomainParticipantListener participant_listener;
        DomainParticipant* participant = DomainParticipantFactory::get_instance()->create_participant(DOMAIN_ID, qos,
                        &participant_listener);

        DomainParticipantQos aux_qos;
        aux_qos.transport().use_builtin_transports = false;
        auto aux_udp_transport = std::make_shared<test_UDPv4TransportDescriptor>();
        aux_qos.transport().user_transports.push_back(aux_udp_transport);

        // Create auxiliary participant to be discovered
        aux_qos.wire_protocol().builtin.discovery_config.leaseDuration_announcementperiod = Duration_t(1, 0);
        aux_qos.wire_protocol().builtin.discovery_config.leaseDuration = Duration_t(1, 10);
        DomainParticipant* aux_participant = DomainParticipantFactory::get_instance()->create_participant(DOMAIN_ID,
                        aux_qos);

        // Wait for discovery
        participant_listener.discovery_future.wait();

        // Shutdown auxiliary participant's network, so it will be removed after lease duration
        aux_udp_transport->test_transport_options->test_UDPv4Transport_ShutdownAllNetwork = true;
        DomainParticipantFactory::get_instance()->delete_participant(aux_participant);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // Wait for longer than lease duration

        try
        {
            // NOTE: at this point, the discoverer participant is stuck in a UDP discovery thread (unicast or multicast).
            // At the same time, the events thread is stuck at PDP::remove_remote_participant (lease duration expired
            // and so the discovered participant is removed), trying to acquire the callback mutex taken by the
            // discovery thread.

            // If we now signal the discovery thread to continue, a data race might occur if the received
            // ParticipantProxyData, which is further being processed in the discovery thread (assignRemoteEndpoints),
            // gets deleted/cleared by the events thread at the same time.
            // Note that a similar situation might arise in other scenarios, such as on the concurrent reception of a
            // data P and data uP each on a different thread (unicast and multicast), however these are harder to
            // reproduce in a regression test.
            participant_listener.destruction_promise.set_value();
        }
        catch (std::future_error&)
        {
            // do nothing
        }

        participant_listener.undiscovery_future.wait();
        DomainParticipantFactory::get_instance()->delete_participant(participant);
    }

    // Reestablish previous intraprocess configuration
    settings.intraprocess_delivery = prev_intraprocess_delivery;
    DomainParticipantFactory::get_instance()->set_library_settings(settings);
}

/*!
 * @test: Test for validating correct behavior of PID_DOMAIN_ID
 *
 * This test checks that two PDP Simple participants with the same PID_DOMAIN_ID
 * are able to discover each other.
 * It also checks that the PID_DOMAIN_ID is sent and received.
 *
 */
TEST(DDSDiscovery, pdp_simple_participants_exchange_same_pid_domain_id_and_discover)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;
    using namespace eprosima::fastdds::rtps;

    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    auto reader_test_transport = std::make_shared<test_UDPv4TransportDescriptor>();
    auto writer_test_transport = std::make_shared<test_UDPv4TransportDescriptor>();

    bool reader_received_pid_domin_id = true;
    bool writer_sends_pid_domin_id = true;

    auto find_pid_domain_id = [](CDRMessage_t& msg, bool& pid_was_found)
            {
                uint32_t qos_size = 0;
                uint32_t original_pos = msg.pos;
                bool is_sentinel = false;

                while (!is_sentinel)
                {
                    msg.pos = original_pos + qos_size;

                    uint16_t pid = eprosima::fastdds::helpers::cdr_parse_u16(
                        (char*)&msg.buffer[msg.pos]);
                    msg.pos += 2;
                    uint16_t plength = eprosima::fastdds::helpers::cdr_parse_u16(
                        (char*)&msg.buffer[msg.pos]);
                    msg.pos += 2;
                    bool valid = true;

                    if (pid == eprosima::fastdds::dds::PID_SENTINEL)
                    {
                        // PID_SENTINEL is always considered of length 0
                        plength = 0;
                        is_sentinel = true;
                    }

                    qos_size += (4 + plength);

                    // Align to 4 byte boundary and prepare for next iteration
                    qos_size = (qos_size + 3) & ~3;

                    if (!valid || ((msg.pos + plength) > msg.length))
                    {
                        return false;
                    }
                    else if (!is_sentinel)
                    {
                        if (pid == eprosima::fastdds::dds::PID_DOMAIN_ID)
                        {
                            uint32_t domain_id = eprosima::fastdds::helpers::cdr_parse_u32(
                                (char*)&msg.buffer[msg.pos]);
                            if (domain_id == (uint32_t)GET_PID() % 230)
                            {
                                pid_was_found = true;
                            }
                            break;
                        }
                    }
                }

                // Do not drop the packet in any case
                return false;
            };

    reader_test_transport->drop_builtin_data_messages_filter_ = [&](CDRMessage_t& msg)
            {
                return find_pid_domain_id(msg, reader_received_pid_domin_id);
            };

    writer_test_transport->drop_builtin_data_messages_filter_ = [&](CDRMessage_t& msg)
            {
                return find_pid_domain_id(msg, writer_sends_pid_domin_id);
            };

    reader.disable_builtin_transport().add_user_transport_to_pparams(reader_test_transport);
    writer.disable_builtin_transport().add_user_transport_to_pparams(writer_test_transport);

    reader.init();
    writer.init();

    ASSERT_TRUE(reader.isInitialized());
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    ASSERT_TRUE(writer_sends_pid_domin_id);
    ASSERT_TRUE(reader_received_pid_domin_id);
}

/*!
 * @test: Test for validating correct behavior of PID_DOMAIN_ID
 *
 * This test checks that two PDP Simple participants in different domains
 * do not discover each other despite the first one is initial peer of the second.
 *
 */
TEST(DDSDiscovery, pdp_simple_initial_peer_participants_with_different_domain_ids_do_not_discover)
{
    PubSubWriter<HelloWorldPubSubType> writer_domain_1(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> reader_domain_2(TEST_TOPIC_NAME);

    writer_domain_1.set_xml_filename("discovery_participants_initial_peers_profile.xml");
    writer_domain_1.set_participant_profile("participant_from_domain_1", true);
    writer_domain_1.init();
    EXPECT_TRUE(writer_domain_1.isInitialized());

    reader_domain_2.set_xml_filename("discovery_participants_initial_peers_profile.xml");
    reader_domain_2.set_participant_profile("participant_from_domain_2", true);
    reader_domain_2.init();
    EXPECT_TRUE(reader_domain_2.isInitialized());

    writer_domain_1.wait_discovery(std::chrono::seconds(2));
    reader_domain_2.wait_discovery(std::chrono::seconds(2));

    ASSERT_FALSE(writer_domain_1.is_matched());
    ASSERT_FALSE(reader_domain_2.is_matched());
}

/*!
 * @test: Test for validating correct behavior of PID_DOMAIN_ID
 *
 * This test checks that a Discovery Server and a Client in different domains,
 * discover each other.
 *
 */
TEST(DDSDiscovery, client_server_participants_with_different_domain_ids_discover)
{
    PubSubReader<HelloWorldPubSubType> server_domain_1(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> client_domain_2(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> client_domain_3(TEST_TOPIC_NAME);

    server_domain_1.set_xml_filename("discovery_participants_client_server_profile.xml");
    server_domain_1.set_participant_profile("ds_server", true);
    server_domain_1.init();
    EXPECT_TRUE(server_domain_1.isInitialized());

    client_domain_2.set_xml_filename("discovery_participants_client_server_profile.xml");
    client_domain_2.set_participant_profile("ds_client_pub", true);
    client_domain_2.init();
    EXPECT_TRUE(client_domain_2.isInitialized());

    client_domain_3.set_xml_filename("discovery_participants_client_server_profile.xml");
    client_domain_3.set_participant_profile("ds_client_sub", true);
    client_domain_3.init();
    EXPECT_TRUE(client_domain_3.isInitialized());

    server_domain_1.wait_discovery(std::chrono::seconds(5));
    client_domain_2.wait_discovery(2, std::chrono::seconds(5));
    client_domain_3.wait_discovery(std::chrono::seconds(5));

    ASSERT_TRUE(client_domain_2.is_matched());
    ASSERT_TRUE(client_domain_3.is_matched());

    auto data = default_helloworld_data_generator();
    size_t data_size = data.size();

    client_domain_3.startReception(data);

    client_domain_2.send(data);
    EXPECT_TRUE(data.empty());

    // All data received
    EXPECT_EQ(client_domain_3.block_for_all(std::chrono::seconds(3)), data_size);
}

/*!
 * @test: regression test for redmine issue #23047
 *
 * This test checks that type_information is always copied between
 * proxy data copies/assignments, even if the type information is not assigned.
 *
 */
TEST(DDSDiscovery, proxy_data_assignment_operator_always_include_type_information)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;
    using namespace eprosima::fastdds::dds::xtypes;

    /**
     * A dummy type support class with the same type name as HelloWorldPubSubType.
     * Does not register any TypeIdentifier so related proxies will have no
     * type_information assigned.
     */
    class HelloWorldDummyType : public TopicDataType
    {
    public:

        HelloWorldDummyType()
            : TopicDataType()
        {
            set_name("HelloWorld");
            is_compute_key_provided = false;
            max_serialized_type_size = 16;
        }

        bool serialize(
                const void* const,
                fastdds::rtps::SerializedPayload_t&,
                fastdds::dds::DataRepresentationId_t) override
        {
            return true;
        }

        bool deserialize(
                fastdds::rtps::SerializedPayload_t&,
                void*) override
        {
            return true;
        }

        uint32_t calculate_serialized_size(
                const void* const,
                fastdds::dds::DataRepresentationId_t) override
        {
            return 0u;
        }

        void* create_data() override
        {
            return nullptr;
        }

        void delete_data(
                void*) override
        {
        }

        bool compute_key(
                fastdds::rtps::SerializedPayload_t&,
                fastdds::rtps::InstanceHandle_t&,
                bool) override
        {
            return true;
        }

        bool compute_key(
                const void* const,
                fastdds::rtps::InstanceHandle_t&,
                bool) override
        {
            return false;
        }

    private:

        using TopicDataType::calculate_serialized_size;
        using TopicDataType::serialize;
    };

    struct CustomParticipantReaders
    {
        class ReadersListener : public eprosima::fastdds::dds::DataReaderListener
        {
        public:

            ReadersListener(
                    std::condition_variable& cv)
                : cv_(cv)
            {
            }

            void on_subscription_matched(
                    eprosima::fastdds::dds::DataReader* /*datareader*/,
                    const eprosima::fastdds::dds::SubscriptionMatchedStatus& info) override
            {
                if (0 < info.current_count_change)
                {
                    std::cout << "Subscriber matched publisher " << info.last_publication_handle << std::endl;
                    n_matches_++;
                    cv_.notify_one();
                }
                else
                {
                    std::cout << "Subscriber unmatched publisher " << info.last_publication_handle << std::endl;
                    n_matches_--;
                    cv_.notify_one();
                }
            }

            std::atomic<uint16_t> n_matches_{0};
            std::condition_variable& cv_;

        };

        CustomParticipantReaders(
                const std::vector<std::pair<std::string, TypeSupport>>& topics_and_types,
                uint32_t ms_delay_between_creations = 10)
        {
            readers_listeners_.reserve(topics_and_types.size());

            DomainParticipantQos pqos;

            pqos.transport().use_builtin_transports = false;
            auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();
            pqos.transport().user_transports.push_back(udp_transport);

            participant_ = DomainParticipantFactory::get_instance()->create_participant(
                (uint32_t)GET_PID() % 230, pqos, nullptr);

            if (participant_ == nullptr)
            {
                std::cerr << "Error creating participant" << std::endl;
            }

            subscriber_ = participant_->create_subscriber(SUBSCRIBER_QOS_DEFAULT);

            if (subscriber_ == nullptr)
            {
                std::cerr << "Error creating subscriber" << std::endl;
            }

            for (auto& topic_and_type : topics_and_types)
            {
                participant_->register_type(topic_and_type.second);

                Topic* topic;

                // Magic to fit with the same one in PubSubWriter/Reader
                std::ostringstream t;
                t << topic_and_type.first << "_" << asio::ip::host_name() << "_" << GET_PID();

                topic = participant_->create_topic(t.str(), topic_and_type.second->get_name(), TOPIC_QOS_DEFAULT);

                if (topic == nullptr)
                {
                    std::cerr << "Error creating topic" << std::endl;
                }

                readers_listeners_.emplace_back(std::make_shared<ReadersListener>(cv_));

                DataReader* reader;
                reader = subscriber_->create_datareader(&(*topic), DATAREADER_QOS_DEFAULT,
                                readers_listeners_.back().get());
                if (reader == nullptr)
                {
                    std::cerr << "Error creating reader" << std::endl;
                }

                topics_and_readers_.push_back({topic, reader});

                std::this_thread::sleep_for(std::chrono::milliseconds(ms_delay_between_creations));
            }
        }

        bool wait_discovery(
                const std::vector<unsigned int>& expected_matches,
                std::chrono::seconds timeout = std::chrono::seconds::zero())
        {
            if (expected_matches.size() != readers_listeners_.size())
            {
                EPROSIMA_LOG_ERROR(TEST, "Expected matches size does not match readers listeners size");
                return false;
            }

            bool ret = false;
            std::unique_lock<std::mutex> lock(discovery_mutex_);

            if (timeout == std::chrono::seconds::zero())
            {
                cv_.wait(lock, [&]()
                        {
                            for (size_t i = 0; i < readers_listeners_.size(); ++i)
                            {
                                if (readers_listeners_[i]->n_matches_.load() < expected_matches[i])
                                {
                                    return false;
                                }
                            }
                            ret = true;
                            return true;
                        });
            }
            else
            {
                cv_.wait_for(lock, timeout, [&]()
                        {
                            for (size_t i = 0; i < readers_listeners_.size(); ++i)
                            {
                                if (readers_listeners_[i]->n_matches_.load() < expected_matches[i])
                                {
                                    return false;
                                }
                            }
                            ret = true;
                            return true;
                        });
            }

            return ret;
        }

        ~CustomParticipantReaders()
        {
            if (participant_)
            {
                participant_->delete_contained_entities();
                DomainParticipantFactory::get_instance()->delete_participant(participant_);
            }
        }

        DomainParticipant* participant_;
        std::vector<std::pair<Topic*, DataReader*>> topics_and_readers_;
        Subscriber* subscriber_;
        std::mutex discovery_mutex_;
        std::condition_variable cv_;
        std::vector<std::shared_ptr<ReadersListener>> readers_listeners_;
    };

    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    writer.disable_builtin_transport();
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();
    writer.add_user_transport_to_pparams(udp_transport);

    std::vector<std::pair<std::string, TypeSupport>> topics_and_types;
    topics_and_types.reserve(2);
    topics_and_types.push_back(std::make_pair("OtherTopic", TypeSupport(new Data64kbPubSubType())));
    topics_and_types.push_back(std::make_pair(TEST_TOPIC_NAME, TypeSupport(new HelloWorldDummyType())));

    writer.init();

    // Create two readers in the same participant on different topics
    // When the second reader is registered, it will try to match with the writer,
    // so it lookups and loads its ReaderProxyData into a temporal reader proxy pool
    // previously filled with the Data64k type (with type_information), which is not cleared before.
    // If the assignment operation in the ReaderProxyData for the HelloworldDummy type does not
    // always copy the type_information into the temporal proxydata,
    // the second reader will not be able to match with the writer, failing at EDP::valid_matching
    CustomParticipantReaders readers(
        topics_and_types);

    // Wait for the writer to match the second reader
    writer.wait_discovery();
    ASSERT_EQ(writer.get_matched(), 1u);

    // The second reader should match with the writer
    ASSERT_TRUE(readers.wait_discovery({0u, 1u}, std::chrono::seconds(3)));
}

/*!
 * @test: regression test for redmine issue #23252
 *
 * This test checks that only one packet is sent to multicast (per interface)
 * when a writer is matched with multiple readers.
 * Typically, it is expected to send one via localhost and another via local lan interface.
 */
TEST(DDSDiscovery, multicast_only_one_packet_sent_when_multiple_multicast_readers_matched)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;
    using namespace eprosima::fastdds::rtps;

    std::vector<std::shared_ptr<PubSubReader<HelloWorldPubSubType>>> readers;
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    auto writer_test_transport = std::make_shared<test_UDPv4TransportDescriptor>();

    const uint8_t n_readers = 5u;
    uint8_t n_multicast_times_sent = 0u;

    // Add new multicast locator with IP 239.255.0.4 and port 7900
    DataReaderQos reader_qos;
    eprosima::fastdds::rtps::Locator_t new_multicast_locator;
    eprosima::fastdds::rtps::LocatorList multicast_locators;
    eprosima::fastdds::rtps::IPLocator::setIPv4(new_multicast_locator, "239.255.0.4");
    new_multicast_locator.port = 6900u;
    multicast_locators.push_back(new_multicast_locator);

    writer_test_transport->locator_filter_ = [&n_multicast_times_sent, &new_multicast_locator](
        const eprosima::fastdds::rtps::Locator& destination, int32_t)
            {
                if (destination == new_multicast_locator)
                {
                    ++n_multicast_times_sent;
                }
                // Do not drop the packet in any case
                return false;
            };

    writer.disable_builtin_transport().add_user_transport_to_pparams(writer_test_transport);

    readers.reserve(n_readers);
    for (size_t i = 0; i < n_readers; ++i)
    {
        readers.emplace_back(
            std::make_shared<PubSubReader<HelloWorldPubSubType>>(TEST_TOPIC_NAME));
        readers.back()->multicast_locator_list(multicast_locators);
        readers.back()->init();
        ASSERT_TRUE(readers.back()->isInitialized());
    }

    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    // Wait for discoveries
    writer.wait_discovery(5);
    auto default_helloworld_data = default_helloworld_data_generator(1);

    for (const auto& reader : readers)
    {
        reader->wait_discovery(std::chrono::seconds::zero(), 1u);
        reader->startReception(default_helloworld_data);
    }

    writer.send_sample(default_helloworld_data.back());

    // Sample should be received by all readers
    for (const auto& reader : readers)
    {
        ASSERT_EQ(reader->block_for_all(std::chrono::seconds(3)), 1u);
    }

    std::vector<eprosima::fastdds::rtps::IPFinder::info_IP> ips;

    ASSERT_TRUE(IPFinder::getIPs(&ips, true));

    uint8_t n_v4_addresses = 0u;
    for (const auto& ip : ips)
    {
        if (ip.type == eprosima::fastdds::rtps::IPFinder::IP4 ||
                ip.type == eprosima::fastdds::rtps::IPFinder::IP4_LOCAL)
        {
            ++n_v4_addresses;
        }
    }

    // Check sample was only sent one per interface
    ASSERT_EQ(n_multicast_times_sent, n_v4_addresses);
}

//! Regression test for redmine issue 25485.
//! A participant using STATIC EDP parses 'EDS_*' properties received from any discovered
//! participant (regardless of the discovery protocol used by that remote participant) to learn
//! about its statically discovered endpoints. Such a property encodes an EntityId_t (at most 4
//! octets, i.e. at most 3 dots) as a dot-separated string. A malformed property with more dots
//! than that used to cause an out-of-bounds write while being parsed. Check that the victim
//! participant safely survives such a malformed property, and keeps working normally afterwards.
TEST(DDSDiscovery, static_edp_malformed_entity_id_property)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    /* Victim listener: keeps track of participant discovery */
    class DiscoveryListener : public DomainParticipantListener
    {
    public:

        void on_participant_discovery(
                DomainParticipant*,
                ParticipantDiscoveryStatus status,
                const ParticipantBuiltinTopicData&,
                bool& should_be_ignored) override
        {
            should_be_ignored = false;
            if (ParticipantDiscoveryStatus::DISCOVERED_PARTICIPANT == status)
            {
                std::lock_guard<std::mutex> lock(mtx_);
                participant_discovered_ = true;
                cv_.notify_all();
            }
        }

        bool wait_participant_discovery()
        {
            std::unique_lock<std::mutex> lock(mtx_);
            return cv_.wait_for(lock, std::chrono::seconds(5), [this]()
                           {
                               return participant_discovered_;
                           });
        }

    private:

        using DomainParticipantListener::on_participant_discovery;

        std::mutex mtx_;
        std::condition_variable cv_;
        bool participant_discovered_ = false;
    };

    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    uint32_t domain_id = (uint32_t)GET_PID() % 230;

    /* Victim: uses STATIC EDP with an empty configuration, so it will try to parse 'EDS_*'
     * properties advertised by any discovered participant. */
    DomainParticipantQos victim_qos = PARTICIPANT_QOS_DEFAULT;
    victim_qos.wire_protocol().builtin.discovery_config.use_SIMPLE_EndpointDiscoveryProtocol = false;
    victim_qos.wire_protocol().builtin.discovery_config.use_STATIC_EndpointDiscoveryProtocol = true;
    victim_qos.wire_protocol().builtin.discovery_config.static_edp_xml_config(
        "data://<staticdiscovery></staticdiscovery>");

    DiscoveryListener victim_listener;
    DomainParticipant* victim = factory->create_participant(domain_id, victim_qos, &victim_listener);
    ASSERT_NE(nullptr, victim);

    /* Attacker: announces a malformed EDS_ property. An EntityId_t only has 4 octets, so at most
     * 3 dots are expected in the property value. This one has way more than that. */
    DomainParticipantQos attacker_qos = PARTICIPANT_QOS_DEFAULT;
    {
        Property malformed;
        malformed.name("EDS_RA_5");
        std::string malformed_value = "66";
        for (size_t i = 0; i < 300; ++i)
        {
            malformed_value += ".66";
        }
        malformed.value(malformed_value);
        malformed.propagate(true);
        attacker_qos.properties().properties().push_back(malformed);
    }

    DiscoveryListener attacker_listener;
    DomainParticipant* attacker = factory->create_participant(domain_id, attacker_qos, &attacker_listener);
    ASSERT_NE(nullptr, attacker);

    /* If the parsing bug were still present, the victim would either crash while processing the
     * malformed property, or silently drop it and be unable to react to further discovery
     * traffic. Check that it stays alive and discovers the attacker normally. */
    ASSERT_TRUE(victim_listener.wait_participant_discovery());
    ASSERT_TRUE(attacker_listener.wait_participant_discovery());

    /* Clean up */
    factory->delete_participant(attacker);
    factory->delete_participant(victim);
}

//! Start a server, a client announcing @p bad_value as its DS_VERSION, and a well-formed client.
//! The server must reject the first one and still discover the second one.
static void check_server_rejects_ds_version(
        const std::string& bad_value)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    /* Server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    WireProtocolConfigQos server_1_qos;
    Locator_t locator_server_1;
    ASSERT_TRUE(server_1.fill_server_qos(server_1_qos, locator_server_1, global_port, LOCATOR_KIND_UDPv4)
                    .init_participant());

    /* Client announcing a malformed DS_VERSION */
    PubSubParticipant<HelloWorldPubSubType> bad_client(0u, 0u, 0u, 0u);
    WireProtocolConfigQos bad_client_qos;
    bad_client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    bad_client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);

    PropertyPolicy bad_props;
    bad_props.properties().emplace_back(Property("DS_VERSION", bad_value, true));

    ASSERT_TRUE(bad_client.wire_protocol(bad_client_qos)
                    .property_policy(bad_props)
                    .init_participant());

    // The server must reject it
    EXPECT_FALSE(server_1.wait_discovery(std::chrono::seconds(3), 1));

    /* Well-formed client, proves the server is still alive */
    PubSubParticipant<HelloWorldPubSubType> good_client(0u, 0u, 0u, 0u);
    WireProtocolConfigQos good_client_qos;
    good_client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    good_client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);
    ASSERT_TRUE(good_client.wire_protocol(good_client_qos).init_participant());

    EXPECT_TRUE(server_1.wait_discovery(std::chrono::seconds(5), 1, true));
}

/**
 * @test A Discovery Server must reject a client whose DS_VERSION is not a number and keep working.
 *
 * The server parsed DS_VERSION with std::stof, so a non-numeric value threw std::invalid_argument up
 * to the reception thread and terminated the process. The value is injected as a propagated user
 * property: the client announces it before its own DS_VERSION, so it is the one the server reads.
 */
TEST(DDSDiscovery, ServerRejectsNonNumericDSVersion)
{
    check_server_rejects_ds_version("abc");
}

/**
 * @test A Discovery Server must reject a client whose DS_VERSION does not fit in a float and keep
 * working.
 *
 * Counterpart of the test above for std::out_of_range, which a fix catching only
 * std::invalid_argument would miss.
 */
TEST(DDSDiscovery, ServerRejectsOutOfRangeDSVersion)
{
    check_server_rejects_ds_version("1e99999");
}

/**
 * @test A client of a Discovery Server must discover every endpoint of a client served by a
 * different, federated server, while neither server addresses the clients of the other one.
 *
 * Topology: client_1 -> server_1 <-> server_2 <- client_2
 *
 * Every client of a Discovery Server behaves as a super client, so each one must know all the
 * endpoints of the other, including those on topics it does not use itself, which can only reach it
 * relayed by its own server. At the same time, a server only talks to the participants it serves
 * directly, so server_1 must never address client_2 and server_2 must never address client_1.
 */
TEST(DDSDiscovery, discovery_server_relays_remote_client_endpoints)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    // Collects the endpoints a participant discovers, on any topic
    class EndpointDiscoveryListener : public DomainParticipantListener
    {
    public:

        void on_data_writer_discovery(
                DomainParticipant* participant,
                WriterDiscoveryStatus reason,
                const PublicationBuiltinTopicData& info,
                bool& should_be_ignored) override
        {
            should_be_ignored = false;
            if (WriterDiscoveryStatus::DISCOVERED_WRITER == reason &&
                    info.participant_guid != participant->guid())
            {
                std::lock_guard<std::mutex> guard(mtx_);
                remote_writer_topics_.insert(info.topic_name.to_string());
                cv_.notify_all();
            }
        }

        void on_data_reader_discovery(
                DomainParticipant* participant,
                ReaderDiscoveryStatus reason,
                const SubscriptionBuiltinTopicData& info,
                bool& should_be_ignored) override
        {
            should_be_ignored = false;
            if (ReaderDiscoveryStatus::DISCOVERED_READER == reason &&
                    info.participant_guid != participant->guid())
            {
                std::lock_guard<std::mutex> guard(mtx_);
                remote_reader_topics_.insert(info.topic_name.to_string());
                cv_.notify_all();
            }
        }

        bool wait_for_endpoints(
                const std::string& writer_topic,
                const std::string& reader_topic,
                const std::chrono::seconds& timeout)
        {
            std::unique_lock<std::mutex> lock(mtx_);
            return cv_.wait_for(lock, timeout, [&]()
                           {
                               return (0 != remote_writer_topics_.count(writer_topic)) &&
                                      (0 != remote_reader_topics_.count(reader_topic));
                           });
        }

    private:

        using DomainParticipantListener::on_data_writer_discovery;
        using DomainParticipantListener::on_data_reader_discovery;

        std::mutex mtx_;
        std::condition_variable cv_;
        std::set<std::string> remote_writer_topics_;
        std::set<std::string> remote_reader_topics_;
    };

    // Each client gets a known metatraffic port, so that the transport of the opposite server can
    // detect any datagram addressed to it
    const uint32_t client_1_metatraffic_port = static_cast<uint32_t>(global_port) + 20u;
    const uint32_t client_2_metatraffic_port = static_cast<uint32_t>(global_port) + 21u;

    std::atomic<size_t> messages_to_client_2{0};  // sent by server_1
    std::atomic<size_t> messages_to_client_1{0};  // sent by server_2

    // Counts the datagrams a server sends to the metatraffic port of the client it must not address
    auto counting_transport = [](std::atomic<size_t>& counter, uint32_t forbidden_port)
            {
                auto transport = std::make_shared<test_UDPv4TransportDescriptor>();
                transport->locator_filter_ = [&counter, forbidden_port](
                    const Locator& destination, int32_t)
                        {
                            if (destination.port == forbidden_port)
                            {
                                counter.fetch_add(1u, std::memory_order_seq_cst);
                            }
                            return false;  // Never drop
                        };
                return transport;
            };

    Locator_t locator_server_1;
    IPLocator::setIPv4(locator_server_1, 127, 0, 0, 1);
    locator_server_1.port = static_cast<uint32_t>(global_port) + 22u;

    Locator_t locator_server_2;
    IPLocator::setIPv4(locator_server_2, 127, 0, 0, 1);
    locator_server_2.port = static_cast<uint32_t>(global_port) + 23u;

    const uint32_t domain_id = static_cast<uint32_t>(GET_PID()) % 230;
    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();

    // Server 1, counting what it sends to client_2
    DomainParticipantQos server_1_qos;
    server_1_qos.wire_protocol().builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    server_1_qos.wire_protocol().builtin.metatrafficUnicastLocatorList.push_back(locator_server_1);
    server_1_qos.transport().use_builtin_transports = false;
    server_1_qos.transport().user_transports.push_back(
        counting_transport(messages_to_client_2, client_2_metatraffic_port));

    DomainParticipant* server_1 = factory->create_participant(domain_id, server_1_qos);
    ASSERT_NE(nullptr, server_1);

    // Server 2, federated with server 1 and counting what it sends to client_1
    DomainParticipantQos server_2_qos;
    server_2_qos.wire_protocol().builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    server_2_qos.wire_protocol().builtin.metatrafficUnicastLocatorList.push_back(locator_server_2);
    server_2_qos.wire_protocol().builtin.discovery_config.m_DiscoveryServers.push_back(locator_server_1);
    server_2_qos.transport().use_builtin_transports = false;
    server_2_qos.transport().user_transports.push_back(
        counting_transport(messages_to_client_1, client_1_metatraffic_port));

    DomainParticipant* server_2 = factory->create_participant(domain_id, server_2_qos);
    ASSERT_NE(nullptr, server_2);

    // Each client is connected to a single server
    auto client_qos = [](const Locator_t& server_locator, uint32_t metatraffic_port)
            {
                Locator_t metatraffic_locator;
                IPLocator::setIPv4(metatraffic_locator, 127, 0, 0, 1);
                metatraffic_locator.port = metatraffic_port;

                DomainParticipantQos qos;
                qos.wire_protocol().builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
                qos.wire_protocol().builtin.discovery_config.m_DiscoveryServers.push_back(server_locator);
                qos.wire_protocol().builtin.metatrafficUnicastLocatorList.push_back(metatraffic_locator);
                qos.setup_transports(BuiltinTransports::UDPv4);
                return qos;
            };

    EndpointDiscoveryListener client_1_listener;
    DomainParticipant* client_1 = factory->create_participant(
        domain_id, client_qos(locator_server_1, client_1_metatraffic_port), &client_1_listener);
    ASSERT_NE(nullptr, client_1);

    EndpointDiscoveryListener client_2_listener;
    DomainParticipant* client_2 = factory->create_participant(
        domain_id, client_qos(locator_server_2, client_2_metatraffic_port), &client_2_listener);
    ASSERT_NE(nullptr, client_2);

    // Every endpoint is on a topic the opposite client does not use, so the relay between the two
    // servers is the only way to discover it
    const std::string client_1_writer_topic = TEST_TOPIC_NAME + "_c1_writer";
    const std::string client_1_reader_topic = TEST_TOPIC_NAME + "_c1_reader";
    const std::string client_2_writer_topic = TEST_TOPIC_NAME + "_c2_writer";
    const std::string client_2_reader_topic = TEST_TOPIC_NAME + "_c2_reader";

    TypeSupport type(new HelloWorldPubSubType());
    ASSERT_EQ(RETCODE_OK, type.register_type(client_1));
    ASSERT_EQ(RETCODE_OK, type.register_type(client_2));

    // Creates a writer and a reader on their own topics
    auto create_endpoints = [&type](
        DomainParticipant* participant,
        const std::string& writer_topic,
        const std::string& reader_topic)
            {
                Publisher* publisher = participant->create_publisher(PUBLISHER_QOS_DEFAULT);
                Subscriber* subscriber = participant->create_subscriber(SUBSCRIBER_QOS_DEFAULT);
                ASSERT_NE(nullptr, publisher);
                ASSERT_NE(nullptr, subscriber);

                Topic* topic_w = participant->create_topic(writer_topic, type.get_type_name(), TOPIC_QOS_DEFAULT);
                Topic* topic_r = participant->create_topic(reader_topic, type.get_type_name(), TOPIC_QOS_DEFAULT);
                ASSERT_NE(nullptr, topic_w);
                ASSERT_NE(nullptr, topic_r);

                ASSERT_NE(nullptr, publisher->create_datawriter(topic_w, DATAWRITER_QOS_DEFAULT));
                ASSERT_NE(nullptr, subscriber->create_datareader(topic_r, DATAREADER_QOS_DEFAULT));
            };

    ASSERT_NO_FATAL_FAILURE(create_endpoints(client_1, client_1_writer_topic, client_1_reader_topic));
    ASSERT_NO_FATAL_FAILURE(create_endpoints(client_2, client_2_writer_topic, client_2_reader_topic));

    // Each client must end up knowing both endpoints of the other one
    EXPECT_TRUE(client_2_listener.wait_for_endpoints(
                client_1_writer_topic, client_1_reader_topic, std::chrono::seconds(10)))
        << "client_2 did not discover the endpoints of client_1, which is served by the other server";

    EXPECT_TRUE(client_1_listener.wait_for_endpoints(
                client_2_writer_topic, client_2_reader_topic, std::chrono::seconds(10)))
        << "client_1 did not discover the endpoints of client_2, which is served by the other server";

    // Give any incorrect direct traffic time to show up
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // A server only addresses the participants it serves directly
    EXPECT_EQ(0u, messages_to_client_1.load(std::memory_order_seq_cst))
        << "server_2 sent traffic to client_1, which is served by server_1";
    EXPECT_EQ(0u, messages_to_client_2.load(std::memory_order_seq_cst))
        << "server_1 sent traffic to client_2, which is served by server_2";

    client_1->delete_contained_entities();
    client_2->delete_contained_entities();
    factory->delete_participant(client_1);
    factory->delete_participant(client_2);
    factory->delete_participant(server_2);
    factory->delete_participant(server_1);
}

//! RTPS message with a DATA dispose of the entity in its key hash
struct DisposeDatagram
{
    struct RTPSHeader
    {
        std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
        std::array<uint8_t, 2> protocol_version{ {2, 3} };
        std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
        eprosima::fastdds::rtps::GuidPrefix_t sender_prefix{};
    }
    header;

    static_assert(sizeof(RTPSHeader) == RTPSMESSAGE_HEADER_SIZE, "Unexpected size for RTPS header");

    struct DataSubMsg
    {
        struct Header
        {
            uint8_t submessage_id = 0x15;
#if FASTDDS_IS_BIG_ENDIAN_TARGET
            uint8_t flags = 0x02; // Inline QoS
#else
            uint8_t flags = 0x03; // Inline QoS, endianness
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
            uint16_t octets_to_next_header = 0x34;
            uint16_t extra_flags = 0;
            uint16_t octets_to_inline_qos = 0x10;
            eprosima::fastdds::rtps::EntityId_t reader_id{};
            eprosima::fastdds::rtps::EntityId_t writer_id{};
            eprosima::fastdds::rtps::SequenceNumber_t sn{};
        };

        static_assert(sizeof(Header) == RTPSMESSAGE_DATA_MIN_LENGTH, "Unexpected size for DATA header");

        struct InlineQoS
        {
            // PID_KEY_HASH
            struct KeyHash
            {
                uint16_t pid = 0x0070;
                uint16_t length = 0x0010;
                eprosima::fastdds::rtps::GUID_t guid{};
            };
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

            KeyHash key_hash;
            StatusInfo status_info;
            Sentinel sentinel;
        };

        static_assert(sizeof(InlineQoS) == 20 + 8 + 4, "Unexpected size for InlineQoS");

        Header header;
        InlineQoS qos;
    }
    data;

    static_assert(
        sizeof(DataSubMsg) == sizeof(DataSubMsg::Header) + sizeof(DataSubMsg::InlineQoS),
        "Unexpected size for DataSubMsg");
};

/**
 * @test A participant must not be able to dispose another participant.
 *
 * The attacker sends a DATA(p) dispose from its own SPDP writer, which the victim has matched, but
 * keyed with the GUID of a third participant.
 */
TEST(DDSDiscovery, participant_dispose_of_another_participant_is_ignored)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubParticipant<HelloWorldPubSubType> victim(0u, 0u, 0u, 0u);
    WireProtocolConfigQos victim_qos;
    victim_qos.builtin.metatrafficUnicastLocatorList.push_back(victim_locator);
    Locator_t victim_multicast;
    IPLocator::setIPv4(victim_multicast, 239, 255, 0, 1);
    victim_qos.builtin.metatrafficMulticastLocatorList.push_back(victim_multicast);
    ASSERT_TRUE(victim.wire_protocol(victim_qos).init_participant());

    PubSubParticipant<HelloWorldPubSubType> target(0u, 0u, 0u, 0u);
    WireProtocolConfigQos target_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_qos.prefix;
    ASSERT_TRUE(target.wire_protocol(target_qos).init_participant());

    PubSubParticipant<HelloWorldPubSubType> attacker(0u, 0u, 0u, 0u);
    WireProtocolConfigQos attacker_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_qos.prefix;
    ASSERT_TRUE(attacker.wire_protocol(attacker_qos).init_participant());

    ASSERT_TRUE(victim.wait_discovery(std::chrono::seconds(5), 2));

    DisposeDatagram forged_dispose{};
    forged_dispose.header.sender_prefix = attacker_qos.prefix;
    forged_dispose.data.header.reader_id = c_EntityId_SPDPReader;
    forged_dispose.data.header.writer_id = c_EntityId_SPDPWriter;
    forged_dispose.data.header.sn = SequenceNumber_t{ 100 };
    forged_dispose.data.qos.key_hash.guid = GUID_t(target_qos.prefix, c_EntityId_RTPSParticipant);

    CDRMessage_t msg(0);
    uint32_t msg_len = static_cast<uint32_t>(sizeof(forged_dispose));
    msg.init(reinterpret_cast<octet*>(&forged_dispose), msg_len);
    msg.length = msg_len;
    msg.pos = msg_len;
    UDPMessageSender fake_msg_sender;
    fake_msg_sender.send(msg, victim_locator);

    EXPECT_FALSE(victim.wait_discovery(std::chrono::seconds(3), 1, true));
}

/**
 * @test Check that a participant cannot update the data of another participant.
 */
TEST(DDSDiscovery, participant_update_of_another_participant_is_ignored)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    struct ParticipantUpdateDatagram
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
                uint8_t flags = 0x04; // Data
#else
                uint8_t flags = 0x05; // Data, endianness
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
                uint16_t octets_to_next_header = 0x40;
                uint16_t extra_flags = 0;
                uint16_t octets_to_inline_qos = 0x10;
                EntityId_t reader_id{c_EntityId_SPDPReader};
                EntityId_t writer_id{c_EntityId_SPDPWriter};
                SequenceNumber_t sn{};
            };

            static_assert(sizeof(Header) == RTPSMESSAGE_DATA_MIN_LENGTH, "Unexpected size for DATA header");

            struct SerializedData
            {
#if FASTDDS_IS_BIG_ENDIAN_TARGET
                std::array<uint8_t, 4> encapsulation{ {0x00, 0x02, 0x00, 0x00} };
#else
                std::array<uint8_t, 4> encapsulation{ {0x00, 0x03, 0x00, 0x00} };
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET

                // PID_PARTICIPANT_GUID
                struct ParticipantGuid
                {
                    uint16_t pid = 0x0050;
                    uint16_t length = 0x0010;
                    GUID_t guid{};
                };
                // PID_USER_DATA
                struct UserData
                {
                    uint16_t pid = 0x002c;
                    uint16_t length = 0x000c;
                    uint32_t size = 6;
                    std::array<uint8_t, 8> value{ {'h', 'i', 'j', 'a', 'c', 'k', 0x00, 0x00} };
                };
                // PID_SENTINEL
                struct Sentinel
                {
                    uint16_t pid = 0x0001;
                    uint16_t length = 0x0000;
                };

                ParticipantGuid participant_guid;
                UserData user_data;
                Sentinel sentinel;
            };

            static_assert(sizeof(SerializedData) == 4 + 20 + 16 + 4, "Unexpected size for SerializedData");

            Header header;
            SerializedData payload;
        }
        data;

        static_assert(
            sizeof(DataSubMsg) == sizeof(DataSubMsg::Header) + sizeof(DataSubMsg::SerializedData),
            "Unexpected size for DataSubMsg");
    };

    const std::vector<octet> hijack_user_data{'h', 'i', 'j', 'a', 'c', 'k'};

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubParticipant<HelloWorldPubSubType> target(0u, 0u, 0u, 0u);
    WireProtocolConfigQos target_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_qos.prefix;

    PubSubParticipant<HelloWorldPubSubType> attacker(0u, 0u, 0u, 0u);
    WireProtocolConfigQos attacker_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_qos.prefix;

    std::atomic<bool> target_updated{false};
    PubSubParticipant<HelloWorldPubSubType> victim(0u, 0u, 0u, 0u);
    victim.set_on_participant_qos_update_function([&](const ParticipantBuiltinTopicData& info) -> bool
            {
                if (info.guid.guidPrefix == target_qos.prefix && info.user_data == hijack_user_data)
                {
                    target_updated = true;
                }
                return info.guid.guidPrefix == attacker_qos.prefix && info.user_data == hijack_user_data;
            });
    WireProtocolConfigQos victim_qos;
    victim_qos.builtin.metatrafficUnicastLocatorList.push_back(victim_locator);
    Locator_t victim_multicast;
    IPLocator::setIPv4(victim_multicast, 239, 255, 0, 1);
    victim_qos.builtin.metatrafficMulticastLocatorList.push_back(victim_multicast);
    ASSERT_TRUE(victim.wire_protocol(victim_qos).init_participant());

    ASSERT_TRUE(target.wire_protocol(target_qos).init_participant());
    ASSERT_TRUE(attacker.wire_protocol(attacker_qos).init_participant());
    ASSERT_TRUE(victim.wait_discovery(std::chrono::seconds(5), 2));

    UDPMessageSender fake_msg_sender;
    auto send_update = [&](const GuidPrefix_t& participant_prefix, uint32_t sn)
            {
                ParticipantUpdateDatagram forged_update{};
                forged_update.header.sender_prefix = attacker_qos.prefix;
                forged_update.data.header.sn.low = sn;
                forged_update.data.payload.participant_guid.guid =
                        GUID_t(participant_prefix, c_EntityId_RTPSParticipant);

                CDRMessage_t msg(0);
                uint32_t msg_len = static_cast<uint32_t>(sizeof(forged_update));
                msg.init(reinterpret_cast<octet*>(&forged_update), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, victim_locator);
            };

    // Check that the forged DATA(p) is valid with the data of the attacker itself
    send_update(attacker_qos.prefix, 100);
    victim.wait_qos_update();

    send_update(target_qos.prefix, 101);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_FALSE(target_updated.load());
}

//! Append a little endian 16 bit value to a buffer.
static void append_u16(
        std::vector<eprosima::fastdds::rtps::octet>& buffer,
        uint16_t value)
{
    buffer.push_back(static_cast<eprosima::fastdds::rtps::octet>(value & 0xFF));
    buffer.push_back(static_cast<eprosima::fastdds::rtps::octet>(value >> 8));
}

//! Append a little endian 32 bit value to a buffer.
static void append_u32(
        std::vector<eprosima::fastdds::rtps::octet>& buffer,
        uint32_t value)
{
    append_u16(buffer, static_cast<uint16_t>(value & 0xFFFF));
    append_u16(buffer, static_cast<uint16_t>(value >> 16));
}

//! Append a parameter to a parameter list, padding its value to a multiple of 4 bytes.
static void append_parameter(
        std::vector<eprosima::fastdds::rtps::octet>& buffer,
        eprosima::fastdds::dds::ParameterId_t pid,
        const std::vector<eprosima::fastdds::rtps::octet>& value)
{
    size_t padded_size = (value.size() + 3) & ~static_cast<size_t>(3);
    append_u16(buffer, pid);
    append_u16(buffer, static_cast<uint16_t>(padded_size));
    buffer.insert(buffer.end(), value.begin(), value.end());
    buffer.resize(buffer.size() + padded_size - value.size(), 0);
}

//! Serialize a string as CDR, padded to a multiple of 4 bytes.
static std::vector<eprosima::fastdds::rtps::octet> cdr_string(
        const std::string& str)
{
    std::vector<eprosima::fastdds::rtps::octet> value;
    append_u32(value, static_cast<uint32_t>(str.size() + 1));
    value.insert(value.end(), str.begin(), str.end());
    value.push_back(0);
    value.resize((value.size() + 3) & ~static_cast<size_t>(3), 0);
    return value;
}

//! Serialize a GUID.
static std::vector<eprosima::fastdds::rtps::octet> guid_bytes(
        const eprosima::fastdds::rtps::GUID_t& guid)
{
    std::vector<eprosima::fastdds::rtps::octet> value(guid.guidPrefix.value, guid.guidPrefix.value + 12);
    value.insert(value.end(), guid.entityId.value, guid.entityId.value + 4);
    return value;
}

//! Build an RTPS message with a single DATA, with optional inline QoS and serialized payload.
static std::vector<eprosima::fastdds::rtps::octet> build_data_message(
        const eprosima::fastdds::rtps::GuidPrefix_t& sender_prefix,
        const eprosima::fastdds::rtps::EntityId_t& reader_id,
        const eprosima::fastdds::rtps::EntityId_t& writer_id,
        uint32_t sn,
        const std::vector<eprosima::fastdds::rtps::octet>& inline_qos,
        const std::vector<eprosima::fastdds::rtps::octet>& payload)
{
    using namespace eprosima::fastdds::rtps;

    uint8_t flags = 0x01; // Endianness
    flags |= inline_qos.empty() ? 0x00 : 0x02;
    flags |= payload.empty() ? 0x00 : 0x04;

    std::vector<octet> msg{'R', 'T', 'P', 'S', 2, 3, 0x01, 0x0F};
    msg.insert(msg.end(), sender_prefix.value, sender_prefix.value + 12);
    msg.push_back(0x15);
    msg.push_back(flags);
    append_u16(msg, static_cast<uint16_t>(20 + inline_qos.size() + payload.size()));
    append_u16(msg, 0);
    append_u16(msg, 16);
    msg.insert(msg.end(), reader_id.value, reader_id.value + 4);
    msg.insert(msg.end(), writer_id.value, writer_id.value + 4);
    append_u32(msg, 0);
    append_u32(msg, sn);
    msg.insert(msg.end(), inline_qos.begin(), inline_qos.end());
    msg.insert(msg.end(), payload.begin(), payload.end());
    return msg;
}

//! Build the inline QoS a Discovery Server client sends along with its discovery data.
static std::vector<eprosima::fastdds::rtps::octet> client_inline_qos(
        const eprosima::fastdds::rtps::GUID_t& key,
        const eprosima::fastdds::rtps::GUID_t& writer_guid,
        uint32_t sn,
        bool dispose)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    std::vector<octet> sample_identity = guid_bytes(writer_guid);
    append_u32(sample_identity, 0);
    append_u32(sample_identity, sn);

    std::vector<octet> qos;
    append_parameter(qos, PID_KEY_HASH, guid_bytes(key));
    append_parameter(qos, PID_RELATED_SAMPLE_IDENTITY, sample_identity);
    if (dispose)
    {
        // Unregistered + disposed
        append_parameter(qos, PID_STATUS_INFO, {0x00, 0x00, 0x00, 0x03});
    }
    append_u16(qos, PID_SENTINEL);
    append_u16(qos, 0);
    return qos;
}

//! Build an RTPS message with a DATA announcing an endpoint with only its GUID, topic name and type name.
static std::vector<eprosima::fastdds::rtps::octet> build_endpoint_announcement(
        const eprosima::fastdds::rtps::GuidPrefix_t& sender_prefix,
        const eprosima::fastdds::rtps::EntityId_t& reader_id,
        const eprosima::fastdds::rtps::EntityId_t& writer_id,
        const eprosima::fastdds::rtps::GUID_t& endpoint_guid,
        const std::string& topic_name,
        uint32_t sn,
        const std::vector<eprosima::fastdds::rtps::octet>& inline_qos = {})
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    std::vector<octet> payload{0x00, 0x03, 0x00, 0x00};
    append_parameter(payload, PID_ENDPOINT_GUID, guid_bytes(endpoint_guid));
    append_parameter(payload, PID_TOPIC_NAME, cdr_string(topic_name));
    append_parameter(payload, PID_TYPE_NAME, cdr_string("HelloWorld"));
    append_u16(payload, PID_SENTINEL);
    append_u16(payload, 0);

    return build_data_message(sender_prefix, reader_id, writer_id, sn, inline_qos, payload);
}

//! Send the bytes of an RTPS message to a locator.
static void send_message(
        UDPMessageSender& sender,
        const std::vector<eprosima::fastdds::rtps::octet>& bytes,
        const eprosima::fastdds::rtps::Locator_t& destination)
{
    eprosima::fastdds::rtps::CDRMessage_t msg(0);
    uint32_t msg_len = static_cast<uint32_t>(bytes.size());
    msg.init(const_cast<eprosima::fastdds::rtps::octet*>(bytes.data()), msg_len);
    msg.length = msg_len;
    msg.pos = msg_len;
    sender.send(msg, destination);
}

/**
 * @test Check that a participant cannot announce a writer with the prefix of another participant.
 */
TEST(DDSDiscovery, writer_announced_for_another_participant_is_ignored)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    std::ostringstream topic_name;
    topic_name << TEST_TOPIC_NAME << "_" << asio::ip::host_name() << "_" << GET_PID();

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.reliability(BEST_EFFORT_RELIABILITY_QOS)
            .add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .add_to_metatraffic_multicast_locator_list("239.255.0.1", 0)
            .init();
    ASSERT_TRUE(victim.isInitialized());

    PubSubParticipant<HelloWorldPubSubType> target(0u, 0u, 0u, 0u);
    WireProtocolConfigQos target_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_qos.prefix;
    ASSERT_TRUE(target.wire_protocol(target_qos).init_participant());

    PubSubParticipant<HelloWorldPubSubType> attacker(0u, 0u, 0u, 0u);
    WireProtocolConfigQos attacker_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_qos.prefix;
    ASSERT_TRUE(attacker.wire_protocol(attacker_qos).init_participant());

    ASSERT_TRUE(victim.wait_participant_discovery(2, std::chrono::seconds(5)));
    // Wait for the victim to match the SEDP writer of the attacker
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    UDPMessageSender fake_msg_sender;

    // Check that the forged DATA(w) is valid with a writer of the attacker itself
    const EntityId_t writer_entity(0x00000103);
    send_message(fake_msg_sender, build_endpoint_announcement(attacker_qos.prefix, c_EntityId_SEDPPubReader,
            c_EntityId_SEDPPubWriter, GUID_t(attacker_qos.prefix, writer_entity), topic_name.str(), 1), victim_locator);
    victim.wait_discovery(std::chrono::seconds(5), 1);
    ASSERT_EQ(victim.get_matched(), 1u);

    send_message(fake_msg_sender, build_endpoint_announcement(attacker_qos.prefix, c_EntityId_SEDPPubReader,
            c_EntityId_SEDPPubWriter, GUID_t(target_qos.prefix, writer_entity), topic_name.str(), 2), victim_locator);
    victim.wait_discovery(std::chrono::seconds(3), 2);
    EXPECT_EQ(victim.get_matched(), 1u);
}

/**
 * @test Check that a participant cannot announce a reader with the prefix of another participant.
 */
TEST(DDSDiscovery, reader_announced_for_another_participant_is_ignored)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    std::ostringstream topic_name;
    topic_name << TEST_TOPIC_NAME << "_" << asio::ip::host_name() << "_" << GET_PID();

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubWriter<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .add_to_metatraffic_multicast_locator_list("239.255.0.1", 0)
            .init();
    ASSERT_TRUE(victim.isInitialized());

    PubSubParticipant<HelloWorldPubSubType> target(0u, 0u, 0u, 0u);
    WireProtocolConfigQos target_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_qos.prefix;
    ASSERT_TRUE(target.wire_protocol(target_qos).init_participant());

    PubSubParticipant<HelloWorldPubSubType> attacker(0u, 0u, 0u, 0u);
    WireProtocolConfigQos attacker_qos;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_qos.prefix;
    ASSERT_TRUE(attacker.wire_protocol(attacker_qos).init_participant());

    ASSERT_TRUE(attacker.wait_discovery(std::chrono::seconds(5), 2));
    // Wait for the victim to match the SEDP writer of the attacker
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    UDPMessageSender fake_msg_sender;

    // Check that the forged DATA(r) is valid with a reader of the attacker itself
    const EntityId_t reader_entity(0x00000104);
    send_message(fake_msg_sender, build_endpoint_announcement(attacker_qos.prefix, c_EntityId_SEDPSubReader,
            c_EntityId_SEDPSubWriter, GUID_t(attacker_qos.prefix, reader_entity), topic_name.str(), 1), victim_locator);
    victim.wait_discovery(1u, std::chrono::seconds(5));
    ASSERT_EQ(victim.get_matched(), 1u);

    send_message(fake_msg_sender, build_endpoint_announcement(attacker_qos.prefix, c_EntityId_SEDPSubReader,
            c_EntityId_SEDPSubWriter, GUID_t(target_qos.prefix, reader_entity), topic_name.str(), 2), victim_locator);
    victim.wait_discovery(2u, std::chrono::seconds(3));
    EXPECT_EQ(victim.get_matched(), 1u);
}

/**
 * @test Check that a participant cannot dispose a writer of another participant.
 */
TEST(DDSDiscovery, writer_dispose_of_another_participant_is_ignored)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.reliability(BEST_EFFORT_RELIABILITY_QOS)
            .add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .add_to_metatraffic_multicast_locator_list("239.255.0.1", 0)
            .init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(std::chrono::seconds(5), 2);
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_dispose = [&](const GUID_t& writer_guid, uint32_t sn)
            {
                DisposeDatagram forged_dispose{};
                forged_dispose.header.sender_prefix = attacker_prefix;
                forged_dispose.data.header.reader_id = c_EntityId_SEDPPubReader;
                forged_dispose.data.header.writer_id = c_EntityId_SEDPPubWriter;
                forged_dispose.data.header.sn = SequenceNumber_t{ sn };
                forged_dispose.data.qos.key_hash.guid = writer_guid;

                CDRMessage_t msg(0);
                uint32_t msg_len = static_cast<uint32_t>(sizeof(forged_dispose));
                msg.init(reinterpret_cast<octet*>(&forged_dispose), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, victim_locator);
            };

    // Check that the forged dispose is valid with the writer of the attacker itself
    send_dispose(attacker.datawriter_guid(), 2);
    victim.wait_writer_undiscovery(1);

    send_dispose(target.datawriter_guid(), 3);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(victim.get_matched(), 1u);
}

/**
 * @test Check that a participant cannot dispose a reader of another participant.
 */
TEST(DDSDiscovery, reader_dispose_of_another_participant_is_ignored)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubWriter<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .add_to_metatraffic_multicast_locator_list("239.255.0.1", 0)
            .init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubReader<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubReader<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(2u, std::chrono::seconds(5));
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_dispose = [&](const GUID_t& reader_guid, uint32_t sn)
            {
                DisposeDatagram forged_dispose{};
                forged_dispose.header.sender_prefix = attacker_prefix;
                forged_dispose.data.header.reader_id = c_EntityId_SEDPSubReader;
                forged_dispose.data.header.writer_id = c_EntityId_SEDPSubWriter;
                forged_dispose.data.header.sn = SequenceNumber_t{ sn };
                forged_dispose.data.qos.key_hash.guid = reader_guid;

                CDRMessage_t msg(0);
                uint32_t msg_len = static_cast<uint32_t>(sizeof(forged_dispose));
                msg.init(reinterpret_cast<octet*>(&forged_dispose), msg_len);
                msg.length = msg_len;
                msg.pos = msg_len;
                fake_msg_sender.send(msg, victim_locator);
            };

    // Check that the forged dispose is valid with the reader of the attacker itself
    send_dispose(attacker.datareader_guid(), 2);
    victim.wait_reader_undiscovery(1);

    send_dispose(target.datareader_guid(), 3);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(victim.get_matched(), 1u);
}

//! Build the QoS of a Discovery Server listening on a loopback locator.
static eprosima::fastdds::dds::WireProtocolConfigQos loopback_server_qos(
        eprosima::fastdds::rtps::Locator_t& locator,
        uint32_t port)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    WireProtocolConfigQos qos;
    qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    IPLocator::setIPv4(locator, 127, 0, 0, 1);
    locator.port = static_cast<uint16_t>(port);
    qos.builtin.metatrafficUnicastLocatorList.push_back(locator);
    return qos;
}

//! QoS of a client or superclient of a given server.
static eprosima::fastdds::dds::WireProtocolConfigQos client_qos(
        const eprosima::fastdds::rtps::Locator_t& server_locator,
        eprosima::fastdds::rtps::DiscoveryProtocol protocol)
{
    using namespace eprosima::fastdds::dds;

    WireProtocolConfigQos qos;
    qos.builtin.discovery_config.discoveryProtocol = protocol;
    qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_locator);
    return qos;
}

//! PubSubParticipant adds host_name and PID to the topic. Build the same decorated name.
static std::string decorated(
        const std::string& name)
{
    std::ostringstream t;
    t << name << "_" << asio::ip::host_name() << "_" << GET_PID();
    return t.str();
}

/**
 * @test Check that a server ignores a client disposing a writer of another participant.
 */
TEST(DDSDiscovery, server_ignores_writer_dispose_of_another_participant)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(std::chrono::seconds(10), 2);
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_dispose = [&](const GUID_t& writer_guid, uint32_t sn)
            {
                const GUID_t sender_guid(attacker_prefix, c_EntityId_SEDPPubWriter);
                send_message(fake_msg_sender, build_data_message(attacker_prefix, c_EntityId_SEDPPubReader,
                        c_EntityId_SEDPPubWriter, sn, client_inline_qos(writer_guid, sender_guid, sn, true), {}),
                        server_locator);
            };

    // Check that the forged dispose is valid with the writer of the attacker itself
    send_dispose(attacker.datawriter_guid(), 2);
    victim.wait_writer_undiscovery(1);

    send_dispose(target.datawriter_guid(), 3);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(victim.get_matched(), 1u);
}

/**
 * @test Check that a server ignores a client disposing a reader of another participant.
 */
TEST(DDSDiscovery, server_ignores_reader_dispose_of_another_participant)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubWriter<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubReader<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubReader<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(2u, std::chrono::seconds(10));
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_dispose = [&](const GUID_t& reader_guid, uint32_t sn)
            {
                const GUID_t sender_guid(attacker_prefix, c_EntityId_SEDPSubWriter);
                send_message(fake_msg_sender, build_data_message(attacker_prefix, c_EntityId_SEDPSubReader,
                        c_EntityId_SEDPSubWriter, sn, client_inline_qos(reader_guid, sender_guid, sn, true), {}),
                        server_locator);
            };

    // Check that the forged dispose is valid with the reader of the attacker itself
    send_dispose(attacker.datareader_guid(), 2);
    victim.wait_reader_undiscovery(1);

    send_dispose(target.datareader_guid(), 3);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(victim.get_matched(), 1u);
}

/**
 * @test Check that a server ignores a client announcing a writer with the prefix of another participant.
 */
TEST(DDSDiscovery, server_ignores_writer_announced_for_another_participant)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.reliability(BEST_EFFORT_RELIABILITY_QOS)
            .set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(std::chrono::seconds(10), 2);
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_announcement = [&](const GUID_t& writer_guid, uint32_t sn)
            {
                const GUID_t sender_guid(attacker_prefix, c_EntityId_SEDPPubWriter);
                send_message(fake_msg_sender, build_endpoint_announcement(attacker_prefix, c_EntityId_SEDPPubReader,
                        c_EntityId_SEDPPubWriter, writer_guid, decorated(TEST_TOPIC_NAME), sn,
                        client_inline_qos(writer_guid, sender_guid, sn, false)), server_locator);
            };

    // Check that the forged DATA(w) is valid with a writer of the attacker itself
    const EntityId_t writer_entity(0x00000203);
    send_announcement(GUID_t(attacker_prefix, writer_entity), 2);
    victim.wait_discovery(std::chrono::seconds(10), 3);
    ASSERT_EQ(victim.get_matched(), 3u);

    send_announcement(GUID_t(target_prefix, writer_entity), 3);
    victim.wait_discovery(std::chrono::seconds(3), 4);
    EXPECT_EQ(victim.get_matched(), 3u);
}

/**
 * @test Check that a server ignores a client announcing a reader with the prefix of another participant.
 */
TEST(DDSDiscovery, server_ignores_reader_announced_for_another_participant)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubWriter<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubReader<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubReader<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(2u, std::chrono::seconds(10));
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_announcement = [&](const GUID_t& reader_guid, uint32_t sn)
            {
                const GUID_t sender_guid(attacker_prefix, c_EntityId_SEDPSubWriter);
                send_message(fake_msg_sender, build_endpoint_announcement(attacker_prefix, c_EntityId_SEDPSubReader,
                        c_EntityId_SEDPSubWriter, reader_guid, decorated(TEST_TOPIC_NAME), sn,
                        client_inline_qos(reader_guid, sender_guid, sn, false)), server_locator);
            };

    // Check that the forged DATA(r) is valid with a reader of the attacker itself
    const EntityId_t reader_entity(0x00000204);
    send_announcement(GUID_t(attacker_prefix, reader_entity), 2);
    victim.wait_discovery(3u, std::chrono::seconds(10));
    ASSERT_EQ(victim.get_matched(), 3u);

    send_announcement(GUID_t(target_prefix, reader_entity), 3);
    victim.wait_discovery(4u, std::chrono::seconds(3));
    EXPECT_EQ(victim.get_matched(), 3u);
}

/**
 * @test Check that a server ignores a client disposing another participant.
 */
TEST(DDSDiscovery, server_ignores_participant_dispose_of_another_participant)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    victim.wait_discovery(std::chrono::seconds(10), 2);
    ASSERT_EQ(victim.get_matched(), 2u);

    UDPMessageSender fake_msg_sender;
    auto send_dispose = [&](const GuidPrefix_t& participant_prefix, uint32_t sn)
            {
                const GUID_t sender_guid(attacker_prefix, c_EntityId_SPDPWriter);
                const GUID_t participant_guid(participant_prefix, c_EntityId_RTPSParticipant);
                send_message(fake_msg_sender, build_data_message(attacker_prefix, c_EntityId_SPDPReader,
                        c_EntityId_SPDPWriter, sn, client_inline_qos(participant_guid, sender_guid, sn, true), {}),
                        server_locator);
            };

    send_dispose(target_prefix, 2);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(victim.get_matched(), 2u);

    // Check that the forged DATA(Up) is valid with the attacker itself, once the attacker is no longer needed
    send_dispose(attacker_prefix, 3);
    victim.wait_writer_undiscovery(1);
}

/**
 * @test Check that a server ignores a client updating the data of another participant.
 */
TEST(DDSDiscovery, server_ignores_participant_update_of_another_participant)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    const std::vector<octet> hijack_user_data{'h', 'i', 'j', 'a', 'c', 'k'};

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;

    std::atomic<bool> target_updated{false};
    std::mutex known_locators_mutex;
    std::map<GuidPrefix_t, std::pair<RemoteLocatorList, RemoteLocatorList>> known_locators;
    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    server.set_on_discovery_function([&](const ParticipantBuiltinTopicData& info) -> bool
            {
                std::lock_guard<std::mutex> guard(known_locators_mutex);
                known_locators[info.guid.guidPrefix] = {info.metatraffic_locators, info.default_locators};
                return true;
            });
    server.set_on_participant_qos_update_function([&](const ParticipantBuiltinTopicData& info) -> bool
            {
                if (info.guid.guidPrefix == target_prefix && info.user_data == hijack_user_data)
                {
                    target_updated = true;
                }
                return info.guid.guidPrefix == attacker_prefix && info.user_data == hijack_user_data;
            });
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    ASSERT_TRUE(server.wait_discovery(std::chrono::seconds(10), 2));

    UDPMessageSender fake_msg_sender;
    // Build a DATA(p) with only the participant GUID, the user data, the participant type and the locators
    auto send_update = [&](const GuidPrefix_t& participant_prefix, uint32_t sn)
            {
                const GUID_t sender_guid(attacker_prefix, c_EntityId_SPDPWriter);
                const GUID_t participant_guid(participant_prefix, c_EntityId_RTPSParticipant);

                std::vector<octet> user_data;
                append_u32(user_data, static_cast<uint32_t>(hijack_user_data.size()));
                user_data.insert(user_data.end(), hijack_user_data.begin(), hijack_user_data.end());

                std::vector<octet> properties;
                append_u32(properties, 1);
                std::vector<octet> name = cdr_string(parameter_property_participant_type);
                std::vector<octet> value = cdr_string(ParticipantType::CLIENT);
                properties.insert(properties.end(), name.begin(), name.end());
                properties.insert(properties.end(), value.begin(), value.end());

                std::vector<octet> payload{0x00, 0x03, 0x00, 0x00};
                append_parameter(payload, PID_PARTICIPANT_GUID, guid_bytes(participant_guid));
                append_parameter(payload, PID_USER_DATA, user_data);
                append_parameter(payload, PID_PROPERTY_LIST, properties);

                // Keep the locators known by the server, as changing them makes it match the participant again
                auto add_locators = [&payload](ParameterId_t pid, const RemoteLocatorList& locators)
                        {
                            for (const Locator_t& locator : locators.unicast)
                            {
                                std::vector<octet> value;
                                append_u32(value, static_cast<uint32_t>(locator.kind));
                                append_u32(value, locator.port);
                                value.insert(value.end(), locator.address, locator.address + 16);
                                append_parameter(payload, pid, value);
                            }
                        };
                {
                    std::lock_guard<std::mutex> guard(known_locators_mutex);
                    add_locators(PID_METATRAFFIC_UNICAST_LOCATOR, known_locators[participant_prefix].first);
                    add_locators(PID_DEFAULT_UNICAST_LOCATOR, known_locators[participant_prefix].second);
                }

                append_u16(payload, PID_SENTINEL);
                append_u16(payload, 0);

                send_message(fake_msg_sender, build_data_message(attacker_prefix, c_EntityId_SPDPReader,
                        c_EntityId_SPDPWriter, sn, client_inline_qos(participant_guid, sender_guid, sn, false),
                        payload), server_locator);
            };

    // Check that the forged DATA(p) is valid with the data of the attacker itself
    send_update(attacker_prefix, 2);
    server.wait_qos_update();

    send_update(target_prefix, 3);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_FALSE(target_updated.load());
}
