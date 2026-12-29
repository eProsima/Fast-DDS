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

/**
 * @file SecurityManager.h
 */

#include <rtps/security/SecurityManager.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <random>
#include <thread>

#include <fastdds/dds/log/Log.hpp>
#include <fastdds/rtps/attributes/HistoryAttributes.h>
#include <fastdds/rtps/builtin/data/ParticipantProxyData.h>
#include <fastdds/rtps/builtin/data/ReaderProxyData.h>
#include <fastdds/rtps/builtin/data/WriterProxyData.h>
#include <fastdds/rtps/builtin/discovery/endpoint/EDP.h>
#include <fastdds/rtps/builtin/discovery/participant/PDP.h>
#include <fastdds/rtps/builtin/liveliness/WLP.h>
#include <fastdds/rtps/history/ReaderHistory.h>
#include <fastdds/rtps/history/WriterHistory.h>
#include <fastdds/rtps/messages/CDRMessage.h>
#include <fastdds/rtps/participant/RTPSParticipantListener.h>
#include <fastdds/rtps/reader/StatefulReader.h>
#include <fastdds/rtps/reader/StatelessReader.h>
#include <fastdds/rtps/security/accesscontrol/AccessControl.h>
#include <fastdds/rtps/security/accesscontrol/EndpointSecurityAttributes.h>
#include <fastdds/rtps/security/accesscontrol/ParticipantSecurityAttributes.h>
#include <fastdds/rtps/security/accesscontrol/SecurityMaskUtilities.h>
#include <fastdds/rtps/security/authentication/Authentication.h>
#include <fastdds/rtps/security/exceptions/SecurityException.h>
#include <fastdds/rtps/writer/StatefulWriter.h>
#include <fastdds/rtps/writer/StatelessWriter.h>

#include <rtps/history/TopicPayloadPoolRegistry.hpp>
#include <rtps/network/NetworkFactory.h>
#include <rtps/network/utils/external_locators.hpp>
#include <rtps/participant/RTPSParticipantImpl.h>
#include <security/OpenSSLInit.hpp>

#include <openssl/pem.h>
#include <openssl/x509.h>

#define BUILTIN_ENDPOINT_PARTICIPANT_MESSAGE_SECURE_WRITER (1 << 20)
#define BUILTIN_ENDPOINT_PARTICIPANT_MESSAGE_SECURE_READER (1 << 21)
#define BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_WRITER (1 << 22)
#define BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_READER (1 << 23)
#define BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_WRITER (1 << 24)
#define BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_READER (1 << 25)

#define AUTHENTICATION_PARTICIPANT_STATELESS_MESSAGE "dds.sec.auth"
#define GMCLASSID_SECURITY_PARTICIPANT_CRYPTO_TOKENS "dds.sec.participant_crypto_tokens"
#define GMCLASSID_SECURITY_READER_CRYPTO_TOKENS "dds.sec.datareader_crypto_tokens"
#define GMCLASSID_SECURITY_WRITER_CRYPTO_TOKENS "dds.sec.datawriter_crypto_tokens"

// TODO(Ricardo) Add event because stateless messages can be not received.

using namespace eprosima::fastrtps;
using namespace eprosima::fastrtps::rtps;
using namespace eprosima::fastrtps::rtps::security;

namespace {

bool usleep_bool()
{
    std::this_thread::sleep_for (std::chrono::milliseconds(100));
    return true;
}

using PendingMessages = std::map<std::pair<GUID_t, GUID_t>, DataHolderSeq>;

// Remote endpoints per participant whose tokens may wait for discovery when no allocation limit is configured.
constexpr std::size_t DEFAULT_MAX_PENDING_REMOTE_ENDPOINTS = 64;

std::size_t pending_endpoints_limit(
        std::size_t configured)
{
    return (std::numeric_limits<std::size_t>::max dummy_avoid_winmax () == configured) ?
           DEFAULT_MAX_PENDING_REMOTE_ENDPOINTS : configured;
}

PendingMessages::iterator first_pending_message_from(
        PendingMessages& pending,
        const GuidPrefix_t& remote_prefix)
{
    return pending.lower_bound({GUID_t(remote_prefix, c_EntityId_Unknown), GUID_t::unknown()});
}

bool has_room_for_pending_message(
        PendingMessages& pending,
        const GUID_t& remote_endpoint,
        std::size_t max_remote_endpoints)
{
    std::size_t remote_endpoints = 0;
    GUID_t last_remote_endpoint;

    for (auto it = first_pending_message_from(pending, remote_endpoint.guidPrefix);
            it != pending.end() && it->first.first.guidPrefix == remote_endpoint.guidPrefix; ++it)
    {
        if (it->first.first == remote_endpoint)
        {
            return true;
        }

        if (it->first.first != last_remote_endpoint)
        {
            last_remote_endpoint = it->first.first;
            ++remote_endpoints;
        }
    }

    return remote_endpoints < max_remote_endpoints;
}

void erase_pending_messages_from(
        PendingMessages& pending,
        const GuidPrefix_t& remote_prefix)
{
    auto it = first_pending_message_from(pending, remote_prefix);
    while (it != pending.end() && it->first.first.guidPrefix == remote_prefix)
    {
        it = pending.erase(it);
    }
}

// Maximum number of different data announced for the GUID of a participant that is not authenticated yet.
constexpr std::size_t MAX_UNAUTHENTICATED_ANNOUNCEMENTS_PER_GUID = 4;

// Lifespan of an unauthenticated announcement that is not announced again, in maximum handshake durations.
constexpr std::uint32_t UNAUTHENTICATED_ANNOUNCEMENT_LIFESPAN_IN_HANDSHAKES = 1;

/**
 * Serializes participant data as it is announced, so announcements with the same content can be identified.
 *
 * @param participant_data Participant data to serialize.
 * @return The serialized data, or an empty vector if it cannot be serialized.
 */
std::vector<octet> serialize_announced_data(
        const ParticipantProxyData& participant_data)
{
    CDRMessage_t msg(participant_data.get_serialized_size(false));

    // writeToCDRMessage does not modify the participant data, but it is not const in this version's public API
    if (!const_cast<ParticipantProxyData&>(participant_data).writeToCDRMessage(&msg, false))
    {
        return {};
    }

    return std::vector<octet>(msg.buffer, msg.buffer + msg.length);
}

/**
 * Checks whether two lists have the same locators, without considering their order.
 *
 * @param lhs First list of locators.
 * @param rhs Second list of locators.
 * @return true if both lists have the same locators.
 */
bool have_same_locators(
        const ResourceLimitedVector<Locator_t>& lhs,
        const ResourceLimitedVector<Locator_t>& rhs)
{
    return (lhs.size() == rhs.size()) &&
           std::all_of(lhs.begin(), lhs.end(), [&rhs](const Locator_t& locator)
                   {
                       return std::find(rhs.begin(), rhs.end(), locator) != rhs.end();
                   });
}

/**
 * Checks whether two remote locator lists have the same unicast and multicast locators, without considering their
 * order.
 *
 * @param lhs First remote locator list.
 * @param rhs Second remote locator list.
 * @return true if both lists have the same locators.
 */
bool have_same_locators(
        const RemoteLocatorList& lhs,
        const RemoteLocatorList& rhs)
{
    return have_same_locators(lhs.unicast, rhs.unicast) && have_same_locators(lhs.multicast, rhs.multicast);
}

/**
 * Returns a random index in [0, size), not predictable by a remote participant.
 *
 * @param size Number of elements. Must be greater than 0.
 * @return The random index.
 */
std::size_t random_index(
        std::size_t size)
{
    thread_local std::mt19937 generator{std::random_device{}()};
    return std::uniform_int_distribution<std::size_t>(0, size - 1)(generator);
}

void erase_pending_messages_to(
        PendingMessages& pending,
        const GUID_t& local_endpoint)
{
    for (auto it = pending.begin(); it != pending.end();)
    {
        if (it->first.second == local_endpoint)
        {
            it = pending.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

} // namespace

SecurityManager::SecurityManager(
        RTPSParticipantImpl* participant,
        const RTPSParticipantAttributes& pattr,
        ISecurityPluginFactory& plugin_factory)
    : participant_stateless_message_listener_(*this)
    , participant_volatile_message_secure_listener_(*this)
    , participant_(participant)
    , factory_(plugin_factory)
    , domain_id_(0)
    , max_discovered_participants_(pattr.allocation.participants.maximum)
    , max_remote_writers_(pending_endpoints_limit(pattr.allocation.writers.maximum))
    , max_remote_readers_(pending_endpoints_limit(pattr.allocation.readers.maximum))
    , auth_last_sequence_number_(1)
    , crypto_last_sequence_number_(1)
    , temp_reader_proxies_({
                pattr.allocation.locators.max_unicast_locators,
                pattr.allocation.locators.max_multicast_locators,
                pattr.allocation.data_limits,
                pattr.allocation.content_filter})
    , temp_writer_proxies_({
                pattr.allocation.locators.max_unicast_locators,
                pattr.allocation.locators.max_multicast_locators,
                pattr.allocation.data_limits})
{
    assert(participant != nullptr);
}

SecurityManager::~SecurityManager()
{
    destroy();
}

bool SecurityManager::init(
        ParticipantSecurityAttributes& attributes,
        const PropertyPolicy& participant_properties)
{
    SecurityException exception;
    try
    {
        domain_id_ = participant_->get_domain_id();
        const PropertyPolicy log_properties = PropertyPolicyHelper::get_properties_with_prefix(
            participant_->get_const_attributes().properties,
            "dds.sec.log.builtin.DDS_LogTopic.");

        // length(log_properties) == 0 considered as logging disable.
        if (PropertyPolicyHelper::length(log_properties) > 0)
        {
            logging_plugin_ = factory_.create_logging_plugin(participant_properties);

            if (logging_plugin_ != nullptr)
            {
                LogOptions log_options;
                log_options.distribute = false;
                log_options.log_level = LoggingLevel::ERROR_LEVEL;
                log_options.log_file = "";

                const std::string* const distribute = PropertyPolicyHelper::find_property(log_properties, "distribute");
                if (distribute != nullptr)
                {
                    if (!distribute->compare("true") || !distribute->compare("1"))
                    {
                        log_options.distribute = true;
                    }
                    else if (!distribute->compare("false") || !distribute->compare("0"))
                    {
                        log_options.distribute = false;
                    }
                    else
                    {
                        throw SecurityException("Unknown value '" + *distribute + "' for LogOptions::distribute.");
                    }
                }

                const std::string* const log_level =
                        PropertyPolicyHelper::find_property(log_properties, "logging_level");
                if (log_level != nullptr)
                {
                    if (!string_to_LogLevel(*log_level, log_options.log_level, exception))
                    {
                        throw exception;
                    }
                }

                const std::string* const log_file = PropertyPolicyHelper::find_property(log_properties, "log_file");
                if (log_file != nullptr)
                {
                    log_options.log_file = *log_file;
                }

                if (!(logging_plugin_->set_guid(participant_->getGuid(), exception) &&
                        logging_plugin_->set_domain_id(domain_id_, exception)))
                {
                    throw exception;
                }

                if (!( logging_plugin_->set_log_options(log_options, exception) &&
                        logging_plugin_->enable_logging(exception)))
                {
                    throw exception;
                }
            }
            else
            {
                //TODO(artivis): If the factory fails instantiating 'authentication_plugin_',
                // a EPROSIMA_LOG_INFO is issued and this init function returns true. Is it a bug?
                // in the meantime we'll adopt a similar behavior here.
                EPROSIMA_LOG_INFO(SECURITY, "Could not create logging plugin. Security logging will be disabled.");
            }
        }

        const auto log_info_message = [this](const char* msg)
                {
                    if (logging_plugin_)
                    {
                        SecurityException logging_exception;
                        logging_plugin_->log(LoggingLevel::INFORMATIONAL_LEVEL, msg, "SecurityManager,init",
                                logging_exception);
                    }
                    else
                    {
                        EPROSIMA_LOG_INFO(SECURITY, msg);
                    }
                };

        authentication_plugin_ = factory_.create_authentication_plugin(participant_properties);

        if (authentication_plugin_ != nullptr)
        {
            // retrieve authentication properties, if any
            const PropertyPolicy auth_handshake_properties = PropertyPolicyHelper::get_properties_with_prefix(
                participant_->get_const_attributes().properties,
                "dds.sec.auth.builtin.PKI-DH.");

            // if auth_handshake_properties is empty, the default values are used
            if (PropertyPolicyHelper::length(auth_handshake_properties) > 0)
            {
                auth_handshake_props_.parse_from_property_policy(auth_handshake_properties);
            }

            authentication_plugin_->set_logger(logging_plugin_, exception);
            authentication_plugin_->set_listener(this, exception);

            // Provide the authentication plugin with the event scheduler so it can
            // arm per-identity certificate-expiration timers. Must happen before
            // validate_local_identity so the local identity expiry timer can be armed.
            authentication_plugin_->set_event_resource(participant_->getEventResource());

            // Validate local participant
            GUID_t adjusted_participant_key;
            ValidationResult_t ret = VALIDATION_FAILED;

            do
            {
                ret = authentication_plugin_->validate_local_identity(&local_identity_handle_,
                                adjusted_participant_key,
                                domain_id_,
                                participant_->get_const_attributes().properties,
                                participant_->getGuid(),
                                exception);
            }
            while (ret == VALIDATION_PENDING_RETRY && usleep_bool());

            if (ret == VALIDATION_OK)
            {
                assert(local_identity_handle_ != nullptr);
                assert(!local_identity_handle_->nil());

                // Set participant guid
                participant_->setGuid(adjusted_participant_key);

                access_plugin_ = factory_.create_access_control_plugin(participant_properties);

                if (access_plugin_ != nullptr)
                {
                    access_plugin_->set_logger(logging_plugin_, exception);
                    access_plugin_->set_listener(this, exception);

                    // Before validate_local_permissions, so the local grant timer can be armed
                    access_plugin_->set_event_resource(participant_->getEventResource());

                    local_permissions_handle_ = access_plugin_->validate_local_permissions(
                        *authentication_plugin_, *local_identity_handle_,
                        domain_id_,
                        participant_->get_const_attributes().properties,
                        exception);

                    if (local_permissions_handle_ != nullptr)
                    {
                        if (!local_permissions_handle_->nil())
                        {
                            if (access_plugin_->check_create_participant(*local_permissions_handle_,
                                    domain_id_, exception))
                            {
                                // Set credentials.
                                PermissionsCredentialToken* token = nullptr;
                                if (access_plugin_->get_permissions_credential_token(
                                            &token, *local_permissions_handle_, exception))
                                {

                                    if (authentication_plugin_->set_permissions_credential_and_token(
                                                *local_identity_handle_, *token, exception))
                                    {
                                        if (!access_plugin_->get_participant_sec_attributes(*local_permissions_handle_,
                                                attributes, exception))
                                        {
                                            access_plugin_->return_permissions_handle(local_permissions_handle_,
                                                    exception);
                                            local_permissions_handle_ = nullptr;
                                        }
                                    }
                                    else
                                    {
                                        access_plugin_->return_permissions_handle(local_permissions_handle_, exception);
                                        local_permissions_handle_ = nullptr;
                                    }

                                    access_plugin_->return_permissions_credential_token(token, exception);
                                }
                                else
                                {
                                    access_plugin_->return_permissions_handle(local_permissions_handle_, exception);
                                    local_permissions_handle_ = nullptr;
                                }
                            }
                            else
                            {
                                access_plugin_->return_permissions_handle(local_permissions_handle_, exception);
                                local_permissions_handle_ = nullptr;
                            }
                        }
                        else
                        {
                            access_plugin_->return_permissions_handle(local_permissions_handle_, exception);
                            local_permissions_handle_ = nullptr;
                        }
                    }
                    else
                    {
                        log_info_message(exception.what());
                    }
                }
                else
                {
                    log_info_message("Access control plugin not configured");
                }

                if (access_plugin_ == nullptr || local_permissions_handle_ != nullptr)
                {
                    crypto_plugin_ = factory_.create_cryptography_plugin(participant_properties);

                    if (crypto_plugin_ != nullptr)
                    {
                        crypto_plugin_->set_logger(logging_plugin_, exception);

                        // When no access control plugin is configured, local_permissions_handle_ is null
                        NilHandle nil_permissions_handle;
                        const PermissionsHandle& permissions_handle = (local_permissions_handle_ != nullptr) ?
                                *local_permissions_handle_ : nil_permissions_handle;

                        local_participant_crypto_handle_ =
                                crypto_plugin_->cryptokeyfactory()->register_local_participant(
                            *local_identity_handle_,
                            permissions_handle,
                            participant_properties.properties(),
                            attributes,
                            exception);

                        if (local_participant_crypto_handle_)
                        {
                            assert(!local_participant_crypto_handle_->nil());
                        }
                        else
                        {
                            log_info_message(exception.what());
                        }
                    }
                    else
                    {
                        log_info_message(exception.what());
                    }
                }
                else
                {
                    log_info_message("Cryptography plugin not configured");
                }

                if ((access_plugin_ == nullptr || local_permissions_handle_ != nullptr) &&
                        (crypto_plugin_ == nullptr || local_participant_crypto_handle_))
                {
                    if (access_plugin_ != nullptr)
                    {
                        access_plugin_->arm_permissions_expiry(*local_permissions_handle_);
                    }

                    // Should be activated here, to enable encription buffer on created entities
                    throw true;
                }
                else
                {
                    if (access_plugin_ != nullptr && local_permissions_handle_ == nullptr)
                    {
                        EPROSIMA_LOG_ERROR(SECURITY, "Participant is not allowed with its own permissions file.");
                    }

                    if (crypto_plugin_ != nullptr && local_participant_crypto_handle_ == nullptr)
                    {
                        EPROSIMA_LOG_ERROR(SECURITY, "Participant cryptography could not be configured.");
                    }
                }
            }

            // NOTE: This makes Participant creation fails, in some occasions without any info of what happened.
            // However, it has been decided to leave it this way.
            // For future developers struggling with security debugging issues, remember that the exception variable
            // at this point has relevant information.
            throw false;
        }
        else
        {
            log_info_message("Authentication plugin not configured. Security will be disabled");
        }
    }
    catch (const SecurityException& e)
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Logging plugin not configured. Security logging will be disabled. ("
                << e.what() << ").");
        delete logging_plugin_;
        logging_plugin_ = nullptr;
        return false;
    }
    catch (bool e)
    {
        if (!e)
        {
            // Unexpected code path. Let's log any errors
            EPROSIMA_LOG_ERROR(SECURITY, "Error while configuring security plugin.");
            if (0 != strlen(exception.what()))
            {
                EPROSIMA_LOG_ERROR(SECURITY, exception.what());
            }

            cancel_init();
            return false;
        }
    }
    catch (const std::exception& e)
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Error while configuring security plugin. (" << e.what() << ").");
        cancel_init();
        return false;
    }

    enable_security_manager();

    // The local identity certificate-expiration timer is armed by the builtin
    // authentication plugin during validate_local_identity, which notifies this
    // SecurityManager through AuthenticationListener::on_revoke_identity.

    return true;
}

void SecurityManager::cancel_init()
{
    SecurityException exception;
    if (local_participant_crypto_handle_)
    {
        crypto_plugin_->cryptokeyfactory()->unregister_participant(local_participant_crypto_handle_, exception);
        local_participant_crypto_handle_ = nullptr;
    }

    if (crypto_plugin_ != nullptr)
    {
        delete crypto_plugin_;
        crypto_plugin_ = nullptr;
    }

    //TODO(Ricardo) Return local_permissions

    if (access_plugin_ != nullptr)
    {
        if (local_permissions_handle_ != nullptr)
        {
            access_plugin_->return_permissions_handle(local_permissions_handle_, exception);
        }

        delete access_plugin_;
        access_plugin_ = nullptr;
    }

    if (authentication_plugin_ != nullptr)
    {
        if (local_identity_handle_ != nullptr)
        {
            authentication_plugin_->return_identity_handle(local_identity_handle_, exception);
        }

        delete authentication_plugin_;
        authentication_plugin_ = nullptr;
    }

    disable_security_manager();
}

void SecurityManager::destroy()
{
    disable_security_manager();

    if (authentication_plugin_ != nullptr)
    {
        shared_lock<shared_mutex> _(mutex_);

        SecurityException exception;

        // writer_handles_ and reader_handles_ contents reference the discovered_participants_ ones and are disposed on
        // this collection removal

        for (auto& dp_it : discovered_participants_)
        {
            std::shared_ptr<ParticipantCryptoHandle> participant_crypto_handle = dp_it.second->get_participant_crypto();
            if (participant_crypto_handle != nullptr)
            {
                crypto_plugin_->cryptokeyfactory()->unregister_participant(participant_crypto_handle, exception);
            }

            PermissionsHandle* permissions_handle = dp_it.second->get_permissions_handle();
            if (permissions_handle != nullptr)
            {
                access_plugin_->return_permissions_handle(permissions_handle, exception);
            }

            std::shared_ptr<SecretHandle> shared_secret_handle = dp_it.second->get_shared_secret();
            if (shared_secret_handle != nullptr)
            {
                authentication_plugin_->return_sharedsecret_handle(shared_secret_handle, exception);
            }

            remove_discovered_participant_info(dp_it.second->get_auth());
        }

        if (local_participant_crypto_handle_)
        {
            crypto_plugin_->cryptokeyfactory()->unregister_participant(local_participant_crypto_handle_, exception);
            local_participant_crypto_handle_ = nullptr;
        }

        if (local_permissions_handle_ != nullptr)
        {
            access_plugin_->return_permissions_handle(local_permissions_handle_, exception);
        }

        if (local_identity_handle_ != nullptr)
        {
            authentication_plugin_->return_identity_handle(local_identity_handle_, exception);
        }

    }

    std::lock_guard<shared_mutex> _(mutex_);

    // check the logic
    delete_entities();

    writer_handles_.clear();
    reader_handles_.clear();
    discovered_participants_.clear();

    local_permissions_handle_ = nullptr;
    local_identity_handle_ = nullptr;

    if (crypto_plugin_ != nullptr)
    {
        delete crypto_plugin_;
        crypto_plugin_ = nullptr;
    }

    if (access_plugin_ != nullptr)
    {
        delete access_plugin_;
        access_plugin_ = nullptr;
    }

    if (authentication_plugin_ != nullptr)
    {
        delete authentication_plugin_;
        authentication_plugin_ = nullptr;
    }

    if (logging_plugin_ != nullptr)
    {
        delete logging_plugin_;
        logging_plugin_ = nullptr;
    }
}

void SecurityManager::remove_discovered_participant_info(
        const DiscoveredParticipantInfo::AuthUniquePtr& auth_ptr)
{
    SecurityException exception;

    if (auth_ptr)
    {
        if (auth_ptr->handshake_handle_ != nullptr)
        {
            authentication_plugin_->return_handshake_handle(auth_ptr->handshake_handle_, exception);
            auth_ptr->handshake_handle_ = nullptr;
        }

        authentication_plugin_->return_identity_handle(auth_ptr->identity_handle_, exception);
        auth_ptr->identity_handle_ = nullptr;

        if (auth_ptr->change_sequence_number_ != SequenceNumber_t::unknown())
        {
            participant_stateless_message_writer_history_->remove_change(auth_ptr->change_sequence_number_);
            auth_ptr->change_sequence_number_ = SequenceNumber_t::unknown();
        }
    }
}

bool SecurityManager::remove_discovered_participant_info(
        const DiscoveredParticipantInfo::AuthUniquePtr& auth_ptr,
        SecurityException& exception)
{
    bool ok = true;

    if (auth_ptr)
    {
        if (auth_ptr->handshake_handle_ != nullptr)
        {
            if (!authentication_plugin_->return_handshake_handle(auth_ptr->handshake_handle_, exception))
            {
                ok = false;
            }
            auth_ptr->handshake_handle_ = nullptr;
        }

        if (!authentication_plugin_->return_identity_handle(auth_ptr->identity_handle_, exception))
        {
            ok = false;
        }
        auth_ptr->identity_handle_ = nullptr;

        if (auth_ptr->change_sequence_number_ != SequenceNumber_t::unknown())
        {
            participant_stateless_message_writer_history_->remove_change(auth_ptr->change_sequence_number_);
            auth_ptr->change_sequence_number_ = SequenceNumber_t::unknown();
        }
    }

    return ok;
}

bool SecurityManager::restore_discovered_participant_info(
        const GUID_t& remote_participant_key,
        DiscoveredParticipantInfo::AuthUniquePtr& auth_ptr)
{
    SecurityException exception;
    bool returned_value = false;

    shared_lock<shared_mutex> _(mutex_);

    auto dp_it = discovered_participants_.find(remote_participant_key);

    if (dp_it != discovered_participants_.end())
    {
        dp_it->second->set_auth(auth_ptr);
        returned_value = true;
    }
    else
    {
        remove_discovered_participant_info(std::move(auth_ptr));
    }

    return returned_value;
}

bool SecurityManager::discovered_participant(
        const ParticipantProxyData& participant_data)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    // Early return when ParticipantSecurityInfo does not match
    auto& sec_attrs = participant_->security_attributes();
    if (!sec_attrs.match(participant_data.security_attributes_, participant_data.plugin_security_attributes_))
    {
        return false;
    }

