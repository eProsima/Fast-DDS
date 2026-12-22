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

#include "SecurityTests.hpp"

#include <rtps/security/MockAccessControlPlugin.h>

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_fail)
{
    initialization_ok();

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(Return(ValidationResult_t::VALIDATION_FAILED));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_FALSE(manager_.discovered_participant(participant_data));
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_ok)
{
    initialization_auth_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle), Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    return_handle(remote_identity_handle);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_pending_handshake_message)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillOnce(Return(true));

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    return_handle(remote_identity_handle);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_pending_handshake_request_fail)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(Return(ValidationResult_t::VALIDATION_FAILED));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_FALSE(manager_.discovered_participant(participant_data));

    return_handle(remote_identity_handle);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_pending_handshake_request_ok)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    auto shared_secret_handle = get_sh_ptr<MockSharedSecretHandle>();
    auto participant_crypto_handle = get_sh_ptr<MockParticipantCryptoHandle>();
    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(2).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
    EXPECT_CALL(*auth_plugin_, get_shared_secret(Ref(handshake_handle), _)).Times(1).
            WillOnce(Return(shared_secret_handle));
    EXPECT_CALL(*auth_plugin_, return_sharedsecret_handle(shared_secret_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_participant(Ref(*local_participant_crypto_handle_),
            Ref(remote_identity_handle), _, Ref(*shared_secret_handle), _)).Times(1).
            WillOnce(Return(participant_crypto_handle));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
            Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle), _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, unregister_participant(participant_crypto_handle, _)).Times(1).
            WillOnce(Return(true));

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    CacheChange_t kx_change_to_add;
    CacheChange_t* kx_change_to_remove = new CacheChange_t(500);
    expect_kx_exchange(kx_change_to_add, kx_change_to_remove);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    volatile_writer_->listener_->onWriterChangeReceivedByAll(volatile_writer_, kx_change_to_remove);

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_new_change_fail)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    HandshakeMessageToken handshake_message;

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
            WillOnce(Return(nullptr));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ASSERT_FALSE(manager_.discovered_participant(participant_data));

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_add_change_fail)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    HandshakeMessageToken handshake_message;
    CacheChange_t* change = new CacheChange_t(200);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(*stateless_writer_->history_, add_change_mock(change)).Times(1).
            WillOnce(Return(false));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ASSERT_FALSE(manager_.discovered_participant(participant_data));

    destroy_manager_and_change(change, false);

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_pending_handshake_request_pending_message)
{
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle_, _)).Times(1).
            WillOnce(Return(true));

    request_process_ok();

    EXPECT_CALL(*stateless_writer_->history_, remove_change(SequenceNumber_t{ 0, 1 })).Times(1).
            WillOnce(Return(true));
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_pending_handshake_request_pending_message_resent)
{
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle_, _)).Times(1).
            WillOnce(Return(true));

    CacheChange_t* request_message_change = nullptr;
    request_process_ok(&request_message_change);

    EXPECT_CALL(*stateless_writer_->history_, remove_change_and_reuse(request_message_change->sequenceNumber)).Times(1).
            WillOnce(Return(request_message_change));
    EXPECT_CALL(*stateless_writer_->history_, add_change_mock(request_message_change)).Times(1).
            WillOnce(Return(true));
    stateless_writer_->history_->wait_for_more_samples_than(1);

    destroy_manager_and_change(request_message_change);
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_pending_handshake_request_ok_with_final_message)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    HandshakeMessageToken handshake_message;
    CacheChange_t* change = new CacheChange_t(200);
    auto shared_secret_handle = get_sh_ptr<MockSharedSecretHandle>();
    auto participant_crypto_handle = get_sh_ptr<MockParticipantCryptoHandle>();
    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_OK_WITH_FINAL_MESSAGE)));
    EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(*stateless_writer_->history_, add_change_mock(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(2).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
    EXPECT_CALL(*auth_plugin_, get_shared_secret(Ref(handshake_handle), _)).Times(1).
            WillOnce(Return(shared_secret_handle));
    EXPECT_CALL(*auth_plugin_, return_sharedsecret_handle(shared_secret_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_participant(Ref(*local_participant_crypto_handle_),
            Ref(remote_identity_handle), _, Ref(*shared_secret_handle), _)).Times(1).
            WillOnce(Return(participant_crypto_handle));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
            Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle), _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, unregister_participant(participant_crypto_handle, _)).Times(1).
            WillOnce(Return(true));

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    CacheChange_t kx_change_to_add;
    CacheChange_t* kx_change_to_remove = new CacheChange_t(500);
    expect_kx_exchange(kx_change_to_add, kx_change_to_remove);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    volatile_writer_->listener_->onWriterChangeReceivedByAll(volatile_writer_, kx_change_to_remove);

    destroy_manager_and_change(change);

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

// Regression test: crypto tokens must only be sent to the participant they are addressed to.
TEST_F(SecurityTest, crypto_tokens_only_relevant_to_destination_participant)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    HandshakeMessageToken handshake_message;
    CacheChange_t* change = new CacheChange_t(200);
    auto shared_secret_handle = get_sh_ptr<MockSharedSecretHandle>();
    auto participant_crypto_handle = get_sh_ptr<MockParticipantCryptoHandle>();
    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_OK_WITH_FINAL_MESSAGE)));
    EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(*stateless_writer_->history_, add_change_mock(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(2).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
    EXPECT_CALL(*auth_plugin_, get_shared_secret(Ref(handshake_handle), _)).Times(1).
            WillOnce(Return(shared_secret_handle));
    EXPECT_CALL(*auth_plugin_, return_sharedsecret_handle(shared_secret_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_participant(Ref(*local_participant_crypto_handle_),
            Ref(remote_identity_handle), _, Ref(*shared_secret_handle), _)).Times(1).
            WillOnce(Return(participant_crypto_handle));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
            Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle), _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, unregister_participant(participant_crypto_handle, _)).Times(1).
            WillOnce(Return(true));

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    CacheChange_t kx_change_to_add;
    CacheChange_t* kx_change_to_remove = new CacheChange_t(500);
    expect_kx_exchange(kx_change_to_add, kx_change_to_remove);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    const GUID_t destination_reader(participant_data.m_guid.guidPrefix,
            participant_volatile_message_secure_reader_entity_id);
    GUID_t other_reader(destination_reader);
    other_reader.guidPrefix.value[11] ^= 0xFF;

    const eprosima::fastdds::rtps::IReaderDataFilter* filter = volatile_writer_->reader_data_filter();
    EXPECT_NE(nullptr, filter);
    if (nullptr != filter)
    {
        EXPECT_TRUE(filter->is_relevant(kx_change_to_add, destination_reader));
        EXPECT_FALSE(filter->is_relevant(kx_change_to_add, other_reader));

        CacheChange_t no_destination_change;
        EXPECT_TRUE(filter->is_relevant(no_destination_change, other_reader));
    }

    volatile_writer_->listener_->onWriterChangeReceivedByAll(volatile_writer_, kx_change_to_remove);

    destroy_manager_and_change(change);

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

// Regression test: participant crypto tokens claiming another participant as source must be discarded.
TEST_F(SecurityTest, participant_crypto_tokens_from_impersonator_discarded)
{
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle_, _)).Times(1).
            WillOnce(Return(true));

    final_message_process_ok();

    EXPECT_CALL(*stateless_writer_->history_, remove_change(SequenceNumber_t{0, 2})).Times(1).
            WillOnce(Return(true));

    ParticipantGenericMessage message;
    message.message_identity().source_guid(participant_data_.m_guid);
    message.destination_participant_key(participant_data_.m_guid);
    message.message_class_id("dds.sec.participant_crypto_tokens");
    ParticipantCryptoToken token;
    message.message_data().push_back(token);
    CacheChange_t* change =
            new CacheChange_t(static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(message))
                    + 4 /*encapsulation*/ + 4 /*margin required by addOctetVector*/);
    CDRMessage_t aux_msg(0);
    aux_msg.wraps = true;
    aux_msg.buffer = change->serializedPayload.data;
    aux_msg.max_size = change->serializedPayload.max_size;

    // Serialize encapsulation
    CDRMessage::addOctet(&aux_msg, 0);
    aux_msg.msg_endian = DEFAULT_ENDIAN;
    change->serializedPayload.encapsulation = PL_DEFAULT_ENCAPSULATION;
    CDRMessage::addOctet(&aux_msg, DEFAULT_ENCAPSULATION);
    CDRMessage::addUInt16(&aux_msg, 0);

    ASSERT_TRUE(CDRMessage::addParticipantGenericMessage(&aux_msg, message));
    change->serializedPayload.length = aux_msg.length;

    change->writerGUID = GUID_t(participant_data_.m_guid.guidPrefix,
                    participant_volatile_message_secure_writer_entity_id);
    change->writerGUID.guidPrefix.value[11] ^= 0xFF;

    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, set_remote_participant_crypto_tokens(_, _, _, _)).Times(0);
    EXPECT_CALL(*volatile_reader_->history_, remove_change_mock(change)).Times(1).
            WillOnce(Return(true));

    volatile_reader_->history_->add_change(change);
    volatile_reader_->listener_->onNewCacheChangeAdded(volatile_reader_, change);
}

