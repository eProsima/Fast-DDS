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

/*!
 * @file AESGCMGMAC_KeyFactory.cpp
 */

#include <openssl/opensslv.h>

#if OPENSSL_VERSION_NUMBER >= 0x10100000L
#define IS_OPENSSL_1_1 1
#else
#define IS_OPENSSL_1_1 0
#endif // if OPENSSL_VERSION_NUMBER >= 0x10100000L

#include <openssl/conf.h>
#include <openssl/evp.h>
#include <openssl/err.h>
#include <fastdds/dds/log/Log.hpp>

#include <algorithm>
#include <cassert>
#include <deque>
#include <string.h>

#include <security/cryptography/AESGCMGMAC_KeyFactory.h>

// Solve error with Win32 macro
#ifdef WIN32
#undef max
#endif // ifdef WIN32

// discarding return value of function with 'nodiscard' attribute
#if defined(_MSC_VER)
#   pragma warning(disable : 4834)
#endif // if defined(_MSC_VER)

static bool create_kx_key(
        std::array<uint8_t, 32>& out_data,
        const std::vector<uint8_t>* first_data,
        const char* cookie,
        const std::vector<uint8_t>* second_data,
        const std::vector<uint8_t>* shared_secret)
{
    uint8_t tmp_data[32 + 16 + 32];
    uint8_t sha256[32];

    out_data.fill(0);

    memcpy(tmp_data, first_data->data(), 32);
    memcpy(&tmp_data[32], cookie, 16);
    memcpy(&tmp_data[32 + 16], second_data->data(), 32);

    if (!EVP_Digest(tmp_data, 32 + 16 + 32, sha256, nullptr, EVP_sha256(), nullptr))
    {
        return false;
    }

    //The result of p_master_salt is now the key to perform an HMACsha256 of the shared secret
    EVP_PKEY* key = EVP_PKEY_new_mac_key(EVP_PKEY_HMAC, nullptr, sha256, 32);
    EVP_MD_CTX* ctx =
#if IS_OPENSSL_1_1
            EVP_MD_CTX_new();
#else
            (EVP_MD_CTX*)malloc(sizeof(EVP_MD_CTX));
#endif // if IS_OPENSSL_1_1
    EVP_MD_CTX_init(ctx);
    EVP_DigestSignInit(ctx, nullptr, EVP_sha256(), nullptr, key);
    EVP_DigestSignUpdate(ctx, shared_secret->data(), shared_secret->size());
    size_t length = 0;
    EVP_DigestSignFinal(ctx, nullptr, &length);
    if (length > 32)
    {
        EVP_PKEY_free(key);
#if IS_OPENSSL_1_1
        EVP_MD_CTX_free(ctx);
#else
        EVP_MD_CTX_cleanup(ctx);
        free(ctx);
#endif // if IS_OPENSSL_1_1
        return false;
    }
    EVP_DigestSignFinal(ctx, out_data.data(), &length);
    EVP_PKEY_free(key);
#if IS_OPENSSL_1_1
    EVP_MD_CTX_free(ctx);
#else
    EVP_MD_CTX_cleanup(ctx);
    free(ctx);
#endif // if IS_OPENSSL_1_1

    return true;
}

