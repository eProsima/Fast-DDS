// Copyright 2025 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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

#include <gmock/gmock.h>
#include <gtest/gtest.h>

// Header for the unit we are testing
#include <rtps/reader/StatelessReader.hpp>

#include <fastdds/config.hpp>
#include <fastdds/dds/common/InstanceHandle.hpp>

#include <fastdds/rtps/RTPSDomain.hpp>
#include <fastdds/rtps/attributes/HistoryAttributes.hpp>
#include <fastdds/rtps/attributes/ReaderAttributes.hpp>
#include <fastdds/rtps/attributes/RTPSParticipantAttributes.hpp>
#include <fastdds/rtps/attributes/WriterAttributes.hpp>
#include <fastdds/rtps/builtin/data/TopicDescription.hpp>
#include <fastdds/rtps/common/Guid.hpp>
#include <fastdds/rtps/common/SequenceNumber.hpp>
#include <fastdds/rtps/common/Types.hpp>
#include <fastdds/rtps/history/ReaderHistory.hpp>
#include <fastdds/rtps/history/WriterHistory.hpp>
#include <fastdds/rtps/participant/RTPSParticipant.hpp>
#include <fastdds/rtps/reader/RTPSReader.hpp>
#include <fastdds/rtps/writer/RTPSWriter.hpp>

#include <rtps/builtin/data/WriterProxyData.hpp>

#ifdef FASTDDS_STATISTICS

void register_monitorservice_types_type_objects()
{
}

void register_types_type_objects()
{
}

#endif  // FASTDDS_STATISTICS