TEST_F(SecurityTest, discovered_participant_ok)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    HandshakeMessageToken handshake_message;
    CacheChange_t* change = new CacheChange_t(200);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(*stateless_writer_->history_, add_change_mock(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    destroy_manager_and_change(change);

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

TEST_F(SecurityTest, discovered_participant_validate_remote_fail_and_then_ok)
{
    initialization_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    auto& handshake_handle = get_handle<MockHandshakeHandle>();
    HandshakeMessageToken handshake_message;
    CacheChange_t* change = new CacheChange_t(200);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(Return(ValidationResult_t::VALIDATION_FAILED));

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);
    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_FALSE(manager_.discovered_participant(participant_data));

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(*stateless_writer_->history_, add_change_mock(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    destroy_manager_and_change(change);

    return_handle(remote_identity_handle);
    return_handle(handshake_handle);
}

class SecurityTestParticipantLimit : public SecurityTest
{
public:

    SecurityTestParticipantLimit()
        : SecurityTest(make_limited_pattr())
    {
    }

private:

    static RTPSParticipantAttributes make_limited_pattr()
    {
        RTPSParticipantAttributes p;
        p.allocation.participants.maximum = 1;
        return p;
    }

};

// Regression test for CVE-2026-45092: verifies that discovered_participant succeeds when the participant count is below the configured maximum.
TEST_F(SecurityTestParticipantLimit, discovered_participant_below_limit_succeeds)
{
    initialization_auth_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    return_handle(remote_identity_handle);
}

// Regression test for CVE-2026-45092: verifies that a new unknown participant is rejected when the map is full.
TEST_F(SecurityTestParticipantLimit, discovered_participant_limit_rejects_unknown)
{
    initialization_auth_ok();

    auto& remote_identity_handle_a = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data_a(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data_a.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle_a),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_a, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info_a;
    info_a.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info_a.guid = participant_data_a.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info_a)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data_a));

    // Map is full; a participant with a different GUID must be rejected.
    ParticipantProxyData participant_data_b(c_default_RTPSParticipantAllocationAttributes);
    participant_data_b.m_guid.guidPrefix.value[0] = 0xAA;
    participant_data_b.m_guid.guidPrefix.value[1] = 0xBB;

    ASSERT_FALSE(manager_.discovered_participant(participant_data_b));

    return_handle(remote_identity_handle_a);
}