namespace eprosima {
namespace fastdds {
namespace rtps {

using namespace security;

ParticipantCryptoHandleDeleter::ParticipantCryptoHandleDeleter(
        AESGCMGMAC_KeyFactory& factory)
{
    // TODO: promote to weak_from_this on C++17
    factory_ = std::weak_ptr<AESGCMGMAC_KeyFactory>(factory.shared_from_this());
}

void ParticipantCryptoHandleDeleter::operator ()(
        AESGCMGMAC_ParticipantCryptoHandle* pk)
{
    if (nullptr == pk)
    {
        return;
    }

    // If the handle survives its factory something is terribly wrong
    assert(!factory_.expired());

    // Dummy exception if none provided
    SecurityException exception;
    if (nullptr == (*pk)->exception_)
    {
        (*pk)->exception_ = &exception;
    }

    factory_.lock()->release_participant(*pk);
}

AESGCMGMAC_KeyFactory::AESGCMGMAC_KeyFactory()
{
}

std::shared_ptr<ParticipantCryptoHandle> AESGCMGMAC_KeyFactory::register_local_participant(
        const IdentityHandle& /*participant_identity*/,
        const PermissionsHandle& /*participant_permissions*/,
        const PropertySeq& participant_properties,
        const ParticipantSecurityAttributes& participant_security_attributes,
        SecurityException& exception)
{
    // Create ParticipantCryptoHandle, fill deleter and Participant KeyMaterial and return it
    std::shared_ptr<AESGCMGMAC_ParticipantCryptoHandle> PCrypto;

    // generate the and populate the handle
    {
        auto ih = new AESGCMGMAC_ParticipantCryptoHandle();
        PCrypto = std::shared_ptr<AESGCMGMAC_ParticipantCryptoHandle>(ih, ParticipantCryptoHandleDeleter(*this));
    }

    auto plugin_attrs = participant_security_attributes.plugin_participant_attributes;
    (*PCrypto)->ParticipantPluginAttributes = plugin_attrs;

    //Fill ParticipantKeyMaterial - This will be used to cipher full rpts messages
    //Default to AES128 if the user does not specify otherwise (GCM / GMAC depending of RTPS protection kind)
    bool is_rtps_encrypted = (plugin_attrs & PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ENCRYPTED) != 0;
    bool is_origin_auth =
            (plugin_attrs & PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED) != 0;
    bool use_256_bits = true;
    uint64_t maxblockspersession = 32; //Default to key update every 32 usages if the user does not specify otherwise
    if (!participant_properties.empty())
    {
        for (auto it = participant_properties.begin(); it != participant_properties.end(); ++it)
        {
            if ((it)->name().compare("dds.sec.crypto.keysize") == 0)
            {
                if (it->value().compare("128") == 0)
                {
                    use_256_bits = false;
                }
            }
            if ((it)->name().compare("dds.sec.crypto.maxblockspersession") == 0)
            {
                try
                {
                    int tmp = std::stoi((it)->value());
                    if (tmp > 0)
                    {
                        maxblockspersession = tmp;
                    }
                }
                catch (const std::exception&)
                {
                }
            }
        }//endfor
    }//endif

    if (!generate_random_bytes(reinterpret_cast<uint8_t*>(&(*PCrypto)->Session.session_id), sizeof(uint32_t),
            exception) ||
            !create_key((*PCrypto)->ParticipantKeyMaterial, is_rtps_encrypted, use_256_bits, exception))
    {
        return nullptr;
    }

    //Set values related to key update policy
    (*PCrypto)->max_blocks_per_session = maxblockspersession;
    (*PCrypto)->Session.session_block_counter = maxblockspersession + 1; //Set to update upon first usage

    // Fill data to use with ourselves.
    KeyMaterial_AES_GCM_GMAC buffer;  //Buffer = Participant2ParticipantKeyMaterial

    //These values must match the ones in ParticipantKeymaterial
    buffer.transformation_kind = (*PCrypto)->ParticipantKeyMaterial.transformation_kind;
    buffer.master_salt = (*PCrypto)->ParticipantKeyMaterial.master_salt;
    buffer.master_sender_key = (*PCrypto)->ParticipantKeyMaterial.master_sender_key;
    buffer.sender_key_id = (*PCrypto)->ParticipantKeyMaterial.sender_key_id;
    if (is_origin_auth)
    {
        buffer.receiver_specific_key_id = (*PCrypto)->ParticipantKeyMaterial.sender_key_id;
        buffer.master_receiver_specific_key = (*PCrypto)->ParticipantKeyMaterial.master_sender_key;
    }
    else
    {
        buffer.receiver_specific_key_id = c_transformKeyIdZero;
        buffer.master_receiver_specific_key.fill(0);
    }

    (*PCrypto)->Participant2ParticipantKeyMaterial.push_back(buffer);
    (*PCrypto)->RemoteParticipant2ParticipantKeyMaterial.push_back(buffer);
    (*PCrypto)->Participant2ParticipantKxKeyMaterial.push_back(buffer);

    return std::static_pointer_cast<ParticipantCryptoHandle>(PCrypto);
}

std::shared_ptr<ParticipantCryptoHandle> AESGCMGMAC_KeyFactory::register_matched_remote_participant(
        const ParticipantCryptoHandle& local_participant_crypto_handle,
        const IdentityHandle& /*remote_participant_identity*/,
        const PermissionsHandle& /*remote_participant_permissions*/,
        const SecretHandle& shared_secret,
        SecurityException& exception)
{
    //Extract information from the handshake. It will be needed in order to compute KeyMaterials
    const std::vector<uint8_t>* challenge_1 = SharedSecretHelper::find_data_value(shared_secret, "Challenge1");
    const std::vector<uint8_t>* shared_secret_ss = SharedSecretHelper::find_data_value(shared_secret, "SharedSecret");
    const std::vector<uint8_t>* challenge_2 = SharedSecretHelper::find_data_value(shared_secret, "Challenge2");
    if ((challenge_1 == nullptr) || (shared_secret_ss == nullptr) || (challenge_2 == nullptr))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed SharedSecretHandle");
        exception = SecurityException("Unable to read SharedSecret and Challenges");
        return nullptr;
    }

    // Create Participant2ParticipantKeyMaterial (Based on local ParticipantKeyMaterial) and
    // ParticipantKxKeyMaterial (based on the SharedSecret)
    // Put both elements in the local and remote ParticipantCryptoHandle

    const AESGCMGMAC_ParticipantCryptoHandle& local_participant_handle =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(local_participant_crypto_handle);

    auto plugin_attrs = local_participant_handle->ParticipantPluginAttributes;
    bool is_origin_auth =
            (plugin_attrs & PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED) != 0;

    // The local key may be revised by other threads
    KeyMaterial_AES_GCM_GMAC local_key;
    uint32_t local_session_id = 0;
    {
        std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(local_participant_handle->mutex_));
        local_key = local_participant_handle->ParticipantKeyMaterial;
        local_session_id = local_participant_handle->Session.session_id;
    }

    // Remote Participant CryptoHandle, to be returned at the end of the function
    std::shared_ptr<AESGCMGMAC_ParticipantCryptoHandle> RPCrypto;

    // generate the and populate the handle
    {
        auto ih = new AESGCMGMAC_ParticipantCryptoHandle();
        RPCrypto = std::shared_ptr<AESGCMGMAC_ParticipantCryptoHandle>(ih, ParticipantCryptoHandleDeleter(*this));
    }

    (*RPCrypto)->ParticipantPluginAttributes = plugin_attrs;

    /*Fill values for Participant2ParticipantKeyMaterial - Used to encrypt outgoing data */
    {
        //scope for temp var buffer
        KeyMaterial_AES_GCM_GMAC buffer;  //Buffer = Participant2ParticipantKeyMaterial

        //These values must match the ones in ParticipantKeymaterial
        buffer.transformation_kind = local_key.transformation_kind;
        buffer.master_salt = local_key.master_salt;
        buffer.master_sender_key = local_key.master_sender_key;
        buffer.sender_key_id = local_key.sender_key_id;
        //Generation of remainder values (Remote specific key)
        buffer.master_receiver_specific_key.fill(0);
        buffer.receiver_specific_key_id = c_transformKeyIdZero;
        if (is_origin_auth && !create_receiver_specific_key(buffer, 32, exception))
        {
            return nullptr;
        }
        //Attach to both local and remote CryptoHandles
        (*RPCrypto)->Participant2ParticipantKeyMaterial.push_back(buffer);
    }

