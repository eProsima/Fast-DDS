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
 * @file ParticipantProxyData.h
 */
#ifndef _FASTDDS_RTPS_BUILTIN_DATA_PARTICIPANTPROXYDATA_H_
#define _FASTDDS_RTPS_BUILTIN_DATA_PARTICIPANTPROXYDATA_H_

#include <fastdds/rtps/common/VendorId_t.hpp>
#include <fastrtps/rtps/attributes/RTPSParticipantAllocationAttributes.hpp>
#include <fastrtps/rtps/common/CDRMessage_t.h>
#include <fastrtps/rtps/common/Guid.h>
#include <fastrtps/rtps/common/Locator.h>
#include <fastrtps/rtps/common/RemoteLocators.hpp>
#include <fastrtps/rtps/common/Token.h>
#if HAVE_SECURITY
#include <fastrtps/rtps/security/accesscontrol/ParticipantSecurityAttributes.h>
#endif // if HAVE_SECURITY

namespace eprosima {
namespace fastrtps {
namespace rtps {

class ReaderProxyData;
class WriterProxyData;

template<class Proxy>
class ProxyHashTable;

class ParticipantProxyData
{
public:

    ParticipantProxyData(
            const RTPSParticipantAllocationAttributes& allocation = c_default_RTPSParticipantAllocationAttributes)
        : m_availableBuiltinEndpoints(0)
        , metatraffic_locators(allocation.locators.max_unicast_locators, allocation.locators.max_multicast_locators)
        , default_locators(allocation.locators.max_unicast_locators, allocation.locators.max_multicast_locators)
        , m_VendorId(c_VendorId_Unknown)
    {
    }

    ~ParticipantProxyData()
    {
    }

    void copy(
            const ParticipantProxyData& pdata)
    {
        *this = pdata;
    }

    bool writeToCDRMessage(
            CDRMessage_t* /*msg*/,
            bool /*write_encapsulation*/)
    {
        return true;
    }

    bool readFromCDRMessage(
            CDRMessage_t* /*msg*/,
            fastdds::rtps::VendorId_t /*source_vendor_id*/)
    {
        return true;
    }

    GUID_t m_guid;
    uint32_t m_availableBuiltinEndpoints;
    RemoteLocatorList metatraffic_locators;
    RemoteLocatorList default_locators;
    fastdds::rtps::VendorId_t m_VendorId;
    ProxyHashTable<ReaderProxyData>* m_readers = nullptr;
    ProxyHashTable<WriterProxyData>* m_writers = nullptr;
#if HAVE_SECURITY
    IdentityToken identity_token_;
    PermissionsToken permissions_token_;
    security::ParticipantSecurityAttributesMask security_attributes_ = 0UL;
    security::PluginParticipantSecurityAttributesMask plugin_security_attributes_ = 0UL;
#endif // if HAVE_SECURITY
};

} // namespace rtps
} // namespace fastrtps
} // namespace eprosima

#endif // _FASTDDS_RTPS_BUILTIN_DATA_PARTICIPANTPROXYDATA_H_
