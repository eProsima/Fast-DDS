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

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include <fastdds/rtps/RTPSDomain.hpp>
#include <fastdds/rtps/attributes/RTPSParticipantAttributes.hpp>
#include <fastdds/rtps/common/CacheChange.hpp>
#include <fastdds/rtps/common/Guid.hpp>
#include <fastdds/rtps/common/InstanceHandle.hpp>
#include <fastdds/rtps/history/WriterHistory.hpp>
#include <fastdds/rtps/participant/RTPSParticipant.hpp>

#include <rtps/builtin/BuiltinProtocols.h>
#include <rtps/builtin/discovery/database/DiscoveryDataBase.hpp>
#include <rtps/builtin/discovery/endpoint/EDPServer.hpp>
#include <rtps/builtin/discovery/participant/PDPServer.hpp>
#include <rtps/domain/RTPSDomainImpl.hpp>
#include <rtps/participant/RTPSParticipantImpl.hpp>
#include <rtps/writer/StatefulWriter.hpp>

namespace eprosima {
namespace fastdds {
namespace rtps {

namespace {

GuidPrefix_t make_prefix(
        uint8_t tag)
{
    GuidPrefix_t prefix;
    for (size_t i = 0; i < GuidPrefix_t::size; ++i)
    {
        prefix.value[i] = static_cast<octet>(tag);
    }
    return prefix;
}

GUID_t make_endpoint_guid(
        const GuidPrefix_t& prefix,
        uint8_t index,
        bool is_reader)
{
    EntityId_t entity_id;
    entity_id.value[0] = 0x00;
    entity_id.value[1] = 0x00;
    entity_id.value[2] = static_cast<octet>(index);
    // Standard RTPS user-defined NO_KEY entity kinds: 0x04 = reader, 0x03 = writer
    entity_id.value[3] = is_reader ? 0x04 : 0x03;
    return GUID_t(prefix, entity_id);
}

bool history_contains_guid(
        WriterHistory* history,
        const GUID_t& target,
        ChangeKind_t kind)
{
    for (auto it = history->changesBegin(); it != history->changesEnd(); ++it)
    {
        if (iHandle2GUID((*it)->instanceHandle) == target && (*it)->kind == kind)
        {
            return true;
        }
    }
    return false;
}

size_t history_count_prefix(
        WriterHistory* history,
        const GuidPrefix_t& prefix)
{
    size_t count = 0;
    for (auto it = history->changesBegin(); it != history->changesEnd(); ++it)
    {
        if (iHandle2GUID((*it)->instanceHandle).guidPrefix == prefix)
        {
            ++count;
        }
    }
    return count;
}

class DiscoveryServerDisposalTest : public ::testing::Test
{
protected:

    void SetUp() override
    {
        RTPSParticipantAttributes pattr;
        pattr.builtin.discovery_config.discoveryProtocol = DiscoveryProtocol::SERVER;
        pattr.builtin.discovery_config.leaseDuration = dds::c_TimeInfinite;
        Locator_t loc;
        IPLocator::setIPv4(loc, "127.0.0.1");
        loc.port = 11888;
        pattr.builtin.metatrafficUnicastLocatorList.push_back(loc);

        participant_ = RTPSDomain::createParticipant(0, pattr);
        ASSERT_NE(participant_, nullptr);

        impl_ = RTPSDomainImpl::get_instance()->find_participant(participant_->getGuid());
        ASSERT_NE(impl_, nullptr);
        pdp_ = dynamic_cast<PDPServer*>(impl_->pdp());
        ASSERT_NE(pdp_, nullptr);
        edp_ = dynamic_cast<EDPServer*>(pdp_->get_edp());
        ASSERT_NE(edp_, nullptr);
    }

    void TearDown() override
    {
        if (participant_ != nullptr)
        {
            RTPSDomain::removeRTPSParticipant(participant_);
            participant_ = nullptr;
        }
    }