    /*Fill values for Participant2ParticipantKxKeyMaterial - Used to encrypt CryptoTokens (exchange of key info) */
    {
        //scope for temp var buffer
        KeyMaterial_AES_GCM_GMAC buffer; //Buffer = Participant2ParticipantKxKeyMaterial

        buffer.transformation_kind = c_transfrom_kind_aes256_gcm;
        buffer.sender_key_id.fill(0);
        buffer.receiver_specific_key_id.fill(0);
        buffer.master_receiver_specific_key.fill(0);

        if (!create_kx_key(buffer.master_salt, challenge_1, "keyexchange salt", challenge_2, shared_secret_ss))
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Error generating the keys to perform token transaction");
            exception = SecurityException("Encountered an error while creating KxKeyMaterials");
            return std::shared_ptr<ParticipantCryptoHandle>();
        }

        if (!create_kx_key(buffer.master_sender_key, challenge_2, "key exchange key", challenge_1, shared_secret_ss))
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Error generating the keys to perform token transaction");
            exception = SecurityException("Encountered an error while creating KxKeyMaterials");
            return std::shared_ptr<ParticipantCryptoHandle>();
        }


        (*RPCrypto)->max_blocks_per_session = local_participant_handle->max_blocks_per_session;
        (*RPCrypto)->Session.session_block_counter = local_participant_handle->max_blocks_per_session + 1;
        (*RPCrypto)->Session.session_id = (std::numeric_limits<uint32_t>::max)();
        if ((*RPCrypto)->Session.session_id == local_session_id)
        {
            (*RPCrypto)->Session.session_id -= 1;
        }

        //Attack to PartipantCryptoHandles - both local and remote
        (*RPCrypto)->Participant2ParticipantKxKeyMaterial.push_back(buffer);

        // Create builtin key exchange writer handle
        auto wHandle = std::dynamic_pointer_cast<AESGCMGMAC_WriterCryptoHandle>(get_datawriter_handle());
        (*wHandle)->EndpointPluginAttributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED;
        (*wHandle)->Participant_master_key_id = c_transformKeyIdZero;
        (*wHandle)->Parent_participant = std::weak_ptr<ParticipantCryptoHandle>(RPCrypto);
        (*wHandle)->EntityKeyMaterial.push_back(buffer);
        (*wHandle)->Entity2RemoteKeyMaterial.push_back(buffer);
        (*wHandle)->Remote2EntityKeyMaterial.push_back(buffer);
        (*wHandle)->Sessions[0].session_id = (*RPCrypto)->Session.session_id;
        (*wHandle)->max_blocks_per_session = (*RPCrypto)->max_blocks_per_session;
        (*wHandle)->Sessions[0].session_block_counter = (*RPCrypto)->Session.session_block_counter;
        (*RPCrypto)->Writers.push_back(wHandle);

        // Create builtin key exchange reader handle
        auto rHandle = std::dynamic_pointer_cast<AESGCMGMAC_ReaderCryptoHandle>(get_datareader_handle());
        (*rHandle)->EndpointPluginAttributes = PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED;
        (*rHandle)->Participant_master_key_id = c_transformKeyIdZero;
        (*rHandle)->Parent_participant = std::weak_ptr<ParticipantCryptoHandle>(RPCrypto);
        (*rHandle)->EntityKeyMaterial.push_back(buffer);
        (*rHandle)->Entity2RemoteKeyMaterial.push_back(buffer);
        (*rHandle)->Remote2EntityKeyMaterial.push_back(buffer);
        (*rHandle)->Sessions[0].session_id = (*RPCrypto)->Session.session_id;
        (*rHandle)->max_blocks_per_session = (*RPCrypto)->max_blocks_per_session;
        (*rHandle)->Sessions[0].session_block_counter = (*RPCrypto)->Session.session_block_counter;
        (*RPCrypto)->Readers.push_back(rHandle);
    }

    return std::static_pointer_cast<ParticipantCryptoHandle>(RPCrypto);
}