    if (authentication_plugin_ == nullptr)
    {
        participant_->pdp()->notifyAboveRemoteEndpoints(participant_data, true);
        return true;
    }

    SecurityException exception;
    AuthenticationStatus auth_status = AUTHENTICATION_INIT;

    // Create or find information
    bool newly_discovered = false;
    DiscoveredParticipantInfo::AuthUniquePtr remote_participant_info;
    // Use the information from the collection
    const ParticipantProxyData* remote_participant_data = nullptr;
    {
        std::lock_guard<shared_mutex> _(mutex_);

        auto dp_it = discovered_participants_.lower_bound(participant_data.m_guid);
        if ((dp_it != discovered_participants_.end()) && (dp_it->first == participant_data.m_guid))
        {
            // Already exists, use the information from the collection
            remote_participant_info = dp_it->second->get_auth();
            remote_participant_data = &dp_it->second->participant_data();
        }
        else if (discovered_participants_.size() < max_discovered_participants_)
        {
            // Create new element, because it is not discovered yet
            auto map_ret = discovered_participants_.emplace_hint(
                dp_it,
                participant_data.m_guid,
                std::unique_ptr<DiscoveredParticipantInfo>(
                    new DiscoveredParticipantInfo(auth_status, participant_data)));

            // New element, so mark as newly_discovered
            newly_discovered = true;
            // Use the recently created information from the collection
            remote_participant_info = map_ret->second->get_auth();
            remote_participant_data = &map_ret->second->participant_data();
        }
        else
        {
            // Using info level to avoid clogging the logs, since this could be triggered by an attacker flooding the
            // network with fake participants.
            EPROSIMA_LOG_INFO(SECURITY,
                    "Maximum number of discovered participants reached. Ignoring participant "
                    << participant_data.m_guid);
            return false;
        }
    }

    bool notify_part_authorized = false;
    if (newly_discovered && remote_participant_info && remote_participant_data != nullptr)
    {
        // Configure the timed event but do not start it
        const GUID_t guid = remote_participant_data->m_guid;
        remote_participant_info->event_.reset(new TimedEvent(participant_->getEventResource(),
                [&, guid]() -> bool
                {
                    resend_handshake_message_token(guid);
                    return true;
                },
                static_cast<double>(auth_handshake_props_.initial_handshake_resend_period_ms_)));

        IdentityHandle* remote_identity_handle = nullptr;

        // Validate remote participant.
        ValidationResult_t validation_ret = authentication_plugin_->validate_remote_identity(&remote_identity_handle,
                        *local_identity_handle_,
                        remote_participant_data->identity_token_,
                        remote_participant_data->m_guid, exception);

        switch (validation_ret)
        {
            case VALIDATION_OK:
                assert(remote_identity_handle != nullptr);
                auth_status = AUTHENTICATION_OK;
                break;
            case VALIDATION_PENDING_HANDSHAKE_REQUEST:
                assert(remote_identity_handle != nullptr);
                auth_status = AUTHENTICATION_REQUEST_NOT_SEND;
                break;
            case VALIDATION_PENDING_HANDSHAKE_MESSAGE:
                assert(remote_identity_handle != nullptr);
                auth_status = AUTHENTICATION_WAITING_REQUEST;
                break;
            case VALIDATION_PENDING_RETRY:
            // TODO(Ricardo) Send event.
            default:

                on_validation_failed(*remote_participant_data, exception);

                std::lock_guard<shared_mutex> _(mutex_);

                // Remove created element, because authentication failed.
                discovered_participants_.erase(remote_participant_data->m_guid);

                //TODO(Ricardo) cryptograhy registration in AUTHENTICAITON_OK
                return false;
        }

        EPROSIMA_LOG_INFO(SECURITY, "Discovered participant " << remote_participant_data->m_guid);

        // Match entities
        match_builtin_endpoints(*remote_participant_data);

        // Store new remote handle.
        remote_participant_info->auth_status_ = auth_status;
        remote_participant_info->identity_handle_ = remote_identity_handle;

        // TODO(Ricardo) Start cryptography if authentication ok in this point.
        // If authentication is successful, inform user about it.
        if (auth_status == AUTHENTICATION_OK)
        {
            //TODO(Ricardo) Shared secret on this case?
            std::shared_ptr<SecretHandle> ss;
            notify_part_authorized = participant_authorized(*remote_participant_data, remote_participant_info, ss);
        }
        else
        {
            store_unauthenticated_announcement(remote_participant_info, participant_data);
        }
    }
    else
    {
        // If cannot retrieve the authentication info pointer then return, because
        // it is used in other thread.
        if (!remote_participant_info)
        {
            return false;
        }

        // The plain SPDP is not protected, so other participants may announce the same GUID until it is authenticated
        if (remote_participant_info->auth_status_ != AUTHENTICATION_OK)
        {
            store_unauthenticated_announcement(remote_participant_info, participant_data);

            if (remote_participant_info->auth_status_ == AUTHENTICATION_FAILED)
            {
                restart_authentication(participant_data, remote_participant_info);
            }
        }
    }

    bool returnedValue = true;

    if (remote_participant_info->auth_status_ == AUTHENTICATION_REQUEST_NOT_SEND)
    {
        // Maybe send request.
        returnedValue = on_process_handshake(*remote_participant_data, remote_participant_info,
                        MessageIdentity(), HandshakeMessageToken(), notify_part_authorized);
    }

    restore_discovered_participant_info(remote_participant_data->m_guid, remote_participant_info);

    if (notify_part_authorized)
    {
        notify_participant_authorized(*remote_participant_data);
    }

    return returnedValue;
}

bool SecurityManager::remove_participant_unlocked(
        const GUID_t& remote_guid,
        SecurityException& exception)
{
    bool ok = true;

    {
        shared_lock<shared_mutex> sl(mutex_);

        auto dp_it = discovered_participants_.find(remote_guid);

        if (dp_it != discovered_participants_.end())
        {
            std::shared_ptr<ParticipantCryptoHandle> participant_crypto_handle =
                    dp_it->second->get_participant_crypto();
            if (participant_crypto_handle != nullptr)
            {
                dp_it->second->set_participant_crypto(nullptr);
                if (!crypto_plugin_->cryptokeyfactory()->unregister_participant(
                            participant_crypto_handle, exception))
                {
                    ok = false;
                }
            }

            PermissionsHandle* permissions_handle = dp_it->second->get_permissions_handle();
            if (permissions_handle != nullptr)
            {
                if (!access_plugin_->return_permissions_handle(permissions_handle, exception))
                {
                    ok = false;
                }
            }

            std::shared_ptr<SecretHandle> shared_secret_handle = dp_it->second->get_shared_secret();
            if (shared_secret_handle != nullptr)
            {
                if (!authentication_plugin_->return_sharedsecret_handle(
                            shared_secret_handle, exception))
                {
                    ok = false;
                }
            }

            DiscoveredParticipantInfo::AuthUniquePtr auth = dp_it->second->get_auth();
            auto residual_event = auth ? std::move(auth->event_) : nullptr;
            if (!remove_discovered_participant_info(auth, exception))
            {
                ok = false;
            }
        }
    }

    {
        std::lock_guard<shared_mutex> _(mutex_);

        for (auto& local_reader : reader_handles_)
        {
            for (auto wit = local_reader.second.associated_writers.begin();
                    local_reader.second.associated_writers.end() != wit;
                    )
            {
                if (wit->first.guidPrefix == remote_guid.guidPrefix)
                {
                    wit = local_reader.second.associated_writers.erase(wit);
                }
                else
                {
                    ++wit;
                }
            }
        }

        for (auto& local_writer : writer_handles_)
        {
            for (auto rit = local_writer.second.associated_readers.begin();
                    local_writer.second.associated_readers.end() != rit;
                    )
            {
                if (rit->first.guidPrefix == remote_guid.guidPrefix)
                {
                    rit = local_writer.second.associated_readers.erase(rit);
                }
                else
                {
                    ++rit;
                }
            }
        }

        remote_participant_pending_messages_.erase(remote_guid);
        erase_pending_messages_from(remote_writer_pending_messages_, remote_guid.guidPrefix);
        erase_pending_messages_from(remote_reader_pending_messages_, remote_guid.guidPrefix);
        pending_messages_limit_warned_.erase(remote_guid.guidPrefix);

        discovered_participants_.erase(remote_guid);
    }

    return ok;
}

void SecurityManager::remove_participant_unlocked(
        const GUID_t& remote_guid)
{
    SecurityException ignored;
    if (!remove_participant_unlocked(remote_guid, ignored))
    {
        EPROSIMA_LOG_WARNING(SECURITY, "Cleanup errors while removing participant " << remote_guid
                                                                                    << ": " << ignored.what());
    }
}

void SecurityManager::remove_participant(
        const ParticipantProxyData& participant_data)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return;
    }

    unmatch_builtin_endpoints(participant_data);
    remove_participant_unlocked(participant_data.m_guid);
}

void SecurityManager::store_unauthenticated_announcement(
        DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info,
        const ParticipantProxyData& participant_data) const
{
    auto& announcements = remote_participant_info->unauthenticated_announcements_;
    const auto expiration = std::chrono::steady_clock::now() +
            UNAUTHENTICATED_ANNOUNCEMENT_LIFESPAN_IN_HANDSHAKES * auth_handshake_props_.max_handshake_duration();
    std::vector<octet> serialized_data = serialize_announced_data(participant_data);

    for (UnauthenticatedAnnouncement& announcement : announcements)
    {
        if (announcement.serialized_data == serialized_data)
        {
            announcement.expiration = expiration;
            return;
        }
    }

    // Using info level to avoid clogging the logs, since this could be triggered by an attacker.
    EPROSIMA_LOG_INFO(SECURITY, "New data announced for participant " << participant_data.m_guid
                                                                      << ", which is not authenticated yet");

    UnauthenticatedAnnouncement announcement{
        std::unique_ptr<ParticipantProxyData>(new ParticipantProxyData(participant_data)),
        std::move(serialized_data), expiration};
    if (announcements.size() < MAX_UNAUTHENTICATED_ANNOUNCEMENTS_PER_GUID)
    {
        announcements.push_back(std::move(announcement));
    }
    else
    {
        announcements[random_index(announcements.size())] = std::move(announcement);
    }
}

void SecurityManager::remove_expired_unauthenticated_announcements(
        DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info) const
{
    auto& announcements = remote_participant_info->unauthenticated_announcements_;
    if (announcements.size() <= 1)
    {
        return;
    }

    // Find the earliest and the latest expirations in a single traversal
    const auto bounds = std::minmax_element(announcements.begin(), announcements.end(),
                    [](const UnauthenticatedAnnouncement& lhs, const UnauthenticatedAnnouncement& rhs)
                    {
                        return lhs.expiration < rhs.expiration;
                    });
    const auto now = std::chrono::steady_clock::now();

    // Nothing has expired yet
    if (now <= bounds.first->expiration)
    {
        return;
    }

    // Keep the latest one, even if expired, so the handshake messages can always be sent somewhere
    const auto latest_expiration = bounds.second->expiration;

    announcements.erase(std::remove_if(announcements.begin(), announcements.end(),
            [&](const UnauthenticatedAnnouncement& announcement)
            {
                return announcement.expiration < now && announcement.expiration != latest_expiration;
            }), announcements.end());
}

void SecurityManager::target_next_unauthenticated_announcement(
        DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info)
{
    remove_expired_unauthenticated_announcements(remote_participant_info);

    const auto& announcements = remote_participant_info->unauthenticated_announcements_;
    if (announcements.empty())
    {
        return;
    }

    const std::size_t target = remote_participant_info->next_announcement_to_target_ % announcements.size();
    remote_participant_info->next_announcement_to_target_ = target + 1;

    const ParticipantProxyData& target_data = *announcements[target].data;
    if (!have_same_locators(target_data.metatraffic_locators, remote_participant_info->targeted_metatraffic_locators_))
    {
        remote_participant_info->targeted_metatraffic_locators_ = target_data.metatraffic_locators;

        // Match it again instead of updating it, which logs a warning an attacker could trigger
        if (participant_stateless_message_writer_ != nullptr)
        {
            participant_stateless_message_writer_->matched_reader_remove(
                GUID_t(target_data.m_guid.guidPrefix, participant_stateless_message_reader_entity_id));
        }
        match_stateless_message_reader(target_data);
    }
}

bool SecurityManager::apply_authenticated_participant_data(
        const ParticipantProxyData& participant_data,
        DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info,
        const std::vector<uint8_t>& authenticated_participant_data)
{
    // Read the participant data authenticated by the handshake
    ParticipantProxyData authenticated(participant_->get_const_attributes().allocation);
    CDRMessage_t msg(0);
    msg.wraps = true;
    msg.msg_endian = BIGEND;
    msg.length = static_cast<uint32_t>(authenticated_participant_data.size());
    msg.max_size = msg.length;
    msg.buffer = const_cast<octet*>(authenticated_participant_data.data());

    if (authenticated_participant_data.empty() ||
            !authenticated.readFromCDRMessage(&msg, false, participant_->network_factory(),
            participant_->has_shm_transport(), true, participant_data.m_VendorId) ||
            (authenticated.m_guid != participant_data.m_guid) ||
            (authenticated.metatraffic_locators.unicast.empty() &&
            authenticated.metatraffic_locators.multicast.empty()) ||
            !participant_->security_attributes().match(authenticated.security_attributes_,
            authenticated.plugin_security_attributes_))
    {
        // Never fall back to the announced data, as it may come from another participant
        EPROSIMA_LOG_WARNING(SECURITY, "Participant " << participant_data.m_guid
                                                      << " did not authenticate usable participant data");
        return false;
    }

    const auto mutable_attributes = participant_->get_mutable_attributes();
    fastdds::rtps::network::external_locators::filter_remote_locators(authenticated,
            mutable_attributes.builtin.metatraffic_external_unicast_locators,
            mutable_attributes.default_external_unicast_locators,
            participant_->get_const_attributes().ignore_non_matching_locators);
    authenticated.m_sample_identity = participant_data.m_sample_identity;

    remote_participant_info->unauthenticated_announcements_.clear();

    {
        shared_lock<shared_mutex> _(mutex_);

        auto dp_it = discovered_participants_.find(participant_data.m_guid);
        if (dp_it != discovered_participants_.end())
        {
            dp_it->second->update_participant_data(authenticated);
        }
    }

    match_builtin_endpoints(authenticated);
    return true;
}

void SecurityManager::restart_authentication(
        const ParticipantProxyData& participant_data,
        DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info)
{
    SecurityException exception;

    // Discard what is left of the previous handshake
    if (remote_participant_info->event_)
    {
        remote_participant_info->event_->cancel_timer();
        remote_participant_info->event_->update_interval_millisec(
            static_cast<double>(auth_handshake_props_.initial_handshake_resend_period_ms_));
    }
    if (remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
    {
        participant_stateless_message_writer_history_->remove_change(remote_participant_info->change_sequence_number_);
        remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();
    }
    if (remote_participant_info->handshake_handle_ != nullptr)
    {
        authentication_plugin_->return_handshake_handle(remote_participant_info->handshake_handle_, exception);
        remote_participant_info->handshake_handle_ = nullptr;
    }
    remote_participant_info->handshake_requests_sent_ = 0;
    remote_participant_info->expected_sequence_number_ = 0;
    remote_participant_info->request_participant_data_.clear();
    remote_participant_info->request_challenge_.clear();

    // The previous handshake may have left data in the identity handle, so use a new one. This also decides again
    // which participant starts the handshake, which must never change.
    IdentityHandle* remote_identity_handle = nullptr;
    ValidationResult_t validation_ret = authentication_plugin_->validate_remote_identity(&remote_identity_handle,
                    *local_identity_handle_,
                    participant_data.identity_token_,
                    participant_data.m_guid, exception);

    AuthenticationStatus auth_status = AUTHENTICATION_FAILED;
    switch (validation_ret)
    {
        case VALIDATION_PENDING_HANDSHAKE_REQUEST:
            auth_status = AUTHENTICATION_REQUEST_NOT_SEND;
            break;
        case VALIDATION_PENDING_HANDSHAKE_MESSAGE:
            auth_status = AUTHENTICATION_WAITING_REQUEST;
            break;
        default:
            // Keep the previous identity handle, and try again with the next announcement
            if (remote_identity_handle != nullptr)
            {
                authentication_plugin_->return_identity_handle(remote_identity_handle, exception);
            }
            EPROSIMA_LOG_INFO(SECURITY, "Cannot restart the authentication of participant " << participant_data.m_guid);
            remote_participant_info->auth_status_ = AUTHENTICATION_FAILED;
            return;
    }

    assert(remote_identity_handle != nullptr);
    authentication_plugin_->return_identity_handle(remote_participant_info->identity_handle_, exception);
    remote_participant_info->identity_handle_ = remote_identity_handle;
    remote_participant_info->auth_status_ = auth_status;
}

bool SecurityManager::on_process_handshake(
        const ParticipantProxyData& participant_data,
        DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info,
        MessageIdentity&& message_identity,
        HandshakeMessageToken&& message_in,
        bool& notify_part_authorized)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    HandshakeMessageToken* handshake_message = nullptr;
    SecurityException exception;

    ValidationResult_t ret = VALIDATION_FAILED;

    assert(remote_participant_info->identity_handle_ != nullptr);

    EPROSIMA_LOG_INFO(SECURITY, "Processing handshake from participant " << participant_data.m_guid);

    // Participant data the remote participant sends in its request or reply, authenticated once the handshake finishes
    std::vector<uint8_t> received_participant_data;
    const std::vector<uint8_t>* pdata = DataHolderHelper::find_binary_property_value(message_in, "c.pdata");
    if (pdata != nullptr)
    {
        received_participant_data = *pdata;
    }

    // Challenge of the remote participant, which tells a handshake request from others
    std::vector<uint8_t> received_challenge;
    const std::vector<uint8_t>* challenge = DataHolderHelper::find_binary_property_value(message_in, "challenge1");
    if (challenge != nullptr)
    {
        received_challenge = *challenge;
    }

    const AuthenticationStatus pre_auth_status = remote_participant_info->auth_status_;

    if (remote_participant_info->auth_status_ == AUTHENTICATION_REQUEST_NOT_SEND)
    {
        ret = authentication_plugin_->begin_handshake_request(&remote_participant_info->handshake_handle_,
                        &handshake_message,
                        *local_identity_handle_,
                        *remote_participant_info->identity_handle_,
                        participant_->pdp()->get_participant_proxy_data_serialized(BIGEND),
                        exception);
    }
    else if (remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_REQUEST)
    {
        assert(!remote_participant_info->handshake_handle_);
        ret = authentication_plugin_->begin_handshake_reply(&remote_participant_info->handshake_handle_,
                        &handshake_message,
                        std::move(message_in),
                        *remote_participant_info->identity_handle_,
                        *local_identity_handle_,
                        participant_->pdp()->get_participant_proxy_data_serialized(BIGEND),
                        exception);
    }
    else if (remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_REPLY ||
            remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_FINAL)
    {
        assert(remote_participant_info->handshake_handle_);
        ret = authentication_plugin_->process_handshake(&handshake_message,
                        std::move(message_in),
                        *remote_participant_info->handshake_handle_,
                        exception);
    }
    else if (remote_participant_info->auth_status_ == AUTHENTICATION_OK)
    {
        return true;
    }

    if (ret == VALIDATION_FAILED)
    {
        if (pre_auth_status == AUTHENTICATION_WAITING_REPLY || pre_auth_status == AUTHENTICATION_WAITING_FINAL)
        {
            // Another participant may be announcing the same GUID, so keep waiting for a valid message until the
            // handshake is given up. Using info level to avoid clogging the logs, since this could be triggered by an
            // attacker.
            EPROSIMA_LOG_INFO(SECURITY, "Discarded invalid handshake message from participant "
                    << participant_data.m_guid << ": " << exception.what());
            return false;
        }

        remote_participant_info->auth_status_ = AUTHENTICATION_FAILED;
        on_validation_failed(participant_data, exception);
        return false;
    }

    assert(remote_participant_info->handshake_handle_ != nullptr);

    // Remove previous change
    remote_participant_info->event_->cancel_timer();
    if (remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
    {
        participant_stateless_message_writer_history_->remove_change(remote_participant_info->change_sequence_number_);
        remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();
    }
    int64_t expected_sequence_number = 0;

    if ((ret == VALIDATION_OK || ret == VALIDATION_OK_WITH_FINAL_MESSAGE) &&
            pre_auth_status != AUTHENTICATION_REQUEST_NOT_SEND)
    {
        // The participant data in the request is authenticated by the final message, and the one in the reply by
        // the reply itself. A plugin that authenticates without any message from the remote participant has no
        // participant data to authenticate, so the announced one is kept for it.
        if (!apply_authenticated_participant_data(participant_data, remote_participant_info,
                pre_auth_status == AUTHENTICATION_WAITING_FINAL ?
                remote_participant_info->request_participant_data_ : received_participant_data))
        {
            // The authentication is restarted with the next announcement
            remote_participant_info->auth_status_ = AUTHENTICATION_FAILED;
            exception = SecurityException("Participant data not authenticated");
            on_validation_failed(participant_data, exception);
            return false;
        }
    }
    else if (ret == VALIDATION_PENDING_HANDSHAKE_MESSAGE)
    {
        target_next_unauthenticated_announcement(remote_participant_info);
    }

    bool handshake_message_send = true;

    if (ret == VALIDATION_PENDING_HANDSHAKE_MESSAGE ||
            ret == VALIDATION_OK_WITH_FINAL_MESSAGE)
    {
        handshake_message_send = false;

        assert(handshake_message);

        // Send hanshake message

        // Create message
        ParticipantGenericMessage message = generate_authentication_message(std::move(message_identity),
                        participant_data.m_guid, *handshake_message);

        CacheChange_t* change = participant_stateless_message_writer_->new_change([&message]() -> uint32_t
                        {
                            uint32_t cdr_size =
                            static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(message));
                            cdr_size += (4 - (cdr_size % 4)) & (4 - 1); // Align to 4 bytes
                            cdr_size += 4; // Encapsulation
                            return cdr_size;
                        }
                        , ALIVE, InstanceHandle_t(message.destination_participant_key()));

        if (change != nullptr)
        {
            // Serialize message
            CDRMessage_t aux_msg(0);
            aux_msg.wraps = true;
            aux_msg.buffer = change->serializedPayload.data;
            aux_msg.length = change->serializedPayload.length;
            aux_msg.max_size = change->serializedPayload.max_size;

            // Serialize encapsulation
            CDRMessage::addOctet(&aux_msg, 0);
            aux_msg.msg_endian = DEFAULT_ENDIAN;
            change->serializedPayload.encapsulation = PL_DEFAULT_ENCAPSULATION;
            CDRMessage::addOctet(&aux_msg, DEFAULT_ENCAPSULATION);
            CDRMessage::addUInt16(&aux_msg, 0);

            if (CDRMessage::addParticipantGenericMessage(&aux_msg, message))
            {
                change->serializedPayload.length = aux_msg.length;

                // Send
                EPROSIMA_LOG_INFO(SECURITY, "Authentication handshake sent to participant "
                        << participant_data.m_guid);
                if (participant_stateless_message_writer_history_->add_change(change))
                {
                    handshake_message_send = true;
                    expected_sequence_number = message.message_identity().sequence_number();
                    remote_participant_info->change_sequence_number_ = change->sequenceNumber;
                    remote_participant_info->handshake_requests_sent_++;
                }
                else
                {
                    // Return the handshake handle
                    authentication_plugin_->return_handshake_handle(remote_participant_info->handshake_handle_,
                            exception);
                    remote_participant_info->handshake_handle_ = nullptr;
                    EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot add the CacheChange_t");
                }
            }
            else
            {
                //TODO (Ricardo) Return change.
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot serialize ParticipantGenericMessage");
            }
        }
        else
        {
            // Return the handshake handle
            authentication_plugin_->return_handshake_handle(remote_participant_info->handshake_handle_, exception);
            remote_participant_info->handshake_handle_ = nullptr;
            EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot retrieve a CacheChange_t");
        }
    }

    bool returnedValue = false;

    if (handshake_message_send)
    {
        switch (ret)
        {
            case VALIDATION_OK:
            case VALIDATION_OK_WITH_FINAL_MESSAGE:
            case VALIDATION_PENDING_HANDSHAKE_MESSAGE:
            {
                remote_participant_info->auth_status_ = AUTHENTICATION_OK;
                if (ret == VALIDATION_PENDING_HANDSHAKE_MESSAGE)
                {
                    if (pre_auth_status == AUTHENTICATION_REQUEST_NOT_SEND)
                    {
                        remote_participant_info->auth_status_ = AUTHENTICATION_WAITING_REPLY;
                    }
                    else if (pre_auth_status == AUTHENTICATION_WAITING_REQUEST)
                    {
                        remote_participant_info->auth_status_ = AUTHENTICATION_WAITING_FINAL;
                        remote_participant_info->request_participant_data_ = std::move(received_participant_data);
                        remote_participant_info->request_challenge_ = std::move(received_challenge);
                    }
                }

                // if authentication was finished, starts encryption.
                if (remote_participant_info->auth_status_ == AUTHENTICATION_OK)
                {
                    std::shared_ptr<SecretHandle> shared_secret_handle = authentication_plugin_->get_shared_secret(
                        *remote_participant_info->handshake_handle_, exception);
                    if (!participant_authorized(participant_data, remote_participant_info,
                            shared_secret_handle))
                    {
                        authentication_plugin_->return_sharedsecret_handle(shared_secret_handle, exception);
                    }
                    else
                    {
                        notify_part_authorized = true;
                    }

                }

                if (ret == VALIDATION_PENDING_HANDSHAKE_MESSAGE)
                {
                    remote_participant_info->expected_sequence_number_ = expected_sequence_number;
                    // Avoid DoS attack by exponentially increasing event interval
                    auto time_ms = remote_participant_info->event_->getIntervalMilliSec();
                    remote_participant_info->event_->update_interval_millisec(
                        time_ms * auth_handshake_props_.handshake_resend_period_gain_);
                    remote_participant_info->event_->restart_timer();
                }

                returnedValue = true;
            }
            break;
            case VALIDATION_PENDING_RETRY:
            // TODO(Ricardo) Send event.
            default:
                break;
        }
    }

    return returnedValue;
}

