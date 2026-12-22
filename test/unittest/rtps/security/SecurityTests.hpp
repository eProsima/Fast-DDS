// Copyright 2018 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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

#ifndef __TEST_UNITTEST_RTPS_SECURITY_SECURITYTESTS_HPP__
#define __TEST_UNITTEST_RTPS_SECURITY_SECURITYTESTS_HPP__

#include <rtps/participant/RTPSParticipantImpl.h>
#include <fastrtps/rtps/security/common/Handle.h>
#include <rtps/security/MockAuthenticationPlugin.h>
#include <rtps/security/MockCryptographyPlugin.h>
#include <fastrtps/rtps/writer/StatelessWriter.h>
#include <fastrtps/rtps/writer/StatefulWriter.h>
#include <fastrtps/rtps/history/WriterHistory.h>
#include <fastrtps/rtps/reader/StatelessReader.h>
#include <fastrtps/rtps/reader/StatefulReader.h>
#include <fastrtps/rtps/history/ReaderHistory.h>
#include <fastrtps/rtps/builtin/data/ParticipantProxyData.h>
#include <rtps/security/SecurityPluginFactory.h>
#include <rtps/security/SecurityManager.h>
#include <fastrtps/rtps/security/accesscontrol/ParticipantSecurityAttributes.h>
#include <fastrtps/rtps/builtin/discovery/participant/PDP.h>
#include <fastrtps/utils/IPLocator.h>

#include <gtest/gtest.h>

using namespace eprosima::fastrtps::rtps;
using namespace eprosima::fastrtps::rtps::security;
using namespace ::testing;

class SecurityTest;

class MockIdentity
{
public:

    static const char* const class_id_;
};

typedef HandleImpl<MockIdentity, SecurityTest> MockIdentityHandle;

class MockHandshake
{
public:

    static const char* const class_id_;
};

typedef HandleImpl<MockHandshake, SecurityTest> MockHandshakeHandle;

typedef HandleImpl<SharedSecret, SecurityTest> MockSharedSecretHandle;

class MockParticipantCrypto
{
public:

    static const char* const class_id_;
};

typedef HandleImpl<MockParticipantCrypto, SecurityTest> MockParticipantCryptoHandle;

class MockDatawriterCrypto
{
public:

    static const char* const class_id_;
};

typedef HandleImpl<MockDatawriterCrypto, SecurityTest> MockDatawriterCryptoHandle;

class MockDatareaderCrypto
{
public:

    static const char* const class_id_;
};

typedef HandleImpl<MockDatareaderCrypto, SecurityTest> MockDatareaderCryptoHandle;

struct SecurityTestsGlobalDefaultValues
{
    // Default Values
    RTPSParticipantAttributes pattr;

    SecurityTestsGlobalDefaultValues()
    {
        ::testing::DefaultValue<const RTPSParticipantAttributes&>::Set(pattr);
    }

};

static SecurityTestsGlobalDefaultValues g_security_default_values_;

class SecurityTest : public ::testing::Test
{
protected:

    virtual void SetUp()
    {
        ::testing::DefaultValue<const NetworkFactory&>::Set(network);
        SecurityPluginFactory::set_auth_plugin(auth_plugin_);
        SecurityPluginFactory::set_crypto_plugin(crypto_plugin_);
        fill_participant_key(guid);
    }

    virtual void TearDown()
    {
        SecurityPluginFactory::release_auth_plugin();
        SecurityPluginFactory::release_crypto_plugin();

        ::testing::DefaultValue<const GUID_t&>::Clear();
        ::testing::DefaultValue<CDRMessage_t>::Clear();
        ::testing::DefaultValue<const ParticipantSecurityAttributes&>::Clear();
    }

    void fill_participant_key(
            GUID_t& participant_key)
    {
        participant_key.guidPrefix.value[0] = 1;
        participant_key.guidPrefix.value[1] = 2;
        participant_key.guidPrefix.value[2] = 3;
        participant_key.guidPrefix.value[3] = 4;
        participant_key.guidPrefix.value[4] = 5;
        participant_key.guidPrefix.value[5] = 6;
        participant_key.guidPrefix.value[6] = 7;
        participant_key.guidPrefix.value[7] = 8;
        participant_key.guidPrefix.value[8] = 9;
        participant_key.guidPrefix.value[9] = 10;
        participant_key.guidPrefix.value[10] = 11;
        participant_key.guidPrefix.value[11] = 12;
        participant_key.entityId.value[0] = 0x0;
        participant_key.entityId.value[1] = 0x0;
        participant_key.entityId.value[2] = 0x1;
        participant_key.entityId.value[3] = 0xc1;
    }

