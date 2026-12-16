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

#include <security/OpenSSLInit.hpp>

#include <fastrtps/rtps/builtin/data/ParticipantProxyData.h>
#include <fastrtps/rtps/builtin/data/WriterProxyData.h>
#include <fastrtps/rtps/builtin/data/ReaderProxyData.h>

#include <fastrtps/rtps/messages/CDRMessage.h>
#include <security/authentication/PKIDH.h>
#include <security/authentication/PKIIdentityHandle.h>
#include <security/authentication/PKIHandshakeHandle.h>
#include <security/accesscontrol/CommonParser.h>
#include <security/accesscontrol/Permissions.h>
#include <security/accesscontrol/PermissionsParser.h>
#include <security/accesscontrol/AccessPermissionsHandle.h>

#include <gtest/gtest.h>

#include <iostream>
#include <limits>
#include <string>

using namespace eprosima::fastrtps::rtps;
using namespace eprosima::fastrtps::rtps::security;

static const char* certs_path = nullptr;

class AccessControlTest : public ::testing::Test
{
protected:

    virtual void SetUp()
    {
        fill_candidate_participant_key();
        permissions_ca = "maincacert.pem";
        permissions_file = "permissions_access_control_tests.smime";
        governance_file = "governance_helloworld_all_enable.smime";
    }

    virtual void TearDown()
    {
    }

    AccessControlTest()
    {
        static eprosima::fastrtps::rtps::security::OpenSSLInit openssl_init;
    }

    void fill_common_participant_security_attributes(
            RTPSParticipantAttributes& participant_attr);
    void fill_publisher_participant_security_attributes(
            RTPSParticipantAttributes& participant_attr);
    void fill_subscriber_participant_security_attributes(
            RTPSParticipantAttributes& participant_attr);

    void get_access_handle(
            const RTPSParticipantAttributes& participant_attr,
            PermissionsHandle** access_handle,
            bool should_success = true);
    void fill_candidate_participant_key();

    GUID_t candidate_participant_key;

public:

    void check_local_datawriter(
            const RTPSParticipantAttributes& participant_attr,
            bool success);
    void check_local_datareader(
            const RTPSParticipantAttributes& participant_attr,
            bool success);
    void check_remote_datawriter(
            const RTPSParticipantAttributes& participant_attr,
            bool success);
    void check_remote_datareader(
            const RTPSParticipantAttributes& participant_attr,
            bool success);

    /**
     * Check the local and remote readers of the subscriber and the local and remote writers of the publisher,
     * using the current topic_name, partitions and domain_id.
     */
    void check_all_endpoints(
            bool success);

    PKIDH authentication_plugin;
    Permissions access_plugin;
    uint32_t domain_id = 0;
    std::string topic_name;
    std::vector<std::string> partitions;
    std::string permissions_ca;
    std::string governance_file;
    std::string permissions_file;
};

void AccessControlTest::fill_candidate_participant_key()
{
    candidate_participant_key.guidPrefix.value[0] = 1;
    candidate_participant_key.guidPrefix.value[1] = 2;
    candidate_participant_key.guidPrefix.value[2] = 3;
    candidate_participant_key.guidPrefix.value[3] = 4;
    candidate_participant_key.guidPrefix.value[4] = 5;
    candidate_participant_key.guidPrefix.value[5] = 6;
    candidate_participant_key.guidPrefix.value[6] = 7;
    candidate_participant_key.guidPrefix.value[7] = 8;
    candidate_participant_key.guidPrefix.value[8] = 9;
    candidate_participant_key.guidPrefix.value[9] = 10;
    candidate_participant_key.guidPrefix.value[10] = 11;
    candidate_participant_key.guidPrefix.value[11] = 12;
    candidate_participant_key.entityId.value[0] = 0x0;
    candidate_participant_key.entityId.value[1] = 0x0;
    candidate_participant_key.entityId.value[2] = 0x1;
    candidate_participant_key.entityId.value[3] = 0xc1;
}

void AccessControlTest::fill_subscriber_participant_security_attributes(
        RTPSParticipantAttributes& participant_attr)
{
    fill_common_participant_security_attributes(participant_attr);

    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/mainsubcert.pem"));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/mainsubkey.pem"));
}