    RTPSParticipant* participant_ = nullptr;
    RTPSParticipantImpl* impl_ = nullptr;
    PDPServer* pdp_ = nullptr;
    EDPServer* edp_ = nullptr;
};

} // namespace

TEST_F(DiscoveryServerDisposalTest, ReaderDisposalPreservesSiblingReaderAnnouncements)
{
    WriterHistory* sub_history = edp_->subscriptions_writer_.second;
    StatefulWriter* sub_writer = edp_->subscriptions_writer_.first;
    ASSERT_NE(sub_history, nullptr);
    ASSERT_NE(sub_writer, nullptr);

    GuidPrefix_t participant_r = make_prefix(0x21);
    GuidPrefix_t participant_w = make_prefix(0x22);
    GUID_t reader_t = make_endpoint_guid(participant_r, 1, true);
    GUID_t reader_x = make_endpoint_guid(participant_r, 2, true);
    GUID_t reader_other = make_endpoint_guid(participant_w, 1, true);

    CacheChange_t* ch_t = sub_history->create_change(0, ALIVE, InstanceHandle_t(reader_t));
    CacheChange_t* ch_x = sub_history->create_change(0, ALIVE, InstanceHandle_t(reader_x));
    CacheChange_t* ch_other = sub_history->create_change(0, ALIVE, InstanceHandle_t(reader_other));
    ASSERT_NE(ch_t, nullptr);
    ASSERT_NE(ch_x, nullptr);
    ASSERT_NE(ch_other, nullptr);
    ASSERT_TRUE(sub_history->add_change(ch_t));
    ASSERT_TRUE(sub_history->add_change(ch_x));
    ASSERT_TRUE(sub_history->add_change(ch_other));

    // Dispose reader X on participant R via EDPServer::process_disposal
    CacheChange_t* disposal_x = sub_history->create_change(
        0, NOT_ALIVE_DISPOSED_UNREGISTERED, InstanceHandle_t(reader_x));
    ASSERT_NE(disposal_x, nullptr);
    disposal_x->writerGUID = sub_writer->getGuid();

    ddb::DiscoveryDataBase ddb(participant_->getGuid().guidPrefix);
    ASSERT_TRUE(edp_->process_disposal(disposal_x, ddb, participant_r, true));

    // Sibling reader T on the same participant MUST remain ALIVE in history for retransmission
    EXPECT_TRUE(history_contains_guid(sub_history, reader_t, ALIVE));
    // Disposed reader X's ALIVE announcement MUST be gone, and its disposal published
    EXPECT_FALSE(history_contains_guid(sub_history, reader_x, ALIVE));
    EXPECT_TRUE(history_contains_guid(sub_history, reader_x, NOT_ALIVE_DISPOSED_UNREGISTERED));
    // Unrelated participant's reader MUST remain untouched
    EXPECT_TRUE(history_contains_guid(sub_history, reader_other, ALIVE));

    // Counterexample: deleting the entire participant still performs prefix-wide cleanup
    {
        std::unique_lock<RecursiveTimedMutex> lock(sub_writer->getMutex());
        ddb.remove_related_alive_from_history_nts(sub_history, participant_r);
    }
    EXPECT_EQ(history_count_prefix(sub_history, participant_r), 0u);
    EXPECT_TRUE(history_contains_guid(sub_history, reader_other, ALIVE));

    // Release changes removed with release=false
    sub_history->release_change(ch_x);
    sub_history->release_change(ch_t);
    sub_history->release_change(disposal_x);
    ddb.disable();
}

TEST_F(DiscoveryServerDisposalTest, WriterAndReaderDisposalSchedulesPreserveSiblings)
{
    ddb::DiscoveryDataBase ddb(participant_->getGuid().guidPrefix);

    for (bool is_reader : {true, false})
    {
        WriterHistory* history = is_reader ? edp_->subscriptions_writer_.second : edp_->publications_writer_.second;
        StatefulWriter* writer = is_reader ? edp_->subscriptions_writer_.first : edp_->publications_writer_.first;
        ASSERT_NE(history, nullptr);
        ASSERT_NE(writer, nullptr);

        // 100 schedules per direction verifying sibling preservation and zero resurrection
        for (uint32_t iter = 0; iter < 100u; ++iter)
        {
            GuidPrefix_t part_prefix = make_prefix(static_cast<uint8_t>(0x40 + (iter % 64)));
            GUID_t ep_t = make_endpoint_guid(part_prefix, static_cast<uint8_t>((iter % 100) + 1), is_reader);
            GUID_t ep_x = make_endpoint_guid(part_prefix, static_cast<uint8_t>((iter % 100) + 101), is_reader);

            CacheChange_t* ch_t = history->create_change(0, ALIVE, InstanceHandle_t(ep_t));
            CacheChange_t* ch_x = history->create_change(0, ALIVE, InstanceHandle_t(ep_x));
            ASSERT_NE(ch_t, nullptr);
            ASSERT_NE(ch_x, nullptr);
            ASSERT_TRUE(history->add_change(ch_t));
            ASSERT_TRUE(history->add_change(ch_x));

            CacheChange_t* disposal_x = history->create_change(
                0, NOT_ALIVE_DISPOSED_UNREGISTERED, InstanceHandle_t(ep_x));
            ASSERT_NE(disposal_x, nullptr);
            disposal_x->writerGUID = writer->getGuid();

            ASSERT_TRUE(edp_->process_disposal(disposal_x, ddb, part_prefix, true));

            EXPECT_TRUE(history_contains_guid(history, ep_t, ALIVE));
            EXPECT_FALSE(history_contains_guid(history, ep_x, ALIVE));
            EXPECT_TRUE(history_contains_guid(history, ep_x, NOT_ALIVE_DISPOSED_UNREGISTERED));

            // Clean up iteration changes via prefix-wide removal (participant departure)
            {
                std::unique_lock<RecursiveTimedMutex> lock(writer->getMutex());
                ddb.remove_related_alive_from_history_nts(history, part_prefix);
            }
            EXPECT_EQ(history_count_prefix(history, part_prefix), 0u);

            history->release_change(ch_x);
            history->release_change(ch_t);
            history->release_change(disposal_x);
        }
    }
    ddb.disable();
}

} // namespace rtps
} // namespace fastdds
} // namespace eprosima

int main(
        int argc,
        char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
