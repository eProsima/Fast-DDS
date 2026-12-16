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

#include <security/accesscontrol/CommonParser.h>

#include <fastdds/dds/log/Log.hpp>

#include <cassert>
#include <limits>

#if TIXML2_MAJOR_VERSION >= 6
#define PRINTLINE(node) node->GetLineNum()
#define PRINTLINEPLUSONE(node) node->GetLineNum() + 1
#else
#define PRINTLINE(node) ""
#define PRINTLINEPLUSONE(node) ""
#endif // if TIXML2_MAJOR_VERSION >= 6

static const char* DomainId_str = "id";
static const char* DomainIdRange_str = "id_range";
static const char* Min_str = "min";
static const char* Max_str = "max";

using namespace eprosima::fastdds;
using namespace ::rtps::security;

/**
 * @brief Check that an element of a domain id range is the last one, logging an error otherwise.
 *
 * @param node Element of the domain id range.
 *
 * @return true if no element follows @c node.
 */
static bool is_last_element(
        tinyxml2::XMLElement* node)
{
    tinyxml2::XMLElement* next = node->NextSiblingElement();

    if (next != nullptr)
    {
        EPROSIMA_LOG_ERROR(XMLPARSER, "Unexpected " << next->Name() << " tag after " << node->Name()
                                                    << " tag. Line " << PRINTLINE(next));
        return false;
    }

    return true;
}

bool eprosima::fastdds::rtps::security::parse_domain_id_set(
        tinyxml2::XMLElement* root,
        Domains& domains)
{
    assert(root);

    bool returned_value = false;
    tinyxml2::XMLElement* node = root->FirstChildElement();

    if (node != nullptr)
    {
        returned_value = true;

        do
        {
            if (strcmp(node->Name(), DomainId_str) == 0)
            {
                uint32_t domain_id = 0;

                if (tinyxml2::XMLError::XML_SUCCESS == node->QueryUnsignedText(&domain_id))
                {
                    domains.ranges.push_back(std::make_pair(domain_id, 0));
                }
                else
                {
                    EPROSIMA_LOG_ERROR(XMLPARSER, "Invalid value of " << DomainId_str
                                                                      << " tag. Line " << PRINTLINE(node));
                    returned_value = false;
                }
            }
            else if (strcmp(node->Name(), DomainIdRange_str) == 0)
            {
                tinyxml2::XMLElement* subnode = node->FirstChildElement();

                if (subnode != nullptr)
                {
                    uint32_t min_domain_id = 0;

                    if (strcmp(subnode->Name(), Min_str) == 0)
                    {
                        if (tinyxml2::XMLError::XML_SUCCESS != subnode->QueryUnsignedText(&min_domain_id))
                        {
                            EPROSIMA_LOG_ERROR(XMLPARSER, "Invalid min value of " << DomainId_str
                                                                                  << " tag. Line "
                                                                                  << PRINTLINE(subnode));
                            returned_value = false;
                        }
                        else
                        {
                            // "Max" parameter is optional: without it, the range has no upper bound
                            uint32_t max_domain_id = std::numeric_limits<uint32_t>::max();

                            if ((subnode = subnode->NextSiblingElement()) == nullptr)
                            {
                                EPROSIMA_LOG_WARNING(XMLPARSER, DomainIdRange_str << " without " << Max_str
                                                                                  << " includes every domain from "
                                                                                  << min_domain_id << " on. Line "
                                                                                  << PRINTLINE(node));
                            }
                            // Any other tag is an error: ignoring it would leave the range without upper bound
                            else if (strcmp(subnode->Name(), Max_str) != 0)
                            {
                                EPROSIMA_LOG_ERROR(XMLPARSER, "Expected " << Max_str << " tag. Line "
                                                                          << PRINTLINE(subnode));
                                returned_value = false;
                            }
                            else if (tinyxml2::XMLError::XML_SUCCESS != subnode->QueryUnsignedText(&max_domain_id))
                            {
                                EPROSIMA_LOG_ERROR(XMLPARSER, "Invalid max value of " << DomainId_str
                                                                                      << " tag. Line "
                                                                                      << PRINTLINE(subnode));
                                returned_value = false;
                            }
                            else if (!is_last_element(subnode))
                            {
                                returned_value = false;
                            }

                            if (returned_value)
                            {
                                domains.ranges.push_back(std::make_pair(min_domain_id, max_domain_id));
                            }
                        }
                    }
                    else if (strcmp(subnode->Name(), Max_str) == 0)
                    {
                        uint32_t max_domain_id = 0;
                        if (tinyxml2::XMLError::XML_SUCCESS != subnode->QueryUnsignedText(&max_domain_id))
                        {
                            EPROSIMA_LOG_ERROR(XMLPARSER, "Invalid max value of " << DomainId_str
                                                                                  << " tag. Line "
                                                                                  << PRINTLINE(subnode));
                            returned_value = false;
                        }
                        else if (!is_last_element(subnode))
                        {
                            returned_value = false;
                        }
                        else
                        {
                            domains.ranges.push_back(std::make_pair(min_domain_id, max_domain_id));
                        }
                    }
                    else
                    {
                        EPROSIMA_LOG_ERROR(XMLPARSER, "Expected " << Min_str << " or " << Max_str << " tag. Line "
                                                                  << PRINTLINE(subnode));
                        returned_value = false;
                    }
                }
                else
                {
                    EPROSIMA_LOG_ERROR(XMLPARSER, "Expected " << Min_str << " and " << Max_str << " tags. Line "
                                                              << PRINTLINEPLUSONE(node));
                    returned_value = false;
                }
            }
            else
            {
                EPROSIMA_LOG_ERROR(XMLPARSER, "Not valid tag. Expected " << DomainId_str << " or " << DomainIdRange_str
                                                                         << " tag. Line " << PRINTLINE(
                            node));
                returned_value = false;
            }
        }
        while (returned_value && (node = node->NextSiblingElement()) != nullptr);
    }
    else
    {
        EPROSIMA_LOG_ERROR(XMLPARSER, "Minimum one " << DomainId_str << " or " << DomainIdRange_str << " tag. Line "
                                                     << PRINTLINEPLUSONE(root));
    }

    return returned_value;
}
