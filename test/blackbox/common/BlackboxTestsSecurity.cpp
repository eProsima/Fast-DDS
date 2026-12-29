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

#if HAVE_SECURITY

#include <atomic>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <thread>

#include <gtest/gtest.h>

#include <fastdds/dds/log/Log.hpp>
#include <fastdds/rtps/common/EntityId_t.hpp>
#include <fastdds/rtps/transport/shared_mem/SharedMemTransportDescriptor.h>
#include <fastrtps/xmlparser/XMLProfileManager.h>
#include <fastrtps/utils/IPFinder.h>

#include <rtps/transport/test_UDPv4Transport.h>

#include "PubSubReader.hpp"
#include "PubSubWriter.hpp"
#include "PubSubWriterReader.hpp"
#include "PubSubParticipant.hpp"
#include "UDPMessageSender.hpp"
#include "DatagramInjectionTransport.hpp"

#include "../utils/filter_helpers.hpp"

using namespace eprosima::fastrtps;
using namespace eprosima::fastrtps::rtps;
using test_UDPv4Transport = eprosima::fastdds::rtps::test_UDPv4Transport;
using test_UDPv4TransportDescriptor = eprosima::fastdds::rtps::test_UDPv4TransportDescriptor;
using DatagramInjectionTransport = eprosima::fastdds::rtps::DatagramInjectionTransport;
using DatagramInjectionTransportDescriptor = eprosima::fastdds::rtps::DatagramInjectionTransportDescriptor;

namespace {
enum communication_type
{
    TRANSPORT,
    INTRAPROCESS
};

enum reliability
{
    TEST_BEST_EFFORT,
    TEST_RELIABLE
};
}  // namespace

// A LogConsumer that just counts the number of entries consumed
struct TestConsumer : public eprosima::fastdds::dds::LogConsumer
{
    TestConsumer(
            std::atomic_size_t& n_logs_ref)
        : n_logs_(n_logs_ref)
    {
    }

    void Consume(
            const eprosima::fastdds::dds::Log::Entry&) override
    {
        ++n_logs_;
    }

private:

    std::atomic_size_t& n_logs_;
};

static void fill_pub_auth(
        PropertyPolicy& policy)
{
    policy.properties().emplace_back("dds.sec.auth.plugin", "builtin.PKI-DH");
    policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/maincacert.pem");
    policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/mainpubcert.pem");
    policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/mainpubkey.pem");

    // Select the key agreement algorithm based on process id
    switch (static_cast<uint32_t>(GET_PID()) % 4u)
    {
        // Automatic selection
        case 1u:
            policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.preferred_key_agreement", "AUTO");
            break;
        // Force DH
        case 2u:
            policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.preferred_key_agreement", "DH");
            break;
        // Force ECDH
        case 3u:
            policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.preferred_key_agreement", "ECDH");
            break;
        // Leave default
        case 0u:
        default:
            break;
    }
}

static void fill_sub_auth(
        PropertyPolicy& policy)
{
    policy.properties().emplace_back("dds.sec.auth.plugin", "builtin.PKI-DH");
    policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/maincacert.pem");
    policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/mainsubcert.pem");
    policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/mainsubkey.pem");

    // Select the key agreement algorithm based on process id
    switch (static_cast<uint32_t>(GET_PID()) % 4u)
    {
        // Automatic selection
        case 1u:
            policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.preferred_key_agreement", "AUTO");
            break;
        // Force DH
        case 2u:
            policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.preferred_key_agreement", "DH");
            break;
        // Force ECDH
        case 3u:
            policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.preferred_key_agreement", "ECDH");
            break;
        // Leave default
        case 0u:
        default:
            break;
    }
}

static void fill_access(
        PropertyPolicy& policy,
        const std::string& governance_file = "governance_only_auth.smime",
        const std::string& permissions_file = "permissions.smime",
        const std::string& permissions_ca_file = "maincacert.pem")
{
    policy.properties().emplace_back("dds.sec.access.plugin", "builtin.Access-Permissions");
    policy.properties().emplace_back("dds.sec.access.builtin.Access-Permissions.permissions_ca",
            "file://" + std::string(certs_path) + "/" + permissions_ca_file);
    policy.properties().emplace_back("dds.sec.access.builtin.Access-Permissions.governance",
            "file://" + std::string(certs_path) + "/" + governance_file);
    policy.properties().emplace_back("dds.sec.access.builtin.Access-Permissions.permissions",
            "file://" + std::string(certs_path) + "/" + permissions_file);
}

static void fill_crypto(
        PropertyPolicy& policy)
{
    policy.properties().emplace_back("dds.sec.crypto.plugin", "builtin.AES-GCM-GMAC");
}

static void CommonPermissionsConfigureWriter(
        PubSubWriter<HelloWorldPubSubType>& writer,
        const std::string& governance_file,
        const std::string& permissions_file,
        const PropertyPolicy& extra_properties)
{
    PropertyPolicy pub_property_policy(extra_properties);
    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, governance_file, permissions_file);
    fill_crypto(pub_property_policy);

    writer.property_policy(pub_property_policy);
}

static void CommonPermissionsConfigureReader(
        PubSubReader<HelloWorldPubSubType>& reader,
        const std::string& governance_file,
        const std::string& permissions_file,
        const PropertyPolicy& extra_properties)
{
    PropertyPolicy sub_property_policy(extra_properties);
    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, governance_file, permissions_file);
    fill_crypto(sub_property_policy);

    reader.property_policy(sub_property_policy);
}

static void CommonPermissionsConfigure(
        PubSubReader<HelloWorldPubSubType>& reader,
        PubSubWriter<HelloWorldPubSubType>& writer,
        const std::string& governance_file,
        const std::string& permissions_file,
        const PropertyPolicy& extra_properties = PropertyPolicy())
{
    CommonPermissionsConfigureReader(reader, governance_file, permissions_file, extra_properties);
    CommonPermissionsConfigureWriter(writer, governance_file, permissions_file, extra_properties);
}

static void CommonPermissionsConfigureWriter(
        PubSubWriter<Data1mbPubSubType>& writer,
        const std::string& governance_file,
        const std::string& permissions_file,
        const PropertyPolicy& extra_properties)
{
    PropertyPolicy pub_property_policy(extra_properties);

    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, governance_file, permissions_file);
    fill_crypto(pub_property_policy);

    writer.property_policy(pub_property_policy);
}

static void CommonPermissionsConfigureReader(
        PubSubReader<Data1mbPubSubType>& reader,
        const std::string& governance_file,
        const std::string& permissions_file,
        const PropertyPolicy& extra_properties)
{
    PropertyPolicy sub_property_policy(extra_properties);
    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, governance_file, permissions_file);
    fill_crypto(sub_property_policy);

    reader.property_policy(sub_property_policy);
}

static void CommonPermissionsConfigure(
        PubSubReader<Data1mbPubSubType>& reader,
        PubSubWriter<Data1mbPubSubType>& writer,
        const std::string& governance_file,
        const std::string& permissions_file,
        const PropertyPolicy& extra_properties = PropertyPolicy())
{
    CommonPermissionsConfigureReader(reader, governance_file, permissions_file, extra_properties);
    CommonPermissionsConfigureWriter(writer, governance_file, permissions_file, extra_properties);
}

class Security : public testing::TestWithParam<std::tuple<communication_type, reliability>>
{
public:

    void SetUp() override
    {
        LibrarySettingsAttributes library_settings;
        switch (std::get<0>(GetParam()))
        {
            case INTRAPROCESS:
                library_settings.intraprocess_delivery = IntraprocessDeliveryType::INTRAPROCESS_FULL;
                xmlparser::XMLProfileManager::library_settings(library_settings);
                break;
            case TRANSPORT:
            default:
                break;
        }
        reliability_ = (std::get<1>(GetParam()) == TEST_RELIABLE) ?
                eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS :
                eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS;
    }

    void TearDown() override
    {
        LibrarySettingsAttributes library_settings;
        switch (std::get<0>(GetParam()))
        {
            // Only need to tear down transports
            case INTRAPROCESS:
                library_settings.intraprocess_delivery = IntraprocessDeliveryType::INTRAPROCESS_OFF;
                xmlparser::XMLProfileManager::library_settings(library_settings);
                break;
            case TRANSPORT:
            default:
                break;
        }
    }

    eprosima::fastdds::dds::ReliabilityQosPolicyKind reliability_;
};

// Per-type default data generator dispatch for test_basic_secure_communication.
inline std::list<HelloWorld> default_secure_data_generator(
        HelloWorldPubSubType*)
{
    return default_helloworld_data_generator();
}

inline std::list<Data1mb> default_secure_data_generator(
        Data1mbPubSubType*)
{
    return default_data300kb_data_generator();
}

// This method tests basic reliable communication with security plugins configured
template<typename T>
void test_basic_secure_communication(
        PubSubReader<T>& reader,
        PubSubWriter<T>& writer,
        bool is_best_effort = false)
{
    ASSERT_TRUE(reader.isInitialized());
    ASSERT_TRUE(writer.isInitialized());

    // Wait for authorization
    reader.wait_authorized();
    writer.wait_authorized();

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();

    auto data = default_secure_data_generator(static_cast<T*>(nullptr));

    reader.startReception(data);

    // Send data
    writer.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    if (is_best_effort)
    {
        // For best effort, samples may be lost if the security crypto context was not
        // fully established on the reader side before the initial burst arrived.
        // Retry sending once if fewer than 2 samples were received within the timeout.
        if (reader.block_for_all(std::chrono::seconds(2)) < 2)
        {
            auto retry_data = default_secure_data_generator(static_cast<T*>(nullptr));
            reader.startReception(retry_data);
            writer.send(retry_data);
            reader.block_for_at_least(2);
        }
    }
    else
    {
        // Block reader until reception finished or timeout.
        reader.block_for_all();
    }
}

// This method tests basic reliable communication with security plugins configured
void SecurityPlugins_Permissions_validation_ok_common(
        PubSubReader<HelloWorldPubSubType>& reader,
        PubSubWriter<HelloWorldPubSubType>& writer,
        const std::string& governance_file,
        eprosima::fastdds::dds::ReliabilityQosPolicyKind reliability = eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
{
    CommonPermissionsConfigure(reader, writer, governance_file, "permissions.smime");

    reader.history_depth(10).reliability(reliability).init();
    writer.history_depth(10).reliability(reliability).init();
    test_basic_secure_communication(reader, writer,
            reliability == eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS);
}

// This method tests basic reliable communication with large data with security plugins configured
void SecurityPlugins_Permissions_validation_ok_large_data(
        PubSubReader<Data1mbPubSubType>& reader,
        PubSubWriter<Data1mbPubSubType>& writer,
        const std::string& governance_file,
        eprosima::fastdds::dds::ReliabilityQosPolicyKind reliability = eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
{
    // Large-data fragmentation is not exercised under best-effort
    if (reliability == eprosima::fastdds::dds::BEST_EFFORT_RELIABILITY_QOS)
    {
        return;
    }

    CommonPermissionsConfigure(reader, writer, governance_file, "permissions.smime");

    reader.history_depth(10).reliability(reliability).init();
    writer.history_depth(10).reliability(reliability).init();
    test_basic_secure_communication(reader, writer, false);
}

class SecurityPkcs : public ::testing::Test
{
public:

    struct HsmToken
    {
        std::string pin;
        std::string id;
        std::string serial;
        std::map<std::string, std::string> urls;
    };

    static void create_hsm_token(
            const char* token_id)
    {
        // Init the token
        std::stringstream cmd;
        cmd << "softhsm2-util --init-token --free --label " << token_id << " --pin " << hsm_token_pin
            << " --so-pin " << hsm_token_pin << "";
        ASSERT_EQ(0, std::system (cmd.str().c_str()));
        tokens[token_id] = HsmToken();
        tokens[token_id].pin = hsm_token_pin;
        tokens[token_id].id = token_id;

        // Get the serial number of the HSM slot
        std::stringstream serial_stream;
#ifdef _WIN32 // We are running windows
        ASSERT_EQ(0,
                std::system ("powershell -C \"softhsm2-util --show-slots | sls 'Serial number:\\s*([\\d\\w]+)' | " \
                "% { $_.Matches.Groups[1].Value } | Out-File -FilePath softhsm_serial -Encoding ASCII\""));
#else // We are running something with sh
        ASSERT_EQ(0,
                std::system (
                    "softhsm2-util --show-slots | grep -oP 'Serial number:\\s*\\K(\\d|\\w)+' > softhsm_serial"));
#endif // _WIN32
        serial_stream << std::ifstream("softhsm_serial").rdbuf();
        std::remove ("softhsm_serial");

        // Read each serial number one by one
        while (!serial_stream.eof())
        {
            std::string serial;
            serial_stream >> serial;
            if (!serial.empty())
            {
                if (tokens.end() == std::find_if(tokens.begin(), tokens.end(), [&serial](std::pair<const char* const,
                        const HsmToken> t)
                        {
                            return t.second.serial == serial;
                        }))
                {
                    tokens[token_id].serial = serial;
                    break;
                }
            }
        }
    }

    static void delete_hsm_token(
            const char* token_id)
    {
        auto it = tokens.find(token_id);
        if (it != tokens.end())
        {
            // Delete the token
            std::stringstream cmd;
            cmd << "softhsm2-util --delete-token --token " << token_id << " --pin " << hsm_token_pin
                << " --so-pin " << hsm_token_pin << "";
            ASSERT_EQ(0, std::system (cmd.str().c_str()));
            tokens.erase(it);
        }
    }

    static void SetUpTestCase()
    {
        // Init the tokens
        create_hsm_token(hsm_token_id_no_pin);
        create_hsm_token(hsm_token_id_url_pin);
        create_hsm_token(hsm_token_id_env_pin);

        // Add the keys to the tokens
        import_private_key(std::string(certs_path) + "/mainsubkey.pem", hsm_mainsubkey_label,
                "1A2B3C", hsm_token_id_no_pin);
        import_private_key(std::string(certs_path) + "/mainpubkey.pem", hsm_mainpubkey_label,
                "ABCDEF", hsm_token_id_no_pin);
        import_private_key(std::string(certs_path) + "/mainsubkey.pem", hsm_mainsubkey_label,
                "123456", hsm_token_id_url_pin);
        import_private_key(std::string(certs_path) + "/mainpubkey.pem", hsm_mainpubkey_label,
                "789ABC", hsm_token_id_url_pin);
        import_private_key(std::string(certs_path) + "/mainsubkey.pem", hsm_mainsubkey_label,
                "2468AC", hsm_token_id_env_pin);
        import_private_key(std::string(certs_path) + "/mainpubkey.pem", hsm_mainpubkey_label,
                "13579B", hsm_token_id_env_pin);
    }

    static void TearDownTestCase()
    {
        // delete the tokens
        delete_hsm_token(hsm_token_id_no_pin);
        delete_hsm_token(hsm_token_id_url_pin);
        delete_hsm_token(hsm_token_id_env_pin);
    }

    static void import_private_key(
            const std::string& key_file,
            const char* key_label,
            const char* key_id,
            const char* token_id)
    {
        ASSERT_NE(tokens.end(), tokens.find(token_id));

        std::stringstream cmd;
        cmd << "softhsm2-util --import " << key_file << " --token " << token_id << " --label " << key_label
            << " --pin " << hsm_token_pin << " --id " << key_id << "";
        // Import the key
        ASSERT_EQ(0,
                std::system(cmd.str().c_str()));
        // Construct the key URL
        std::stringstream id_url;
        for (unsigned int i = 0; i < strlen(key_id); i += 2)
        {
            id_url << "%" << key_id[i] << key_id[i + 1];
        }

        tokens[token_id].urls[key_label] = "pkcs11:model=SoftHSM%20v2;manufacturer=SoftHSM%20project;serial=" +
                tokens[token_id].serial + ";token=" + token_id + ";id=" + id_url.str() + ";object=" + key_label +
                ";type=private";
    }

    static const char* const hsm_token_id_no_pin;
    static const char* const hsm_token_id_url_pin;
    static const char* const hsm_token_id_env_pin;

    static constexpr const char* hsm_token_pin = "1234";
    static constexpr const char* hsm_mainsubkey_label = "mainsubkey";
    static constexpr const char* hsm_mainpubkey_label = "mainpubkey";

    static std::map<const char*, HsmToken> tokens;
};

std::map<const char*, SecurityPkcs::HsmToken> SecurityPkcs::tokens;
const char* const SecurityPkcs::hsm_token_id_no_pin = "testing_token_no_pin";
const char* const SecurityPkcs::hsm_token_id_url_pin = "testing_token_url_pin";
const char* const SecurityPkcs::hsm_token_id_env_pin = "testing_token_env_pin";

// This test is used to check that the security plugins are correctly loaded. Governance with minimal configuration is used
TEST(Security, SecurityPlugins_basic_configuration)
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, "governance_only_auth.smime");
}

// Used to detect Github issue #106
TEST(Security, SecurityPlugins_basic_configuration_same_participant)
{
    PubSubWriterReader<HelloWorldPubSubType> wreader(TEST_TOPIC_NAME);

    PropertyPolicy property_policy;

    fill_pub_auth(property_policy);
    fill_access(property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(property_policy);

    wreader.sub_history_depth(10).sub_reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);
    wreader.pub_history_depth(10);
    wreader.property_policy(property_policy).init();

    ASSERT_TRUE(wreader.isInitialized());

    // Wait for discovery.
    wreader.wait_discovery();

    auto data = default_helloworld_data_generator();

    wreader.startReception(data);

    // Send data
    wreader.send(data);
    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());
    // Block reader until reception finished or timeout.
    wreader.block_for_all();
}

/**
 * @test A writer and a reader of the same participant match and communicate on an encrypted topic.
 */