// Regression test for CVE-2026-45092: verifies that re-discovering an already-known participant succeeds even when the map is full.
TEST_F(SecurityTestParticipantLimit, discovered_participant_limit_allows_rediscovery)
{
    initialization_auth_ok();

    auto& remote_identity_handle_a = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data_a(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data_a.m_guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle_a),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_a, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(participant_, pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info_a;
    info_a.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info_a.guid = participant_data_a.m_guid;
    EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info_a)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data_a));

    // Map is full; the same participant must still be accepted via the lookup path.
    ASSERT_TRUE(manager_.discovered_participant(participant_data_a));

    return_handle(remote_identity_handle_a);
}

class SecurityTestPendingEndpointTokens : public SecurityTest
{
public:

    SecurityTestPendingEndpointTokens()
        : SecurityTestPendingEndpointTokens(
                make_limited_pattr())
    {
    }

protected:

    explicit SecurityTestPendingEndpointTokens(
            const RTPSParticipantAttributes& pattr)
        : SecurityTest(pattr)
    {
        endpoint_security_attributes_.is_submessage_protected = true;
        fill_participant_key(local_reader_guid_);
        local_reader_guid_.entityId = EntityId_t(0x00000104);
        fill_participant_key(local_writer_guid_);
        local_writer_guid_.entityId = EntityId_t(0x00000103);
    }