DatawriterCryptoHandle* AESGCMGMAC_KeyFactory::register_local_datawriter(
        ParticipantCryptoHandle& participant_crypto,
        const PropertySeq& datawriter_prop,
        const EndpointSecurityAttributes& datawriter_security_properties,
        SecurityException& exception)
{
    AESGCMGMAC_ParticipantCryptoHandle& participant_handle =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(participant_crypto);

    if (participant_handle.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid ParticipantCryptoHandle");
        return nullptr;
    }

    auto plugin_attrs = datawriter_security_properties.plugin_endpoint_attributes;
    bool is_sub_encrypted = (plugin_attrs & PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED) != 0;
    bool is_payload_encrypted = (plugin_attrs & PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_PAYLOAD_ENCRYPTED) != 0;
    bool use_256_bits = true;
    bool use_kx_keys = false;
    uint64_t maxblockspersession = 32; //Default to key update every 32 usages
    if (!datawriter_prop.empty())
    {
        for (auto it = datawriter_prop.begin(); it != datawriter_prop.end(); ++it)
        {
            if (it->name().compare("dds.sec.crypto.keysize") == 0)
            {
                if (it->value().compare("128") == 0)
                {
                    use_256_bits = false;
                }
            }
            else if (it->name().compare("dds.sec.crypto.maxblockspersession") == 0)
            {
                try
                {
                    int tmp = std::stoi((it)->value());
                    if (tmp > 0)
                    {
                        maxblockspersession = tmp;
                    }
                }
                catch (const std::exception&)
                {
                }
            }
            else if (it->name().compare("dds.sec.builtin_endpoint_name") == 0)
            {
                if (it->value().compare("BuiltinParticipantVolatileMessageSecureWriter") == 0)
                {
                    use_kx_keys = true;
                }
            }
        }//endfor
    }//endif

    if (use_kx_keys)
    {
        return participant_handle->Writers.at(0).get();
    }

    //Create ParticipantCryptoHandle, fill Participant KeyMaterial and return it
    auto WCrypto = std::dynamic_pointer_cast<AESGCMGMAC_WriterCryptoHandle>(get_datawriter_handle());
    (*WCrypto)->EndpointPluginAttributes = plugin_attrs;

    auto session = &(*WCrypto)->Sessions[0];

    if (datawriter_security_properties.is_submessage_protected)
    {
        KeyMaterial_AES_GCM_GMAC buffer;
        if (!generate_random_bytes(reinterpret_cast<uint8_t*>(&session->session_id), sizeof(uint32_t), exception) ||
                !create_key(buffer, is_sub_encrypted, use_256_bits, exception))
        {
            return nullptr;
        }
        (*WCrypto)->EntityKeyMaterial.push_back(buffer);
        session->session_block_counter = maxblockspersession + 1; //Set to update upon first usage
        session++;
    }

    if (datawriter_security_properties.is_payload_protected)
    {
        // TODO: let user decide on key reuse
        if (!datawriter_security_properties.is_submessage_protected ||
                (is_payload_encrypted != is_sub_encrypted))
        {
            KeyMaterial_AES_GCM_GMAC buffer;
            if (!generate_random_bytes(reinterpret_cast<uint8_t*>(&session->session_id), sizeof(uint32_t), exception) ||
                    !create_key(buffer, is_payload_encrypted, use_256_bits, exception))
            {
                for (const KeyMaterial_AES_GCM_GMAC& key : (*WCrypto)->EntityKeyMaterial)
                {
                    release_key_id(key.sender_key_id);
                }
                return nullptr;
            }
            (*WCrypto)->EntityKeyMaterial.push_back(buffer);
            session->session_block_counter = maxblockspersession + 1; //Set to update upon first usage
        }
    }

    (*WCrypto)->max_blocks_per_session = maxblockspersession;

    // Issue #697 by DavidLoftus, who catched an unnamed lock, causing the mutex being freed inmediatly.
    std::unique_lock<std::mutex> david_loftus_lock(participant_handle->mutex_);

    (*WCrypto)->Participant_master_key_id = participant_handle->ParticipantKeyMaterial.sender_key_id;

    // TODO: promote to weak_from_this() when c++17 is enforced
    (*WCrypto)->Parent_participant = std::weak_ptr<ParticipantCryptoHandle>(participant_crypto.shared_from_this());

    participant_handle->Writers.push_back(WCrypto);

    return WCrypto.get();
}

DatareaderCryptoHandle* AESGCMGMAC_KeyFactory::register_matched_remote_datareader(
        DatawriterCryptoHandle& local_datawriter_crypto_handle,
        ParticipantCryptoHandle& remote_participant_crypto,
        const SecretHandle& /*shared_secret*/,
        const bool relay_only,
        SecurityException& exception)
{
    //Create Participant2ParticipantKeyMaterial (Based on local ParticipantKeyMaterial) and
    //ParticipantKxKeyMaterial (based on the SharedSecret)
    //Put both elements in the local and remote ParticipantCryptoHandle

    AESGCMGMAC_WriterCryptoHandle& local_writer_handle =
            AESGCMGMAC_WriterCryptoHandle::narrow(local_datawriter_crypto_handle);

    if (local_writer_handle.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed DataWriterCryptoHandle");
        return nullptr;
    }

    AESGCMGMAC_ParticipantCryptoHandle& remote_participant =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(remote_participant_crypto);

    std::unique_lock<std::mutex> writer_lock(local_writer_handle->mutex_);
    auto plugin_attrs = local_writer_handle->EndpointPluginAttributes;
    bool is_origin_auth =
            (plugin_attrs & PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED) != 0;

    // Remote Reader CryptoHandle, to be returned at the end of the function
    auto RRCrypto = std::dynamic_pointer_cast<AESGCMGMAC_ReaderCryptoHandle>(get_datareader_handle());

    (*RRCrypto)->EndpointPluginAttributes = plugin_attrs;
    (*RRCrypto)->Participant_master_key_id = local_writer_handle->Participant_master_key_id;

    if (local_writer_handle->EntityKeyMaterial.size() == 0)
    {
        // This means the local writer is a key exchange writer
        (*RRCrypto)->Remote2EntityKeyMaterial.push_back(remote_participant->Participant2ParticipantKxKeyMaterial.at(0));
        (*RRCrypto)->Entity2RemoteKeyMaterial.push_back(remote_participant->Participant2ParticipantKxKeyMaterial.at(0));
    }
    else
    {
        /*Fill values for Writer2ReaderKeyMaterial - Used to encrypt outgoing data */
        KeyMaterial_AES_GCM_GMAC buffer;  //Buffer = Writer2ReaderKeyMaterial

        //These values must match the ones in ParticipantKeymaterial
        buffer.transformation_kind = local_writer_handle->EntityKeyMaterial.at(0).transformation_kind;
        buffer.master_salt = local_writer_handle->EntityKeyMaterial.at(0).master_salt;
        buffer.master_sender_key = local_writer_handle->EntityKeyMaterial.at(0).master_sender_key;

        buffer.sender_key_id = local_writer_handle->EntityKeyMaterial.at(0).sender_key_id;
        //Generation of remainder values (Remote specific key)
        buffer.master_receiver_specific_key.fill(0);
        buffer.receiver_specific_key_id = c_transformKeyIdZero;
        if (is_origin_auth && !create_receiver_specific_key(buffer, 16, exception))
        {
            return nullptr;
        }

        //Attach to both local and remote CryptoHandles
        (*RRCrypto)->Remote2EntityKeyMaterial.push_back(buffer);
        if (is_origin_auth)
        {
            local_writer_handle->Entity2RemoteKeyMaterial.push_back(buffer);
        }
    }

    auto session = &(*RRCrypto)->Sessions[0];
    session->session_block_counter = local_writer_handle->Sessions[0].session_block_counter;
    session->session_id = (std::numeric_limits<uint32_t>::max)();
    if (session->session_id == local_writer_handle->Sessions[0].session_id)
    {
        session->session_id -= 1;
    }

    if (!relay_only && local_writer_handle->EntityKeyMaterial.size() > 1)
    {
        KeyMaterial_AES_GCM_GMAC buffer;  //Buffer = Writer2ReaderKeyMaterial

        buffer.transformation_kind = local_writer_handle->EntityKeyMaterial.at(1).transformation_kind;
        buffer.master_salt = local_writer_handle->EntityKeyMaterial.at(1).master_salt;
        buffer.master_sender_key = local_writer_handle->EntityKeyMaterial.at(1).master_sender_key;
        buffer.sender_key_id = local_writer_handle->EntityKeyMaterial.at(1).sender_key_id;
        buffer.master_receiver_specific_key.fill(0);
        buffer.receiver_specific_key_id = c_transformKeyIdZero;

        //Attach only to remote CryptoHandles
        (*RRCrypto)->Remote2EntityKeyMaterial.push_back(buffer);

        session++;
        session->session_block_counter = local_writer_handle->Sessions[0].session_block_counter;
        session->session_id = (std::numeric_limits<uint32_t>::max)();
        if (session->session_id == local_writer_handle->Sessions[0].session_id)
        {
            session->session_id -= 1;
        }
    }

    (*RRCrypto)->max_blocks_per_session = local_writer_handle->max_blocks_per_session;

    writer_lock.unlock();

    std::unique_lock<std::mutex> remote_participant_lock(remote_participant->mutex_);

    // (*RRCrypto)->Participant2ParticipantKxKeyMaterial
    //     = remote_participant->Participant2ParticipantKxKeyMaterial.at(0);

    (*RRCrypto)->Parent_participant =
            std::weak_ptr<ParticipantCryptoHandle>(remote_participant_crypto.shared_from_this());
    //Save this CryptoHandle as part of the remote participant

    (*remote_participant)->Readers.push_back(RRCrypto);

    return RRCrypto.get();
}

