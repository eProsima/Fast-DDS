// Copyright 2016 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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

#ifndef _UNITTEST_SECURITY_CRYPTOGRAPHY_CRYPTOGRAPHYPLUGINTESTS_HPP_
#define _UNITTEST_SECURITY_CRYPTOGRAPHY_CRYPTOGRAPHYPLUGINTESTS_HPP_

// RAND_set_rand_method() is deprecated since OpenSSL 3.0
#define OPENSSL_SUPPRESS_DEPRECATED

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <openssl/rand.h>

#include <fastdds/rtps/common/CDRMessage_t.hpp>

#include <security/accesscontrol/AccessPermissionsHandle.h>
#include <security/authentication/PKIIdentityHandle.h>
#include <security/cryptography/AESGCMGMAC.h>
#include <mock/rtps/security/MockAccessControlPlugin.h>
#include <mock/rtps/security/MockAuthenticationPlugin.h>

class CryptographyPluginTest : public ::testing::Test
{
protected:

    // Mock the handles to avoid cast issues
    using SharedSecretHandle = eprosima::fastdds::rtps::security::MockAuthenticationPlugin::SharedSecretHandle;
    using PKIIdentityHandle = eprosima::fastdds::rtps::security::MockAuthenticationPlugin::PKIIdentityHandle;
    using AccessPermissionsHandle =
            eprosima::fastdds::rtps::security::MockAccessControlPlugin::AccessPermissionsHandle;

    virtual void SetUp()
    {
        using namespace eprosima::fastdds::rtps::security;

        eprosima::fastdds::rtps::PropertyPolicy m_propertypolicy;

        CryptoPlugin = new eprosima::fastdds::rtps::security::AESGCMGMAC();

        // Delegate SharedSecret creation to an actual implementation
        ON_CALL(auth_plugin, get_shared_secret)
                .WillByDefault([this](
                    const HandshakeHandle&,
                    SecurityException&)
                {
                    return auth_plugin.get_dummy_shared_secret();
                });

        // Delegate SharedSecret disposal to an actual implementation
        ON_CALL(auth_plugin, return_sharedsecret_handle)
                .WillByDefault([this](
                    std::shared_ptr<SecretHandle>& sh,
                    SecurityException&)
                {
                    return auth_plugin.return_dummy_sharedsecret(sh);
                });

        // Delegate identity handle creation to an actual implementation
        ON_CALL(auth_plugin, get_identity_handle)
                .WillByDefault([this](SecurityException&)
                {
                    return auth_plugin.get_dummy_identity_handle();
                });

        // Delegate identity handle disposal to an actual implementation
        ON_CALL(auth_plugin, return_identity_handle)
                .WillByDefault([this](
                    IdentityHandle* ih,
                    SecurityException&)
                {
                    return auth_plugin.return_dummy_identity_handle(ih);
                });
    }

    virtual void TearDown()
    {
        delete CryptoPlugin;
    }

public:

    CryptographyPluginTest()
        : CryptoPlugin(nullptr)
    {
    }

    eprosima::fastdds::rtps::security::AESGCMGMAC* CryptoPlugin;
    ::testing::NiceMock<eprosima::fastdds::rtps::security::MockAuthenticationPlugin> auth_plugin;
    ::testing::NiceMock<eprosima::fastdds::rtps::security::MockAccessControlPlugin> access_plugin;
};

// Remove the only receiver_specific_mac from the postfix at the end of an encoded message
static void remove_receiver_specific_mac(
        eprosima::fastdds::rtps::CDRMessage_t& message,
        uint8_t postfix_id)
{
    constexpr uint32_t mac_size = 4 + 16;
    constexpr uint32_t postfix_size = 4 + 16 + 4 + mac_size;

    ASSERT_GE(message.length, postfix_size);
    eprosima::fastdds::rtps::octet* postfix = &message.buffer[message.length - postfix_size];
    ASSERT_EQ(postfix_id, postfix[0]);

    bool little_endian = (postfix[1] & 0x01) != 0;
    uint16_t length = little_endian ?
            static_cast<uint16_t>(postfix[2] | (postfix[3] << 8)) :
            static_cast<uint16_t>((postfix[2] << 8) | postfix[3]);
    ASSERT_EQ(postfix_size - 4, length);

    // Check that there is a single receiver_specific_mac (its length is always big endian)
    ASSERT_EQ(0, postfix[20]);
    ASSERT_EQ(0, postfix[21]);
    ASSERT_EQ(0, postfix[22]);
    ASSERT_EQ(1, postfix[23]);

    length = static_cast<uint16_t>(length - mac_size);
    postfix[2] = static_cast<eprosima::fastdds::rtps::octet>(little_endian ? length : length >> 8);
    postfix[3] = static_cast<eprosima::fastdds::rtps::octet>(little_endian ? length >> 8 : length);
    postfix[23] = 0;
    message.length -= mac_size;
}

TEST_F(CryptographyPluginTest, factory_CreateLocalParticipantHandle)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> target =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    AESGCMGMAC_ParticipantCryptoHandle& local_participant = AESGCMGMAC_ParticipantCryptoHandle::narrow(*target);

    ASSERT_FALSE(local_participant.nil());

    ASSERT_GT(local_participant->Participant2ParticipantKeyMaterial.size(), 0ul);
    ASSERT_GT(local_participant->Participant2ParticipantKxKeyMaterial.size(), 0ul);

    ASSERT_TRUE((local_participant->ParticipantKeyMaterial.transformation_kind ==
            c_transfrom_kind_aes256_gcm));
    ASSERT_TRUE((local_participant->Participant2ParticipantKeyMaterial.at(0).transformation_kind ==
            c_transfrom_kind_aes256_gcm));
    ASSERT_TRUE((local_participant->Participant2ParticipantKxKeyMaterial.at(0).transformation_kind ==
            c_transfrom_kind_aes256_gcm));

    ASSERT_FALSE( std::all_of(local_participant->ParticipantKeyMaterial.master_salt.begin(),
            local_participant->ParticipantKeyMaterial.master_salt.end(), [](uint8_t i)
            {
                return i == 0;
            }));
    ASSERT_FALSE( std::all_of(local_participant->Participant2ParticipantKeyMaterial.at(0).master_salt.begin(),
            local_participant->Participant2ParticipantKeyMaterial.at(0).master_salt.end(), [](uint8_t i)
            {
                return i == 0;
            }));
    ASSERT_FALSE( std::all_of(local_participant->Participant2ParticipantKxKeyMaterial.at(0).master_salt.begin(),
            local_participant->Participant2ParticipantKxKeyMaterial.at(0).master_salt.end(), [](uint8_t i)
            {
                return i == 0;
            }));

    ASSERT_FALSE( std::all_of(local_participant->ParticipantKeyMaterial.master_sender_key.begin(),
            local_participant->ParticipantKeyMaterial.master_sender_key.end(), [](uint8_t i)
            {
                return i == 0;
            }));
    ASSERT_FALSE( std::all_of(local_participant->Participant2ParticipantKeyMaterial.at(0).master_sender_key.begin(),
            local_participant->Participant2ParticipantKeyMaterial.at(0).master_sender_key.end(), [](uint8_t i)
            {
                return i == 0;
            }));
    ASSERT_FALSE( std::all_of(local_participant->Participant2ParticipantKxKeyMaterial.at(0).master_sender_key.begin(),
            local_participant->Participant2ParticipantKxKeyMaterial.at(0).master_sender_key.end(), [](uint8_t i)
            {
                return i == 0;
            }));

    ASSERT_FALSE( std::any_of(local_participant->ParticipantKeyMaterial.receiver_specific_key_id.begin(),
            local_participant->ParticipantKeyMaterial.receiver_specific_key_id.end(), [](uint8_t i)
            {
                return i != 0;
            }));
    ASSERT_FALSE( std::all_of(local_participant->Participant2ParticipantKeyMaterial.at(
                0).receiver_specific_key_id.begin(),
            local_participant->Participant2ParticipantKeyMaterial.at(0).receiver_specific_key_id.end(), [](uint8_t i)
            {
                return i == 0;
            }));
    ASSERT_FALSE( std::all_of(local_participant->Participant2ParticipantKxKeyMaterial.at(0).receiver_specific_key_id.
                    begin(),
            local_participant->Participant2ParticipantKxKeyMaterial.at(0).receiver_specific_key_id.end(),
            [](uint8_t i)
            {
                return i == 0;
            }));

    //Release resources and check the handle is indeed empty
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);

    CryptoPlugin->keyfactory()->unregister_participant(target, exception);
}


