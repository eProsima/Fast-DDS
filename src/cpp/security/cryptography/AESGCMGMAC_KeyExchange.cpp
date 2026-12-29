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
 * @file AESGCMGMAC_KeyExchange.cpp
 */

#include "AESGCMGMAC_KeyExchange.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <sstream>

#include <openssl/aes.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <fastdds/dds/log/Log.hpp>
#include <fastdds/rtps/common/BinaryProperty.hpp>
#include <fastdds/rtps/common/Token.hpp>
#include <rtps/security/exceptions/SecurityException.h>

// Solve error with Win32 macro
#ifdef WIN32
#undef max
#endif // ifdef WIN32

using namespace eprosima::fastdds::rtps::security;

static void refresh_revised_key_material(
        AESGCMGMAC_EntityCryptoHandle& local_entity,
        AESGCMGMAC_EntityCryptoHandle& remote_entity)
{
    std::unique_lock<std::mutex> local_lock(local_entity->mutex_);
    std::unique_lock<std::mutex> remote_lock(remote_entity->mutex_);

    const KeyMaterial_AES_GCM_GMAC_Seq& current_keys = local_entity->EntityKeyMaterial;
    size_t count = (std::min)(current_keys.size(), remote_entity->Remote2EntityKeyMaterial.size());
    for (size_t i = 0; i < count; ++i)
    {
        KeyMaterial_AES_GCM_GMAC& copy = remote_entity->Remote2EntityKeyMaterial[i];
        if (copy.sender_key_id != current_keys[i].sender_key_id)
        {
            copy.transformation_kind = current_keys[i].transformation_kind;
            copy.master_salt = current_keys[i].master_salt;
            copy.master_sender_key = current_keys[i].master_sender_key;
            copy.sender_key_id = current_keys[i].sender_key_id;

            // Force the receiver specific session key to be computed again
            remote_entity->Sessions[i].session_id = local_entity->Sessions[i].session_id + 1;
        }
    }
}

static bool is_same_key(
        const KeyMaterial_AES_GCM_GMAC& lhs,
        const KeyMaterial_AES_GCM_GMAC& rhs)
{
    return lhs.sender_key_id == rhs.sender_key_id && lhs.master_sender_key == rhs.master_sender_key;
}

static bool contains_key(
        const KeyMaterial_AES_GCM_GMAC_Seq& key_material,
        const KeyMaterial_AES_GCM_GMAC& key)
{
    return std::any_of(key_material.begin(), key_material.end(),
                   [&key](const KeyMaterial_AES_GCM_GMAC& other)
                   {
                       return is_same_key(key, other);
                   });
}

/**
 * Update the keys accepted from a remote entity with the last ones received from it.
 * The keys they replace expire after a grace period. Receiving the current keys again has no effect.
 *
 * @param [in, out] key_material  Keys accepted from the remote entity.
 * @param [in]      received      Last keys received from the remote entity.
 * @param [out]     added         Received keys that were not in @c key_material.
 * @param [out]     dropped       Keys removed from @c key_material.
 */
static void update_received_key_material(
        KeyMaterial_AES_GCM_GMAC_Seq& key_material,
        const KeyMaterial_AES_GCM_GMAC_Seq& received,
        KeyMaterial_AES_GCM_GMAC_Seq& added,
        KeyMaterial_AES_GCM_GMAC_Seq& dropped)
{
    const auto never = (std::chrono::steady_clock::time_point::max)();
    const auto now = std::chrono::steady_clock::now();

    for (auto it = key_material.begin(); it != key_material.end();)
    {
        if (contains_key(received, *it))
        {
            it->expiration = never;
        }
        else if (it->expiration == never)
        {
            it->expiration = now + KEY_MATERIAL_GRACE_PERIOD;
        }
        else if (it->expiration <= now)
        {
            dropped.push_back(*it);
            it = key_material.erase(it);
            continue;
        }
        ++it;
    }

    for (const KeyMaterial_AES_GCM_GMAC& key : received)
    {
        if (!contains_key(key_material, key))
        {
            key_material.push_back(key);
            added.push_back(key);
        }
    }

    while (key_material.size() > KEY_MATERIAL_RING_SIZE * received.size())
    {
        dropped.push_back(key_material.front());
        key_material.erase(key_material.begin());
    }
}