bool SecurityManager::create_entities()
{
    if (create_participant_stateless_message_entities())
    {
        if (crypto_plugin_ == nullptr || create_participant_volatile_message_secure_entities())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Initialized security manager for participant " << participant_->getGuid());
            return true;
        }

        delete_participant_stateless_message_entities();
    }

    cancel_init();
    return false;
}

void SecurityManager::delete_entities()
{
    delete_participant_volatile_message_secure_entities();
    delete_participant_stateless_message_entities();
}

bool SecurityManager::create_participant_stateless_message_entities()
{
    create_participant_stateless_message_pool();
    if (create_participant_stateless_message_writer())
    {
        if (create_participant_stateless_message_reader())
        {
            return true;
        }
        delete_participant_stateless_message_writer();
    }

    delete_participant_stateless_message_pool();
    return false;
}

void SecurityManager::delete_participant_stateless_message_entities()
{
    delete_participant_stateless_message_reader();
    delete_participant_stateless_message_writer();
    delete_participant_stateless_message_pool();
}

void SecurityManager::create_participant_stateless_message_pool()
{
    participant_stateless_message_writer_hattr_ =
    { PREALLOCATED_WITH_REALLOC_MEMORY_MODE, static_cast<uint32_t>(PARTICIPANT_STATELESS_MESSAGE_PAYLOAD_DEFAULT_SIZE),
      20, 100};
    participant_stateless_message_reader_hattr_ =
    { PREALLOCATED_WITH_REALLOC_MEMORY_MODE, static_cast<uint32_t>(PARTICIPANT_STATELESS_MESSAGE_PAYLOAD_DEFAULT_SIZE),
      10, 5000};

    BasicPoolConfig cfg{ PREALLOCATED_WITH_REALLOC_MEMORY_MODE, PARTICIPANT_STATELESS_MESSAGE_PAYLOAD_DEFAULT_SIZE};
    participant_stateless_message_pool_ = TopicPayloadPoolRegistry::get("DCPSParticipantStatelessMessage", cfg);

    PoolConfig writer_cfg = PoolConfig::from_history_attributes(participant_stateless_message_writer_hattr_);
    participant_stateless_message_pool_->reserve_history(writer_cfg, false);

    PoolConfig reader_cfg = PoolConfig::from_history_attributes(participant_stateless_message_reader_hattr_);
    participant_stateless_message_pool_->reserve_history(reader_cfg, true);
}

void SecurityManager::delete_participant_stateless_message_pool()
{
    if (participant_stateless_message_pool_)
    {
        PoolConfig writer_cfg = PoolConfig::from_history_attributes(participant_stateless_message_writer_hattr_);
        participant_stateless_message_pool_->release_history(writer_cfg, false);

        PoolConfig reader_cfg = PoolConfig::from_history_attributes(participant_stateless_message_reader_hattr_);
        participant_stateless_message_pool_->release_history(reader_cfg, true);

        participant_stateless_message_pool_.reset();
    }
}

bool SecurityManager::create_participant_stateless_message_writer()
{
    participant_stateless_message_writer_history_ = new WriterHistory(participant_stateless_message_writer_hattr_);

    RTPSParticipantAttributes pattr = participant_->copy_attributes();

    WriterAttributes watt;
    watt.endpoint.external_unicast_locators = pattr.builtin.metatraffic_external_unicast_locators;
    watt.endpoint.ignore_non_matching_locators = pattr.ignore_non_matching_locators;
    watt.endpoint.endpointKind = WRITER;
    watt.endpoint.reliabilityKind = BEST_EFFORT;
    watt.endpoint.topicKind = NO_KEY;
    watt.matched_readers_allocation = pattr.allocation.participants;

    RTPSWriter* wout = nullptr;
    if (participant_->createWriter(&wout, watt, participant_stateless_message_pool_,
            participant_stateless_message_writer_history_, nullptr,
            participant_stateless_message_writer_entity_id, true))
    {
        participant_->set_endpoint_rtps_protection_supports(wout, false);
        participant_stateless_message_writer_ = dynamic_cast<StatelessWriter*>(wout);
        participant_stateless_message_writer_->set_separate_sending(true);
        auth_source_guid = participant_stateless_message_writer_->getGuid();
        {
            // Each handshake message is only sent to the participant it is addressed to
            std::lock_guard<RecursiveTimedMutex> guard(wout->getMutex());
            wout->reader_data_filter(this);
        }

        return true;
    }

    EPROSIMA_LOG_ERROR(SECURITY, "Participant Stateless Message Writer creation failed");
    delete(participant_stateless_message_writer_history_);
    participant_stateless_message_writer_history_ = nullptr;

    return false;
}

void SecurityManager::delete_participant_stateless_message_writer()
{
    if (participant_stateless_message_writer_ != nullptr)
    {
        participant_->deleteUserEndpoint(participant_stateless_message_writer_->getGuid());
        participant_stateless_message_writer_ = nullptr;
    }

    if (participant_stateless_message_writer_history_ != nullptr)
    {
        delete participant_stateless_message_writer_history_;
        participant_stateless_message_writer_history_ = nullptr;
    }
}

bool SecurityManager::create_participant_stateless_message_reader()
{
    participant_stateless_message_reader_history_ = new ReaderHistory(participant_stateless_message_reader_hattr_);

    RTPSParticipantAttributes pattr = participant_->copy_attributes();

    ReaderAttributes ratt;
    ratt.endpoint.topicKind = NO_KEY;
    ratt.endpoint.reliabilityKind = BEST_EFFORT;
    if (!pattr.builtin.avoid_builtin_multicast)
    {
        ratt.endpoint.multicastLocatorList = pattr.builtin.metatrafficMulticastLocatorList;
    }
    ratt.endpoint.unicastLocatorList = pattr.builtin.metatrafficUnicastLocatorList;
    ratt.endpoint.external_unicast_locators = pattr.builtin.metatraffic_external_unicast_locators;
    ratt.endpoint.ignore_non_matching_locators = pattr.ignore_non_matching_locators;
    ratt.matched_writers_allocation = pattr.allocation.participants;

    RTPSReader* rout = nullptr;
    if (participant_->createReader(&rout, ratt, participant_stateless_message_pool_,
            participant_stateless_message_reader_history_, &participant_stateless_message_listener_,
            participant_stateless_message_reader_entity_id, true, true))
    {
        participant_->set_endpoint_rtps_protection_supports(rout, false);
        participant_stateless_message_reader_ = dynamic_cast<StatelessReader*>(rout);

        return true;
    }

    EPROSIMA_LOG_ERROR(SECURITY, "Participant Stateless Message Reader creation failed");
    delete(participant_stateless_message_reader_history_);
    participant_stateless_message_reader_history_ = nullptr;
    return false;
}

void SecurityManager::delete_participant_stateless_message_reader()
{
    if (participant_stateless_message_reader_ != nullptr)
    {
        participant_->deleteUserEndpoint(participant_stateless_message_reader_->getGuid());
        participant_stateless_message_reader_ = nullptr;
    }

    if (participant_stateless_message_reader_history_ != nullptr)
    {
        delete participant_stateless_message_reader_history_;
        participant_stateless_message_reader_history_ = nullptr;
    }
}

bool SecurityManager::create_participant_volatile_message_secure_entities()
{
    create_participant_volatile_message_secure_pool();

    if (create_participant_volatile_message_secure_writer())
    {
        if (create_participant_volatile_message_secure_reader())
        {
            return true;
        }

        delete_participant_volatile_message_secure_writer();
    }

    delete_participant_volatile_message_secure_pool();
    return false;
}

void SecurityManager::delete_participant_volatile_message_secure_entities()
{
    delete_participant_volatile_message_secure_reader();
    delete_participant_volatile_message_secure_writer();
    delete_participant_volatile_message_secure_pool();
}

void SecurityManager::create_participant_volatile_message_secure_pool()
{
    participant_volatile_message_secure_hattr_ =
    { PREALLOCATED_WITH_REALLOC_MEMORY_MODE, static_cast<uint32_t>(PARTICIPANT_VOLATILE_MESSAGE_PAYLOAD_DEFAULT_SIZE),
      10, 0 };

    PoolConfig pool_cfg = PoolConfig::from_history_attributes(participant_volatile_message_secure_hattr_);
    participant_volatile_message_secure_pool_ =
            TopicPayloadPoolRegistry::get("DCPSParticipantVolatileMessageSecure", pool_cfg);
    participant_volatile_message_secure_pool_->reserve_history(pool_cfg, false);
    participant_volatile_message_secure_pool_->reserve_history(pool_cfg, true);
}

void SecurityManager::delete_participant_volatile_message_secure_pool()
{
    if (participant_volatile_message_secure_pool_)
    {
        PoolConfig pool_cfg = PoolConfig::from_history_attributes(participant_volatile_message_secure_hattr_);
        participant_volatile_message_secure_pool_->release_history(pool_cfg, true);
        participant_volatile_message_secure_pool_->release_history(pool_cfg, false);
        participant_volatile_message_secure_pool_.reset();
    }
}

bool SecurityManager::create_participant_volatile_message_secure_writer()
{
    participant_volatile_message_secure_writer_history_ =
            new WriterHistory(participant_volatile_message_secure_hattr_);

    RTPSParticipantAttributes pattr = participant_->copy_attributes();

    WriterAttributes watt;
    watt.endpoint.endpointKind = WRITER;
    watt.endpoint.reliabilityKind = RELIABLE;
    watt.endpoint.topicKind = NO_KEY;
    watt.endpoint.durabilityKind = VOLATILE;
    watt.endpoint.unicastLocatorList = pattr.builtin.metatrafficUnicastLocatorList;
    watt.endpoint.external_unicast_locators = pattr.builtin.metatraffic_external_unicast_locators;
    watt.endpoint.ignore_non_matching_locators = pattr.ignore_non_matching_locators;
    watt.endpoint.security_attributes().is_submessage_protected = true;
    watt.endpoint.security_attributes().plugin_endpoint_attributes =
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED;
    watt.matched_readers_allocation = pattr.allocation.participants;

    RTPSWriter* wout = nullptr;
    if (participant_->createWriter(&wout, watt, participant_volatile_message_secure_pool_,
            participant_volatile_message_secure_writer_history_,
            this, participant_volatile_message_secure_writer_entity_id, true))
    {
        participant_->set_endpoint_rtps_protection_supports(wout, false);
        participant_volatile_message_secure_writer_ = dynamic_cast<StatefulWriter*>(wout);
        participant_volatile_message_secure_writer_->set_separate_sending(true);
        {
            std::lock_guard<RecursiveTimedMutex> guard(wout->getMutex());
            wout->reader_data_filter(this);
        }
        return true;
    }

    EPROSIMA_LOG_ERROR(SECURITY, "Participant Volatile Message Writer creation failed");
    delete(participant_volatile_message_secure_writer_history_);
    participant_volatile_message_secure_writer_history_ = nullptr;

    return false;
}

void SecurityManager::delete_participant_volatile_message_secure_writer()
{
    if (participant_volatile_message_secure_writer_ != nullptr)
    {
        participant_->deleteUserEndpoint(participant_volatile_message_secure_writer_->getGuid());
        participant_volatile_message_secure_writer_ = nullptr;
    }

    if (participant_volatile_message_secure_writer_history_ != nullptr)
    {
        delete participant_volatile_message_secure_writer_history_;
        participant_volatile_message_secure_writer_history_ = nullptr;
    }
}

bool SecurityManager::create_participant_volatile_message_secure_reader()
{
    participant_volatile_message_secure_reader_history_ =
            new ReaderHistory(participant_volatile_message_secure_hattr_);

    RTPSParticipantAttributes pattr = participant_->copy_attributes();

    ReaderAttributes ratt;
    ratt.endpoint.topicKind = NO_KEY;
    ratt.endpoint.reliabilityKind = RELIABLE;
    ratt.endpoint.durabilityKind = VOLATILE;
    ratt.endpoint.unicastLocatorList = pattr.builtin.metatrafficUnicastLocatorList;
    ratt.endpoint.external_unicast_locators = pattr.builtin.metatraffic_external_unicast_locators;
    ratt.endpoint.ignore_non_matching_locators = pattr.ignore_non_matching_locators;
    ratt.endpoint.security_attributes().is_submessage_protected = true;
    ratt.endpoint.security_attributes().plugin_endpoint_attributes =
            PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED;
    ratt.matched_writers_allocation = pattr.allocation.participants;

    RTPSReader* rout = nullptr;
    if (participant_->createReader(&rout, ratt, participant_volatile_message_secure_pool_,
            participant_volatile_message_secure_reader_history_, &participant_volatile_message_secure_listener_,
            participant_volatile_message_secure_reader_entity_id, true, true))
    {
        participant_->set_endpoint_rtps_protection_supports(rout, false);
        participant_volatile_message_secure_reader_ = dynamic_cast<StatefulReader*>(rout);

        return true;
    }

    EPROSIMA_LOG_ERROR(SECURITY, "Participant Volatile Message Reader creation failed");
    delete(participant_volatile_message_secure_reader_history_);
    participant_volatile_message_secure_reader_history_ = nullptr;
    return false;
}

void SecurityManager::delete_participant_volatile_message_secure_reader()
{
    if (participant_volatile_message_secure_reader_ != nullptr)
    {
        participant_->deleteUserEndpoint(participant_volatile_message_secure_reader_->getGuid());
        participant_volatile_message_secure_reader_ = nullptr;
    }

    if (participant_volatile_message_secure_reader_history_ != nullptr)
    {
        delete participant_volatile_message_secure_reader_history_;
        participant_volatile_message_secure_reader_history_ = nullptr;
    }
}

ParticipantGenericMessage SecurityManager::generate_authentication_message(
        const MessageIdentity& related_message_identity,
        const GUID_t& destination_participant_key,
        HandshakeMessageToken& handshake_message) const
{
    ParticipantGenericMessage message;

    message.message_identity().source_guid(auth_source_guid);
    message.message_identity().sequence_number(auth_last_sequence_number_.fetch_add(1));
    message.related_message_identity(related_message_identity);
    message.destination_participant_key(destination_participant_key);
    message.message_class_id(AUTHENTICATION_PARTICIPANT_STATELESS_MESSAGE);
    message.message_data().push_back(handshake_message);

    return message;
}

ParticipantGenericMessage SecurityManager::generate_participant_crypto_token_message(
        const GUID_t& destination_participant_key,
        ParticipantCryptoTokenSeq& crypto_tokens) const
{
    ParticipantGenericMessage message;

    message.message_identity().source_guid(auth_source_guid);
    message.message_identity().sequence_number(crypto_last_sequence_number_.fetch_add(1));
    message.destination_participant_key(destination_participant_key);
    message.message_class_id(GMCLASSID_SECURITY_PARTICIPANT_CRYPTO_TOKENS);
    message.message_data().assign(crypto_tokens.begin(), crypto_tokens.end());

    return message;
}

ParticipantGenericMessage SecurityManager::generate_writer_crypto_token_message(
        const GUID_t& destination_participant_key,
        const GUID_t& destination_endpoint_key,
        const GUID_t& source_endpoint_key,
        ParticipantCryptoTokenSeq& crypto_tokens) const
{
    ParticipantGenericMessage message;

    message.message_identity().source_guid(auth_source_guid);
    message.message_identity().sequence_number(crypto_last_sequence_number_.fetch_add(1));
    message.destination_participant_key(destination_participant_key);
    message.destination_endpoint_key(destination_endpoint_key);
    message.source_endpoint_key(source_endpoint_key);
    message.message_class_id(GMCLASSID_SECURITY_WRITER_CRYPTO_TOKENS);
    message.message_data().assign(crypto_tokens.begin(), crypto_tokens.end());

    return message;
}

ParticipantGenericMessage SecurityManager::generate_reader_crypto_token_message(
        const GUID_t& destination_participant_key,
        const GUID_t& destination_endpoint_key,
        const GUID_t& source_endpoint_key,
        ParticipantCryptoTokenSeq& crypto_tokens) const
{
    ParticipantGenericMessage message;

    message.message_identity().source_guid(auth_source_guid);
    message.message_identity().sequence_number(crypto_last_sequence_number_.fetch_add(1));
    message.destination_participant_key(destination_participant_key);
    message.destination_endpoint_key(destination_endpoint_key);
    message.source_endpoint_key(source_endpoint_key);
    message.message_class_id(GMCLASSID_SECURITY_READER_CRYPTO_TOKENS);
    message.message_data().assign(crypto_tokens.begin(), crypto_tokens.end());

    return message;
}