TEST_F(CryptographyPluginTest, factory_RegisterRemoteParticipant)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> local =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    ASSERT_TRUE(local);

    //Dissect results to check correct creation

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    std::shared_ptr<ParticipantCryptoHandle> remote_A =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*local, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> remote_B =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*local, i_handle, perm_handle,
                    *shared_secret, exception);

    ASSERT_TRUE(remote_A);
    ASSERT_TRUE(remote_B);

    AESGCMGMAC_ParticipantCryptoHandle& remote_participant_A =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*remote_A);
    AESGCMGMAC_ParticipantCryptoHandle& remote_participant_B =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*remote_B);

    //Check the presence of both remote P2PKeyMaterial and P2PKxKeyMaterial
    ASSERT_TRUE(remote_participant_A->Participant2ParticipantKeyMaterial.size() == 1);
    ASSERT_TRUE(remote_participant_B->Participant2ParticipantKeyMaterial.size() == 1);
    ASSERT_TRUE(remote_participant_A->Participant2ParticipantKxKeyMaterial.size() == 1);
    ASSERT_TRUE(remote_participant_B->Participant2ParticipantKxKeyMaterial.size() == 1);
    //Check that both remoteKeysMaterials have unique IDS (keys are the same since they use the same source material
    ASSERT_TRUE(remote_participant_A->Participant2ParticipantKeyMaterial.at(
                0).sender_key_id == remote_participant_B->Participant2ParticipantKeyMaterial.at(0).sender_key_id);
    //KxKeys should be the same since they derive from the same Shared Secret although Keys should not
    ASSERT_TRUE(remote_participant_A->Participant2ParticipantKeyMaterial.at(
                0).master_receiver_specific_key != remote_participant_B->Participant2ParticipantKeyMaterial.at(
                0).master_receiver_specific_key);
    ASSERT_TRUE(remote_participant_A->Participant2ParticipantKxKeyMaterial.at(
                0).master_sender_key == remote_participant_B->Participant2ParticipantKxKeyMaterial.at(
                0).master_sender_key);

    CryptoPlugin->keyfactory()->unregister_participant(remote_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(remote_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(local, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression test for advisory GHSA-cvh7-h3gw-cf42.
 * Unregistering a participant handle that is still in use elsewhere reports an error, and does not leave the handle
 * referencing the exception of the caller.
 */
TEST_F(CryptographyPluginTest, factory_unregister_participant_with_outstanding_handle)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> local =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    ASSERT_TRUE(local);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    std::shared_ptr<ParticipantCryptoHandle> remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*local, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(remote);

    // Keep another copy alive (e.g. a receive thread decoding a message)
    std::shared_ptr<ParticipantCryptoHandle> outstanding = remote;

    {
        SecurityException unregister_exception;
        EXPECT_FALSE(CryptoPlugin->keyfactory()->unregister_participant(remote, unregister_exception));
        EXPECT_STREQ("Outstanding works on the crypto handle", unregister_exception.what());
        EXPECT_FALSE(remote);
    }

    // Check the handle does not keep a reference to the caller exception
    EXPECT_EQ(nullptr, AESGCMGMAC_ParticipantCryptoHandle::narrow(*outstanding)->exception_);

    // Release the last copy from another thread
    std::thread releaser([&outstanding]()
            {
                outstanding.reset();
            });
    releaser.join();
    EXPECT_FALSE(outstanding);

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(local, exception));

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, exchange_CDRSerializenDeserialize){

    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> ParticipantA =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    AESGCMGMAC_ParticipantCryptoHandle& Participant_A =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*ParticipantA);

    KeyMaterial_AES_GCM_GMAC base = Participant_A->ParticipantKeyMaterial;

    std::vector<uint8_t> serialized = CryptoPlugin->keyexchange()->KeyMaterialCDRSerialize(base);
    KeyMaterial_AES_GCM_GMAC result;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->KeyMaterialCDRDeserialize(result, &serialized));
    ASSERT_TRUE(
        (base.transformation_kind == result.transformation_kind) &&
        (base.master_salt == result.master_salt) &&
        (base.sender_key_id == result.sender_key_id) &&
        (base.master_sender_key == result.master_sender_key) &&
        (base.receiver_specific_key_id == result.receiver_specific_key_id) &&
        (base.master_receiver_specific_key == result.master_receiver_specific_key)
        );

    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, exchange_ParticipantCryptoTokens)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Create ParticipantA and ParticipantB
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    ASSERT_TRUE(ParticipantA && ParticipantB);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantB, i_handle, perm_handle,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *ParticipantA,
        *ParticipantA_remote, exception)
        );
    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *ParticipantB,
        *ParticipantB_remote, exception)
        );

    //Set ParticipantA token into ParticipantB and viceversa
    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantA, *ParticipantA_remote,
        ParticipantB_CryptoTokens, exception)
        );
    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantB, *ParticipantB_remote,
        ParticipantA_CryptoTokens, exception)
        );

    //Check that ParticipantB's KeyMaterial is congruent with ParticipantA and viceversa
    AESGCMGMAC_ParticipantCryptoHandle& Participant_A_remote =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*ParticipantA_remote);
    AESGCMGMAC_ParticipantCryptoHandle& Participant_B_remote =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*ParticipantB_remote);

    ASSERT_TRUE(Participant_A_remote->RemoteParticipant2ParticipantKeyMaterial.size() == 1);
    ASSERT_TRUE(Participant_B_remote->RemoteParticipant2ParticipantKeyMaterial.size() == 1);
    ASSERT_TRUE(Participant_A_remote->Participant2ParticipantKeyMaterial.at(
                0).master_sender_key == Participant_B_remote->RemoteParticipant2ParticipantKeyMaterial.at(
                0).master_sender_key);
    ASSERT_TRUE(Participant_B_remote->Participant2ParticipantKeyMaterial.at(
                0).master_sender_key == Participant_A_remote->RemoteParticipant2ParticipantKeyMaterial.at(
                0).master_sender_key);

    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression for redmine issue #25674: a CryptoToken whose key length exceeds 32 bytes
 * must be rejected, not copied into the fixed-size key arrays.
 */
TEST_F(CryptographyPluginTest, exchange_participant_crypto_tokens_malicious_key_material)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);
    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    // One matched remote participant is enough to receive a CryptoToken.
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    ASSERT_TRUE(ParticipantA);

    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantA_remote);

    // Valid KeyMaterial except for a master_salt length of 255.
    std::vector<uint8_t> malicious_keymat(300, 0xAA);
    malicious_keymat[3] = 1; // transformation_kind
    malicious_keymat[7] = 0xFF; // master_salt key_len

    ParticipantCryptoTokenSeq malicious_tokens;
    ParticipantCryptoToken token;
    token.class_id() = std::string("DDS:Crypto:AES_GCM_GMAC");
    eprosima::fastdds::rtps::BinaryProperty prop;
    prop.name() = std::string("dds.cryp.keymat");
    prop.value() = malicious_keymat;
    prop.propagate(true);
    token.binary_properties().push_back(std::move(prop));
    malicious_tokens.push_back(std::move(token));

    EXPECT_FALSE(
        CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantA, *ParticipantA_remote,
        malicious_tokens, exception)
        );

    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, transform_RTPSMessage)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Create ParticipantA and ParticipantB
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    ASSERT_TRUE(ParticipantA && ParticipantB);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantB, i_handle, perm_handle,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *ParticipantA,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *ParticipantB,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantA, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantB, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Perform sample message exchange
    eprosima::fastdds::rtps::CDRMessage_t plain_rtps_message(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_rtps_message(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t decoded_rtps_message(RTPSMESSAGE_DEFAULT_SIZE);

    char message[] = "RPTSMessage"; //Length 11
    memcpy(plain_rtps_message.buffer, message, 11);
    plain_rtps_message.length = 11;

    std::shared_ptr<ParticipantCryptoHandle> unintended_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle, perm_handle,
                    *shared_secret, exception);
    std::vector<std::shared_ptr<ParticipantCryptoHandle>> receivers;

    //Send message to intended participant
    receivers.push_back(ParticipantA_remote);
    receivers.push_back(unintended_remote);
    for (int i = 0; i < 50; i++)
    {
        ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_rtps_message(encoded_rtps_message, plain_rtps_message,
                *ParticipantA, receivers, exception));
        encoded_rtps_message.pos = 0;
        ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_rtps_message(decoded_rtps_message, encoded_rtps_message,
                *ParticipantB, *ParticipantB_remote, exception));
        ASSERT_TRUE(plain_rtps_message.length == decoded_rtps_message.length);
        ASSERT_TRUE(memcmp(plain_rtps_message.buffer, decoded_rtps_message.buffer, decoded_rtps_message.length) == 0);
        plain_rtps_message.pos = 0;
        encoded_rtps_message.pos = 0;
        encoded_rtps_message.length = 0;
        decoded_rtps_message.pos = 0;
        decoded_rtps_message.length = 0;
    }
    //Send message to unintended participant

    receivers.clear();
    receivers.push_back(unintended_remote);
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_rtps_message(encoded_rtps_message, plain_rtps_message,
            *ParticipantA, receivers, exception));
    encoded_rtps_message.pos = 0;
    ASSERT_FALSE(CryptoPlugin->cryptotransform()->decode_rtps_message(decoded_rtps_message, encoded_rtps_message,
            *ParticipantB, *ParticipantB_remote, exception));
    plain_rtps_message.pos = 0;
    encoded_rtps_message.pos = 0;
    encoded_rtps_message.length = 0;
    decoded_rtps_message.pos = 0;
    decoded_rtps_message.length = 0;


    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(unintended_remote, exception);

    //Now lets do the same with 128GCM
    //Fill prop_handle with info about the new mode we want
    eprosima::fastdds::rtps::Property prop1;
    prop1.name("dds.sec.crypto.keysize");
    prop1.value("128");
    prop_handle.push_back(prop1);
    eprosima::fastdds::rtps::Property prop2;
    prop2.name("dds.sec.crypto.maxblockspersession");
    prop2.value("16");
    prop_handle.push_back(prop2);
    //Create ParticipantA and ParticipantB
    ParticipantA = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);
    ParticipantB = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);

    //Register a remote for both Participants
    ParticipantA_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    ParticipantB_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantB, i_handle,
                    perm_handle, *shared_secret,
                    exception);

    //Create CryptoTokens for both Participants
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *ParticipantA,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *ParticipantB,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantA, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantB, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    unintended_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle,
                    perm_handle, *shared_secret,
                    exception);

    //Perform sample message exchange
    receivers.clear();

    //Send message to intended participant
    receivers.push_back(ParticipantA_remote);
    receivers.push_back(unintended_remote);
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_rtps_message(encoded_rtps_message, plain_rtps_message,
            *ParticipantA, receivers, exception));
    encoded_rtps_message.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_rtps_message(decoded_rtps_message, encoded_rtps_message,
            *ParticipantB, *ParticipantB_remote, exception));
    ASSERT_TRUE(plain_rtps_message.length == decoded_rtps_message.length);
    ASSERT_TRUE(memcmp(plain_rtps_message.buffer, decoded_rtps_message.buffer, decoded_rtps_message.length) == 0);


    CryptoPlugin->keyfactory()->unregister_participant(unintended_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, factory_CreateLocalWriterHandle)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    DatawriterCryptoHandle* target =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant, prop_handle, sec_attrs, exception);
    ASSERT_TRUE(target != nullptr);

    AESGCMGMAC_WriterCryptoHandle& local_writer = AESGCMGMAC_WriterCryptoHandle::narrow(*target);
    ASSERT_TRUE(!local_writer.nil());

    ASSERT_TRUE(local_writer->Entity2RemoteKeyMaterial.empty());
    ASSERT_TRUE((local_writer->EntityKeyMaterial.at(0).transformation_kind == c_transfrom_kind_aes256_gcm));

    ASSERT_FALSE( std::all_of(local_writer->EntityKeyMaterial.at(0).master_salt.begin(),
            local_writer->EntityKeyMaterial.at(0).master_salt.end(), [](uint8_t i)
            {
                return i == 0;
            }));

    ASSERT_FALSE( std::all_of(local_writer->EntityKeyMaterial.at(0).master_sender_key.begin(),
            local_writer->EntityKeyMaterial.at(0).master_sender_key.end(), [](uint8_t i)
            {
                return i == 0;
            }));

    ASSERT_FALSE( std::any_of(local_writer->EntityKeyMaterial.at(0).receiver_specific_key_id.begin(),
            local_writer->EntityKeyMaterial.at(0).receiver_specific_key_id.end(), [](uint8_t i)
            {
                return i != 0;
            }));

    ASSERT_FALSE( std::any_of(local_writer->EntityKeyMaterial.at(0).master_receiver_specific_key.begin(),
            local_writer->EntityKeyMaterial.at(0).master_receiver_specific_key.end(), [](uint8_t i)
            {
                return i != 0;
            }));

    //Release resources and check the handle is indeed empty
    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);

    CryptoPlugin->keyfactory()->unregister_datawriter(target, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant, exception);
}