void AccessControlTest::fill_publisher_participant_security_attributes(
        RTPSParticipantAttributes& participant_attr)
{
    fill_common_participant_security_attributes(participant_attr);

    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_certificate",
            "file://" + std::string(certs_path) + "/mainpubcert.pem"));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.auth.builtin.PKI-DH.private_key",
            "file://" + std::string(certs_path) + "/mainpubkey.pem"));
}

void AccessControlTest::fill_common_participant_security_attributes(
        RTPSParticipantAttributes& participant_attr)
{
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.auth.builtin.PKI-DH.identity_ca",
            "file://" + std::string(certs_path) + "/maincacert.pem"));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.auth.builtin.PKI-DH.password", "testkey"));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.access.authentication_plugin", "builtin.Access-Permissions"));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.access.builtin.Access-Permissions.permissions_ca",
            "file://" + std::string(certs_path) + "/" + permissions_ca));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.access.builtin.Access-Permissions.governance",
            "file://" + std::string(certs_path) + "/" + governance_file));
    participant_attr.properties.properties().
            emplace_back(Property("dds.sec.access.builtin.Access-Permissions.permissions",
            "file://" + std::string(certs_path) + "/" + permissions_file));
}

void AccessControlTest::get_access_handle(
        const RTPSParticipantAttributes& participant_attr,
        PermissionsHandle** access_handle,
        bool should_success)
{
    IdentityHandle* identity_handle = nullptr;
    auto part_props = participant_attr.properties;

    ValidationResult_t result = ValidationResult_t::VALIDATION_FAILED;
    SecurityException exception;
    GUID_t adjusted_participant_key;

    result = authentication_plugin.validate_local_identity(
        &identity_handle,
        adjusted_participant_key,
        domain_id,
        part_props,
        candidate_participant_key,
        exception);

    ASSERT_TRUE(result == ValidationResult_t::VALIDATION_OK) << exception.what();
    ASSERT_TRUE(identity_handle != nullptr) << exception.what();
    ASSERT_TRUE(adjusted_participant_key != GUID_t::unknown());

    *access_handle = access_plugin.validate_local_permissions(
        authentication_plugin,
        *identity_handle,
        domain_id,
        part_props,
        exception);

    bool success = *access_handle != nullptr;
    ASSERT_EQ(success, should_success) << exception.what();
    ASSERT_TRUE(authentication_plugin.return_identity_handle(identity_handle, exception)) << exception.what();
}

void AccessControlTest::check_local_datareader(
        const RTPSParticipantAttributes& participant_attr,
        bool success)
{
    PermissionsHandle* access_handle;
    get_access_handle(participant_attr, &access_handle);

    SecurityException exception;

    bool result = access_plugin.check_create_datareader(
        *access_handle,
        domain_id,
        topic_name,
        partitions,
        exception);

    if (success)
    {
        ASSERT_TRUE(result) << exception.what();
    }
    else
    {
        ASSERT_FALSE(result);
    }
    ASSERT_TRUE(access_plugin.return_permissions_handle(access_handle, exception)) << exception.what();
}

void AccessControlTest::check_remote_datareader(
        const RTPSParticipantAttributes& participant_attr,
        bool success)
{
    PermissionsHandle* access_handle;
    get_access_handle(participant_attr, &access_handle);

    SecurityException exception;

    ReaderProxyData reader_proxy_data(1, 1);
    reader_proxy_data.topicName(eprosima::fastrtps::string_255(topic_name));
    reader_proxy_data.m_qos.m_partition.setNames(partitions);
    bool relay_only;
    bool result = access_plugin.check_remote_datareader(
        *access_handle,
        domain_id,
        reader_proxy_data,
        relay_only,
        exception);

    if (success)
    {
        ASSERT_TRUE(result) << exception.what();
    }
    else
    {
        ASSERT_FALSE(result);
    }
    ASSERT_TRUE(access_plugin.return_permissions_handle(access_handle, exception)) << exception.what();
}