    void TearDown() override
    {
        if (nullptr != handshake_change_)
        {
            destroy_manager_and_change(handshake_change_);
        }

        return_handle(local_reader_handle_);
        return_handle(local_writer_handle_);
        return_handle(remote_writer_handle_1_);
        return_handle(remote_writer_handle_2_);
        return_handle(remote_reader_handle_1_);
        return_handle(remote_reader_handle_2_);

        SecurityTest::TearDown();
    }

    void authenticate_remote_participant()
    {
        initialization_ok();

        fill_participant_key(participant_data_.m_guid);
        participant_data_.m_guid.guidPrefix.value[11] ^= 0xFF;

        EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
                WillRepeatedly(Return(true));

        handshake_remote_participant();
    }

    void handshake_remote_participant()
    {
        delete handshake_change_;
        handshake_change_ = new CacheChange_t(200);

        EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
                WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle_),
                Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
        EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
                Ref(remote_identity_handle_), _, _)).Times(1).
                WillOnce(DoAll(SetArgPointee<0>(&handshake_handle_),
                SetArgPointee<1>(&handshake_message_),
                Return(ValidationResult_t::VALIDATION_OK_WITH_FINAL_MESSAGE)));
        EXPECT_CALL(*stateless_writer_, new_change(_, _, _)).Times(1).
                WillOnce(Return(handshake_change_));
        EXPECT_CALL(*stateless_writer_->history_, add_change_mock(handshake_change_)).Times(1).
                WillOnce(Return(true));
        EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_, _)).Times(1).
                WillRepeatedly(Return(true));
        EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle_, _)).Times(1).
                WillOnce(Return(true));
        EXPECT_CALL(participant_, pdp()).Times(2).WillRepeatedly(Return(&pdp_));
        EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
        EXPECT_CALL(pdp_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
        EXPECT_CALL(*auth_plugin_, get_shared_secret(Ref(handshake_handle_), _)).Times(1).
                WillOnce(Return(shared_secret_handle_));
        EXPECT_CALL(*auth_plugin_, return_sharedsecret_handle(shared_secret_handle_, _)).Times(1).
                WillRepeatedly(Return(true));
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                register_matched_remote_participant(Ref(*local_participant_crypto_handle_),
                Ref(remote_identity_handle_), _, Ref(*shared_secret_handle_), _)).Times(1).
                WillOnce(Return(participant_crypto_handle_));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
                Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle_), _)).Times(1).
                WillOnce(Return(true));
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, unregister_participant(participant_crypto_handle_, _)).Times(1).
                WillOnce(Return(true));

        ParticipantAuthenticationInfo info;
        info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
        info.guid = participant_data_.m_guid;
        EXPECT_CALL(*participant_.getListener(), onParticipantAuthentication(_, info)).Times(1);

        CacheChange_t* kx_change_to_remove = new CacheChange_t(500);
        expect_kx_exchange(kx_change_to_add_, kx_change_to_remove);

        ASSERT_TRUE(manager_.discovered_participant(participant_data_));

        volatile_writer_->listener_->onWriterChangeReceivedByAll(volatile_writer_, kx_change_to_remove);
    }

    void register_protected_reader()
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datareader(_, _, _, _)).Times(1).
                WillOnce(Return(&local_reader_handle_));

        PropertyPolicy reader_properties;
        reader_properties.properties().push_back({"topic_name", "ProtectedTopic"});

        ASSERT_TRUE(manager_.register_local_reader(local_reader_guid_, reader_properties,
                endpoint_security_attributes_));
    }

    void register_protected_writer()
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datawriter(_, _, _, _)).Times(1).
                WillOnce(Return(&local_writer_handle_));

        PropertyPolicy writer_properties;
        writer_properties.properties().push_back({"topic_name", "ProtectedTopic"});

        ASSERT_TRUE(manager_.register_local_writer(local_writer_guid_, writer_properties,
                endpoint_security_attributes_));
    }

    void receive_crypto_tokens(
            const std::string& message_class_id,
            const GUID_t& remote_endpoint,
            const GUID_t& local_endpoint)
    {
        ParticipantGenericMessage message;
        message.message_identity().source_guid(participant_data_.m_guid);
        message.destination_participant_key(guid);
        message.destination_endpoint_key(local_endpoint);
        message.source_endpoint_key(remote_endpoint);
        message.message_class_id(message_class_id);
        CryptoToken token;
        message.message_data().push_back(token);
        CacheChange_t* change =
                new CacheChange_t(static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(message))
                        + 4 /*encapsulation*/ + 4 /*margin required by addOctetVector*/);
        CDRMessage_t aux_msg(0);
        aux_msg.wraps = true;
        aux_msg.buffer = change->serializedPayload.data;
        aux_msg.max_size = change->serializedPayload.max_size;

        // Serialize encapsulation
        CDRMessage::addOctet(&aux_msg, 0);
        aux_msg.msg_endian = DEFAULT_ENDIAN;
        change->serializedPayload.encapsulation = PL_DEFAULT_ENCAPSULATION;
        CDRMessage::addOctet(&aux_msg, DEFAULT_ENCAPSULATION);
        CDRMessage::addUInt16(&aux_msg, 0);

        ASSERT_TRUE(CDRMessage::addParticipantGenericMessage(&aux_msg, message));
        change->serializedPayload.length = aux_msg.length;
        change->writerGUID = GUID_t(participant_data_.m_guid.guidPrefix,
                        participant_volatile_message_secure_writer_entity_id);

        EXPECT_CALL(*volatile_reader_->history_, remove_change_mock(change)).Times(1).
                WillOnce(Return(true));

        volatile_reader_->history_->add_change(change);
        volatile_reader_->listener_->onNewCacheChangeAdded(volatile_reader_, change);
    }

    void receive_writer_tokens(
            const GUID_t& remote_writer)
    {
        receive_crypto_tokens("dds.sec.datawriter_crypto_tokens", remote_writer, local_reader_guid_);
    }

    void receive_reader_tokens(
            const GUID_t& remote_reader)
    {
        receive_crypto_tokens("dds.sec.datareader_crypto_tokens", remote_reader, local_writer_guid_);
    }

    void discover_writer(
            const GUID_t& remote_writer)
    {
        WriterProxyData writer_data(1, 1);
        writer_data.guid(remote_writer);
        manager_.discovered_writer(local_reader_guid_, participant_data_.m_guid, writer_data,
                endpoint_security_attributes_);
    }

    void discover_reader(
            const GUID_t& remote_reader)
    {
        ReaderProxyData reader_data(1, 1);
        reader_data.guid(remote_reader);
        manager_.discovered_reader(local_writer_guid_, participant_data_.m_guid, reader_data,
                endpoint_security_attributes_);
    }

    void expect_writers_matched_in_order()
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                register_matched_remote_datawriter(Ref(local_reader_handle_), _, _, _)).Times(2).
                WillOnce(Return(&remote_writer_handle_1_)).
                WillOnce(Return(&remote_writer_handle_2_));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datareader_crypto_tokens(_, _, _, _)).
                WillRepeatedly(Return(false));
    }

    void expect_readers_matched_in_order()
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                register_matched_remote_datareader(Ref(local_writer_handle_), _, _, _, _)).Times(2).
                WillOnce(Return(&remote_reader_handle_1_)).
                WillOnce(Return(&remote_reader_handle_2_));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datawriter_crypto_tokens(_, _, _, _)).
                WillRepeatedly(Return(false));
    }

    GUID_t remote_endpoint(
            std::uint32_t entity_id) const
    {
        return GUID_t(participant_data_.m_guid.guidPrefix, EntityId_t(entity_id));
    }

    void remove_remote_participant()
    {
        EXPECT_CALL(*stateless_writer_->history_, remove_change(handshake_change_->sequenceNumber)).
                Times(1).WillOnce(Return(true));
        manager_.remove_participant(participant_data_);
    }

    CacheChange_t* handshake_change_ = nullptr;
    HandshakeMessageToken handshake_message_;
    CacheChange_t kx_change_to_add_;
    std::shared_ptr<SecretHandle> shared_secret_handle_ = get_sh_ptr<MockSharedSecretHandle>();
    std::shared_ptr<ParticipantCryptoHandle> participant_crypto_handle_ =
            get_sh_ptr<MockParticipantCryptoHandle>();
    MockDatareaderCryptoHandle& local_reader_handle_ = get_handle<MockDatareaderCryptoHandle>();
    MockDatawriterCryptoHandle& local_writer_handle_ = get_handle<MockDatawriterCryptoHandle>();
    MockDatawriterCryptoHandle& remote_writer_handle_1_ = get_handle<MockDatawriterCryptoHandle>();
    MockDatawriterCryptoHandle& remote_writer_handle_2_ = get_handle<MockDatawriterCryptoHandle>();
    MockDatareaderCryptoHandle& remote_reader_handle_1_ = get_handle<MockDatareaderCryptoHandle>();
    MockDatareaderCryptoHandle& remote_reader_handle_2_ = get_handle<MockDatareaderCryptoHandle>();
    GUID_t local_reader_guid_;
    GUID_t local_writer_guid_;
    EndpointSecurityAttributes endpoint_security_attributes_;

