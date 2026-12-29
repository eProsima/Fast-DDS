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

#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <vector>

#include <mock/rtps/security/MockAccessControlPlugin.h>
#include <rtps/builtin/data/ParticipantProxyData.hpp>

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_fail)
{
    initialization_ok();

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(Return(ValidationResult_t::VALIDATION_FAILED));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.guid);
    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_FALSE(manager_.discovered_participant(participant_data));
}

TEST_F(SecurityTest, discovered_participant_validation_remote_identity_ok)
{
    initialization_auth_ok();

    auto& remote_identity_handle = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle), Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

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
    fill_participant_key(participant_data.guid);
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
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.guid);
    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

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
    fill_participant_key(participant_data.guid);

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
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(2).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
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
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    CacheChange_t kx_change_to_add;
    expect_kx_exchange(kx_change_to_add);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    volatile_writer_->listener_->on_writer_change_received_by_all(volatile_writer_, &kx_change_to_add);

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
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
            WillOnce(Return(nullptr));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.guid);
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
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(change)).Times(1).
            WillOnce(Return(false));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.guid);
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

    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), remove_change(SequenceNumber_t{ 0, 1 })).Times(1).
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

    EXPECT_CALL(mock::mock_of(stateless_writer_->history_),
            remove_change_and_reuse(request_message_change->sequenceNumber)).Times(1).
            WillOnce(Return(request_message_change));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(request_message_change)).Times(1).
            WillOnce(Return(true));
    mock::mock_of(stateless_writer_->history_).wait_for_more_samples_than(1);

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
    fill_participant_key(participant_data.guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_OK_WITH_FINAL_MESSAGE)));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(2).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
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
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    CacheChange_t kx_change_to_add;
    expect_kx_exchange(kx_change_to_add);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    volatile_writer_->listener_->on_writer_change_received_by_all(volatile_writer_, &kx_change_to_add);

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
    fill_participant_key(participant_data.guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_OK_WITH_FINAL_MESSAGE)));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(2).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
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
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    CacheChange_t kx_change_to_add;
    expect_kx_exchange(kx_change_to_add);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    const GUID_t destination_reader(participant_data.guid.guidPrefix,
            participant_volatile_message_secure_reader_entity_id);
    GUID_t other_reader(destination_reader);
    other_reader.guidPrefix.value[11] ^= 0xFF;

    const IReaderDataFilter* filter = volatile_writer_->reader_data_filter();
    EXPECT_NE(nullptr, filter);
    if (nullptr != filter)
    {
        EXPECT_TRUE(filter->is_relevant(kx_change_to_add, destination_reader));
        EXPECT_FALSE(filter->is_relevant(kx_change_to_add, other_reader));

        CacheChange_t no_destination_change;
        EXPECT_TRUE(filter->is_relevant(no_destination_change, other_reader));
    }

    volatile_writer_->listener_->on_writer_change_received_by_all(volatile_writer_, &kx_change_to_add);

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

    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), remove_change(SequenceNumber_t{0, 2})).Times(1).
            WillOnce(Return(true));

    ParticipantGenericMessage message;
    message.message_identity().source_guid(participant_data_.guid);
    message.destination_participant_key(participant_data_.guid);
    message.message_class_id("dds.sec.participant_crypto_tokens");
    ParticipantCryptoToken token;
    message.message_data().push_back(token);
    CacheChange_t* change =
            new CacheChange_t(static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(message))
                    + 4 /*encapsulation*/);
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

    change->writerGUID = GUID_t(participant_data_.guid.guidPrefix,
                    participant_volatile_message_secure_writer_entity_id);
    change->writerGUID.guidPrefix.value[11] ^= 0xFF;

    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, set_remote_participant_crypto_tokens(_, _, _, _)).Times(0);
    EXPECT_CALL(mock::mock_of(volatile_reader_->history_), remove_change(change)).Times(1).
            WillOnce(DoAll(DeleteArg<0>(), Return(true)));

    volatile_reader_->history_->add_change(change);
    volatile_reader_->listener_->on_new_cache_change_added(volatile_reader_, change);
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
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

    ParticipantProxyData participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data.guid);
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
    fill_participant_key(participant_data.guid);
    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_FALSE(manager_.discovered_participant(participant_data));

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_REQUEST)));
    EXPECT_CALL(*auth_plugin_, begin_handshake_request(_, _, Ref(local_identity_handle_),
            Ref(remote_identity_handle), _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&handshake_handle),
            SetArgPointee<1>(&handshake_message), Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
            WillOnce(Return(change));
    EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(change)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillRepeatedly(Return(true));
    EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);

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
    fill_participant_key(participant_data.guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info.guid = participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data));

    return_handle(remote_identity_handle);
}

// Regression test for CVE-2026-45092: verifies that a new unknown participant is rejected when the map is full.
TEST_F(SecurityTestParticipantLimit, discovered_participant_limit_rejects_unknown)
{
    initialization_auth_ok();

    auto& remote_identity_handle_a = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data_a(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data_a.guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle_a),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_a, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info_a;
    info_a.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info_a.guid = participant_data_a.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info_a)).Times(1);

    ASSERT_TRUE(manager_.discovered_participant(participant_data_a));

    // Map is full; a participant with a different GUID must be rejected.
    ParticipantProxyData participant_data_b(c_default_RTPSParticipantAllocationAttributes);
    participant_data_b.guid.guidPrefix.value[0] = 0xAA;
    participant_data_b.guid.guidPrefix.value[1] = 0xBB;

    ASSERT_FALSE(manager_.discovered_participant(participant_data_b));

    return_handle(remote_identity_handle_a);
}