TEST_F(CryptographyPluginTest, factory_CreateLocalReaderHandle)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    DatareaderCryptoHandle* target =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant, prop_handle, sec_attrs, exception);
    ASSERT_TRUE(target != nullptr);

    AESGCMGMAC_ReaderCryptoHandle& local_reader = AESGCMGMAC_ReaderCryptoHandle::narrow(*target);
    ASSERT_TRUE(!local_reader.nil());

    ASSERT_TRUE(local_reader->Entity2RemoteKeyMaterial.empty());
    ASSERT_TRUE((local_reader->EntityKeyMaterial.at(0).transformation_kind == c_transfrom_kind_aes256_gcm));

    ASSERT_FALSE( std::all_of(local_reader->EntityKeyMaterial.at(0).master_salt.begin(),
            local_reader->EntityKeyMaterial.at(0).master_salt.end(), [](uint8_t i)
            {
                return i == 0;
            }));

    ASSERT_FALSE( std::all_of(local_reader->EntityKeyMaterial.at(0).master_sender_key.begin(),
            local_reader->EntityKeyMaterial.at(0).master_sender_key.end(), [](uint8_t i)
            {
                return i == 0;
            }));

    ASSERT_FALSE( std::any_of(local_reader->EntityKeyMaterial.at(0).receiver_specific_key_id.begin(),
            local_reader->EntityKeyMaterial.at(0).receiver_specific_key_id.end(), [](uint8_t i)
            {
                return i != 0;
            }));

    ASSERT_FALSE( std::any_of(local_reader->EntityKeyMaterial.at(0).master_receiver_specific_key.begin(),
            local_reader->EntityKeyMaterial.at(0).master_receiver_specific_key.end(), [](uint8_t i)
            {
                return i != 0;
            }));

    //Release resources and check the handle is indeed empty
    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(target, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant, exception);
}

TEST_F(CryptographyPluginTest, factory_RegisterRemoteReaderWriter)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);
    ASSERT_TRUE(remote_reader != nullptr);


    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);
    ASSERT_TRUE(remote_writer != nullptr);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);
}

TEST_F(CryptographyPluginTest, exchange_ReaderWriterCryptoTokens)
{
    using namespace eprosima::fastdds::rtps::security;

    // Participant A owns Writer
    // Participant B owns Reader

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;

    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
        exception)
        );
    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
        exception)
        );

    //Exchange Datareader and Datawriter Cryptotokens

    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
        exception)
        );
    ASSERT_TRUE(
        CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
        exception)
        );

    //Check contents
    AESGCMGMAC_WriterCryptoHandle& WriterH = AESGCMGMAC_WriterCryptoHandle::narrow(*writer);
    AESGCMGMAC_ReaderCryptoHandle& ReaderH = AESGCMGMAC_ReaderCryptoHandle::narrow(*reader);

    ASSERT_TRUE(WriterH->Remote2EntityKeyMaterial.size() == 1);
    ASSERT_TRUE(ReaderH->Remote2EntityKeyMaterial.size() == 1);
    ASSERT_TRUE(WriterH->Entity2RemoteKeyMaterial.at(0).master_sender_key ==
            ReaderH->Remote2EntityKeyMaterial.at(0).master_sender_key);
    ASSERT_TRUE(ReaderH->Entity2RemoteKeyMaterial.at(0).master_sender_key ==
            WriterH->Remote2EntityKeyMaterial.at(0).master_sender_key);

    //Release resources and check the handle is indeed empty
    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);
}

TEST_F(CryptographyPluginTest, transform_SerializedPayload)
{
    using namespace eprosima::fastdds::rtps::security;

    // Participant A owns Writer
    // Participant B owns Reader

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = true;
    sec_attrs.is_key_protected = true;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_PAYLOAD_ENCRYPTED;

    std::shared_ptr<ParticipantCryptoHandle> participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);

    //Perform sample message exchange
    eprosima::fastdds::rtps::SerializedPayload_t plain_payload(18); // Message will have 18 length.
    eprosima::fastdds::rtps::SerializedPayload_t encoded_payload(100);
    // Message will have 18 length + cipher block size.
    eprosima::fastdds::rtps::SerializedPayload_t decoded_payload(18 + 32);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.data, message, 18);
    plain_payload.length = 18;

    std::vector<uint8_t> inline_qos;

    //Send message to intended participant
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_serialized_payload(encoded_payload, inline_qos, plain_payload,
            *writer, exception));
    encoded_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_serialized_payload(decoded_payload, encoded_payload, inline_qos,
            *reader, *remote_writer, exception));
    ASSERT_TRUE(memcmp(plain_payload.data, decoded_payload.data, 18) == 0);
    plain_payload.pos = 0;
    encoded_payload.pos = 0;
    encoded_payload.length = 0;
    decoded_payload.pos = 0;
    decoded_payload.length = 0;

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    //Lets do it with the 128 version
    eprosima::fastdds::rtps::Property prop1;
    prop1.name("dds.sec.crypto.keysize");
    prop1.value("128");
    prop_handle.push_back(prop1);
    eprosima::fastdds::rtps::Property prop2;
    prop2.name("dds.sec.crypto.maxblockspersession");
    prop2.value("16");
    prop_handle.push_back(prop2);

    participant_A = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);
    participant_B = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);

    reader = CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    writer = CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Register a remote for both Participants
    ParticipantA_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    ParticipantB_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    //Register DataReader with DataWriter
    remote_reader = CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);
    //Register DataWriter with DataReader
    remote_writer = CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);
    //Perform sample message exchange

    //Send message to intended participant
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_serialized_payload(encoded_payload, inline_qos, plain_payload,
            *writer, exception));
    encoded_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_serialized_payload(decoded_payload, encoded_payload, inline_qos,
            *reader, *remote_writer, exception));
    ASSERT_TRUE(memcmp(plain_payload.data, decoded_payload.data, 18) == 0);

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, transform_SerializedPayload_sign_only)
{
    using namespace eprosima::fastdds::rtps::security;

    // Participant A owns Writer
    // Participant B owns Reader

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = true;
    sec_attrs.is_key_protected = true;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);

    //Perform sample message exchange
    eprosima::fastdds::rtps::SerializedPayload_t plain_payload(18); // Message will have 18 length.
    eprosima::fastdds::rtps::SerializedPayload_t encoded_payload(100);
    // Message will have 18 length + cipher block size.
    eprosima::fastdds::rtps::SerializedPayload_t decoded_payload(18 + 32);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.data, message, 18);
    plain_payload.length = 18;

    std::vector<uint8_t> inline_qos;

    //Send message to intended participant
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_serialized_payload(encoded_payload, inline_qos, plain_payload,
            *writer, exception));
    encoded_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_serialized_payload(decoded_payload, encoded_payload, inline_qos,
            *reader, *remote_writer, exception));
    ASSERT_TRUE(memcmp(plain_payload.data, decoded_payload.data, 18) == 0);
    plain_payload.pos = 0;
    encoded_payload.pos = 0;
    encoded_payload.length = 0;
    decoded_payload.pos = 0;
    decoded_payload.length = 0;

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    //Lets do it with the 128 version
    eprosima::fastdds::rtps::Property prop1;
    prop1.name("dds.sec.crypto.keysize");
    prop1.value("128");
    prop_handle.push_back(prop1);
    eprosima::fastdds::rtps::Property prop2;
    prop2.name("dds.sec.crypto.maxblockspersession");
    prop2.value("16");
    prop_handle.push_back(prop2);

    participant_A = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);
    participant_B = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);

    reader = CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    writer = CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Register a remote for both Participants
    ParticipantA_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    ParticipantB_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    //Register DataReader with DataWriter
    remote_reader = CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);
    //Register DataWriter with DataReader
    remote_writer = CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);
    //Perform sample message exchange

    //Send message to intended participant
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_serialized_payload(encoded_payload, inline_qos, plain_payload,
            *writer, exception));
    encoded_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_serialized_payload(decoded_payload, encoded_payload, inline_qos,
            *reader, *remote_writer, exception));
    ASSERT_TRUE(memcmp(plain_payload.data, decoded_payload.data, 18) == 0);

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    auth_plugin.return_identity_handle(&i_handle, exception);
    auth_plugin.return_sharedsecret_handle(secret, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, transform_Writer_Submesage)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);

    //Perform sample message exchange
    std::vector<uint8_t> plain_payload;
    std::vector<uint8_t> encoded_payload;
    std::vector<uint8_t> decoded_payload;

    char message[] = "My goose is cooked"; //Length 18
    plain_payload.resize(18);
    memcpy(plain_payload.data(), message, 18);

    std::vector<uint8_t> inline_qos;
    std::vector<DatareaderCryptoHandle*> receivers;
    receivers.push_back(remote_reader);

    //TODO(Ricardo) Fix
    //Send message to intended participant
    /*
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datawriter_submessage(encoded_payload,
               plain_payload, *writer, receivers, exception));
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded_payload,
               encoded_payload, *reader, *remote_writer, exception));
       ASSERT_TRUE(plain_payload == decoded_payload);
     */

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    //Test the GCM128 version
    eprosima::fastdds::rtps::Property prop1;
    prop1.name("dds.sec.crypto.keysize");
    prop1.value("128");
    prop_handle.push_back(prop1);
    eprosima::fastdds::rtps::Property prop2;
    prop2.name("dds.sec.crypto.maxblockspersession");
    prop2.value("16");
    prop_handle.push_back(prop2);

    participant_A = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);
    participant_B = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);

    reader = CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    writer = CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Register a remote for both Participants
    ParticipantA_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    ParticipantB_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle,
                    perm_handle, *shared_secret,
                    exception);

    //Register DataReader with DataWriter
    remote_reader = CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    remote_writer = CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);

    receivers.clear();
    receivers.push_back(remote_reader);

    //TODO(Ricardo) Fix
    //Send message to intended participant
    /*
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datawriter_submessage(encoded_payload,
               plain_payload, *writer, receivers, exception));
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded_payload,
               encoded_payload, *reader, *remote_writer, exception));
       ASSERT_TRUE(plain_payload == decoded_payload);
     */

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

}