private:

    static RTPSParticipantAttributes make_limited_pattr()
    {
        RTPSParticipantAttributes p;
        p.allocation.writers.maximum = 1;
        p.allocation.readers.maximum = 1;
        return p;
    }

};

// Regression test: a remote participant cannot park crypto tokens for more writers than allocation.writers allows.
TEST_F(SecurityTestPendingEndpointTokens, pending_writer_tokens_limited_by_writers_allocation)
{
    authenticate_remote_participant();
    register_protected_reader();

    receive_writer_tokens(remote_endpoint(0x00000103));
    receive_writer_tokens(remote_endpoint(0x00000203));

    expect_writers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_1_), _, _)).
            Times(1).WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_2_), _, _)).
            Times(0);

    discover_writer(remote_endpoint(0x00000103));
    discover_writer(remote_endpoint(0x00000203));
}

// Regression test: crypto tokens parked for a local reader are dropped when that reader is unregistered.
TEST_F(SecurityTestPendingEndpointTokens, pending_writer_tokens_dropped_on_local_reader_unregister)
{
    authenticate_remote_participant();
    register_protected_reader();

    receive_writer_tokens(remote_endpoint(0x00000103));

    ASSERT_TRUE(manager_.unregister_local_reader(local_reader_guid_));
    register_protected_reader();

    receive_writer_tokens(remote_endpoint(0x00000203));

    expect_writers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_1_), _, _)).
            Times(0);
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_2_), _, _)).
            Times(1).WillOnce(Return(true));

    discover_writer(remote_endpoint(0x00000103));
    discover_writer(remote_endpoint(0x00000203));
}