// Regression test for CVE-2026-45092: verifies that re-discovering an already-known participant succeeds even when the map is full.
TEST_F(SecurityTestParticipantLimit, discovered_participant_limit_allows_rediscovery)
{
    initialization_auth_ok();

    auto& remote_identity_handle_a = get_handle<MockIdentityHandle>();
    ParticipantProxyData participant_data_a(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(participant_data_a.guid);

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&remote_identity_handle_a),
            Return(ValidationResult_t::VALIDATION_OK)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_a, _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(1).WillOnce(Return(&pdp_));
    EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);

    ParticipantAuthenticationInfo info_a;
    info_a.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
    info_a.guid = participant_data_a.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info_a)).Times(1);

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

        fill_participant_key(participant_data_.guid);
        participant_data_.guid.guidPrefix.value[11] ^= 0xFF;

        EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
                WillRepeatedly(Return(true));

        handshake_remote_participant();
    }

    //! Expectations to authenticate the remote participant, except the access to the PDP and the crypto tokens.
    void expect_remote_participant_authenticated()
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
        EXPECT_CALL(mock::mock_of(stateless_writer_->history_), create_change(_, _, _)).Times(1).
                WillOnce(Return(handshake_change_));
        EXPECT_CALL(mock::mock_of(stateless_writer_->history_), add_change(handshake_change_)).Times(1).
                WillOnce(Return(true));
        EXPECT_CALL(*auth_plugin_, return_identity_handle(&remote_identity_handle_, _)).Times(1).
                WillRepeatedly(Return(true));
        EXPECT_CALL(*auth_plugin_, return_handshake_handle(&handshake_handle_, _)).Times(1).
                WillOnce(Return(true));
        EXPECT_CALL(pdp_, notifyAboveRemoteEndpoints(_, true)).Times(1);
        EXPECT_CALL(pdp_mock_, get_participant_proxy_data_serialized(BIGEND)).Times(1);
        EXPECT_CALL(*auth_plugin_, get_shared_secret(Ref(handshake_handle_), _)).Times(1).
                WillOnce(Return(shared_secret_handle_));
        EXPECT_CALL(*auth_plugin_, return_sharedsecret_handle(shared_secret_handle_, _)).Times(1).
                WillRepeatedly(Return(true));
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                register_matched_remote_participant(Ref(*local_participant_crypto_handle_),
                Ref(remote_identity_handle_), _, Ref(*shared_secret_handle_), _)).Times(1).
                WillOnce(Return(participant_crypto_handle_));
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, unregister_participant(participant_crypto_handle_, _)).Times(1).
                WillOnce(Return(true));

        ParticipantAuthenticationInfo info;
        info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
        info.guid = participant_data_.guid;
        EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);
    }

    void handshake_remote_participant()
    {
        expect_remote_participant_authenticated();
        EXPECT_CALL(mock::mock_of(&participant_), pdp()).Times(2).WillRepeatedly(Return(&pdp_));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
                Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle_), _)).Times(1).
                WillOnce(Return(true));
        expect_kx_exchange(kx_change_to_add_);

        ASSERT_TRUE(manager_.discovered_participant(participant_data_));

        volatile_writer_->listener_->on_writer_change_received_by_all(volatile_writer_, &kx_change_to_add_);
    }

    void register_protected_reader()
    {
        register_protected_reader(local_reader_handle_);
    }

    void register_protected_reader(
            DatareaderCryptoHandle& handle)
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datareader(_, _, _, _)).Times(1).
                WillOnce(Return(&handle));

        PropertyPolicy reader_properties;
        reader_properties.properties().push_back({"topic_name", "ProtectedTopic"});

        ASSERT_TRUE(manager_.register_local_reader(local_reader_guid_, reader_properties,
                endpoint_security_attributes_));
    }

    void register_protected_writer()
    {
        register_protected_writer(local_writer_handle_);
    }

    void register_protected_writer(
            DatawriterCryptoHandle& handle)
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datawriter(_, _, _, _)).Times(1).
                WillOnce(Return(&handle));

        PropertyPolicy writer_properties;
        writer_properties.properties().push_back({"topic_name", "ProtectedTopic"});

        ASSERT_TRUE(manager_.register_local_writer(local_writer_guid_, writer_properties,
                endpoint_security_attributes_));
    }

    void receive_crypto_tokens(
            const std::string& message_class_id,
            const GUID_t& remote_endpoint,
            const GUID_t& local_endpoint,
            const std::string& token_class_id)
    {
        ParticipantGenericMessage message;
        message.message_identity().source_guid(participant_data_.guid);
        message.destination_participant_key(guid);
        message.destination_endpoint_key(local_endpoint);
        message.source_endpoint_key(remote_endpoint);
        message.message_class_id(message_class_id);
        CryptoToken token;
        token.class_id(token_class_id);
        message.message_data().push_back(token);
        CacheChange_t* change =
                new CacheChange_t(static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(message))
                        + 4 /*encapsulation*/);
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
        change->writerGUID = GUID_t(participant_data_.guid.guidPrefix,
                        participant_volatile_message_secure_writer_entity_id);

        EXPECT_CALL(mock::mock_of(volatile_reader_->history_), remove_change(change)).Times(1).
                WillOnce(DoAll(DeleteArg<0>(), Return(true)));

        volatile_reader_->history_->add_change(change);
        volatile_reader_->listener_->on_new_cache_change_added(volatile_reader_, change);
    }

    void receive_writer_tokens(
            const GUID_t& remote_writer,
            const std::string& token_class_id = std::string())
    {
        receive_crypto_tokens("dds.sec.datawriter_crypto_tokens", remote_writer, local_reader_guid_, token_class_id);
    }

    void receive_reader_tokens(
            const GUID_t& remote_reader,
            const std::string& token_class_id = std::string())
    {
        receive_crypto_tokens("dds.sec.datareader_crypto_tokens", remote_reader, local_writer_guid_, token_class_id);
    }

    void discover_writer(
            const GUID_t& remote_writer)
    {
        WriterProxyData writer_data(1, 1);
        writer_data.guid = remote_writer;
        manager_.discovered_writer(local_reader_guid_, participant_data_.guid, writer_data,
                endpoint_security_attributes_);
    }

    void discover_reader(
            const GUID_t& remote_reader)
    {
        ReaderProxyData reader_data(1, 1);
        reader_data.guid = remote_reader;
        manager_.discovered_reader(local_writer_guid_, participant_data_.guid, reader_data,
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
        return GUID_t(participant_data_.guid.guidPrefix, EntityId_t(entity_id));
    }

    void remove_remote_participant()
    {
        EXPECT_CALL(mock::mock_of(stateless_writer_->history_), remove_change(handshake_change_->sequenceNumber)).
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
        SecurityPluginFactoryMock::set_access_control_plugin(access_plugin_);

        // The participants, and the local endpoints, are always allowed
        ON_CALL(*access_plugin_, validate_local_permissions(_, _, _, _, _)).
                WillByDefault(WithArg<4>(Invoke(access_plugin_, &MockAccessControlPlugin::get_permissions_handle)));
        ON_CALL(*access_plugin_, check_create_participant(_, _, _)).WillByDefault(Return(true));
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
        SecurityPluginFactoryMock::release_access_control_plugin();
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
    expect_kx_exchange(reader_tokens_change);

    discover_writer(remote_writer);
    volatile_writer_->listener_->on_writer_change_received_by_all(volatile_writer_, &reader_tokens_change);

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
    expect_kx_exchange(writer_tokens_change);

    discover_reader(remote_reader);
    volatile_writer_->listener_->on_writer_change_received_by_all(volatile_writer_, &writer_tokens_change);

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

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Revoking a participant sends the revised writer crypto tokens to the readers that remain matched.
 */
TEST_F(SecurityTestPendingEndpointTokens, revoked_participant_redistributes_writer_tokens)
{
    authenticate_remote_participant();

    std::shared_ptr<Handle> local_writer_handle = get_sh_ptr<MockDatawriterCryptoHandle>();
    std::shared_ptr<Handle> remote_reader_handle = get_sh_ptr<MockDatareaderCryptoHandle>();

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datawriter(_, _, _, _)).Times(1).
            WillOnce(Return(local_writer_handle.get()));

    PropertyPolicy writer_properties;
    writer_properties.properties().push_back({"topic_name", "ProtectedTopic"});
    ASSERT_TRUE(manager_.register_local_writer(local_writer_guid_, writer_properties,
            endpoint_security_attributes_));

    std::vector<std::unique_ptr<CacheChange_t>> sent_changes;
    EXPECT_CALL(mock::mock_of(volatile_writer_->history_), create_change(_, _, _)).
            WillRepeatedly(Invoke([&sent_changes](uint32_t cdr_size, ChangeKind_t, InstanceHandle_t handle)
            {
                sent_changes.emplace_back(new CacheChange_t());
                sent_changes.back()->serializedPayload.reserve(cdr_size);
                sent_changes.back()->instanceHandle = handle;
                return sent_changes.back().get();
            }));
    EXPECT_CALL(mock::mock_of(volatile_writer_->history_), add_change(_)).WillRepeatedly(Return(true));

    // Check the writer tokens are sent to the remaining reader on matching and again after the revocation
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datareader(Ref(*local_writer_handle), _, _, _, _)).Times(1).
            WillOnce(Return(remote_reader_handle.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            create_local_datawriter_crypto_tokens(_, Ref(*local_writer_handle), Ref(*remote_reader_handle), _)).
            Times(2).WillRepeatedly(Return(true));

    discover_reader(remote_endpoint(0x00000104));

    // Discover the participant to revoke, still waiting for a handshake message
    auto& revoked_identity_handle = get_handle<MockIdentityHandle>();
    ParticipantProxyData revoked_participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(revoked_participant_data.guid);
    revoked_participant_data.guid.guidPrefix.value[11] ^= 0x0F;

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&revoked_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&revoked_identity_handle, _)).Times(1).
            WillOnce(Return(true));

    ASSERT_TRUE(manager_.discovered_participant(revoked_participant_data));

    EXPECT_CALL(*auth_plugin_, get_participant_guid(Ref(revoked_identity_handle))).Times(1).
            WillOnce(Return(revoked_participant_data.guid));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(mock::mock_of(&participant_), wlp()).WillRepeatedly(Return(nullptr));
    EXPECT_CALL(pdp_, removeRemoteEndpoints(_)).Times(AnyNumber());

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = revoked_participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            regenerate_local_participant_key(Ref(*local_participant_crypto_handle_), _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
            Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle_), _)).Times(1).
            WillOnce(Return(true));

    SecurityException exception;
    AuthenticationListener& listener = manager_;
    EXPECT_TRUE(listener.on_revoke_identity(*auth_plugin_, revoked_identity_handle, exception));

    destroy_manager_and_change(handshake_change_);
    return_handle(revoked_identity_handle);
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Revoking a participant sends the revised reader crypto tokens to the writers that remain matched.
 */