void AccessControlTest::check_local_datawriter(
        const RTPSParticipantAttributes& participant_attr,
        bool success)
{
    PermissionsHandle* access_handle;
    get_access_handle(participant_attr, &access_handle);

    SecurityException exception;

    bool result = access_plugin.check_create_datawriter(
        *access_handle,
        domain_id,
        topic_name,
        partitions,
        exception);

    if (success)
    {
        ASSERT_TRUE(result) << exception.what();
    }
    else
    {
        ASSERT_FALSE(result);
    }
    ASSERT_TRUE(access_plugin.return_permissions_handle(access_handle, exception)) << exception.what();
}

void AccessControlTest::check_remote_datawriter(
        const RTPSParticipantAttributes& participant_attr,
        bool success)
{
    PermissionsHandle* access_handle;
    get_access_handle(participant_attr, &access_handle);

    SecurityException exception;

    WriterProxyData writer_proxy_data(1, 1);
    writer_proxy_data.topicName(eprosima::fastrtps::string_255(topic_name));
    writer_proxy_data.m_qos.m_partition.setNames(partitions);
    bool result = access_plugin.check_remote_datawriter(
        *access_handle,
        domain_id,
        writer_proxy_data,
        exception);

    if (success)
    {
        ASSERT_TRUE(result) << exception.what();
    }
    else
    {
        ASSERT_FALSE(result);
    }
    ASSERT_TRUE(access_plugin.return_permissions_handle(access_handle, exception)) << exception.what();
}

void AccessControlTest::check_all_endpoints(
        bool success)
{
    SCOPED_TRACE("topic " + topic_name + ", domain " + std::to_string(domain_id));

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, success);
    check_remote_datareader(subscriber_participant_attr, success);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, success);
    check_remote_datawriter(publisher_participant_attr, success);
}

TEST_F(AccessControlTest, validate_topic_access_ok_no_partitions)
{
    topic_name = "HelloWorldTopic_no_partitions";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, true);
    check_remote_datawriter(publisher_participant_attr, true);
}

TEST_F(AccessControlTest, validate_topic_access_fail_wildcards)
{
    topic_name = "HelloWorldTopic_*";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, false);
    check_remote_datareader(subscriber_participant_attr, false);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, false);
    check_remote_datawriter(publisher_participant_attr, false);
}

TEST_F(AccessControlTest, validate_topic_access_ok_permission_wildcards)
{
    topic_name = "HelloWorldTopic_no_partitions_wildcards_1";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, true);
    check_remote_datawriter(publisher_participant_attr, true);
}

TEST_F(AccessControlTest, validate_partition_access_ok)
{
    topic_name = "HelloWorldTopic_single_partition";
    partitions.push_back("Partition");

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, true);
    check_remote_datawriter(publisher_participant_attr, true);
}

TEST_F(AccessControlTest, validate_partition_access_fail_on_wrong_partition)
{
    topic_name = "HelloWorldTopic_single_partition";
    partitions.push_back("Partition3");

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, false);
    check_remote_datareader(subscriber_participant_attr, false);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, false);
    check_remote_datawriter(publisher_participant_attr, false);
}

TEST_F(AccessControlTest, validate_partition_access_fail_on_wildcards)
{
    topic_name = "HelloWorldTopic_single_partition";
    partitions.push_back("*");

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, false);
    check_remote_datareader(subscriber_participant_attr, false);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, false);
    check_remote_datawriter(publisher_participant_attr, false);
}

TEST_F(AccessControlTest, validate_partition_access_ok_on_subpartition)
{
    topic_name = "HelloWorldTopic_multiple_partition";
    partitions.push_back("Partition1");
    partitions.push_back("Partition2");

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, true);
    check_remote_datawriter(publisher_participant_attr, true);
}

TEST_F(AccessControlTest, validate_partition_access_fail_on_not_subpartition)
{
    topic_name = "HelloWorldTopic_multiple_partition";
    partitions.push_back("Partition1");
    partitions.push_back("Partition5");

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, false);
    check_remote_datareader(subscriber_participant_attr, false);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, false);
    check_remote_datawriter(publisher_participant_attr, false);
}