TEST_F(CryptographyPluginTest, transform_Reader_Submessage)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    std::shared_ptr<ParticipantCryptoHandle> participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    std::shared_ptr<ParticipantCryptoHandle> participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;

    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);

    //Perform sample message exchange
    std::vector<uint8_t> plain_payload;
    std::vector<uint8_t> encoded_payload;
    std::vector<uint8_t> decoded_payload;

    char message[] = "My goose is cooked"; //Length 18
    plain_payload.resize(18);
    memcpy(plain_payload.data(), message, 18);

    std::vector<DatawriterCryptoHandle*> receivers;
    receivers.push_back(remote_writer);

    //TODO(Ricardo) Fix
    //Send message to intended participant
    /*
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datareader_submessage(encoded_payload,
               plain_payload, *reader, receivers, exception));
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datareader_submessage(decoded_payload,
               encoded_payload, *writer, *remote_reader, exception));
       ASSERT_TRUE(plain_payload == decoded_payload);
     */

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    //Test the GCM128 version
    eprosima::fastdds::rtps::Property prop1;
    prop1.name("dds.sec.crypto.keysize");
    prop1.value("128");
    prop_handle.push_back(prop1);
    eprosima::fastdds::rtps::Property prop2;
    prop2.name("dds.sec.crypto.maxblockspersession");
    prop2.value("16");
    prop_handle.push_back(prop2);

    participant_A = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);
    participant_B = CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                    part_sec_attr, exception);

    reader = CryptoPlugin->keyfactory()->register_local_datareader(*participant_A, prop_handle, sec_attrs, exception);
    writer = CryptoPlugin->keyfactory()->register_local_datawriter(*participant_B, prop_handle, sec_attrs, exception);

    //Register a remote for both Participants
    ParticipantA_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle,
                    perm_handle, *shared_secret,
                    exception);
    ParticipantB_remote = CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle,
                    perm_handle, *shared_secret,
                    exception);

    //Register DataReader with DataWriter
    remote_reader = CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantB_remote,
                    *shared_secret, false, exception);

    //Register DataWriter with DataReader
    remote_writer = CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantA_remote,
                    *shared_secret, exception);

    //Create CryptoTokens for both Participants
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens, *participant_A,
            *ParticipantA_remote, exception);
    CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens, *participant_B,
            *ParticipantB_remote, exception);

    //Set ParticipantA token into ParticipantB and viceversa
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception);
    CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception);

    //Create CryptoTokens for the DataWriter and DataReader
    CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer, *remote_reader,
            exception);
    CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader, *remote_writer,
            exception);

    //Exchange Datareader and Datawriter Cryptotokens
    CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader, Reader_CryptoTokens,
            exception);
    CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer, Writer_CryptoTokens,
            exception);

    //Perform sample message exchange
    receivers.clear();
    receivers.push_back(remote_writer);

    //TODO(Ricardo)Fix
    //Send message to intended participant
    /*
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datareader_submessage(encoded_payload,
               plain_payload, *reader, receivers, exception));
       ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datareader_submessage(decoded_payload,
               encoded_payload, *writer, *remote_reader, exception));
       ASSERT_TRUE(plain_payload == decoded_payload);
     */

    CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception);
    CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception);

    CryptoPlugin->keyfactory()->unregister_datareader(reader, exception);
    CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception);

    CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception);
    CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception);
    CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception);

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

TEST_F(CryptographyPluginTest, transform_preprocess_secure_submessage)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    auto shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    auto participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    auto participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);

    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_B, prop_handle, sec_attrs, exception);
    EXPECT_TRUE(reader != nullptr);
    DatareaderCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_A, prop_handle, sec_attrs, exception);
    EXPECT_TRUE(writer != nullptr);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    //Register a remote for both Participants
    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    EXPECT_TRUE(ParticipantA_remote != nullptr);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);
    EXPECT_TRUE(ParticipantB_remote != nullptr);

    //Register DataReader with DataWriter
    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantA_remote,
                    *shared_secret, false, exception);
    EXPECT_TRUE(remote_reader != nullptr);

    //Register DataWriter with DataReader
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantB_remote,
                    *shared_secret, exception);
    EXPECT_TRUE(remote_writer != nullptr);

    //Create CryptoTokens for both Participants
    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;

    EXPECT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens,
            *participant_A, *ParticipantA_remote, exception));
    EXPECT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens,
            *participant_B, *ParticipantB_remote, exception));

    //Set ParticipantA token into ParticipantB and viceversa
    EXPECT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A, *ParticipantA_remote,
            ParticipantB_CryptoTokens, exception));
    EXPECT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B, *ParticipantB_remote,
            ParticipantA_CryptoTokens, exception));

    //Create CryptoTokens for the DataWriter and DataReader
    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;

    EXPECT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
            *remote_reader, exception));
    EXPECT_TRUE(CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader,
            *remote_writer, exception));

    //Exchange Datareader and Datawriter Cryptotokens
    EXPECT_TRUE(CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader,
            Reader_CryptoTokens, exception));
    EXPECT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
            Writer_CryptoTokens, exception));

    //Verify each remote participant has data about the remote readers and writer
    AESGCMGMAC_ParticipantCryptoHandle& P_B =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*ParticipantB_remote);                                                                       //Owner of a Reader
    AESGCMGMAC_ParticipantCryptoHandle& P_A =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(*ParticipantA_remote);                                                                       //Owner of a Writer

    ASSERT_TRUE( P_A->Readers.size() == 2);
    ASSERT_TRUE( P_A->Writers.size() == 1);
    ASSERT_TRUE( P_B->Writers.size() == 2);
    ASSERT_TRUE( P_B->Readers.size() == 1);

    //Perform sample message exchange
    eprosima::fastdds::rtps::CDRMessage_t plain_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_datareader_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_datawriter_payload(RTPSMESSAGE_DEFAULT_SIZE);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.buffer, message, 18);
    plain_payload.length = 18;

    std::vector<std::shared_ptr<DatawriterCryptoHandle>> receivers;
    receivers.push_back(remote_writer->shared_from_this());

    EXPECT_TRUE(CryptoPlugin->cryptotransform()->encode_datareader_submessage(encoded_datareader_payload, plain_payload,
            *reader, receivers, exception));

    receivers.clear();
    receivers.push_back(remote_reader->shared_from_this());
    plain_payload.pos = 0;
    EXPECT_TRUE(CryptoPlugin->cryptotransform()->encode_datawriter_submessage(encoded_datawriter_payload, plain_payload,
            *writer, receivers, exception));

    SecureSubmessageCategory_t message_category;
    DatareaderCryptoHandle** target_reader =
            new DatareaderCryptoHandle*;
    DatawriterCryptoHandle** target_writer =
            new DatawriterCryptoHandle*;
    encoded_datareader_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->preprocess_secure_submsg(target_writer, target_reader,
            message_category, encoded_datareader_payload, *participant_A, *ParticipantA_remote, exception));

    ASSERT_TRUE(message_category == DATAREADER_SUBMESSAGE);
    ASSERT_TRUE(*target_reader == remote_reader);
    ASSERT_TRUE(*target_writer == writer);

    encoded_datawriter_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->preprocess_secure_submsg(target_writer, target_reader,
            message_category, encoded_datawriter_payload, *participant_B, *ParticipantB_remote, exception));
    ASSERT_TRUE(message_category == DATAWRITER_SUBMESSAGE);
    ASSERT_TRUE(*target_writer == remote_writer);
    ASSERT_TRUE(*target_reader == reader);

    delete target_reader;
    delete target_writer;

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(reader, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception));

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression test for advisory GHSA-wm35-mj2j-6wxr.
 * RTPS messages without the receiver specific MAC are rejected when origin authentication is enabled.
 */
TEST_F(CryptographyPluginTest, transform_RTPSMessage_missing_receiver_specific_mac)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    std::shared_ptr<SharedSecretHandle> shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    for (bool origin_authenticated : {true, false})
    {
        ParticipantSecurityAttributes part_sec_attr;
        part_sec_attr.is_rtps_protected = true;
        part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED;
        if (origin_authenticated)
        {
            part_sec_attr.plugin_participant_attributes |=
                    PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;
        }

        std::shared_ptr<ParticipantCryptoHandle> ParticipantA =
                CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                        part_sec_attr, exception);
        std::shared_ptr<ParticipantCryptoHandle> ParticipantB =
                CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle,
                        part_sec_attr, exception);
        ASSERT_TRUE(ParticipantA && ParticipantB);

        std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
                CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantA, i_handle,
                        perm_handle, *shared_secret, exception);
        std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
                CryptoPlugin->keyfactory()->register_matched_remote_participant(*ParticipantB, i_handle,
                        perm_handle, *shared_secret, exception);
        ASSERT_TRUE(ParticipantA_remote && ParticipantB_remote);

        ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;
        ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens,
                *ParticipantA, *ParticipantA_remote, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens,
                *ParticipantB, *ParticipantB_remote, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantA,
                *ParticipantA_remote, ParticipantB_CryptoTokens, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*ParticipantB,
                *ParticipantB_remote, ParticipantA_CryptoTokens, exception));

        eprosima::fastdds::rtps::CDRMessage_t plain_rtps_message(RTPSMESSAGE_DEFAULT_SIZE);
        eprosima::fastdds::rtps::CDRMessage_t encoded_rtps_message(RTPSMESSAGE_DEFAULT_SIZE);
        eprosima::fastdds::rtps::CDRMessage_t decoded_rtps_message(RTPSMESSAGE_DEFAULT_SIZE);

        char message[] = "RPTSMessage"; //Length 11
        memcpy(plain_rtps_message.buffer, message, 11);
        plain_rtps_message.length = 11;

        std::vector<std::shared_ptr<ParticipantCryptoHandle>> receivers;
        receivers.push_back(ParticipantA_remote);

        ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_rtps_message(encoded_rtps_message, plain_rtps_message,
                *ParticipantA, receivers, exception));
        encoded_rtps_message.pos = 0;
        ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_rtps_message(decoded_rtps_message, encoded_rtps_message,
                *ParticipantB, *ParticipantB_remote, exception));
        ASSERT_EQ(plain_rtps_message.length, decoded_rtps_message.length);
        ASSERT_EQ(0, memcmp(plain_rtps_message.buffer, decoded_rtps_message.buffer, decoded_rtps_message.length));

        if (origin_authenticated)
        {
            ASSERT_NO_FATAL_FAILURE(remove_receiver_specific_mac(encoded_rtps_message, SRTPS_POSTFIX));
            encoded_rtps_message.pos = 0;
            decoded_rtps_message.pos = 0;
            decoded_rtps_message.length = 0;
            ASSERT_FALSE(CryptoPlugin->cryptotransform()->decode_rtps_message(decoded_rtps_message,
                    encoded_rtps_message, *ParticipantB, *ParticipantB_remote, exception));
        }

        receivers.clear();
        EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA, exception));
        EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB, exception));
        EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception));
        EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception));
    }

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression test for advisory GHSA-wm35-mj2j-6wxr.
 * Writer and reader submessages without the receiver specific MAC are rejected when origin authentication is enabled.
 */