TEST_F(SecurityTestPendingEndpointTokens, revoked_participant_redistributes_reader_tokens)
{
    authenticate_remote_participant();

    std::shared_ptr<Handle> local_reader_handle = get_sh_ptr<MockDatareaderCryptoHandle>();
    std::shared_ptr<Handle> remote_writer_handle = get_sh_ptr<MockDatawriterCryptoHandle>();

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datareader(_, _, _, _)).Times(1).
            WillOnce(Return(local_reader_handle.get()));

    PropertyPolicy reader_properties;
    reader_properties.properties().push_back({"topic_name", "ProtectedTopic"});
    ASSERT_TRUE(manager_.register_local_reader(local_reader_guid_, reader_properties,
            endpoint_security_attributes_));

    std::vector<std::unique_ptr<CacheChange_t>> sent_changes;
    EXPECT_CALL(mock::mock_of(volatile_writer_->history_), create_change(_, _, _)).
            WillRepeatedly(Invoke([&sent_changes](uint32_t cdr_size, ChangeKind_t, InstanceHandle_t handle)
            {
                sent_changes.emplace_back(new CacheChange_t());
                sent_changes.back()->serializedPayload.reserve(cdr_size);
                sent_changes.back()->instanceHandle = handle;
                return sent_changes.back().get();
            }));
    EXPECT_CALL(mock::mock_of(volatile_writer_->history_), add_change(_)).WillRepeatedly(Return(true));

    // Check the reader tokens are sent to the remaining writer on matching and again after the revocation
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datawriter(Ref(*local_reader_handle), _, _, _)).Times(1).
            WillOnce(Return(remote_writer_handle.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            create_local_datareader_crypto_tokens(_, Ref(*local_reader_handle), Ref(*remote_writer_handle), _)).
            Times(2).WillRepeatedly(Return(true));

    discover_writer(remote_endpoint(0x00000103));

    // Discover the participant to revoke, still waiting for a handshake message
    auto& revoked_identity_handle = get_handle<MockIdentityHandle>();
    ParticipantProxyData revoked_participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(revoked_participant_data.guid);
    revoked_participant_data.guid.guidPrefix.value[11] ^= 0x0F;

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&revoked_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&revoked_identity_handle, _)).Times(1).
            WillOnce(Return(true));

    ASSERT_TRUE(manager_.discovered_participant(revoked_participant_data));

    EXPECT_CALL(*auth_plugin_, get_participant_guid(Ref(revoked_identity_handle))).Times(1).
            WillOnce(Return(revoked_participant_data.guid));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(mock::mock_of(&participant_), wlp()).WillRepeatedly(Return(nullptr));
    EXPECT_CALL(pdp_, removeRemoteEndpoints(_)).Times(AnyNumber());

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = revoked_participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            regenerate_local_participant_key(Ref(*local_participant_crypto_handle_), _)).Times(1).
            WillOnce(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_,
            Ref(*local_participant_crypto_handle_), Ref(*participant_crypto_handle_), _)).Times(1).
            WillOnce(Return(true));

    SecurityException exception;
    AuthenticationListener& listener = manager_;
    EXPECT_TRUE(listener.on_revoke_identity(*auth_plugin_, revoked_identity_handle, exception));

    destroy_manager_and_change(handshake_change_);
    return_handle(revoked_identity_handle);
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Revoking a participant revises the crypto tokens between matched endpoints of the local participant.
 */