DatareaderCryptoHandle* AESGCMGMAC_KeyFactory::register_local_datareader(
        ParticipantCryptoHandle& participant_crypto,
        const PropertySeq& datareader_properties,
        const EndpointSecurityAttributes& datareder_security_attributes,
        SecurityException& exception)
{
    AESGCMGMAC_ParticipantCryptoHandle& participant_handle =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(participant_crypto);

    if (participant_handle.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid ParticipantCryptoHandle");
        return nullptr;
    }

    auto plugin_attrs = datareder_security_attributes.plugin_endpoint_attributes;
    bool is_sub_encrypted = (plugin_attrs & PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ENCRYPTED) != 0;
    bool use_256_bits = true;
    bool use_kx_keys = false;
    uint64_t maxblockspersession = 32; //Default to key update every 32 usages
    if (!datareader_properties.empty())
    {
        for (auto it = datareader_properties.begin(); it != datareader_properties.end(); ++it)
        {
            if (it->name().compare("dds.sec.crypto.keysize") == 0)
            {
                if (it->value().compare("128") == 0)
                {
                    use_256_bits = false;
                }
            }
            else if (it->name().compare("dds.sec.crypto.maxblockspersession") == 0)
            {
                try
                {
                    int tmp = std::stoi((it)->value());
                    if (tmp > 0)
                    {
                        maxblockspersession = tmp;
                    }
                }
                catch (const std::exception&)
                {
                }
            }
            else if (it->name().compare("dds.sec.builtin_endpoint_name") == 0)
            {
                if (it->value().compare("BuiltinParticipantVolatileMessageSecureReader") == 0)
                {
                    use_kx_keys = true;
                }
            }
        }//endfor
    }//endif

    if (use_kx_keys)
    {
        return participant_handle->Readers.at(0).get();
    }

    //Create ParticipantCryptoHandle, fill Participant KeyMaterial and return it
    auto RCrypto = std::dynamic_pointer_cast<AESGCMGMAC_ReaderCryptoHandle>(get_datareader_handle());
    (*RCrypto)->EndpointPluginAttributes = plugin_attrs;

    {
        //Fill ParticipantKeyMaterial - This will be used to cipher full rpts messages
        KeyMaterial_AES_GCM_GMAC buffer;
        if (!generate_random_bytes(reinterpret_cast<uint8_t*>(&(*RCrypto)->Sessions[0].session_id), sizeof(uint32_t),
                exception) ||
                !create_key(buffer, is_sub_encrypted, use_256_bits, exception))
        {
            return nullptr;
        }
        (*RCrypto)->EntityKeyMaterial.push_back(buffer);
    }

    (*RCrypto)->max_blocks_per_session = maxblockspersession;
    (*RCrypto)->Sessions[0].session_block_counter = maxblockspersession + 1;

    std::unique_lock<std::mutex> lock(participant_handle->mutex_);

    (*RCrypto)->Participant_master_key_id = participant_handle->ParticipantKeyMaterial.sender_key_id;

    (*RCrypto)->Parent_participant
        = std::weak_ptr<ParticipantCryptoHandle>(participant_crypto.shared_from_this());

    participant_handle->Readers.push_back(RCrypto);

    return RCrypto.get();
}