TEST_F(CryptographyPluginTest, transform_Submessage_missing_receiver_specific_mac)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    auto shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    auto participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    auto participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    ASSERT_TRUE(participant_A && participant_B);

    DatawriterCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_A, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, writer);
    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_B, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, reader);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantA_remote);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantB_remote);

    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantA_remote,
                    *shared_secret, false, exception);
    ASSERT_NE(nullptr, remote_reader);
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantB_remote,
                    *shared_secret, exception);
    ASSERT_NE(nullptr, remote_writer);

    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens,
            *participant_A, *ParticipantA_remote, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens,
            *participant_B, *ParticipantB_remote, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A,
            *ParticipantA_remote, ParticipantB_CryptoTokens, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B,
            *ParticipantB_remote, ParticipantA_CryptoTokens, exception));

    DatawriterCryptoTokenSeq Writer_CryptoTokens, Reader_CryptoTokens;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
            *remote_reader, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader,
            *remote_writer, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader,
            Reader_CryptoTokens, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
            Writer_CryptoTokens, exception));

    eprosima::fastdds::rtps::CDRMessage_t plain_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t decoded_payload(RTPSMESSAGE_DEFAULT_SIZE);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.buffer, message, 18);
    plain_payload.length = 18;

    // Check a DataWriter submessage without receiver_specific_mac is rejected
    {
        std::vector<std::shared_ptr<DatareaderCryptoHandle>> receivers;
        receivers.push_back(remote_reader->shared_from_this());

        ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datawriter_submessage(encoded_payload, plain_payload,
                *writer, receivers, exception));
        encoded_payload.pos = 0;
        ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded_payload, encoded_payload,
                *reader, *remote_writer, exception));
        ASSERT_EQ(plain_payload.length, decoded_payload.length);
        ASSERT_EQ(0, memcmp(plain_payload.buffer, decoded_payload.buffer, decoded_payload.length));

        ASSERT_NO_FATAL_FAILURE(remove_receiver_specific_mac(encoded_payload, SEC_POSTFIX));
        encoded_payload.pos = 0;
        decoded_payload.pos = 0;
        decoded_payload.length = 0;
        ASSERT_FALSE(CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded_payload, encoded_payload,
                *reader, *remote_writer, exception));
    }

    plain_payload.pos = 0;
    encoded_payload.pos = 0;
    encoded_payload.length = 0;
    decoded_payload.pos = 0;
    decoded_payload.length = 0;

    // Check a DataReader submessage without receiver_specific_mac is rejected
    {
        std::vector<std::shared_ptr<DatawriterCryptoHandle>> receivers;
        receivers.push_back(remote_writer->shared_from_this());

        ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datareader_submessage(encoded_payload, plain_payload,
                *reader, receivers, exception));
        encoded_payload.pos = 0;
        ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datareader_submessage(decoded_payload, encoded_payload,
                *writer, *remote_reader, exception));
        ASSERT_EQ(plain_payload.length, decoded_payload.length);
        ASSERT_EQ(0, memcmp(plain_payload.buffer, decoded_payload.buffer, decoded_payload.length));

        ASSERT_NO_FATAL_FAILURE(remove_receiver_specific_mac(encoded_payload, SEC_POSTFIX));
        encoded_payload.pos = 0;
        decoded_payload.pos = 0;
        decoded_payload.length = 0;
        ASSERT_FALSE(CryptoPlugin->cryptotransform()->decode_datareader_submessage(decoded_payload, encoded_payload,
                *writer, *remote_reader, exception));
    }

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(reader, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception));

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Submessages protected after a key revision cannot be decoded with the previous key material, only with the revised
 * one. Those protected right before the revision are still accepted.
 */
TEST_F(CryptographyPluginTest, transform_Submessage_after_key_revision)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    auto shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED;

    auto participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    auto participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    ASSERT_TRUE(participant_A && participant_B);

    DatawriterCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_A, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, writer);
    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_B, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, reader);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantA_remote);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantB_remote);

    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantA_remote,
                    *shared_secret, false, exception);
    ASSERT_NE(nullptr, remote_reader);
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantB_remote,
                    *shared_secret, exception);
    ASSERT_NE(nullptr, remote_writer);

    ParticipantCryptoTokenSeq ParticipantA_CryptoTokens, ParticipantB_CryptoTokens;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantA_CryptoTokens,
            *participant_A, *ParticipantA_remote, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(ParticipantB_CryptoTokens,
            *participant_B, *ParticipantB_remote, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_A,
            *ParticipantA_remote, ParticipantB_CryptoTokens, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B,
            *ParticipantB_remote, ParticipantA_CryptoTokens, exception));

    DatawriterCryptoTokenSeq Writer_CryptoTokens;
    DatareaderCryptoTokenSeq Reader_CryptoTokens;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
            *remote_reader, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader,
            *remote_writer, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader,
            Reader_CryptoTokens, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
            Writer_CryptoTokens, exception));

    eprosima::fastdds::rtps::CDRMessage_t plain_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t decoded_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_before_revision(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_after_revision(RTPSMESSAGE_DEFAULT_SIZE);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.buffer, message, 18);
    plain_payload.length = 18;

    auto encode_writer_submessage = [&](eprosima::fastdds::rtps::CDRMessage_t& encoded)
            {
                std::vector<std::shared_ptr<DatareaderCryptoHandle>> receivers;
                receivers.push_back(remote_reader->shared_from_this());
                plain_payload.pos = 0;
                encoded.pos = 0;
                encoded.length = 0;
                return CryptoPlugin->cryptotransform()->encode_datawriter_submessage(encoded, plain_payload,
                               *writer, receivers, exception);
            };
    auto decode_writer_submessage = [&](eprosima::fastdds::rtps::CDRMessage_t& encoded)
            {
                encoded.pos = 0;
                decoded_payload.pos = 0;
                decoded_payload.length = 0;
                return CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded_payload, encoded,
                               *reader, *remote_writer, exception) &&
                       plain_payload.length == decoded_payload.length &&
                       0 == memcmp(plain_payload.buffer, decoded_payload.buffer, decoded_payload.length);
            };
    auto encode_reader_submessage = [&](eprosima::fastdds::rtps::CDRMessage_t& encoded)
            {
                std::vector<std::shared_ptr<DatawriterCryptoHandle>> receivers;
                receivers.push_back(remote_writer->shared_from_this());
                plain_payload.pos = 0;
                encoded.pos = 0;
                encoded.length = 0;
                return CryptoPlugin->cryptotransform()->encode_datareader_submessage(encoded, plain_payload,
                               *reader, receivers, exception);
            };
    auto decode_reader_submessage = [&](eprosima::fastdds::rtps::CDRMessage_t& encoded)
            {
                encoded.pos = 0;
                decoded_payload.pos = 0;
                decoded_payload.length = 0;
                return CryptoPlugin->cryptotransform()->decode_datareader_submessage(decoded_payload, encoded,
                               *writer, *remote_reader, exception) &&
                       plain_payload.length == decoded_payload.length &&
                       0 == memcmp(plain_payload.buffer, decoded_payload.buffer, decoded_payload.length);
            };

    // Check a DataWriter submessage cannot be decoded with the key material previous to the revision
    {
        ASSERT_TRUE(encode_writer_submessage(encoded_before_revision));
        ASSERT_TRUE(decode_writer_submessage(encoded_before_revision));

        ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_A, exception));

        ASSERT_TRUE(encode_writer_submessage(encoded_after_revision));
        EXPECT_FALSE(decode_writer_submessage(encoded_after_revision));

        ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
                *remote_reader, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
                Writer_CryptoTokens, exception));

        ASSERT_TRUE(encode_writer_submessage(encoded_after_revision));
        EXPECT_TRUE(decode_writer_submessage(encoded_after_revision));
        EXPECT_TRUE(decode_writer_submessage(encoded_before_revision));
    }

    // Check a DataReader submessage cannot be decoded with the key material previous to the revision
    {
        ASSERT_TRUE(encode_reader_submessage(encoded_before_revision));
        ASSERT_TRUE(decode_reader_submessage(encoded_before_revision));

        ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_B, exception));

        ASSERT_TRUE(encode_reader_submessage(encoded_after_revision));
        EXPECT_FALSE(decode_reader_submessage(encoded_after_revision));

        ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(Reader_CryptoTokens, *reader,
                *remote_writer, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer, *remote_reader,
                Reader_CryptoTokens, exception));

        ASSERT_TRUE(encode_reader_submessage(encoded_after_revision));
        EXPECT_TRUE(decode_reader_submessage(encoded_after_revision));
        EXPECT_TRUE(decode_reader_submessage(encoded_before_revision));
    }

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(reader, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception));

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Payloads protected after a key revision cannot be decoded with the previous key material, only with the revised one.
 * Those protected right before the revision are still accepted. Uses different keys for submessages and payloads, to
 * check both are revised.
 */
TEST_F(CryptographyPluginTest, transform_SerializedPayload_after_key_revision)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    auto shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED;

    // Use metadata SIGN and data ENCRYPT (i.e. one key for submessages and another one for payloads)
    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = true;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_PAYLOAD_ENCRYPTED;

    auto participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    auto participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    ASSERT_TRUE(participant_A && participant_B);

    DatawriterCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_A, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, writer);
    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_B, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, reader);

    AESGCMGMAC_WriterCryptoHandle& local_writer = AESGCMGMAC_WriterCryptoHandle::narrow(*writer);
    ASSERT_EQ(2u, local_writer->EntityKeyMaterial.size());

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantA_remote);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantB_remote);

    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantA_remote,
                    *shared_secret, false, exception);
    ASSERT_NE(nullptr, remote_reader);
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantB_remote,
                    *shared_secret, exception);
    ASSERT_NE(nullptr, remote_writer);

    DatawriterCryptoTokenSeq Writer_CryptoTokens;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
            *remote_reader, exception));
    ASSERT_EQ(2u, Writer_CryptoTokens.size());
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
            Writer_CryptoTokens, exception));

    eprosima::fastdds::rtps::SerializedPayload_t plain_payload(18);
    eprosima::fastdds::rtps::SerializedPayload_t decoded_payload(18 + 32);
    eprosima::fastdds::rtps::SerializedPayload_t encoded_before_revision(100);
    eprosima::fastdds::rtps::SerializedPayload_t encoded_after_revision(100);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.data, message, 18);
    plain_payload.length = 18;

    auto encode_payload = [&](eprosima::fastdds::rtps::SerializedPayload_t& encoded)
            {
                std::vector<uint8_t> inline_qos;
                plain_payload.pos = 0;
                encoded.pos = 0;
                encoded.length = 0;
                return CryptoPlugin->cryptotransform()->encode_serialized_payload(encoded, inline_qos, plain_payload,
                               *writer, exception);
            };
    auto decode_payload = [&](eprosima::fastdds::rtps::SerializedPayload_t& encoded)
            {
                std::vector<uint8_t> inline_qos;
                encoded.pos = 0;
                memset(decoded_payload.data, 0, decoded_payload.max_size);
                decoded_payload.pos = 0;
                decoded_payload.length = 0;
                return CryptoPlugin->cryptotransform()->decode_serialized_payload(decoded_payload, encoded,
                               inline_qos, *reader, *remote_writer, exception) &&
                       0 == memcmp(plain_payload.data, decoded_payload.data, 18);
            };

    // Check both keys are revised and the payload cannot be decoded with the previous key material
    ASSERT_TRUE(encode_payload(encoded_before_revision));
    ASSERT_TRUE(decode_payload(encoded_before_revision));

    KeyMaterial_AES_GCM_GMAC_Seq previous_keys = local_writer->EntityKeyMaterial;
    ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_A, exception));
    ASSERT_EQ(2u, local_writer->EntityKeyMaterial.size());
    EXPECT_NE(previous_keys[0].sender_key_id, local_writer->EntityKeyMaterial[0].sender_key_id);
    EXPECT_NE(previous_keys[1].sender_key_id, local_writer->EntityKeyMaterial[1].sender_key_id);

    ASSERT_TRUE(encode_payload(encoded_after_revision));
    EXPECT_FALSE(decode_payload(encoded_after_revision));

    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
            *remote_reader, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
            Writer_CryptoTokens, exception));

    ASSERT_TRUE(encode_payload(encoded_after_revision));
    EXPECT_TRUE(decode_payload(encoded_after_revision));
    EXPECT_TRUE(decode_payload(encoded_before_revision));

    // Check the last revisions of both keys are kept
    for (size_t i = 0; i < KEY_MATERIAL_RING_SIZE + 2; ++i)
    {
        ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_A, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
                *remote_reader, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
                Writer_CryptoTokens, exception));
    }

    EXPECT_LE(AESGCMGMAC_WriterCryptoHandle::narrow(*remote_writer)->Entity2RemoteKeyMaterial.size(),
            2 * KEY_MATERIAL_RING_SIZE);
    EXPECT_LE(AESGCMGMAC_ReaderCryptoHandle::narrow(*reader)->Remote2EntityKeyMaterial.size(),
            2 * KEY_MATERIAL_RING_SIZE);

    ASSERT_TRUE(encode_payload(encoded_after_revision));
    EXPECT_TRUE(decode_payload(encoded_after_revision));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(reader, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception));

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * The number of key revisions kept for an endpoint is bounded, and the last one is always kept.
 */