TEST(Security, SecurityPlugins_encrypted_topic_same_participant)
{
    PubSubWriterReader<HelloWorldPubSubType> wreader("HelloWorldTopic_" + TEST_TOPIC_NAME);

    PropertyPolicy property_policy;

    fill_pub_auth(property_policy);
    fill_access(property_policy, "governance_helloworld_all_enable.smime", "permissions_expiration_two_topics.smime");
    fill_crypto(property_policy);

    wreader.sub_history_depth(10).sub_reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    wreader.pub_history_depth(10);
    wreader.property_policy(property_policy).init();

    ASSERT_TRUE(wreader.isInitialized());

    wreader.wait_discovery(1, std::chrono::seconds(10));
    ASSERT_EQ(1u, wreader.get_publication_matched());
    ASSERT_EQ(1u, wreader.get_subscription_matched());

    auto data = default_helloworld_data_generator();
    const size_t expected = data.size();

    wreader.startReception(data);
    wreader.send(data);
    ASSERT_TRUE(data.empty());
    EXPECT_EQ(expected, wreader.block_for_all(std::chrono::seconds(10)));
}

TEST(Security, SecurityPlugins_basic_configuration_validation_fail)
{
    {
        PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
        PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

        PropertyPolicy pub_property_policy;

        reader.history_depth(10).
                reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).init();

        ASSERT_TRUE(reader.isInitialized());

        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, "governance_only_auth.smime", "permissions.smime");
        fill_crypto(pub_property_policy);

        writer.history_depth(10).
                property_policy(pub_property_policy).init();

        ASSERT_TRUE(writer.isInitialized());

        // Wait for authorization
        writer.wait_unauthorized();
    }
    {
        PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
        PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

        PropertyPolicy sub_property_policy;
        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, "governance_only_auth.smime", "permissions.smime");
        fill_crypto(sub_property_policy);

        reader.history_depth(10).
                reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
                property_policy(sub_property_policy).init();

        ASSERT_TRUE(reader.isInitialized());

        writer.history_depth(10).init();

        ASSERT_TRUE(writer.isInitialized());

        // Wait for authorization
        reader.wait_unauthorized();
    }
}

TEST(Security, SecurityPlugins_basic_configuration_lossy_conditions)
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);

    PropertyPolicy pub_property_policy, sub_property_policy;

    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(sub_property_policy);

    reader.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(sub_property_policy).init();

    // To simulate lossy conditions, we are going to remove the default
    // bultin transport, and instead use a lossy shim layer variant.
    auto testTransport = std::make_shared<test_UDPv4TransportDescriptor>();
    testTransport->sendBufferSize = 65536;
    testTransport->receiveBufferSize = 65536;
    // We drop 20% of all data frags
    testTransport->dropDataMessagesPercentage = 40;
    testTransport->dropLogLength = 10;
    writer.disable_builtin_transport();
    writer.add_user_transport_to_pparams(testTransport);

    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(pub_property_policy);

    writer.history_depth(10).
            property_policy(pub_property_policy).init();

    ASSERT_TRUE(writer.isInitialized());

    // Wait for authorization
    reader.wait_authorized();
    writer.wait_authorized();

    // Wait for discovery.
    writer.wait_discovery();
    reader.wait_discovery();
}

// Regresion test for Refs #13295, github #2362
TEST(Security, SecurityPlugins_basic_configuration_second_participant_creation_loop)
{
    constexpr size_t n_loops = 101;

    using Log = eprosima::fastdds::dds::Log;
    using LogConsumer = eprosima::fastdds::dds::LogConsumer;

    // Counter for log entries
    std::atomic<size_t>n_logs{};

    // Prepare Log module to check that no SECURITY errors are produced
    Log::SetCategoryFilter(std::regex("SECURITY"));
    Log::SetVerbosity(Log::Kind::Error);
    Log::ClearConsumers();
    Log::RegisterConsumer(std::unique_ptr<LogConsumer>(new TestConsumer(n_logs)));

    // Class to allow waiting for the authentication message to be sent
    class AuthMessageSendStatus
    {
        bool message_sent_ = false;
        std::mutex mutex_;
        std::condition_variable cv_;

    public:

        void reset()
        {
            std::lock_guard<std::mutex> guard(mutex_);
            message_sent_ = false;
        }

        void notify()
        {
            std::lock_guard<std::mutex> guard(mutex_);
            message_sent_ = true;
            cv_.notify_one();
        }

        void wait()
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() -> bool
                    {
                        return message_sent_;
                    });
        }

    };

    // Prepare transport to check that the authentication message is sent
    auto transport = std::make_shared<test_UDPv4TransportDescriptor>();
    AuthMessageSendStatus auth_message_send_status;
    transport->drop_data_messages_filter_ = [&auth_message_send_status](eprosima::fastrtps::rtps::CDRMessage_t& msg)
            -> bool
            {
                auto old_pos = msg.pos;

                // Jump to writer entity id
                msg.pos += 2 + 2 + 4;

                // Read writer entity id
                eprosima::fastrtps::rtps::GUID_t writer_guid;
                eprosima::fastrtps::rtps::CDRMessage::readEntityId(&msg, &writer_guid.entityId);
                msg.pos = old_pos;

                if (writer_guid.entityId == eprosima::fastrtps::rtps::participant_stateless_message_writer_entity_id)
                {
                    auth_message_send_status.notify();
                }

                return false;
            };

    // Prepare participant properties
    PropertyPolicy pub_property_policy, sub_property_policy;
    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(pub_property_policy);

    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(sub_property_policy);

    // Create the participant being checked
    PubSubReader<HelloWorldPubSubType> main_participant("HelloWorldTopic");
    main_participant.disable_builtin_transport().add_user_transport_to_pparams(transport);
    main_participant.property_policy(pub_property_policy).init();
    EXPECT_TRUE(main_participant.isInitialized());

    // Perform a loop in which we create another participant, and destroy it just after it has been discovered.
    // This is the best reproducer of the issue, as authentication messages should be sent when a remote participant
    // is discovered.
    for (size_t n = 1; n <= n_loops; ++n)
    {
        std::cout << "Iteration " << n << std::endl;

        // Wait for undiscovery so we can wait for discovery below
        EXPECT_TRUE(main_participant.wait_participant_undiscovery());
        auth_message_send_status.reset();

        // Create another participant with authentication enabled
        PubSubParticipant<HelloWorldPubSubType> other_participant(0, 0, 0, 0);
        EXPECT_TRUE(other_participant.property_policy(sub_property_policy).init_participant());

        // Wait for the main participant to send an authentication message to the other participant
        auth_message_send_status.wait();

        // The created participant gets out of scope here, and is destroyed
    }

    // No SECURITY error logs should have been produced
    Log::Flush();
    EXPECT_EQ(0u, n_logs);
}

TEST(Security, SecurityPlugins_basic_configuration_ensure_same_guid_reconnection)
{
    constexpr size_t n_loops = 10;

    using Log = eprosima::fastdds::dds::Log;
    using LogConsumer = eprosima::fastdds::dds::LogConsumer;

    // Counter for log entries
    std::atomic<size_t>n_logs{};

    // Prepare Log module to check that no SECURITY errors are produced
    Log::SetCategoryFilter(std::regex("SECURITY"));
    Log::SetVerbosity(Log::Kind::Error);
    Log::ClearConsumers();
    Log::RegisterConsumer(std::unique_ptr<LogConsumer>(new TestConsumer(n_logs)));

    // Prepare participant properties
    PropertyPolicy pub_property_policy, sub_property_policy;
    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(pub_property_policy);

    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, "governance_only_auth.smime", "permissions.smime");
    fill_crypto(sub_property_policy);

    // Create the participant being checked
    PubSubWriter<HelloWorldPubSubType> main_participant("HelloWorldTopic");
    main_participant.property_policy(pub_property_policy).init();
    EXPECT_TRUE(main_participant.isInitialized());

    eprosima::fastrtps::rtps::GuidPrefix_t guid_prefix;
    memset(guid_prefix.value, 0xBB, sizeof(guid_prefix.value));

    // Perform a loop in which we create another participant, and destroy it just after it has been discovered.
    // This is the best reproducer of the issue, as authentication messages should be sent when a remote participant
    // is discovered.
    for (size_t n = 1; n <= n_loops; ++n)
    {
        std::cout << "Iteration " << n << std::endl;

        // Wait for undiscovery so we can wait for discovery below
        EXPECT_TRUE(main_participant.wait_participant_undiscovery());

        // Create another participant with authentication enabled and custom GUID
        PubSubReader<HelloWorldPubSubType> other_participant("HelloWorldTopic");
        other_participant.property_policy(sub_property_policy).guid_prefix(guid_prefix).init();
        EXPECT_TRUE(other_participant.isInitialized());

        // Wait for mutual discovery and authentication
        main_participant.wait_discovery();
        other_participant.wait_discovery();

        // The created participant gets out of scope here, and is destroyed
    }

    // No SECURITY error logs should have been produced
    Log::Flush();
    EXPECT_EQ(0u, n_logs);
}

TEST_P(Security, SecurityPlugins_governance_rule_order)
{
    {
        // Governance rule for topic *HelloWorldTopic* with enable_read/write_access_contrl set to false
        // Governance rule for topic * with enable_read/write_access_contrl set to true
        // Permission denied for topic HelloWorldTopic
        // Creation of reader and writer is allowed
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
        std::string governance_file("governance_rule_order_test.smime");

        SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
    }

    {
        // Governance rule for topic * with enable_read/write_access_contrl set to true
        // Governance rule for topic *HelloWorldTopic* with enable_read/write_access_contrl set to false
        // Permission denied for topic HelloWorldTopic
        // Creation of reader and writer is denied
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
        std::string governance_file("governance_rule_order_test_inverse.smime");

        PropertyPolicy pub_property_policy, sub_property_policy;

        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, governance_file);
        fill_crypto(sub_property_policy);

        reader.property_policy(sub_property_policy).init();

        ASSERT_FALSE(reader.isInitialized());

        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, governance_file);
        fill_crypto(pub_property_policy);

        writer.property_policy(pub_property_policy).init();

        ASSERT_FALSE(writer.isInitialized());
    }
}

TEST_P(Security, SecurityPlugins_multiple_endpoints_matching)
{
    {
        std::string governance_file("governance_helloworld_all_enable.smime");
        std::string permissions_file("permissions_helloworld.smime");

        PropertyPolicy pub_property_policy;
        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, governance_file, permissions_file);
        fill_crypto(pub_property_policy);

        PubSubParticipant<HelloWorldPubSubType> publishers(3u, 0u, 9u, 0u);
        publishers.property_policy(pub_property_policy)
                .pub_topic_name("HelloWorldTopic");
        ASSERT_TRUE(publishers.init_participant());

        // Initializing two publishers in the same participant
        ASSERT_TRUE(publishers.init_publisher(0u));
        ASSERT_TRUE(publishers.init_publisher(1u));

        PropertyPolicy sub_property_policy;
        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, governance_file, permissions_file);
        fill_crypto(sub_property_policy);

        PubSubParticipant<HelloWorldPubSubType> subscribers(0u, 3u, 0u, 9u);
        subscribers.property_policy(sub_property_policy)
                .sub_topic_name("HelloWorldTopic");
        ASSERT_TRUE(subscribers.init_participant());

        // Initializing two subscribers in the same participant
        ASSERT_TRUE(subscribers.init_subscriber(0u));
        ASSERT_TRUE(subscribers.init_subscriber(1u));

        // Wait for discovery: 2 subs x 2 pubs
        publishers.pub_wait_discovery(4u);
        subscribers.sub_wait_discovery(4u);

        // Initializing one late joiner in the participants
        ASSERT_TRUE(subscribers.init_subscriber(2u));
        ASSERT_TRUE(publishers.init_publisher(2u));

        // Wait for discovery: 3 subs x 3 pubs
        publishers.pub_wait_discovery();
        subscribers.sub_wait_discovery();
    }
}

// Regression test of Refs #5346, Github #441.
TEST_P(Security, SecurityPlugins_Permissions_validation_fail_on_topic_wildcards)
{
    std::string governance_file("governance_helloworld_all_enable.smime");
    std::string permissions_file("permissions_helloworld.smime");
    {
        // Wildcards are only considered on PERMISSIONS, Topic values should be treated as plain strings
        PubSubReader<HelloWorldPubSubType> reader("*");
        PubSubWriter<HelloWorldPubSubType> writer("*");

        PropertyPolicy pub_property_policy, sub_property_policy;

        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, governance_file, permissions_file);
        fill_crypto(sub_property_policy);

        reader.setManualTopicName("*").
                property_policy(sub_property_policy).init();
        ASSERT_FALSE(reader.isInitialized());

        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, governance_file, permissions_file);
        fill_crypto(pub_property_policy);

        writer.setManualTopicName("*").
                property_policy(pub_property_policy).init();

        ASSERT_FALSE(writer.isInitialized());
    }

    {
        // Wildcards are only considered on PERMISSIONS, Topic values should be treated as plain strings
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

        PropertyPolicy pub_property_policy, sub_property_policy;

        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, governance_file, permissions_file);
        fill_crypto(sub_property_policy);

        reader.history_depth(10).
                reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
                property_policy(sub_property_policy).init();

        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, governance_file, permissions_file);
        fill_crypto(pub_property_policy);

        writer.history_depth(10).
                property_policy(pub_property_policy).init();

        test_basic_secure_communication(reader, writer);
    }
}

// Regression test of Refs #5346, Github #441.
TEST_P(Security, SecurityPlugins_Permissions_validation_fail_on_partition_wildcards)
{
    std::string governance_file("governance_helloworld_all_enable.smime");
    std::string permissions_file("permissions_helloworld_partitions.smime");
    {
        // A wildcard partition matching partitions not allowed by Partition* is denied
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

        PropertyPolicy pub_property_policy, sub_property_policy;

        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, governance_file, permissions_file);
        fill_crypto(sub_property_policy);

        reader.partition("*").
                property_policy(sub_property_policy).init();
        ASSERT_FALSE(reader.isInitialized());

        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, governance_file, permissions_file);
        fill_crypto(pub_property_policy);

        writer.partition("*").
                property_policy(pub_property_policy).init();

        ASSERT_FALSE(writer.isInitialized());
    }

    {
        // A wildcard partition only matching partitions allowed by Partition* is allowed
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

        PropertyPolicy pub_property_policy, sub_property_policy;

        fill_sub_auth(sub_property_policy);
        fill_access(sub_property_policy, governance_file, permissions_file);
        fill_crypto(sub_property_policy);

        reader.history_depth(10).
                reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
                property_policy(sub_property_policy).
                partition("Partition1").init();

        fill_pub_auth(pub_property_policy);
        fill_access(pub_property_policy, governance_file, permissions_file);
        fill_crypto(pub_property_policy);

        writer.history_depth(10).
                property_policy(pub_property_policy).
                partition("Partition*").init();

        test_basic_secure_communication(reader, writer);
    }
}

// Regression test of Refs #20658, Github #4553.
TEST_P(Security, SecurityPlugins_Permissions_validation_toggle_partition)
{
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
    PubSubReader<HelloWorldPubSubType> reader_p_1("HelloWorldTopic");
    PubSubReader<HelloWorldPubSubType> reader_p_2("HelloWorldTopic");

    std::string governance_file("governance_helloworld_all_enable.smime");
    std::string permissions_file("permissions_helloworld_partitions.smime");

    // Prepare subscriptions security properties
    PropertyPolicy sub_property_policy;
    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, governance_file, permissions_file);
    fill_crypto(sub_property_policy);

    // Initialize one reader on each partition
    reader_p_1.partition("Partition1").
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(sub_property_policy).
            init();
    ASSERT_TRUE(reader_p_1.isInitialized());

    reader_p_2.partition("Partition2").
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(sub_property_policy).
            init();
    ASSERT_TRUE(reader_p_2.isInitialized());

    // Prepare publication security properties
    PropertyPolicy pub_property_policy;
    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, governance_file, permissions_file);
    fill_crypto(pub_property_policy);

    // Initialize a writer on both partitions
    writer.partition("Partition1").partition("Partition2").
            property_policy(pub_property_policy).
            init();
    ASSERT_TRUE(writer.isInitialized());

    // Wait for all entities to discover each other
    reader_p_1.wait_discovery();
    reader_p_2.wait_discovery();
    writer.wait_discovery(2u);

    constexpr size_t num_samples = 100;
    auto data = default_helloworld_data_generator(num_samples);
    reader_p_1.startReception(data);
    reader_p_2.startReception(data);

    for (size_t i = 0; i < num_samples; ++i)
    {
        // Switch to third partition and wait for all entities to unmatch
        writer.update_partition("Partition3");
        reader_p_1.wait_writer_undiscovery();
        reader_p_2.wait_writer_undiscovery();
        writer.wait_discovery(0u);

        // Switch partition and wait for the corresponding reader to discover the writer
        if (0 == i % 2)
        {
            writer.update_partition("Partition1");
            reader_p_1.wait_discovery();
        }
        else
        {
            writer.update_partition("Partition2");
            reader_p_2.wait_discovery();
        }

        // Ensure the writer matches the reader before sending the sample
        writer.wait_discovery(1u);
        writer.send_sample(data.front());
        data.pop_front();
        writer.waitForAllAcked(std::chrono::milliseconds(100));
    }

    EXPECT_EQ(num_samples / 2u, reader_p_1.getReceivedCount());
    EXPECT_EQ(num_samples / 2u, reader_p_2.getReceivedCount());
}