void SecurityManager::process_participant_stateless_message(
        const CacheChange_t* const change)
{
    assert(change);

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return;
    }

    // Deserialize message
    ParticipantGenericMessage message;
    CDRMessage_t aux_msg(0);
    aux_msg.wraps = true;
    aux_msg.buffer = change->serializedPayload.data;
    aux_msg.length = change->serializedPayload.length;
    aux_msg.max_size = change->serializedPayload.max_size;

    // Read encapsulation
    aux_msg.pos += 1;
    octet encapsulation = 0;
    CDRMessage::readOctet(&aux_msg, &encapsulation);
    if (encapsulation == CDR_BE)
    {
        aux_msg.msg_endian = BIGEND;
    }
    else if (encapsulation == CDR_LE)
    {
        aux_msg.msg_endian = LITTLEEND;
    }
    else
    {
        return;
    }

    aux_msg.pos += 2;

    if (false == CDRMessage::readParticipantGenericMessage(&aux_msg, message))
    {
        EPROSIMA_LOG_INFO(SECURITY, "Cannot deserialize ParticipantGenericMessage");
        return;
    }

    if (message.message_class_id().compare(AUTHENTICATION_PARTICIPANT_STATELESS_MESSAGE) == 0)
    {
        if (message.message_identity().source_guid() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY,
                    "Bad ParticipantGenericMessage. message_identity.source_guid is GUID_t::unknown()");
            return;
        }
        if (message.destination_participant_key() != participant_->getGuid())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Destination of ParticipantGenericMessage is not me");
            return;
        }
        if (message.destination_endpoint_key() != GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY,
                    "Bad ParticipantGenericMessage. destination_endpoint_key is not GUID_t::unknown()");
            return;
        }
        if (message.source_endpoint_key() != GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. source_endpoint_key is not GUID_t::unknown()");
            return;
        }

        const GUID_t remote_participant_key(message.message_identity().source_guid().guidPrefix,
                c_EntityId_RTPSParticipant);
        DiscoveredParticipantInfo::AuthUniquePtr remote_participant_info;
        const ParticipantProxyData* participant_data = nullptr;

        {
            shared_lock<shared_mutex> _(mutex_);

            auto dp_it = discovered_participants_.find(remote_participant_key);
            if (dp_it != discovered_participants_.end())
            {
                remote_participant_info = dp_it->second->get_auth();
                participant_data = &(dp_it->second->participant_data());
            }
        }

        if (remote_participant_info && participant_data)
        {
            if (remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_REQUEST)
            {
                assert(!remote_participant_info->handshake_handle_);

                // Preconditions
                if (message.related_message_identity().source_guid() != GUID_t::unknown())
                {
                    EPROSIMA_LOG_INFO(SECURITY,
                            "Bad ParticipantGenericMessage. related_message_identity.source_guid is not GUID_t::unknown()");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
                if (message.message_data().size() != 1)
                {
                    EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. message_data size is not 1");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
            }
            else if (remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_REPLY ||
                    remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_FINAL)
            {
                assert(remote_participant_info->handshake_handle_);

                if (message.related_message_identity().source_guid() == GUID_t::unknown() &&
                        remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_FINAL)
                {
                    // Only the request being replied means the reply was missed. Other requests may come from another
                    // participant announcing the same GUID. Using info level to avoid clogging the logs, since this
                    // could be triggered by an attacker.
                    const std::vector<uint8_t>* request_challenge = message.message_data().size() == 1 ?
                            DataHolderHelper::find_binary_property_value(message.message_data().at(0),
                                    "challenge1") : nullptr;
                    if (request_challenge == nullptr || remote_participant_info->request_challenge_.empty() ||
                            *request_challenge != remote_participant_info->request_challenge_)
                    {
                        EPROSIMA_LOG_INFO(SECURITY, "Discarded handshake request from participant "
                                << remote_participant_key << ", which is not the one being replied");
                        restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                        return;
                    }

                    // Maybe the reply was missed. Resent, without counting it as a resend of the handshake, as
                    // requests are not authenticated.
                    if (remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
                    {
                        target_next_unauthenticated_announcement(remote_participant_info);

                        // Remove previous change and send a new one.
                        CacheChange_t* p_change =
                                participant_stateless_message_writer_history_->remove_change_and_reuse(
                            remote_participant_info->change_sequence_number_);
                        remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();

                        if (p_change != nullptr)
                        {
                            if (participant_stateless_message_writer_history_->add_change(p_change))
                            {
                                remote_participant_info->change_sequence_number_ = p_change->sequenceNumber;
                            }
                            //TODO (Ricardo) What to do if not added?
                        }

                        restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                        return;
                    }
                }

                // Preconditions
                if (message.related_message_identity().source_guid()
                        != participant_stateless_message_writer_->getGuid())
                {
                    EPROSIMA_LOG_INFO(SECURITY,
                            "Bad ParticipantGenericMessage. related_message_identity.source_guid is not mine");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
                if (message.related_message_identity().sequence_number()
                        != remote_participant_info->expected_sequence_number_)
                {
                    EPROSIMA_LOG_INFO(SECURITY,
                            "Bad ParticipantGenericMessage. related_message_identity.sequence_number is not expected");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
                if (message.message_data().size() != 1)
                {
                    EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. message_data size is not 1");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
            }
            else if (remote_participant_info->auth_status_ == AUTHENTICATION_OK)
            {
                // Preconditions
                if (message.related_message_identity().source_guid()
                        != participant_stateless_message_writer_->getGuid())
                {
                    EPROSIMA_LOG_INFO(SECURITY,
                            "Bad ParticipantGenericMessage. related_message_identity.source_guid is not mine");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
                if (message.related_message_identity().sequence_number()
                        != remote_participant_info->expected_sequence_number_)
                {
                    EPROSIMA_LOG_INFO(SECURITY,
                            "Bad ParticipantGenericMessage. related_message_identity.sequence_number is not expected");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
                if (message.message_data().size() != 1)
                {
                    EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. message_data size is not 1");
                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }

                // Maybe final message was missed. Resent.
                if (remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
                {
                    // Remove previous change and send a new one.
                    CacheChange_t* p_change = participant_stateless_message_writer_history_->remove_change_and_reuse(
                        remote_participant_info->change_sequence_number_);
                    remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();

                    if (p_change != nullptr)
                    {
                        if (participant_stateless_message_writer_history_->add_change(p_change))
                        {
                            remote_participant_info->change_sequence_number_ = p_change->sequenceNumber;
                            remote_participant_info->handshake_requests_sent_++;
                        }
                        //TODO (Ricardo) What to do if not added?
                    }

                    restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                    return;
                }
            }
            else
            {
                restore_discovered_participant_info(remote_participant_key, remote_participant_info);
                return;
            }

            bool notify_part_authorized = false;
            on_process_handshake(*participant_data, remote_participant_info,
                    std::move(message.message_identity()),
                    std::move(message.message_data().at(0)), notify_part_authorized);

            restore_discovered_participant_info(remote_participant_key, remote_participant_info);

            if (notify_part_authorized)
            {
                notify_participant_authorized(*participant_data);
            }
        }
        else
        {
            EPROSIMA_LOG_INFO(SECURITY, "Received Authentication message but not found related remote_participant_key");
        }
    }
    else
    {
        EPROSIMA_LOG_INFO(SECURITY, "Discarted ParticipantGenericMessage with class id " << message.message_class_id());
    }
}

void SecurityManager::process_participant_volatile_message_secure(
        const CacheChange_t* const change)
{
    assert(change);

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return;
    }

    if (local_revoked_)
    {
        return;
    }

    // Deserialize message
    ParticipantGenericMessage message;
    CDRMessage_t aux_msg(0);
    aux_msg.wraps = true;
    aux_msg.buffer = change->serializedPayload.data;
    aux_msg.length = change->serializedPayload.length;
    aux_msg.max_size = change->serializedPayload.max_size;

    // Read encapsulation
    aux_msg.pos += 1;
    octet encapsulation = 0;
    CDRMessage::readOctet(&aux_msg, &encapsulation);
    if (encapsulation == CDR_BE)
    {
        aux_msg.msg_endian = BIGEND;
    }
    else if (encapsulation == CDR_LE)
    {
        aux_msg.msg_endian = LITTLEEND;
    }
    else
    {
        return;
    }

    aux_msg.pos += 2;

    if (false == CDRMessage::readParticipantGenericMessage(&aux_msg, message))
    {
        EPROSIMA_LOG_INFO(SECURITY, "Cannot deserialize ParticipantGenericMessage");
        return;
    }

    if (message.message_identity().source_guid().guidPrefix != change->writerGUID.guidPrefix)
    {
        EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. message_identity.source_guid is not the sender");
        return;
    }

    if (message.message_class_id().compare(GMCLASSID_SECURITY_PARTICIPANT_CRYPTO_TOKENS) == 0)
    {
        if (message.message_identity().source_guid() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY,
                    "Bad ParticipantGenericMessage. message_identity.source_guid is GUID_t::unknown()");
            return;
        }
        if (message.destination_participant_key() != participant_->getGuid())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Destination of ParticipantGenericMessage is not me");
            return;
        }
        if (message.destination_endpoint_key() != GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY,
                    "Bad ParticipantGenericMessage. destination_endpoint_key is not GUID_t::unknown()");
            return;
        }
        if (message.source_endpoint_key() != GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. source_endpoint_key is not GUID_t::unknown()");
            return;
        }

        const GUID_t remote_participant_key(message.message_identity().source_guid().guidPrefix,
                c_EntityId_RTPSParticipant);
        std::shared_ptr<ParticipantCryptoHandle> remote_participant_crypto;
        DiscoveredParticipantInfo::AuthUniquePtr remote_participant_info;

        // Search remote participant crypto handle.
        {
            shared_lock<shared_mutex> lock(mutex_);

            auto dp_it = discovered_participants_.find(remote_participant_key);

            if (dp_it != discovered_participants_.end())
            {
                if (dp_it->second->get_participant_crypto() == nullptr)
                {
                    return;
                }

                remote_participant_crypto = dp_it->second->get_participant_crypto();
                remote_participant_info = dp_it->second->get_auth();
            }
            else
            {
                EPROSIMA_LOG_INFO(SECURITY,
                        "Received Participant Cryptography message but not found related remote_participant_key");
            }
        }

        if (remote_participant_crypto != nullptr)
        {
            SecurityException exception;

            if (!crypto_plugin_->cryptokeyexchange()->set_remote_participant_crypto_tokens(
                        *local_participant_crypto_handle_,
                        *remote_participant_crypto,
                        message.message_data(),
                        exception))
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot set remote participant crypto tokens ("
                        << remote_participant_key << ") - (" << exception.what() << ")");
            }
            else
            {
                // Release the change from the participant_stateless_message_writer_pool_
                // As both participants have already authorized each other

                if (remote_participant_info &&
                        remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
                {
                    participant_stateless_message_writer_history_->remove_change(
                        remote_participant_info->change_sequence_number_);
                    remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();
                }
            }
        }

        if (remote_participant_info)
        {
            restore_discovered_participant_info(remote_participant_key, remote_participant_info);
        }
    }
    else if (message.message_class_id().compare(GMCLASSID_SECURITY_READER_CRYPTO_TOKENS) == 0)
    {
        if (message.message_identity().source_guid() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY,
                    "Bad ParticipantGenericMessage. message_identity.source_guid is GUID_t::unknown()");
            return;
        }
        if (message.destination_participant_key() != participant_->getGuid())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Destination of ParticipantGenericMessage is not me");
            return;
        }
        if (message.destination_endpoint_key() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. destination_endpoint_key is GUID_t::unknown()");
            return;
        }
        if (message.source_endpoint_key() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. source_endpoint_key is GUID_t::unknown()");
            return;
        }
        if (message.source_endpoint_key().guidPrefix != change->writerGUID.guidPrefix)
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. source_endpoint_key is not from the sender");
            return;
        }

        // Search remote writer handle.
        GUID_t writer_guid;
        ReaderProxyData* reader_data = nullptr;

        {
            std::lock_guard<shared_mutex> _(mutex_);

            auto wr_it = writer_handles_.find(message.destination_endpoint_key());

            if (wr_it != writer_handles_.end())
            {
                auto rd_it = wr_it->second.associated_readers.find(message.source_endpoint_key());

                if (rd_it != wr_it->second.associated_readers.end())
                {
                    SecurityException exception;

                    if (crypto_plugin_->cryptokeyexchange()->set_remote_datareader_crypto_tokens(
                                *wr_it->second.writer_handle,
                                *std::get<1>(rd_it->second),
                                message.message_data(),
                                exception))
                    {
                        writer_guid = wr_it->first;
                        reader_data = &(std::get<0>(rd_it->second));
                    }
                    else
                    {
                        EPROSIMA_LOG_ERROR(SECURITY, "Cannot set remote reader crypto tokens ("
                                << message.source_endpoint_key() << ") - (" << exception.what() << ")");
                    }
                }
                else if (discovered_participants_.end() == discovered_participants_.find(
                            GUID_t(change->writerGUID.guidPrefix, c_EntityId_RTPSParticipant)))
                {
                    EPROSIMA_LOG_INFO(SECURITY, "Discarding reader crypto tokens from participant no longer discovered "
                            << change->writerGUID.guidPrefix);
                }
                else if (has_room_for_pending_message(remote_reader_pending_messages_,
                        message.source_endpoint_key(), max_remote_readers_))
                {
                    // Replace the tokens already waiting, as they may carry an older revision of the keys
                    remote_reader_pending_messages_[std::make_pair(message.source_endpoint_key(),
                            message.destination_endpoint_key())] = std::move(message.message_data());
                }
                else if (pending_messages_limit_warned_.insert(message.source_endpoint_key().guidPrefix).second)
                {
                    EPROSIMA_LOG_WARNING(SECURITY, "Discarding reader crypto tokens from participant "
                            << message.source_endpoint_key().guidPrefix
                            << ". Too many remote readers pending discovery");
                }
            }
            else
            {
                EPROSIMA_LOG_INFO(SECURITY, "Received Reader Cryptography message but not found local writer "
                        << message.destination_endpoint_key());
            }
        }

        // If writer was found and setting of crypto tokens works, then tell core to match writer and reader.
        if (writer_guid != GUID_t::unknown())
        {
            participant_->pairing_remote_reader_with_local_writer_after_security(writer_guid,
                    *reader_data);
        }
    }
    else if (message.message_class_id().compare(GMCLASSID_SECURITY_WRITER_CRYPTO_TOKENS) == 0)
    {
        if (message.message_identity().source_guid() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY,
                    "Bad ParticipantGenericMessage. message_identity.source_guid is GUID_t::unknown()");
            return;
        }
        if (message.destination_participant_key() != participant_->getGuid())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Destination of ParticipantGenericMessage is not me");
            return;
        }
        if (message.destination_endpoint_key() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. destination_endpoint_key is GUID_t::unknown()");
            return;
        }
        if (message.source_endpoint_key() == GUID_t::unknown())
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. source_endpoint_key is GUID_t::unknown()");
            return;
        }
        if (message.source_endpoint_key().guidPrefix != change->writerGUID.guidPrefix)
        {
            EPROSIMA_LOG_INFO(SECURITY, "Bad ParticipantGenericMessage. source_endpoint_key is not from the sender");
            return;
        }

        // Search remote writer handle.
        GUID_t reader_guid;
        WriterProxyData* writer_data = nullptr;

        {
            std::lock_guard<shared_mutex> _(mutex_);
            auto rd_it = reader_handles_.find(message.destination_endpoint_key());

            if (rd_it != reader_handles_.end())
            {
                auto wr_it = rd_it->second.associated_writers.find(message.source_endpoint_key());

                if (wr_it != rd_it->second.associated_writers.end())
                {
                    SecurityException exception;

                    if (crypto_plugin_->cryptokeyexchange()->set_remote_datawriter_crypto_tokens(
                                *rd_it->second.reader_handle,
                                *std::get<1>(wr_it->second),
                                message.message_data(),
                                exception))
                    {
                        reader_guid = rd_it->first;
                        writer_data = &(std::get<0>(wr_it->second));
                    }
                    else
                    {
                        EPROSIMA_LOG_ERROR(SECURITY, "Cannot set remote writer crypto tokens ("
                                << message.source_endpoint_key() << ") - (" << exception.what() << ")");
                    }
                }
                else if (discovered_participants_.end() == discovered_participants_.find(
                            GUID_t(change->writerGUID.guidPrefix, c_EntityId_RTPSParticipant)))
                {
                    EPROSIMA_LOG_INFO(SECURITY, "Discarding writer crypto tokens from participant no longer discovered "
                            << change->writerGUID.guidPrefix);
                }
                else if (has_room_for_pending_message(remote_writer_pending_messages_,
                        message.source_endpoint_key(), max_remote_writers_))
                {
                    // Replace the tokens already waiting, as they may carry an older revision of the keys
                    remote_writer_pending_messages_[std::make_pair(message.source_endpoint_key(),
                            message.destination_endpoint_key())] = std::move(message.message_data());
                }
                else if (pending_messages_limit_warned_.insert(message.source_endpoint_key().guidPrefix).second)
                {
                    EPROSIMA_LOG_WARNING(SECURITY, "Discarding writer crypto tokens from participant "
                            << message.source_endpoint_key().guidPrefix
                            << ". Too many remote writers pending discovery");
                }
            }
            else
            {
                EPROSIMA_LOG_INFO(SECURITY, "Received Writer Cryptography message but not found local reader "
                        << message.destination_endpoint_key());
            }
        }

        // If reader was found and setting of crypto tokens works, then tell core to match reader and writer.
        if (reader_guid != GUID_t::unknown())
        {
            participant_->pairing_remote_writer_with_local_reader_after_security(reader_guid, *writer_data);
        }
    }
    else
    {
        EPROSIMA_LOG_INFO(SECURITY, "Discarded ParticipantGenericMessage with class id " << message.message_class_id());
    }
}

void SecurityManager::ParticipantStatelessMessageListener::onNewCacheChangeAdded(
        RTPSReader* reader,
        const CacheChange_t* const change)
{
    manager_.process_participant_stateless_message(change);

    ReaderHistory* history = reader->getHistory();
    assert(history);
    history->remove_change(const_cast<CacheChange_t*>(change));
}

void SecurityManager::ParticipantVolatileMessageListener::onNewCacheChangeAdded(
        RTPSReader* reader,
        const CacheChange_t* const change)
{
    manager_.process_participant_volatile_message_secure(change);

    ReaderHistory* history = reader->getHistory();
    assert(history);
    history->remove_change(const_cast<CacheChange_t*>(change));
}

bool SecurityManager::get_identity_token(
        IdentityToken** identity_token) const
{
    assert(identity_token);

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (authentication_plugin_)
    {
        SecurityException exception;
        return authentication_plugin_->get_identity_token(identity_token,
                       *local_identity_handle_, exception);
    }

    return false;
}

bool SecurityManager::return_identity_token(
        IdentityToken* identity_token) const
{
    if (identity_token == nullptr)
    {
        return true;
    }

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (authentication_plugin_)
    {
        SecurityException exception;
        return authentication_plugin_->return_identity_token(identity_token,
                       exception);
    }

    return false;
}

bool SecurityManager::get_permissions_token(
        PermissionsToken** permissions_token) const
{
    assert(permissions_token);

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (access_plugin_)
    {
        SecurityException exception;
        return access_plugin_->get_permissions_token(permissions_token,
                       *local_permissions_handle_, exception);
    }

    return false;
}

bool SecurityManager::return_permissions_token(
        PermissionsToken* permissions_token) const
{
    if (permissions_token == nullptr)
    {
        return true;
    }

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (access_plugin_)
    {
        SecurityException exception;
        return access_plugin_->return_permissions_token(permissions_token,
                       exception);
    }

    return false;
}

uint32_t SecurityManager::builtin_endpoints() const
{
    uint32_t be = 0;

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return be;
    }

    if (participant_stateless_message_reader_ != nullptr)
    {
        be |= BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_READER;
    }
    if (participant_stateless_message_writer_ != nullptr)
    {
        be |= BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_WRITER;
    }
    if (participant_volatile_message_secure_reader_ != nullptr)
    {
        be |= BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_READER;
    }
    if (participant_volatile_message_secure_writer_ != nullptr)
    {
        be |= BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_WRITER;
    }

    return be;
}

bool SecurityManager::check_guid_comes_from(
        const GUID_t& adjusted,
        const GUID_t& original) const
{
    bool ret = (original == adjusted);
    if (!ret && authentication_plugin_ != nullptr)
    {
        shared_lock<shared_mutex> _(mutex_);
        auto part_it = discovered_participants_.find(adjusted);
        if (part_it != discovered_participants_.end())
        {
            ret = part_it->second->check_guid_comes_from(authentication_plugin_, adjusted, original);
        }
    }
    return ret;
}

void SecurityManager::match_builtin_endpoints(
        const ParticipantProxyData& participant_data)
{
    uint32_t builtin_endpoints = participant_data.m_availableBuiltinEndpoints;
    const NetworkFactory& network = participant_->network_factory();

    if (participant_stateless_message_reader_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_WRITER)
    {

        auto temp_stateless_writer_proxy_data_ = get_temporary_writer_proxies_pool().get();

        temp_stateless_writer_proxy_data_->clear();
        temp_stateless_writer_proxy_data_->guid().guidPrefix = participant_data.m_guid.guidPrefix;
        temp_stateless_writer_proxy_data_->guid().entityId = participant_stateless_message_writer_entity_id;
        temp_stateless_writer_proxy_data_->persistence_guid(temp_stateless_writer_proxy_data_->guid());
        temp_stateless_writer_proxy_data_->set_remote_locators(participant_data.metatraffic_locators, network, false);
        temp_stateless_writer_proxy_data_->topicKind(NO_KEY);
        temp_stateless_writer_proxy_data_->m_qos.m_reliability.kind = BEST_EFFORT_RELIABILITY_QOS;
        temp_stateless_writer_proxy_data_->m_qos.m_durability.kind = VOLATILE_DURABILITY_QOS;
        participant_stateless_message_reader_->matched_writer_add(*temp_stateless_writer_proxy_data_);
    }

    match_stateless_message_reader(participant_data);
}

void SecurityManager::match_stateless_message_reader(
        const ParticipantProxyData& participant_data)
{
    std::uint32_t builtin_endpoints = participant_data.m_availableBuiltinEndpoints;
    const NetworkFactory& network = participant_->network_factory();

    if (participant_stateless_message_writer_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_READER)
    {
        auto temp_stateless_reader_proxy_data_ = get_temporary_reader_proxies_pool().get();

        temp_stateless_reader_proxy_data_->clear();
        temp_stateless_reader_proxy_data_->m_expectsInlineQos = false;
        temp_stateless_reader_proxy_data_->guid().guidPrefix = participant_data.m_guid.guidPrefix;
        temp_stateless_reader_proxy_data_->guid().entityId = participant_stateless_message_reader_entity_id;
        temp_stateless_reader_proxy_data_->set_remote_locators(participant_data.metatraffic_locators, network, false);
        temp_stateless_reader_proxy_data_->topicKind(NO_KEY);
        temp_stateless_reader_proxy_data_->m_qos.m_reliability.kind = BEST_EFFORT_RELIABILITY_QOS;
        temp_stateless_reader_proxy_data_->m_qos.m_durability.kind = VOLATILE_DURABILITY_QOS;
        participant_stateless_message_writer_->matched_reader_add(*temp_stateless_reader_proxy_data_);
    }
}