DatawriterCryptoHandle* AESGCMGMAC_KeyFactory::register_matched_remote_datawriter(
        DatareaderCryptoHandle& local_datareader_crypto_handle,
        ParticipantCryptoHandle& remote_participant_crypt,
        const SecretHandle& /*shared_secret*/,
        SecurityException& exception)
{
    //Create Participant2ParticipantKeyMaterial (Based on local ParticipantKeyMaterial) and
    //ParticipantKxKeyMaterial (based on the SharedSecret)
    //Put both elements in the local and remote ParticipantCryptoHandle

    AESGCMGMAC_ReaderCryptoHandle& local_reader_handle =
            AESGCMGMAC_ReaderCryptoHandle::narrow(local_datareader_crypto_handle);

    if (local_reader_handle.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid DataReaderCryptoHandle");
        return nullptr;
    }

    AESGCMGMAC_ParticipantCryptoHandle& remote_participant =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(remote_participant_crypt);

    std::unique_lock<std::mutex> reader_lock(local_reader_handle->mutex_);
    auto plugin_attrs = local_reader_handle->EndpointPluginAttributes;
    bool is_origin_auth =
            (plugin_attrs & PLUGIN_ENDPOINT_SECURITY_ATTRIBUTES_FLAG_IS_SUBMESSAGE_ORIGIN_AUTHENTICATED) != 0;

    // Remote Writer CryptoHandle, to be returned at the end of the function
    auto RWCrypto = std::dynamic_pointer_cast<AESGCMGMAC_WriterCryptoHandle>(get_datawriter_handle());

    (*RWCrypto)->Participant_master_key_id = local_reader_handle->Participant_master_key_id;
    (*RWCrypto)->EndpointPluginAttributes = local_reader_handle->EndpointPluginAttributes;

    if (local_reader_handle->EntityKeyMaterial.size() == 0)
    {
        // This means the local reader is a key exchange writer
        (*RWCrypto)->Remote2EntityKeyMaterial.push_back(remote_participant->Participant2ParticipantKxKeyMaterial.at(0));
        (*RWCrypto)->Entity2RemoteKeyMaterial.push_back(remote_participant->Participant2ParticipantKxKeyMaterial.at(0));
    }
    else
    {
        /*Fill values for Writer2ReaderKeyMaterial - Used to encrypt outgoing data */
        KeyMaterial_AES_GCM_GMAC buffer;  //Buffer = Writer2ReaderKeyMaterial

        //These values must match the ones in ParticipantKeymaterial
        buffer.transformation_kind = local_reader_handle->EntityKeyMaterial.at(0).transformation_kind;
        buffer.master_salt = local_reader_handle->EntityKeyMaterial.at(0).master_salt;
        buffer.master_sender_key = local_reader_handle->EntityKeyMaterial.at(0).master_sender_key;
        buffer.sender_key_id = local_reader_handle->EntityKeyMaterial.at(0).sender_key_id;
        //Generation of remainder values (Remote specific key)
        buffer.master_receiver_specific_key.fill(0);
        buffer.receiver_specific_key_id = c_transformKeyIdZero;
        if (is_origin_auth && !create_receiver_specific_key(buffer, 16, exception))
        {
            return nullptr;
        }

        //Attach to both local and remote CryptoHandles
        (*RWCrypto)->Remote2EntityKeyMaterial.push_back(buffer);
        if (is_origin_auth)
        {
            local_reader_handle->Entity2RemoteKeyMaterial.push_back(buffer);
        }
    }

    (*RWCrypto)->max_blocks_per_session = local_reader_handle->max_blocks_per_session;
    auto session = &(*RWCrypto)->Sessions[0];
    session->session_block_counter = local_reader_handle->Sessions[0].session_block_counter;
    session->session_id = (std::numeric_limits<uint32_t>::max)();
    if (session->session_id == local_reader_handle->Sessions[0].session_id)
    {
        session->session_id -= 1;
    }

    reader_lock.unlock();

    std::unique_lock<std::mutex> remote_participant_lock(remote_participant->mutex_);

    // (*RWCrypto)->Participant2ParticipantKxKeyMaterial =
    //     remote_participant->Participant2ParticipantKxKeyMaterial.at(0);

    (*RWCrypto)->Parent_participant =
            std::weak_ptr<ParticipantCryptoHandle>(remote_participant_crypt.shared_from_this());

    //Save this CryptoHandle as part of the remote participant
    (*remote_participant)->Writers.push_back(RWCrypto);

    return RWCrypto.get();
}

void AESGCMGMAC_KeyFactory::release_participant(
        AESGCMGMAC_ParticipantCryptoHandle& key)
{
    using namespace std;

    assert(key->exception_ != nullptr);

    auto& exception = *key->exception_;

    {
        lock_guard<mutex> _(key->mutex_);

        release_key_id(key->ParticipantKeyMaterial.sender_key_id);
        for (auto& retired_id : key->retired_sender_key_ids)
        {
            release_key_id(retired_id);
        }
        key->retired_sender_key_ids.clear();

        // This method should be called from the shared_ptr deleter. The endpoints
        // can no longer lock() on the participant handle using their weak pointers
        assert([&key]() -> bool
                {
                    // returns true if executed from the deleter
                    try
                    {
                        key.shared_from_this();
                    }
                    catch (std::bad_weak_ptr&)
                    {
                        return true;
                    }
                    catch (const std::exception&)
                    {
                        return false;
                    }
                    return false;
                }
                    ());

        for (auto& writer : key->Writers)
        {
            unregister_datawriter(writer, exception);
        }

        for (auto& reader : key->Readers)
        {
            unregister_datareader(reader, exception);
        }

        key->Writers.clear();
        key->Readers.clear();
    }

    // free all remaining resources
    delete (&key);
}

bool AESGCMGMAC_KeyFactory::unregister_participant(
        std::shared_ptr<ParticipantCryptoHandle>& participant_crypto_handle,
        SecurityException& exception)
{
    if (!participant_crypto_handle)
    {
        return false;
    }

    // Release this copy and check outstanding ones
    std::weak_ptr<ParticipantCryptoHandle> wp(participant_crypto_handle);
    participant_crypto_handle.reset();
    if (!wp.expired())
    {
        exception = SecurityException("Outstanding works on the crypto handle");
        return false;
    }

    return true;
}

std::shared_ptr<DatawriterCryptoHandle> AESGCMGMAC_KeyFactory::get_datawriter_handle()
{
    // Deleter should be enforced because AESGCMGMAC_WriterCryptoHandle can only be created/destroyed from this factory
    return std::dynamic_pointer_cast<DatawriterCryptoHandle>(
        std::shared_ptr<AESGCMGMAC_WriterCryptoHandle>(
            new AESGCMGMAC_WriterCryptoHandle,
            [](AESGCMGMAC_WriterCryptoHandle* p)
            {
                delete p;
            }
            ));
}