// Matched endpoints that move to a partition they are not allowed on must be unmatched
TEST_P(Security, SecurityPlugins_Permissions_validation_unmatch_on_forbidden_partition_update)
{
    std::string governance_file("governance_helloworld_all_enable.smime");
    std::string permissions_file("permissions_helloworld_partitions.smime");

    PropertyPolicy pub_property_policy;
    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, governance_file, permissions_file);
    fill_crypto(pub_property_policy);

    PropertyPolicy sub_property_policy;
    fill_sub_auth(sub_property_policy);
    fill_access(sub_property_policy, governance_file, permissions_file);
    fill_crypto(sub_property_policy);

    // Permissions only allow partitions matching Partition*
    const std::vector<std::string> forbidden_partitions {"Partition1", "Forbidden"};

    {
        // The reader removes a matched writer that adds a forbidden partition
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

        reader.partition("Partition1").reliability(reliability_).property_policy(sub_property_policy).init();
        ASSERT_TRUE(reader.isInitialized());

        writer.partition("Partition1").reliability(reliability_).property_policy(pub_property_policy).init();
        ASSERT_TRUE(writer.isInitialized());

        reader.wait_discovery();
        writer.wait_discovery();

        ASSERT_TRUE(writer.update_partitions(forbidden_partitions));
        ASSERT_TRUE(reader.wait_writer_undiscovery(std::chrono::seconds(10)));

        auto data = default_helloworld_data_generator();
        reader.startReception(data);
        writer.send(data);
        EXPECT_EQ(reader.block_for_all(std::chrono::seconds(2)), 0u);
    }

    {
        // The writer removes a matched reader that adds a forbidden partition
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

        reader.partition("Partition1").reliability(reliability_).property_policy(sub_property_policy).init();
        ASSERT_TRUE(reader.isInitialized());

        writer.partition("Partition1").reliability(reliability_).property_policy(pub_property_policy).init();
        ASSERT_TRUE(writer.isInitialized());

        reader.wait_discovery();
        writer.wait_discovery();

        ASSERT_TRUE(reader.update_partitions(forbidden_partitions));
        ASSERT_TRUE(writer.wait_reader_undiscovery(std::chrono::seconds(10)));

        auto data = default_helloworld_data_generator();
        reader.startReception(data);
        writer.send(data);
        EXPECT_EQ(reader.block_for_all(std::chrono::seconds(2)), 0u);
    }
}

template<typename DataType>
void prepare_pkcs11_nodes(
        PubSubReader<DataType>& reader,
        PubSubWriter<DataType>& writer,
        const std::string& reader_private_key_url,
        const std::string& writer_private_key_url)
{
    std::string governance_file("governance_helloworld_all_enable.smime");
    std::string permissions_file("permissions_helloworld.smime");

    // With no PIN, the load of the private key fails
    PropertyPolicy pub_property_policy;
    PropertyPolicy sub_property_policy;

    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.plugin",
            "builtin.PKI-DH"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/maincacert.pem"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/mainsubcert.pem"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.private_key",
            reader_private_key_url));
    fill_access(sub_property_policy, governance_file, permissions_file);
    fill_crypto(sub_property_policy);

    reader.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(sub_property_policy).init();

    pub_property_policy.properties().emplace_back(Property("dds.sec.auth.plugin",
            "builtin.PKI-DH"));
    pub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/maincacert.pem"));
    pub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/mainpubcert.pem"));
    pub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.private_key",
            writer_private_key_url));
    fill_access(pub_property_policy, governance_file, permissions_file);
    fill_crypto(pub_property_policy);

    writer.history_depth(10).
            property_policy(pub_property_policy).init();
}

TEST_F(SecurityPkcs, SecurityPlugins_pkcs11_key)
{
    {
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
        prepare_pkcs11_nodes(reader, writer,
                tokens[hsm_token_id_no_pin].urls[hsm_mainsubkey_label],
                tokens[hsm_token_id_no_pin].urls[hsm_mainpubkey_label]);

        ASSERT_FALSE(reader.isInitialized());
        ASSERT_FALSE(writer.isInitialized());
    }
    {
        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
        prepare_pkcs11_nodes(reader, writer,
                tokens[hsm_token_id_url_pin].urls[hsm_mainsubkey_label] + "?pin-value=" + hsm_token_pin,
                tokens[hsm_token_id_url_pin].urls[hsm_mainpubkey_label] + "?pin-value=" + hsm_token_pin);

        test_basic_secure_communication(reader, writer);
    }
    {
        // Set the PIN on the environment variable
#ifdef _WIN32
        _putenv_s("FASTDDS_PKCS11_PIN", "1234");
#else
        setenv("FASTDDS_PKCS11_PIN", "1234", 1);
#endif // ifdef _WIN32

        PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
        PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
        prepare_pkcs11_nodes(reader, writer,
                tokens[hsm_token_id_env_pin].urls[hsm_mainsubkey_label],
                tokens[hsm_token_id_env_pin].urls[hsm_mainpubkey_label]);

        test_basic_secure_communication(reader, writer);

        // unset the PIN environment variable for the next round
#ifdef _WIN32
        _putenv_s("FASTDDS_PKCS11_PIN", "");
#else
        unsetenv("FASTDDS_PKCS11_PIN");
#endif // ifdef _WIN32
    }
}

// Regression test of Refs #16168, Github #3102.
TEST_P(Security, RemoveParticipantProxyDataonSecurityManagerLeaseExpired_validation_no_deadlock)
{
    std::string governance_file("governance_helloworld_disable_liveliness.smime");
    std::string permissions_file("permissions_helloworld.smime");

    //!Lambda for configuring publisher participant qos and security properties
    auto secure_participant_pub_configurator = [&governance_file,
                    &permissions_file](const std::shared_ptr<PubSubWriter<HelloWorldPubSubType>>& part,
            const std::shared_ptr<eprosima::fastdds::rtps::TransportDescriptorInterface>& interface)
            {
                part->lease_duration(3, 1);
                part->disable_builtin_transport().add_user_transport_to_pparams(interface);

                PropertyPolicy property_policy;

                fill_pub_auth(property_policy);
                fill_access(property_policy, governance_file, permissions_file);
                fill_crypto(property_policy);

                std::cout << " Configuring Publisher Participant Properties " << std::endl;

                part->property_policy(property_policy);

            };
    //!Lambda for configuring subscriber participant qos and security properties
    auto secure_participant_sub_configurator = [&governance_file,
                    &permissions_file](const std::shared_ptr<PubSubReader<HelloWorldPubSubType>>& part,
            const std::shared_ptr<eprosima::fastdds::rtps::TransportDescriptorInterface>& interface)
            {
                part->lease_duration(3, 1);
                part->disable_builtin_transport().add_user_transport_to_pparams(interface);

                PropertyPolicy property_policy;

                fill_sub_auth(property_policy);
                fill_access(property_policy, governance_file, permissions_file);
                fill_crypto(property_policy);

                std::cout << " Configuring Subscriber Participant Properties " << std::endl;

                part->property_policy(property_policy);

            };

    //! 1.Spawn a couple of participants writer/reader
    std::string topic_name = "HelloWorldTopic";
    auto pubsub_writer = std::make_shared<PubSubWriter<HelloWorldPubSubType>>(topic_name);
    auto pubsub_reader = std::make_shared<PubSubReader<HelloWorldPubSubType>>(topic_name);

    // Initialization of all the participants
    std::cout << "Initializing PubSubs for topic " << topic_name << std::endl;

    auto test_udptransport = std::make_shared<test_UDPv4TransportDescriptor>();
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    // 2.Configure the participants
    secure_participant_pub_configurator(pubsub_writer, test_udptransport);
    pubsub_writer->init();
    ASSERT_EQ(pubsub_writer->isInitialized(), true);

    secure_participant_sub_configurator(pubsub_reader, udp_transport);
    pubsub_reader->init();
    ASSERT_EQ(pubsub_reader->isInitialized(), true);

    std::cout << std::endl << "Waiting discovery between participants." << std::endl;

    // 3.Wait for authorization
    pubsub_reader->wait_authorized();
    pubsub_writer->wait_authorized();

    // 4.Wait for discovery.
    pubsub_reader->wait_discovery();
    pubsub_writer->wait_discovery();

    auto data = default_helloworld_data_generator();

    pubsub_reader->startReception(data);

    // 5.Send data
    pubsub_writer->send(data);

    // 6.Block reader until reception finished or timeout.
    pubsub_reader->block_for_at_least(2);

    std::cout << "Reader received at least two samples, shutting down publisher " << std::endl;

    //! 7.Simulate a force-quit (cntrl+c) on the publisher by dropping connection
    test_UDPv4Transport::test_UDPv4Transport_ShutdownAllNetwork = true;

    bool pubsub_writer_undiscovered;

    //! 8.Wait reader to remove writer participant
    //! Writer participant lease duration will expire in 3 secs
    //! Check if deadlock is produced when accessing ResourceEvent collection
    //! to unregister a TimedEvent() in ResourceEvent
    pubsub_writer_undiscovered = pubsub_reader->wait_participant_undiscovery(std::chrono::seconds(6));

    //! 9.Assert if last operation timed out
    ASSERT_TRUE(pubsub_writer_undiscovered);

}

// Regression test for secure PDP liveliness maintenance without user traffic.
TEST(Security, SecureParticipantsDoNotLoseDiscoveryWithoutUserTraffic)
{
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_secure_participant_liveliness");
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_secure_participant_liveliness");
    const auto idle_timeout = std::chrono::seconds(6);
    const auto data_timeout = std::chrono::seconds(10);
    // Keep the lease short so loss of secure PDP liveliness shows up quickly
    const auto lease_duration = eprosima::fastrtps::Duration_t(3, 0);
    const auto announcement_period = eprosima::fastrtps::Duration_t(1, 0);
    // Use UDP transport to later block the fallback participant DATA(P) traffic
    auto reader_transport = std::make_shared<test_UDPv4TransportDescriptor>();
    auto writer_transport = std::make_shared<test_UDPv4TransportDescriptor>();

    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");

    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);
    // Force the test through UDP to avoid local shortcuts masking the secure discovery behavior
    reader.disable_builtin_transport().add_user_transport_to_pparams(reader_transport);
    writer.disable_builtin_transport().add_user_transport_to_pparams(writer_transport);

    // Two secure participants that authenticate, discover each other, and exchange user data
    reader.lease_duration(lease_duration, announcement_period)
            .history_depth(10)
            .reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
            .init();
    ASSERT_TRUE(reader.isInitialized());

    writer.lease_duration(lease_duration, announcement_period)
            .history_depth(10)
            .reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS)
            .init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_authorized();
    writer.wait_authorized();

    // Wait until both endpoints are matched
    reader.wait_discovery();
    writer.wait_discovery();

    // Verify discovery state stayed stable
    auto assert_still_discovered = [&reader, &writer]()
            {
                ASSERT_TRUE(reader.is_matched());
                ASSERT_TRUE(writer.is_matched());
                ASSERT_EQ(reader.get_matched(), 1u);
                ASSERT_EQ(writer.get_matched(), 1u);

                const auto reader_status = reader.get_subscription_matched_status();
                const auto writer_status = writer.get_publication_matched_status();
                ASSERT_EQ(reader_status.total_count, 1);
                ASSERT_EQ(writer_status.total_count, 1);
            };

    // Check the secure participants must not be undiscovered just because user traffic stops
    auto assert_idle_period_keeps_discovery = [&reader, &writer, &idle_timeout, &assert_still_discovered]()
            {
                ASSERT_FALSE(reader.wait_participant_undiscovery(idle_timeout));
                ASSERT_FALSE(writer.wait_participant_undiscovery(idle_timeout));

                assert_still_discovered();
            };

    // Discovery is only useful if data can still flow after the idle window
    auto assert_data_flow = [&reader, &writer, &data_timeout, &assert_still_discovered]()
            {
                auto data = default_helloworld_data_generator(2);

                reader.startReception(data);
                writer.send(data);

                ASSERT_TRUE(data.empty());
                ASSERT_EQ(reader.block_for_all(data_timeout), 2u);
                assert_still_discovered();
            };

    ASSERT_NO_FATAL_FAILURE(assert_still_discovered());

    // After the secure PDP endpoints are established, stop the unprotected participant DATA(P)
    // traffic, to depend on the secure liveliness maintenance path
    test_UDPv4Transport::always_drop_participant_builtin_topic_data = true;

    // Exercise the idle scenario twice to catch both immediate loss and unstable recovery/rematch behavior
    ASSERT_NO_FATAL_FAILURE(assert_idle_period_keeps_discovery());
    ASSERT_NO_FATAL_FAILURE(assert_data_flow());
    ASSERT_NO_FATAL_FAILURE(assert_idle_period_keeps_discovery());
    ASSERT_NO_FATAL_FAILURE(assert_data_flow());
}

TEST(Security, AllowUnauthenticatedParticipants_EntityCreationFailsIfRTPSProtectionIsNotNONE)
{
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
    std::string governance_file("governance_allow_unauth_rtps_encrypt.smime");

    PropertyPolicy property_policy;

    fill_sub_auth(property_policy);
    fill_access(property_policy, governance_file, "permissions_helloworld.smime");
    fill_crypto(property_policy);

    reader.property_policy(property_policy).init();

    //! If allow_unauthenticated_participants TRUE and rtps_protection is not NONE
    //! Entity creation must fail
    ASSERT_FALSE(reader.isInitialized());
}


TEST(Security, AllowUnauthenticatedParticipants_TwoSecureParticipantsWithDifferentCertificatesAreAbleToMatch)
{
    //! Create
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

    PropertyPolicy pub_property_policy, sub_property_policy;

    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.plugin",
            "builtin.PKI-DH"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/othercacert.pem"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/othersubcert.pem"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/othersubkey.pem"));
    fill_access(sub_property_policy, "governance_allow_unauth_all_disabled_access_none_other_ca.smime",
            "permissions_helloworld_securehelloworld_other_ca.smime", "othercacert.pem");
    fill_crypto(sub_property_policy);

    reader.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(sub_property_policy).init();

    ASSERT_TRUE(reader.isInitialized());

    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, "governance_allow_unauth_all_disabled_access_none.smime",
            "permissions_helloworld_securehelloworld.smime");
    fill_crypto(pub_property_policy);

    writer.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(pub_property_policy).init();

    ASSERT_TRUE(writer.isInitialized());

    //! Wait for the authorization to fail (~15secs)
    writer.wait_unauthorized();

    //! Wait for the discovery
    writer.wait_discovery();

    //! check that the writer matches the reader because of having allow_unauthenticated_participants enabled
    ASSERT_TRUE(writer.is_matched());

    //! Data is correctly sent and received
    auto data = default_helloworld_data_generator();

    reader.startReception(data);

    writer.send(data);

    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    // Block reader until reception finished or timeout.
    reader.block_for_all();

}

TEST(Security, AllowUnauthenticatedParticipants_TwoParticipantsDifferentCertificatesWithReadWriteProtectionDoNotMatch)
{
    //! Create
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic");
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");

    PropertyPolicy pub_property_policy, sub_property_policy;

    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.plugin",
            "builtin.PKI-DH"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/othercacert.pem"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/othersubcert.pem"));
    sub_property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/othersubkey.pem"));
    fill_access(sub_property_policy, "governance_allow_unauth_all_disabled_read_write_enabled_other_ca.smime",
            "permissions_helloworld_securehelloworld_other_ca.smime", "othercacert.pem");
    fill_crypto(sub_property_policy);

    reader.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(sub_property_policy).init();

    ASSERT_TRUE(reader.isInitialized());

    fill_pub_auth(pub_property_policy);
    fill_access(pub_property_policy, "governance_allow_unauth_all_disabled_read_write_enabled.smime",
            "permissions_helloworld_securehelloworld.smime");
    fill_crypto(pub_property_policy);

    writer.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).
            property_policy(pub_property_policy).init();

    ASSERT_TRUE(writer.isInitialized());

    //! Wait for the authorization to fail (~15secs)
    writer.wait_unauthorized();

    //! Wait some time afterwards (this will time out)
    writer.wait_discovery(std::chrono::seconds(1));

    //! check that the writer does not match the reader because of
    //! having read and write protection enabled
    //! despite allow_unauthenticated_participants is enabled
    ASSERT_FALSE(writer.is_matched());
}

// Regresion test for redmine issue 20166
TEST(Security, InANonSecureParticipantWithTwoSecureParticipantScenario_TheTwoSecureParticipantsCorrectlyCommunicate)
{
    // Create
    PubSubReader<HelloWorldPubSubType> non_secure_reader("HelloWorldTopic");
    PubSubReader<HelloWorldPubSubType> secure_reader("HelloWorldTopic");
    PubSubWriter<HelloWorldPubSubType> secure_writer("HelloWorldTopic");

    // Configure security
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(secure_reader, secure_writer, governance_file, permissions_file);

    secure_writer.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).init();

    ASSERT_TRUE(secure_writer.isInitialized());

    non_secure_reader.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).init();

    ASSERT_TRUE(non_secure_reader.isInitialized());

    secure_reader.history_depth(10).
            reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS).init();

    ASSERT_TRUE(secure_reader.isInitialized());

    // Wait for the authorization
    secure_reader.wait_authorized();
    secure_writer.wait_authorized();

    // Wait for discovery
    secure_writer.wait_discovery(std::chrono::seconds(5));
    secure_reader.wait_discovery(std::chrono::seconds(5));

    // Data is correctly sent and received
    auto data = default_helloworld_data_generator();

    secure_reader.startReception(data);

    secure_writer.send(data);

    // In this test all data should be sent.
    ASSERT_TRUE(data.empty());

    secure_reader.block_for_all();
    EXPECT_EQ(non_secure_reader.getReceivedCount(), 0u);
}

// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}

// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt_large_data_only)
// *INDENT-ON*
{
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    // Use a topic name that matches the governance rule for enable_discovery_enable_access_encrypt
    std::string topic_name =
            "Security/Security_SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt/large_data_"
            + std::to_string(GET_PID());
    PubSubReader<Data1mbPubSubType> reader_large_data(topic_name);
    PubSubWriter<Data1mbPubSubType> writer_large_data(topic_name);
    SecurityPlugins_Permissions_validation_ok_large_data(reader_large_data,
            writer_large_data, governance_file, reliability_);
}

// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}



// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}

// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}



// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}



// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}



// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsDisableDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_disable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessEncrypt_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessNone_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryDisableAccessSign_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_disable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessNone_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_encrypt)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_none)
// *INDENT-ON*
{
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_disable_discovery_enable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_disable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}


// *INDENT-OFF*
TEST_P(Security, SecurityPlugins_PermissionsSignDiscoveryEnableAccessSign_validation_ok_enable_discovery_disable_access_sign)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_sign_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_common(reader, writer, governance_file, reliability_);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_none_large)
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");
    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_encrypt_large)
// *INDENT-ON*
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessNone_validation_ok_enable_discovery_enable_access_sign_large)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_none.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_none_large)
// *INDENT-ON*
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_encrypt_large)
// *INDENT-ON*
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessEncrypt_validation_ok_enable_discovery_enable_access_sign_large)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_encrypt.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_none_large)
// *INDENT-ON*
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_encrypt_large)
// *INDENT-ON*
{
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}