TEST_F(SecurityTestPendingEndpointTokens, revoked_participant_redistributes_tokens_between_local_endpoints)
{
    initialization_ok();

    EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
            WillRepeatedly(Return(true));

    std::shared_ptr<Handle> local_writer_handle = get_sh_ptr<MockDatawriterCryptoHandle>();
    std::shared_ptr<Handle> local_reader_handle = get_sh_ptr<MockDatareaderCryptoHandle>();
    std::shared_ptr<Handle> matched_reader_handle = get_sh_ptr<MockDatareaderCryptoHandle>();
    std::shared_ptr<Handle> matched_writer_handle = get_sh_ptr<MockDatawriterCryptoHandle>();

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datawriter(_, _, _, _)).Times(1).
            WillOnce(Return(local_writer_handle.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_, register_local_datareader(_, _, _, _)).Times(1).
            WillOnce(Return(local_reader_handle.get()));

    PropertyPolicy properties;
    properties.properties().push_back({"topic_name", "ProtectedTopic"});
    ASSERT_TRUE(manager_.register_local_writer(local_writer_guid_, properties, endpoint_security_attributes_));
    ASSERT_TRUE(manager_.register_local_reader(local_reader_guid_, properties, endpoint_security_attributes_));

    // Check the tokens are set between both endpoints on matching and again after the revocation
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datareader(Ref(*local_writer_handle), _, _, _, _)).Times(1).
            WillOnce(Return(matched_reader_handle.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datawriter(Ref(*local_reader_handle), _, _, _)).Times(1).
            WillOnce(Return(matched_writer_handle.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            create_local_datawriter_crypto_tokens(_, Ref(*local_writer_handle), Ref(*matched_reader_handle), _)).
            Times(2).WillRepeatedly(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            create_local_datareader_crypto_tokens(_, Ref(*local_reader_handle), Ref(*matched_writer_handle), _)).
            Times(2).WillRepeatedly(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(*local_reader_handle), Ref(*matched_writer_handle), _, _)).
            Times(2).WillRepeatedly(Return(true));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(*local_writer_handle), Ref(*matched_reader_handle), _, _)).
            Times(2).WillRepeatedly(Return(true));

    GUID_t local_participant_guid;
    fill_participant_key(local_participant_guid);

    ReaderProxyData reader_data(1, 1);
    reader_data.guid = local_reader_guid_;
    manager_.discovered_reader(local_writer_guid_, local_participant_guid, reader_data,
            endpoint_security_attributes_);

    WriterProxyData writer_data(1, 1);
    writer_data.guid = local_writer_guid_;
    manager_.discovered_writer(local_reader_guid_, local_participant_guid, writer_data,
            endpoint_security_attributes_);

    // Discover the participant to revoke, still waiting for a handshake message
    auto& revoked_identity_handle = get_handle<MockIdentityHandle>();
    ParticipantProxyData revoked_participant_data(c_default_RTPSParticipantAllocationAttributes);
    fill_participant_key(revoked_participant_data.guid);
    revoked_participant_data.guid.guidPrefix.value[11] ^= 0x0F;

    EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
            WillOnce(DoAll(SetArgPointee<0>(&revoked_identity_handle),
            Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
    EXPECT_CALL(*auth_plugin_, return_identity_handle(&revoked_identity_handle, _)).Times(1).
            WillOnce(Return(true));

    ASSERT_TRUE(manager_.discovered_participant(revoked_participant_data));

    EXPECT_CALL(*auth_plugin_, get_participant_guid(Ref(revoked_identity_handle))).Times(1).
            WillOnce(Return(revoked_participant_data.guid));
    EXPECT_CALL(mock::mock_of(&participant_), pdp()).WillRepeatedly(Return(&pdp_));
    EXPECT_CALL(mock::mock_of(&participant_), wlp()).WillRepeatedly(Return(nullptr));
    EXPECT_CALL(pdp_, removeRemoteEndpoints(_)).Times(AnyNumber());

    ParticipantAuthenticationInfo info;
    info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
    info.guid = revoked_participant_data.guid;
    EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            regenerate_local_participant_key(Ref(*local_participant_crypto_handle_), _)).Times(1).
            WillOnce(Return(true));

    SecurityException exception;
    AuthenticationListener& listener = manager_;
    EXPECT_TRUE(listener.on_revoke_identity(*auth_plugin_, revoked_identity_handle, exception));

    manager_.destroy();
    return_handle(revoked_identity_handle);
}