static void remove_key_material(
        KeyMaterial_AES_GCM_GMAC_Seq& key_material,
        const KeyMaterial_AES_GCM_GMAC_Seq& to_remove)
{
    for (const KeyMaterial_AES_GCM_GMAC& removed : to_remove)
    {
        auto it = std::find_if(key_material.begin(), key_material.end(),
                        [&removed](const KeyMaterial_AES_GCM_GMAC& key)
                        {
                            return is_same_key(key, removed);
                        });
        if (it != key_material.end())
        {
            key_material.erase(it);
        }
    }
}

AESGCMGMAC_KeyExchange::AESGCMGMAC_KeyExchange()
{
}

AESGCMGMAC_KeyExchange::~AESGCMGMAC_KeyExchange()
{
}

bool AESGCMGMAC_KeyExchange::create_local_participant_crypto_tokens(
        ParticipantCryptoTokenSeq& local_participant_crypto_tokens,
        const ParticipantCryptoHandle& local_participant_crypto,
        ParticipantCryptoHandle& remote_participant_crypto,
        SecurityException& /*exception*/)
{

    const AESGCMGMAC_ParticipantCryptoHandle& local_participant = AESGCMGMAC_ParticipantCryptoHandle::narrow(
        local_participant_crypto);
    AESGCMGMAC_ParticipantCryptoHandle& remote_participant = AESGCMGMAC_ParticipantCryptoHandle::narrow(
        remote_participant_crypto);

    if (local_participant.nil() || remote_participant.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Not a valid ParticipantCryptoHandle received");
        return false;
    }

    //Flush previously present CryptoTokens
    local_participant_crypto_tokens.clear();

    // Always lock the local participant first, as done when encoding
    std::lock_guard<std::mutex> local_lock(const_cast<std::mutex&>(local_participant->mutex_));
    std::lock_guard<std::mutex> remote_lock(remote_participant->mutex_);

    //Participant2ParticipantKeyMaterial will be come RemoteParticipant2ParticipantKeyMaterial on the other side
    {
        const KeyMaterial_AES_GCM_GMAC& live = local_participant->ParticipantKeyMaterial;

        if (!remote_participant->Participant2ParticipantKeyMaterial.empty() &&
                remote_participant->Participant2ParticipantKeyMaterial.back().sender_key_id
                != live.sender_key_id)
        {
            const KeyMaterial_AES_GCM_GMAC& current =
                    remote_participant->Participant2ParticipantKeyMaterial.back();

            KeyMaterial_AES_GCM_GMAC updated;
            updated.transformation_kind          = live.transformation_kind;
            updated.master_salt                  = live.master_salt;
            updated.master_sender_key            = live.master_sender_key;
            updated.sender_key_id                = live.sender_key_id;
            updated.receiver_specific_key_id     = current.receiver_specific_key_id;
            updated.master_receiver_specific_key = current.master_receiver_specific_key;

            remote_participant->Participant2ParticipantKeyMaterial.push_back(updated);

            while (remote_participant->Participant2ParticipantKeyMaterial.size() > KEY_MATERIAL_RING_SIZE)
            {
                remote_participant->Participant2ParticipantKeyMaterial.erase(
                    remote_participant->Participant2ParticipantKeyMaterial.begin());
            }
        }

        if (remote_participant->Participant2ParticipantKeyMaterial.empty())
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "No participant key material to tokenize");
            return false;
        }

        ParticipantCryptoToken temp;
        temp.class_id() = std::string("DDS:Crypto:AES_GCM_GMAC");
        BinaryProperty prop;
        prop.name() = std::string("dds.cryp.keymat");
        std::vector<uint8_t> plaintext =
                KeyMaterialCDRSerialize(remote_participant->Participant2ParticipantKeyMaterial.back());
        prop.value() = plaintext;
        prop.propagate(true);

        if (prop.value().size() == 0)
        {
            return false;
        }

        temp.binary_properties().push_back(std::move(prop));
        local_participant_crypto_tokens.push_back(std::move(temp));
    }

    return true;
}