// *INDENT-OFF*
TEST(Security, SecurityPlugins_PermissionsEnableDiscoveryEnableAccessSign_validation_ok_enable_discovery_enable_access_sign_large)
// *INDENT-ON*
{
    FASTDDS_TODO_BEFORE(3, 7, "SIGN protection is not working when combined with other protection kinds");
    GTEST_SKIP() << "SIGN protection is not working when combined with other protection kinds";
    PubSubReader<Data1mbPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<Data1mbPubSubType> writer(TEST_TOPIC_NAME);
    std::string governance_file("governance_enable_discovery_enable_access_sign.smime");

    SecurityPlugins_Permissions_validation_ok_large_data(reader, writer, governance_file);
}


TEST(Security, MaliciousHeartbeatIgnore)
{
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_MaliciousHeartbeatIgnore");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_MaliciousHeartbeatIgnore");

    struct MaliciousHeartbeat
    {
        std::array<char, 4> rtps_id{{'R', 'T', 'P', 'S'}};
        std::array<uint8_t, 2> protocol_version{{2, 3}};
        std::array<uint8_t, 2> vendor_id{{0x01, 0x0F}};
        GuidPrefix_t sender_prefix;

        uint8_t submessage_id = 0x07;
#if FASTDDS_IS_BIG_ENDIAN_TARGET
        uint8_t flags = 0;
#else
        uint8_t flags = 0x01;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
        uint16_t submessage_length = 4 + 4 + 8 + 8 + 4;
        EntityId_t reader_id{};
        EntityId_t writer_id{};
        SequenceNumber_t first_sn{};
        SequenceNumber_t last_sn{};
        int32_t count = 0;
    };

    // Set custom transport on both participants
    auto transport = std::make_shared<test_UDPv4TransportDescriptor>();
    std::atomic<bool> avoid_sec_submessages{false};
    transport->sub_messages_filter_ = [&avoid_sec_submessages](CDRMessage_t& msg) -> bool
            {
                return avoid_sec_submessages.load() && (0x30 == (msg.buffer[msg.pos] & 0xF0));
            };

    UDPMessageSender fake_msg_sender;

    writer.disable_builtin_transport().add_user_transport_to_pparams(transport);
    reader.disable_builtin_transport().add_user_transport_to_pparams(transport);

    // Set custom reader locator so we can send malicious data to a known location
    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = 7000;
    reader.add_to_unicast_locator_list("127.0.0.1", 7000);

    // Set common QoS
    reader.history_depth(10).reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);

    // Configure security
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);

    // Initialize and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_discovery();
    writer.wait_discovery();

    // Disable secure submessages and send data
    avoid_sec_submessages.store(true);
    auto data = default_helloworld_data_generator();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());

    // Send malicious heartbeat
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousHeartbeat hb{};
        hb.sender_prefix = writer_guid.guidPrefix;
        hb.writer_id = writer_guid.entityId;
        hb.reader_id = EntityId_t::unknown();
        hb.first_sn.low = 100;
        hb.last_sn.low = 100;
        hb.count = 100;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(hb));
        msg.init(reinterpret_cast<octet*>(&hb), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Enable secure submessages
    avoid_sec_submessages.store(false);
    // Block reader until reception finished or timeout.
    reader.block_for_all();
}

struct MaliciousEntityRemoval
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
            uint8_t flags = 0x02;
#else
            uint8_t flags = 0x03;
#endif  // FASTDDS_IS_BIG_ENDIAN_TARGET
            uint16_t submessage_length = 2 + 2 + 4 + 4 + 8;
            uint16_t extra_flags = 0;
            uint16_t octets_to_inline_qos = 4 + 4 + 8;
            EntityId_t reader_id{};
            EntityId_t writer_id{};
            SequenceNumber_t sn{};
        };

        struct InlineQos
        {
            struct KeyHash
            {
                uint16_t pid = 0x0070;  // PID_KEY_HASH
                uint16_t plen = 16;
                GUID_t guid{};
            };

            struct StatusInfo
            {
                uint16_t pid = 0x0071;  // PID_STATUS_INFO
                uint16_t plen = 4;
                uint8_t flags[4] = { 0x00, 0x00, 0x00, 0x03 };
            };

            struct Sentinel
            {
                uint16_t pid = 0x0001;  // PID_SENTINEL
                uint16_t plen = 0;
            };

            KeyHash hash;
            StatusInfo status;
            Sentinel sentinel;
        };

        Header header;
        InlineQos inline_qos;
    }
    data;
};

TEST_P(Security, MaliciousParticipantRemovalIgnore)
{
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_MaliciousParticipantRemovalIgnore");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_MaliciousParticipantRemovalIgnore");

    // Set common QoS
    reader.history_depth(10).reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastrtps::RELIABLE_RELIABILITY_QOS);

    // Configure security
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);

    // Initialize and wait for authorization and discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_authorized();
    writer.wait_authorized();
    reader.wait_discovery();
    writer.wait_discovery();

    // Send fake DATA(p[UD])
    UDPMessageSender fake_msg_sender;
    {
        auto writer_guid = writer.datawriter_guid();
        auto participant_guid = writer.participant_guid();
        auto domain_id = static_cast<uint32_t>(GET_PID() % 230);

        MaliciousEntityRemoval packet{};
        packet.sender_prefix = writer_guid.guidPrefix;
        packet.data.header.submessage_length += sizeof(packet.data.inline_qos);
        packet.data.header.writer_id = c_EntityId_SPDPWriter;
        packet.data.header.reader_id = c_EntityId_SPDPReader;
        packet.data.header.sn.low = 100;
        packet.data.inline_qos.hash.guid = participant_guid;

        Locator_t mcast_locator;
        ASSERT_TRUE(IPLocator::setIPv4(mcast_locator, "239.255.0.1"));
        mcast_locator.port = 7400 + 250 * domain_id;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(packet));
        msg.init(reinterpret_cast<octet*>(&packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, mcast_locator);
    }

    EXPECT_FALSE(reader.wait_participant_undiscovery(std::chrono::seconds(1)));

    auto data = default_helloworld_data_generator();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());
    reader.block_for_all();
}

/**
 * Changes a parameter of a forged DATA(p).
 *
 * @param pid Parameter id.
 * @param value Parameter value, which can be changed in place.
 * @param length Length of the parameter value.
 * @param little_endian Whether the parameter value is little endian.
 * @return Whether the parameter was changed.
 */
using DataPParameterForger = std::function<bool (uint16_t pid, octet* value, uint16_t length, bool little_endian)>;

static void write_forged_u32(
        octet* p,
        uint32_t value,
        bool little_endian)
{
    for (size_t i = 0; i < 4; ++i)
    {
        p[little_endian ? i : 3 - i] = static_cast<octet>((value >> (8 * i)) & 0xFF);
    }
}

static uint32_t read_forged_u32(
        const octet* p,
        bool little_endian)
{
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i)
    {
        value |= static_cast<uint32_t>(p[little_endian ? i : 3 - i]) << (8 * i);
    }
    return value;
}

/**
 * Forges the permissions token, so its permissions CA does not match the one of the target participant.
 */
static bool forge_permissions_token(
        uint16_t pid,
        octet* value,
        uint16_t length,
        bool)
{
    if (0x1002 != pid)  // PID_PERMISSIONS_TOKEN
    {
        return false;
    }

    // Change a character of the value of the dds.perm_ca.sn property, which follows its name
    static const std::string name("dds.perm_ca.sn");
    octet* const end = value + length;
    octet* it = std::search(value, end, name.begin(), name.end());
    if (end == it)
    {
        return false;
    }
    for (it += name.size(); it + 4 <= end; ++it)
    {
        if (std::all_of(it, it + 4, [](octet c)
                {
                    return 0 != std::isprint(c);
                }))
        {
            *it = ('X' == *it) ? 'Y' : 'X';
            return true;
        }
    }
    return false;
}

/**
 * Forges the builtin endpoint set, removing the endpoints used to exchange the cryptographic keys.
 */
static bool forge_builtin_endpoints(
        uint16_t pid,
        octet* value,
        uint16_t length,
        bool little_endian)
{
    if (0x0058 != pid || length < 4)  // PID_BUILTIN_ENDPOINT_SET
    {
        return false;
    }

    // BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_WRITER and _READER
    const uint32_t volatile_message_secure_endpoints = (1u << 24) | (1u << 25);
    write_forged_u32(value, read_forged_u32(value, little_endian) & ~volatile_message_secure_endpoints, little_endian);
    return true;
}

/**
 * Forges the fields of the proof of concept of the advisory: infinite lease duration and empty security info.
 */
static bool forge_advisory_fields(
        uint16_t pid,
        octet* value,
        uint16_t length,
        bool little_endian)
{
    if (0x0002 == pid && 8 <= length)  // PID_PARTICIPANT_LEASE_DURATION
    {
        write_forged_u32(value, 0x7FFFFFFF, little_endian);
        write_forged_u32(value + 4, 0xFFFFFFFF, little_endian);
        return true;
    }
    if (0x1005 == pid && 8 <= length)  // PID_PARTICIPANT_SECURITY_INFO
    {
        std::fill(value, value + 8, octet(0));
        return true;
    }
    return false;
}

/**
 * Helper for the regression tests of GHSA-q598-ch9w-xg3c.
 *
 * An unauthenticated attacker replays, through the plain SPDP, the DATA(p) of the victim participant with its
 * locators redirected to a port where nobody listens, before the victim is discovered by the target participant.
 * The victim participant is then created again, with the same GUID.
 *
 * @param victim Entity whose participant GUID is pre-empted by the attacker.
 * @param target Entity whose participant receives the forged DATA(p).
 * @param target_starts_handshake Expected authentication handshake role of the target participant.
 * @param forge_parameter Changes other parameters of the forged DATA(p), if given.
 */