TEST_F(AccessControlTest, validate_partition_access_ok_on_permission_wildcards)
{
    topic_name = "HelloWorldTopic_partition_wildcards";
    partitions.push_back("Partition1");
    partitions.push_back("Partition2");

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, true);
    check_remote_datawriter(publisher_participant_attr, true);
}

/* Regression test for Redmine 17099 (Github 3239).
 *
 * Using a modified permissions file signed with the subscriber identity certificate should fail.
 */
TEST_F(AccessControlTest, validate_fail_on_self_signed_permissions)
{
    permissions_file = "permissions_access_control_tests_malicious.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    PermissionsHandle* access_handle;
    get_access_handle(subscriber_participant_attr, &access_handle, false);
}

/* Regression test for advisory GHSA-w33g-jmm2-8983
 *
 * Creating a participant with an expired Permissions CA should fail.
 */
TEST_F(AccessControlTest, validate_fail_on_expired_permissions_ca)
{
    permissions_ca = "expired_ca_cert.pem";
    permissions_file = "permissions_signed_by_expired_ca.smime";
    governance_file = "governance_signed_by_expired_ca.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    PermissionsHandle* access_handle;
    get_access_handle(subscriber_participant_attr, &access_handle, false);
}

/* Regression test for advisory GHSA-w33g-jmm2-8983
 *
 * Permissions signed by an intermediate CA should be valid.
 */
TEST_F(AccessControlTest, validation_ok_on_chained_ca)
{
    permissions_ca = "chainedcacert.pem";
    permissions_file = "permissions_signed_by_chained_ca.smime";
    governance_file = "governance_signed_by_chained_ca.smime";

    topic_name = "HelloWorldTopic_no_partitions";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);
    check_local_datawriter(publisher_participant_attr, true);
    check_remote_datawriter(publisher_participant_attr, true);
}

/* Regression test for advisories GHSA-j2w9-582m-j57r/
 *
 * GHSA-rg6h-2jch-hwjx/GHSA-r4gh-qh7w-jxqf
 *
 * NULL Pointer Dereferences in Permissions and Governance Parsers
 */
TEST_F(AccessControlTest, participant_creation_fail_with_empty_no_after_xml_field)
{
    permissions_ca = "maincacert.pem";
    permissions_file = "permissions_blank_not_after.smime";
    governance_file = "governance_helloworld_all_enable.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    PermissionsHandle* access_handle;
    get_access_handle(subscriber_participant_attr, &access_handle, false);

}

TEST_F(AccessControlTest, participant_creation_fail_with_empty_dds_xml_field)
{
    permissions_ca = "maincacert.pem";
    permissions_file = "permissions_blank_dds.smime";
    governance_file = "governance_helloworld_all_enable.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    PermissionsHandle* access_handle;
    get_access_handle(subscriber_participant_attr, &access_handle, false);

}

TEST_F(AccessControlTest, participant_creation_fail_with_empty_topic_expression_xml_field)
{
    permissions_ca = "maincacert.pem";
    permissions_file = "permissions_access_control_tests.smime";
    governance_file = "governance_blank_topic_expression.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    PermissionsHandle* access_handle;
    get_access_handle(subscriber_participant_attr, &access_handle, false);

}

static void set_time_zone(
        const char* time_zone)
{
#ifdef _WIN32
    _putenv_s("TZ", time_zone);
    _tzset();
#else
    if (*time_zone == '\0')
    {
        unsetenv("TZ");
    }
    else
    {
        setenv("TZ", time_zone, 1);
    }
    tzset();
#endif // _WIN32
}

// Restores TZ even if the test fails
struct TimeZoneRestorer
{
    ~TimeZoneRestorer()
    {
        set_time_zone(previous.c_str());
    }

    const std::string previous = std::getenv("TZ") != nullptr ? std::getenv("TZ") : "";
};

static std::string permissions_with_validity(
        const std::string& not_before,
        const std::string& not_after)
{
    return
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<dds>"
        "<permissions>"
        "<grant name=\"Grant\">"
        "<subject_name>CN=Main Subscriber</subject_name>"
        "<validity>"
        "<not_before>" + not_before + "</not_before>"
        "<not_after>" + not_after + "</not_after>"
        "</validity>"
        "<allow_rule>"
        "<domains><id>0</id></domains>"
        "<subscribe><topics><topic>*</topic></topics></subscribe>"
        "</allow_rule>"
        "<default>DENY</default>"
        "</grant>"
        "</permissions>"
        "</dds>";
}