MATCHER_P(HasSingleTokenOfClass, class_id, "")
{
    static_cast<void>(result_listener);
    return arg.size() == 1 && arg.front().class_id() == class_id;
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Writer crypto tokens received again before the remote writer is discovered replace the ones waiting for it.
 */
TEST_F(SecurityTestPendingEndpointTokens, pending_writer_tokens_replaced_by_revised_ones)
{
    authenticate_remote_participant();
    register_protected_reader();

    const GUID_t remote_writer = remote_endpoint(0x00000103);
    receive_writer_tokens(remote_writer, "original");
    receive_writer_tokens(remote_writer, "revised");

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datawriter(Ref(local_reader_handle_), _, _, _)).Times(1).
            WillOnce(Return(&remote_writer_handle_1_));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datareader_crypto_tokens(_, _, _, _)).
            WillRepeatedly(Return(false));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(local_reader_handle_), Ref(remote_writer_handle_1_),
            HasSingleTokenOfClass("revised"), _)).Times(1).WillOnce(Return(true));

    discover_writer(remote_writer);
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Reader crypto tokens received again before the remote reader is discovered replace the ones waiting for it.
 */
TEST_F(SecurityTestPendingEndpointTokens, pending_reader_tokens_replaced_by_revised_ones)
{
    authenticate_remote_participant();
    register_protected_writer();

    const GUID_t remote_reader = remote_endpoint(0x00000104);
    receive_reader_tokens(remote_reader, "original");
    receive_reader_tokens(remote_reader, "revised");

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datareader(Ref(local_writer_handle_), _, _, _, _)).Times(1).
            WillOnce(Return(&remote_reader_handle_1_));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datawriter_crypto_tokens(_, _, _, _)).
            WillRepeatedly(Return(false));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(local_writer_handle_), Ref(remote_reader_handle_1_),
            HasSingleTokenOfClass("revised"), _)).Times(1).WillOnce(Return(true));

    discover_reader(remote_reader);
}