void SecurityManager::match_builtin_key_exchange_endpoints(
        const ParticipantProxyData& participant_data)
{
    uint32_t builtin_endpoints = participant_data.m_availableBuiltinEndpoints;
    const NetworkFactory& network = participant_->network_factory();

    if (participant_volatile_message_secure_reader_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_WRITER)
    {
        auto temp_volatile_writer_proxy_data_ = get_temporary_writer_proxies_pool().get();

        temp_volatile_writer_proxy_data_->clear();
        temp_volatile_writer_proxy_data_->guid().guidPrefix = participant_data.m_guid.guidPrefix;
        temp_volatile_writer_proxy_data_->guid().entityId = participant_volatile_message_secure_writer_entity_id;
        temp_volatile_writer_proxy_data_->persistence_guid(temp_volatile_writer_proxy_data_->guid());
        temp_volatile_writer_proxy_data_->set_remote_locators(participant_data.metatraffic_locators, network, false);
        temp_volatile_writer_proxy_data_->topicKind(NO_KEY);
        temp_volatile_writer_proxy_data_->m_qos.m_reliability.kind = RELIABLE_RELIABILITY_QOS;
        temp_volatile_writer_proxy_data_->m_qos.m_durability.kind = VOLATILE_DURABILITY_QOS;
        participant_volatile_message_secure_reader_->matched_writer_add(*temp_volatile_writer_proxy_data_);
    }

    if (participant_volatile_message_secure_writer_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_READER)
    {
        auto temp_volatile_reader_proxy_data_ = get_temporary_reader_proxies_pool().get();

        temp_volatile_reader_proxy_data_->clear();
        temp_volatile_reader_proxy_data_->m_expectsInlineQos = false;
        temp_volatile_reader_proxy_data_->guid().guidPrefix = participant_data.m_guid.guidPrefix;
        temp_volatile_reader_proxy_data_->guid().entityId = participant_volatile_message_secure_reader_entity_id;
        temp_volatile_reader_proxy_data_->set_remote_locators(participant_data.metatraffic_locators, network, false);
        temp_volatile_reader_proxy_data_->topicKind(NO_KEY);
        temp_volatile_reader_proxy_data_->m_qos.m_reliability.kind = RELIABLE_RELIABILITY_QOS;
        temp_volatile_reader_proxy_data_->m_qos.m_durability.kind = VOLATILE_DURABILITY_QOS;
        participant_volatile_message_secure_writer_->matched_reader_add(*temp_volatile_reader_proxy_data_);
    }
}

void SecurityManager::unmatch_builtin_endpoints(
        const ParticipantProxyData& participant_data)
{
    uint32_t builtin_endpoints = participant_data.m_availableBuiltinEndpoints;
    GUID_t tmp_guid;
    tmp_guid.guidPrefix = participant_data.m_guid.guidPrefix;

    if (participant_stateless_message_reader_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_WRITER)
    {
        tmp_guid.entityId = participant_stateless_message_writer_entity_id;
        participant_stateless_message_reader_->matched_writer_remove(tmp_guid, false);
    }

    if (participant_stateless_message_writer_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_STATELESS_MESSAGE_READER)
    {
        tmp_guid.entityId = participant_stateless_message_reader_entity_id;
        participant_stateless_message_writer_->matched_reader_remove(tmp_guid);
    }

    if (participant_volatile_message_secure_reader_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_WRITER)
    {
        tmp_guid.entityId = participant_volatile_message_secure_writer_entity_id;
        participant_volatile_message_secure_reader_->matched_writer_remove(tmp_guid, false);
    }

    if (participant_volatile_message_secure_writer_ != nullptr &&
            builtin_endpoints & BUILTIN_ENDPOINT_PARTICIPANT_VOLATILE_MESSAGE_SECURE_READER)
    {
        tmp_guid.entityId = participant_volatile_message_secure_reader_entity_id;
        participant_volatile_message_secure_writer_->matched_reader_remove(tmp_guid);
    }
}

bool SecurityManager::send_token_message(
        ParticipantGenericMessage& message)
{
    CacheChange_t* change = participant_volatile_message_secure_writer_->new_change(
        [&message]() -> uint32_t
        {
            uint32_t cdr_size =
            static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(message));
            cdr_size += (4 - (cdr_size % 4)) & (4 - 1);
            cdr_size += 4;
            return cdr_size;
        }
        , ALIVE, InstanceHandle_t(message.destination_participant_key()));

    if (change == nullptr)
    {
        EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot retrieve a CacheChange_t");
        return false;
    }

    CDRMessage_t aux_msg(0);
    aux_msg.wraps = true;
    aux_msg.buffer = change->serializedPayload.data;
    aux_msg.length = change->serializedPayload.length;
    aux_msg.max_size = change->serializedPayload.max_size;

    CDRMessage::addOctet(&aux_msg, 0);
    aux_msg.msg_endian = DEFAULT_ENDIAN;
    change->serializedPayload.encapsulation = PL_DEFAULT_ENCAPSULATION;
    CDRMessage::addOctet(&aux_msg, DEFAULT_ENCAPSULATION);
    CDRMessage::addUInt16(&aux_msg, 0);

    if (!CDRMessage::addParticipantGenericMessage(&aux_msg, message))
    {
        participant_volatile_message_secure_writer_->release_change(change);
        EPROSIMA_LOG_ERROR(SECURITY, "Cannot serialize ParticipantGenericMessage");
        return false;
    }

    change->serializedPayload.length = aux_msg.length;

    if (!participant_volatile_message_secure_writer_history_->add_change(change))
    {
        participant_volatile_message_secure_writer_->release_change(change);
        EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot add the CacheChange_t");
        return false;
    }

    return true;
}

bool SecurityManager::exchange_participant_crypto(
        std::shared_ptr<ParticipantCryptoHandle> remote_participant_crypto,
        const GUID_t& remote_participant_guid)
{
    uint32_t key_revision = 0;

    do
    {
        key_revision = key_revision_;

        SecurityException exception;

        ParticipantCryptoTokenSeq local_participant_crypto_tokens;
        if (!crypto_plugin_->cryptokeyexchange()->create_local_participant_crypto_tokens(
                    local_participant_crypto_tokens,
                    *local_participant_crypto_handle_, *remote_participant_crypto, exception))
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error generating crypto token. (" << exception.what() << ")");
            return false;
        }

        ParticipantGenericMessage message = generate_participant_crypto_token_message(remote_participant_guid,
                        local_participant_crypto_tokens);

        if (!send_token_message(message))
        {
            return false;
        }
    }
    while (key_revision != key_revision_);

    return true;
}

bool SecurityManager::exchange_writer_endpoint_crypto(
        const GUID_t& local_writer_guid,
        DatawriterCryptoHandle& writer_handle,
        const GUID_t& remote_participant_guid,
        const GUID_t& remote_reader_guid,
        DatareaderCryptoHandle& reader_handle)
{
    const bool is_local_participant = remote_participant_guid == participant_->getGuid();
    uint32_t key_revision = 0;

    do
    {
        key_revision = key_revision_;

        // Decoding reads with shared access the key material set between endpoints of the same participant
        std::unique_lock<shared_mutex> lock(mutex_, std::defer_lock);
        if (is_local_participant)
        {
            lock.lock();
        }

        SecurityException exception;

        DatawriterCryptoTokenSeq tokens;
        if (!crypto_plugin_->cryptokeyexchange()->create_local_datawriter_crypto_tokens(
                    tokens, writer_handle, reader_handle, exception))
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error generating writer crypto token for reader "
                    << remote_reader_guid << ": " << exception.what());
            return false;
        }

        if (is_local_participant)
        {
            auto local_reader = reader_handles_.find(remote_reader_guid);
            if (local_reader == reader_handles_.end())
            {
                return true;
            }

            auto remote_writer = local_reader->second.associated_writers.find(local_writer_guid);
            if (remote_writer == local_reader->second.associated_writers.end())
            {
                // Replace the tokens waiting for the match, if any
                auto pending = remote_writer_pending_messages_.find(
                    std::make_pair(local_writer_guid, remote_reader_guid));
                if (pending != remote_writer_pending_messages_.end())
                {
                    pending->second = std::move(tokens);
                }
                return true;
            }

            if (!crypto_plugin_->cryptokeyexchange()->set_remote_datawriter_crypto_tokens(
                        *local_reader->second.reader_handle, *std::get<1>(remote_writer->second), tokens, exception))
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot set local reader crypto tokens ("
                        << remote_reader_guid << ") - (" << exception.what() << ")");
                return false;
            }

            return true;
        }

        ParticipantGenericMessage message = generate_writer_crypto_token_message(
            remote_participant_guid, remote_reader_guid, local_writer_guid, tokens);

        if (!send_token_message(message))
        {
            return false;
        }
    }
    while (key_revision != key_revision_);

    return true;
}

bool SecurityManager::exchange_reader_endpoint_crypto(
        const GUID_t& local_reader_guid,
        DatareaderCryptoHandle& reader_handle,
        const GUID_t& remote_participant_guid,
        const GUID_t& remote_writer_guid,
        DatawriterCryptoHandle& writer_handle)
{
    const bool is_local_participant = remote_participant_guid == participant_->getGuid();
    uint32_t key_revision = 0;

    do
    {
        key_revision = key_revision_;

        // Decoding reads with shared access the key material set between endpoints of the same participant
        std::unique_lock<shared_mutex> lock(mutex_, std::defer_lock);
        if (is_local_participant)
        {
            lock.lock();
        }

        SecurityException exception;

        DatareaderCryptoTokenSeq tokens;
        if (!crypto_plugin_->cryptokeyexchange()->create_local_datareader_crypto_tokens(
                    tokens, reader_handle, writer_handle, exception))
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error generating reader crypto token for writer "
                    << remote_writer_guid << ": " << exception.what());
            return false;
        }

        if (is_local_participant)
        {
            auto local_writer = writer_handles_.find(remote_writer_guid);
            if (local_writer == writer_handles_.end())
            {
                return true;
            }

            auto remote_reader = local_writer->second.associated_readers.find(local_reader_guid);
            if (remote_reader == local_writer->second.associated_readers.end())
            {
                // Replace the tokens waiting for the match, if any
                auto pending = remote_reader_pending_messages_.find(
                    std::make_pair(local_reader_guid, remote_writer_guid));
                if (pending != remote_reader_pending_messages_.end())
                {
                    pending->second = std::move(tokens);
                }
                return true;
            }

            if (!crypto_plugin_->cryptokeyexchange()->set_remote_datareader_crypto_tokens(
                        *local_writer->second.writer_handle, *std::get<1>(remote_reader->second), tokens, exception))
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot set local writer crypto tokens ("
                        << remote_writer_guid << ") - (" << exception.what() << ")");
                return false;
            }

            return true;
        }

        ParticipantGenericMessage message = generate_reader_crypto_token_message(
            remote_participant_guid, remote_writer_guid, local_reader_guid, tokens);

        if (!send_token_message(message))
        {
            return false;
        }
    }
    while (key_revision != key_revision_);

    return true;
}

void SecurityManager::resend_writer_crypto_tokens(
        const GUID_t& local_writer_guid,
        const GUID_t& remote_participant_guid,
        const GUID_t& remote_reader_guid)
{
    std::shared_ptr<DatawriterCryptoHandle> writer_handle;
    std::shared_ptr<DatareaderCryptoHandle> reader_handle;

    {
        shared_lock<shared_mutex> _(mutex_);

        auto local_writer = writer_handles_.find(local_writer_guid);
        if (local_writer == writer_handles_.end())
        {
            return;
        }

        auto remote_reader = local_writer->second.associated_readers.find(remote_reader_guid);
        if (remote_reader == local_writer->second.associated_readers.end())
        {
            return;
        }

        writer_handle = local_writer->second.writer_handle->shared_from_this();
        reader_handle = std::get<1>(remote_reader->second)->shared_from_this();
    }

    exchange_writer_endpoint_crypto(local_writer_guid, *writer_handle, remote_participant_guid, remote_reader_guid,
            *reader_handle);
}

void SecurityManager::resend_reader_crypto_tokens(
        const GUID_t& local_reader_guid,
        const GUID_t& remote_participant_guid,
        const GUID_t& remote_writer_guid)
{
    std::shared_ptr<DatareaderCryptoHandle> reader_handle;
    std::shared_ptr<DatawriterCryptoHandle> writer_handle;

    {
        shared_lock<shared_mutex> _(mutex_);

        auto local_reader = reader_handles_.find(local_reader_guid);
        if (local_reader == reader_handles_.end())
        {
            return;
        }

        auto remote_writer = local_reader->second.associated_writers.find(remote_writer_guid);
        if (remote_writer == local_reader->second.associated_writers.end())
        {
            return;
        }

        reader_handle = local_reader->second.reader_handle->shared_from_this();
        writer_handle = std::get<1>(remote_writer->second)->shared_from_this();
    }

    exchange_reader_endpoint_crypto(local_reader_guid, *reader_handle, remote_participant_guid, remote_writer_guid,
            *writer_handle);
}

// TODO (Ricardo) Change participant_data
std::shared_ptr<ParticipantCryptoHandle> SecurityManager::register_and_match_crypto_endpoint(
        IdentityHandle& remote_participant_identity,
        SecretHandle& shared_secret)
{
    if (crypto_plugin_ == nullptr)
    {
        return nullptr;
    }

    NilHandle nil_handle;
    SecurityException exception;

    // Register remote participant into crypto plugin.
    std::shared_ptr<ParticipantCryptoHandle> remote_participant_crypto =
            crypto_plugin_->cryptokeyfactory()->register_matched_remote_participant(*local_participant_crypto_handle_,
                    remote_participant_identity, nil_handle, shared_secret, exception);

    if (remote_participant_crypto != nullptr)
    {
        return remote_participant_crypto;
    }
    else
    {
        EPROSIMA_LOG_ERROR(SECURITY,
                "Error registering remote participant in cryptography plugin. (" << exception.what() << ")");
    }

    return nullptr;
}

bool SecurityManager::encode_rtps_message(
        const CDRMessage_t& input_message,
        CDRMessage_t& output_message,
        const std::vector<GuidPrefix_t>& receiving_list) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    shared_lock<shared_mutex> _(mutex_);

    if (crypto_plugin_ == nullptr)
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Trying to encode rtps message without set cryptography plugin.");
        return false;
    }

    assert(receiving_list.size() > 0);

    std::vector<std::shared_ptr<ParticipantCryptoHandle>> receiving_crypto_list;
    for (const auto& remote_participant : receiving_list)
    {
        const GUID_t remote_participant_key(remote_participant, c_EntityId_RTPSParticipant);

        if (remote_participant_key == participant_->getGuid())
        {
            receiving_crypto_list.push_back(local_participant_crypto_handle_);
        }
        else
        {
            auto dp_it = discovered_participants_.find(remote_participant_key);

            if (dp_it != discovered_participants_.cend() && dp_it->second->get_participant_crypto() != nullptr)
            {
                receiving_crypto_list.push_back(dp_it->second->get_participant_crypto());
            }
            else
            {
                EPROSIMA_LOG_INFO(SECURITY, "Cannot encode message for participant " << remote_participant_key);
            }
        }
    }

    SecurityException exception;
    return crypto_plugin_->cryptotransform()->encode_rtps_message(output_message,
                   input_message, *local_participant_crypto_handle_, receiving_crypto_list,
                   exception);
}

int SecurityManager::decode_rtps_message(
        const CDRMessage_t& message,
        CDRMessage_t& out_message,
        const GuidPrefix_t& remote_participant) const
{
    if (message.buffer[message.pos] != SRTPS_PREFIX)
    {
        return 1;
    }

    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return 0;
    }

    if (crypto_plugin_ == nullptr)
    {
        return 0;
    }

    // Init output buffer
    CDRMessage::initCDRMsg(&out_message);

    std::shared_ptr<const ParticipantCryptoHandle> remote_participant_crypto_handle;

    const GUID_t remote_participant_key(remote_participant, c_EntityId_RTPSParticipant);

    if (remote_participant_key == participant_->getGuid())
    {
        remote_participant_crypto_handle = local_participant_crypto_handle_;
    }
    else
    {
        shared_lock<shared_mutex> _(mutex_);

        auto dp_it = discovered_participants_.find(remote_participant_key);

        if (dp_it != discovered_participants_.end())
        {
            remote_participant_crypto_handle = dp_it->second->get_participant_crypto();
        }
    }

    int returnedValue = -1;

    if (remote_participant_crypto_handle != nullptr)
    {
        SecurityException exception;
        bool ret = crypto_plugin_->cryptotransform()->decode_rtps_message(out_message,
                        message,
                        *local_participant_crypto_handle_,
                        *remote_participant_crypto_handle,
                        exception);

        if (ret)
        {
            returnedValue = 0;
        }
        else
        {
            EPROSIMA_LOG_INFO(SECURITY, "Cannot decode rtps message from participant " << remote_participant_key
                                                                                       << "(" << exception.what()
                                                                                       << ")");
        }
    }
    else
    {
        EPROSIMA_LOG_INFO(SECURITY,
                "Cannot decode message. Participant " << remote_participant_key << " is not yet authorized");
    }

    return returnedValue;
}

bool SecurityManager::register_local_writer(
        const GUID_t& writer_guid,
        const PropertyPolicy& writer_properties,
        EndpointSecurityAttributes& security_attributes)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    SecurityException exception;
    bool returned_value = get_datawriter_sec_attributes(writer_properties, security_attributes);

    if (returned_value && crypto_plugin_ != nullptr && (security_attributes.is_submessage_protected ||
            security_attributes.is_payload_protected))
    {
        DatawriterCryptoHandle* writer_handle = crypto_plugin_->cryptokeyfactory()->register_local_datawriter(
            *local_participant_crypto_handle_, writer_properties.properties(), security_attributes, exception);

        if (writer_handle != nullptr && !writer_handle->nil())
        {
            std::lock_guard<shared_mutex> _(mutex_);
            writer_handles_.emplace(writer_guid, writer_handle);
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot register local writer in crypto plugin. (" << exception.what() << ")");
            returned_value = false;
        }
    }

    return returned_value;
}

bool SecurityManager::get_datawriter_sec_attributes(
        const PropertyPolicy& writer_properties,
        EndpointSecurityAttributes& security_attributes)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    bool returned_value = true;
    SecurityException exception;

    if (access_plugin_ != nullptr)
    {
        // Extract topic and partitions.
        std::string topic_name, partitions_str;
        std::vector<std::string> partitions;
        const std::string* property_value = PropertyPolicyHelper::find_property(writer_properties,
                        "topic_name");

        if (property_value != nullptr)
        {
            topic_name = *property_value;
        }

        property_value = PropertyPolicyHelper::find_property(writer_properties,
                        "partitions");

        if (property_value != nullptr)
        {
            partitions_str = *property_value;

            // Extract partitions.
            std::size_t initial_pos = 0, last_pos = partitions_str.find_first_of(';');
            while (last_pos != std::string::npos)
            {
                partitions.emplace_back(partitions_str.begin() + initial_pos,
                        partitions_str.begin() + last_pos);
                initial_pos = last_pos + 1;
                last_pos = partitions_str.find_first_of(';', last_pos + 1);
            }
            partitions.emplace_back(partitions_str.begin() + initial_pos, partitions_str.end());
        }

        if (!topic_name.empty())
        {
            if (access_plugin_->check_create_datawriter(*local_permissions_handle_,
                    domain_id_, topic_name, partitions, exception))
            {
                if ((returned_value = access_plugin_->get_datawriter_sec_attributes(*local_permissions_handle_,
                        topic_name, partitions, security_attributes, exception)) == false)
                {
                    EPROSIMA_LOG_ERROR(SECURITY, "Error getting security attributes of local writer "
                            << " (" << exception.what() << ")" << std::endl);
                }
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Error checking creation of local writer "
                        << " (" << exception.what() << ")" << std::endl);
                returned_value = false;
            }
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error. No topic_name." << std::endl);
            returned_value = false;
        }
    }

    return returned_value;
}

bool SecurityManager::register_local_builtin_writer(
        const GUID_t& writer_guid,
        EndpointSecurityAttributes& security_attributes)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    bool returned_value = true;
    SecurityException exception;

    if (crypto_plugin_ != nullptr && security_attributes.is_submessage_protected &&
            writer_guid.entityId != participant_volatile_message_secure_writer_entity_id)
    {
        PropertySeq auxProps;
        DatawriterCryptoHandle* writer_handle = crypto_plugin_->cryptokeyfactory()->register_local_datawriter(
            *local_participant_crypto_handle_, auxProps, security_attributes, exception);

        if (writer_handle != nullptr && !writer_handle->nil())
        {
            std::lock_guard<shared_mutex> _(mutex_);
            writer_handles_.emplace(writer_guid, writer_handle);
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot register local writer in crypto plugin. (" << exception.what() << ")");
            returned_value = false;
        }
    }

    return returned_value;
}

bool SecurityManager::unregister_local_writer(
        const GUID_t& writer_guid)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    std::lock_guard<shared_mutex> _(mutex_);

    auto local_writer = writer_handles_.find(writer_guid);

    if (local_writer != writer_handles_.end())
    {
        SecurityException exception;

        for (auto& rit : local_writer->second.associated_readers)
        {
            crypto_plugin_->cryptokeyfactory()->unregister_datareader(std::get<1>(rit.second), exception);
        }

        crypto_plugin_->cryptokeyfactory()->unregister_datawriter(local_writer->second.writer_handle,
                exception);
        writer_handles_.erase(local_writer);
        erase_pending_messages_to(remote_reader_pending_messages_, writer_guid);

        return true;
    }

    return false;
}

bool SecurityManager::register_local_reader(
        const GUID_t& reader_guid,
        const PropertyPolicy& reader_properties,
        EndpointSecurityAttributes& security_attributes)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    SecurityException exception;
    bool returned_value = get_datareader_sec_attributes(reader_properties, security_attributes);

    if (returned_value && crypto_plugin_ != nullptr && (security_attributes.is_submessage_protected ||
            security_attributes.is_payload_protected))
    {

        DatareaderCryptoHandle* reader_handle = crypto_plugin_->cryptokeyfactory()->register_local_datareader(
            *local_participant_crypto_handle_, reader_properties.properties(), security_attributes, exception);

        if (reader_handle != nullptr && !reader_handle->nil())
        {
            std::lock_guard<shared_mutex> _(mutex_);
            reader_handles_.emplace(reader_guid, reader_handle);
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot register local reader in crypto plugin. (" << exception.what() << ")");
            returned_value = false;
        }
    }

    return returned_value;
}