TEST(PermissionsParserTest, validity_without_time_zone_is_utc)
{
    // Otherwise a UTC machine would pass even when parsing as local time
    TimeZoneRestorer restorer;
    set_time_zone("CET-1");

    const std::string xml = permissions_with_validity("2020-01-01T00:00:00", "2030-01-01T00:00:00");

    PermissionsParser parser;
    ASSERT_TRUE(parser.parse_stream(xml.c_str(), xml.size()));

    PermissionsData data;
    parser.swap(data);
    ASSERT_EQ(data.grants.size(), 1u);
    EXPECT_EQ(data.grants[0].validity.not_before, static_cast<std::time_t>(1577836800));
    EXPECT_EQ(data.grants[0].validity.not_after, static_cast<std::time_t>(1893456000));
}

TEST(PermissionsParserTest, validity_time_zone_is_applied)
{
    TimeZoneRestorer restorer;
    set_time_zone("CET-1");

    const std::string xml = permissions_with_validity("2020-01-01T00:00:00.500Z", "2030-01-01T02:00:00+02:00");

    PermissionsParser parser;
    ASSERT_TRUE(parser.parse_stream(xml.c_str(), xml.size()));

    PermissionsData data;
    parser.swap(data);
    ASSERT_EQ(data.grants.size(), 1u);
    EXPECT_EQ(data.grants[0].validity.not_before, static_cast<std::time_t>(1577836800));
    EXPECT_EQ(data.grants[0].validity.not_after, static_cast<std::time_t>(1893456000));
}

TEST(PermissionsParserTest, validity_with_invalid_time_zone_fails)
{
    for (const char* not_after : {"2030-01-01T00:00:00+0200", "2030-01-01T00:00:00+15:00", "2030-01-01T00:00:00 UTC"})
    {
        const std::string xml = permissions_with_validity("2020-01-01T00:00:00", not_after);

        PermissionsParser parser;
        EXPECT_FALSE(parser.parse_stream(xml.c_str(), xml.size())) << not_after;
    }
}

/**
 * @test Regression test for local grant domain filtering.
 *
 * The local grant must only keep the rules applying to the participant's domain.
 * Permissions file only allows domains [0, 230], so creating a participant on domain 231 should fail.
 */
TEST_F(AccessControlTest, participant_creation_fail_on_domain_not_in_grant)
{
    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    SecurityException exception;
    PermissionsHandle* access_handle = nullptr;

    // Domain allowed by the grant
    domain_id = 0;
    get_access_handle(subscriber_participant_attr, &access_handle);
    ASSERT_NE(access_handle, nullptr);
    EXPECT_TRUE(access_plugin.check_create_participant(*access_handle, domain_id, exception)) << exception.what();
    ASSERT_TRUE(access_plugin.return_permissions_handle(access_handle, exception)) << exception.what();

    // Domain not allowed by the grant
    domain_id = 231;
    access_handle = nullptr;
    get_access_handle(subscriber_participant_attr, &access_handle);
    ASSERT_NE(access_handle, nullptr);
    EXPECT_FALSE(access_plugin.check_create_participant(*access_handle, domain_id, exception));
    ASSERT_TRUE(access_plugin.return_permissions_handle(access_handle, exception)) << exception.what();
}

/**
 * @test Regression test for local grant domain filtering.
 *
 * Permissions allow each topic in a single domain: HelloWorldTopic_domain_5 on domain 5 and
 * HelloWorldTopic_domain_10 on domain 10. Local endpoints must only be created on the topic
 * allowed in the participant's domain.
 */