namespace eprosima {

namespace fastdds {
namespace rtps {

/* Regression test for: https://github.com/eProsima/Fast-DDS/pull/6217
   Test that checks that non empty changes (dispose, unregister, ...) with empty
   payloads are processed.
 */
TEST(StatelessReaderTests, EmptyPayloadUnregisterDisposeProcessing)
{
    RTPSParticipantAttributes part_attrs;
    RTPSParticipant* part = RTPSDomain::createParticipant(0, false, part_attrs, nullptr);

    HistoryAttributes hatt{};
    ReaderHistory reader_history(hatt);
    WriterHistory writer_history(hatt);

    ReaderAttributes reader_att{};
    reader_att.endpoint.endpointKind = READER;
    reader_att.endpoint.reliabilityKind = BEST_EFFORT;
    reader_att.endpoint.durabilityKind = VOLATILE;

    RTPSReader* reader = RTPSDomain::createRTPSReader(part, reader_att, &reader_history, nullptr);
    StatelessReader* uut = dynamic_cast<StatelessReader*>(reader);
    ASSERT_NE(uut, nullptr);

    WriterAttributes writer_att{};
    writer_att.endpoint.endpointKind = WRITER;
    writer_att.endpoint.reliabilityKind = RELIABLE;
    writer_att.endpoint.durabilityKind = TRANSIENT_LOCAL;

    RTPSWriter* writer = RTPSDomain::createRTPSWriter(part, writer_att, &writer_history, nullptr);
    ASSERT_NE(writer, nullptr);

    // Register both endpoints
    TopicDescription topic_desc;
    topic_desc.type_name = "string";
    topic_desc.topic_name = "topic";
    part->register_reader(reader, topic_desc, fastdds::dds::ReaderQos());
    part->register_writer(writer, topic_desc, fastdds::dds::WriterQos());

    // After registration, the writer should be matched
    auto writer_guid = writer->getGuid();
    EXPECT_TRUE(uut->matched_writer_is_matched(writer_guid));

    CacheChange_t change;
    change.writerGUID = writer_guid;
    change.sequenceNumber = {0, 1};
    change.serializedPayload.length = 0;
    change.instanceHandle.value[0] = 1;
    // Alive change is not actually processed, but the method returns true because
    // the sample is considered non relevant
    change.kind = ChangeKind_t::ALIVE;
    EXPECT_TRUE(uut->process_data_msg(&change));
    change.sequenceNumber++;
    // Dispose is processed
    change.kind = ChangeKind_t::NOT_ALIVE_DISPOSED;
    EXPECT_TRUE(uut->process_data_msg(&change));
    change.sequenceNumber++;
    // Unregistered is processed
    change.kind = ChangeKind_t::NOT_ALIVE_UNREGISTERED;
    EXPECT_TRUE(uut->process_data_msg(&change));
    change.sequenceNumber++;
    // Diposed and unregistered is processed
    change.kind = ChangeKind_t::NOT_ALIVE_DISPOSED_UNREGISTERED;
    EXPECT_TRUE(uut->process_data_msg(&change));
    change.sequenceNumber++;

    // Destroy the writer
    RTPSDomain::removeRTPSWriter(writer);
    // Destroy the reader
    RTPSDomain::removeRTPSReader(reader);
}

/**
 * @test Regression for Redmine issue #25677.
 */
TEST(StatelessReaderTests, ExclusiveOwnershipUnmatchedWriterProcessing)
{
    RTPSParticipantAttributes part_attrs;
    RTPSParticipant* part = RTPSDomain::createParticipant(0, false, part_attrs, nullptr);

    HistoryAttributes hatt{};
    ReaderHistory reader_history(hatt);

    ReaderAttributes reader_att{};
    reader_att.endpoint.endpointKind = READER;
    reader_att.endpoint.reliabilityKind = BEST_EFFORT;  // BEST_EFFORT -> StatelessReader
    reader_att.endpoint.durabilityKind = VOLATILE;
    reader_att.endpoint.ownershipKind = fastdds::dds::EXCLUSIVE_OWNERSHIP_QOS;
    // Accept the sample although the writer is never matched.
    reader_att.accept_messages_from_unkown_writers = true;

    RTPSReader* reader = RTPSDomain::createRTPSReader(part, reader_att, &reader_history, nullptr);
    StatelessReader* uut = dynamic_cast<StatelessReader*>(reader);
    ASSERT_NE(uut, nullptr);

    TopicDescription topic_desc;
    topic_desc.type_name = "string";
    topic_desc.topic_name = "topic";
    part->register_reader(reader, topic_desc, fastdds::dds::ReaderQos());

    // A writer GUID with a valid entityId that is NOT in matched_writers_.
    GUID_t unmatched_writer;
    unmatched_writer.guidPrefix.value[0] = 1;
    unmatched_writer.entityId.value[2] = 0x02;
    unmatched_writer.entityId.value[3] = 0x03;
    ASSERT_FALSE(uut->matched_writer_is_matched(unmatched_writer));

    // Minimal ALIVE change with payload so it reaches change_received.
    uint8_t payload[4] = {0x00, 0x01, 0x00, 0x00};
    CacheChange_t change;
    change.writerGUID = unmatched_writer;
    change.sequenceNumber = {0, 1};
    change.kind = ChangeKind_t::ALIVE;
    change.serializedPayload.data = payload;
    change.serializedPayload.length = sizeof(payload);
    change.serializedPayload.max_size = sizeof(payload);

    // Sample must be accepted and processed
    EXPECT_TRUE(uut->process_data_msg(&change));

    // Detach the stack payload so the CacheChange_t destructor does not touch the reader pool.
    change.serializedPayload.data = nullptr;
    change.serializedPayload.length = 0;
    change.serializedPayload.max_size = 0;
    change.serializedPayload.payload_owner = nullptr;

    RTPSDomain::removeRTPSReader(reader);
}

/* Regression test for https://github.com/eProsima/Fast-DDS/issues/6693
   A DATA submessage for a sequence number that already has an incomplete fragmented change
   must be discarded instead of being delivered and later completed again by the fragments.
 */
TEST(StatelessReaderTests, DataCollidingWithIncompleteDataFragIsDiscarded)
{
    RTPSParticipantAttributes part_attrs;
    RTPSParticipant* part = RTPSDomain::createParticipant(0, false, part_attrs, nullptr);

    HistoryAttributes hatt{};
    ReaderHistory reader_history(hatt);
    WriterHistory writer_history(hatt);

    ReaderAttributes reader_att{};
    reader_att.endpoint.endpointKind = READER;
    reader_att.endpoint.reliabilityKind = BEST_EFFORT;
    reader_att.endpoint.durabilityKind = VOLATILE;

    RTPSReader* reader = RTPSDomain::createRTPSReader(part, reader_att, &reader_history, nullptr);
    StatelessReader* uut = dynamic_cast<StatelessReader*>(reader);
    ASSERT_NE(uut, nullptr);

    WriterAttributes writer_att{};
    writer_att.endpoint.endpointKind = WRITER;
    writer_att.endpoint.reliabilityKind = RELIABLE;
    writer_att.endpoint.durabilityKind = TRANSIENT_LOCAL;

    RTPSWriter* writer = RTPSDomain::createRTPSWriter(part, writer_att, &writer_history, nullptr);
    ASSERT_NE(writer, nullptr);

    TopicDescription topic_desc;
    topic_desc.type_name = "string";
    topic_desc.topic_name = "topic";
    part->register_reader(reader, topic_desc, fastdds::dds::ReaderQos());
    part->register_writer(writer, topic_desc, fastdds::dds::WriterQos());

    auto writer_guid = writer->getGuid();
    ASSERT_TRUE(uut->matched_writer_is_matched(writer_guid));

    // First fragment of a 24-byte sample, split into 16-byte fragments.
    CacheChange_t fragment1;
    fragment1.writerGUID = writer_guid;
    fragment1.sequenceNumber = {0, 1};
    fragment1.kind = ChangeKind_t::ALIVE;
    fragment1.serializedPayload.reserve(16);
    fragment1.serializedPayload.length = 16;
    fragment1.setFragmentSize(16);
    ASSERT_TRUE(uut->process_data_frag_msg(&fragment1, 24, 1, 1));

    ReaderHistory* history = uut->get_history();
    ASSERT_EQ(0u, history->getHistorySize());

    // A complete DATA submessage arrives for the same sequence number.
    CacheChange_t data;
    data.writerGUID = writer_guid;
    data.sequenceNumber = {0, 1};
    data.kind = ChangeKind_t::ALIVE;
    data.serializedPayload.reserve(24);
    data.serializedPayload.length = 24;
    ASSERT_TRUE(uut->process_data_msg(&data));

    // The DATA submessage must have been discarded.
    EXPECT_EQ(0u, history->getHistorySize());

    // The remaining fragment completes the reassembly.
    CacheChange_t fragment2;
    fragment2.writerGUID = writer_guid;
    fragment2.sequenceNumber = {0, 1};
    fragment2.kind = ChangeKind_t::ALIVE;
    fragment2.serializedPayload.reserve(8);
    fragment2.serializedPayload.length = 8;
    fragment2.setFragmentSize(16);
    ASSERT_TRUE(uut->process_data_frag_msg(&fragment2, 24, 2, 1));
    EXPECT_EQ(1u, history->getHistorySize());

    RTPSDomain::removeRTPSWriter(writer);
    RTPSDomain::removeRTPSReader(reader);
}

} // namespace rtps
} // namespace fastdds
} // namespace eprosima

int main(
        int argc,
        char** argv)
{
    testing::InitGoogleMock(&argc, argv);
    return RUN_ALL_TESTS();
}