/**
 * Revokes a participant at a chosen point. The class id of the tokens created is the key revision they carry.
 */
class SecurityTestKeyRevision : public SecurityTestPendingEndpointTokens
{
protected:

    void TearDown() override
    {
        // Wait for the threads still using the manager
        decoders_.clear();

        if (nullptr != handshake_change_)
        {
            destroy_manager_and_change(handshake_change_);
        }
        else
        {
            manager_.destroy();
        }
        return_handle(revoked_identity_handle_);

        SecurityTestPendingEndpointTokens::TearDown();
    }

    void initialize_local_participant()
    {
        initialization_ok();
        EXPECT_CALL(*auth_plugin_, return_identity_handle(&local_identity_handle_, _)).Times(1).
                WillRepeatedly(Return(true));
    }

    //! Discover the participant to revoke, which keeps waiting for a handshake message.
    void discover_participant_to_revoke()
    {
        ParticipantProxyData revoked_data(c_default_RTPSParticipantAllocationAttributes);
        fill_participant_key(revoked_data.guid);
        revoked_data.guid.guidPrefix.value[11] ^= 0x0F;

        EXPECT_CALL(*auth_plugin_, validate_remote_identity_rvr(_, Ref(local_identity_handle_), _, _, _)).Times(1).
                WillOnce(DoAll(SetArgPointee<0>(&revoked_identity_handle_),
                Return(ValidationResult_t::VALIDATION_PENDING_HANDSHAKE_MESSAGE)));
        EXPECT_CALL(*auth_plugin_, return_identity_handle(&revoked_identity_handle_, _)).Times(1).
                WillOnce(Return(true));

        ASSERT_TRUE(manager_.discovered_participant(revoked_data));

        EXPECT_CALL(*auth_plugin_, get_participant_guid(Ref(revoked_identity_handle_))).Times(1).
                WillOnce(Return(revoked_data.guid));
        EXPECT_CALL(mock::mock_of(&participant_), pdp()).WillRepeatedly(Return(&pdp_));
        EXPECT_CALL(mock::mock_of(&participant_), wlp()).WillRepeatedly(Return(nullptr));
        EXPECT_CALL(pdp_, removeRemoteEndpoints(_)).Times(AnyNumber());

        ParticipantAuthenticationInfo info;
        info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
        info.guid = revoked_data.guid;
        EXPECT_CALL(participant_.mock_listener(), onParticipantAuthentication(_, info)).Times(1);

        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                regenerate_local_participant_key(Ref(*local_participant_crypto_handle_), _)).Times(1).
                WillOnce(InvokeWithoutArgs([this]()
                {
                    ++revision_;
                    return true;
                }));
    }

    void revoke_participant()
    {
        SecurityException exception;
        AuthenticationListener& listener = manager_;
        EXPECT_TRUE(listener.on_revoke_identity(*auth_plugin_, revoked_identity_handle_, exception));
    }

    //! Create tokens with the current revision, and record the ones sent.
    void track_tokens()
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_participant_crypto_tokens(_, _, _, _)).
                WillRepeatedly(WithArg<0>(Invoke(this, &SecurityTestKeyRevision::create_tokens)));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datawriter_crypto_tokens(_, _, _, _)).
                WillRepeatedly(WithArg<0>(Invoke(this, &SecurityTestKeyRevision::create_tokens)));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_, create_local_datareader_crypto_tokens(_, _, _, _)).
                WillRepeatedly(WithArg<0>(Invoke(this, &SecurityTestKeyRevision::create_tokens)));
        EXPECT_CALL(mock::mock_of(volatile_writer_->history_), create_change(_, _, _)).
                WillRepeatedly(Invoke(this, &SecurityTestKeyRevision::create_volatile_change));
        EXPECT_CALL(mock::mock_of(volatile_writer_->history_), add_change(_)).
                WillRepeatedly(Invoke(this, &SecurityTestKeyRevision::add_volatile_change));
    }

    std::string current_revision() const
    {
        return "revision_" + std::to_string(revision_);
    }

    void expect_last_tokens_sent_are_current(
            const std::string& message_class_id)
    {
        EXPECT_EQ(1u, revision_);
        const std::vector<std::string>& sent = sent_tokens_[message_class_id];
        ASSERT_FALSE(sent.empty());
        EXPECT_EQ(current_revision(), sent.back());
    }

    //! Register a writer and a reader of the local participant, which are matched with match_local_xxx().
    void register_local_endpoints()
    {
        register_protected_writer(*local_writer_);
        register_protected_reader(*local_reader_);

        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                register_matched_remote_datareader(Ref(*local_writer_), _, _, _, _)).Times(1).
                WillOnce(Return(matched_reader_.get()));
        EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
                register_matched_remote_datawriter(Ref(*local_reader_), _, _, _)).Times(1).
                WillOnce(Return(matched_writer_.get()));
    }

    void match_local_reader()
    {
        ReaderProxyData reader_data(1, 1);
        reader_data.guid = local_reader_guid_;
        manager_.discovered_reader(local_writer_guid_, guid, reader_data, endpoint_security_attributes_);
    }

    void match_local_writer()
    {
        WriterProxyData writer_data(1, 1);
        writer_data.guid = local_writer_guid_;
        manager_.discovered_writer(local_reader_guid_, guid, writer_data, endpoint_security_attributes_);
    }

    //! Record the revision of the tokens set between the endpoints of the local participant.
    void track_local_tokens_set()
    {
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
                set_remote_datawriter_crypto_tokens(Ref(*local_reader_), Ref(*matched_writer_), _, _)).
                WillRepeatedly(WithArg<2>(Invoke([this](const DataHolderSeq& tokens)
                {
                    writer_tokens_set_.push_back(tokens.at(0).class_id());
                    return true;
                })));
        EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
                set_remote_datareader_crypto_tokens(Ref(*local_writer_), Ref(*matched_reader_), _, _)).
                WillRepeatedly(WithArg<2>(Invoke([this](const DataHolderSeq& tokens)
                {
                    reader_tokens_set_.push_back(tokens.at(0).class_id());
                    return true;
                })));
    }

    //! Check another thread cannot decode, which only needs shared access to the manager, while tokens are being set.
    bool set_tokens_checking_exclusive_access()
    {
        decoders_.push_back(std::async(std::launch::async, [this]()
                {
                    SerializedPayload_t encoded;
                    SerializedPayload_t decoded;
                    return manager_.decode_serialized_payload(encoded, decoded, GUID_t::unknown(), GUID_t::unknown());
                }));
        EXPECT_TRUE(std::future_status::timeout == decoders_.back().wait_for(std::chrono::milliseconds(200)));
        return true;
    }

    //! Called once, right before the next message is added to the volatile writer. The manager holds no lock then.
    std::function<void()> before_next_message_;

    MockIdentityHandle& revoked_identity_handle_ = get_handle<MockIdentityHandle>();
    std::shared_ptr<Handle> local_writer_ = get_sh_ptr<MockDatawriterCryptoHandle>();
    std::shared_ptr<Handle> local_reader_ = get_sh_ptr<MockDatareaderCryptoHandle>();
    std::shared_ptr<Handle> matched_writer_ = get_sh_ptr<MockDatawriterCryptoHandle>();
    std::shared_ptr<Handle> matched_reader_ = get_sh_ptr<MockDatareaderCryptoHandle>();
    std::vector<std::string> writer_tokens_set_;
    std::vector<std::string> reader_tokens_set_;