// Regression test: a remote participant cannot park crypto tokens for more readers than allocation.readers allows.
TEST_F(SecurityTestPendingEndpointTokens, pending_reader_tokens_limited_by_readers_allocation)
{
    authenticate_remote_participant();
    register_protected_writer();

    receive_reader_tokens(remote_endpoint(0x00000104));
    receive_reader_tokens(remote_endpoint(0x00000204));

    expect_readers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_1_), _, _)).
            Times(1).WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_2_), _, _)).
            Times(0);

    discover_reader(remote_endpoint(0x00000104));
    discover_reader(remote_endpoint(0x00000204));
}

// Regression test: crypto tokens parked for a local writer are dropped when that writer is unregistered.
TEST_F(SecurityTestPendingEndpointTokens, pending_reader_tokens_dropped_on_local_writer_unregister)
{
    authenticate_remote_participant();
    register_protected_writer();

    receive_reader_tokens(remote_endpoint(0x00000104));

    ASSERT_TRUE(manager_.unregister_local_writer(local_writer_guid_));
    register_protected_writer();

    receive_reader_tokens(remote_endpoint(0x00000204));

    expect_readers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_1_), _, _)).
            Times(0);
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_2_), _, _)).
            Times(1).WillOnce(Return(true));

    discover_reader(remote_endpoint(0x00000104));
    discover_reader(remote_endpoint(0x00000204));
}

// Access control is optional, so only the tests about its checks configure the plugin.
class SecurityTestPendingEndpointTokensAccessControl : public SecurityTestPendingEndpointTokens
{
protected:

    void SetUp() override
    {
        SecurityTestPendingEndpointTokens::SetUp();
        SecurityPluginFactory::set_access_control_plugin(access_plugin_);

        // The participants, and the local endpoints, are always allowed
        ON_CALL(*access_plugin_, validate_local_permissions(_, _, _, _, _)).
                WillByDefault(WithArg<4>(Invoke(access_plugin_, &MockAccessControlPlugin::get_permissions_handle)));
        ON_CALL(*access_plugin_, check_create_participant(_, _, _, _)).WillByDefault(Return(true));
        ON_CALL(*access_plugin_, get_permissions_credential_token(_, _, _)).
                WillByDefault(DoAll(SetArgPointee<0>(&credential_token_), Return(true)));
        ON_CALL(*access_plugin_, get_participant_sec_attributes(_, _, _)).WillByDefault(Return(true));
        ON_CALL(*access_plugin_, validate_remote_permissions(_, _, _, _, _, _, _)).
                WillByDefault(WithArg<6>(Invoke(access_plugin_, &MockAccessControlPlugin::get_permissions_handle)));
        ON_CALL(*access_plugin_, check_remote_participant(_, _, _, _)).WillByDefault(Return(true));
        ON_CALL(*access_plugin_, check_create_datareader(_, _, _, _, _)).WillByDefault(Return(true));
        ON_CALL(*access_plugin_, get_datareader_sec_attributes(_, _, _, _, _)).WillByDefault(Return(true));
        ON_CALL(*access_plugin_, check_create_datawriter(_, _, _, _, _)).WillByDefault(Return(true));
        ON_CALL(*access_plugin_, get_datawriter_sec_attributes(_, _, _, _, _)).WillByDefault(Return(true));

        EXPECT_CALL(*auth_plugin_, set_permissions_credential_and_token(_, _, _)).WillRepeatedly(Return(true));
        EXPECT_CALL(*auth_plugin_, get_authenticated_peer_credential_token(_, _, _)).
                WillRepeatedly(DoAll(SetArgPointee<0>(&credential_token_), Return(true)));
        EXPECT_CALL(*auth_plugin_, return_authenticated_peer_credential_token(_, _)).WillRepeatedly(Return(true));
    }

    void TearDown() override
    {
        SecurityPluginFactory::release_access_control_plugin();
        SecurityTestPendingEndpointTokens::TearDown();
    }

    MockAccessControlPlugin* access_plugin_ = new ::testing::NiceMock<MockAccessControlPlugin>();
    PermissionsCredentialToken credential_token_;
};

// Regression test: a remote writer approved but still waiting for its crypto tokens is not matched with the data
// stored when it was approved once a later check of it fails.
TEST_F(SecurityTestPendingEndpointTokensAccessControl, approved_writer_dropped_when_check_fails_before_tokens)
{
    authenticate_remote_participant();
    register_protected_reader();

    const GUID_t remote_writer = remote_endpoint(0x00000103);

    // The writer is approved, and stored until its crypto tokens arrive
    EXPECT_CALL(*access_plugin_, check_remote_datawriter(_, _, _, _)).Times(2).
            WillOnce(Return(true)).
            WillOnce(Return(false));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datawriter(Ref(local_reader_handle_), _, _, _)).Times(1).
            WillOnce(Return(&remote_writer_handle_1_));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datareader_crypto_tokens(_, _, _, _)).Times(1).
            WillOnce(Return(true));
    CacheChange_t reader_tokens_change;
    CacheChange_t* reader_tokens_change_to_remove = new CacheChange_t(500);
    expect_kx_exchange(reader_tokens_change, reader_tokens_change_to_remove);

    discover_writer(remote_writer);
    volatile_writer_->listener_->onWriterChangeReceivedByAll(volatile_writer_, reader_tokens_change_to_remove);

    // A later check of the writer fails, so it is no longer stored
    discover_writer(remote_writer);

    // Its crypto tokens do not match it
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, set_remote_datawriter_crypto_tokens(_, _, _, _)).Times(0);

    receive_writer_tokens(remote_writer);
}