TEST_F(AccessControlTest, validate_topic_access_fail_on_topic_allowed_in_other_domain)
{
    permissions_file = "permissions_domain_filtered_grant.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);
    RTPSParticipantAttributes publisher_participant_attr;
    fill_publisher_participant_security_attributes(publisher_participant_attr);

    domain_id = 10;

    topic_name = "HelloWorldTopic_domain_10";
    check_local_datareader(subscriber_participant_attr, true);
    check_local_datawriter(publisher_participant_attr, true);

    topic_name = "HelloWorldTopic_domain_5";
    check_local_datareader(subscriber_participant_attr, false);
    check_local_datawriter(publisher_participant_attr, false);

    domain_id = 5;

    topic_name = "HelloWorldTopic_domain_5";
    check_local_datareader(subscriber_participant_attr, true);
    check_local_datawriter(publisher_participant_attr, true);

    topic_name = "HelloWorldTopic_domain_10";
    check_local_datareader(subscriber_participant_attr, false);
    check_local_datawriter(publisher_participant_attr, false);
}

/**
 * @test Regression test for advisories GHSA-v4pv-m292-pvvr and GHSA-rm47-vw8g-58r6.
 *
 * Each criteria of a rule binds its topics to its own partitions. The permissions allow, in the same rule,
 * HelloWorldTopic_criteria_A on PartitionA, HelloWorldTopic_criteria_B on PartitionB and
 * HelloWorldTopic_criteria_C on the default partition. A topic must not use the partitions of another criteria.
 */
TEST_F(AccessControlTest, validate_partition_access_fail_on_partition_of_other_criteria)
{
    permissions_file = "permissions_cross_criteria.smime";

    // Pairs allowed by the permissions
    topic_name = "HelloWorldTopic_criteria_A";
    partitions = {"PartitionA"};
    check_all_endpoints(true);

    topic_name = "HelloWorldTopic_criteria_B";
    partitions = {"PartitionB"};
    check_all_endpoints(true);

    topic_name = "HelloWorldTopic_criteria_C";
    partitions.clear();
    check_all_endpoints(true);

    // Partition allowed only for another topic
    topic_name = "HelloWorldTopic_criteria_A";
    partitions = {"PartitionB"};
    check_all_endpoints(false);

    topic_name = "HelloWorldTopic_criteria_B";
    partitions = {"PartitionA"};
    check_all_endpoints(false);

    // Only one of the partitions is allowed for the topic
    topic_name = "HelloWorldTopic_criteria_A";
    partitions = {"PartitionA", "PartitionB"};
    check_all_endpoints(false);

    // Default partition allowed only for another topic
    topic_name = "HelloWorldTopic_criteria_A";
    partitions.clear();
    check_all_endpoints(false);

    // Partition of another criteria for a topic without partitions
    topic_name = "HelloWorldTopic_criteria_C";
    partitions = {"PartitionA"};
    check_all_endpoints(false);
}

/**
 * @test Regression test for advisory GHSA-hx35-cfvv-j7hm.
 *
 * Endpoint partitions may contain wildcards, and discovery matches them in both directions.
 * A wildcard partition must only be allowed when every partition it matches is allowed by the permissions.
 * The permissions allow Partition? on HelloWorldTopic_partition_question_mark and Partition* on
 * HelloWorldTopic_partition_star.
 */
TEST_F(AccessControlTest, validate_partition_access_fail_on_wildcard_partition_wider_than_permissions)
{
    permissions_file = "permissions_partition_wildcards.smime";

    topic_name = "HelloWorldTopic_partition_question_mark";

    // Allowed partitions
    for (const char* partition : {"Partition1", "Partition?"})
    {
        partitions = {partition};
        check_all_endpoints(true);
    }

    // Partitions matching partitions not allowed by Partition?
    for (const char* partition : {"Partition*", "Partition1*", "Partition??", "*Partition?", "*", "Partition1?",
                                  "Partition[12]"})
    {
        partitions = {partition};
        check_all_endpoints(false);
    }

    topic_name = "HelloWorldTopic_partition_star";

    // Allowed partitions
    for (const char* partition : {"Partition", "Partition1", "Partition?", "Partition*", "Partition1*",
                                  "Partition*1", "Partition??", "Partition[12]"})
    {
        partitions = {partition};
        check_all_endpoints(true);
    }

    // Partitions matching partitions not allowed by Partition*
    for (const char* partition : {"*", "Part*", "?artition", "*Partition", "Partitio?"})
    {
        partitions = {partition};
        check_all_endpoints(false);
    }
}

