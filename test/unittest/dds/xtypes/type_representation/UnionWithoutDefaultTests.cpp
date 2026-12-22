// Copyright 2026 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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
 * Regression tests for GHSA-pfrm-c2hm-5mrc.
 *
 * A union generated from an IDL without a `default:` case calls _default() when it deserializes a discriminator that
 * does not select any member. The selected member was destroyed there, and destroyed again afterwards.
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <fastdds/dds/xtypes/type_representation/TypeObject.hpp>
#include <fastdds/rtps/common/SerializedPayload.hpp>

#include <fastdds/builtin/type_lookup_service/detail/TypeLookupTypes.hpp>
#include <statistics/types/monitorservice_types.hpp>
#include <statistics/types/types.hpp>

#include "../../../../dds-types-test/unionsPubSubTypes.hpp"

using namespace eprosima::fastdds;

/**
 * Check that the member of a union is destroyed only once when the union ends up without a selected member.
 *
 * @param with_member  Union with a selected member that owns memory.
 */
template<typename Union>
static void check_member_is_destroyed_once(
        const Union& with_member)
{
    Union no_member;
    no_member._default();

    // The destructor should not destroy the member again
    {
        Union data(with_member);
        data._default();
        EXPECT_EQ(no_member, data);
    }

    // Neither should selecting no member again
    {
        Union data(with_member);
        data._default();
        data._default();
        EXPECT_EQ(no_member, data);
    }

    // Neither should selecting a member
    {
        Union data(with_member);
        data._default();
        data = with_member;
        EXPECT_EQ(with_member, data);
    }
}

static dds::xtypes::TypeObject complete_type_object()
{
    dds::xtypes::CompleteStructType struct_type;
    struct_type.member_seq().resize(1);
    dds::xtypes::CompleteTypeObject complete;
    complete.struct_type(struct_type);
    dds::xtypes::TypeObject type_object;
    type_object.complete(complete);
    return type_object;
}

TEST(UnionWithoutDefaultTests, type_object)
{
    check_member_is_destroyed_once(complete_type_object());
}

TEST(UnionWithoutDefaultTests, type_lookup_service)
{
    using namespace eprosima::fastdds::dds::builtin;

    TypeLookup_getTypes_In get_types_in;
    get_types_in.type_ids().resize(1);
    TypeLookup_getTypeDependencies_In get_dependencies_in;
    get_dependencies_in.type_ids().resize(1);

    TypeLookup_Call call;
    call.getTypes(get_types_in);
    check_member_is_destroyed_once(call);
    call.getTypeDependencies(get_dependencies_in);
    check_member_is_destroyed_once(call);

    dds::xtypes::TypeIdentifierTypeObjectPair pair;
    pair.type_object(complete_type_object());
    TypeLookup_getTypes_Out get_types_out;
    get_types_out.types().push_back(pair);
    TypeLookup_getTypes_Result get_types_result;
    get_types_result.result(get_types_out);
    check_member_is_destroyed_once(get_types_result);

    TypeLookup_getTypeDependencies_Out get_dependencies_out;
    get_dependencies_out.dependent_typeids().resize(1);
    TypeLookup_getTypeDependencies_Result get_dependencies_result;
    get_dependencies_result.result(get_dependencies_out);
    check_member_is_destroyed_once(get_dependencies_result);

    TypeLookup_Return type_lookup_return;
    type_lookup_return.getType(get_types_result);
    check_member_is_destroyed_once(type_lookup_return);
    type_lookup_return.getTypeDependencies(get_dependencies_result);
    check_member_is_destroyed_once(type_lookup_return);
}

TEST(UnionWithoutDefaultTests, statistics)
{
    statistics::PhysicalData physical_data;
    physical_data.host(std::string(100, 'A'));
    statistics::Data data;
    data.physical_data(physical_data);
    check_member_is_destroyed_once(data);
}

TEST(UnionWithoutDefaultTests, monitor_service)
{
    statistics::MonitorServiceData data;
    data.connection_list(std::vector<statistics::Connection>(1));
    check_member_is_destroyed_once(data);
}

/**
 * Deserialize into the same object a string, and then two unknown discriminators, as a DataReader does when the
 * application always takes into the same sample.
 */
TEST(UnionWithoutDefaultTests, user_type_with_unknown_discriminators)
{
    UnionStringPubSubType type;

    auto deserialize = [&type](std::int32_t discriminator, const std::string& text, UnionString& sample)
            {
                // Plain XCDR1. A sample with an unknown discriminator ends right after it.
                std::vector<rtps::octet> cdr = {0x00, 0x00, 0x00, 0x00};
#if !FASTDDS_IS_BIG_ENDIAN_TARGET
                cdr[1] = 0x01;
#endif // !FASTDDS_IS_BIG_ENDIAN_TARGET
                auto append = [&cdr](const void* value, std::size_t size)
                        {
                            const rtps::octet* bytes = static_cast<const rtps::octet*>(value);
                            cdr.insert(cdr.end(), bytes, bytes + size);
                        };
                append(&discriminator, sizeof(discriminator));
                if (!text.empty())
                {
                    const std::uint32_t length = static_cast<std::uint32_t>(text.size() + 1);
                    append(&length, sizeof(length));
                    append(text.c_str(), length);
                }

                rtps::SerializedPayload_t payload(static_cast<std::uint32_t>(cdr.size()));
                std::memcpy(payload.data, cdr.data(), cdr.size());
                payload.length = static_cast<std::uint32_t>(cdr.size());
                return type.deserialize(payload, &sample);
            };

    const std::string text(40, 'A');
    UnionString sample;
    ASSERT_TRUE(deserialize(13, text, sample));
    EXPECT_EQ(text, sample.var_union_string().n());

    deserialize(0, "", sample);
    EXPECT_ANY_THROW(sample.var_union_string().n());
    deserialize(0, "", sample);
    EXPECT_ANY_THROW(sample.var_union_string().n());

    // The object can still be used
    ASSERT_TRUE(deserialize(13, text, sample));
    EXPECT_EQ(text, sample.var_union_string().n());
}

int main(
        int argc,
        char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