bool SecurityManager::get_datareader_sec_attributes(
        const PropertyPolicy& reader_properties,
        EndpointSecurityAttributes& security_attributes)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    bool returned_value = true;
    SecurityException exception;

    if (access_plugin_ != nullptr)
    {
        // Extract topic and partitions.
        std::string topic_name, partitions_str;
        std::vector<std::string> partitions;
        const std::string* property_value = PropertyPolicyHelper::find_property(reader_properties,
                        "topic_name");

        if (property_value != nullptr)
        {
            topic_name = *property_value;
        }

        property_value = PropertyPolicyHelper::find_property(reader_properties,
                        "partitions");

        if (property_value != nullptr)
        {
            partitions_str = *property_value;

            // Extract partitions.
            std::size_t initial_pos = 0, last_pos = partitions_str.find_first_of(';');
            while (last_pos != std::string::npos)
            {
                partitions.emplace_back(partitions_str.begin() + initial_pos,
                        partitions_str.begin() + last_pos);
                initial_pos = last_pos + 1;
                last_pos = partitions_str.find_first_of(';', last_pos + 1);
            }
            partitions.emplace_back(partitions_str.begin() + initial_pos, partitions_str.end());
        }

        if (!topic_name.empty())
        {
            if (access_plugin_->check_create_datareader( *local_permissions_handle_,
                    domain_id_, topic_name, partitions, exception))
            {
                if ((returned_value = access_plugin_->get_datareader_sec_attributes(*local_permissions_handle_,
                        topic_name, partitions, security_attributes, exception)) == false)
                {
                    EPROSIMA_LOG_ERROR(SECURITY, "Error getting security attributes of local reader "
                            << " (" << exception.what() << ")" << std::endl);
                }
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Error checking creation of local reader "
                        << " (" << exception.what() << ")" << std::endl);
                returned_value = false;
            }
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error. No topic_name." << std::endl);
            returned_value = false;
        }
    }

    return returned_value;
}

bool SecurityManager::register_local_builtin_reader(
        const GUID_t& reader_guid,
        EndpointSecurityAttributes& security_attributes)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    bool returned_value = true;
    SecurityException exception;

    if (crypto_plugin_ != nullptr && security_attributes.is_submessage_protected &&
            reader_guid.entityId != participant_volatile_message_secure_reader_entity_id)
    {
        PropertySeq auxProps;
        DatareaderCryptoHandle* reader_handle = crypto_plugin_->cryptokeyfactory()->register_local_datareader(
            *local_participant_crypto_handle_, auxProps, security_attributes, exception);

        if (reader_handle != nullptr && !reader_handle->nil())
        {
            std::lock_guard<shared_mutex> _(mutex_);
            reader_handles_.emplace(reader_guid, reader_handle);
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot register local reader in crypto plugin. (" << exception.what() << ")");
            returned_value = false;
        }
    }

    return returned_value;
}

bool SecurityManager::unregister_local_reader(
        const GUID_t& reader_guid)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    std::lock_guard<shared_mutex> _(mutex_);

    auto local_reader = reader_handles_.find(reader_guid);

    if (local_reader != reader_handles_.end())
    {
        SecurityException exception;

        for (auto& wit : local_reader->second.associated_writers)
        {
            crypto_plugin_->cryptokeyfactory()->unregister_datawriter(std::get<1>(wit.second), exception);
        }

        crypto_plugin_->cryptokeyfactory()->unregister_datareader(local_reader->second.reader_handle, exception);
        reader_handles_.erase(local_reader);
        erase_pending_messages_to(remote_writer_pending_messages_, reader_guid);

        return true;
    }

    return false;
}

bool SecurityManager::discovered_reader(
        const GUID_t& writer_guid,
        const GUID_t& remote_participant_key,
        ReaderProxyData& remote_reader_data,
        const EndpointSecurityAttributes& security_attributes)
{
    return discovered_reader(writer_guid, remote_participant_key, remote_reader_data, security_attributes, false);
}

void SecurityManager::remove_reader(
        const GUID_t& writer_guid,
        const GUID_t& /*remote_participant_key*/,
        const GUID_t& remote_reader_guid)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return;
    }

    if (crypto_plugin_ == nullptr)
    {
        return;
    }

    std::lock_guard<shared_mutex> _(mutex_);

    if (!remove_associated_reader_nts(writer_guid, remote_reader_guid))
    {
        EPROSIMA_LOG_INFO(SECURITY, "Cannot find remote reader " << remote_reader_guid << std::endl);
    }
}

bool SecurityManager::remove_associated_reader_nts(
        const GUID_t& writer_guid,
        const GUID_t& remote_reader_guid)
{
    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    auto local_writer = writer_handles_.find(writer_guid);

    if (local_writer != writer_handles_.end())
    {
        auto rit = local_writer->second.associated_readers.find(remote_reader_guid);

        if (rit != local_writer->second.associated_readers.end())
        {
            SecurityException exception;
            crypto_plugin_->cryptokeyfactory()->unregister_datareader(std::get<1>(rit->second), exception);
            local_writer->second.associated_readers.erase(rit);
            return true;
        }
    }

    return false;
}

bool SecurityManager::discovered_builtin_reader(
        const GUID_t& writer_guid,
        const GUID_t& remote_participant_key,
        ReaderProxyData& remote_reader_data,
        const EndpointSecurityAttributes& security_attributes)
{
    return discovered_reader(writer_guid, remote_participant_key, remote_reader_data, security_attributes, true);
}

bool SecurityManager::discovered_reader(
        const GUID_t& writer_guid,
        const GUID_t& remote_participant_key,
        ReaderProxyData& remote_reader_data,
        const EndpointSecurityAttributes& security_attributes,
        bool is_builtin)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    std::unique_lock<shared_mutex> lock(mutex_);

    PermissionsHandle* remote_permissions = nullptr;
    std::shared_ptr<ParticipantCryptoHandle> remote_participant_crypto_handle;
    std::shared_ptr<SecretHandle> shared_secret_handle;
    AuthenticationStatus auth_status(AUTHENTICATION_INIT);

    if (!security_attributes.match(remote_reader_data.security_attributes_,
            remote_reader_data.plugin_security_attributes_))
    {
        return false;
    }

    if (remote_participant_key == participant_->getGuid())
    {
        remote_participant_crypto_handle = local_participant_crypto_handle_;
    }
    else
    {
        auto dp_it = discovered_participants_.find(remote_participant_key);

        if (dp_it != discovered_participants_.end())
        {
            remote_permissions = dp_it->second->get_permissions_handle();
            remote_participant_crypto_handle = dp_it->second->get_participant_crypto();
            shared_secret_handle = dp_it->second->get_shared_secret();
            auth_status = dp_it->second->get_auth_status();
        }
    }

    // assert(access_plugin_ == nullptr || remote_permissions != nullptr);
    // assert(crypto_plugin_ == nullptr || remote_participant_crypto_handle != nullptr);

    bool relay_only = false;
    bool returned_value = true;
    SecurityException exception;

    if (!is_builtin)
    {
        //! Check if it is an unathenticated participant
        if (participant_->security_attributes().allow_unauthenticated_participants &&
                auth_status != AUTHENTICATION_NOT_AVAILABLE && auth_status != AUTHENTICATION_OK &&
                (security_attributes.is_write_protected || security_attributes.is_read_protected))
        {
            //!Do not match if read or write protection is enabled for this local endpoint
            return false;
        }

        if (access_plugin_ != nullptr && remote_permissions != nullptr)
        {
            if ((returned_value = access_plugin_->check_remote_datareader(
                        *remote_permissions, domain_id_, remote_reader_data, relay_only, exception)) == false)
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Error checking create remote reader " << remote_reader_data.guid()
                                                                                    << " (" << exception.what() << ")");
                // An approved reader waiting for its crypto tokens would be matched with the data stored when
                // it was approved, without checking it again
                remove_associated_reader_nts(writer_guid, remote_reader_data.guid());
            }
        }
    }

    if (returned_value && crypto_plugin_ != nullptr && (security_attributes.is_submessage_protected ||
            security_attributes.is_payload_protected))
    {
        bool is_key_exchange = (remote_reader_data.guid().entityId
                == participant_volatile_message_secure_reader_entity_id);
        auto local_writer = writer_handles_.find(writer_guid);
        returned_value = false;

        if (local_writer != writer_handles_.end())
        {
            const bool is_local_participant = remote_participant_key == participant_->getGuid();
            if (remote_participant_crypto_handle != nullptr &&
                    (shared_secret_handle != nullptr || is_local_participant))
            {
                NilHandle nil_secret;
                const SecretHandle& secret = shared_secret_handle ? *shared_secret_handle : nil_secret;
                // A reader discovered again keeps its handle, which is the one used to protect the data sent to it
                auto associated_reader = local_writer->second.associated_readers.find(remote_reader_data.guid());
                DatareaderCryptoHandle* remote_reader_handle =
                        associated_reader != local_writer->second.associated_readers.end() ?
                        std::get<1>(associated_reader->second) :
                        crypto_plugin_->cryptokeyfactory()->register_matched_remote_datareader(
                    *local_writer->second.writer_handle, *remote_participant_crypto_handle,
                    secret, relay_only, exception);

                if (remote_reader_handle != nullptr && !remote_reader_handle->nil())
                {
                    if (is_key_exchange)
                    {
                        EPROSIMA_LOG_INFO(SECURITY,
                                "Process successful discovering local reader " << remote_reader_data.guid());
                        local_writer->second.associated_readers.emplace(remote_reader_data.guid(),
                                std::make_tuple(remote_reader_data, remote_reader_handle));
                        lock.unlock();
                        participant_->pairing_remote_reader_with_local_writer_after_security(
                            writer_guid, remote_reader_data);
                    }
                    else
                    {
                        // Check pending reader crypto messages.
                        auto pending = remote_reader_pending_messages_.find(
                            std::make_pair(remote_reader_data.guid(), writer_guid));
                        bool pairing_cause_pending_message = false;

                        if (pending != remote_reader_pending_messages_.end())
                        {
                            if (crypto_plugin_->cryptokeyexchange()->set_remote_datareader_crypto_tokens(
                                        *local_writer->second.writer_handle,
                                        *remote_reader_handle,
                                        pending->second,
                                        exception))
                            {
                                pairing_cause_pending_message = true;
                            }
                            else
                            {
                                EPROSIMA_LOG_ERROR(SECURITY, "Cannot set remote reader crypto tokens ("
                                        << remote_reader_data.guid() << ") - (" << exception.what() << ")");
                            }

                            remote_reader_pending_messages_.erase(pending);
                        }

                        GUID_t local_reader_guid;
                        WriterProxyData* writer_data = nullptr;

                        // Get local writer crypto tokens.
                        const uint32_t key_revision = key_revision_;
                        DatawriterCryptoTokenSeq local_writer_crypto_tokens;
                        if (crypto_plugin_->cryptokeyexchange()->create_local_datawriter_crypto_tokens(
                                    local_writer_crypto_tokens,
                                    *local_writer->second.writer_handle,
                                    *remote_reader_handle, exception))
                        {
                            if (remote_participant_key == participant_->getGuid())
                            {
                                EPROSIMA_LOG_INFO(SECURITY, "Process successful discovering local reader "
                                        << remote_reader_data.guid());
                                local_writer->second.associated_readers.emplace(remote_reader_data.guid(),
                                        std::make_tuple(remote_reader_data, remote_reader_handle));

                                // Search local reader.
                                auto local_reader = reader_handles_.find(remote_reader_data.guid());

                                if (local_reader != reader_handles_.end())
                                {
                                    returned_value = true;
                                    auto remote_writer = local_reader->second.associated_writers.find(writer_guid);

                                    if (remote_writer != local_reader->second.associated_writers.end())
                                    {
                                        if (crypto_plugin_->cryptokeyexchange()->set_remote_datawriter_crypto_tokens(
                                                    *local_reader->second.reader_handle,
                                                    *std::get<1>(remote_writer->second),
                                                    local_writer_crypto_tokens,
                                                    exception))
                                        {
                                            local_reader_guid = local_reader->first;
                                            writer_data = &(std::get<0>(remote_writer->second));
                                        }
                                        else
                                        {
                                            EPROSIMA_LOG_ERROR(SECURITY, "Cannot set local reader crypto tokens ("
                                                    << remote_reader_data.guid() << ") - (" << exception.what() << ")");
                                        }
                                    }
                                    else
                                    {
                                        // Store in pendings.
                                        remote_writer_pending_messages_[std::make_pair(writer_guid,
                                                local_reader->first)] = std::move(local_writer_crypto_tokens);
                                    }
                                }
                                else
                                {
                                    EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local reader ("
                                            << remote_reader_data.guid() << ") - (" << exception.what() << ")");
                                }
                            }
                            else
                            {
                                ParticipantGenericMessage message =
                                        generate_writer_crypto_token_message(remote_participant_key,
                                                remote_reader_data.guid(), writer_guid, local_writer_crypto_tokens);

                                local_writer->second.associated_readers.emplace(remote_reader_data.guid(),
                                        std::make_tuple(remote_reader_data, remote_reader_handle));
                                lock.unlock();

                                CacheChange_t* change = participant_volatile_message_secure_writer_->new_change(
                                    [&message]() -> uint32_t
                                    {
                                        uint32_t cdr_size =
                                        static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(
                                            message));
                                        cdr_size += (4 - (cdr_size % 4)) & (4 - 1); // Align to 4 bytes
                                        cdr_size += 4; // Encapsulation
                                        return cdr_size;
                                    }
                                    , ALIVE, InstanceHandle_t(message.destination_participant_key()));

                                if (change != nullptr)
                                {
                                    // Serialize message
                                    CDRMessage_t aux_msg(0);
                                    aux_msg.wraps = true;
                                    aux_msg.buffer = change->serializedPayload.data;
                                    aux_msg.length = change->serializedPayload.length;
                                    aux_msg.max_size = change->serializedPayload.max_size;

                                    // Serialize encapsulation
                                    CDRMessage::addOctet(&aux_msg, 0);
                                    aux_msg.msg_endian = DEFAULT_ENDIAN;
                                    change->serializedPayload.encapsulation = PL_DEFAULT_ENCAPSULATION;
                                    CDRMessage::addOctet(&aux_msg, DEFAULT_ENCAPSULATION);
                                    CDRMessage::addUInt16(&aux_msg, 0);

                                    if (CDRMessage::addParticipantGenericMessage(&aux_msg, message))
                                    {
                                        change->serializedPayload.length = aux_msg.length;

                                        // Send
                                        if (participant_volatile_message_secure_writer_history_->add_change(change))
                                        {
                                            EPROSIMA_LOG_INFO(SECURITY, "Process successful discovering remote reader "
                                                    << remote_reader_data.guid());
                                            returned_value = true;
                                        }
                                        else
                                        {
                                            participant_volatile_message_secure_writer_->release_change(change);
                                            EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot add the CacheChange_t");
                                        }
                                    }
                                    else
                                    {
                                        participant_volatile_message_secure_writer_->release_change(change);
                                        EPROSIMA_LOG_ERROR(SECURITY, "Cannot serialize ParticipantGenericMessage");
                                    }
                                }
                                else
                                {
                                    EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot retrieve a CacheChange_t");
                                }

                                // The revised tokens may have been sent before the ones created here
                                if (key_revision != key_revision_)
                                {
                                    resend_writer_crypto_tokens(writer_guid, remote_participant_key,
                                            remote_reader_data.guid());
                                }
                            }
                        }
                        else
                        {
                            EPROSIMA_LOG_ERROR(SECURITY, "Error generating crypto token. (" << exception.what() << ")");
                        }

                        // Here the mutex has to be unlock.
                        if (lock)
                        {
                            lock.unlock();
                        }

                        // If reader was found and setting of crypto tokens works,
                        // then tell core to match reader and writer.
                        if (local_reader_guid != GUID_t::unknown())
                        {
                            participant_->pairing_remote_writer_with_local_reader_after_security(
                                local_reader_guid, *writer_data);
                        }

                        // If writer was found and setting of crypto tokens works,
                        // then tell core to match writer and reader.
                        if (pairing_cause_pending_message)
                        {
                            participant_->pairing_remote_reader_with_local_writer_after_security(
                                writer_guid, remote_reader_data);
                        }
                    }
                }
                else
                {
                    EPROSIMA_LOG_ERROR(SECURITY,
                            "Crypto plugin fails registering remote reader " << remote_reader_data.guid()
                                                                             << " of participant "
                                                                             << remote_participant_key);
                }
            }
            else
            {
                EPROSIMA_LOG_INFO(SECURITY, "Storing remote reader << " << remote_reader_data.guid()
                                                                        << " of participant "
                                                                        << remote_participant_key << " on pendings");

                remote_reader_pending_discovery_messages_.push_back(std::make_tuple(remote_reader_data,
                        remote_participant_key, writer_guid));

                returned_value = true;
            }
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local writer " << writer_guid << std::endl);
        }
    }
    else if (returned_value)
    {
        lock.unlock();
        participant_->pairing_remote_reader_with_local_writer_after_security(
            writer_guid, remote_reader_data);
    }

    return returned_value;
}

bool SecurityManager::discovered_writer(
        const GUID_t& reader_guid,
        const GUID_t& remote_participant_key,
        WriterProxyData& remote_writer_data,
        const EndpointSecurityAttributes& security_attributes)
{
    return discovered_writer(reader_guid, remote_participant_key, remote_writer_data, security_attributes, false);
}

void SecurityManager::remove_writer(
        const GUID_t& reader_guid,
        const GUID_t& /*remote_participant_key*/,
        const GUID_t& remote_writer_guid)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return;
    }

    if (crypto_plugin_ == nullptr)
    {
        return;
    }

    std::lock_guard<shared_mutex> _(mutex_);

    if (!remove_associated_writer_nts(reader_guid, remote_writer_guid))
    {
        EPROSIMA_LOG_INFO(SECURITY, "Cannot find remote writer " << remote_writer_guid << std::endl);
    }
}

bool SecurityManager::remove_associated_writer_nts(
        const GUID_t& reader_guid,
        const GUID_t& remote_writer_guid)
{
    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    auto local_reader = reader_handles_.find(reader_guid);

    if (local_reader != reader_handles_.end())
    {
        auto wit = local_reader->second.associated_writers.find(remote_writer_guid);

        if (wit != local_reader->second.associated_writers.end())
        {
            SecurityException exception;
            crypto_plugin_->cryptokeyfactory()->unregister_datawriter(std::get<1>(wit->second), exception);
            local_reader->second.associated_writers.erase(wit);
            return true;
        }
    }

    return false;
}

bool SecurityManager::discovered_builtin_writer(
        const GUID_t& reader_guid,
        const GUID_t& remote_participant_key,
        WriterProxyData& remote_writer_data,
        const EndpointSecurityAttributes& security_attributes)
{
    return discovered_writer(reader_guid, remote_participant_key, remote_writer_data, security_attributes, true);
}