template<typename Victim, typename Target>
void preempt_participant_guid(
        Victim& victim,
        Target& target,
        bool target_starts_handshake,
        const DataPParameterForger& forge_parameter = nullptr)
{
    // Port where nobody listens, used to redirect the locators of the forged DATA(p)
    static constexpr uint32_t unused_port = 1;

    // State shared with the transports, which outlive this function
    struct AttackState
    {
        std::mutex data_p_mutex;
        std::vector<octet> data_p;
        std::vector<octet> target_data_p;
        std::atomic<bool> sent_to_forged_locators{false};
        std::atomic<bool> hold_victim_announcements{false};
    };
    auto state = std::make_shared<AttackState>();

    // Capture the first DATA(p) sent by the victim participant, and hold its announcements when requested
    auto victim_transport = std::make_shared<test_UDPv4TransportDescriptor>();
    victim_transport->drop_builtin_data_messages_filter_ = [state](CDRMessage_t& msg) -> bool
            {
                // The transport calls this on DATA submessages from builtin writers, with msg.pos at the start of the
                // submessage body: extra flags (2), octets to inline qos (2), reader id (4), writer id (4)
                EntityId_t writer_id;
                memcpy(writer_id.value, &msg.buffer[msg.pos + 8], writer_id.size);
                if (c_EntityId_SPDPWriter == writer_id)
                {
                    std::lock_guard<std::mutex> guard(state->data_p_mutex);
                    if (state->data_p.empty())
                    {
                        state->data_p.assign(msg.buffer, msg.buffer + msg.length);
                    }
                    return state->hold_victim_announcements && !state->sent_to_forged_locators;
                }
                return false;
            };

    auto read_u16 = [](const octet* p, bool little_endian) -> uint16_t
            {
                return little_endian ?
                       static_cast<uint16_t>(p[0] | (p[1] << 8)) :
                       static_cast<uint16_t>((p[0] << 8) | p[1]);
            };
    auto read_u32 = [](const octet* p, bool little_endian) -> uint32_t
            {
                uint32_t value = 0;
                for (size_t i = 0; i < 4; ++i)
                {
                    value |= static_cast<uint32_t>(p[little_endian ? i : 3 - i]) << (8 * i);
                }
                return value;
            };
    auto write_u32 = [](octet* p, uint32_t value, bool little_endian)
            {
                for (size_t i = 0; i < 4; ++i)
                {
                    p[little_endian ? i : 3 - i] = static_cast<octet>((value >> (8 * i)) & 0xFF);
                }
            };

    // Call visit on each parameter of the DATA(p) in an RTPS message
    auto visit_data_p_parameters = [&read_u16](std::vector<octet>& message, const DataPParameterForger& visit)
            {
                size_t pos = RTPSMESSAGE_HEADER_SIZE;
                while (pos + RTPSMESSAGE_SUBMESSAGEHEADER_SIZE <= message.size())
                {
                    const octet submessage_id = message[pos];
                    const octet flags = message[pos + 1];
                    const bool little_endian = (flags & 0x01) != 0;
                    const uint16_t submessage_length = read_u16(&message[pos + 2], little_endian);
                    const size_t body = pos + RTPSMESSAGE_SUBMESSAGEHEADER_SIZE;
                    const size_t end = (0 == submessage_length) ? message.size() : body + submessage_length;
                    if (end > message.size())
                    {
                        break;
                    }

                    // DATA submessage with serialized payload
                    if (0x15 == submessage_id && 0 != (flags & 0x04))
                    {
                        size_t param = body + 4 + read_u16(&message[body + 2], little_endian);

                        // Skip inline QoS
                        if (0 != (flags & 0x02))
                        {
                            while (param + 4 <= end && 0x0001 != read_u16(&message[param], little_endian))
                            {
                                param += 4 + read_u16(&message[param + 2], little_endian);
                            }
                            param += 4;
                        }

                        // Serialized payload: encapsulation (PL_CDR_BE = 0x0002, PL_CDR_LE = 0x0003) and parameters
                        const bool payload_little_endian = (0x03 == message[param + 1]);
                        param += 4;
                        while (param + 4 <= end)
                        {
                            const uint16_t pid = read_u16(&message[param], payload_little_endian);
                            const uint16_t plen = read_u16(&message[param + 2], payload_little_endian);
                            if (0x0001 == pid)  // PID_SENTINEL
                            {
                                break;
                            }
                            if (param + 4 + plen <= end)
                            {
                                visit(pid, &message[param + 4], plen, payload_little_endian);
                            }
                            param += 4 + plen;
                        }
                    }

                    pos = end;
                }
            };

    // Redirect the port of all the locators of the DATA(p) in an RTPS message, and forge its other parameters.
    // Returns the number of locators redirected, and adds the number of other parameters forged to forged_parameters.
    auto redirect_locators = [&](std::vector<octet>& message, uint32_t port, size_t& forged_parameters) -> size_t
            {
                size_t redirected = 0;
                visit_data_p_parameters(message, [&](uint16_t pid, octet* value, uint16_t length, bool little_endian)
                        {
                            // PID_DEFAULT_UNICAST_LOCATOR, PID_METATRAFFIC_UNICAST_LOCATOR,
                            // PID_METATRAFFIC_MULTICAST_LOCATOR, PID_DEFAULT_MULTICAST_LOCATOR
                            // Locator: kind (4), port (4), address (16)
                            if ((0x0031 == pid || 0x0032 == pid || 0x0033 == pid || 0x0048 == pid) && 24 <= length)
                            {
                                write_u32(value + 4, port, little_endian);
                                ++redirected;
                            }
                            else if (forge_parameter && forge_parameter(pid, value, length, little_endian))
                            {
                                ++forged_parameters;
                            }
                            return true;
                        });
                return redirected;
            };

    // UDPv4 metatraffic unicast locators of the DATA(p) in an RTPS message
    auto metatraffic_unicast_locators = [&](std::vector<octet> message) -> std::vector<Locator_t>
            {
                std::vector<Locator_t> locators;
                visit_data_p_parameters(message, [&](uint16_t pid, octet* value, uint16_t length, bool little_endian)
                        {
                            // PID_METATRAFFIC_UNICAST_LOCATOR. Locator: kind (4), port (4), address (16)
                            if (0x0032 == pid && 24 <= length &&
                            LOCATOR_KIND_UDPv4 == static_cast<int32_t>(read_u32(value, little_endian)))
                            {
                                Locator_t locator;
                                locator.kind = LOCATOR_KIND_UDPv4;
                                locator.port = read_u32(value + 4, little_endian);
                                memcpy(locator.address, value + 8, sizeof(locator.address));
                                locators.push_back(locator);
                            }
                            return true;
                        });
                return locators;
            };

    // Fixed prefix, so the victim participant gets the same GUID every time it is created
    GuidPrefix_t requested_prefix;
    requested_prefix.value[0] = 0x01;
    requested_prefix.value[1] = 0x0f;
    requested_prefix.value[10] = 0xca;
    requested_prefix.value[11] = 0xfe;
    victim.guid_prefix(requested_prefix).disable_builtin_transport().add_user_transport_to_pparams(victim_transport);

    // Create the victim participant alone, to know its GUID and capture its DATA(p)
    victim.init();
    ASSERT_TRUE(victim.isInitialized());
    const GUID_t victim_participant_guid = victim.participant_guid();

    std::vector<octet> forged_data_p;
    for (size_t i = 0; i < 50 && forged_data_p.empty(); ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::lock_guard<std::mutex> guard(state->data_p_mutex);
        forged_data_p = state->data_p;
    }
    victim.destroy();
    ASSERT_FALSE(forged_data_p.empty());
    size_t forged_parameters = 0;
    ASSERT_LT(0u, redirect_locators(forged_data_p, unused_port, forged_parameters));
    ASSERT_TRUE(!forge_parameter || 0u < forged_parameters);

    // Create the target participant, which has never discovered the victim participant.
    // Detect when it sends anything to the redirected locators, which proves it stored the forged DATA(p).
    auto target_transport = std::make_shared<test_UDPv4TransportDescriptor>();
    target_transport->locator_filter_ = [state](const Locator_t& destination) -> bool
            {
                if (unused_port == destination.port)
                {
                    state->sent_to_forged_locators = true;
                }
                return false;
            };
    // Capture the first DATA(p) sent by the target participant, to know its metatraffic unicast locators
    target_transport->drop_builtin_data_messages_filter_ = [state](CDRMessage_t& msg) -> bool
            {
                EntityId_t writer_id;
                memcpy(writer_id.value, &msg.buffer[msg.pos + 8], writer_id.size);
                if (c_EntityId_SPDPWriter == writer_id)
                {
                    std::lock_guard<std::mutex> guard(state->data_p_mutex);
                    if (state->target_data_p.empty())
                    {
                        state->target_data_p.assign(msg.buffer, msg.buffer + msg.length);
                    }
                }
                return false;
            };
    target.disable_builtin_transport().add_user_transport_to_pparams(target_transport).init();
    ASSERT_TRUE(target.isInitialized());

    // PKI-DH: the participant with the lower key starts the handshake
    ASSERT_EQ(target_starts_handshake, target.participant_guid() < victim_participant_guid);

    std::vector<octet> target_data_p;
    for (size_t i = 0; i < 50 && target_data_p.empty(); ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::lock_guard<std::mutex> guard(state->data_p_mutex);
        target_data_p = state->target_data_p;
    }
    ASSERT_FALSE(target_data_p.empty());
    const std::vector<Locator_t> target_locators = metatraffic_unicast_locators(target_data_p);
    ASSERT_FALSE(target_locators.empty());

    // Send the forged DATA(p) to the target participant through the plain SPDP: to its metatraffic unicast locators,
    // and to the SPDP multicast locator, which UDPMessageSender cannot reach on every platform (e.g. macOS)
    UDPMessageSender fake_msg_sender;
    auto domain_id = static_cast<uint32_t>(GET_PID() % 230);

    Locator_t mcast_locator;
    ASSERT_TRUE(IPLocator::setIPv4(mcast_locator, "239.255.0.1"));
    mcast_locator.port = 7400 + 250 * domain_id;

    CDRMessage_t msg(0);
    uint32_t msg_len = static_cast<uint32_t>(forged_data_p.size());
    msg.init(forged_data_p.data(), msg_len);
    msg.length = msg_len;
    msg.pos = msg_len;

    if (!target_starts_handshake)
    {
        // The target waits for the handshake request of the victim, so it only sends something to the forged locators
        // when replying to it. Create the victim participant again, with the same GUID, holding its announcements
        // until then, so the target cannot know its actual locators before.
        state->hold_victim_announcements = true;
        victim.init();
        ASSERT_TRUE(victim.isInitialized());
        ASSERT_EQ(victim_participant_guid, victim.participant_guid());
    }

    // Send the forged DATA(p) until the target sends something to the forged locators, which proves it was stored
    for (size_t i = 0; i < 100 && !state->sent_to_forged_locators; ++i)
    {
        fake_msg_sender.send(msg, mcast_locator);
        for (const Locator_t& target_locator : target_locators)
        {
            fake_msg_sender.send(msg, target_locator);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    ASSERT_TRUE(state->sent_to_forged_locators);

    if (target_starts_handshake)
    {
        // Create the victim participant again, with the same GUID
        victim.init();
        ASSERT_TRUE(victim.isInitialized());
        ASSERT_EQ(victim_participant_guid, victim.participant_guid());
    }
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c.
 *
 * After the attack done by preempt_participant_guid, the victim participant must still be authenticated by the target
 * participant, and both must communicate.
 *
 * @param reader_is_victim Whether the victim participant is the one of the reader, instead of the one of the writer.
 * @param target_starts_handshake Expected authentication handshake role of the target participant.
 * @param forge_parameter Changes other parameters of the forged DATA(p), if given.
 */
static void run_participant_guid_preemption_test(
        bool reader_is_victim,
        bool target_starts_handshake,
        const DataPParameterForger& forge_parameter = nullptr)
{
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_MaliciousParticipantGuidPreemptionIgnore");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_MaliciousParticipantGuidPreemptionIgnore");

    // Set common QoS
    reader.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    // Configure security
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);

    if (reader_is_victim)
    {
        ASSERT_NO_FATAL_FAILURE(preempt_participant_guid(reader, writer, target_starts_handshake, forge_parameter));
    }
    else
    {
        ASSERT_NO_FATAL_FAILURE(preempt_participant_guid(writer, reader, target_starts_handshake, forge_parameter));
    }

    // The victim participant should be authenticated and discovered by the target participant
    ASSERT_TRUE(reader.wait_participant_discovery(1, std::chrono::seconds(10)));
    reader.wait_discovery(std::chrono::seconds(10));
    ASSERT_EQ(1u, reader.get_matched());
    writer.wait_discovery(std::chrono::seconds(10));
    ASSERT_EQ(1u, writer.get_matched());

    auto data = default_helloworld_data_generator();
    const size_t expected_samples = data.size();
    reader.startReception(data);
    writer.send(data);
    ASSERT_TRUE(data.empty());
    ASSERT_EQ(expected_samples, reader.block_for_all(std::chrono::seconds(10)));
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c, where the target participant starts the authentication handshake, and sends
 * its handshake requests to the forged locators.
 */
TEST(Security, MaliciousParticipantGuidPreemptionIgnore_TargetStartsHandshake)
{
    // With the certificates used, the reader participant has the lower key
    run_participant_guid_preemption_test(false, true);
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c, where the victim participant starts the authentication handshake, and the
 * target participant sends its handshake replies to the forged locators.
 */
TEST(Security, MaliciousParticipantGuidPreemptionIgnore_VictimStartsHandshake)
{
    // With the certificates used, the reader participant has the lower key
    run_participant_guid_preemption_test(true, false);
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c, where the forged DATA(p) also has a permissions token the target participant
 * does not accept, and the target participant starts the authentication handshake.
 * Only the data authenticated by the handshake must be used to authorize the victim participant.
 */
TEST(Security, MaliciousParticipantGuidPreemptionIgnore_ForgedPermissionsToken_TargetStartsHandshake)
{
    run_participant_guid_preemption_test(false, true, forge_permissions_token);
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c, where the forged DATA(p) also has a permissions token the target participant
 * does not accept, and the victim participant starts the authentication handshake.
 * Only the data authenticated by the handshake must be used to authorize the victim participant.
 */
TEST(Security, MaliciousParticipantGuidPreemptionIgnore_ForgedPermissionsToken_VictimStartsHandshake)
{
    run_participant_guid_preemption_test(true, false, forge_permissions_token);
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c, where the forged DATA(p) also lacks the builtin endpoints used to exchange
 * the cryptographic keys.
 * Only the data authenticated by the handshake must be used to match the builtin endpoints of the victim participant.
 */
TEST(Security, MaliciousParticipantGuidPreemptionIgnore_ForgedBuiltinEndpoints)
{
    run_participant_guid_preemption_test(false, true, forge_builtin_endpoints);
}

/**
 * Regression test for GHSA-q598-ch9w-xg3c, where the forged DATA(p) also has the fields of the proof of concept of the
 * advisory: infinite lease duration and empty security info.
 */
TEST(Security, MaliciousParticipantGuidPreemptionIgnore_AdvisoryFields)
{
    run_participant_guid_preemption_test(true, false, forge_advisory_fields);
}

TEST_P(Security, MaliciousUnprotectedWriterRemovalIgnore)
{
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_MaliciousUnprotectedWriterRemovalIgnore");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_MaliciousUnprotectedWriterRemovalIgnore");

    // Set common QoS
    reader.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    Locator_t reader_locator;
    ASSERT_TRUE(IPLocator::setIPv4(reader_locator, "127.0.0.1"));
    reader_locator.port = global_port;
    reader.add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .add_to_metatraffic_multicast_locator_list("239.255.0.1", 0);

    // Configure security
    const std::string governance_file("governance_disable_rtps_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);

    // Initialize and wait for authorization and discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_authorized();
    writer.wait_authorized();
    reader.wait_discovery();
    writer.wait_discovery();

    // Send a fake removal of the writer
    UDPMessageSender fake_msg_sender;
    {
        auto writer_guid = writer.datawriter_guid();

        MaliciousEntityRemoval packet{};
        packet.sender_prefix = writer_guid.guidPrefix;
        packet.data.header.submessage_length += sizeof(packet.data.inline_qos);
        packet.data.header.writer_id = c_EntityId_SEDPPubWriter;
        packet.data.header.reader_id = c_EntityId_SEDPPubReader;
        packet.data.header.sn.low = 1;
        packet.data.inline_qos.hash.guid = writer_guid;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(packet));
        msg.init(reinterpret_cast<octet*>(&packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, reader_locator);
    }

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(reader.get_matched(), 1u);
}

TEST_P(Security, MaliciousUnprotectedReaderRemovalIgnore)
{
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_MaliciousUnprotectedReaderRemovalIgnore");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_MaliciousUnprotectedReaderRemovalIgnore");

    // Set common QoS
    reader.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);
    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS);

    Locator_t writer_locator;
    ASSERT_TRUE(IPLocator::setIPv4(writer_locator, "127.0.0.1"));
    writer_locator.port = global_port;
    writer.add_to_metatraffic_unicast_locator_list("127.0.0.1", global_port)
            .add_to_metatraffic_multicast_locator_list("239.255.0.1", 0);

    // Configure security
    const std::string governance_file("governance_disable_rtps_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);

    // Initialize and wait for authorization and discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_authorized();
    writer.wait_authorized();
    reader.wait_discovery();
    writer.wait_discovery();

    // Send a fake removal of the reader
    UDPMessageSender fake_msg_sender;
    {
        auto reader_guid = reader.datareader_guid();

        MaliciousEntityRemoval packet{};
        packet.sender_prefix = reader_guid.guidPrefix;
        packet.data.header.submessage_length += sizeof(packet.data.inline_qos);
        packet.data.header.writer_id = c_EntityId_SEDPSubWriter;
        packet.data.header.reader_id = c_EntityId_SEDPSubReader;
        packet.data.header.sn.low = 1;
        packet.data.inline_qos.hash.guid = reader_guid;

        CDRMessage_t msg(0);
        uint32_t msg_len = static_cast<uint32_t>(sizeof(packet));
        msg.init(reinterpret_cast<octet*>(&packet), msg_len);
        msg.length = msg_len;
        msg.pos = msg_len;
        fake_msg_sender.send(msg, writer_locator);
    }

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_EQ(writer.get_matched(), 1u);
}

TEST(Security, ValidateAuthenticationHandshakePropertiesParsing)
{
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    PropertyPolicy property_policy;

    fill_sub_auth(property_policy);
    fill_crypto(property_policy);

    // max_handshake_requests out of bounds
    property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.max_handshake_requests",
            "0"));

    writer.property_policy(property_policy).init();

    // Writer creation should fail
    ASSERT_FALSE(writer.isInitialized());

    writer.destroy();

    property_policy.properties().pop_back();

    // initial_handshake_resend_period out of bounds
    property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.initial_handshake_resend_period",
            "-200"));

    writer.property_policy(property_policy).init();

    // Writer creation should fail
    ASSERT_FALSE(writer.isInitialized());

    writer.destroy();

    property_policy.properties().pop_back();

    // handshake_resend_period_gain out of bounds
    property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.handshake_resend_period_gain",
            "0.5"));

    writer.property_policy(property_policy).init();

    // Writer creation should fail
    ASSERT_FALSE(writer.isInitialized());

    writer.destroy();

    property_policy.properties().pop_back();

    property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.max_handshake_requests",
            "5"));
    property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.initial_handshake_resend_period",
            "200"));
    property_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.handshake_resend_period_gain",
            "1.75"));

    writer.property_policy(property_policy).init();

    // Writer should correctly initialize
    ASSERT_TRUE(writer.isInitialized());
}

TEST(Security, ValidateAuthenticationHandshakeProperties)
{
    // Create
    PubSubReader<HelloWorldPubSubType> reader(TEST_TOPIC_NAME);
    PubSubWriter<HelloWorldPubSubType> writer(TEST_TOPIC_NAME);

    PropertyPolicy property_policy;
    std::string xml_file = "auth_handshake_props_profile.xml";
    std::string profile_name = "auth_handshake_props";

    // Set a configuration that makes participant authentication
    // to be performed quickly so that we receive handshake
    // in 0.15 secs approx
    writer.set_xml_filename(xml_file);
    writer.set_participant_profile(profile_name);

    reader.set_xml_filename(xml_file);
    reader.set_participant_profile(profile_name);

    reader.init();
    ASSERT_TRUE(reader.isInitialized());

    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    // If the settings were correctly applied
    // we expect to be authorized in less than 0.5 seconds
    // In reality, this time could be 0.2 perfectly,
    // but some padding is left because of the ci
    // or slower platforms
    std::chrono::duration<double, std::milli> max_time(500);
    auto t0 = std::chrono::steady_clock::now();
    reader.wait_authorized();
    auto auth_elapsed_time = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0);

    // Both should be authorized
    writer.wait_authorized();

    ASSERT_TRUE(auth_elapsed_time < max_time);
}

// Regression test for Redmine issue #20181
// Two simple secure participants with tcp transport and initial peers must match.
// It basically tests that the PDPSecurityInitiatorListener
// in PDPSimple answers back with the proxy data.
TEST(Security, security_with_initial_peers_over_tcpv4_correctly_behaves)
{
    // Create
    PubSubWriter<HelloWorldPubSubType> tcp_client("HelloWorldTopic_TCP");
    PubSubReader<HelloWorldPubSubType> tcp_server("HelloWorldTopic_TCP");

    // Search for a valid WAN address
    LocatorList_t all_locators;
    Locator_t wan_locator;
    IPFinder::getIP4Address(&all_locators);

    for (auto& locator : all_locators)
    {
        if (!IPLocator::isLocal(locator))
        {
            wan_locator = locator;
            break;
        }
    }

    uint16_t server_listening_port = 11810;
    wan_locator.port = server_listening_port;
    wan_locator.kind = LOCATOR_KIND_TCPv4;

    auto tcp_client_transport_descriptor = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    LocatorList_t initial_peers;
    initial_peers.push_back(wan_locator);
    tcp_client.disable_builtin_transport()
            .add_user_transport_to_pparams(tcp_client_transport_descriptor)
            .initial_peers(initial_peers);

    auto tcp_server_transport_descriptor = std::make_shared<eprosima::fastdds::rtps::TCPv4TransportDescriptor>();
    tcp_server_transport_descriptor->listening_ports.push_back(server_listening_port);
    IPLocator::copyIPv4(wan_locator, tcp_server_transport_descriptor->wan_addr);

    std::cout << "SETTING WAN address to " <<  wan_locator << std::endl;

    tcp_server.disable_builtin_transport()
            .add_user_transport_to_pparams(tcp_server_transport_descriptor);

    // Configure security
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    CommonPermissionsConfigure(tcp_server, tcp_client, governance_file, permissions_file);

    tcp_server.init();
    tcp_client.init();

    ASSERT_TRUE(tcp_server.isInitialized());
    ASSERT_TRUE(tcp_client.isInitialized());

    tcp_server.wait_authorized();
    tcp_client.wait_authorized();

    tcp_server.wait_discovery();
    tcp_client.wait_discovery();

    ASSERT_TRUE(tcp_server.is_matched());
    ASSERT_TRUE(tcp_client.is_matched());

    auto data = default_helloworld_data_generator();
    tcp_server.startReception(data);
    tcp_client.send(data);
    ASSERT_TRUE(data.empty());
    tcp_server.block_for_all(std::chrono::seconds(10));
}

// Regression test for Redmine issue #22033
// Authorized participants shall remove the changes from the
// participants secure stateless msgs pool
TEST(Security, participant_stateless_secure_writer_pool_change_is_removed_upon_participant_authentication)
{
    // Counter for log entries
    std::atomic<size_t>n_logs{};

    // Prepare Log module to check that no SECURITY errors are produced
    eprosima::fastdds::dds::Log::SetCategoryFilter(std::regex("SECURITY"));
    eprosima::fastdds::dds::Log::SetVerbosity(eprosima::fastdds::dds::Log::Kind::Error);
    eprosima::fastdds::dds::Log::RegisterConsumer(std::unique_ptr<eprosima::fastdds::dds::LogConsumer>(new TestConsumer(
                n_logs)));

    const size_t n_participants = 20;

    // Create 21 secure participants
    std::vector<std::shared_ptr<PubSubReader<HelloWorldPubSubType>>> participants;
    participants.reserve(n_participants + 1);

    for (size_t i = 0; i < n_participants + 1; ++i)
    {
        participants.emplace_back(std::make_shared<PubSubReader<HelloWorldPubSubType>>("HelloWorldTopic"));
        // Configure security
        const std::string governance_file("governance_helloworld_all_enable.smime");
        const std::string permissions_file("permissions_helloworld.smime");

        PropertyPolicy handshake_prop_policy;

        handshake_prop_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.max_handshake_requests",
                "10000000"));
        handshake_prop_policy.properties().emplace_back(Property(
                    "dds.sec.auth.builtin.PKI-DH.initial_handshake_resend_period",
                    "250"));
        handshake_prop_policy.properties().emplace_back(Property(
                    "dds.sec.auth.builtin.PKI-DH.handshake_resend_period_gain",
                    "1.0"));

        CommonPermissionsConfigureReader(*participants.back(), governance_file, permissions_file,
                handshake_prop_policy);

        // Init all except the latest one
        if (i != n_participants)
        {
            participants.back()->init();
            ASSERT_TRUE(participants.back()->isInitialized());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    // Wait for the first participant to authenticate the rest
    participants.front()->wait_authorized(std::chrono::seconds::zero(), n_participants - 1);

    // Init the last one
    participants.back()->init();
    ASSERT_TRUE(participants.back()->isInitialized());

    participants.front()->wait_authorized(std::chrono::seconds::zero(), n_participants);

    // No SECURITY error logs should have been produced
    eprosima::fastdds::dds::Log::Flush();
    EXPECT_EQ(0u, n_logs);
}

// Regression test for Redmine issue #22024
// OpenSSL assertion is not thrown when the library is abruptly finished.
TEST(Security, openssl_correctly_finishes)
{
    // Create
    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_openssl_is_correctly_finished");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_openssl_is_correctly_finished");

    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");

    CommonPermissionsConfigure(reader, writer, governance_file, permissions_file);

    reader.init();
    writer.init();

    ASSERT_TRUE(reader.isInitialized());
    ASSERT_TRUE(writer.isInitialized());

    std::this_thread::sleep_for(std::chrono::seconds(2));

    // Here we force the atexit function from openssl to be abruptly called
    // i.e in a disordered way
    // If OpenSSL is not correctly finished, a SIGSEGV will be thrown
    std::exit(0);
}