bool AESGCMGMAC_KeyExchange::set_remote_participant_crypto_tokens(
        const ParticipantCryptoHandle& local_participant_crypto,
        ParticipantCryptoHandle& remote_participant_crypto,
        const ParticipantCryptoTokenSeq& remote_participant_tokens,
        SecurityException& exception)
{

    const AESGCMGMAC_ParticipantCryptoHandle& local_participant = AESGCMGMAC_ParticipantCryptoHandle::narrow(
        local_participant_crypto);
    AESGCMGMAC_ParticipantCryptoHandle& remote_participant = AESGCMGMAC_ParticipantCryptoHandle::narrow(
        remote_participant_crypto);

    if (local_participant.nil() || remote_participant.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Not a valid ParticipantCryptoHandle received");
        return false;
    }
    //As only relevant KeyMaterials are tokenized, only one Token is exchanged
    if (remote_participant_tokens.size() != 1)
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid CryptoTokenSeq length");
        exception = SecurityException("Incorrect remote CryptoSequence length");
        return false;
    }
    if (remote_participant_tokens.at(0).class_id() != "DDS:Crypto:AES_GCM_GMAC")
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "MalformedCryptoToken");
        exception = SecurityException("Incorrect token type received");
        return false;
    }
    if (remote_participant_tokens.at(0).binary_properties().size() != 1 ||
            remote_participant_tokens.at(0).properties().size() != 0 ||
            remote_participant_tokens.at(0).binary_properties().at(0).name() != "dds.cryp.keymat")
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "MalformedCryptoToken");
        exception = SecurityException("Malformed CryptoToken");
        return false;
    }
    //Valid CryptoToken, we can decrypt and push the resulting KeyMaterial in as a RemoteParticipant2ParticipantKeyMaterial
    std::vector<uint8_t> plaintext = remote_participant_tokens.at(0).binary_properties().at(0).value();
    // std::vector<uint8_t> plaintext = aes_128_gcm_decrypt(remote_participant_tokens.at(0).binary_properties().at(0).value(),
    //     remote_participant->Participant2ParticipantKxKeyMaterial.at(0).master_sender_key);

    if (plaintext.size() == 0)
    {
        return false;
    }

    KeyMaterial_AES_GCM_GMAC keymat;
    if (!KeyMaterialCDRDeserialize(keymat, &plaintext))
    {
        exception = SecurityException("Malformed KeyMaterial in CryptoToken");
        return false;
    }

    KeyMaterial_AES_GCM_GMAC_Seq added;
    KeyMaterial_AES_GCM_GMAC_Seq dropped;
    std::lock_guard<std::mutex> remote_lock(remote_participant->mutex_);
    update_received_key_material(remote_participant->RemoteParticipant2ParticipantKeyMaterial, {keymat}, added,
            dropped);

    return true;
}