private:

    bool create_tokens(
            DataHolderSeq& tokens)
    {
        CryptoToken token;
        token.class_id(current_revision());
        tokens.assign(1, token);
        return true;
    }

    CacheChange_t* create_volatile_change(
            uint32_t cdr_size,
            ChangeKind_t,
            InstanceHandle_t handle)
    {
        if (before_next_message_)
        {
            std::function<void()> callback;
            callback.swap(before_next_message_);
            callback();
        }

        volatile_changes_.emplace_back(new CacheChange_t());
        volatile_changes_.back()->serializedPayload.reserve(cdr_size);
        volatile_changes_.back()->instanceHandle = handle;
        return volatile_changes_.back().get();
    }

    bool add_volatile_change(
            CacheChange_t* change)
    {
        CDRMessage_t msg(0);
        msg.wraps = true;
        msg.buffer = change->serializedPayload.data;
        msg.length = change->serializedPayload.length;
        msg.max_size = change->serializedPayload.max_size;
        msg.msg_endian = DEFAULT_ENDIAN;
        msg.pos = 4; // Encapsulation

        ParticipantGenericMessage message;
        EXPECT_TRUE(CDRMessage::readParticipantGenericMessage(&msg, message));
        EXPECT_EQ(1u, message.message_data().size());
        if (!message.message_data().empty())
        {
            sent_tokens_[message.message_class_id()].push_back(message.message_data().front().class_id());
        }
        return true;
    }

    uint32_t revision_ = 0;
    std::map<std::string, std::vector<std::string>> sent_tokens_;
    std::vector<std::unique_ptr<CacheChange_t>> volatile_changes_;
    std::vector<std::future<bool>> decoders_;
};

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * The last writer tokens sent carry the revised key when it is revised while a remote reader is being matched.
 */
TEST_F(SecurityTestKeyRevision, revised_writer_tokens_sent_last_when_racing_with_match)
{
    authenticate_remote_participant();
    register_protected_writer(*local_writer_);
    discover_participant_to_revoke();
    track_tokens();

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datareader(Ref(*local_writer_), _, _, _, _)).Times(1).
            WillOnce(Return(matched_reader_.get()));

    // Tokens with the original key are created but not sent yet
    before_next_message_ = [this]()
            {
                revoke_participant();
            };
    discover_reader(remote_endpoint(0x00000104));

    expect_last_tokens_sent_are_current("dds.sec.datawriter_crypto_tokens");
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * The last reader tokens sent carry the revised key when it is revised while a remote writer is being matched.
 */