// Regression test for Redmine issue #19925
TEST(Security, legacy_token_algorithms_communicate)
{
    auto test_run = [](bool legacy_pub, bool legacy_sub) -> void
            {
                // Create
                PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_legacy_token_algorithms_communicate");
                PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_legacy_token_algorithms_communicate");
                const std::string governance_file("governance_helloworld_all_enable.smime");
                const std::string permissions_file("permissions_helloworld.smime");

                // Configure Writer
                {
                    PropertyPolicy extra_policy;
                    const char* value = legacy_pub ? "true" : "false";
                    auto& properties = extra_policy.properties();
                    properties.emplace_back(
                        "dds.sec.auth.builtin.PKI-DH.transmit_algorithms_as_legacy", value);
                    properties.emplace_back(
                        "dds.sec.access.builtin.Access-Permissions.transmit_algorithms_as_legacy", value);
                    CommonPermissionsConfigureWriter(writer, governance_file, permissions_file, extra_policy);
                }

                // Configure Reader
                {
                    PropertyPolicy extra_policy;
                    const char* value = legacy_sub ? "true" : "false";
                    auto& properties = extra_policy.properties();
                    properties.emplace_back(
                        "dds.sec.auth.builtin.PKI-DH.transmit_algorithms_as_legacy", value);
                    properties.emplace_back(
                        "dds.sec.access.builtin.Access-Permissions.transmit_algorithms_as_legacy", value);
                    CommonPermissionsConfigureReader(reader, governance_file, permissions_file, extra_policy);
                }

                // Initialize
                reader.reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).init();
                ASSERT_TRUE(reader.isInitialized());
                writer.reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).init();
                ASSERT_TRUE(writer.isInitialized());

                // Wait for discovery
                reader.wait_authorized();
                writer.wait_authorized();
                reader.wait_discovery();
                writer.wait_discovery();
                ASSERT_TRUE(reader.is_matched());
                ASSERT_TRUE(writer.is_matched());

                // Perform communication
                auto data = default_helloworld_data_generator(1);
                reader.startReception(data);
                writer.send(data);
                ASSERT_TRUE(data.empty());
                reader.block_for_all();
            };

    // Test all possible combinations
    test_run(false, false);
    test_run(false, true);
    test_run(true, false);
    test_run(true, true);
}

/**
 * This test is a regression test for Redmine issue #23043.
 * It replicates the behavior observed in the CI of DDS Router.
 * Test: tool.application.ddsrouter.compose.security_secure_trespassing
 */
TEST(Security, SerializationOfParticipantGenericMessageWhenAddingProperties)
{
    PubSubReader<HelloWorldPubSubType> reader("topic_1");
    PubSubWriter<HelloWorldPubSubType> writer("topic_1");

    PropertyPolicy property_policy;
    std::string xml_file = "security_bug_participant_generic_message.xml";
    std::string profile_name_1 = "secure_router";
    std::string profile_name_2 = "secure_local_pub1";

    writer.set_xml_filename(xml_file);
    writer.set_participant_profile(profile_name_2);

    reader.set_xml_filename(xml_file);
    reader.set_participant_profile(profile_name_1);

    reader.setManualTopicName("topic_1")
            .init();
    ASSERT_TRUE(reader.isInitialized());

    writer.setManualTopicName("topic_1")
            .init();
    ASSERT_TRUE(writer.isInitialized());

    // Both should be authorized
    reader.wait_authorized();
    writer.wait_authorized();
}

/**
 * This test is a regression test for Redmine issue #23431.
 * On validation failed, the participant generic message
 * shall be removed from the history and freed from the pool.
 */
TEST(Security, participant_stateless_secure_writer_pool_change_is_removed_upon_authentication_failure)
{
    // Counter for log entries
    std::atomic<size_t>n_logs{};

    // Prepare Log module to check that no SECURITY errors are produced
    eprosima::fastdds::dds::Log::SetCategoryFilter(std::regex("SECURITY"));
    eprosima::fastdds::dds::Log::SetVerbosity(eprosima::fastdds::dds::Log::Kind::Error);
    eprosima::fastdds::dds::Log::RegisterConsumer(std::unique_ptr<eprosima::fastdds::dds::LogConsumer>(new TestConsumer(
                n_logs)));

    const size_t n_participants = 100;
    const uint32_t known_unicast_port = 7350;

    // Configure security and handshake properties
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");

    PropertyPolicy handshake_prop_policy;

    // Set a configuration that fails the authentication fast
    handshake_prop_policy.properties().emplace_back(Property("dds.sec.auth.builtin.PKI-DH.max_handshake_requests",
            "10"));
    handshake_prop_policy.properties().emplace_back(Property(
                "dds.sec.auth.builtin.PKI-DH.initial_handshake_resend_period",
                "50"));

    // Create the main participant (pointee by the rest)
    PubSubWriter<HelloWorldPubSubType> main_participant("HelloWorldTopic");

    // Create 100 secure participants pointing to the main one
    // 100 is because of the history size for the participant stateless message writer
    std::vector<std::shared_ptr<PubSubReader<HelloWorldPubSubType>>> participants;
    participants.reserve(n_participants);

    // Create a test transport that will drop the participant stateless messages only
    auto test_transport = std::make_shared<test_UDPv4TransportDescriptor>();

    // Filter to drop participant stateless messages
    test_transport->drop_data_messages_filter_ = [](eprosima::fastrtps::rtps::CDRMessage_t& msg)
            -> bool
            {
                auto old_pos = msg.pos;

                // Jump to writer entity id
                msg.pos += 2 + 2 + 4;

                // Read writer entity id
                EntityId_t writer_entity_id;
                writer_entity_id = eprosima::fastdds::helpers::cdr_parse_entity_id(
                    (char*)&msg.buffer[msg.pos]);
                msg.pos = old_pos;

                if (writer_entity_id == eprosima::fastrtps::rtps::participant_stateless_message_writer_entity_id)
                {
                    // Drop the message if the message comes from participant generic message
                    return true;
                }

                return false;
            };

    // Configure the main participant security
    CommonPermissionsConfigureWriter(main_participant, governance_file, permissions_file, handshake_prop_policy);

    main_participant.disable_builtin_transport()
            .add_user_transport_to_pparams(test_transport)
            .add_to_metatraffic_unicast_locator_list("127.0.0.1", known_unicast_port)
            .init();
    ASSERT_TRUE(main_participant.isInitialized());

    // Set the initial peers for the rest of the participants
    // They will all point to the main participant
    LocatorList_t initial_peers;
    Locator_t main_participant_locator;
    main_participant_locator.kind = LOCATOR_KIND_UDPv4;
    main_participant_locator.port = known_unicast_port;
    IPLocator::setIPv4(main_participant_locator, "127.0.0.1");
    initial_peers.push_back(main_participant_locator);

    for (size_t i = 0; i < n_participants; ++i)
    {
        participants.emplace_back(std::make_shared<PubSubReader<HelloWorldPubSubType>>("HelloWorldTopic"));

        // Configure security for the new participant
        CommonPermissionsConfigureReader(*participants.back(), governance_file, permissions_file,
                handshake_prop_policy);

        // Init participant with the main participant as initial peer
        // and disable multicast so it does not try to discover noone else
        participants.back()->disable_multicast(static_cast<int32_t>(i + 1))
                .initial_peers(initial_peers)
                .init();

        ASSERT_TRUE(participants.back()->isInitialized());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // Wait for the main participant to fail authentication with the rest
    main_participant.wait_unauthorized(std::chrono::seconds::zero(), n_participants);

    // If the participant stateless messages history of the main participant is not correctly freed,
    // the main participant will fail creating a new participant stateless message for him
    auto failing_participant = std::make_shared<PubSubReader<HelloWorldPubSubType>>("HelloWorldTopic");
    CommonPermissionsConfigureReader(*failing_participant, governance_file, permissions_file, handshake_prop_policy);
    failing_participant->disable_multicast(static_cast<int32_t>(n_participants + 1))
            .initial_peers(initial_peers)
            .init();

    // Wait for the main participant to unauthorize the new one
    main_participant.wait_unauthorized(std::chrono::seconds::zero(), n_participants + 1);

    // In case logs are not flushed immediately, we wait a bit
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // No SECURITY error logs should have been produced
    eprosima::fastdds::dds::Log::Flush();
    EXPECT_EQ(0u, n_logs);
}

void blackbox_security_init()
{
    certs_path = std::getenv("CERTS_PATH");

    if (certs_path == nullptr)
    {
        std::cout << "Cannot get enviroment variable CERTS_PATH" << std::endl;
        exit(-1);
    }
}

/**
 * This test serves as a regression test for several security advisories related to malicious
 * datagrams received by a participant with security enabled.
 *
 * We should have a different test for each datagram, since each one could make the participant
 * crash, and if one of them does, the rest won't be executed.
 */
static void security_datagram_injection_on_reader_test(
        const std::string& topic_name,
        const char* datagram_file)
{
    using eprosima::fastdds::rtps::DatagramInjectionTransportDescriptor;
    using eprosima::fastdds::rtps::DatagramInjectionTransport;

    PubSubReader<HelloWorldPubSubType> reader(topic_name);

    // Configure security
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    PropertyPolicy extra_policy;
    CommonPermissionsConfigureReader(reader, governance_file, permissions_file, extra_policy);

    // Prepare datagram injection transport
    auto low_level_transport = std::make_shared<UDPv4TransportDescriptor>();
    auto transport = std::make_shared<DatagramInjectionTransportDescriptor>(low_level_transport);
    reader.disable_builtin_transport().add_user_transport_to_pparams(transport);

    // Initialize reader
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    auto receivers = transport->get_receivers();
    ASSERT_FALSE(receivers.empty());

    // Inject datagram
    DatagramInjectionTransport::deliver_datagram_from_file(receivers, datagram_file);

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));

    // Clean up
    reader.destroy();
}

/**
 * This test is a regression test for redmine issue #23831.
 */
TEST(Security, DatagramInjectionOnReader_23831)
{
    using eprosima::fastdds::rtps::DatagramInjectionTransportDescriptor;
    using eprosima::fastdds::rtps::DatagramInjectionTransport;

    // Force using UDP transport
    auto udp_transport = std::make_shared<UDPv4TransportDescriptor>();

    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic_DatagramInjectionOnReader_23831");
    PubSubReader<HelloWorldPubSubType> reader("HelloWorldTopic_DatagramInjectionOnReader_23831");

    // Configure security
    CommonPermissionsConfigure(reader, writer,
            "governance_helloworld_all_enable.smime",
            "permissions_helloworld.smime");

    // Prepare datagram injection transport
    auto low_level_transport = std::make_shared<UDPv4TransportDescriptor>();
    auto transport = std::make_shared<DatagramInjectionTransportDescriptor>(low_level_transport);
    reader.disable_builtin_transport().add_user_transport_to_pparams(transport);

    // Initialize entities and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    auto receivers = transport->get_receivers();
    ASSERT_FALSE(receivers.empty());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_discovery();
    writer.wait_discovery();

    // Read malicious datagram
    std::vector<uint8_t> datagram = DatagramInjectionTransport::read_datagram_from_file("datagrams/23831.bin");
    ASSERT_FALSE(datagram.empty());
    // Update datagram with GUID prefixes of our entities
    static constexpr size_t sender_prefix_offset = 8;
    static constexpr size_t receiver_prefix_offset = 24;
    auto writer_guid = writer.datawriter_guid();
    auto reader_guid = reader.datareader_guid();
    std::memcpy(&datagram[sender_prefix_offset], writer_guid.guidPrefix.value, GuidPrefix_t::size);
    std::memcpy(&datagram[receiver_prefix_offset], reader_guid.guidPrefix.value, GuidPrefix_t::size);

    // Inject datagram
    DatagramInjectionTransport::deliver_datagram(receivers, datagram.data(), datagram.size());

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));

    // Clean up
    reader.destroy();
    writer.destroy();
}

/**
 * This test is a regression test for redmine issues #23832 and #23833.
 */
TEST(Security, DatagramInjectionOnReader_23832_23833)
{
    security_datagram_injection_on_reader_test(
        "HelloWorldTopic_DatagramInjectionOnReader_23832_23833",
        "datagrams/23833.bin");
}

/**
 * This test is a regression test for redmine issue #23834.
 */
TEST(Security, DatagramInjectionOnReader_23834)
{
    security_datagram_injection_on_reader_test(
        "HelloWorldTopic_DatagramInjectionOnReader_23834",
        "datagrams/23834.bin");
}

/**
 * This test is a regression test for redmine issue #23835.
 */
TEST(Security, DatagramInjectionOnReader_23835)
{
    security_datagram_injection_on_reader_test(
        "HelloWorldTopic_DatagramInjectionOnReader_23835",
        "datagrams/23835.bin");
}

/**
 * This test is a regression test for redmine issue #23836.
 */
TEST(Security, DatagramInjectionOnReader_23836)
{
    security_datagram_injection_on_reader_test(
        "HelloWorldTopic_DatagramInjectionOnReader_23836",
        "datagrams/23836.bin");
}

#if defined(__SANITIZE_ADDRESS__)
/**
 * @test Regression for redmine issue #25676: lookup_reader() walks the Readers vector while
 * another thread registering a DataReader may reallocate it.
 * Run this test under AddressSanitizer to detect the resulting invalid memory access.
 */
TEST(Security, ConcurrentLocalReaderRegistration_25676)
{
    using namespace eprosima::fastdds::dds;
    using namespace eprosima::fastdds::rtps;

    // Leave room for built-in readers before the vector reaches a capacity of 256.
    // Register more readers while traffic flows to trigger several reallocations.
    static constexpr unsigned int n_dummy_before = 245;
    static constexpr unsigned int n_trigger = 1800;


    std::string topic_name = "HelloWorldTopic_ConcurrentLocalReaderRegistration_25676";

    // Built by hand, not with PubSubReader, to control the order readers are registered in.
    PropertyPolicy reader_property_policy;
    fill_sub_auth(reader_property_policy);
    fill_access(reader_property_policy,
            "governance_helloworld_all_enable.smime", "permissions_helloworld.smime");
    fill_crypto(reader_property_policy);

    DomainParticipantQos pqos;
    pqos.properties() = reader_property_policy;

    auto* factory = DomainParticipantFactory::get_instance();
    DomainParticipant* participant = factory->create_participant(
        static_cast<uint32_t>(GET_PID()) % 230, pqos);
    ASSERT_NE(participant, nullptr);

    TypeSupport type(new HelloWorldPubSubType());
    ASSERT_EQ(ReturnCode_t::RETCODE_OK, participant->register_type(type));

    Subscriber* subscriber = participant->create_subscriber(SUBSCRIBER_QOS_DEFAULT);
    ASSERT_NE(subscriber, nullptr);

    // Dummy readers registered before the real one.
    for (unsigned int i = 0; i < n_dummy_before; ++i)
    {
        std::string dummy_topic_name = topic_name + "_before_" + std::to_string(i);
        Topic* topic = participant->create_topic(dummy_topic_name, "HelloWorld", TOPIC_QOS_DEFAULT);
        ASSERT_NE(topic, nullptr);

        DataReader* dummy_reader = subscriber->create_datareader(topic, DATAREADER_QOS_DEFAULT);
        ASSERT_NE(dummy_reader, nullptr);
    }

    // The real reader goes last, so every lookup walks past all dummies. Its topic needs the
    // same hostname+pid suffix PubSubWriter adds, so the two match.
    std::ostringstream real_topic_suffix;
    real_topic_suffix << "_" << asio::ip::host_name() << "_" << GET_PID();
    std::string real_topic_name = topic_name + real_topic_suffix.str();
    Topic* real_topic = participant->create_topic(real_topic_name, "HelloWorld", TOPIC_QOS_DEFAULT);
    ASSERT_NE(real_topic, nullptr);

    DataReader* real_reader = subscriber->create_datareader(real_topic, DATAREADER_QOS_DEFAULT);
    ASSERT_NE(real_reader, nullptr);

    PubSubWriter<HelloWorldPubSubType> writer(topic_name);
    CommonPermissionsConfigureWriter(writer,
            "governance_helloworld_all_enable.smime", "permissions_helloworld.smime", PropertyPolicy());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    writer.wait_discovery();

    std::atomic_bool stop(false);

    // Keep the reader decoding protected submessages, which calls lookup_reader().
    std::thread traffic_thread([&]()
            {
                HelloWorld hello;
                hello.index(0);
                hello.message("ConcurrentLocalReaderRegistration_25676");
                while (!stop.load())
                {
                    writer.send_sample(hello);
                    hello.index(static_cast<uint16_t>(hello.index() + 1));
                }
            });

    // Register readers while traffic flows, reallocating the vector.
    for (unsigned int i = 0; i < n_trigger; ++i)
    {
        std::string dummy_topic_name = topic_name + "_trigger_" + std::to_string(i);
        Topic* topic = participant->create_topic(dummy_topic_name, "HelloWorld", TOPIC_QOS_DEFAULT);
        ASSERT_NE(topic, nullptr);

        DataReader* dummy_reader = subscriber->create_datareader(topic, DATAREADER_QOS_DEFAULT);
        ASSERT_NE(dummy_reader, nullptr);
    }

    stop.store(true);
    traffic_thread.join();
    writer.destroy();
    participant->delete_contained_entities();
    factory->delete_participant(participant);
}

#endif // defined(__SANITIZE_ADDRESS__)

#if defined(__SANITIZE_ADDRESS__)
/**
 * @test Regression for redmine issue #25675: a huge protected_len in a SecureDataBody must be
 * rejected, not overflow the length check.
 * Run this test under AddressSanitizer to detect the resulting invalid memory access.
 */