bool AESGCMGMAC_KeyExchange::create_local_datawriter_crypto_tokens(
        DatawriterCryptoTokenSeq& local_datawriter_crypto_tokens,
        DatawriterCryptoHandle& local_datawriter_crypto,
        DatareaderCryptoHandle& remote_datareader_crypto,
        SecurityException& /*exception*/)
{

    AESGCMGMAC_WriterCryptoHandle& local_writer = AESGCMGMAC_WriterCryptoHandle::narrow(local_datawriter_crypto);
    AESGCMGMAC_ReaderCryptoHandle& remote_reader = AESGCMGMAC_ReaderCryptoHandle::narrow(remote_datareader_crypto);

    if (local_writer.nil() || remote_reader.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid CryptoHandle received");
        return false;
    }

    refresh_revised_key_material(local_writer, remote_reader);

    std::unique_lock<std::mutex> lock(remote_reader->mutex_);

    //Flush previously present CryptoTokens
    local_datawriter_crypto_tokens.clear();
    for (auto& it : remote_reader->Remote2EntityKeyMaterial)
    {
        //Only the KeyMaterial used in conjunction with the remote_participant are tokenized. In this implementation only on Pariticipant2ParticipantKeyMaterial exists per matched Participant
        DatawriterCryptoToken temp;
        temp.class_id() = std::string("DDS:Crypto:AES_GCM_GMAC");
        BinaryProperty prop;
        prop.name() = std::string("dds.cryp.keymat");
        std::vector<uint8_t> plaintext = KeyMaterialCDRSerialize(it);
        prop.value() = plaintext; // aes_128_gcm_encrypt(plaintext, remote_reader->Participant2ParticipantKxKeyMaterial.master_sender_key);
        prop.propagate(true);

        if (prop.value().size() == 0)
        {
            return false;
        }

        temp.binary_properties().push_back(std::move(prop));
        local_datawriter_crypto_tokens.push_back(std::move(temp));
    }

    return true;
}

bool AESGCMGMAC_KeyExchange::create_local_datareader_crypto_tokens(
        DatareaderCryptoTokenSeq& local_datareader_crypto_tokens,
        DatareaderCryptoHandle& local_datareader_crypto,
        DatawriterCryptoHandle& remote_datawriter_crypto,
        SecurityException& /*exception*/)
{

    AESGCMGMAC_ReaderCryptoHandle& local_reader = AESGCMGMAC_ReaderCryptoHandle::narrow(local_datareader_crypto);
    AESGCMGMAC_WriterCryptoHandle& remote_writer = AESGCMGMAC_WriterCryptoHandle::narrow(remote_datawriter_crypto);

    if (local_reader.nil() || remote_writer.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid CryptoHandle received");
        return false;
    }

    refresh_revised_key_material(local_reader, remote_writer);

    std::unique_lock<std::mutex> lock(remote_writer->mutex_);

    local_datareader_crypto_tokens.clear();
    //Participant2ParticipantKeyMaterial will be come RemoteParticipant2ParticipantKeyMaterial on the other side
    for (auto& it : remote_writer->Remote2EntityKeyMaterial)
    {
        //Only the KeyMaterial used in conjunction with the remote_participant are tokenized. In this implementation only on Pariticipant2ParticipantKeyMaterial exists per matched Participant
        DatareaderCryptoToken temp;
        temp.class_id() = std::string("DDS:Crypto:AES_GCM_GMAC");
        BinaryProperty prop;
        prop.name() = std::string("dds.cryp.keymat");
        std::vector<uint8_t> plaintext = KeyMaterialCDRSerialize(it);
        prop.value() = plaintext; // aes_128_gcm_encrypt(plaintext, remote_writer->Participant2ParticipantKxKeyMaterial.master_sender_key);
        prop.propagate(true);

        if (prop.value().size() == 0)
        {
            return false;
        }

        temp.binary_properties().push_back(std::move(prop));
        local_datareader_crypto_tokens.push_back(std::move(temp));
    }
    return true;
}

