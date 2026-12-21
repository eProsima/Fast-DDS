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

#include <cstdlib>
#include <ctime>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "BlackboxTests.hpp"
#include "PubSubParticipant.hpp"
#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"
#include "UDPMessageSender.hpp"

#include <fastdds/dds/core/policy/ParameterTypes.hpp>
#include <fastdds/dds/core/policy/QosPolicies.hpp>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/domain/DomainParticipantListener.hpp>
#include <fastdds/dds/domain/qos/DomainParticipantQos.hpp>
#include <fastdds/rtps/attributes/PropertyPolicy.h>
#include <fastdds/rtps/builtin/data/ParticipantProxyData.h>
#include <fastdds/rtps/common/Locator.h>
#include <fastdds/rtps/common/Property.h>
#include <fastdds/rtps/participant/ParticipantDiscoveryInfo.h>
#include <fastdds/rtps/transport/test_UDPv4TransportDescriptor.h>
#include <fastrtps/xmlparser/XMLProfileManager.h>
#include <rtps/transport/test_UDPv4Transport.h>
#include <utils/SystemInfo.hpp>
#include "../utils/filter_helpers.hpp"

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
    using namespace eprosima::fastrtps::rtps;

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
    server_1_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::SERVER;
    // Generate random GUID prefix
    srand(static_cast<unsigned>(time(nullptr)));
    GuidPrefix_t server_1_prefix;
    for (auto i = 0; i < 12; i++)
    {
        server_1_prefix.value[i] = eprosima::fastrtps::rtps::octet(rand() % 254);
    }
    server_1_qos.prefix = server_1_prefix;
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
    server_2_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::SERVER;
    // Generate random GUID prefix
    GuidPrefix_t server_2_prefix = server_1_prefix;
    server_2_prefix.value[11]++;
    server_2_qos.prefix = server_2_prefix;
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
    client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::CLIENT;
    // Connect to first server
    RemoteServerAttributes server_1_att;
    server_1_att.guidPrefix = server_1_prefix;
    server_1_att.metatrafficUnicastLocatorList.push_back(Locator_t(locator_server_1));
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);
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
    RemoteServerAttributes server_2_att;
    server_2_att.guidPrefix = server_2_prefix;
    server_2_att.metatrafficUnicastLocatorList.push_back(Locator_t(locator_server_2));
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_2_att);
    // Update client's servers list
    ASSERT_TRUE(client.update_wire_protocol(client_qos));

    /* Check that the servers only know about the client and that the client knows about both servers */
    server_1.wait_discovery(std::chrono::seconds::zero(), 1, true);
    client.wait_discovery(std::chrono::seconds::zero(), 2, true);
    server_2.wait_discovery(std::chrono::seconds::zero(), 1, true);

    /* Add server_2 to server_1 */
    server_1_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_2_att);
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
    using namespace eprosima::fastrtps::rtps;

    // TCP default DS port
    constexpr uint16_t W_UNICAST_PORT_RANDOM_NUMBER_STR = 42100;

    /* Create first server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_1_qos;
    // Generate random GUID prefix
    srand(static_cast<unsigned>(time(nullptr)));
    GuidPrefix_t server_1_prefix;
    for (auto i = 0; i < 12; i++)
    {
        server_1_prefix.value[i] = eprosima::fastrtps::rtps::octet(rand() % 254);
    }
    uint16_t server_1_port = W_UNICAST_PORT_RANDOM_NUMBER_STR;
    Locator_t locator_server_1;
    // Add TCP transport
    auto descriptor_1 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_1->add_listener_port(server_1_port);

    // Init server
    ASSERT_TRUE(server_1.fill_server_qos(server_1_qos, server_1_prefix, locator_server_1, server_1_port,
            LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_1)
                    .init_participant());

    /* Create second server */
    PubSubParticipant<HelloWorldPubSubType> server_2(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_2_qos;
    GuidPrefix_t server_2_prefix = server_1_prefix;
    server_2_prefix.value[11]++;
    Locator_t locator_server_2;
    uint16_t server_2_port = server_1_port + 1;
    // Add TCP transport
    auto descriptor_2 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_2->add_listener_port(server_2_port);

    // Init server
    ASSERT_TRUE(server_2.fill_server_qos(server_2_qos, server_2_prefix, locator_server_2, server_2_port,
            LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_2)
                    .init_participant());


    /* Create a client that connects to the first server from the beginning with higher listening_port*/
    PubSubParticipant<HelloWorldPubSubType> client_1(0u, 0u, 0u, 0u);
    // Set participant as client
    WireProtocolConfigQos client_qos_1;
    client_qos_1.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::CLIENT;
    // Connect to first server
    RemoteServerAttributes server_1_att;
    server_1_att.guidPrefix = server_1_prefix;
    server_1_att.metatrafficUnicastLocatorList.push_back(Locator_t(locator_server_1));
    client_qos_1.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);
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
    client_qos_2.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::CLIENT;
    // Connect to first server
    client_qos_2.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);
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
    RemoteServerAttributes server_2_att;
    server_2_att.guidPrefix = server_2_prefix;
    server_2_att.metatrafficUnicastLocatorList.push_back(Locator_t(locator_server_2));
    client_qos_1.builtin.discovery_config.m_DiscoveryServers.push_back(server_2_att);
    // Update client_1's servers list
    ASSERT_TRUE(client_1.update_wire_protocol(client_qos_1));

    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows client1 and client2
    client_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server2
    client_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    server_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows client1

    /* Add server_2 to server_1 */
    server_1_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_2_att);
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
    using namespace eprosima::fastrtps::rtps;

    // TCP default DS port
    constexpr uint16_t W_UNICAST_PORT_RANDOM_NUMBER_STR = 41100;

    /* Create first server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_1_qos;
    // Generate random GUID prefix
    srand(static_cast<unsigned>(time(nullptr)));
    GuidPrefix_t server_1_prefix;
    for (auto i = 0; i < 12; i++)
    {
        server_1_prefix.value[i] = eprosima::fastrtps::rtps::octet(rand() % 254);
    }
    Locator_t locator_server_1;
    uint16_t server_1_port = W_UNICAST_PORT_RANDOM_NUMBER_STR;
    // Add TCP transport
    auto descriptor_1 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_1->add_listener_port(server_1_port);
    // Init server
    ASSERT_TRUE(server_1.fill_server_qos(server_1_qos, server_1_prefix, locator_server_1, server_1_port,
            LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_1)
                    .init_participant());

    /* Create second server */
    PubSubParticipant<HelloWorldPubSubType> server_2(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_2_qos;
    GuidPrefix_t server_2_prefix = server_1_prefix;
    server_2_prefix.value[11]++;
    Locator_t locator_server_2;
    uint16_t server_2_port = server_1_port + 1;
    // Add TCP transport
    auto descriptor_2 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_2->add_listener_port(server_2_port);

    // Connect to first server
    RemoteServerAttributes server_1_att;
    server_1_att.guidPrefix = server_1_prefix;
    server_1_att.metatrafficUnicastLocatorList.push_back(Locator_t(locator_server_1));
    server_2_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);

    // Init server
    ASSERT_TRUE(server_2.fill_server_qos(server_2_qos, server_2_prefix, locator_server_2, server_2_port,
            LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_2)
                    .init_participant());

    /* Create third server */
    PubSubParticipant<HelloWorldPubSubType> server_3(0u, 0u, 0u, 0u);
    // Set participant as server
    WireProtocolConfigQos server_3_qos;
    GuidPrefix_t server_3_prefix = server_1_prefix;
    server_3_prefix.value[11]--;
    Locator_t locator_server_3;
    uint16_t server_3_port = server_1_port - 1;
    // Add TCP transport
    auto descriptor_3 = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    descriptor_3->add_listener_port(server_3_port);
    // Connect to first server
    server_3_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);

    // Init server
    ASSERT_TRUE(server_3.fill_server_qos(server_3_qos, server_3_prefix, locator_server_3, server_3_port,
            LOCATOR_KIND_TCPv4)
                    .disable_builtin_transport()
                    .add_user_transport_to_pparams(descriptor_3)
                    .init_participant());

    // Check adding servers before initialization
    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server2 and server3
    server_2.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1
    server_3.wait_discovery(std::chrono::seconds::zero(), 1, true); // Knows server1

    /* Add server_3 to server_2 */
    RemoteServerAttributes server_3_att;
    server_3_att.guidPrefix = server_3_prefix;
    server_3_att.metatrafficUnicastLocatorList.push_back(Locator_t(locator_server_3));
    server_2_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_3_att);
    ASSERT_TRUE(server_2.update_wire_protocol(server_2_qos));

    // Check adding servers after initialization
    server_1.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server2 and server3
    server_2.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server3
    server_3.wait_discovery(std::chrono::seconds::zero(), 2, true); // Knows server1 and server2
}