std::shared_ptr<DatareaderCryptoHandle> AESGCMGMAC_KeyFactory::get_datareader_handle()
{
    // Deleter should be enforced because AESGCMGMAC_ReaderCryptoHandle can only be created/destroyed from this factory
    return std::dynamic_pointer_cast<DatareaderCryptoHandle>(
        std::shared_ptr<AESGCMGMAC_ReaderCryptoHandle>(
            new AESGCMGMAC_ReaderCryptoHandle,
            [](AESGCMGMAC_ReaderCryptoHandle* p)
            {
                delete p;
            }
            ));
}

bool AESGCMGMAC_KeyFactory::unregister_datawriter(
        std::shared_ptr<DatawriterCryptoHandle>& datawriter_crypto_handle,
        SecurityException& exception)
{
    auto datawriter = std::dynamic_pointer_cast<AESGCMGMAC_WriterCryptoHandle>(datawriter_crypto_handle);

    if (!datawriter)
    {
        exception = SecurityException("Not a valid DataWriterCryptoHandle has been passed as an argument");
        return false;
    }

    // on participant handle destruction no lock can be taken
    // this code manages removal during participant lifetime
    auto parent_participant = std::dynamic_pointer_cast<AESGCMGMAC_ParticipantCryptoHandle>(
        (*datawriter)->Parent_participant.lock());

    if (parent_participant)
    {
        std::lock_guard<std::mutex> _((*parent_participant)->mutex_);
        auto& writers = (*parent_participant)->Writers;

        auto it = std::find(begin(writers), end(writers), datawriter_crypto_handle);
        if (it != end(writers))
        {
            writers.erase(it);
        }
        else
        {
            exception = SecurityException("DataWriter missing from Participant handle");
        }
    }

    {
        std::lock_guard<std::mutex> _((*datawriter)->mutex_);
        for (const CryptoTransformKeyId& retired_id : (*datawriter)->retired_sender_key_ids)
        {
            release_key_id(retired_id);
        }
        (*datawriter)->retired_sender_key_ids.clear();
    }

    // This should be the last reference
    datawriter_crypto_handle.reset();

    return true;
}

bool AESGCMGMAC_KeyFactory::unregister_datareader(
        std::shared_ptr<DatareaderCryptoHandle>& datareader_crypto_handle,
        SecurityException& exception)
{
    auto datareader = std::dynamic_pointer_cast<AESGCMGMAC_ReaderCryptoHandle>(datareader_crypto_handle);

    if (!datareader)
    {
        exception = SecurityException("Not a valid DataWriterCryptoHandle has been passed as an argument");
        return false;
    }

    // on participant handle destruction no lock can be taken
    // this code manages removal during participant lifetime
    auto parent_participant = std::dynamic_pointer_cast<AESGCMGMAC_ParticipantCryptoHandle>(
        (*datareader)->Parent_participant.lock());

    if (parent_participant)
    {
        std::lock_guard<std::mutex> _((*parent_participant)->mutex_);
        auto& readers = (*parent_participant)->Readers;

        auto it = std::find(begin(readers), end(readers), datareader_crypto_handle);
        if (it != end(readers))
        {
            readers.erase(it);
        }
        else
        {
            exception = SecurityException("DataWriter missing from Participant handle");
        }
    }

    {
        std::lock_guard<std::mutex> _((*datareader)->mutex_);
        for (const CryptoTransformKeyId& retired_id : (*datareader)->retired_sender_key_ids)
        {
            release_key_id(retired_id);
        }
        (*datareader)->retired_sender_key_ids.clear();
    }

    // This should be the last reference
    datareader_crypto_handle.reset();

    return true;
}

bool AESGCMGMAC_KeyFactory::create_key(
        KeyMaterial_AES_GCM_GMAC& key,
        bool encrypt_then_sign,
        bool use_256_bits,
        SecurityException& exception)
{
    std::array<uint8_t, 4> transformationtype = encrypt_then_sign
            ? (use_256_bits
                ? c_transfrom_kind_aes256_gcm
                : c_transfrom_kind_aes128_gcm)
            : (use_256_bits
                ? c_transfrom_kind_aes256_gmac
                : c_transfrom_kind_aes128_gmac);

    int nBytes = use_256_bits ? 32 : 16;

    key.transformation_kind = transformationtype;

    key.master_salt.fill(0);
    key.master_sender_key.fill(0);
    key.receiver_specific_key_id = c_transformKeyIdZero;
    key.master_receiver_specific_key.fill(0);

    // The id is the last one, as it has to be released if anything fails after it
    return generate_random_bytes(key.master_salt.data(), nBytes, exception) &&
           generate_random_bytes(key.master_sender_key.data(), nBytes, exception) &&
           make_unique_KeyId(key.sender_key_id, exception);
}

bool AESGCMGMAC_KeyFactory::create_receiver_specific_key(
        KeyMaterial_AES_GCM_GMAC& key,
        int key_size,
        SecurityException& exception)
{
    return generate_random_bytes(key.master_receiver_specific_key.data(), key_size, exception) &&
           make_unique_KeyId(key.receiver_specific_key_id, exception);
}