    /**
     * Handshake message token with the participant data (c.pdata) and challenge (challenge1) of the remote participant,
     * as the authentication plugin sends them. The security manager uses the participant data once the handshake
     * authenticates it, and the challenge to tell the handshake request being replied from others.
     *
     * @param challenge Value of the octets of the challenge.
     * @param other_guid Whether the participant data has the GUID of another participant.
     */
    HandshakeMessageToken handshake_token(
            octet challenge = 1,
            bool other_guid = false)
    {
        ParticipantProxyData data(participant_data_);
        fill_participant_key(data.m_guid);
        if (other_guid)
        {
            data.m_guid.guidPrefix.value[11] ^= 0xFF;
        }
        Locator_t locator;
        IPLocator::setIPv4(locator, 192, 168, 1, 1);
        locator.port = 7410;
        data.metatraffic_locators.add_unicast_locator(locator);

        CDRMessage_t msg(data.get_serialized_size(false));
        msg.msg_endian = BIGEND;
        EXPECT_TRUE(data.writeToCDRMessage(&msg, false));

        BinaryProperty property;
        property.name("c.pdata");
        property.propagate(true);
        property.value().assign(msg.buffer, msg.buffer + msg.length);
        HandshakeMessageToken token;
        token.binary_properties().push_back(std::move(property));

        BinaryProperty challenge_property;
        challenge_property.name("challenge1");
        challenge_property.propagate(true);
        challenge_property.value().assign(32, challenge);
        token.binary_properties().push_back(std::move(challenge_property));
        return token;
    }

    void initialization_ok();

    void initialization_auth_ok();

    void request_process_ok(
            CacheChange_t** request_message_change = nullptr);

    void reply_process_ok(
            CacheChange_t** reply_message_change = nullptr);

    void final_message_process_ok(
            CacheChange_t** final_message_change = nullptr);

    void expect_kx_exchange(
            CacheChange_t& kx_change_to_add,
            CacheChange_t* kx_change_to_remove);

    void destroy_manager_and_change(
            CacheChange_t*& change,
            bool was_added = true);

public:

    SecurityTest()
        : SecurityTest(
                g_security_default_values_.pattr)
    {
    }

    explicit SecurityTest(
            const RTPSParticipantAttributes& pattr)
        : auth_plugin_(new MockAuthenticationPlugin())
        , crypto_plugin_(new MockCryptographyPlugin())
        , stateless_writer_(nullptr)
        , stateless_reader_(nullptr)
        , volatile_writer_(nullptr)
        , volatile_reader_(nullptr)
        , manager_([this, pattr]()
                {
                    participant_.getAttributes() = pattr; return &participant_;
                }())
        , participant_data_(c_default_RTPSParticipantAllocationAttributes)
        , default_cdr_message(RTPSMESSAGE_DEFAULT_SIZE)
    {
        // enforce deleter due to handle destructor protected nature
        local_participant_crypto_handle_.reset(
            new MockParticipantCryptoHandle,
            [](MockParticipantCryptoHandle* p)
            {
                delete p;
            });
    }

    ~SecurityTest()
    {
    }

    MockAuthenticationPlugin* auth_plugin_;
    MockCryptographyPlugin* crypto_plugin_;
    ::testing::NiceMock<RTPSParticipantImpl> participant_;
    ::testing::NiceMock<StatelessWriter>* stateless_writer_;
    ::testing::NiceMock<StatelessReader>* stateless_reader_;
    ::testing::StrictMock<StatefulWriter>* volatile_writer_;
    ::testing::NiceMock<StatefulReader>* volatile_reader_;
    PDP pdp_;
    SecurityManager manager_;

    // handles
    MockIdentityHandle local_identity_handle_;
    MockIdentityHandle remote_identity_handle_;
    MockHandshakeHandle handshake_handle_;

    std::shared_ptr<ParticipantCryptoHandle> local_participant_crypto_handle_;
    ParticipantProxyData participant_data_;
    ParticipantSecurityAttributes security_attributes_;
    PropertyPolicy participant_properties_;
    bool security_activated_;

    // Default Values
    NetworkFactory network;
    GUID_t guid;
    CDRMessage_t default_cdr_message;

    // handle factory for the tests
    template<class T>
    typename std::enable_if<std::is_base_of<Handle, T>::value, T&>::type
    get_handle() const
    {
        return *new T;
    }

    // specialization for shared_ptrs doesn't need return method
    template<class T>
    typename std::enable_if<std::is_base_of<Handle, T>::value, std::shared_ptr<Handle>>::type
    get_sh_ptr() const
    {
        return std::dynamic_pointer_cast<Handle>(
            std::shared_ptr<T>(
                new T,
                [](T* p)
                {
                    delete p;
                }));
    }

    template<class T>
    typename std::enable_if<std::is_base_of<Handle, T>::value, void>::type
    return_handle(
            T& h) const
    {
        delete &h;
    }

};

#endif // __TEST_UNITTEST_RTPS_SECURITY_SECURITYTESTS_HPP__