TEST_F(CryptographyPluginTest, exchange_endpoint_key_material_bounded)
{
    using namespace eprosima::fastdds::rtps::security;

    SecurityException exception;

    PKIIdentityHandle& i_handle =
            PKIIdentityHandle::narrow(*auth_plugin.get_identity_handle(exception));

    AccessPermissionsHandle& perm_handle =
            AccessPermissionsHandle::narrow(*access_plugin.get_permissions_handle(exception));

    eprosima::fastdds::rtps::PropertySeq prop_handle;
    ParticipantSecurityAttributes part_sec_attr;

    EndpointSecurityAttributes sec_attrs;

    std::shared_ptr<SecretHandle> secret =
            auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception);

    auto shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret);

    part_sec_attr.is_rtps_protected = true;
    part_sec_attr.plugin_participant_attributes = PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED;

    sec_attrs.is_submessage_protected = true;
    sec_attrs.is_payload_protected = false;
    sec_attrs.is_key_protected = false;
    sec_attrs.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED;

    auto participant_A =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    auto participant_B =
            CryptoPlugin->keyfactory()->register_local_participant(i_handle, perm_handle, prop_handle, part_sec_attr,
                    exception);
    ASSERT_TRUE(participant_A && participant_B);

    DatawriterCryptoHandle* writer =
            CryptoPlugin->keyfactory()->register_local_datawriter(*participant_A, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, writer);
    DatareaderCryptoHandle* reader =
            CryptoPlugin->keyfactory()->register_local_datareader(*participant_B, prop_handle, sec_attrs, exception);
    ASSERT_NE(nullptr, reader);

    //Fill shared secret with dummy values
    std::vector<uint8_t> dummy_data, challenge_1, challenge_2;
    SharedSecret::BinaryData binary_data;
    challenge_1.resize(32);
    challenge_2.resize(32);

    RAND_bytes(challenge_1.data(), 32);
    binary_data.name("Challenge1");
    binary_data.value(challenge_1);
    (*shared_secret)->data_.push_back(binary_data);

    RAND_bytes(challenge_2.data(), 32);
    binary_data.name("Challenge2");
    binary_data.value(challenge_2);
    (*shared_secret)->data_.push_back(binary_data);

    dummy_data.resize(32);
    RAND_bytes(dummy_data.data(), 32);
    binary_data.name("SharedSecret");
    binary_data.value(dummy_data);
    (*shared_secret)->data_.push_back(binary_data);

    std::shared_ptr<ParticipantCryptoHandle> ParticipantA_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantA_remote);
    std::shared_ptr<ParticipantCryptoHandle> ParticipantB_remote =
            CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_B, i_handle, perm_handle,
                    *shared_secret, exception);
    ASSERT_TRUE(ParticipantB_remote);

    DatareaderCryptoHandle* remote_reader =
            CryptoPlugin->keyfactory()->register_matched_remote_datareader(*writer, *ParticipantA_remote,
                    *shared_secret, false, exception);
    ASSERT_NE(nullptr, remote_reader);
    DatawriterCryptoHandle* remote_writer =
            CryptoPlugin->keyfactory()->register_matched_remote_datawriter(*reader, *ParticipantB_remote,
                    *shared_secret, exception);
    ASSERT_NE(nullptr, remote_writer);

    DatawriterCryptoTokenSeq Writer_CryptoTokens;
    ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
            *remote_reader, exception));
    ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
            Writer_CryptoTokens, exception));

    // Revise the key material more times than revisions are kept
    for (size_t i = 0; i < KEY_MATERIAL_RING_SIZE + 2; ++i)
    {
        ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_A, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(Writer_CryptoTokens, *writer,
                *remote_reader, exception));
        ASSERT_TRUE(CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader, *remote_writer,
                Writer_CryptoTokens, exception));
    }

    EXPECT_LE(AESGCMGMAC_WriterCryptoHandle::narrow(*remote_writer)->Entity2RemoteKeyMaterial.size(),
            KEY_MATERIAL_RING_SIZE);
    EXPECT_LE(AESGCMGMAC_ReaderCryptoHandle::narrow(*reader)->Remote2EntityKeyMaterial.size(),
            KEY_MATERIAL_RING_SIZE);

    // Check the latest key material is the one kept
    eprosima::fastdds::rtps::CDRMessage_t plain_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t encoded_payload(RTPSMESSAGE_DEFAULT_SIZE);
    eprosima::fastdds::rtps::CDRMessage_t decoded_payload(RTPSMESSAGE_DEFAULT_SIZE);

    char message[] = "My goose is cooked"; //Length 18
    memcpy(plain_payload.buffer, message, 18);
    plain_payload.length = 18;

    std::vector<std::shared_ptr<DatareaderCryptoHandle>> receivers;
    receivers.push_back(remote_reader->shared_from_this());
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_datawriter_submessage(encoded_payload, plain_payload,
            *writer, receivers, exception));
    receivers.clear();
    encoded_payload.pos = 0;
    ASSERT_TRUE(CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded_payload, encoded_payload,
            *reader, *remote_writer, exception));
    ASSERT_EQ(plain_payload.length, decoded_payload.length);
    ASSERT_EQ(0, memcmp(plain_payload.buffer, decoded_payload.buffer, decoded_payload.length));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datawriter(remote_writer, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(reader, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_datareader(remote_reader, exception));

    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_A, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantA_remote, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(participant_B, exception));
    EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(ParticipantB_remote, exception));

    auth_plugin.return_sharedsecret_handle(secret, exception);
    auth_plugin.return_identity_handle(&i_handle, exception);
    access_plugin.return_permissions_handle(&perm_handle, exception);
}

/**
 * Participants A and B, matched with each other. A has a writer matched with a reader of B.
 */
class CryptographyPluginKeyRevisionTest : public CryptographyPluginTest
{
protected:

    using CDRMessage_t = eprosima::fastdds::rtps::CDRMessage_t;
    using CryptoHandle = eprosima::fastdds::rtps::security::Handle;
    using CryptoTokenSeq = eprosima::fastdds::rtps::security::CryptoTokenSeq;
    using SecurityException = eprosima::fastdds::rtps::security::SecurityException;
    using SerializedPayload_t = eprosima::fastdds::rtps::SerializedPayload_t;

    //! Data protected with each kind of key.
    struct ProtectedData
    {
        CDRMessage_t rtps_message{RTPSMESSAGE_DEFAULT_SIZE};
        CDRMessage_t writer_submessage{RTPSMESSAGE_DEFAULT_SIZE};
        CDRMessage_t reader_submessage{RTPSMESSAGE_DEFAULT_SIZE};
        SerializedPayload_t payload{100};
    };

    void SetUp() override
    {
        using namespace eprosima::fastdds::rtps::security;

        CryptographyPluginTest::SetUp();

        identity_ = auth_plugin.get_identity_handle(exception_);
        permissions_ = access_plugin.get_permissions_handle(exception_);
        secret_ = auth_plugin.get_shared_secret(SharedSecretHandle::nil_handle, exception_);

        // Fill shared secret with dummy values
        auto shared_secret = std::dynamic_pointer_cast<SharedSecretHandle>(secret_);
        ASSERT_TRUE(shared_secret);
        for (const char* name : {"Challenge1", "Challenge2", "SharedSecret"})
        {
            std::vector<uint8_t> value(32);
            RAND_bytes(value.data(), 32);
            SharedSecret::BinaryData binary_data;
            binary_data.name(name);
            binary_data.value(value);
            (*shared_secret)->data_.push_back(binary_data);
        }

        // Use a single submessage, as required when messages are signed but not encrypted
        const uint8_t message[] = {0x01, 0x01, 0x08, 0x00, 'M', 'y', ' ', 'g', 'o', 'o', 's', 'e'};
        memcpy(plain_message_.buffer, message, sizeof(message));
        plain_message_.length = sizeof(message);
        memcpy(plain_payload_.data, message, sizeof(message));
        plain_payload_.length = sizeof(message);
    }

    void TearDown() override
    {
        // Endpoints are released with the participant they belong to
        for (auto participant : {&participant_A_remote_, &participant_B_remote_, &participant_A_, &participant_B_})
        {
            if (*participant)
            {
                EXPECT_TRUE(CryptoPlugin->keyfactory()->unregister_participant(*participant, exception_));
            }
        }

        auth_plugin.return_sharedsecret_handle(secret_, exception_);
        auth_plugin.return_identity_handle(identity_, exception_);
        access_plugin.return_permissions_handle(permissions_, exception_);

        CryptographyPluginTest::TearDown();
    }