/**
 * @test Regression test for advisory GHSA-3h5g-pcx7-88g6.
 *
 * The first grant of the permissions has a subject that repeats the ST attribute of the subscriber's subject,
 * instead of its C attribute, and allows HelloWorldTopic_privileged.
 * The subscriber must get its own grant, which only allows HelloWorldTopic_regular.
 */
TEST_F(AccessControlTest, validate_grant_fail_on_subject_with_repeated_attribute)
{
    permissions_file = "permissions_duplicate_dn_attributes.smime";

    RTPSParticipantAttributes subscriber_participant_attr;
    fill_subscriber_participant_security_attributes(subscriber_participant_attr);

    topic_name = "HelloWorldTopic_regular";
    check_local_datareader(subscriber_participant_attr, true);
    check_remote_datareader(subscriber_participant_attr, true);

    topic_name = "HelloWorldTopic_privileged";
    check_local_datareader(subscriber_participant_attr, false);
    check_remote_datareader(subscriber_participant_attr, false);
}

/**
 * @test Regression test for advisory GHSA-r52w-32r3-mq5q.
 *
 * A domain range without max has no upper bound.
 * The permissions deny HelloWorldTopic_deny_open_range from domain 1 on, before allowing it on domains [0, 230],
 * and allow HelloWorldTopic_allow_open_range from domain 5 on.
 */
TEST_F(AccessControlTest, validate_topic_access_on_domain_range_without_max)
{
    permissions_file = "permissions_open_domain_range.smime";

    topic_name = "HelloWorldTopic_deny_open_range";

    domain_id = 0;
    check_all_endpoints(true);

    for (uint32_t domain : {1u, 2u, 230u})
    {
        domain_id = domain;
        check_all_endpoints(false);
    }

    topic_name = "HelloWorldTopic_allow_open_range";

    for (uint32_t domain : {0u, 4u})
    {
        domain_id = domain;
        check_all_endpoints(false);
    }

    for (uint32_t domain : {5u, 6u, 230u})
    {
        domain_id = domain;
        check_all_endpoints(true);
    }
}

static bool parse_domain_id_range(
        const std::string& range,
        Domains& domains)
{
    tinyxml2::XMLDocument document;
    const std::string xml = "<domains><id_range>" + range + "</id_range></domains>";
    EXPECT_EQ(tinyxml2::XML_SUCCESS, document.Parse(xml.c_str()));
    return parse_domain_id_set(document.RootElement(), domains);
}

TEST(AccessControlParserTest, parse_domain_id_range)
{
    using Range = std::pair<std::uint32_t, std::uint32_t>;

    const std::vector<std::pair<std::string, Range>> valid_ranges {
        {"<min>3</min><max>5</max>", {3u, 5u}},
        {"<min>3</min>", {3u, std::numeric_limits<std::uint32_t>::max()}},
        {"<max>5</max>", {0u, 5u}},
    };

    for (const auto& valid_range : valid_ranges)
    {
        Domains domains;
        EXPECT_TRUE(parse_domain_id_range(valid_range.first, domains)) << valid_range.first;
        EXPECT_EQ(std::vector<Range>{valid_range.second}, domains.ranges) << valid_range.first;
    }

    // Unexpected tags must not be ignored, since that could widen the range
    const std::vector<std::string> invalid_ranges {
        "<min>3</min><maximum>5</maximum>",
        "<min>3</min><max>5</max><max>7</max>",
        "<max>5</max><min>3</min>",
        "<max>5</max><max>7</max>",
    };

    for (const auto& invalid_range : invalid_ranges)
    {
        Domains domains;
        EXPECT_FALSE(parse_domain_id_range(invalid_range, domains)) << invalid_range;
    }
}

int main(
        int argc,
        char** argv)
{
    testing::InitGoogleTest(&argc, argv);

    if (!::testing::GTEST_FLAG(list_tests))
    {
        certs_path = std::getenv("CERTS_PATH");

        if (certs_path == nullptr)
        {
            std::cout << "Cannot get enviroment variable CERTS_PATH" << std::endl;
            exit(-1);
        }
    }

    return RUN_ALL_TESTS();
}