TEST(Security, ProtectedLenOverflowOOB_25675)
{
    const std::string topic_name("HelloWorldTopic_ProtectedLenOverflowOOB_25675");

    PubSubWriter<HelloWorldPubSubType> writer(topic_name);
    PubSubReader<HelloWorldPubSubType> reader(topic_name);

    // Submessage protection only, so protected_len is visible on the wire.
    CommonPermissionsConfigure(reader, writer,
            "governance_disable_rtps_helloworld_all_enable.smime", "permissions_helloworld.smime");

    // No mutator yet, so discovery and key exchange complete normally.
    auto low_level_transport = std::make_shared<UDPv4TransportDescriptor>();
    auto transport = std::make_shared<DatagramInjectionTransportDescriptor>(low_level_transport);
    reader.disable_builtin_transport().add_user_transport_to_pparams(transport);

    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    writer.init();
    ASSERT_TRUE(writer.isInitialized());

    reader.wait_discovery();
    writer.wait_discovery();

    // Set protected_len in the next received datagram to 0xFFFFFFFF. The ciphertext can stay as
    // is, because the overflow happens before the GCM tag is checked.
    transport->set_datagram_mutator(
        [](std::vector<uint8_t>& datagram)
        {
            static constexpr uint8_t sec_prefix_id = 0x31;
            static constexpr size_t rtps_header_size = 20;
            static constexpr size_t secure_data_header_size = 20;

            size_t pos = rtps_header_size;
            while (pos + 4 <= datagram.size())
            {
                uint8_t id = datagram[pos];
                bool little_endian = (datagram[pos + 1] & 0x1) != 0;
                uint16_t length = little_endian ?
                static_cast<uint16_t>(datagram[pos + 2] | (datagram[pos + 3] << 8)) :
                static_cast<uint16_t>((datagram[pos + 2] << 8) | datagram[pos + 3]);

                if (id == sec_prefix_id)
                {
                    // SEC_PREFIX header + SecureDataHeader + SEC_BODY header.
                    size_t protected_len_pos = pos + 4 + secure_data_header_size + 4;
                    if (protected_len_pos + 4 <= datagram.size())
                    {
                        datagram[protected_len_pos + 0] = 0xFF;
                        datagram[protected_len_pos + 1] = 0xFF;
                        datagram[protected_len_pos + 2] = 0xFF;
                        datagram[protected_len_pos + 3] = 0xFF;
                    }
                    return;
                }

                pos += 4 + length;
            }
        });

    auto data = default_helloworld_data_generator(1);
    writer.send(data);
    EXPECT_TRUE(data.empty());

    // Give the reader time to process the tampered datagram.
    std::this_thread::sleep_for(std::chrono::seconds(1));

    reader.destroy();
    writer.destroy();
}

#endif // defined(__SANITIZE_ADDRESS__)

/**
 * This is a regression test for redmine issue #24414
 */
TEST(Security, RemoveParticipantAfterIdentityCertificateExpires)
{
    std::string permissions_file("permissions_modifiable_expiration.smime");
    std::string governance_file("governance_helloworld_all_enable.smime");

    // We generate the new file with the expiring certificate set to 20 seconds
#ifdef _WIN32
    std::string running_command = "python generate_expiring_ca.py";
    FILE* pipe = _popen(running_command.c_str(), "r");
#else
    std::string running_command = "python3 generate_expiring_ca.py";
    FILE* pipe = popen(running_command.c_str(), "r");
#endif // _WIN32

    int return_code_ = -1;
    if (pipe)
    {
        char buffer[256];
        while (fgets(buffer, sizeof(buffer), pipe) != nullptr)
        {
            std::cout << buffer;
        }
#ifdef _WIN32
        return_code_ = _pclose(pipe);
#else
        return_code_ = pclose(pipe);
#endif // ifdef _WIN32
    }

    if (return_code_ != 0)
    {
        std::cout << "Error running system" << std::endl;
    }

    // Three participants:
    //   A (pubsub_writer)
    //   B (pubsub_reader)
    //   C (expiring_reader)

    std::string topic_name = "HelloWorldTopic";
    auto pubsub_writer   = std::make_shared<PubSubWriter<HelloWorldPubSubType>>(topic_name);
    auto pubsub_reader   = std::make_shared<PubSubReader<HelloWorldPubSubType>>(topic_name);
    auto expiring_reader = std::make_shared<PubSubReader<HelloWorldPubSubType>>(topic_name);

    std::cout << "Initializing participants for topic " << topic_name << std::endl;

    //! 1. Configure participant A
    {
        PropertyPolicy property_policy;
        fill_pub_auth(property_policy);
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        pubsub_writer->lease_duration(3, 1);
        pubsub_writer->property_policy(property_policy);
    }

    //! 2. Configure participant B
    {
        PropertyPolicy property_policy;
        fill_sub_auth(property_policy);
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        pubsub_reader->lease_duration(3, 1);
        pubsub_reader->property_policy(property_policy);
    }

    //! 3. Configure participant C
    {
        PropertyPolicy property_policy;
        property_policy.properties().emplace_back("dds.sec.auth.plugin", "builtin.PKI-DH");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_ca",
                "file://" + std::string(certs_path) + "/maincacert.pem");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_certificate",
                "file://" + std::string(certs_path) + "/modifiablesubcert.pem");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.private_key",
                "file://" + std::string(certs_path) + "/modifiablesubkey.pem");
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        expiring_reader->lease_duration(3, 1);
        expiring_reader->property_policy(property_policy);
    }

    pubsub_writer->init();
    pubsub_reader->init();
    expiring_reader->init();

    ASSERT_TRUE(pubsub_writer->isInitialized());
    ASSERT_TRUE(pubsub_reader->isInitialized());
    ASSERT_TRUE(expiring_reader->isInitialized());

    std::cout << std::endl << "Waiting for all three participants to authenticate." << std::endl;

    //! 4. The participants must authorize both of its peers before proceeding.
    pubsub_writer->wait_authorized(std::chrono::seconds::zero(), 2);
    pubsub_reader->wait_authorized(std::chrono::seconds::zero(), 2);
    expiring_reader->wait_authorized(std::chrono::seconds::zero(), 2);

    //! 5. Wait for endpoint discovery.
    pubsub_writer->wait_discovery(2, std::chrono::seconds(10));
    pubsub_reader->wait_discovery();
    expiring_reader->wait_discovery();

    //! 6. Send an initial batch while all three participants are alive.
    auto data = default_helloworld_data_generator();
    pubsub_reader->startReception(data);
    expiring_reader->startReception(data);
    pubsub_writer->send(data);
    pubsub_reader->block_for_all();
    expiring_reader->block_for_all();

    // Wait 30 seconds for the certificate to expire.
    std::this_thread::sleep_for(std::chrono::seconds(30));

    //! 7. A must have been notified that C was revoked.
    pubsub_writer->wait_unauthorized(std::chrono::seconds(15), 1);

    //! 8. B must also have been notified that C was revoked.
    pubsub_reader->wait_unauthorized(std::chrono::seconds(15), 1);
    ASSERT_GE(pubsub_reader->unauthorized_count(), 1u);

    //! 9. C sees its own identity revoked.
    expiring_reader->wait_unauthorized(std::chrono::seconds(15), 1);
    ASSERT_GE(expiring_reader->unauthorized_count(), 1u);

    //! 10. C's endpoint must have been unmatched from A and B after revocation.
    // A's writer had two matched readers (B and C); after C is revoked it should have exactly one.
    pubsub_writer->wait_discovery(1, std::chrono::seconds(10));
    ASSERT_EQ(pubsub_writer->get_matched(), 1u);
    // B's reader had one matched writer (A); C was a pure reader so B's count stays at one.
    ASSERT_EQ(pubsub_reader->get_matched(), 1u);
    // C's reader had one matched writer (A); after revocation it should have zero.
    ASSERT_EQ(expiring_reader->get_matched(), 0);

    //! 12. After rekey, A and B must still be matched and able to exchange data.
    ASSERT_TRUE(pubsub_writer->is_matched());
    ASSERT_TRUE(pubsub_reader->is_matched());

    auto post_rekey_data = default_helloworld_data_generator(5);

    expiring_reader->startReception(post_rekey_data);

    pubsub_reader->startReception(post_rekey_data);
    pubsub_writer->send(post_rekey_data);

    //! 13. B must receive all 5 post-rekey messages.
    pubsub_reader->block_for_all(std::chrono::seconds(10));

    //! 12. C must not have decrypted any post-rekey message.
    ASSERT_EQ(expiring_reader->getReceivedCount(), 0u);

}

TEST(Security, RemoveParticipantAfterPermissionsGrantExpiresThreeParticipants)
{
    std::string permissions_file("permissions_grant_expiration.smime");
    std::string governance_file("governance_helloworld_all_enable.smime");

    // We regenerate the permissions with the subscriber grant expiring in 20 seconds
#ifdef _WIN32
    std::string running_command = "python generate_expiring_permissions.py";
    FILE* pipe = _popen(running_command.c_str(), "r");
#else
    std::string running_command = "python3 generate_expiring_permissions.py";
    FILE* pipe = popen(running_command.c_str(), "r");
#endif // _WIN32

    int return_code_ = -1;
    if (pipe)
    {
        char buffer[256];
        while (fgets(buffer, sizeof(buffer), pipe) != nullptr)
        {
            std::cout << buffer;
        }
#ifdef _WIN32
        return_code_ = _pclose(pipe);
#else
        return_code_ = pclose(pipe);
#endif // ifdef _WIN32
    }

    ASSERT_EQ(return_code_, 0);

    // Three participants:
    //   A (pubsub_writer)
    //   B (pubsub_reader)
    //   C (expiring_reader)

    std::string topic_name = "HelloWorldTopic";
    auto pubsub_writer   = std::make_shared<PubSubWriter<HelloWorldPubSubType>>(topic_name);
    auto pubsub_reader   = std::make_shared<PubSubReader<HelloWorldPubSubType>>(topic_name);
    auto expiring_reader = std::make_shared<PubSubReader<HelloWorldPubSubType>>(topic_name);

    //! 1. Configure participant A
    {
        PropertyPolicy property_policy;
        fill_pub_auth(property_policy);
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        pubsub_writer->lease_duration(3, 1);
        pubsub_writer->property_policy(property_policy);
    }

    //! 2. Configure participant B, whose grant does not expire
    {
        PropertyPolicy property_policy;
        property_policy.properties().emplace_back("dds.sec.auth.plugin", "builtin.PKI-DH");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_ca",
                "file://" + std::string(certs_path) + "/maincacert.pem");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_certificate",
                "file://" + std::string(certs_path) + "/pwdpubcert.pem");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.private_key",
                "file://" + std::string(certs_path) + "/pwdpubkey.pem");
        property_policy.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.password", "testkey");
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        pubsub_reader->lease_duration(3, 1);
        pubsub_reader->property_policy(property_policy);
    }

    //! 3. Configure participant C
    {
        PropertyPolicy property_policy;
        fill_sub_auth(property_policy);
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        expiring_reader->lease_duration(3, 1);
        expiring_reader->property_policy(property_policy);
    }

    pubsub_writer->init();
    pubsub_reader->init();
    expiring_reader->init();

    ASSERT_TRUE(pubsub_writer->isInitialized());
    ASSERT_TRUE(pubsub_reader->isInitialized());
    ASSERT_TRUE(expiring_reader->isInitialized());

    //! 4. The participants must authorize both of its peers before proceeding.
    pubsub_writer->wait_authorized(std::chrono::seconds::zero(), 2);
    pubsub_reader->wait_authorized(std::chrono::seconds::zero(), 2);
    expiring_reader->wait_authorized(std::chrono::seconds::zero(), 2);

    //! 5. Wait for endpoint discovery.
    pubsub_writer->wait_discovery(2, std::chrono::seconds(10));
    pubsub_reader->wait_discovery();
    expiring_reader->wait_discovery();

    //! 6. Send an initial batch while all three participants are alive.
    auto data = default_helloworld_data_generator();
    pubsub_reader->startReception(data);
    expiring_reader->startReception(data);
    pubsub_writer->send(data);
    pubsub_reader->block_for_all();
    expiring_reader->block_for_all();

    // Wait 30 seconds for the grant to expire.
    std::this_thread::sleep_for(std::chrono::seconds(30));

    //! 7. A and B must have been notified that C was revoked, and C of its own revocation.
    pubsub_writer->wait_unauthorized(std::chrono::seconds(15), 1);
    pubsub_reader->wait_unauthorized(std::chrono::seconds(15), 1);
    ASSERT_GE(pubsub_reader->unauthorized_count(), 1u);
    expiring_reader->wait_unauthorized(std::chrono::seconds(15), 1);
    ASSERT_GE(expiring_reader->unauthorized_count(), 1u);

    //! 8. C's endpoint must have been unmatched from A, while B stays matched.
    pubsub_writer->wait_discovery(1, std::chrono::seconds(10));
    ASSERT_EQ(pubsub_writer->get_matched(), 1u);
    ASSERT_EQ(pubsub_reader->get_matched(), 1u);
    ASSERT_EQ(expiring_reader->get_matched(), 0u);

    //! 9. B must keep receiving and C must not decrypt anything sent after the expiration.
    auto post_expiry_data = default_helloworld_data_generator(5);
    expiring_reader->startReception(post_expiry_data);
    pubsub_reader->startReception(post_expiry_data);
    pubsub_writer->send(post_expiry_data);
    pubsub_reader->block_for_all(std::chrono::seconds(10));
    ASSERT_EQ(expiring_reader->getReceivedCount(), 0u);

    //! 10. C can no longer create endpoints.
    eprosima::fastdds::dds::TopicDescription* topic_description =
            expiring_reader->get_participant()->lookup_topicdescription(
        expiring_reader->get_native_reader().get_topicdescription()->get_name());
    ASSERT_NE(topic_description, nullptr);
    eprosima::fastdds::dds::DataReader* late_datareader =
            expiring_reader->get_native_subscriber().create_datareader(
        topic_description, eprosima::fastdds::dds::DATAREADER_QOS_DEFAULT);
    ASSERT_EQ(late_datareader, nullptr);

    //! 11. A participant discovered after the expiration must not affect C.
    auto late_writer = std::make_shared<PubSubWriter<HelloWorldPubSubType>>(topic_name);
    {
        PropertyPolicy property_policy;
        fill_pub_auth(property_policy);
        fill_access(property_policy, governance_file, permissions_file);
        fill_crypto(property_policy);
        late_writer->property_policy(property_policy);
    }
    late_writer->init();
    ASSERT_TRUE(late_writer->isInitialized());
    late_writer->wait_authorized(std::chrono::seconds(10), 2);
    ASSERT_TRUE(expiring_reader->isInitialized());
    ASSERT_EQ(expiring_reader->get_matched(), 0u);
}

using namespace eprosima::fastdds::dds;

class DualTopicParticipant
{

    class ParticipantListener_ : public DomainParticipantListener
    {
    public:

        ParticipantListener_(
                DualTopicParticipant* owner)
            : owner_(owner)
        {
        }

        void onParticipantAuthentication(
                DomainParticipant*,
                ParticipantAuthenticationInfo&& info) override
        {
            if (info.status == ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT)
            {
                std::lock_guard<std::mutex> lock(owner_->mtx_);
                ++owner_->unauthorized_count_;
                owner_->cv_.notify_all();
            }
        }

    private:

        DualTopicParticipant* owner_;
    };

    class WriterListener_ : public DataWriterListener
    {
    public:

        WriterListener_(
                std::atomic<int>& counter,
                std::mutex& mtx,
                std::condition_variable& cv)
            : counter_(counter)
            , mtx_(mtx)
            , cv_(cv)
        {
        }

        void on_publication_matched(
                DataWriter*,
                const PublicationMatchedStatus& info) override
        {
            counter_.fetch_add(info.current_count_change);
            std::lock_guard<std::mutex> lock(mtx_);
            cv_.notify_all();
        }

    private:

        std::atomic<int>& counter_;
        std::mutex& mtx_;
        std::condition_variable& cv_;
    };

    class ReaderListener_ : public DataReaderListener
    {
    public:

        ReaderListener_(
                std::atomic<int>& counter,
                std::mutex& mtx,
                std::condition_variable& cv)
            : counter_(counter)
            , mtx_(mtx)
            , cv_(cv)
        {
        }

        void on_subscription_matched(
                DataReader*,
                const SubscriptionMatchedStatus& info) override
        {
            counter_.fetch_add(info.current_count_change);
            std::lock_guard<std::mutex> lock(mtx_);
            cv_.notify_all();
        }

    private:

        std::atomic<int>& counter_;
        std::mutex& mtx_;
        std::condition_variable& cv_;
    };

public:

    DualTopicParticipant()
        : participant_(nullptr)
        , pub_(nullptr)
        , sub_(nullptr)
        , secure_writer_(nullptr)
        , plain_writer_(nullptr)
        , secure_reader_(nullptr)
        , plain_reader_(nullptr)
        , secure_topic_(nullptr)
        , plain_topic_(nullptr)
        , participant_listener_(this)
        , secure_writer_matched_(0)
        , plain_writer_matched_(0)
        , secure_reader_matched_(0)
        , plain_reader_matched_(0)
        , unauthorized_count_(0)
        , secure_writer_listener_(secure_writer_matched_, mtx_, cv_)
        , plain_writer_listener_(plain_writer_matched_, mtx_, cv_)
        , secure_reader_listener_(secure_reader_matched_, mtx_, cv_)
        , plain_reader_listener_(plain_reader_matched_, mtx_, cv_)
    {
    }

    ~DualTopicParticipant()
    {
        auto* factory = eprosima::fastdds::dds::DomainParticipantFactory::get_instance();
        if (participant_ != nullptr)
        {
            if (pub_)
            {
                if (secure_writer_)
                {
                    pub_->delete_datawriter(secure_writer_);
                }
                if (plain_writer_)
                {
                    pub_->delete_datawriter(plain_writer_);
                }
                participant_->delete_publisher(pub_);
            }
            if (sub_)
            {
                if (secure_reader_)
                {
                    sub_->delete_datareader(secure_reader_);
                }
                if (plain_reader_)
                {
                    sub_->delete_datareader(plain_reader_);
                }
                participant_->delete_subscriber(sub_);
            }
            if (secure_topic_)
            {
                participant_->delete_topic(secure_topic_);
            }
            if (plain_topic_)
            {
                participant_->delete_topic(plain_topic_);
            }
            factory->delete_participant(participant_);
        }
    }