    void match_participants(
            eprosima::fastdds::rtps::security::PluginParticipantSecurityAttributesMask plugin_attributes)
    {
        eprosima::fastdds::rtps::security::ParticipantSecurityAttributes attributes;
        attributes.is_rtps_protected = true;
        attributes.plugin_participant_attributes = plugin_attributes;

        auto factory = CryptoPlugin->keyfactory();
        participant_A_ = factory->register_local_participant(*identity_, *permissions_, properties_, attributes,
                        exception_);
        participant_B_ = factory->register_local_participant(*identity_, *permissions_, properties_, attributes,
                        exception_);
        ASSERT_TRUE(participant_A_ && participant_B_);

        participant_A_remote_ = factory->register_matched_remote_participant(*participant_A_, *identity_,
                        *permissions_, *secret_, exception_);
        participant_B_remote_ = factory->register_matched_remote_participant(*participant_B_, *identity_,
                        *permissions_, *secret_, exception_);
        ASSERT_TRUE(participant_A_remote_ && participant_B_remote_);
    }

    void match_endpoints(
            eprosima::fastdds::rtps::security::PluginEndpointSecurityAttributesMask plugin_attributes)
    {
        eprosima::fastdds::rtps::security::EndpointSecurityAttributes attributes;
        attributes.is_submessage_protected = true;
        attributes.is_payload_protected = true;
        attributes.plugin_endpoint_attributes = plugin_attributes;

        auto factory = CryptoPlugin->keyfactory();
        writer_ = factory->register_local_datawriter(*participant_A_, properties_, attributes, exception_);
        reader_ = factory->register_local_datareader(*participant_B_, properties_, attributes, exception_);
        ASSERT_TRUE(nullptr != writer_ && nullptr != reader_);

        remote_reader_ = factory->register_matched_remote_datareader(*writer_, *participant_A_remote_, *secret_,
                        false, exception_);
        remote_writer_ = factory->register_matched_remote_datawriter(*reader_, *participant_B_remote_, *secret_,
                        exception_);
        ASSERT_TRUE(nullptr != remote_reader_ && nullptr != remote_writer_);
    }

    //! Set the current key material of A in B.
    bool send_participant_A_tokens()
    {
        CryptoTokenSeq tokens;
        return CryptoPlugin->keyexchange()->create_local_participant_crypto_tokens(tokens, *participant_A_,
                       *participant_A_remote_, exception_) &&
               CryptoPlugin->keyexchange()->set_remote_participant_crypto_tokens(*participant_B_,
                       *participant_B_remote_, tokens, exception_);
    }

    bool send_writer_tokens()
    {
        CryptoTokenSeq tokens;
        return CryptoPlugin->keyexchange()->create_local_datawriter_crypto_tokens(tokens, *writer_, *remote_reader_,
                       exception_) &&
               CryptoPlugin->keyexchange()->set_remote_datawriter_crypto_tokens(*reader_, *remote_writer_, tokens,
                       exception_);
    }

    bool send_reader_tokens()
    {
        CryptoTokenSeq tokens;
        return CryptoPlugin->keyexchange()->create_local_datareader_crypto_tokens(tokens, *reader_, *remote_writer_,
                       exception_) &&
               CryptoPlugin->keyexchange()->set_remote_datareader_crypto_tokens(*writer_, *remote_reader_, tokens,
                       exception_);
    }

    void encode(
            ProtectedData& data)
    {
        auto transform = CryptoPlugin->cryptotransform();
        std::vector<std::shared_ptr<CryptoHandle>> participants{participant_A_remote_};
        std::vector<std::shared_ptr<CryptoHandle>> readers{remote_reader_->shared_from_this()};
        std::vector<std::shared_ptr<CryptoHandle>> writers{remote_writer_->shared_from_this()};
        std::vector<uint8_t> inline_qos;

        ASSERT_TRUE(transform->encode_rtps_message(data.rtps_message, plain_message_, *participant_A_, participants,
                exception_));
        ASSERT_TRUE(transform->encode_datawriter_submessage(data.writer_submessage, plain_message_, *writer_, readers,
                exception_));
        ASSERT_TRUE(transform->encode_datareader_submessage(data.reader_submessage, plain_message_, *reader_, writers,
                exception_));
        ASSERT_TRUE(transform->encode_serialized_payload(data.payload, inline_qos, plain_payload_, *writer_,
                exception_));
    }

    bool is_plain_message(
            const CDRMessage_t& message) const
    {
        return plain_message_.length == message.length &&
               0 == memcmp(plain_message_.buffer, message.buffer, message.length);
    }

    bool decode_rtps_message(
            ProtectedData& data)
    {
        CDRMessage_t decoded(RTPSMESSAGE_DEFAULT_SIZE);
        data.rtps_message.pos = 0;
        return CryptoPlugin->cryptotransform()->decode_rtps_message(decoded, data.rtps_message, *participant_B_,
                       *participant_B_remote_, exception_) && is_plain_message(decoded);
    }

    bool decode_writer_submessage(
            ProtectedData& data)
    {
        CDRMessage_t decoded(RTPSMESSAGE_DEFAULT_SIZE);
        data.writer_submessage.pos = 0;
        return CryptoPlugin->cryptotransform()->decode_datawriter_submessage(decoded, data.writer_submessage,
                       *reader_, *remote_writer_, exception_) && is_plain_message(decoded);
    }

    bool decode_reader_submessage(
            ProtectedData& data)
    {
        CDRMessage_t decoded(RTPSMESSAGE_DEFAULT_SIZE);
        data.reader_submessage.pos = 0;
        return CryptoPlugin->cryptotransform()->decode_datareader_submessage(decoded, data.reader_submessage,
                       *writer_, *remote_reader_, exception_) && is_plain_message(decoded);
    }

    bool decode_payload(
            ProtectedData& data)
    {
        SerializedPayload_t decoded(100);
        data.payload.pos = 0;
        return CryptoPlugin->cryptotransform()->decode_serialized_payload(decoded, data.payload,
                       std::vector<uint8_t>(), *reader_, *remote_writer_, exception_) &&
               0 == memcmp(plain_payload_.data, decoded.data, plain_payload_.length);
    }

    SecurityException exception_;
    eprosima::fastdds::rtps::PropertySeq properties_;
    CryptoHandle* identity_ = nullptr;
    CryptoHandle* permissions_ = nullptr;
    std::shared_ptr<CryptoHandle> secret_;

    std::shared_ptr<CryptoHandle> participant_A_;
    std::shared_ptr<CryptoHandle> participant_B_;
    //! B as seen from A
    std::shared_ptr<CryptoHandle> participant_A_remote_;
    //! A as seen from B
    std::shared_ptr<CryptoHandle> participant_B_remote_;

    CryptoHandle* writer_ = nullptr;
    CryptoHandle* reader_ = nullptr;
    //! Reader of B as seen from A
    CryptoHandle* remote_reader_ = nullptr;
    //! Writer of A as seen from B
    CryptoHandle* remote_writer_ = nullptr;

    CDRMessage_t plain_message_{RTPSMESSAGE_DEFAULT_SIZE};
    SerializedPayload_t plain_payload_{100};
};

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Revised key material is still accepted for data in flight, and rejected some seconds later without needing more
 * revisions. Otherwise, a revoked participant could keep forging data with the keys it knows.
 * Uses the protection kinds of the default governance of SROS 2, which does not enable origin authentication.
 */
TEST_F(CryptographyPluginKeyRevisionTest, transform_retired_key_material_expires)
{
    using namespace eprosima::fastdds::rtps::security;

    // rtps SIGN, metadata ENCRYPT, data ENCRYPT
    ASSERT_NO_FATAL_FAILURE(match_participants(0));
    ASSERT_NO_FATAL_FAILURE(match_endpoints(PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_PAYLOAD_ENCRYPTED));
    ASSERT_TRUE(send_participant_A_tokens() && send_writer_tokens() && send_reader_tokens());

    ProtectedData retired;
    ASSERT_NO_FATAL_FAILURE(encode(retired));

    ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_A_, exception_));
    ASSERT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_B_, exception_));
    ASSERT_TRUE(send_participant_A_tokens() && send_writer_tokens() && send_reader_tokens());
    // The same tokens may be sent again, which should not retire the current key material
    ASSERT_TRUE(send_participant_A_tokens() && send_writer_tokens() && send_reader_tokens());

    ProtectedData current;
    ASSERT_NO_FATAL_FAILURE(encode(current));

    // Check data in flight is accepted
    EXPECT_TRUE(decode_rtps_message(retired));
    EXPECT_TRUE(decode_writer_submessage(retired));
    EXPECT_TRUE(decode_reader_submessage(retired));
    EXPECT_TRUE(decode_payload(retired));

    // Check it is rejected after a while
    bool rtps_message_accepted = true;
    bool writer_submessage_accepted = true;
    bool reader_submessage_accepted = true;
    bool payload_accepted = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((rtps_message_accepted || writer_submessage_accepted || reader_submessage_accepted || payload_accepted) &&
            std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        rtps_message_accepted = decode_rtps_message(retired);
        writer_submessage_accepted = decode_writer_submessage(retired);
        reader_submessage_accepted = decode_reader_submessage(retired);
        payload_accepted = decode_payload(retired);
    }
    EXPECT_FALSE(rtps_message_accepted);
    EXPECT_FALSE(writer_submessage_accepted);
    EXPECT_FALSE(reader_submessage_accepted);
    EXPECT_FALSE(payload_accepted);

    // Check the current key material does not expire
    EXPECT_TRUE(decode_rtps_message(current));
    EXPECT_TRUE(decode_writer_submessage(current));
    EXPECT_TRUE(decode_reader_submessage(current));
    EXPECT_TRUE(decode_payload(current));
}

#if defined(__SANITIZE_THREAD__)
/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * The key material of a participant is revised and exchanged while other threads encode, decode and match.
 * SecurityManager does not serialize these calls, so the plugin has to protect the key material.
 * Run this test under ThreadSanitizer to detect the resulting data races.
 */
