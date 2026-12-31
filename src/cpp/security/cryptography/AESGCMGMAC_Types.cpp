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
 * @file AESGCMGMAC_Types.cpp
 */


#include <security/cryptography/AESGCMGMAC_Types.h>

#include <openssl/rand.h>

#include <fastdds/dds/log/Log.hpp>

using namespace eprosima::fastdds::rtps::security;


const char* const ParticipantKeyHandle::class_id_ = "ParticipantCryptohandle";
const char* const EntityKeyHandle::class_id_ = "EntityCryptohandle";

bool eprosima::fastdds::rtps::security::generate_random_bytes(
        uint8_t* buffer,
        int size,
        SecurityException& exception)
{
    // RAND_bytes returns 0 or -1 on failure
    if (RAND_bytes(buffer, size) != 1)
    {
        EPROSIMA_LOG_ERROR(SECURITY_CRYPTO, "Unable to generate random bytes");
        exception = SecurityException("Unable to generate random bytes");
        return false;
    }

    return true;
}