bool SecurityManager::discovered_writer(
        const GUID_t& reader_guid,
        const GUID_t& remote_participant_key,
        WriterProxyData& remote_writer_data,
        const EndpointSecurityAttributes& security_attributes,
        bool is_builtin)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    std::unique_lock<shared_mutex> lock(mutex_);

    PermissionsHandle* remote_permissions = nullptr;
    std::shared_ptr<ParticipantCryptoHandle> remote_participant_crypto_handle;
    std::shared_ptr<SecretHandle> shared_secret_handle;
    AuthenticationStatus auth_status(AUTHENTICATION_INIT);

    if (!security_attributes.match(remote_writer_data.security_attributes_,
            remote_writer_data.plugin_security_attributes_))
    {
        return false;
    }

    if (remote_participant_key == participant_->getGuid())
    {
        remote_participant_crypto_handle = local_participant_crypto_handle_;
    }
    else
    {
        auto dp_it = discovered_participants_.find(remote_participant_key);

        if (dp_it != discovered_participants_.end())
        {
            remote_permissions = dp_it->second->get_permissions_handle();
            remote_participant_crypto_handle = dp_it->second->get_participant_crypto();
            shared_secret_handle = dp_it->second->get_shared_secret();
            auth_status = dp_it->second->get_auth_status();
        }
    }

    // assert(access_plugin_ == nullptr || remote_permissions != nullptr);
    // assert(crypto_plugin_ == nullptr || remote_participant_crypto_handle != nullptr);

    bool returned_value = true;
    SecurityException exception;

    if (!is_builtin)
    {
        //! Check if it is an unathenticated participant
        if (participant_->security_attributes().allow_unauthenticated_participants &&
                auth_status != AUTHENTICATION_NOT_AVAILABLE && auth_status != AUTHENTICATION_OK &&
                (security_attributes.is_write_protected || security_attributes.is_read_protected))
        {
            //!Do not match if read or write protection is enabled for this local endpoint
            return false;
        }

        if (access_plugin_ != nullptr && remote_permissions != nullptr)
        {
            if ((returned_value = access_plugin_->check_remote_datawriter(
                        *remote_permissions, domain_id_, remote_writer_data, exception)) == false)
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Error checking create remote writer " << remote_writer_data.guid()
                                                                                    << " (" << exception.what() << ")");
                // An approved writer waiting for its crypto tokens would be matched with the data stored when
                // it was approved, without checking it again
                remove_associated_writer_nts(reader_guid, remote_writer_data.guid());
            }
        }
    }

    if (returned_value && crypto_plugin_ != nullptr && (security_attributes.is_submessage_protected ||
            security_attributes.is_payload_protected))
    {
        bool is_key_exchange = (remote_writer_data.guid().entityId
                == participant_volatile_message_secure_writer_entity_id);
        auto local_reader = reader_handles_.find(reader_guid);
        returned_value = false;

        if (local_reader != reader_handles_.end())
        {
            const bool is_local_participant = remote_participant_key == participant_->getGuid();
            if (remote_participant_crypto_handle != nullptr &&
                    (shared_secret_handle != nullptr || is_local_participant))
            {
                NilHandle nil_secret;
                const SecretHandle& secret = shared_secret_handle ? *shared_secret_handle : nil_secret;
                // A writer discovered again keeps its handle, which is the one used to protect the data sent to it
                auto associated_writer = local_reader->second.associated_writers.find(remote_writer_data.guid());
                DatawriterCryptoHandle* remote_writer_handle =
                        associated_writer != local_reader->second.associated_writers.end() ?
                        std::get<1>(associated_writer->second) :
                        crypto_plugin_->cryptokeyfactory()->register_matched_remote_datawriter(
                    *local_reader->second.reader_handle, *remote_participant_crypto_handle,
                    secret, exception);

                if (remote_writer_handle != nullptr && !remote_writer_handle->nil())
                {
                    if (is_key_exchange)
                    {
                        EPROSIMA_LOG_INFO(SECURITY,
                                "Process successful discovering local writer " << remote_writer_data.guid());
                        local_reader->second.associated_writers.emplace(remote_writer_data.guid(),
                                std::make_tuple(remote_writer_data, remote_writer_handle));
                        lock.unlock();
                        participant_->pairing_remote_writer_with_local_reader_after_security(
                            reader_guid, remote_writer_data);
                    }
                    else
                    {
                        // Check pending writer crypto messages.
                        auto pending = remote_writer_pending_messages_.find(
                            std::make_pair(remote_writer_data.guid(), reader_guid));
                        bool pairing_cause_pending_message = false;

                        if (pending != remote_writer_pending_messages_.end())
                        {
                            if (crypto_plugin_->cryptokeyexchange()->set_remote_datawriter_crypto_tokens(
                                        *local_reader->second.reader_handle,
                                        *remote_writer_handle,
                                        pending->second,
                                        exception))
                            {
                                pairing_cause_pending_message = true;
                            }
                            else
                            {
                                EPROSIMA_LOG_ERROR(SECURITY, "Cannot set remote writer crypto tokens ("
                                        << remote_writer_data.guid() << ") - (" << exception.what() << ")");
                            }

                            remote_writer_pending_messages_.erase(pending);
                        }

                        GUID_t local_writer_guid;
                        ReaderProxyData* reader_data = nullptr;

                        // Get local reader crypto tokens.
                        const uint32_t key_revision = key_revision_;
                        DatareaderCryptoTokenSeq local_reader_crypto_tokens;
                        if (crypto_plugin_->cryptokeyexchange()->create_local_datareader_crypto_tokens(
                                    local_reader_crypto_tokens,
                                    *local_reader->second.reader_handle,
                                    *remote_writer_handle,
                                    exception))
                        {
                            if (remote_participant_key == participant_->getGuid())
                            {
                                EPROSIMA_LOG_INFO(SECURITY, "Process successful discovering local writer "
                                        << remote_writer_data.guid());
                                local_reader->second.associated_writers.emplace(remote_writer_data.guid(),
                                        std::make_tuple(remote_writer_data, remote_writer_handle));

                                // Search local writer.
                                auto local_writer = writer_handles_.find(remote_writer_data.guid());

                                if (local_writer != writer_handles_.end())
                                {
                                    returned_value = true;
                                    auto remote_reader = local_writer->second.associated_readers.find(reader_guid);

                                    if (remote_reader != local_writer->second.associated_readers.end())
                                    {
                                        if (crypto_plugin_->cryptokeyexchange()->set_remote_datareader_crypto_tokens(
                                                    *local_writer->second.writer_handle,
                                                    *std::get<1>(remote_reader->second),
                                                    local_reader_crypto_tokens,
                                                    exception))
                                        {
                                            local_writer_guid = local_writer->first;
                                            reader_data = &(std::get<0>(remote_reader->second));
                                        }
                                        else
                                        {
                                            EPROSIMA_LOG_ERROR(SECURITY, "Cannot set local writer crypto tokens ("
                                                    << remote_writer_data.guid() << ") - (" << exception.what() << ")");
                                        }
                                    }
                                    else
                                    {
                                        // Store in pendings.
                                        remote_reader_pending_messages_[std::make_pair(reader_guid,
                                                local_writer->first)] = std::move(local_reader_crypto_tokens);
                                    }
                                }
                                else
                                {
                                    EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local writer ("
                                            << remote_writer_data.guid() << ") - (" << exception.what() << ")");
                                }
                            }
                            else
                            {
                                ParticipantGenericMessage message =
                                        generate_reader_crypto_token_message(remote_participant_key,
                                                remote_writer_data.guid(), reader_guid, local_reader_crypto_tokens);

                                local_reader->second.associated_writers.emplace(remote_writer_data.guid(),
                                        std::make_tuple(remote_writer_data, remote_writer_handle));
                                lock.unlock();

                                CacheChange_t* change = participant_volatile_message_secure_writer_->new_change(
                                    [&message]() -> uint32_t
                                    {
                                        uint32_t cdr_size =
                                        static_cast<uint32_t>(ParticipantGenericMessageHelper::serialized_size(
                                            message));
                                        cdr_size += (4 - (cdr_size % 4)) & (4 - 1); // Align to 4 bytes
                                        cdr_size += 4; // Encapsulation
                                        return cdr_size;
                                    }
                                    , ALIVE, InstanceHandle_t(message.destination_participant_key()));

                                if (change != nullptr)
                                {
                                    // Serialize message
                                    CDRMessage_t aux_msg(0);
                                    aux_msg.wraps = true;
                                    aux_msg.buffer = change->serializedPayload.data;
                                    aux_msg.length = change->serializedPayload.length;
                                    aux_msg.max_size = change->serializedPayload.max_size;

                                    // Serialize encapsulation
                                    CDRMessage::addOctet(&aux_msg, 0);
                                    aux_msg.msg_endian = DEFAULT_ENDIAN;
                                    change->serializedPayload.encapsulation = PL_DEFAULT_ENCAPSULATION;
                                    CDRMessage::addOctet(&aux_msg, DEFAULT_ENCAPSULATION);
                                    CDRMessage::addUInt16(&aux_msg, 0);

                                    if (CDRMessage::addParticipantGenericMessage(&aux_msg, message))
                                    {
                                        change->serializedPayload.length = aux_msg.length;

                                        // Send
                                        if (participant_volatile_message_secure_writer_history_->add_change(change))
                                        {
                                            EPROSIMA_LOG_INFO(SECURITY, "Process successful discovering remote writer "
                                                    << remote_writer_data.guid());
                                            returned_value = true;
                                        }
                                        else
                                        {
                                            participant_volatile_message_secure_writer_->release_change(change);
                                            EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot add the CacheChange_t");
                                        }
                                    }
                                    else
                                    {
                                        participant_volatile_message_secure_writer_->release_change(change);
                                        EPROSIMA_LOG_ERROR(SECURITY, "Cannot serialize ParticipantGenericMessage");
                                    }
                                }
                                else
                                {
                                    EPROSIMA_LOG_ERROR(SECURITY, "WriterHistory cannot retrieve a CacheChange_t");
                                }

                                // The revised tokens may have been sent before the ones created here
                                if (key_revision != key_revision_)
                                {
                                    resend_reader_crypto_tokens(reader_guid, remote_participant_key,
                                            remote_writer_data.guid());
                                }
                            }
                        }
                        else
                        {
                            EPROSIMA_LOG_ERROR(SECURITY, "Error generating crypto token. (" << exception.what() << ")");
                        }

                        // Here the mutex has to be unlock.
                        if (lock)
                        {
                            lock.unlock();
                        }

                        // If writer was found and setting of crypto tokens works,
                        // then tell core to match writer and reader.
                        if (local_writer_guid != GUID_t::unknown())
                        {
                            participant_->pairing_remote_reader_with_local_writer_after_security(
                                local_writer_guid, *reader_data);
                        }

                        // If reader was found and setting of crypto tokens works,
                        // then tell core to match reader and writer.
                        if (pairing_cause_pending_message)
                        {
                            participant_->pairing_remote_writer_with_local_reader_after_security(
                                reader_guid, remote_writer_data);
                        }
                    }
                }
                else
                {
                    EPROSIMA_LOG_ERROR(SECURITY,
                            "Crypto plugin fails registering remote writer " << remote_writer_data.guid()
                                                                             << " of participant "
                                                                             << remote_participant_key);
                }
            }
            else
            {
                EPROSIMA_LOG_INFO(SECURITY, "Storing remote writer << " << remote_writer_data.guid()
                                                                        << " of participant "
                                                                        << remote_participant_key << "on pendings");

                remote_writer_pending_discovery_messages_.push_back(std::make_tuple(remote_writer_data,
                        remote_participant_key, reader_guid));

                returned_value = true;
            }
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local reader " << reader_guid << std::endl);
        }
    }
    else if (returned_value)
    {
        lock.unlock();
        participant_->pairing_remote_writer_with_local_reader_after_security(
            reader_guid, remote_writer_data);
    }

    return returned_value;
}

bool SecurityManager::encode_writer_submessage(
        const CDRMessage_t& input_message,
        CDRMessage_t& output_message,
        const GUID_t& writer_guid,
        const std::vector<GUID_t>& receiving_list) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    shared_lock<shared_mutex> _(mutex_);

    if (writer_guid.entityId == participant_volatile_message_secure_writer_entity_id)
    {
        bool ret_val = false;
        if (receiving_list.size() == 1)
        {
            GUID_t participant_guid(receiving_list.at(0).guidPrefix, c_EntityId_RTPSParticipant);
            auto part = discovered_participants_.find(participant_guid);
            if (part != discovered_participants_.end())
            {
                auto pCrypto = part->second->get_participant_crypto();

                if (pCrypto)
                {
                    EndpointSecurityAttributes attr;
                    SecurityException exception;
                    PropertySeq auxProps;
                    auxProps.emplace_back(
                        Property("dds.sec.builtin_endpoint_name", "BuiltinParticipantVolatileMessageSecureWriter"));
                    auto wHandle =
                            crypto_plugin_->cryptokeyfactory()->register_local_datawriter(
                        *pCrypto, auxProps, attr, exception);
                    std::vector<std::shared_ptr<DatareaderCryptoHandle>> receiving_crypto_list;
                    if (wHandle != nullptr)
                    {
                        ret_val = crypto_plugin_->cryptotransform()->encode_datawriter_submessage(output_message,
                                        input_message, *wHandle, receiving_crypto_list, exception);
                    }
                }
            }
        }

        return ret_val;
    }

    const auto& wr_it = writer_handles_.find(writer_guid);

    if (wr_it != writer_handles_.end())
    {
        std::vector<std::shared_ptr<DatareaderCryptoHandle>> receiving_datareader_crypto_list;

        for (const auto& rd_it : receiving_list)
        {
            const auto rd_it_handle = wr_it->second.associated_readers.find(rd_it);

            if (rd_it_handle != wr_it->second.associated_readers.end())
            {
                receiving_datareader_crypto_list.emplace_back(std::get<1>(rd_it_handle->second)->shared_from_this());
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot find remote reader " << rd_it);
            }
        }

        if (receiving_datareader_crypto_list.size() > 0)
        {
            SecurityException exception;

            if (crypto_plugin_->cryptotransform()->encode_datawriter_submessage(output_message,
                    input_message,
                    *wr_it->second.writer_handle,
                    receiving_datareader_crypto_list,
                    exception))
            {
                return true;
            }
        }
    }
    else
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local writer " << writer_guid);
    }

    return false;
}

bool SecurityManager::encode_reader_submessage(
        const CDRMessage_t& input_message,
        CDRMessage_t& output_message,
        const GUID_t& reader_guid,
        const std::vector<GUID_t>& receiving_list) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    shared_lock<shared_mutex> _(mutex_);

    if (reader_guid.entityId == participant_volatile_message_secure_reader_entity_id)
    {
        bool ret_val = false;

        if (receiving_list.size() == 1)
        {
            GUID_t participant_guid(receiving_list.at(0).guidPrefix, c_EntityId_RTPSParticipant);
            auto part = discovered_participants_.find(participant_guid);
            if (part != discovered_participants_.end())
            {
                auto pCrypto = part->second->get_participant_crypto();

                if (pCrypto)
                {
                    EndpointSecurityAttributes attr;
                    SecurityException exception;
                    PropertySeq auxProps;
                    auxProps.emplace_back(
                        Property("dds.sec.builtin_endpoint_name", "BuiltinParticipantVolatileMessageSecureReader"));
                    auto rHandle =
                            crypto_plugin_->cryptokeyfactory()->register_local_datareader(
                        *pCrypto, auxProps, attr, exception);
                    std::vector<std::shared_ptr<DatawriterCryptoHandle>> receiving_crypto_list;
                    if (rHandle != nullptr)
                    {
                        ret_val = crypto_plugin_->cryptotransform()->encode_datareader_submessage(output_message,
                                        input_message, *rHandle, receiving_crypto_list, exception);
                    }
                }
            }
        }

        return ret_val;
    }

    const auto& rd_it = reader_handles_.find(reader_guid);

    if (rd_it != reader_handles_.end())
    {
        std::vector<std::shared_ptr<DatawriterCryptoHandle>> receiving_datawriter_crypto_list;

        for (const auto& wr_it : receiving_list)
        {
            const auto wr_it_handle = rd_it->second.associated_writers.find(wr_it);

            if (wr_it_handle != rd_it->second.associated_writers.end())
            {
                receiving_datawriter_crypto_list.push_back(std::get<1>(wr_it_handle->second)->shared_from_this());
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot find remote writer " << wr_it);
            }
        }

        if (receiving_datawriter_crypto_list.size() > 0)
        {
            SecurityException exception;

            if (crypto_plugin_->cryptotransform()->encode_datareader_submessage(output_message,
                    input_message,
                    *rd_it->second.reader_handle,
                    receiving_datawriter_crypto_list,
                    exception))
            {
                return true;
            }
        }
    }
    else
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local reader " << reader_guid);
    }

    return false;
}

int SecurityManager::decode_rtps_submessage(
        CDRMessage_t& message,
        CDRMessage_t& out_message,
        const GuidPrefix_t& sending_participant) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return -1;
    }

    if (message.buffer[message.pos] != SEC_PREFIX)
    {
        return 1;
    }

    if (crypto_plugin_ == nullptr)
    {
        return -1;
    }

    CDRMessage::initCDRMsg(&out_message);

    shared_lock<shared_mutex> _(mutex_);

    const GUID_t remote_participant_key(sending_participant, c_EntityId_RTPSParticipant);
    std::shared_ptr<ParticipantCryptoHandle> remote_participant_crypto_handle;

    if (remote_participant_key == participant_->getGuid())
    {
        remote_participant_crypto_handle = local_participant_crypto_handle_;
    }
    else
    {
        auto dp_it = discovered_participants_.find(remote_participant_key);

        if (dp_it != discovered_participants_.end())
        {
            remote_participant_crypto_handle = dp_it->second->get_participant_crypto();
        }
    }

    if (remote_participant_crypto_handle != nullptr)
    {
        DatawriterCryptoHandle* writer_handle = nullptr;
        DatareaderCryptoHandle* reader_handle = nullptr;
        SecureSubmessageCategory_t category = INFO_SUBMESSAGE;
        SecurityException exception;

        // encoding requires modifying the handle but it takes care of its own synchronization
        if (crypto_plugin_->cryptotransform()->preprocess_secure_submsg(&writer_handle, &reader_handle,
                category, message, *local_participant_crypto_handle_,
                *remote_participant_crypto_handle, exception))
        {
            // TODO (Ricardo) Category INFO
            if (category == DATAWRITER_SUBMESSAGE)
            {
                if (crypto_plugin_->cryptotransform()->decode_datawriter_submessage(out_message, message,
                        *reader_handle, *writer_handle, exception))
                {
                    return 0;
                }
                else
                {
                    EPROSIMA_LOG_WARNING(SECURITY, "Cannot decode writer RTPS submessage (" << exception.what() << ")");
                }
            }
            else if (category == DATAREADER_SUBMESSAGE)
            {
                if (crypto_plugin_->cryptotransform()->decode_datareader_submessage(out_message, message,
                        *writer_handle, *reader_handle, exception))
                {
                    return 0;
                }
                else
                {
                    EPROSIMA_LOG_WARNING(SECURITY, "Cannot decode reader RTPS submessage (" << exception.what() << ")");
                }
            }
        }
        else
        {
            EPROSIMA_LOG_INFO(SECURITY, "Cannot preprocess RTPS submessage (" << exception.what() << ")");
        }
    }
    else
    {
        EPROSIMA_LOG_INFO(SECURITY, "Cannot decode RTPS submessage for participant " << remote_participant_key);
    }

    return -1;
}

bool SecurityManager::encode_serialized_payload(
        const SerializedPayload_t& payload,
        SerializedPayload_t& output_payload,
        const GUID_t& writer_guid) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    shared_lock<shared_mutex> _(mutex_);

    const auto& wr_it = writer_handles_.find(writer_guid);

    if (wr_it != writer_handles_.end())
    {
        SecurityException exception;
        std::vector<uint8_t> extra_inline_qos;

        if (crypto_plugin_->cryptotransform()->encode_serialized_payload(output_payload,
                extra_inline_qos,
                payload,
                *wr_it->second.writer_handle,
                exception))
        {
            return true;
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error encoding payload failed");
        }
    }
    else
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local writer " << writer_guid);
    }

    return false;
}

bool SecurityManager::decode_serialized_payload(
        const SerializedPayload_t& secure_payload,
        SerializedPayload_t& payload,
        const GUID_t& reader_guid,
        const GUID_t& writer_guid) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (crypto_plugin_ == nullptr)
    {
        return false;
    }

    shared_lock<shared_mutex> _(mutex_);

    const auto& rd_it = reader_handles_.find(reader_guid);

    if (rd_it != reader_handles_.end())
    {
        const auto wr_it_handle = rd_it->second.associated_writers.find(writer_guid);

        if (wr_it_handle != rd_it->second.associated_writers.end())
        {
            std::vector<uint8_t> inline_qos;
            SecurityException exception;

            if (crypto_plugin_->cryptotransform()->decode_serialized_payload(payload,
                    secure_payload, inline_qos, *rd_it->second.reader_handle,
                    *std::get<1>(wr_it_handle->second), exception))
            {
                return true;
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Error decoding encoded payload (" << exception.what() << ")");
            }
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Cannot find remote writer " << writer_guid);
        }
    }
    else
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Cannot find local reader " << reader_guid);
    }

    return false;
}

bool SecurityManager::participant_authorized(
        const ParticipantProxyData& participant_data,
        const DiscoveredParticipantInfo::AuthUniquePtr& remote_participant_info,
        std::shared_ptr<SecretHandle>& shared_secret_handle)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return false;
    }

    if (local_revoked_)
    {
        return false;
    }

    EPROSIMA_LOG_INFO(SECURITY, "Authorized participant " << participant_data.m_guid);

    SecurityException exception;
    PermissionsHandle* remote_permissions = nullptr;

    if (access_plugin_ != nullptr)
    {
        PermissionsCredentialToken* credential_token = nullptr;
        if (authentication_plugin_->get_authenticated_peer_credential_token(&credential_token,
                *remote_participant_info->identity_handle_, exception))
        {
            remote_permissions =
                    access_plugin_->validate_remote_permissions(*authentication_plugin_,
                            *local_identity_handle_,
                            *local_permissions_handle_,
                            *remote_participant_info->identity_handle_,
                            participant_data.permissions_token_,
                            *credential_token, exception);

            if (remote_permissions != nullptr && !remote_permissions->nil())
            {
                if (!access_plugin_->check_remote_participant(*remote_permissions, domain_id_,
                        participant_data, exception))
                {
                    EPROSIMA_LOG_ERROR(SECURITY, "Error checking remote participant  "
                            << participant_data.m_guid << " (" << exception.what() << ").");
                    access_plugin_->return_permissions_handle(remote_permissions, exception);
                    remote_permissions = nullptr;
                }
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Error validating remote permissions for "
                        << participant_data.m_guid << " (" << exception.what() << ").");

                if (remote_permissions != nullptr)
                {
                    access_plugin_->return_permissions_handle(remote_permissions, exception);
                    remote_permissions = nullptr;
                }
            }

            authentication_plugin_->return_authenticated_peer_credential_token(credential_token,
                    exception);
        }
        else
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Not receive remote permissions of participant "
                    << participant_data.m_guid << " (" << exception.what() << ").");
        }
    }

    if (access_plugin_ == nullptr || remote_permissions != nullptr)
    {

        std::list<std::pair<ReaderProxyData, GUID_t>> temp_readers;
        std::list<std::pair<WriterProxyData, GUID_t>> temp_writers;

        if (crypto_plugin_ != nullptr)
        {
            // TODO(Ricardo) Study cryptography without sharedsecret
            if (!shared_secret_handle)
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Not shared secret for participant " << participant_data.m_guid);
                return false;
            }

            // Starts cryptography mechanism
            std::shared_ptr<ParticipantCryptoHandle> participant_crypto_handle =
                    register_and_match_crypto_endpoint(*remote_participant_info->identity_handle_,
                            *shared_secret_handle);

            // Store cryptography info
            if (participant_crypto_handle && !participant_crypto_handle->nil())
            {
                std::lock_guard<shared_mutex> _(mutex_);

                // Check there is a pending crypto message.
                auto pending = remote_participant_pending_messages_.find(participant_data.m_guid);

                if (pending != remote_participant_pending_messages_.end())
                {
                    if (!crypto_plugin_->cryptokeyexchange()->set_remote_participant_crypto_tokens(
                                *local_participant_crypto_handle_,
                                *participant_crypto_handle,
                                pending->second,
                                exception))
                    {
                        EPROSIMA_LOG_ERROR(SECURITY, "Cannot set remote participant crypto tokens ("
                                << participant_data.m_guid << ") - (" << exception.what() << ")");
                    }

                    remote_participant_pending_messages_.erase(pending);
                }

                // Search in pendings readers and writers
                auto rit = remote_reader_pending_discovery_messages_.begin();
                while (rit != remote_reader_pending_discovery_messages_.end())
                {
                    if (std::get<1>(*rit) == participant_data.m_guid)
                    {
                        temp_readers.push_back(std::make_pair(std::get<0>(*rit), std::get<2>(*rit)));
                        rit = remote_reader_pending_discovery_messages_.erase(rit);
                        continue;
                    }

                    ++rit;
                }

                auto wit = remote_writer_pending_discovery_messages_.begin();
                while (wit != remote_writer_pending_discovery_messages_.end())
                {
                    if (std::get<1>(*wit) == participant_data.m_guid)
                    {
                        temp_writers.push_back(std::make_pair(std::get<0>(*wit), std::get<2>(*wit)));
                        wit = remote_writer_pending_discovery_messages_.erase(wit);
                        continue;
                    }

                    ++wit;
                }

                auto dp_it = discovered_participants_.find(participant_data.m_guid);

                if (dp_it != discovered_participants_.end())
                {
                    dp_it->second->set_participant_crypto(participant_crypto_handle);
                    dp_it->second->set_shared_secret(shared_secret_handle);
                    dp_it->second->set_permissions_handle(remote_permissions);
                    if (remote_permissions != nullptr)
                    {
                        access_plugin_->arm_permissions_expiry(*remote_permissions);
                    }
                }
                else
                {
                    crypto_plugin_->cryptokeyfactory()->unregister_participant(participant_crypto_handle, exception);
                    EPROSIMA_LOG_ERROR(SECURITY, "Cannot find remote participant " << participant_data.m_guid);
                    return false;
                }
            }
            else
            {
                EPROSIMA_LOG_ERROR(SECURITY, "Cannot register remote participant in crypto plugin ("
                        << participant_data.m_guid << ")");
                return false;
            }

            match_builtin_key_exchange_endpoints(participant_data);
            exchange_participant_crypto(participant_crypto_handle, participant_data.m_guid);
        }
        else
        {
            {
                shared_lock<shared_mutex> _(mutex_);

                // Store shared_secret.
                auto dp_it = discovered_participants_.find(participant_data.m_guid);

                if (dp_it != discovered_participants_.end())
                {
                    dp_it->second->set_shared_secret(shared_secret_handle);
                    dp_it->second->set_permissions_handle(remote_permissions);
                    if (remote_permissions != nullptr)
                    {
                        access_plugin_->arm_permissions_expiry(*remote_permissions);
                    }
                }
            }

            match_builtin_key_exchange_endpoints(participant_data);
        }

        for (auto& remote_reader : temp_readers)
        {
            participant_->pdp()->getEDP()->pairing_reader_proxy_with_local_writer(remote_reader.second,
                    participant_data.m_guid, remote_reader.first);
        }

        for (auto& remote_writer : temp_writers)
        {
            participant_->pdp()->getEDP()->pairing_writer_proxy_with_local_reader(remote_writer.second,
                    participant_data.m_guid, remote_writer.first);
        }

        // The remote identity certificate-expiration timer is armed by the builtin
        // authentication plugin once the handshake completes. On expiry the plugin
        // notifies this SecurityManager through AuthenticationListener::on_revoke_identity.

        return true;
    }

    return false;
}