bool AESGCMGMAC_KeyExchange::set_remote_datareader_crypto_tokens(
        DatawriterCryptoHandle& local_datawriter_crypto,
        DatareaderCryptoHandle& remote_datareader_crypto,
        const DatareaderCryptoTokenSeq& remote_datareader_tokens,
        SecurityException& exception)
{

    AESGCMGMAC_WriterCryptoHandle& local_writer = AESGCMGMAC_WriterCryptoHandle::narrow(local_datawriter_crypto);
    AESGCMGMAC_ReaderCryptoHandle& remote_reader = AESGCMGMAC_ReaderCryptoHandle::narrow(remote_datareader_crypto);

    if (local_writer.nil() || remote_reader.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid CryptoHandle received");
        return false;
    }
    //As only relevant KeyMaterials are tokenized, only one or two Token are exchanged
    auto nTokens = remote_datareader_tokens.size();
    if (nTokens != 1 && nTokens != 2)
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed CryptoTokenSequence");
        exception = SecurityException("Incorrect remote CryptoSequence length");
        return false;
    }
    KeyMaterial_AES_GCM_GMAC_Seq received;
    for (size_t i = 0; i < nTokens; i++)
    {
        if (remote_datareader_tokens.at(i).class_id() != "DDS:Crypto:AES_GCM_GMAC")
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed CryptoToken");
            exception = SecurityException("Incorrect token type received");
            return false;
        }

        if (remote_datareader_tokens.at(i).binary_properties().size() != 1 ||
                remote_datareader_tokens.at(i).properties().size() != 0 ||
                remote_datareader_tokens.at(i).binary_properties().at(0).name() != "dds.cryp.keymat")
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed CryptoToken");
            exception = SecurityException("Malformed CryptoToken");
            return false;
        }

        //Valid CryptoToken, we can decrypt and push the resulting KeyMaterial in as a RemoteParticipant2ParticipantKeyMaterial
        std::vector<uint8_t> plaintext = remote_datareader_tokens.at(i).binary_properties().at(0).value();
        // std::vector<uint8_t> plaintext = aes_128_gcm_decrypt(remote_datareader_tokens.at(i).binary_properties().at(0).value(),
        //     remote_reader->Participant2ParticipantKxKeyMaterial.master_sender_key);

        if (plaintext.size() == 0)
        {
            return false;
        }

        KeyMaterial_AES_GCM_GMAC keymat;
        if (!KeyMaterialCDRDeserialize(keymat, &plaintext))
        {
            exception = SecurityException("Malformed KeyMaterial in CryptoToken");
            return false;
        }
        received.push_back(keymat);
    }

    KeyMaterial_AES_GCM_GMAC_Seq added;
    KeyMaterial_AES_GCM_GMAC_Seq dropped;
    {
        std::lock_guard<std::mutex> remote_lock(remote_reader->mutex_);
        update_received_key_material(remote_reader->Entity2RemoteKeyMaterial, received, added, dropped);
    }

    // The local entity holds the keys of all its remote entities, to find the receiver of a submessage
    std::lock_guard<std::mutex> local_lock(local_writer->mutex_);
    KeyMaterial_AES_GCM_GMAC_Seq& local_keys = local_writer->Remote2EntityKeyMaterial;
    local_keys.insert(local_keys.end(), added.begin(), added.end());
    remove_key_material(local_keys, dropped);

    return true;
}