/**
 * This test checks the addition of network interfaces at run-time.
 *
 * After launching the reader with the network interfaces enabled,
 * the writer is launched with the transport simulating that there
 * are no interfaces.
 * No participant discovery occurs, nor is communication established.
 *
 * In a second step, the flag to simulate no interfaces is disabled and
 * DomainParticipant::set_qos() called to add the "new" interfaces.
 * Discovery is succesful and communication is established.
 */
TEST(DDSDiscovery, DDSNetworkInterfaceChangesAtRunTime)
{
    using namespace eprosima::fastdds::rtps;

    PubSubWriter<HelloWorldPubSubType> datawriter(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> datareader(TEST_TOPIC_NAME);

    // datareader is initialized with all the network interfaces
    datareader.durability_kind(eprosima::fastrtps::TRANSIENT_LOCAL_DURABILITY_QOS).history_depth(100).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).init();
    ASSERT_TRUE(datareader.isInitialized());

    // datawriter: launch without interfaces
    test_UDPv4Transport::simulate_no_interfaces = true;
    auto test_transport = std::make_shared<test_UDPv4TransportDescriptor>();
    datawriter.disable_builtin_transport().add_user_transport_to_pparams(test_transport).history_depth(100).init();
    ASSERT_TRUE(datawriter.isInitialized());

    // no discovery
    datawriter.wait_discovery(std::chrono::seconds(3));
    datareader.wait_discovery(std::chrono::seconds(3));
    EXPECT_EQ(datawriter.get_matched(), 0u);
    EXPECT_EQ(datareader.get_matched(), 0u);

    // send data
    auto complete_data = default_helloworld_data_generator();
    size_t samples = complete_data.size();

    datareader.startReception(complete_data);

    datawriter.send(complete_data);
    EXPECT_TRUE(complete_data.empty());

    // no data received
    EXPECT_EQ(datareader.block_for_all(std::chrono::seconds(3)), 0u);

    // enable interfaces
    test_UDPv4Transport::simulate_no_interfaces = false;
    datawriter.participant_set_qos();

    // Wait for discovery
    datawriter.wait_discovery(std::chrono::seconds(3));
    datareader.wait_discovery(std::chrono::seconds(3));
    ASSERT_EQ(datawriter.get_matched(), 1u);
    ASSERT_EQ(datareader.get_matched(), 1u);

    // data received
    EXPECT_EQ(datareader.block_for_all(std::chrono::seconds(3)), samples);

    datareader.destroy();
    datawriter.destroy();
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
    using namespace eprosima::fastrtps::rtps;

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
                ParticipantDiscoveryInfo&& info)
        {
            std::unique_lock<std::mutex> lck(*mtx_);
            if (info.status ==
                    eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::DISCOVERY_STATUS::DISCOVERED_PARTICIPANT)
            {
                static_cast<void>(participant);
                if (nullptr != remote_participant_info)
                {
                    delete remote_participant_info;
                }
                remote_participant_info = new ParticipantProxyData(info.info);
                found_->store(true);
                cv_->notify_one();
            }
        }

        ParticipantProxyData* remote_participant_info;

    private:

        using DomainParticipantListener::on_participant_discovery;

        std::condition_variable* cv_;

        std::mutex* mtx_;

        std::atomic<bool>* found_;
    };

    std::srand(static_cast<unsigned int>(std::time(nullptr)));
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
        if (part_1->guid() == listener.remote_participant_info->m_guid)
        {
            // Check that all three properties are present in the ParticipantProxyData, and that their value
            // is that of the property in part_1 (the original property value)
            for (auto physical_property_name : physical_property_names)
            {
                // Find property in ParticipantProxyData
                auto received_property = std::find_if(
                    listener.remote_participant_info->m_properties.begin(),
                    listener.remote_participant_info->m_properties.end(),
                    [&](const ParameterProperty_t& property)
                    {
                        return property.first() == physical_property_name;
                    });
                ASSERT_NE(received_property, listener.remote_participant_info->m_properties.end());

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
        if (part_1->guid() == listener.remote_participant_info->m_guid)
        {
            // Check that none of the three properties are present in the ParticipantProxyData.
            for (auto physical_property_name : physical_property_names)
            {
                // Look for property in ParticipantProxyData
                auto received_property = std::find_if(
                    listener.remote_participant_info->m_properties.begin(),
                    listener.remote_participant_info->m_properties.end(),
                    [&](const ParameterProperty_t& property)
                    {
                        return property.first() == physical_property_name;
                    });
                ASSERT_EQ(received_property, listener.remote_participant_info->m_properties.end());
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
    using namespace eprosima::fastrtps::rtps;

    struct CustomDomainParticipantListener : public DomainParticipantListener
    {
        using DomainParticipantListener::on_participant_discovery;

        std::mutex mtx;
        std::condition_variable cv;
        GUID_t guid;
        RemoteLocatorList metatraffic;

        void on_participant_discovery(
                DomainParticipant* /*participant*/,
                ParticipantDiscoveryInfo&& info) override
        {
            if (info.status == info.DISCOVERED_PARTICIPANT)
            {
                std::lock_guard<std::mutex> guard(mtx);
                guid = info.info.m_guid;
                metatraffic = info.info.metatraffic_locators;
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
    using namespace eprosima::fastrtps::rtps;

    WireProtocolConfigQos qos;

    qos.builtin.readerHistoryMemoryPolicy = eprosima::fastrtps::rtps::DYNAMIC_REUSABLE_MEMORY_MODE;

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
 * method and checks it returns RETCODE_ERROR
 */
TEST(DDSDiscovery, CheckMissingFileXmlStaticDiscoveryFile)
{
    std::string file = "MissingFile.xml";
    DomainParticipantFactory* factory = DomainParticipantFactory::get_instance();
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the correct data case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_OK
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_OK);
}

/**
 * This test checks the incorrect <staticdiscovery> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect <participant> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect <reader> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <userId> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}
/**
 * This test checks the incorrect reader <entityID> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <topicName> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect data case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <topicKind> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <partitionQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <reliabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <durabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect reader <multicastLocator> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect <writer> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <userId> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <entityID> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <topicName> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <topicDataType> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <topicKind> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <partitionQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <reliabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
}

/**
 * This test checks the incorrect writer <durabilityQos> case of DomainParticipantFactory->check_xml_static_discovery
 * method and checks it returns RETCODE_ERROR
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
    ASSERT_EQ(factory->check_xml_static_discovery(file), ReturnCode_t::RETCODE_ERROR);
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
            fastrtps::rtps::ParticipantFilteringFlags::FILTER_DIFFERENT_HOST |
            fastrtps::rtps::ParticipantFilteringFlags::FILTER_DIFFERENT_PROCESS;
    pqos.wire_protocol().builtin.discovery_config.ignoreParticipantFlags =
            static_cast<fastrtps::rtps::ParticipantFilteringFlags>(ignore_flags);

    fastdds::dds::DomainParticipantListener listener;
    auto listener_to_use = with_listener ? &listener : nullptr;

    fastdds::dds::DomainParticipant* participant = factory->create_participant(0, pqos, listener_to_use);
    ASSERT_NE(participant, nullptr);

    fastdds::dds::TypeSupport type(new HelloWorldPubSubType());
    EXPECT_EQ(type.register_type(participant), ReturnCode_t::RETCODE_OK);

    auto topic = participant->create_topic(TEST_TOPIC_NAME, type->getName(), fastdds::dds::TOPIC_QOS_DEFAULT);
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
                    ReturnCode_t ret_code = wait_set.wait(triggered_conditions, fastrtps::c_TimeInfinite);
                    if (ReturnCode_t::RETCODE_OK != ret_code)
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
                eprosima::fastrtps::rtps::ParticipantDiscoveryInfo&& info) override
        {
            if (info.status == eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::DISCOVERED_PARTICIPANT)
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
            else if (info.status == eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::REMOVED_PARTICIPANT ||
                    info.status == eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::DROPPED_PARTICIPANT)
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
    auto settings = fastrtps::xmlparser::XMLProfileManager::library_settings();
    auto prev_intraprocess_delivery = settings.intraprocess_delivery;
    settings.intraprocess_delivery = fastrtps::INTRAPROCESS_OFF;
    fastrtps::xmlparser::XMLProfileManager::library_settings(settings);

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
        test_UDPv4Transport::test_UDPv4Transport_ShutdownAllNetwork = true;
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
    fastrtps::xmlparser::XMLProfileManager::library_settings(settings);
}

// This test checks that a Discover Server does not send duplicated PDP messages of itself when new clients
// are discovered
TEST(Discovery, discovery_server_pdp_messages_sent)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

    // One discovery server will be created, with multiple direct clients connected to it.
    // Initial announcements will be disabled and lease announcements will be configured to control discovery sequence.
    // The main participant will use the test transport to count the number of Data(p) sent.

    // Look for the PID_PARTICIPANT_LEASE_DURATION in the message as it is only present in Data(p) messages
    auto builtin_msg_is_data_p = [](fastrtps::rtps::CDRMessage_t& msg, std::atomic<size_t>& num_data_p)
            {
                uint32_t qos_size = 0;
                uint32_t original_pos = msg.pos;
                bool is_sentinel = false;
                bool inline_qos_msg = false;

                while (!is_sentinel)
                {
                    msg.pos = original_pos + qos_size;

                    uint16_t pid = fastdds::helpers::cdr_parse_u16(
                        (char*)&msg.buffer[msg.pos]);
                    msg.pos += 2;
                    uint16_t plength = fastdds::helpers::cdr_parse_u16(
                        (char*)&msg.buffer[msg.pos]);
                    msg.pos += 2;
                    bool valid = true;

                    // If inline_qos submessage is found we will have an additional Sentinel
                    if (pid == eprosima::fastdds::dds::PID_RELATED_SAMPLE_IDENTITY)
                    {
                        inline_qos_msg = true;
                    }
                    else if (pid == eprosima::fastdds::dds::PID_SENTINEL)
                    {
                        // PID_SENTINEL is always considered of length 0
                        plength = 0;
                        if (!inline_qos_msg)
                        {
                            // If the PID is not inline qos, then we need to set the sentinel
                            // to true, as it is the last PID
                            is_sentinel = true;
                        }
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
                        if (pid == eprosima::fastdds::dds::PID_PARTICIPANT_LEASE_DURATION)
                        {
                            std::cout << "Data(p) sent by the server" << std::endl;
                            inline_qos_msg = false;
                            num_data_p.fetch_add(1u, std::memory_order_seq_cst);
                            break;
                        }
                    }
                }

                // Do not drop the packet in any case
                return false;
            };

    // Declare a test transport that will count the number of Data(p) messages sent
    std::atomic<size_t> num_data_p_sends{ 0 };
    auto test_transport = std::make_shared<fastdds::rtps::test_UDPv4TransportDescriptor>();
    test_transport->drop_builtin_data_messages_filter_ = [&](fastrtps::rtps::CDRMessage_t& msg)
            {
                return builtin_msg_is_data_p(msg, num_data_p_sends);
            };

    // Create the main participant
    auto server = std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(0, 0, 0, 0);

    Locator_t locator_server;  // UDPv4 locator by default
    IPLocator::setIPv4(locator_server, 127, 0, 0, 1);
    IPLocator::setPhysicalPort(locator_server, global_port);

    WireProtocolConfigQos server_wp_qos;
    server_wp_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> server_wp_qos.prefix;
    server_wp_qos.builtin.metatrafficUnicastLocatorList.push_back(locator_server);

    server_wp_qos.builtin.discovery_config.leaseDuration = fastrtps::c_TimeInfinite;
    server_wp_qos.builtin.discovery_config.leaseDuration_announcementperiod = fastrtps::c_TimeInfinite;
    server_wp_qos.builtin.discovery_config.initial_announcements.count = 0;

    // The main participant will use the test transport and a specific announcements configuration
    server->disable_builtin_transport().add_user_transport_to_pparams(test_transport)
            .wire_protocol(server_wp_qos);

    // Start the main participant
    ASSERT_TRUE(server->init_participant());

    // Create a client that connects to the first server
    PubSubParticipant<HelloWorldPubSubType> client_1(0u, 0u, 0u, 0u);
    PubSubParticipant<HelloWorldPubSubType> client_2(0u, 0u, 0u, 0u);
    PubSubParticipant<HelloWorldPubSubType> client_3(0u, 0u, 0u, 0u);
    // Set participant as client
    WireProtocolConfigQos client_qos;
    client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    RemoteServerAttributes remote_server_att;
    remote_server_att.ReadguidPrefix("44.53.00.5f.45.50.52.4f.53.49.4d.41");
    remote_server_att.metatrafficUnicastLocatorList.push_back(locator_server);
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(remote_server_att);
    client_qos.builtin.discovery_config.leaseDuration = fastrtps::c_TimeInfinite;
    client_qos.builtin.discovery_config.leaseDuration_announcementperiod = fastrtps::c_TimeInfinite;
    client_qos.builtin.discovery_config.initial_announcements.count = 1;
    // Init client 1
    ASSERT_TRUE(client_1.wire_protocol(client_qos)
                    .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
                    .init_participant());

    // Wait for the initial announcements to be sent
    server->wait_discovery(std::chrono::seconds(5), 1, true);
    // Let some time for the server to run the internal routine and check if it sent Data(p)
    std::this_thread::sleep_for(std::chrono::seconds(3));
    EXPECT_EQ(num_data_p_sends.load(std::memory_order::memory_order_seq_cst), 1u);

    // Init client 2
    ASSERT_TRUE(client_2.wire_protocol(client_qos)
                    .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
                    .init_participant());


    // Wait for the initial announcements to be sent
    server->wait_discovery(std::chrono::seconds(5), 2, true);
    // Let some time for the server to run the internal routine and check if it sent Data(p)
    std::this_thread::sleep_for(std::chrono::seconds(3));
    EXPECT_EQ(num_data_p_sends.load(std::memory_order::memory_order_seq_cst), 2u);

    // Init client 3
    ASSERT_TRUE(client_3.wire_protocol(client_qos)
                    .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
                    .init_participant());


    // Wait for the initial announcements to be sent
    server->wait_discovery(std::chrono::seconds(5), 3, true);
    // Let some time for the server to run the internal routine and check if it sent Data(p)
    std::this_thread::sleep_for(std::chrono::seconds(3));
    EXPECT_EQ(num_data_p_sends.load(std::memory_order::memory_order_seq_cst), 3u);
}

TEST(Discovery, discovery_server_edp_messages_sent)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

    // Two discovery servers will be created, each with a direct client connected to them.
    // Initial announcements will be disabled and lease announcements will be configured to control discovery sequence.
    // The main participant will use the test transport to count the number of Data(r/w) sent.

    // Look for the PID_ENDPOINT_GUID in the message as it is only present in Data(r/w) messages
    auto builtin_msg_is_data_r_w = [](fastrtps::rtps::CDRMessage_t& msg, std::atomic<size_t>& num_data_r_w)
            {
                uint32_t qos_size = 0;
                uint32_t original_pos = msg.pos;
                bool is_sentinel = false;
                bool inline_qos_msg = false;

                while (!is_sentinel)
                {
                    msg.pos = original_pos + qos_size;

                    uint16_t pid = fastdds::helpers::cdr_parse_u16(
                        (char*)&msg.buffer[msg.pos]);
                    msg.pos += 2;
                    uint16_t plength = fastdds::helpers::cdr_parse_u16(
                        (char*)&msg.buffer[msg.pos]);
                    msg.pos += 2;
                    bool valid = true;

                    if (pid == eprosima::fastdds::dds::PID_RELATED_SAMPLE_IDENTITY)
                    {
                        inline_qos_msg = true;
                    }
                    else if (pid == eprosima::fastdds::dds::PID_SENTINEL)
                    {
                        // PID_SENTINEL is always considered of length 0
                        plength = 0;
                        if (!inline_qos_msg)
                        {
                            // If the PID is not inline qos, then we need to set the sentinel
                            // to true, as it is the last PID
                            is_sentinel = true;
                        }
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
                        if (pid == eprosima::fastdds::dds::PID_ENDPOINT_GUID)
                        {
                            std::cout << "Data (r/w) sent by the server" << std::endl;
                            num_data_r_w.fetch_add(1u, std::memory_order_seq_cst);
                            break;
                        }
                        else if (pid == eprosima::fastdds::dds::PID_VENDORID)
                        {
                            // Vendor ID is present in both Data(p) and Data(r/w) messages
                            inline_qos_msg = false;
                        }
                    }
                }

                // Do not drop the packet in any case
                return false;
            };

    // Declare a test transport that will count the number of Data(r/w) messages sent
    std::atomic<size_t> num_data_r_w_sends_s1{ 0 };
    std::atomic<size_t> num_data_r_w_sends_s2{ 0 };
    auto test_transport_s1 = std::make_shared<fastdds::rtps::test_UDPv4TransportDescriptor>();
    test_transport_s1->drop_builtin_data_messages_filter_ = [&](fastrtps::rtps::CDRMessage_t& msg)
            {
                return builtin_msg_is_data_r_w(msg, num_data_r_w_sends_s1);
            };

    auto test_transport_s2 = std::make_shared<fastdds::rtps::test_UDPv4TransportDescriptor>();
    test_transport_s2->drop_builtin_data_messages_filter_ = [&](fastrtps::rtps::CDRMessage_t& msg)
            {
                return builtin_msg_is_data_r_w(msg, num_data_r_w_sends_s2);
            };

    // Create server 1
    auto server_1 = std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(0, 0, 0, 0);

    Locator_t locator_server_1;  // UDPv4 locator by default
    IPLocator::setIPv4(locator_server_1, 127, 0, 0, 1);
    IPLocator::setPhysicalPort(locator_server_1, global_port);

    WireProtocolConfigQos server_wp_qos_1;
    server_wp_qos_1.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    std::istringstream("44.53.01.5f.45.50.52.4f.53.49.4d.41") >> server_wp_qos_1.prefix;
    server_wp_qos_1.builtin.metatrafficUnicastLocatorList.push_back(locator_server_1);

    server_wp_qos_1.builtin.discovery_config.leaseDuration = fastrtps::c_TimeInfinite;
    server_wp_qos_1.builtin.discovery_config.leaseDuration_announcementperiod = fastrtps::c_TimeInfinite;
    server_wp_qos_1.builtin.discovery_config.initial_announcements.count = 0;

    // The main participant will use the test transport and a specific announcements configuration
    server_1->disable_builtin_transport().add_user_transport_to_pparams(test_transport_s1)
            .wire_protocol(server_wp_qos_1);

    // Start the main participant
    ASSERT_TRUE(server_1->init_participant());

    // Create server 2
    auto server_2 = std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(0, 0, 0, 0);

    Locator_t locator_server_2 = locator_server_1;  // UDPv4 locator by default
    IPLocator::setPhysicalPort(locator_server_2, global_port + 1);

    WireProtocolConfigQos server_wp_qos_2 = server_wp_qos_1;
    std::istringstream("44.53.02.5f.45.50.52.4f.53.49.4d.41") >> server_wp_qos_2.prefix;
    server_wp_qos_2.builtin.metatrafficUnicastLocatorList.clear();
    server_wp_qos_2.builtin.metatrafficUnicastLocatorList.push_back(locator_server_2);
    // Configure 1 initial announcement as this Server will connect to the first one
    server_wp_qos_2.builtin.discovery_config.initial_announcements.count = 1;
    RemoteServerAttributes remote_server_att_1;
    remote_server_att_1.ReadguidPrefix("44.53.01.5f.45.50.52.4f.53.49.4d.41");
    remote_server_att_1.metatrafficUnicastLocatorList.push_back(locator_server_1);
    server_wp_qos_2.builtin.discovery_config.m_DiscoveryServers.push_back(remote_server_att_1);

    // The main participant will use the test transport and a specific announcements configuration
    server_2->disable_builtin_transport().add_user_transport_to_pparams(test_transport_s2)
            .wire_protocol(server_wp_qos_2);

    // Start the main participant
    ASSERT_TRUE(server_2->init_participant());

    // Both servers match
    server_1->wait_discovery(std::chrono::seconds(5), 1, true);
    server_2->wait_discovery(std::chrono::seconds(5), 1, true);
    // Let some time for the server to run the internal routine and match virtual endpoints
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // Create a client that connects to their corresponding server
    PubSubWriter<HelloWorldPubSubType> client_1(TEST_TOPIC_NAME);
    PubSubReader<HelloWorldPubSubType> client_2(TEST_TOPIC_NAME);
    // Set participant as client
    WireProtocolConfigQos client_qos;
    client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(remote_server_att_1);
    client_qos.builtin.discovery_config.leaseDuration = fastrtps::c_TimeInfinite;
    client_qos.builtin.discovery_config.leaseDuration_announcementperiod = { 15, 0 };
    client_qos.builtin.discovery_config.initial_announcements.count = 0;

    // Init client 1
    client_1.set_wire_protocol_qos(client_qos)
            .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
            .init();

    // Init client 2
    client_qos.builtin.discovery_config.m_DiscoveryServers.clear();
    RemoteServerAttributes remote_server_att_2;
    remote_server_att_2.ReadguidPrefix("44.53.02.5f.45.50.52.4f.53.49.4d.41");
    remote_server_att_2.metatrafficUnicastLocatorList.push_back(locator_server_2);
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(remote_server_att_2);
    client_2.set_wire_protocol_qos(client_qos)
            .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
            .init();

    ASSERT_TRUE(client_1.isInitialized());
    ASSERT_TRUE(client_2.isInitialized());

    // Wait the lease announcement period to discover endpoints
    server_1->wait_discovery(std::chrono::seconds(5), 2, true);
    server_2->wait_discovery(std::chrono::seconds(5), 2, true);

    // Ensure that no additional Data(r/w) messages are sent by DS routine
    std::this_thread::sleep_for(std::chrono::seconds(15));

    EXPECT_EQ(num_data_r_w_sends_s1.load(std::memory_order::memory_order_seq_cst), 2u);
    EXPECT_EQ(num_data_r_w_sends_s2.load(std::memory_order::memory_order_seq_cst), 2u);
}

// This is a regression test for Redmine #23088, which corrects the following data race in the discovery server:
// a) When a participant is being removed (either because it is being deleted or because its lease duration has expired),
//    it is not deleted from participants_ map until the server has received all ACKs from clients of the Data(Up).
// b) If the same participant is re-discovered (Data(p) received) while the server is waiting for the Data(Up) ACKs,
//    it will not be updated in the participants_ map as ALIVE.
// c) If the Data(Up) ACKs and the Data(r/w) of the rediscovered participant are received at the same time,
//    the server will delete the participant and try to process the Data(r/w) messages in the same routine.
//    The server will try to register a reader/writer from a deleted participant, which will result in the error:
//    "Matching unexisting participant from reader/writer".
// This test checks that this does not happen after fixing point b) and updating the participant to ALIVE.
TEST(Discovery, discovery_server_rediscover_participant_being_removed)
{
    using namespace eprosima;
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

    // One discovery server will be created, with two direct clients connected to it.
    // Client 1 will be removed and then relaunched, while the Client 2 will be kept alive.
    // Client 2 ACKs will be blocked to simulate a slow discovery process.

    std::atomic<bool> filter_activated { false };
    auto block_data_up_acks = [&filter_activated](fastrtps::rtps::CDRMessage_t& msg)
            {
                // Filter Data(Up) ACKs messages
                if (filter_activated.load(std::memory_order::memory_order_seq_cst))
                {
                    // Go back to submsgkind
                    auto submsgkind_pos = msg.pos - 4;
                    auto acknack_submsg = eprosima::fastdds::helpers::cdr_parse_acknack_submsg(
                        (char*)&msg.buffer[submsgkind_pos],
                        msg.length - submsgkind_pos);

                    assert(acknack_submsg.submsgHeader().submessageId() == ACKNACK);

                    if (eprosima::fastrtps::rtps::c_EntityId_SPDPWriter ==
                            *reinterpret_cast<EntityId_t*>(&acknack_submsg.writerId()) ||
                            eprosima::fastrtps::rtps::c_EntityId_SEDPPubWriter ==
                            *reinterpret_cast<EntityId_t*>(&acknack_submsg.writerId()))
                    {
                        std::cout << "Blocking Data(Up) ACKs" << std::endl;
                        return true;
                    }
                }
                return false;
            };

    // Declare a test transport that will count the number of Data(p) messages sent
    auto default_udp_transport = std::make_shared<UDPv4TransportDescriptor>();
    auto test_transport = std::make_shared<fastdds::rtps::test_UDPv4TransportDescriptor>();
    test_transport->drop_ack_nack_messages_filter_ = [&](fastrtps::rtps::CDRMessage_t& msg)
            {
                return block_data_up_acks(msg);
            };

    // Create the main participant
    auto server = std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(0, 0, 0, 0);

    Locator_t locator_server;  // UDPv4 locator by default
    IPLocator::setIPv4(locator_server, 127, 0, 0, 1);
    IPLocator::setPhysicalPort(locator_server, global_port);

    WireProtocolConfigQos server_wp_qos;
    server_wp_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> server_wp_qos.prefix;
    server_wp_qos.builtin.metatrafficUnicastLocatorList.push_back(locator_server);
    // Raise the routine period to control the discovery process
    server_wp_qos.builtin.discovery_config.discoveryServer_client_syncperiod = { 5, 0 };
    server_wp_qos.builtin.discovery_config.leaseDuration = { 60, 0 };
    server_wp_qos.builtin.discovery_config.leaseDuration_announcementperiod = { 59, 0 };
    server_wp_qos.builtin.discovery_config.initial_announcements.count = 1;

    // The main participant will use the test transport and a specific announcements configuration
    server->disable_builtin_transport()
            .add_user_transport_to_pparams(default_udp_transport)
            .wire_protocol(server_wp_qos);

    // Start the main participant
    ASSERT_TRUE(server->init_participant());

    // Create clients
    std::shared_ptr<PubSubParticipant<HelloWorldPubSubType>> client_1 =
            std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(1u, 0u, 0u, 1u);
    std::shared_ptr<PubSubParticipant<HelloWorldPubSubType>> client_2 =
            std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(0u, 1u, 1u, 0u);
    // Set participant as client
    WireProtocolConfigQos client_qos;
    client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::CLIENT;
    RemoteServerAttributes remote_server_att;
    remote_server_att.ReadguidPrefix("44.53.00.5f.45.50.52.4f.53.49.4d.41");
    remote_server_att.metatrafficUnicastLocatorList.push_back(locator_server);
    client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(remote_server_att);
    client_qos.builtin.discovery_config.leaseDuration = { 60, 0 };
    client_qos.builtin.discovery_config.leaseDuration_announcementperiod = { 59, 0 };
    client_qos.builtin.discovery_config.initial_announcements.count = 1;
    std::istringstream("64.61.74.61.5f.72.61.63.65.5f.64.73") >> client_qos.prefix;

    // Init client 1
    client_1->wire_protocol(client_qos)
            .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
            .pub_topic_name(TEST_TOPIC_NAME);
    ASSERT_TRUE(client_1->init_participant());
    ASSERT_TRUE(client_1->init_publisher(0u));

    // Init client 2
    WireProtocolConfigQos client2_qos = client_qos;
    std::istringstream("73.61.74.61.5f.72.61.63.65.5f.64.73") >> client2_qos.prefix;
    client_2->wire_protocol(client2_qos)
            .disable_builtin_transport()
            .add_user_transport_to_pparams(test_transport)
            .sub_topic_name(TEST_TOPIC_NAME);
    ASSERT_TRUE(client_2->init_participant());
    ASSERT_TRUE(client_2->init_subscriber(0u));

    // Wait at least the servers routine period to discover endpoints
    ASSERT_TRUE(server->wait_discovery(std::chrono::seconds(6), 2, true));
    client_2->sub_wait_discovery(1);
    client_1->pub_wait_discovery(1);

    // Server discovered both clients, activate filter to block Data(Up) ACKs
    std::this_thread::sleep_for(std::chrono::seconds(1));
    std::cout << "Blocking Data(Up) ACKs activated" << std::endl;
    filter_activated.store(true, std::memory_order::memory_order_seq_cst);

    // Remove client 1
    client_1.reset();
    ASSERT_TRUE(client_1 == nullptr);
    // Ensure client 2 has unmatched the client 1
    client_2->sub_wait_discovery(0);
    std::this_thread::sleep_for(std::chrono::seconds(3));

    // Relaunch client 1 and deactivate the filter
    client_1 = std::make_shared<PubSubParticipant<HelloWorldPubSubType>>(1u, 0u, 0u, 1u);
    client_1->wire_protocol(client_qos)
            .setup_transports(eprosima::fastdds::rtps::BuiltinTransports::UDPv4)
            .pub_topic_name(TEST_TOPIC_NAME);
    // Init only the participant, publisher will be initialized later
    ASSERT_TRUE(client_1->init_participant());
    std::cout << "Blocking Data(Up) ACKs deactivated" << std::endl;
    filter_activated.store(false, std::memory_order::memory_order_seq_cst);

    // Give time to receive Data(Up) ACK, process the Data(p) and update the participant,
    // but do it before a whole period of the server's routine.
    // In this way new Data(w) and Data(Up) ACK are processed in the same routine
    std::this_thread::sleep_for(std::chrono::seconds(1));
    ASSERT_TRUE(client_1->init_publisher(0u));

    // Client 2 should discover client 1 again and log error "Writer has no associated participant." should not appear
    client_2->sub_wait_discovery(1);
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
    using namespace eprosima::fastrtps::rtps;

    /* Victim listener: keeps track of participant discovery */
    class DiscoveryListener : public DomainParticipantListener
    {
    public:

        void on_participant_discovery(
                DomainParticipant*,
                ParticipantDiscoveryInfo&& info) override
        {
            if (ParticipantDiscoveryInfo::DISCOVERED_PARTICIPANT == info.status)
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
    using namespace eprosima::fastrtps::rtps;

    /* Server */
    PubSubParticipant<HelloWorldPubSubType> server_1(0u, 0u, 0u, 0u);
    WireProtocolConfigQos server_1_qos;
    GuidPrefix_t server_1_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> server_1_prefix;
    Locator_t locator_server_1;
    ASSERT_TRUE(server_1.fill_server_qos(server_1_qos, server_1_prefix, locator_server_1, global_port,
            LOCATOR_KIND_UDPv4)
                    .init_participant());

    RemoteServerAttributes server_1_att;
    server_1_att.guidPrefix = server_1_prefix;
    server_1_att.metatrafficUnicastLocatorList.push_back(locator_server_1);

    /* Client announcing a malformed DS_VERSION */
    PubSubParticipant<HelloWorldPubSubType> bad_client(0u, 0u, 0u, 0u);
    WireProtocolConfigQos bad_client_qos;
    bad_client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::CLIENT;
    bad_client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);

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
    good_client_qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::CLIENT;
    good_client_qos.builtin.discovery_config.m_DiscoveryServers.push_back(server_1_att);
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

//! RTPS message with a DATA dispose of the entity in its key hash
struct DisposeDatagram
{
    struct RTPSHeader
    {
        std::array<char, 4> rtps_id{ {'R', 'T', 'P', 'S'} };
        std::array<uint8_t, 2> protocol_version{ {2, 3} };
        std::array<uint8_t, 2> vendor_id{ {0x01, 0x0F} };
        eprosima::fastrtps::rtps::GuidPrefix_t sender_prefix{};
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
            eprosima::fastrtps::rtps::EntityId_t reader_id{};
            eprosima::fastrtps::rtps::EntityId_t writer_id{};
            eprosima::fastrtps::rtps::SequenceNumber_t sn{};
        };

        static_assert(sizeof(Header) == RTPSMESSAGE_DATA_MIN_LENGTH, "Unexpected size for DATA header");

        struct InlineQoS
        {
            // PID_KEY_HASH
            struct KeyHash
            {
                uint16_t pid = 0x0070;
                uint16_t length = 0x0010;
                eprosima::fastrtps::rtps::GUID_t guid{};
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
    using namespace eprosima::fastrtps::rtps;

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
    using namespace eprosima::fastrtps::rtps;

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
    victim.set_on_participant_qos_update_function([&](const ParticipantDiscoveryInfo& info) -> bool
            {
                if (info.info.m_guid.guidPrefix == target_qos.prefix && info.info.m_userData == hijack_user_data)
                {
                    target_updated = true;
                }
                return info.info.m_guid.guidPrefix == attacker_qos.prefix && info.info.m_userData == hijack_user_data;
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
        std::vector<eprosima::fastrtps::rtps::octet>& buffer,
        uint16_t value)
{
    buffer.push_back(static_cast<eprosima::fastrtps::rtps::octet>(value & 0xFF));
    buffer.push_back(static_cast<eprosima::fastrtps::rtps::octet>(value >> 8));
}

//! Append a little endian 32 bit value to a buffer.
static void append_u32(
        std::vector<eprosima::fastrtps::rtps::octet>& buffer,
        uint32_t value)
{
    append_u16(buffer, static_cast<uint16_t>(value & 0xFFFF));
    append_u16(buffer, static_cast<uint16_t>(value >> 16));
}

//! Append a parameter to a parameter list, padding its value to a multiple of 4 bytes.
static void append_parameter(
        std::vector<eprosima::fastrtps::rtps::octet>& buffer,
        eprosima::fastdds::dds::ParameterId_t pid,
        const std::vector<eprosima::fastrtps::rtps::octet>& value)
{
    size_t padded_size = (value.size() + 3) & ~static_cast<size_t>(3);
    append_u16(buffer, pid);
    append_u16(buffer, static_cast<uint16_t>(padded_size));
    buffer.insert(buffer.end(), value.begin(), value.end());
    buffer.resize(buffer.size() + padded_size - value.size(), 0);
}

//! Serialize a string as CDR, padded to a multiple of 4 bytes.
static std::vector<eprosima::fastrtps::rtps::octet> cdr_string(
        const std::string& str)
{
    std::vector<eprosima::fastrtps::rtps::octet> value;
    append_u32(value, static_cast<uint32_t>(str.size() + 1));
    value.insert(value.end(), str.begin(), str.end());
    value.push_back(0);
    value.resize((value.size() + 3) & ~static_cast<size_t>(3), 0);
    return value;
}

//! Serialize a GUID.
static std::vector<eprosima::fastrtps::rtps::octet> guid_bytes(
        const eprosima::fastrtps::rtps::GUID_t& guid)
{
    std::vector<eprosima::fastrtps::rtps::octet> value(guid.guidPrefix.value, guid.guidPrefix.value + 12);
    value.insert(value.end(), guid.entityId.value, guid.entityId.value + 4);
    return value;
}

//! Build an RTPS message with a single DATA, with optional inline QoS and serialized payload.
static std::vector<eprosima::fastrtps::rtps::octet> build_data_message(
        const eprosima::fastrtps::rtps::GuidPrefix_t& sender_prefix,
        const eprosima::fastrtps::rtps::EntityId_t& reader_id,
        const eprosima::fastrtps::rtps::EntityId_t& writer_id,
        uint32_t sn,
        const std::vector<eprosima::fastrtps::rtps::octet>& inline_qos,
        const std::vector<eprosima::fastrtps::rtps::octet>& payload)
{
    using namespace eprosima::fastrtps::rtps;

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
static std::vector<eprosima::fastrtps::rtps::octet> client_inline_qos(
        const eprosima::fastrtps::rtps::GUID_t& key,
        const eprosima::fastrtps::rtps::GUID_t& writer_guid,
        uint32_t sn,
        bool dispose)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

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
static std::vector<eprosima::fastrtps::rtps::octet> build_endpoint_announcement(
        const eprosima::fastrtps::rtps::GuidPrefix_t& sender_prefix,
        const eprosima::fastrtps::rtps::EntityId_t& reader_id,
        const eprosima::fastrtps::rtps::EntityId_t& writer_id,
        const eprosima::fastrtps::rtps::GUID_t& endpoint_guid,
        const std::string& topic_name,
        uint32_t sn,
        const std::vector<eprosima::fastrtps::rtps::octet>& inline_qos = {})
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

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
        const std::vector<eprosima::fastrtps::rtps::octet>& bytes,
        const eprosima::fastrtps::rtps::Locator_t& destination)
{
    eprosima::fastrtps::rtps::CDRMessage_t msg(0);
    uint32_t msg_len = static_cast<uint32_t>(bytes.size());
    msg.init(const_cast<eprosima::fastrtps::rtps::octet*>(bytes.data()), msg_len);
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
    using namespace eprosima::fastrtps::rtps;

    std::ostringstream topic_name;
    topic_name << TEST_TOPIC_NAME << "_" << asio::ip::host_name() << "_" << GET_PID();

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS)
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
    using namespace eprosima::fastrtps::rtps;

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
    using namespace eprosima::fastrtps::rtps;

    Locator_t victim_locator;
    IPLocator::setIPv4(victim_locator, 127, 0, 0, 1);
    victim_locator.port = global_port;

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS)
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
    using namespace eprosima::fastrtps::rtps;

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

//! GUID prefix of the Discovery Server used in the tests.
static eprosima::fastrtps::rtps::GuidPrefix_t server_prefix()
{
    eprosima::fastrtps::rtps::GuidPrefix_t prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.40") >> prefix;
    return prefix;
}

//! Build the QoS of a Discovery Server listening on a loopback locator.
static eprosima::fastdds::dds::WireProtocolConfigQos loopback_server_qos(
        eprosima::fastrtps::rtps::Locator_t& locator,
        uint32_t port)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

    WireProtocolConfigQos qos;
    qos.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol_t::SERVER;
    qos.prefix = server_prefix();
    IPLocator::setIPv4(locator, 127, 0, 0, 1);
    locator.port = static_cast<uint16_t>(port);
    qos.builtin.metatrafficUnicastLocatorList.push_back(locator);
    return qos;
}

//! QoS of a client or superclient of a given server.
static eprosima::fastdds::dds::WireProtocolConfigQos client_qos(
        const eprosima::fastrtps::rtps::Locator_t& server_locator,
        eprosima::fastrtps::rtps::DiscoveryProtocol_t protocol)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastrtps::rtps;

    RemoteServerAttributes server;
    server.guidPrefix = server_prefix();
    server.metatrafficUnicastLocatorList.push_back(server_locator);

    WireProtocolConfigQos qos;
    qos.builtin.discovery_config.discoveryProtocol = protocol;
    qos.builtin.discovery_config.m_DiscoveryServers.push_back(server);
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
    using namespace eprosima::fastrtps::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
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
    using namespace eprosima::fastrtps::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubWriter<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubReader<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubReader<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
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
    using namespace eprosima::fastrtps::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.reliability(eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS)
            .set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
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
    using namespace eprosima::fastrtps::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubWriter<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubReader<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubReader<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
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
    using namespace eprosima::fastrtps::rtps;

    Locator_t server_locator;
    PubSubParticipant<HelloWorldPubSubType> server(0u, 0u, 0u, 0u);
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubReader<HelloWorldPubSubType> victim(TEST_TOPIC_NAME);
    victim.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT)).init();
    ASSERT_TRUE(victim.isInitialized());

    GuidPrefix_t target_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.41") >> target_prefix;
    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    GuidPrefix_t attacker_prefix;
    std::istringstream("44.53.00.5f.45.50.52.4f.53.49.4d.42") >> attacker_prefix;
    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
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
    using namespace eprosima::fastrtps::rtps;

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
    server.set_on_discovery_function([&](const ParticipantDiscoveryInfo& info) -> bool
            {
                std::lock_guard<std::mutex> guard(known_locators_mutex);
                known_locators[info.info.m_guid.guidPrefix] =
                {info.info.metatraffic_locators, info.info.default_locators};
                return true;
            });
    server.set_on_participant_qos_update_function([&](const ParticipantDiscoveryInfo& info) -> bool
            {
                if (info.info.m_guid.guidPrefix == target_prefix && info.info.m_userData == hijack_user_data)
                {
                    target_updated = true;
                }
                return info.info.m_guid.guidPrefix == attacker_prefix && info.info.m_userData == hijack_user_data;
            });
    ASSERT_TRUE(server.wire_protocol(loopback_server_qos(server_locator, global_port)).init_participant());

    PubSubWriter<HelloWorldPubSubType> target(TEST_TOPIC_NAME);
    target.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(target_prefix).init();
    ASSERT_TRUE(target.isInitialized());

    PubSubWriter<HelloWorldPubSubType> attacker(TEST_TOPIC_NAME);
    attacker.set_wire_protocol_qos(client_qos(server_locator, DiscoveryProtocol_t::CLIENT))
            .guid_prefix(attacker_prefix).init();
    ASSERT_TRUE(attacker.isInitialized());

    ASSERT_TRUE(server.wait_discovery(std::chrono::seconds(10), 2));

    UDPMessageSender fake_msg_sender;
    // Build a DATA(p) with only the participant GUID, the vendor, the user data, the participant type and the locators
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
                std::vector<octet> value = cdr_string(eprosima::fastdds::rtps::ParticipantType::CLIENT);
                properties.insert(properties.end(), name.begin(), name.end());
                properties.insert(properties.end(), value.begin(), value.end());

                std::vector<octet> payload{0x00, 0x03, 0x00, 0x00};
                append_parameter(payload, PID_PARTICIPANT_GUID, guid_bytes(participant_guid));
                // The server only accepts DATA(p) from eProsima participants
                append_parameter(payload, PID_VENDORID, {0x01, 0x0F});
                append_parameter(payload, PID_USER_DATA, user_data);
                append_parameter(payload, PID_PROPERTY_LIST, properties);

                // Keep the locators known by the server, as it stores the ones in the DATA(p)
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