bool AESGCMGMAC_KeyFactory::regenerate_local_participant_key(
        ParticipantCryptoHandle& participant_crypto,
        SecurityException& exception)
{
    AESGCMGMAC_ParticipantCryptoHandle& local_participant =
            AESGCMGMAC_ParticipantCryptoHandle::narrow(participant_crypto);

    if (local_participant.nil())
    {
        return false;
    }

    // Create all the new keys before replacing any of them. If that fails, the current ones remain in use.
    std::deque<KeyMaterial_AES_GCM_GMAC> new_keys;
    auto create_new_key = [this, &new_keys, &exception](
        const KeyMaterial_AES_GCM_GMAC& current)
            {
                new_keys.emplace_back();
                return create_key(new_keys.back(),
                               current.transformation_kind == c_transfrom_kind_aes128_gcm ||
                               current.transformation_kind == c_transfrom_kind_aes256_gcm,
                               current.transformation_kind == c_transfrom_kind_aes256_gcm ||
                               current.transformation_kind == c_transfrom_kind_aes256_gmac,
                               exception);
            };
    auto create_new_entity_keys = [&create_new_key](
        AESGCMGMAC_EntityCryptoHandle& entity)
            {
                std::unique_lock<std::mutex> entity_lock(entity->mutex_);
                return std::all_of(entity->EntityKeyMaterial.begin(), entity->EntityKeyMaterial.end(), create_new_key);
            };

    std::unique_lock<std::mutex> lock(local_participant->mutex_);

    uint32_t new_session_id = 0;
    bool created = generate_random_bytes(reinterpret_cast<uint8_t*>(&new_session_id), sizeof(uint32_t), exception) &&
            create_new_key(local_participant->ParticipantKeyMaterial);

    auto writers = local_participant->Writers;
    auto readers = local_participant->Readers;
    lock.unlock();

    for (auto it = writers.begin(); created && it != writers.end(); ++it)
    {
        created = create_new_entity_keys(AESGCMGMAC_WriterCryptoHandle::narrow(**it));
    }

    for (auto it = readers.begin(); created && it != readers.end(); ++it)
    {
        created = create_new_entity_keys(AESGCMGMAC_ReaderCryptoHandle::narrow(**it));
    }

    if (!created)
    {
        for (const KeyMaterial_AES_GCM_GMAC& key : new_keys)
        {
            release_key_id(key.sender_key_id);
        }
        return false;
    }

    lock.lock();

    KeyMaterial_AES_GCM_GMAC& live = local_participant->ParticipantKeyMaterial;

    local_participant->retired_sender_key_ids.push_back(live.sender_key_id);
    if (local_participant->retired_sender_key_ids.size() > KEY_MATERIAL_RING_SIZE)
    {
        release_key_id(local_participant->retired_sender_key_ids.front());
        local_participant->retired_sender_key_ids.pop_front();
    }

    live = new_keys.front();
    new_keys.pop_front();

    const bool is_origin_auth =
            (local_participant->ParticipantPluginAttributes &
            PLUGIN_PARTICIPANT_SECURITY_ATTRIBUTES_FLAG_IS_RTPS_ORIGIN_AUTHENTICATED) != 0;

    for (auto& p2p : local_participant->Participant2ParticipantKeyMaterial)
    {
        p2p.transformation_kind = live.transformation_kind;
        p2p.master_salt         = live.master_salt;
        p2p.master_sender_key   = live.master_sender_key;
        p2p.sender_key_id       = live.sender_key_id;
        if (!is_origin_auth)
        {
            p2p.receiver_specific_key_id = c_transformKeyIdZero;
            p2p.master_receiver_specific_key.fill(0);
        }
    }

    local_participant->Session.session_block_counter =
            local_participant->max_blocks_per_session + 1;
    local_participant->Session.session_id = new_session_id;
    lock.unlock();

    auto revise_entity = [this, &new_keys](AESGCMGMAC_EntityCryptoHandle& entity)
            {
                std::unique_lock<std::mutex> entity_lock(entity->mutex_);
                for (size_t i = 0; i < entity->EntityKeyMaterial.size(); ++i)
                {
                    KeyMaterial_AES_GCM_GMAC& key = entity->EntityKeyMaterial[i];
                    const CryptoTransformKeyId previous_key_id = key.sender_key_id;
                    entity->retired_sender_key_ids.push_back(previous_key_id);
                    key = new_keys.front();
                    new_keys.pop_front();

                    for (KeyMaterial_AES_GCM_GMAC& copy : entity->Entity2RemoteKeyMaterial)
                    {
                        if (copy.sender_key_id == previous_key_id)
                        {
                            copy.transformation_kind = key.transformation_kind;
                            copy.master_salt = key.master_salt;
                            copy.master_sender_key = key.master_sender_key;
                            copy.sender_key_id = key.sender_key_id;
                        }
                    }

                    entity->Sessions[i].session_block_counter = entity->max_blocks_per_session + 1;
                }

                while (entity->retired_sender_key_ids.size() >
                        KEY_MATERIAL_RING_SIZE * entity->EntityKeyMaterial.size())
                {
                    release_key_id(entity->retired_sender_key_ids.front());
                    entity->retired_sender_key_ids.pop_front();
                }
            };

    for (auto& writer : writers)
    {
        revise_entity(AESGCMGMAC_WriterCryptoHandle::narrow(*writer));
    }

    for (auto& reader : readers)
    {
        revise_entity(AESGCMGMAC_ReaderCryptoHandle::narrow(*reader));
    }

    return true;
}

bool AESGCMGMAC_KeyFactory::make_unique_KeyId(
        CryptoTransformKeyId& id,
        SecurityException& exception)
{
    CryptoTransformKeyId buffer{{0, 0, 0, 0}};
    bool unique = false;

    std::lock_guard<std::mutex> _(m_CryptoTransformKeyIds_mutex);
    while (!unique)
    {
        if (!generate_random_bytes(buffer.data(), 4, exception))
        {
            return false;
        }
        unique =
                std::find(m_CryptoTransformKeyIds.begin(), m_CryptoTransformKeyIds.end(),
                        buffer) == m_CryptoTransformKeyIds.end();
    }

    m_CryptoTransformKeyIds.push_back(buffer);
    id = buffer;

    return true;
}

void AESGCMGMAC_KeyFactory::release_key_id(
        CryptoTransformKeyId key)
{
    std::lock_guard<std::mutex> _(m_CryptoTransformKeyIds_mutex);
    std::vector<CryptoTransformKeyId>::iterator it;
    it = std::find(m_CryptoTransformKeyIds.begin(), m_CryptoTransformKeyIds.end(), key);
    if (it != m_CryptoTransformKeyIds.end())
    {
        m_CryptoTransformKeyIds.erase(it);
    }
}

} // namespace rtps
} // namespace fastdds
} // namespace eprosima