bool AESGCMGMAC_KeyExchange::set_remote_datawriter_crypto_tokens(
        DatareaderCryptoHandle& local_datareader_crypto,
        DatawriterCryptoHandle& remote_datawriter_crypto,
        const DatawriterCryptoTokenSeq& remote_datawriter_tokens,
        SecurityException& exception)
{

    AESGCMGMAC_ReaderCryptoHandle& local_reader = AESGCMGMAC_ReaderCryptoHandle::narrow(local_datareader_crypto);
    AESGCMGMAC_WriterCryptoHandle& remote_writer = AESGCMGMAC_WriterCryptoHandle::narrow(remote_datawriter_crypto);

    if (local_reader.nil() || remote_writer.nil())
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Invalid CryptoHandle");
        return false;
    }
    //As only relevant KeyMaterials are tokenized, only one or two Token are exchanged
    auto nTokens = remote_datawriter_tokens.size();
    if (nTokens != 1 && nTokens != 2)
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed CryptoTokenSequence");
        exception = SecurityException("Incorrect remote CryptoSequence length");
        return false;
    }

    KeyMaterial_AES_GCM_GMAC_Seq received;
    for (size_t i = 0; i < nTokens; i++)
    {
        if (remote_datawriter_tokens.at(i).class_id() != "DDS:Crypto:AES_GCM_GMAC")
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed CryptoToken");
            exception = SecurityException("Incorrect token type received");
            return false;
        }

        if (remote_datawriter_tokens.at(i).binary_properties().size() != 1 ||
                remote_datawriter_tokens.at(i).properties().size() != 0 ||
                remote_datawriter_tokens.at(i).binary_properties().at(0).name() != "dds.cryp.keymat")
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed CryptoToken");
            exception = SecurityException("Malformed CryptoToken");
            return false;
        }

        //Valid CryptoToken, we can decrypt and push the resulting KeyMaterial in as a RemoteParticipant2ParticipantKeyMaterial
        std::vector<uint8_t> plaintext = remote_datawriter_tokens.at(i).binary_properties().at(0).value();
        // std::vector<uint8_t> plaintext = aes_128_gcm_decrypt(remote_datawriter_tokens.at(i).binary_properties().at(0).value(),
        //     remote_writer->Participant2ParticipantKxKeyMaterial.master_sender_key);

        if (plaintext.size() == 0)
        {
            return false;
        }

        KeyMaterial_AES_GCM_GMAC keymat;
        if (!KeyMaterialCDRDeserialize(keymat, &plaintext))
        {
            exception = SecurityException("Malformed KeyMaterial in CryptoToken");
            return false;
        }
        received.push_back(keymat);
    }

    KeyMaterial_AES_GCM_GMAC_Seq added;
    KeyMaterial_AES_GCM_GMAC_Seq dropped;
    {
        std::lock_guard<std::mutex> remote_lock(remote_writer->mutex_);
        update_received_key_material(remote_writer->Entity2RemoteKeyMaterial, received, added, dropped);
    }

    // The local entity holds the keys of all its remote entities, to find the receiver of a submessage
    std::lock_guard<std::mutex> local_lock(local_reader->mutex_);
    KeyMaterial_AES_GCM_GMAC_Seq& local_keys = local_reader->Remote2EntityKeyMaterial;
    local_keys.insert(local_keys.end(), added.begin(), added.end());
    remove_key_material(local_keys, dropped);

    return true;
}

bool AESGCMGMAC_KeyExchange::return_crypto_tokens(
        const CryptoTokenSeq& /*crypto_tokens*/,
        SecurityException& exception)
{

    exception = SecurityException("Not implemented");
    return false;
}

std::vector<uint8_t> AESGCMGMAC_KeyExchange::KeyMaterialCDRSerialize(
        KeyMaterial_AES_GCM_GMAC& key)
{
    std::vector<uint8_t> buffer;

    // transform_kind : octet[4]
    for (int i = 0; i < 4; i++)
    {
        buffer.push_back(key.transformation_kind[i]);
    }

    // Only last byte different from 0
    auto kind = key.transformation_kind[3];
    if (kind == 0)
    {
        // KIND = NONE => empty key material

        // empty master_salt - 0 0 0 0
        // empty sender_key_id - 0 0 0 0
        // empty master_sender_key - 0 0 0 0
        // empty receiver_specific_key_id - 0 0 0 0
        // empty master_receiver_specific_key - 0 0 0 0
        // Total 40 bytes to 0
        buffer.insert(buffer.end(), 40, 0x00);
    }
    else
    {
        // 128 bits for kinds 1 and 2. 256 bits for kinds 3 and 4.
        uint8_t key_len = kind <= 2 ? 16 : 32;

        // master_salt : sequence<octet,32>
        buffer.insert(buffer.end(), 3, 0);
        buffer.push_back(key_len);
        for (uint8_t i = 0; i < key_len; i++)
        {
            buffer.push_back(key.master_salt[i]);
        }

        // sender_key_id : octet[4]
        for (int i = 0; i < 4; i++)
        {
            buffer.push_back(key.sender_key_id[i]);
        }

        // master_sender_key : sequence<octet,32>
        buffer.insert(buffer.end(), 3, 0);
        buffer.push_back(key_len);
        for (uint8_t i = 0; i < key_len; i++)
        {
            buffer.push_back(key.master_sender_key[i]);
        }

        // receiver_specific_key_id : octet[4]
        uint8_t has_specific_key = 0;
        for (int i = 0; i < 4; i++)
        {
            has_specific_key |= key.receiver_specific_key_id[i];
            buffer.push_back(key.receiver_specific_key_id[i]);
        }

        if (has_specific_key == 0)
        {
            // empty master_receiver_specific_key - 0 0 0 0
            buffer.insert(buffer.end(), 4, 0);
        }
        else
        {
            // master_receiver_specific_key : sequence<octet,32>
            buffer.insert(buffer.end(), 3, 0);
            buffer.push_back(key_len);
            for (uint8_t i = 0; i < key_len; i++)
            {
                buffer.push_back(key.master_receiver_specific_key[i]);
            }
        }
    }

    return buffer;
}