TEST_F(SecurityTestKeyRevision, revised_reader_tokens_sent_last_when_racing_with_match)
{
    authenticate_remote_participant();
    register_protected_reader(*local_reader_);
    discover_participant_to_revoke();
    track_tokens();

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datawriter(Ref(*local_reader_), _, _, _)).Times(1).
            WillOnce(Return(matched_writer_.get()));

    // Tokens with the original key are created but not sent yet
    before_next_message_ = [this]()
            {
                revoke_participant();
            };
    discover_writer(remote_endpoint(0x00000103));

    expect_last_tokens_sent_are_current("dds.sec.datareader_crypto_tokens");
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * The last participant tokens sent carry the revised key when it is revised while a participant is authorized.
 */
TEST_F(SecurityTestKeyRevision, revised_participant_tokens_sent_last_when_racing_with_authorization)
{
    initialize_local_participant();
    fill_participant_key(participant_data_.guid);
    participant_data_.guid.guidPrefix.value[11] ^= 0xFF;

    discover_participant_to_revoke();
    expect_remote_participant_authenticated();
    track_tokens();

    // Tokens with the original key are created but not sent yet
    before_next_message_ = [this]()
            {
                revoke_participant();
            };
    ASSERT_TRUE(manager_.discovered_participant(participant_data_));

    expect_last_tokens_sent_are_current("dds.sec.participant_crypto_tokens");
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * A remote reader discovered again keeps its crypto handle, so the tokens sent carry the keys in use.
 */
TEST_F(SecurityTestKeyRevision, rediscovered_reader_keeps_crypto_handle)
{
    authenticate_remote_participant();
    register_protected_writer(*local_writer_);
    track_tokens();

    auto create_tokens = [](DataHolderSeq& tokens)
            {
                tokens.assign(1, CryptoToken());
                return true;
            };

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datareader(Ref(*local_writer_), _, _, _, _)).Times(1).
            WillOnce(Return(matched_reader_.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            create_local_datawriter_crypto_tokens(_, Ref(*local_writer_), Ref(*matched_reader_), _)).Times(2).
            WillRepeatedly(WithArg<0>(Invoke(create_tokens)));

    discover_reader(remote_endpoint(0x00000104));
    discover_reader(remote_endpoint(0x00000104));
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * A remote writer discovered again keeps its crypto handle, so the tokens sent carry the keys in use.
 */
TEST_F(SecurityTestKeyRevision, rediscovered_writer_keeps_crypto_handle)
{
    authenticate_remote_participant();
    register_protected_reader(*local_reader_);
    track_tokens();

    auto create_tokens = [](DataHolderSeq& tokens)
            {
                tokens.assign(1, CryptoToken());
                return true;
            };

    EXPECT_CALL(crypto_plugin_->cryptokeyfactory_,
            register_matched_remote_datawriter(Ref(*local_reader_), _, _, _)).Times(1).
            WillOnce(Return(matched_writer_.get()));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            create_local_datareader_crypto_tokens(_, Ref(*local_reader_), Ref(*matched_writer_), _)).Times(2).
            WillRepeatedly(WithArg<0>(Invoke(create_tokens)));

    discover_writer(remote_endpoint(0x00000103));
    discover_writer(remote_endpoint(0x00000103));
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Writer tokens waiting for the match of a reader of the same participant are replaced when the key is revised.
 */
TEST_F(SecurityTestKeyRevision, pending_local_writer_tokens_replaced_on_revision)
{
    initialize_local_participant();
    register_local_endpoints();
    discover_participant_to_revoke();
    track_tokens();
    track_local_tokens_set();

    match_local_reader();
    ASSERT_TRUE(writer_tokens_set_.empty());

    revoke_participant();
    match_local_writer();

    ASSERT_FALSE(writer_tokens_set_.empty());
    EXPECT_EQ(current_revision(), writer_tokens_set_.back());
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Reader tokens waiting for the match of a writer of the same participant are replaced when the key is revised.
 */
TEST_F(SecurityTestKeyRevision, pending_local_reader_tokens_replaced_on_revision)
{
    initialize_local_participant();
    register_local_endpoints();
    discover_participant_to_revoke();
    track_tokens();
    track_local_tokens_set();

    match_local_writer();
    ASSERT_TRUE(reader_tokens_set_.empty());

    revoke_participant();
    match_local_reader();

    ASSERT_FALSE(reader_tokens_set_.empty());
    EXPECT_EQ(current_revision(), reader_tokens_set_.back());
}

/**
 * @test Regression test for advisory GHSA-34q5-2mjx-mf5x.
 * Tokens between endpoints of the same participant are set with exclusive access, as decoding reads the same
 * key material with shared access.
 */
TEST_F(SecurityTestKeyRevision, local_tokens_set_with_exclusive_access)
{
    initialize_local_participant();
    register_local_endpoints();
    discover_participant_to_revoke();
    track_tokens();

    auto set_tokens = [this]()
            {
                return set_tokens_checking_exclusive_access();
            };

    // Both are set on matching, and again after the revocation
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datawriter_crypto_tokens(Ref(*local_reader_), Ref(*matched_writer_), _, _)).Times(2).
            WillRepeatedly(InvokeWithoutArgs(set_tokens));
    EXPECT_CALL(crypto_plugin_->cryptokeyexchange_,
            set_remote_datareader_crypto_tokens(Ref(*local_writer_), Ref(*matched_reader_), _, _)).Times(2).
            WillRepeatedly(InvokeWithoutArgs(set_tokens));

    match_local_reader();
    match_local_writer();
    revoke_participant();
}