    bool init(
            const eprosima::fastrtps::rtps::PropertyPolicy& property_policy,
            const std::string& secure_topic_name,
            const std::string& plain_topic_name,
            bool as_writer)
    {
        using namespace eprosima::fastdds::dds;

        auto* factory = DomainParticipantFactory::get_instance();

        DomainParticipantQos pqos;
        pqos.properties() = property_policy;
        pqos.wire_protocol().builtin.discovery_config.leaseDuration = { 3, 0 };
        pqos.wire_protocol().builtin.discovery_config.leaseDuration_announcementperiod = { 1, 0 };

        participant_ = factory->create_participant(
            static_cast<uint32_t>(GET_PID()) % 230,
            pqos,
            &participant_listener_,
            StatusMask::none());

        if (!participant_)
        {
            return false;
        }

        TypeSupport type(new HelloWorldPubSubType());
        if (ReturnCode_t::RETCODE_OK != participant_->register_type(type))
        {
            return false;
        }

        std::ostringstream suffix;
        suffix << "_" << asio::ip::host_name() << "_" << GET_PID();
        std::string secure_name = secure_topic_name + suffix.str();
        std::string plain_name  = plain_topic_name  + suffix.str();

        secure_topic_ = participant_->create_topic(secure_name, type->getName(), TOPIC_QOS_DEFAULT);
        plain_topic_  = participant_->create_topic(plain_name,  type->getName(), TOPIC_QOS_DEFAULT);

        if (!secure_topic_ || !plain_topic_)
        {
            return false;
        }

        if (as_writer)
        {
            pub_ = participant_->create_publisher(PUBLISHER_QOS_DEFAULT);
            if (!pub_)
            {
                return false;
            }

            DataWriterQos wqos = DATAWRITER_QOS_DEFAULT;
            wqos.data_sharing().off();

            secure_writer_ = pub_->create_datawriter(secure_topic_, wqos, &secure_writer_listener_);
            plain_writer_  = pub_->create_datawriter(plain_topic_,  wqos, &plain_writer_listener_);

            return secure_writer_ != nullptr && plain_writer_ != nullptr;
        }
        else
        {
            sub_ = participant_->create_subscriber(SUBSCRIBER_QOS_DEFAULT);
            if (!sub_)
            {
                return false;
            }

            DataReaderQos rqos = DATAREADER_QOS_DEFAULT;
            rqos.data_sharing().off();

            secure_reader_ = sub_->create_datareader(secure_topic_, rqos, &secure_reader_listener_);
            plain_reader_  = sub_->create_datareader(plain_topic_,  rqos, &plain_reader_listener_);

            return secure_reader_ != nullptr && plain_reader_ != nullptr;
        }
    }

    void wait_unauthorized(
            std::chrono::seconds timeout,
            unsigned int expected)
    {
        std::unique_lock<std::mutex> lock(mtx_);
        cv_.wait_for(lock, timeout, [&]()
                {
                    return unauthorized_count_ >= expected;
                });
    }

    unsigned int unauthorized_count() const
    {
        return unauthorized_count_.load();
    }

    bool wait_secure_writer_matched(
            int expected,
            std::chrono::seconds timeout)
    {
        std::unique_lock<std::mutex> lock(mtx_);
        return cv_.wait_for(lock, timeout, [&]()
                       {
                           return secure_writer_matched_.load() == expected;
                       });
    }

    bool wait_secure_reader_matched(
            int expected,
            std::chrono::seconds timeout)
    {
        std::unique_lock<std::mutex> lock(mtx_);
        return cv_.wait_for(lock, timeout, [&]()
                       {
                           return secure_reader_matched_.load() == expected;
                       });
    }

    bool wait_plain_writer_matched(
            int expected,
            std::chrono::seconds timeout)
    {
        std::unique_lock<std::mutex> lock(mtx_);
        return cv_.wait_for(lock, timeout, [&]()
                       {
                           return plain_writer_matched_.load() == expected;
                       });
    }

    bool wait_plain_reader_matched(
            int expected,
            std::chrono::seconds timeout)
    {
        std::unique_lock<std::mutex> lock(mtx_);
        return cv_.wait_for(lock, timeout, [&]()
                       {
                           return plain_reader_matched_.load() == expected;
                       });
    }

    int secure_writer_matched() const
    {
        return secure_writer_matched_.load();
    }

    int plain_writer_matched()  const
    {
        return plain_writer_matched_.load();
    }

    int secure_reader_matched() const
    {
        return secure_reader_matched_.load();
    }

    int plain_reader_matched()  const
    {
        return plain_reader_matched_.load();
    }

    static bool roundtrip(
            DataWriter* writer,
            DataReader* reader,
            uint16_t index,
            const std::string& message,
            const std::string& label,
            std::chrono::seconds timeout)
    {
        using namespace eprosima::fastdds::dds;

        HelloWorld sample;
        sample.index(index);
        sample.message(message);

        if (!writer->write(&sample))
        {
            std::cout << "[" << label << "] write failed" << std::endl;
            return false;
        }

        auto deadline = std::chrono::steady_clock::now() + timeout;
        HelloWorld recv;
        SampleInfo info;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (ReturnCode_t::RETCODE_OK == reader->take_next_sample(&recv, &info))
            {
                if (info.valid_data)
                {
                    std::cout << "[" << label << "] received: index=" << recv.index()
                              << " message=\"" << recv.message() << "\"" << std::endl;
                    return recv.index() == index;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        std::cout << "[" << label << "] timed out waiting for sample" << std::endl;
        return false;
    }

    DataWriter* secure_writer()
    {
        return secure_writer_;
    }

    DataWriter* plain_writer()
    {
        return plain_writer_;
    }

    DataReader* secure_reader()
    {
        return secure_reader_;
    }

    DataReader* plain_reader()
    {
        return plain_reader_;
    }

private:

    DomainParticipant*   participant_;
    Publisher*           pub_;
    Subscriber*          sub_;
    DataWriter*          secure_writer_;
    DataWriter*          plain_writer_;
    DataReader*          secure_reader_;
    DataReader*          plain_reader_;
    Topic*               secure_topic_;
    Topic*               plain_topic_;
    ParticipantListener_ participant_listener_;
    std::atomic<int>     secure_writer_matched_;
    std::atomic<int>     plain_writer_matched_;
    std::atomic<int>     secure_reader_matched_;
    std::atomic<int>     plain_reader_matched_;
    std::atomic<unsigned int> unauthorized_count_;
    std::mutex mtx_;
    std::condition_variable cv_;
    WriterListener_ secure_writer_listener_;
    WriterListener_ plain_writer_listener_;
    ReaderListener_ secure_reader_listener_;
    ReaderListener_ plain_reader_listener_;
};

/**
 * This is a regression test for redmine issue #24414
 * It checks that 2 participants communicating on different topics can continue to communicate in an unprotected topic,
 * even if one of them has a secure topic that has been unmatched with the other participant.
 */
TEST(Security, SecureTopicUnmatchDoesNotAffectUnsecuredTopic)
{
    std::string governance_file("governance_allow_unauth_all_disabled_access_none.smime");
    std::string permissions_file("permissions_expiration_two_topics.smime");

#ifdef _WIN32
    std::string running_command = "python generate_expiring_ca.py";
    FILE* pipe = _popen(running_command.c_str(), "r");
#else
    std::string running_command = "python3 generate_expiring_ca.py";
    FILE* pipe = popen(running_command.c_str(), "r");
#endif // _WIN32

    int return_code_ = -1;
    if (pipe)
    {
        char buffer[256];
        while (fgets(buffer, sizeof(buffer), pipe) != nullptr)
        {
            std::cout << buffer;
        }
#ifdef _WIN32
        return_code_ = _pclose(pipe);
#else
        return_code_ = pclose(pipe);
#endif // ifdef _WIN32
    }

    if (return_code_ != 0)
    {
        std::cout << "Error running system" << std::endl;
    }

    std::string secure_topic_name("SecureHelloWorldTopic");
    std::string plain_topic_name("HelloWorldTopic");

    PropertyPolicy prop_a;
    fill_pub_auth(prop_a);
    fill_access(prop_a, governance_file, permissions_file);
    fill_crypto(prop_a);

    PropertyPolicy prop_b;
    prop_b.properties().emplace_back("dds.sec.auth.plugin", "builtin.PKI-DH");
    prop_b.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/maincacert.pem");
    prop_b.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/modifiablesubcert.pem");
    prop_b.properties().emplace_back("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/modifiablesubkey.pem");
    fill_access(prop_b, governance_file, permissions_file);
    fill_crypto(prop_b);

    DualTopicParticipant participant_a;
    DualTopicParticipant participant_b;

    ASSERT_TRUE(participant_a.init(prop_a, secure_topic_name, plain_topic_name, true));
    ASSERT_TRUE(participant_b.init(prop_b, secure_topic_name, plain_topic_name, false));

    std::cout << std::endl << "Waiting for endpoint discovery on both topics." << std::endl;

    ASSERT_TRUE(participant_a.wait_secure_writer_matched(1, std::chrono::seconds(10)));
    ASSERT_TRUE(participant_a.wait_plain_writer_matched(1, std::chrono::seconds(10)));
    ASSERT_TRUE(participant_b.wait_secure_reader_matched(1, std::chrono::seconds(10)));
    ASSERT_TRUE(participant_b.wait_plain_reader_matched(1, std::chrono::seconds(10)));

    ASSERT_EQ(participant_a.secure_writer_matched(), 1);
    ASSERT_EQ(participant_a.plain_writer_matched(),  1);
    ASSERT_EQ(participant_b.secure_reader_matched(), 1);
    ASSERT_EQ(participant_b.plain_reader_matched(),  1);

    std::cout << std::endl << "Verifying data flow before certificate expiration." << std::endl;
    ASSERT_TRUE(DualTopicParticipant::roundtrip(
                participant_a.secure_writer(), participant_b.secure_reader(),
                1, "pre-revoke secure", "secure pre", std::chrono::seconds(5)));
    ASSERT_TRUE(DualTopicParticipant::roundtrip(
                participant_a.plain_writer(), participant_b.plain_reader(),
                2, "pre-revoke plain", "plain pre", std::chrono::seconds(5)));

    std::this_thread::sleep_for(std::chrono::seconds(30));

    participant_a.wait_unauthorized(std::chrono::seconds(15), 1);
    ASSERT_GE(participant_a.unauthorized_count(), 1u);

    participant_b.wait_unauthorized(std::chrono::seconds(15), 1);
    ASSERT_GE(participant_b.unauthorized_count(), 1u);

    ASSERT_TRUE(participant_a.wait_secure_writer_matched(0, std::chrono::seconds(10)));
    ASSERT_EQ(participant_a.secure_writer_matched(), 0);
    ASSERT_EQ(participant_b.secure_reader_matched(), 0);

    ASSERT_EQ(participant_a.plain_writer_matched(), 1);
    ASSERT_EQ(participant_b.plain_reader_matched(), 1);

    ASSERT_FALSE(DualTopicParticipant::roundtrip(
                participant_a.secure_writer(), participant_b.secure_reader(),
                3, "post-revoke secure", "secure post", std::chrono::seconds(3)));

    ASSERT_TRUE(DualTopicParticipant::roundtrip(
                participant_a.plain_writer(), participant_b.plain_reader(),
                4, "post-revoke plain", "plain post", std::chrono::seconds(5)));
}

/**
 * This test is a regression test for redmine issue #24565.
 */
TEST(Security, DatagramInjection_24565_gmac_body_length_oob)
{
    const std::string topic(
        "Security/Security_SecurityPlugins_PermissionsDisableDiscoveryDisableAccessSign_validation_ok_disable_discovery_disable_access_sign/HelloWorldTopic_24565");
    PubSubWriter<HelloWorldPubSubType> writer(topic);
    PubSubReader<HelloWorldPubSubType> reader(topic);

    CommonPermissionsConfigure(reader, writer,
            "governance_disable_discovery_disable_access_sign.smime", "permissions.smime");

    // Prepare datagram injection transport
    auto low_level_transport = std::make_shared<UDPv4TransportDescriptor>();
    auto transport = std::make_shared<DatagramInjectionTransportDescriptor>(low_level_transport);
    reader.disable_builtin_transport().add_user_transport_to_pparams(transport);

    // Initialize entities and wait for discovery
    reader.init();
    ASSERT_TRUE(reader.isInitialized());
    auto receivers = transport->get_receivers();
    ASSERT_FALSE(receivers.empty());

    writer.init();
    ASSERT_TRUE(writer.isInitialized());
    reader.wait_discovery();
    writer.wait_discovery();

    // Build malicious datagram: RTPS header + SRTPS_PREFIX + SecureDataBody with
    // inflated length field (0xEDED) + SRTPS_POSTFIX
    std::vector<uint8_t> datagram;

    // RTPS header
    datagram.insert(datagram.end(), {'R', 'T', 'P', 'S'});
    datagram.insert(datagram.end(), {0x02, 0x03, 0x01, 0x0f});
    datagram.resize(datagram.size() + 12, 0x00);

    // SRTPS_PREFIX
    datagram.insert(datagram.end(), {0x33, 0x01, 0x14, 0x00});
    datagram.resize(datagram.size() + 20, 0xed);

    // SecureDataBody: length claims 0xEDED bytes, only 8 follow
    datagram.insert(datagram.end(), {0xed, 0x01, 0xed, 0xed});
    datagram.resize(datagram.size() + 8, 0xed);

    // SRTPS_POSTFIX
    datagram.insert(datagram.end(), {0x34, 0x01, 0x14, 0x00});
    datagram.resize(datagram.size() + 20, 0x00);

    // Update datagram with sender GUID prefix
    auto writer_guid = writer.datawriter_guid();
    static constexpr size_t sender_prefix_offset = 8;
    std::memcpy(&datagram[sender_prefix_offset], writer_guid.guidPrefix.value, GuidPrefix_t::size);

    // Inject datagram
    DatagramInjectionTransport::deliver_datagram(receivers, datagram.data(), datagram.size());

    // Allow some time for processing
    std::this_thread::sleep_for(std::chrono::seconds(1));

    ASSERT_TRUE(reader.isInitialized());

    reader.destroy();
    writer.destroy();
}

// Regression test: crypto tokens filtered by destination still reach every participant they are addressed to.
TEST_P(Security, CryptoTokens_ThreeParticipants_EveryDestinationGetsItsTokens)
{
    const std::string governance_file("governance_helloworld_all_enable.smime");
    const std::string permissions_file("permissions_helloworld.smime");
    constexpr std::chrono::seconds timeout(10);

    PubSubWriter<HelloWorldPubSubType> writer("HelloWorldTopic");
    PubSubReader<HelloWorldPubSubType> reader_1("HelloWorldTopic");
    PubSubReader<HelloWorldPubSubType> reader_2("HelloWorldTopic");
    CommonPermissionsConfigure(reader_1, writer, governance_file, permissions_file);
    CommonPermissionsConfigureReader(reader_2, governance_file, permissions_file, PropertyPolicy());

    writer.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).init();
    reader_1.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).init();
    reader_2.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).init();
    ASSERT_TRUE(writer.isInitialized() && reader_1.isInitialized() && reader_2.isInitialized());

    reader_1.wait_authorized();
    reader_2.wait_authorized();
    writer.wait_authorized();
    writer.wait_discovery(2u, timeout);
    ASSERT_EQ(2u, writer.get_matched());

    auto send_and_check = [&](std::vector<PubSubReader<HelloWorldPubSubType>*> readers)
            {
                auto data = default_helloworld_data_generator(3);
                for (auto r : readers)
                {
                    r->startReception(data);
                }
                writer.send(data);
                ASSERT_TRUE(data.empty());
                for (auto r : readers)
                {
                    EXPECT_EQ(3u, r->block_for_all(timeout));
                    r->stopReception();
                }
            };
    send_and_check({&reader_1, &reader_2});

    // A third reader participant joins and leaves: its tokens are filtered out for reader_1 and reader_2.
    for (unsigned int i = 0; i < 10; ++i)
    {
        {
            PubSubReader<HelloWorldPubSubType> reader_3("HelloWorldTopic");
            CommonPermissionsConfigureReader(reader_3, governance_file, permissions_file, PropertyPolicy());
            reader_3.history_depth(10).reliability(eprosima::fastdds::dds::RELIABLE_RELIABILITY_QOS).init();
            ASSERT_TRUE(reader_3.isInitialized());
            reader_3.wait_authorized();
            writer.wait_discovery(3u, timeout);
            ASSERT_EQ(3u, writer.get_matched()) << "loop " << i;
            send_and_check({&reader_1, &reader_2, &reader_3});
        }
        writer.wait_discovery(2u, timeout);
        ASSERT_EQ(2u, writer.get_matched()) << "loop " << i;
    }

    send_and_check({&reader_1, &reader_2});
}

#ifdef INSTANTIATE_TEST_SUITE_P
#define GTEST_INSTANTIATE_TEST_MACRO(x, y, z, w) INSTANTIATE_TEST_SUITE_P(x, y, z, w)
#else
#define GTEST_INSTANTIATE_TEST_MACRO(x, y, z, w) INSTANTIATE_TEST_CASE_P(x, y, z, w)
#endif // ifdef INSTANTIATE_TEST_SUITE_P

GTEST_INSTANTIATE_TEST_MACRO(Security,
        Security,
        ::testing::Combine(
            ::testing::Values(TRANSPORT, INTRAPROCESS),
            ::testing::Values(TEST_BEST_EFFORT, TEST_RELIABLE)
            ),
        [](const testing::TestParamInfo<Security::ParamType>& info)
        {
            std::string test_name;
            switch (std::get<0>(info.param))
            {
                case INTRAPROCESS:
                    test_name = "Intraprocess";
                    break;
                case TRANSPORT:
                default:
                    test_name = "Transport";
                    break;
            }

            switch (std::get<1>(info.param))
            {
                case TEST_BEST_EFFORT:
                    test_name += "_BestEffort";
                    break;
                case TEST_RELIABLE:
                    test_name += "_Reliable";
                    break;
                default:
                    break;
            }

            return test_name;
        });


#endif // if HAVE_SECURITY