bool AESGCMGMAC_KeyExchange::KeyMaterialCDRDeserialize(
        KeyMaterial_AES_GCM_GMAC& buffer,
        std::vector<uint8_t>* CDR)
{
    buffer.transformation_kind.fill(0);
    buffer.master_salt.fill(0);
    buffer.master_sender_key.fill(0);
    buffer.master_receiver_specific_key.fill(0);

    // transformation kind is always 0 0 0 n
    // TODO: Check 0 values
    const uint8_t* data = CDR->data();
    const size_t size = CDR->size();

    if (size < 4)
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: message too short");
        return false;
    }

    uint8_t kind = data[3];
    buffer.transformation_kind[3] = kind;
    if (kind == 0)
    {
        // empty key material
        buffer.sender_key_id.fill(0);
        buffer.receiver_specific_key_id.fill(0);
        return true;
    }

    // 128 bits for kinds 1 and 2. 256 bits for kinds 3 and 4.
    // TODO: Check desired length
    // uint8_t desired_key_len = kind <= 2 ? 16 : 32;

    // Size of the destination key arrays.
    static constexpr size_t max_key_len = 32;

    // size_t so a large key_len cannot make the offset wrap around.
    size_t pos;
    uint8_t key_len;

    // True when [at, at + n) fits inside data.
    auto has_room = [size](size_t at, size_t n)
            {
                return n <= size && at <= size - n;
            };

    // master_salt : sequence<octet,32>
    //    seq_len would always be 0 0 0 n
    //    TODO: check 0 values
    pos = 4 + 3;  // 4 - transformation_kind. 3 - 0's
    if (!has_room(pos, 1))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: missing master_salt length");
        return false;
    }
    key_len = data[pos++];
    if (key_len > max_key_len || !has_room(pos, key_len))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: invalid master_salt length");
        return false;
    }
    memcpy(buffer.master_salt.data(), &data[pos], key_len);
    pos += key_len;

    // sender_key_id : octet[4]
    if (!has_room(pos, 4))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: missing sender_key_id");
        return false;
    }
    memcpy(buffer.sender_key_id.data(), &data[pos], 4);
    pos += 4;

    // master_sender_key : sequence<octet,32>
    //    seq_len would always be 0 0 0 n
    //    TODO: check 0 values
    pos += 3;
    if (!has_room(pos, 1))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: missing master_sender_key length");
        return false;
    }
    key_len = data[pos++];
    if (key_len > max_key_len || !has_room(pos, key_len))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: invalid master_sender_key length");
        return false;
    }
    memcpy(buffer.master_sender_key.data(), &data[pos], key_len);
    pos += key_len;

    // receiver_specific_key_id : octet[4]
    if (!has_room(pos, 4))
    {
        EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: missing receiver_specific_key_id");
        return false;
    }
    uint8_t has_specific_key = 0;
    for (uint8_t i = 0; i < 4; i++)
    {
        buffer.receiver_specific_key_id[i] = data[pos++];
        has_specific_key |= buffer.receiver_specific_key_id[i];
    }

    if (has_specific_key != 0)
    {
        // master_receiver_specific_key : sequence<octet,32>
        //    seq_len would always be 0 0 0 n
        //    TODO: check 0 values
        pos += 3;
        if (!has_room(pos, 1))
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: missing master_receiver_specific_key length");
            return false;
        }
        key_len = data[pos++];
        if (key_len > max_key_len || !has_room(pos, key_len))
        {
            EPROSIMA_LOG_WARNING(SECURITY_CRYPTO, "Malformed KeyMaterial: invalid master_receiver_specific_key length");
            return false;
        }
        memcpy(buffer.master_receiver_specific_key.data(), &data[pos], key_len);
    }

    return true;
}