TEST_F(CryptographyPluginKeyRevisionTest, participant_key_material_concurrent_access)
{
    using namespace eprosima::fastdds::rtps::security;

    constexpr int num_revisions = 500;
    constexpr int num_threads = 3;

    ASSERT_NO_FATAL_FAILURE(match_participants(PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED));
    ASSERT_TRUE(send_participant_A_tokens());

    CDRMessage_t encoded_by_A(RTPSMESSAGE_DEFAULT_SIZE);
    {
        std::vector<std::shared_ptr<CryptoHandle>> receivers{participant_A_remote_};
        ASSERT_TRUE(CryptoPlugin->cryptotransform()->encode_rtps_message(encoded_by_A, plain_message_,
                *participant_A_, receivers, exception_));
        encoded_by_A.pos = 0;
    }

    // Relaxed accesses, so the flags do not hide races by synchronizing the threads
    std::atomic<int> running{0};
    std::atomic<bool> stop{false};

    // A sends messages to B and to its own endpoints
    std::thread encoder([&]()
            {
                SecurityException exception;
                CDRMessage_t encoded(RTPSMESSAGE_DEFAULT_SIZE);
                std::vector<std::shared_ptr<CryptoHandle>> receivers{participant_A_remote_, participant_A_};
                running.fetch_add(1, std::memory_order_relaxed);
                while (!stop.load(std::memory_order_relaxed))
                {
                    encoded.pos = 0;
                    encoded.length = 0;
                    EXPECT_TRUE(CryptoPlugin->cryptotransform()->encode_rtps_message(encoded, plain_message_,
                    *participant_A_, receivers, exception));
                }
            });

    // B receives a message from A. It is rejected once its key is no longer kept.
    std::thread decoder([&]()
            {
                SecurityException exception;
                CDRMessage_t decoded(RTPSMESSAGE_DEFAULT_SIZE);
                running.fetch_add(1, std::memory_order_relaxed);
                while (!stop.load(std::memory_order_relaxed))
                {
                    decoded.pos = 0;
                    decoded.length = 0;
                    CryptoPlugin->cryptotransform()->decode_rtps_message(decoded, encoded_by_A, *participant_B_,
                    *participant_B_remote_, exception);
                }
            });

    // A authorizes other participants
    std::thread matcher([&]()
            {
                SecurityException exception;
                running.fetch_add(1, std::memory_order_relaxed);
                while (!stop.load(std::memory_order_relaxed))
                {
                    std::shared_ptr<CryptoHandle> other =
                    CryptoPlugin->keyfactory()->register_matched_remote_participant(*participant_A_, *identity_,
                    *permissions_, *secret_, exception);
                    EXPECT_TRUE(other);
                    CryptoPlugin->keyfactory()->unregister_participant(other, exception);
                }
            });

    while (running.load(std::memory_order_relaxed) < num_threads)
    {
        std::this_thread::yield();
    }

    // A revises its key and B receives it
    for (int i = 0; i < num_revisions; ++i)
    {
        EXPECT_TRUE(CryptoPlugin->keyfactory()->regenerate_local_participant_key(*participant_A_, exception_));
        EXPECT_TRUE(send_participant_A_tokens());
    }

    stop.store(true, std::memory_order_relaxed);
    encoder.join();
    decoder.join();
    matcher.join();
}
#endif // defined(__SANITIZE_THREAD__)

/**
 * Lets the random number generator of OpenSSL fail after a number of successful requests, until it is destroyed.
 */
class RandomFailure
{
public:

    explicit RandomFailure(
            unsigned int successful_requests)
    {
        remaining() = successful_requests;
        failed() = 0;
        static RAND_METHOD method;
        method.bytes = random_bytes;
        method.pseudorand = random_bytes;
        method.status = []()
                {
                    return 1;
                };
        RAND_set_rand_method(&method);
    }

    ~RandomFailure()
    {
        RAND_set_rand_method(nullptr);
    }

    unsigned int failed_requests() const
    {
        return failed();
    }

private:

    static unsigned int& remaining()
    {
        static unsigned int value = 0;
        return value;
    }

    static unsigned int& failed()
    {
        static unsigned int value = 0;
        return value;
    }

    static int random_bytes(
            unsigned char* buffer,
            int size)
    {
        if (0 == remaining())
        {
            ++failed();
            return 0;
        }

        // Not random, but never the same twice, as the factory asks again when an id is already in use
        static uint32_t counter = 0;
        --remaining();
        ++counter;
        memset(buffer, 0, size);
        memcpy(buffer, &counter, (std::min)(static_cast<size_t>(size), sizeof(counter)));
        return 1;
    }

};

class CryptographyPluginRandomFailureTest : public CryptographyPluginKeyRevisionTest
{
protected:

    using ParticipantSecurityAttributes = eprosima::fastdds::rtps::security::ParticipantSecurityAttributes;
    using EndpointSecurityAttributes = eprosima::fastdds::rtps::security::EndpointSecurityAttributes;

    void SetUp() override
    {
        using namespace eprosima::fastdds::rtps::security;

        CryptographyPluginKeyRevisionTest::SetUp();

        match_participants(PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
                PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED);
        // The submessages and the payload do not share their key when only one of them is encrypted
        match_endpoints(PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED |
                PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED);
        ASSERT_TRUE(send_participant_A_tokens() && send_writer_tokens() && send_reader_tokens());
    }

    /**
     * Lets each request for random bytes fail in turn, until the operation needs no more of them.
     *
     * @return number of requests the operation needs
     */
    template<typename Operation>
    unsigned int fail_each_request(
            Operation operation)
    {
        for (unsigned int requests = 0; requests < 100; ++requests)
        {
            SecurityException exception;
            RandomFailure random_failure(requests);
            const bool result = operation(exception);
            if (0 == random_failure.failed_requests())
            {
                EXPECT_TRUE(result);
                return requests;
            }

            EXPECT_EQ(random_failure.failed_requests(), 1u);
            EXPECT_FALSE(result) << "after " << requests << " successful requests";
            EXPECT_STREQ(exception.what(), "Unable to generate random bytes");
        }

        ADD_FAILURE() << "The operation never ends";
        return 0;
    }

};

/**
 * @test Nothing is registered when its keys cannot be generated.
 */
TEST_F(CryptographyPluginRandomFailureTest, factory_register)
{
    using namespace eprosima::fastdds::rtps::security;

    auto factory = CryptoPlugin->keyfactory();

    ParticipantSecurityAttributes participant_attributes;
    participant_attributes.is_rtps_protected = true;
    participant_attributes.plugin_participant_attributes =
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED |
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED;

    EndpointSecurityAttributes endpoint_attributes;
    endpoint_attributes.is_submessage_protected = true;
    endpoint_attributes.is_payload_protected = true;
    endpoint_attributes.plugin_endpoint_attributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED;

    // Id of the session, salt, key and id of the key
    EXPECT_EQ(4u, fail_each_request([&](SecurityException& exception)
            {
                return nullptr != factory->register_local_participant(*identity_, *permissions_, properties_,
                       participant_attributes, exception);
            }));

    // Receiver specific key and its id
    EXPECT_EQ(2u, fail_each_request([&](SecurityException& exception)
            {
                return nullptr != factory->register_matched_remote_participant(*participant_A_, *identity_,
                       *permissions_, *secret_, exception);
            }));

    // The same as for a participant, twice
    EXPECT_EQ(8u, fail_each_request([&](SecurityException& exception)
            {
                return nullptr != factory->register_local_datawriter(*participant_A_, properties_,
                       endpoint_attributes, exception);
            }));
    EXPECT_EQ(4u, fail_each_request([&](SecurityException& exception)
            {
                return nullptr != factory->register_local_datareader(*participant_B_, properties_,
                       endpoint_attributes, exception);
            }));

    // Receiver specific key and its id
    EXPECT_EQ(2u, fail_each_request([&](SecurityException& exception)
            {
                return nullptr != factory->register_matched_remote_datareader(*writer_, *participant_A_remote_,
                       *secret_, false, exception);
            }));
    EXPECT_EQ(2u, fail_each_request([&](SecurityException& exception)
            {
                return nullptr != factory->register_matched_remote_datawriter(*reader_, *participant_B_remote_,
                       *secret_, exception);
            }));
}

/**
 * @test Nothing is encoded without a new initialization vector, and what is encoded afterwards can be decoded.
 */
TEST_F(CryptographyPluginRandomFailureTest, transform_encode)
{
    auto transform = CryptoPlugin->cryptotransform();
    std::vector<std::shared_ptr<CryptoHandle>> participants{participant_A_remote_};
    std::vector<std::shared_ptr<CryptoHandle>> readers{remote_reader_->shared_from_this()};
    std::vector<std::shared_ptr<CryptoHandle>> writers{remote_writer_->shared_from_this()};
    std::vector<uint8_t> inline_qos;

    // More times than a session key is used
    for (int i = 0; i < 40; ++i)
    {
        ProtectedData data;
        EXPECT_EQ(1u, fail_each_request([&](SecurityException& exception)
                {
                    return transform->encode_rtps_message(data.rtps_message, plain_message_, *participant_A_,
                           participants, exception);
                }));
        EXPECT_EQ(1u, fail_each_request([&](SecurityException& exception)
                {
                    return transform->encode_datawriter_submessage(data.writer_submessage, plain_message_, *writer_,
                           readers, exception);
                }));
        EXPECT_EQ(1u, fail_each_request([&](SecurityException& exception)
                {
                    return transform->encode_datareader_submessage(data.reader_submessage, plain_message_, *reader_,
                           writers, exception);
                }));
        EXPECT_EQ(1u, fail_each_request([&](SecurityException& exception)
                {
                    return transform->encode_serialized_payload(data.payload, inline_qos, plain_payload_, *writer_,
                           exception);
                }));

        ASSERT_TRUE(decode_rtps_message(data));
        ASSERT_TRUE(decode_writer_submessage(data));
        ASSERT_TRUE(decode_reader_submessage(data));
        ASSERT_TRUE(decode_payload(data));
    }
}

/**
 * @test All the current keys remain in use when the new ones cannot be generated.
 */
TEST_F(CryptographyPluginRandomFailureTest, factory_regenerate)
{
    auto factory = CryptoPlugin->keyfactory();

    for (unsigned int requests = 0; requests < 10; ++requests)
    {
        {
            SecurityException exception;
            RandomFailure random_failure(requests);
            ASSERT_FALSE(factory->regenerate_local_participant_key(*participant_A_, exception));
            ASSERT_EQ(random_failure.failed_requests(), 1u);
            ASSERT_STREQ(exception.what(), "Unable to generate random bytes");
        }

        // B has not received any new key
        ProtectedData data;
        encode(data);
        ASSERT_TRUE(decode_rtps_message(data)) << requests;
        ASSERT_TRUE(decode_writer_submessage(data)) << requests;
        ASSERT_TRUE(decode_reader_submessage(data)) << requests;
        ASSERT_TRUE(decode_payload(data)) << requests;
    }

    // Id of the session, and salt, key and id of the keys of the participant and the writer (two)
    {
        RandomFailure random_failure(10);
        ASSERT_TRUE(factory->regenerate_local_participant_key(*participant_A_, exception_));
        ASSERT_EQ(random_failure.failed_requests(), 0u);
    }

    ASSERT_TRUE(send_participant_A_tokens() && send_writer_tokens());

    ProtectedData data;
    encode(data);
    EXPECT_TRUE(decode_rtps_message(data));
    EXPECT_TRUE(decode_writer_submessage(data));
    EXPECT_TRUE(decode_payload(data));
}

#endif // ifndef _UNITTEST_SECURITY_CRYPTOGRAPHY_CRYPTOGRAPHYPLUGINTESTS_HPP_