void SecurityManager::notify_participant_authorized(
        const ParticipantProxyData& participant_data)
{
    participant_->pdp()->notifyAboveRemoteEndpoints(participant_data, true);

    EPROSIMA_LOG_INFO(SECURITY, "Participant " << participant_data.m_guid << " authenticated");

    // Inform user about authenticated remote participant.
    if (participant_->getListener() != nullptr)
    {
        ParticipantAuthenticationInfo info;
        info.status = ParticipantAuthenticationInfo::AUTHORIZED_PARTICIPANT;
        info.guid = participant_data.m_guid;
        participant_->getListener()->onParticipantAuthentication(
            participant_->getUserRTPSParticipant(), std::move(info));
    }
}

uint32_t SecurityManager::calculate_extra_size_for_rtps_message() const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return 0;
    }

    if (crypto_plugin_ == nullptr)
    {
        return 0;
    }

    shared_lock<shared_mutex> _(mutex_);

    return crypto_plugin_->cryptotransform()->calculate_extra_size_for_rtps_message(
        static_cast<uint32_t>(discovered_participants_.size()));
}

uint32_t SecurityManager::calculate_extra_size_for_rtps_submessage(
        const GUID_t& writer_guid) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return 0;
    }

    if (crypto_plugin_ == nullptr)
    {
        return 0;
    }

    shared_lock<shared_mutex> _(mutex_);

    auto wr_it = writer_handles_.find(writer_guid);

    if (wr_it != writer_handles_.end())
    {
        return crypto_plugin_->cryptotransform()->calculate_extra_size_for_rtps_submessage(
            static_cast<uint32_t>(wr_it->second.associated_readers.size()));
    }
    else
    {
        EPROSIMA_LOG_INFO(SECURITY, "Not found local writer " << writer_guid);
    }

    return 0;
}

uint32_t SecurityManager::calculate_extra_size_for_encoded_payload(
        const GUID_t& writer_guid) const
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return 0;
    }

    if (crypto_plugin_ == nullptr)
    {
        return 0;
    }

    shared_lock<shared_mutex> _(mutex_);

    auto wr_it = writer_handles_.find(writer_guid);

    if (wr_it != writer_handles_.end())
    {
        return crypto_plugin_->cryptotransform()->calculate_extra_size_for_encoded_payload(
            static_cast<uint32_t>(wr_it->second.associated_readers.size()));
    }
    else
    {
        EPROSIMA_LOG_INFO(SECURITY, "Not found local writer " << writer_guid);
    }

    return 0;
}

void SecurityManager::resend_handshake_message_token(
        const GUID_t& remote_participant_key)
{
    auto sentry = is_security_manager_initialized();
    if (!sentry)
    {
        return;
    }

    shared_lock<shared_mutex> _(mutex_);

    auto dp_it = discovered_participants_.find(remote_participant_key);

    if (dp_it != discovered_participants_.end())
    {
        SecurityManager::DiscoveredParticipantInfo::AuthUniquePtr remote_participant_info = dp_it->second->get_auth();

        if (remote_participant_info)
        {
            if (remote_participant_info->handshake_requests_sent_ >= auth_handshake_props_.max_handshake_requests_)
            {
                if (remote_participant_info->auth_status_ != AUTHENTICATION_FAILED)
                {
                    SecurityException exception;
                    remote_participant_info->event_->cancel_timer();
                    remote_participant_info->auth_status_ = AUTHENTICATION_FAILED;
                    on_validation_failed(dp_it->second->participant_data(), exception);
                    if (remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
                    {
                        participant_stateless_message_writer_history_->remove_change(
                            remote_participant_info->change_sequence_number_);
                        remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();
                        // Return the handshake handle
                        if (remote_participant_info->handshake_handle_ != nullptr)
                        {
                            authentication_plugin_->return_handshake_handle(
                                remote_participant_info->handshake_handle_, exception);
                            remote_participant_info->handshake_handle_ = nullptr;
                        }
                    }
                }
            }
            else
            {
                if (remote_participant_info->change_sequence_number_ != SequenceNumber_t::unknown())
                {
                    if (remote_participant_info->auth_status_ != AUTHENTICATION_OK)
                    {
                        target_next_unauthenticated_announcement(remote_participant_info);
                    }

                    CacheChange_t* p_change = participant_stateless_message_writer_history_->remove_change_and_reuse(
                        remote_participant_info->change_sequence_number_);
                    remote_participant_info->change_sequence_number_ = SequenceNumber_t::unknown();

                    if (p_change != nullptr)
                    {
                        EPROSIMA_LOG_INFO(SECURITY, "Authentication handshake resent to participant "
                                << remote_participant_key);
                        if (participant_stateless_message_writer_history_->add_change(p_change))
                        {
                            remote_participant_info->change_sequence_number_ = p_change->sequenceNumber;
                            remote_participant_info->handshake_requests_sent_++;
                        }
                        //TODO (Ricardo) What to do if not added?
                    }
                }

                if (remote_participant_info->auth_status_ == AUTHENTICATION_WAITING_REPLY)
                {
                    // Avoid DoS attack by exponentially increasing event interval
                    auto time_ms = remote_participant_info->event_->getIntervalMilliSec();
                    remote_participant_info->event_->update_interval_millisec(
                        time_ms * auth_handshake_props_.handshake_resend_period_gain_);
                    remote_participant_info->event_->restart_timer();
                }
            }

            dp_it->second->set_auth(remote_participant_info);
        }
    }
}

void SecurityManager::on_validation_failed(
        const ParticipantProxyData& participant_data,
        const SecurityException& exception) const
{
    if (participant_->security_attributes().allow_unauthenticated_participants)
    {
        participant_->pdp()->notifyAboveRemoteEndpoints(participant_data, false);
    }

    if (strlen(exception.what()) > 0)
    {
        EPROSIMA_LOG_ERROR(SECURITY_AUTHENTICATION, exception.what());
    }

    EPROSIMA_LOG_INFO(SECURITY, "Authentication failed for participant "
            << participant_data.m_guid);

    // Inform user about authenticated remote participant.
    if (participant_->getListener() != nullptr)
    {
        ParticipantAuthenticationInfo info;
        info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
        info.guid = participant_data.m_guid;
        participant_->getListener()->onParticipantAuthentication(
            participant_->getUserRTPSParticipant(), std::move(info));
    }
}

bool SecurityManager::on_revoke_identity(
        Authentication& plugin,
        const IdentityHandle& handle,
        SecurityException& exception)
{
    const bool is_local = (local_identity_handle_ != nullptr && &handle == local_identity_handle_);

    if (is_local)
    {
        EPROSIMA_LOG_WARNING(SECURITY,
                "Local identity certificate has expired. Participant is no longer authorized.");

        return revoke_local_participant(exception);
    }

    GUID_t revoked_guid = plugin.get_participant_guid(handle);

    if (revoked_guid == GUID_t::unknown())
    {
        EPROSIMA_LOG_ERROR(SECURITY, "on_revoke_identity: cannot resolve GUID from handle.");
        exception = SecurityException("Cannot resolve participant GUID from revoked handle");
        return false;
    }

    return revoke_remote_participant(revoked_guid, exception);
}

bool SecurityManager::on_revoke_permissions(
        AccessControl& /*plugin*/,
        const PermissionsHandle& handle,
        SecurityException& exception)
{
    const bool is_local = (local_permissions_handle_ != nullptr && &handle == local_permissions_handle_);

    if (is_local)
    {
        EPROSIMA_LOG_WARNING(SECURITY,
                "Local permissions grant has expired. Participant is no longer authorized.");

        return revoke_local_participant(exception);
    }

    GUID_t revoked_guid = GUID_t::unknown();
    {
        shared_lock<shared_mutex> sl(mutex_);
        for (auto& dp_it : discovered_participants_)
        {
            if (dp_it.second->get_permissions_handle() == &handle)
            {
                revoked_guid = dp_it.first;
                break;
            }
        }
    }

    if (revoked_guid == GUID_t::unknown())
    {
        return true;
    }

    return revoke_remote_participant(revoked_guid, exception);
}

bool SecurityManager::revoke_local_participant(
        SecurityException& exception)
{
    if (local_revoked_.exchange(true))
    {
        return true;
    }

    std::vector<GUID_t> remote_guids;
    {
        shared_lock<shared_mutex> sl(mutex_);
        remote_guids.reserve(discovered_participants_.size());
        for (auto& dp_it : discovered_participants_)
        {
            remote_guids.push_back(dp_it.first);
        }
    }

    bool teardown_ok = true;
    for (const GUID_t& remote_guid : remote_guids)
    {
        std::unique_ptr<ParticipantProxyData> proxy_snapshot;
        {
            shared_lock<shared_mutex> sl(mutex_);
            auto dp_it = discovered_participants_.find(remote_guid);
            if (dp_it != discovered_participants_.end())
            {
                proxy_snapshot = dp_it->second->copy_participant_data();
            }
        }
        if (proxy_snapshot)
        {
            unmatch_builtin_endpoints(*proxy_snapshot);

            auto* edp = participant_->pdp()->getEDP();
            if (edp != nullptr)
            {
                std::vector<GUID_t> remote_readers, remote_writers;
                {
                    shared_lock<shared_mutex> sl(mutex_);
                    for (auto& wh : writer_handles_)
                    {
                        for (auto& ar : wh.second.associated_readers)
                        {
                            if (ar.first.guidPrefix == remote_guid.guidPrefix)
                            {
                                remote_readers.push_back(ar.first);
                            }
                        }
                    }
                    for (auto& rh : reader_handles_)
                    {
                        for (auto& aw : rh.second.associated_writers)
                        {
                            if (aw.first.guidPrefix == remote_guid.guidPrefix)
                            {
                                remote_writers.push_back(aw.first);
                            }
                        }
                    }
                }
                for (const GUID_t& reader_guid : remote_readers)
                {
                    edp->unpairReaderProxy(remote_guid, reader_guid);
                }
                for (const GUID_t& writer_guid : remote_writers)
                {
                    edp->unpairWriterProxy(remote_guid, writer_guid, false);
                }

                // Builtin discovery endpoints too, while their crypto is still registered
                edp->removeRemoteEndpoints(proxy_snapshot.get());
            }

            auto* wlp = participant_->wlp();
            if (wlp != nullptr)
            {
                wlp->removeRemoteEndpoints(proxy_snapshot.get());
            }

            participant_->pdp()->removeRemoteEndpoints(proxy_snapshot.get());
        }

        SecurityException remote_exception;
        if (!remove_participant_unlocked(remote_guid, remote_exception))
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Error tearing down remote " << remote_guid
                                                                      << " during local expiry: "
                                                                      << remote_exception.what());
            if (teardown_ok)
            {
                // Preserve the first failure as the primary exception.
                exception = remote_exception;
                teardown_ok = false;
            }
        }
    }

    // Local handles are kept until destroy, other threads may still be using them
    {
        std::lock_guard<shared_mutex> _(mutex_);

        writer_handles_.clear();
        reader_handles_.clear();
    }

    if (participant_->getListener() != nullptr)
    {
        {
            ParticipantAuthenticationInfo info;
            info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
            info.guid = participant_->getGuid();
            participant_->getListener()->onParticipantAuthentication(
                participant_->getUserRTPSParticipant(), std::move(info));
        }

        for (const GUID_t& remote_guid : remote_guids)
        {
            ParticipantAuthenticationInfo info;
            info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
            info.guid = remote_guid;
            participant_->getListener()->onParticipantAuthentication(
                participant_->getUserRTPSParticipant(), std::move(info));
        }
    }

    if (!teardown_ok)
    {
        return false;
    }

    return true;
}

bool SecurityManager::revoke_remote_participant(
        const GUID_t& remote_guid,
        SecurityException& exception)
{
    {
        shared_lock<shared_mutex> sl(mutex_);
        if (discovered_participants_.find(remote_guid) == discovered_participants_.end())
        {
            return true;
        }
    }

    EPROSIMA_LOG_WARNING(SECURITY, "Remote participant " << remote_guid
                                                         << " revoked. Terminating communications.");

    {
        std::unique_ptr<ParticipantProxyData> proxy_snapshot;
        {
            shared_lock<shared_mutex> sl(mutex_);
            auto dp_it = discovered_participants_.find(remote_guid);
            if (dp_it != discovered_participants_.end())
            {
                proxy_snapshot = dp_it->second->copy_participant_data();
            }
        }
        if (proxy_snapshot)
        {
            unmatch_builtin_endpoints(*proxy_snapshot);

            auto* edp = participant_->pdp()->getEDP();
            if (edp != nullptr)
            {
                std::vector<GUID_t> remote_readers, remote_writers;
                {
                    shared_lock<shared_mutex> sl(mutex_);
                    for (auto& wh : writer_handles_)
                    {
                        for (auto& ar : wh.second.associated_readers)
                        {
                            if (ar.first.guidPrefix == remote_guid.guidPrefix)
                            {
                                remote_readers.push_back(ar.first);
                            }
                        }
                    }
                    for (auto& rh : reader_handles_)
                    {
                        for (auto& aw : rh.second.associated_writers)
                        {
                            if (aw.first.guidPrefix == remote_guid.guidPrefix)
                            {
                                remote_writers.push_back(aw.first);
                            }
                        }
                    }
                }
                for (const GUID_t& reader_guid : remote_readers)
                {
                    edp->unpairReaderProxy(remote_guid, reader_guid);
                }
                for (const GUID_t& writer_guid : remote_writers)
                {
                    edp->unpairWriterProxy(remote_guid, writer_guid, false);
                }

                // Builtin discovery endpoints too, while their crypto is still registered
                edp->removeRemoteEndpoints(proxy_snapshot.get());
            }

            auto* wlp = participant_->wlp();
            if (wlp != nullptr)
            {
                wlp->removeRemoteEndpoints(proxy_snapshot.get());
            }

            participant_->pdp()->removeRemoteEndpoints(proxy_snapshot.get());
        }
    }

    SecurityException teardown_exception;
    const bool teardown_ok = remove_participant_unlocked(remote_guid, teardown_exception);
    if (!teardown_ok)
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Teardown errors while revoking participant " << remote_guid
                                                                                   << ": "
                                                                                   << teardown_exception.what());

        exception = teardown_exception;
    }

    if (participant_->getListener() != nullptr)
    {
        ParticipantAuthenticationInfo info;
        info.status = ParticipantAuthenticationInfo::UNAUTHORIZED_PARTICIPANT;
        info.guid = remote_guid;
        participant_->getListener()->onParticipantAuthentication(
            participant_->getUserRTPSParticipant(), std::move(info));
    }

    if (crypto_plugin_ == nullptr || local_participant_crypto_handle_ == nullptr)
    {
        return teardown_ok;
    }

    SecurityException rekey_exception;
    if (!crypto_plugin_->cryptokeyfactory()->regenerate_local_participant_key(
                *local_participant_crypto_handle_, rekey_exception))
    {
        EPROSIMA_LOG_ERROR(SECURITY, "Failed to regenerate local participant key: "
                << rekey_exception.what());
        exception = rekey_exception;
        return false;
    }

    // Tokens created before this point have to be sent again
    ++key_revision_;

    bool redistribution_ok = true;
    {
        shared_lock<shared_mutex> sl(mutex_);
        for (auto& dp_it : discovered_participants_)
        {
            if (dp_it.first == remote_guid)
            {
                continue;
            }
            std::shared_ptr<ParticipantCryptoHandle> remote_crypto =
                    dp_it.second->get_participant_crypto();
            if (remote_crypto == nullptr)
            {
                continue;
            }

            if (!exchange_participant_crypto(remote_crypto, dp_it.first))
            {
                EPROSIMA_LOG_ERROR(SECURITY,
                        "Failed to send revised key material to " << dp_it.first);
                redistribution_ok = false;
            }
        }
    }

    if (!redistribution_ok)
    {
        exception = SecurityException("Key material redistribution failed for one or more remaining participants");
    }

    struct WriterEntry
    {
        GUID_t local_writer_guid;
        std::shared_ptr<DatawriterCryptoHandle> writer_handle;
        GUID_t remote_participant_guid;
        GUID_t remote_reader_guid;
        std::shared_ptr<DatareaderCryptoHandle> reader_handle;
    };
    struct ReaderEntry
    {
        GUID_t local_reader_guid;
        std::shared_ptr<DatareaderCryptoHandle> reader_handle;
        GUID_t remote_participant_guid;
        GUID_t remote_writer_guid;
        std::shared_ptr<DatawriterCryptoHandle> writer_handle;
    };

    std::vector<WriterEntry> writer_entries;
    std::vector<ReaderEntry> reader_entries;

    {
        shared_lock<shared_mutex> sl(mutex_);

        for (auto& wr_it : writer_handles_)
        {
            for (auto& rd_it : wr_it.second.associated_readers)
            {
                if (rd_it.first.guidPrefix == remote_guid.guidPrefix)
                {
                    continue;
                }

                GUID_t remote_participant_guid(rd_it.first.guidPrefix, c_EntityId_RTPSParticipant);
                if (remote_participant_guid != participant_->getGuid())
                {
                    auto dp_it = discovered_participants_.find(remote_participant_guid);
                    if (dp_it == discovered_participants_.end())
                    {
                        continue;
                    }
                    if (!dp_it->second->get_participant_crypto())
                    {
                        continue;
                    }
                }

                writer_entries.push_back({wr_it.first,
                                          wr_it.second.writer_handle->shared_from_this(),
                                          remote_participant_guid,
                                          rd_it.first,
                                          std::get<1>(rd_it.second)->shared_from_this()});
            }
        }

        for (auto& rr_it : reader_handles_)
        {
            for (auto& wr_it : rr_it.second.associated_writers)
            {
                if (wr_it.first.guidPrefix == remote_guid.guidPrefix)
                {
                    continue;
                }
                GUID_t remote_participant_guid(wr_it.first.guidPrefix, c_EntityId_RTPSParticipant);
                if (remote_participant_guid != participant_->getGuid())
                {
                    auto dp_it = discovered_participants_.find(remote_participant_guid);
                    if (dp_it == discovered_participants_.end())
                    {
                        continue;
                    }
                    if (!dp_it->second->get_participant_crypto())
                    {
                        continue;
                    }
                }

                reader_entries.push_back({rr_it.first,
                                          rr_it.second.reader_handle->shared_from_this(),
                                          remote_participant_guid,
                                          wr_it.first,
                                          std::get<1>(wr_it.second)->shared_from_this()});
            }
        }
    }

    for (auto& e : writer_entries)
    {
        if (!exchange_writer_endpoint_crypto(e.local_writer_guid, *e.writer_handle,
                e.remote_participant_guid, e.remote_reader_guid, *e.reader_handle))
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Failed to send writer endpoint token to reader "
                    << e.remote_reader_guid);
            redistribution_ok = false;
        }
    }

    for (auto& e : reader_entries)
    {
        if (!exchange_reader_endpoint_crypto(e.local_reader_guid, *e.reader_handle,
                e.remote_participant_guid, e.remote_writer_guid, *e.writer_handle))
        {
            EPROSIMA_LOG_ERROR(SECURITY, "Failed to send reader endpoint token to writer "
                    << e.remote_writer_guid);
            redistribution_ok = false;
        }
    }

    if (!redistribution_ok)
    {
        exception = SecurityException("Endpoint key material redistribution failed for one or more associations");
        return false;
    }

    return teardown_ok;
}

SecurityManager::AuthenticationHandshakeProperties::AuthenticationHandshakeProperties()
    : max_handshake_requests_(10)
    , initial_handshake_resend_period_ms_(125)
    , handshake_resend_period_gain_(1.5)
{

}

void SecurityManager::AuthenticationHandshakeProperties::parse_from_property_policy(
        const PropertyPolicy& auth_handshake_properties)
{
    const Property* const max_handshake_requests =
            PropertyPolicyHelper::get_property(auth_handshake_properties, "max_handshake_requests");

    if (max_handshake_requests != nullptr)
    {
        max_handshake_requests_ = (int32_t)PropertyParser::as_int(
            *max_handshake_requests,
            false, 0,
            true, 1,
            SecurityException("Error parsing max_handshake_requests property value."));
    }

    const Property* const initial_handshake_resend_period =
            PropertyPolicyHelper::get_property(auth_handshake_properties, "initial_handshake_resend_period");

    if (initial_handshake_resend_period != nullptr)
    {
        initial_handshake_resend_period_ms_ = (int32_t)PropertyParser::as_int(
            *initial_handshake_resend_period,
            false, 0,
            true, 1,
            SecurityException("Error parsing initial_handshake_resend_period property value."));
    }

    const Property* const handshake_resend_period_gain =
            PropertyPolicyHelper::get_property(auth_handshake_properties, "handshake_resend_period_gain");

    if (handshake_resend_period_gain != nullptr)
    {
        handshake_resend_period_gain_ = PropertyParser::as_double(
            *handshake_resend_period_gain,
            false, 0.0,
            true, 1.0,
            SecurityException("Error parsing handshake_resend_period_gain property value."));
    }
}

std::chrono::milliseconds SecurityManager::AuthenticationHandshakeProperties::max_handshake_duration() const
{
    // Each resend period is the previous one multiplied by the gain, starting with the initial period times the gain
    double periods = max_handshake_requests_;
    if (handshake_resend_period_gain_ > 1.0)
    {
        periods = handshake_resend_period_gain_ *
                (std::pow(handshake_resend_period_gain_, max_handshake_requests_) - 1.0) /
                (handshake_resend_period_gain_ - 1.0);
    }

    return std::chrono::milliseconds(static_cast<std::int64_t>(initial_handshake_resend_period_ms_ * periods));
}

bool SecurityManager::DiscoveredParticipantInfo::check_guid_comes_from(
        Authentication* const auth_plugin,
        const GUID_t& adjusted,
        const GUID_t& original)
{
    bool ret = false;
    if (auth_plugin != nullptr)
    {
        std::lock_guard<std::mutex> g(mtx_);

        if (nullptr != auth_ && AuthenticationStatus::AUTHENTICATION_OK == auth_->auth_status_)
        {
            ret = auth_plugin->check_guid_comes_from(auth_->identity_handle_, adjusted, original);
        }
    }
    return ret;
}

void SecurityManager::onWriterChangeReceivedByAll(
        RTPSWriter* writer,
        CacheChange_t* change)
{
    static_cast<void>(writer);
    assert(writer == participant_volatile_message_secure_writer_);

    if (nullptr != participant_volatile_message_secure_writer_history_)
    {
        participant_volatile_message_secure_writer_history_->remove_change(change);
    }
}

bool SecurityManager::is_relevant(
        const CacheChange_t& change,
        const GUID_t& reader_guid) const
{
    const GUID_t destination = iHandle2GUID(change.instanceHandle);
    return destination == GUID_t::unknown() || destination.guidPrefix == reader_guid.guidPrefix;
}