/*
   std::vector<uint8_t> AESGCMGMAC_KeyExchange::aes_128_gcm_encrypt(const std::vector<uint8_t>& plaintext,
        const std::array<uint8_t,32>& key)
   {
    std::vector<uint8_t> output;

    if(plaintext.size() <= static_cast<size_t>(std::numeric_limits<int>::max()))
    {
        size_t enc_length = plaintext.size() * 3; // TODO(Ricardo) Review size.
        output.resize(enc_length, '\0');

        unsigned char tag[AES_BLOCK_SIZE];
        unsigned char iv[AES_BLOCK_SIZE];
        RAND_bytes(iv, sizeof(iv));
        std::copy(iv, iv + 16, output.begin() + 16);

        int actual_size = 0, final_size = 0;
        EVP_CIPHER_CTX* e_ctx = EVP_CIPHER_CTX_new();
        if(!EVP_EncryptInit(e_ctx, EVP_aes_128_gcm(), (const unsigned char*)key.data(), iv))
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to encrypt data. EVP_EncryptInit function returns an error");
            output.clear();
            return output;
        }
        if(!EVP_EncryptUpdate(e_ctx, &output[32], &actual_size, (const unsigned char*)plaintext.data(), static_cast<int>(plaintext.size())))
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to encrypt data. EVP_EncryptUpdate function returns an error");
            output.clear();
            return output;
        }
        if(!EVP_EncryptFinal(e_ctx, &output[32 + actual_size], &final_size))
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to encrypt data. EVP_EncryptFinal function returns an error");
            output.clear();
            return output;
        }
        EVP_CIPHER_CTX_ctrl(e_ctx, EVP_CTRL_GCM_GET_TAG, 16, tag);
        std::copy(tag, tag + 16, output.begin());
        std::copy(iv, iv + 16, output.begin() + 16);
        output.resize(32 + actual_size + final_size);
        EVP_CIPHER_CTX_free(e_ctx);
    }

    return output;
   }

   std::vector<uint8_t> AESGCMGMAC_KeyExchange::aes_128_gcm_decrypt(const std::vector<uint8_t>& crypto,
        const std::array<uint8_t,32>& key)
   {
    std::vector<uint8_t> plaintext;

    if(crypto.size() - 32 <= static_cast<size_t>(std::numeric_limits<int>::max()))
    {
        unsigned char tag[AES_BLOCK_SIZE];
        unsigned char iv[AES_BLOCK_SIZE];
        std::copy(crypto.begin(), crypto.begin() + 16, tag);
        std::copy(crypto.begin() + 16, crypto.begin() + 32, iv);
        plaintext.resize(crypto.size(), '\0');

        int actual_size = 0, final_size = 0;
        EVP_CIPHER_CTX* d_ctx = EVP_CIPHER_CTX_new();
        if(!EVP_DecryptInit(d_ctx, EVP_aes_128_gcm(), (const unsigned char*)key.data(), iv))
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to decrypt data. EVP_DecryptInit function returns an error");
            plaintext.clear();
            return plaintext;
        }
        if(!EVP_DecryptUpdate(d_ctx, &plaintext[0], &actual_size, (const unsigned char*)crypto.data() + 32, static_cast<int>(crypto.size() - 32)))
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to decrypt data. EVP_DecryptUpdate function returns an error");
            plaintext.clear();
            return plaintext;
        }
        EVP_CIPHER_CTX_ctrl(d_ctx, EVP_CTRL_GCM_SET_TAG, 16, tag);
        if(!EVP_DecryptFinal(d_ctx, &plaintext[actual_size], &final_size))
        {
            EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to decrypt data. EVP_DecryptFinal function returns an error");
            plaintext.clear();
            return plaintext;
        }
        plaintext.resize(actual_size + final_size, '\0');
        EVP_CIPHER_CTX_free(d_ctx);
    }

    return plaintext;
   }
 */