// Regression test: a remote reader approved but still waiting for its crypto tokens is not matched with the data
// stored when it was approved once a later check of it fails.
TEST_F(SecurityTestPendingEndpointTokensAccessControl, approved_reader_dropped_when_check_fails_before_tokens)
{
    authenticate_remote_participant();
    register_protected_writer();

    const GUID_t remote_reader = remote_endpoint(0x00000104);

    // The reader is approved, and stored until its crypto tokens arrive
    EXPECT_CALL(*access_plugin_, check_remote_datareader(_, _, _, _, _)).Times(2).
            WillOnce(Return(true)).
            WillOnce(Return(false));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datareader(Ref(local_writer_handle_), _, _, _, _)).Times(1).
            WillOnce(Return(&remote_reader_handle_1_));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datawriter_crypto_tokens(_, _, _, _)).Times(1).
            WillOnce(Return(true));
    CacheChange_t writer_tokens_change;
    CacheChange_t* writer_tokens_change_to_remove = new CacheChange_t(500);
    expect_kx_exchange(writer_tokens_change, writer_tokens_change_to_remove);

    discover_reader(remote_reader);
    volatile_writer_->listener_->onWriterChangeReceivedByAll(volatile_writer_, writer_tokens_change_to_remove);

    // A later check of the reader fails, so it is no longer stored
    discover_reader(remote_reader);

    // Its crypto tokens do not match it
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, set_remote_datareader_crypto_tokens(_, _, _, _)).Times(0);

    receive_reader_tokens(remote_reader);
}

class SecurityTestPendingEndpointTokensDefaultAllocation : public SecurityTestPendingEndpointTokens
{
public:

    SecurityTestPendingEndpointTokensDefaultAllocation()
        : SecurityTestPendingEndpointTokens(g_security_default_values_.pattr)
    {
    }

};

// Regression test: crypto tokens pending discovery are bounded even when allocation.writers is unlimited.
TEST_F(SecurityTestPendingEndpointTokensDefaultAllocation, pending_writer_tokens_bounded_with_default_allocation)
{
    authenticate_remote_participant();
    register_protected_reader();

    for (std::uint32_t i = 1; i <= 1000; ++i)
    {
        receive_writer_tokens(remote_endpoint((i << 8) | 0x03));
    }

    expect_writers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_1_), _, _)).
            Times(1).WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_2_), _, _)).
            Times(0);

    discover_writer(remote_endpoint((1u << 8) | 0x03));
    discover_writer(remote_endpoint((1000u << 8) | 0x03));
}

// Regression test: crypto tokens pending discovery are bounded even when allocation.readers is unlimited.
TEST_F(SecurityTestPendingEndpointTokensDefaultAllocation, pending_reader_tokens_bounded_with_default_allocation)
{
    authenticate_remote_participant();
    register_protected_writer();

    for (std::uint32_t i = 1; i <= 1000; ++i)
    {
        receive_reader_tokens(remote_endpoint((i << 8) | 0x04));
    }

    expect_readers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_1_), _, _)).
            Times(1).WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_2_), _, _)).
            Times(0);

    discover_reader(remote_endpoint((1u << 8) | 0x04));
    discover_reader(remote_endpoint((1000u << 8) | 0x04));
}

// Regression test: writer crypto tokens processed after the sender was removed are not applied to its next session.
TEST_F(SecurityTestPendingEndpointTokens, pending_writer_tokens_from_removed_participant_not_applied)
{
    authenticate_remote_participant();
    register_protected_reader();

    remove_remote_participant();
    receive_writer_tokens(remote_endpoint(0x00000103));

    handshake_remote_participant();
    receive_writer_tokens(remote_endpoint(0x00000203));

    expect_writers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_1_), _, _)).
            Times(0);
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_2_), _, _)).
            Times(1).WillOnce(Return(true));

    discover_writer(remote_endpoint(0x00000103));
    discover_writer(remote_endpoint(0x00000203));
}

// Regression test: reader crypto tokens processed after the sender was removed are not applied to its next session.
TEST_F(SecurityTestPendingEndpointTokens, pending_reader_tokens_from_removed_participant_not_applied)
{
    authenticate_remote_participant();
    register_protected_writer();

    remove_remote_participant();
    receive_reader_tokens(remote_endpoint(0x00000104));

    handshake_remote_participant();
    receive_reader_tokens(remote_endpoint(0x00000204));

    expect_readers_matched_in_order();
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_1_), _, _)).
            Times(0);
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_2_), _, _)).
            Times(1).WillOnce(Return(true));

    discover_reader(remote_endpoint(0x00000104));
    discover_reader(remote_endpoint(0x00000204));
}
