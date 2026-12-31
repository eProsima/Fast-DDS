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

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_set>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#define TEST_FRIENDS \
    FRIEND_TEST(WriterProxyTests, MissingChangesUpdate); \
    FRIEND_TEST(WriterProxyTests, LostChangesUpdate); \
    FRIEND_TEST(WriterProxyTests, ReceivedChangeSet); \
    FRIEND_TEST(WriterProxyTests, IrrelevantChangeSet); \
    FRIEND_TEST(WriterProxyTests, GapIgnoredUntilHeartbeat); \
    FRIEND_TEST(WriterProxyTests, MaliciousHeartbeatHighSN); \
    FRIEND_TEST(WriterProxyTests, HugeNumberOfMissingChanges); \
    FRIEND_TEST(WriterProxyTests, HeartbeatCountWrapAround); \
    FRIEND_TEST(WriterProxyTests, HeartbeatCountInitialValuesAndHalfRange); \
    FRIEND_TEST(WriterProxyTests, HeartbeatCountRolloverScheduleMatrix);

#include <fastdds/rtps/reader/RTPSReader.hpp>

#include <rtps/builtin/data/WriterProxyData.hpp>
#include <rtps/participant/RTPSParticipantImpl.hpp>
#include <mock/rtps/reader/StatefulReaderMock.hpp>
#include <rtps/reader/StatefulReader.hpp>
#include <rtps/reader/WriterProxy.h>
#include <rtps/reader/WriterProxy.cpp>
#include <rtps/resources/TimedEvent.h>

#include <mock/rtps/resources/TimedEventMock.hpp>

#include "../../common/operators.hpp"

namespace eprosima {
namespace fastdds {
namespace rtps {

using mock::mock_of;

TEST(WriterProxyTests, MissingChangesUpdate)
{
    using ::testing::ReturnRef;
    using ::testing::Eq;
    using ::testing::Ref;
    using ::testing::Const;

    WriterProxyData wattr( 4u, 1u );
    TestStatefulReader readerMock; // avoid annoying uninteresting call warnings

    // Testing the Timed events are properly configured
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    wproxy.start(wattr, SequenceNumber_t());

    // 1. Simulate initial acknack
    SequenceNumberSet_t t1(SequenceNumber_t(0, 0));
    EXPECT_CALL(mock::mock_of(&readerMock), simp_send_acknack(t1)).Times(1u);
    wproxy.perform_initial_ack_nack();

    // 2. Simulate Writer initial HEARTBEAT if there is a single sample in writer's history
    // According to RTPS Wire spec 8.3.7.5.3 firstSN.value and lastSN.value cannot be 0 or negative
    // and lastSN.value < firstSN.value
    bool assert_liveliness = false;
    uint32_t heartbeat_count = 1;
    int32_t current_sample_lost = 0;
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 1),
        SequenceNumber_t(0, 1),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    SequenceNumberSet_t t2 (SequenceNumber_t(0, 1));
    t2.add(SequenceNumber_t(0, 1));
    ASSERT_THAT(t2, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(), wproxy.available_changes_max());
    ASSERT_EQ(0u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 1)));
    ASSERT_EQ(1u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 2)));
    ASSERT_EQ(0, current_sample_lost);

    // 3. Simulate reception of a HEARTBEAT after two more samples are added to the writer's history
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 1),
        SequenceNumber_t(0, 3),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    t2.add(SequenceNumber_t(0, 2));
    t2.add(SequenceNumber_t(0, 3));
    ASSERT_THAT(t2, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(), wproxy.available_changes_max());
    ASSERT_EQ(0u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 1)));
    ASSERT_EQ(1u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 2)));
    ASSERT_EQ(2u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 3)));
    ASSERT_EQ(3u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)));
    ASSERT_EQ(0, current_sample_lost);

    // 4. Simulate reception of a DATA(6).
    wproxy.received_change_set(SequenceNumber_t(0, 6));

    // According to the RTPS standard, sequence numbers 4 and 5 would be unknown,
    // but henceforth we don't differentiate between unknown and missing
    t2.add(SequenceNumber_t(0, 4));
    t2.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t2, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(), wproxy.available_changes_max());
    ASSERT_EQ(4u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 5)));
    ASSERT_EQ(5u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 6)));
    ASSERT_EQ(5u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)));
    ASSERT_EQ(0, current_sample_lost);

    // 5. Simulate reception of a HEARTBEAT(1,6)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 1),
        SequenceNumber_t(0, 6),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    ASSERT_THAT(t2, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(), wproxy.available_changes_max());
    ASSERT_EQ(4u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 5)));
    ASSERT_EQ(5u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 6)));
    ASSERT_EQ(5u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)));
    ASSERT_EQ(0, current_sample_lost);

    // 5. Simulate reception of a HEARTBEAT(1,7)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 1),
        SequenceNumber_t(0, 7),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    t2.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t2, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(), wproxy.available_changes_max());
    ASSERT_EQ(4u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 5)));
    ASSERT_EQ(5u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 6)));
    ASSERT_EQ(5u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)));
    ASSERT_EQ(6u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 8)));
    ASSERT_EQ(0, current_sample_lost);

    // 6. Simulate reception of all missing DATA
    wproxy.received_change_set(SequenceNumber_t(0, 1));
    wproxy.received_change_set(SequenceNumber_t(0, 2));
    wproxy.received_change_set(SequenceNumber_t(0, 3));
    wproxy.received_change_set(SequenceNumber_t(0, 4));
    wproxy.received_change_set(SequenceNumber_t(0, 5));

    SequenceNumberSet_t t6(SequenceNumber_t(0, 7));
    t6.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t6, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 6), wproxy.available_changes_max());
    ASSERT_EQ(0u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)));
    ASSERT_EQ(1u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 8)));
    ASSERT_EQ(0, current_sample_lost);

    // 7. Simulate reception of a faulty HEARTBEAT with a lower last sequence number (4)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 1),
        SequenceNumber_t(0, 4),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    ASSERT_THAT(t6, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 6), wproxy.available_changes_max());
    ASSERT_EQ(0, current_sample_lost);

    // 8. Simulate reception of DATA(8) and DATA(10)
    wproxy.received_change_set(SequenceNumber_t(0, 8));
    wproxy.received_change_set( SequenceNumber_t(0, 10));

    // According to the RTPS standard, sequence numbers 7 and 9 would be unknown,
    // but henceforth we don't differentiate between unknown and missing
    t6.add(SequenceNumber_t(0, 7));
    t6.add(SequenceNumber_t(0, 9));
    ASSERT_THAT(t6, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 6), wproxy.available_changes_max());
    ASSERT_EQ(4u, wproxy.number_of_changes_from_writer());
    ASSERT_EQ(1u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)));
    ASSERT_EQ(2u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 11)));
    ASSERT_EQ(0, current_sample_lost);

    // 9. Simulate reception of HEARTBEAT(1,10)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t( 0, 1 ),
        SequenceNumber_t( 0, 10 ),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    t6.add(SequenceNumber_t(0, 6));
    t6.add(SequenceNumber_t(0, 7));
    t6.add(SequenceNumber_t(0, 9));
    ASSERT_THAT(t6, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 6), wproxy.available_changes_max());
    ASSERT_EQ(0, current_sample_lost);

    // 10. Simulate reception of HEARTBEAT(11,0)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t( 0, 11 ),
        SequenceNumber_t( 0, 0 ),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    ASSERT_EQ(SequenceNumber_t(0, 10), wproxy.available_changes_max());
    ASSERT_EQ(2, current_sample_lost);

}

TEST(WriterProxyTests, LostChangesUpdate)
{
    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    wproxy.start(wattr, SequenceNumber_t());

    // 1. Simulate reception of a HEARTBEAT(3,3)
    uint32_t heartbeat_count = 1;
    bool assert_liveliness = false;
    int32_t current_sample_lost = 0;
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 3),
        SequenceNumber_t(0, 3),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    SequenceNumberSet_t t1(SequenceNumber_t(0, 3));
    t1.add(SequenceNumber_t(0, 3));
    ASSERT_THAT(t1, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 2), wproxy.available_changes_max());
    ASSERT_EQ(1u, wproxy.number_of_changes_from_writer());
    ASSERT_EQ(1u, wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)));
    ASSERT_EQ(0, current_sample_lost);

    // 2. Simulate reception of a DATA(5) follow by a HEARTBEAT(5,5)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.received_change_set(SequenceNumber_t(0, 5));
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 5),
        SequenceNumber_t(0, 5),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    ASSERT_THAT( SequenceNumberSet_t(SequenceNumber_t( 0, 6)), wproxy.missing_changes());
    ASSERT_EQ( SequenceNumber_t( 0, 5 ), wproxy.available_changes_max());
    ASSERT_EQ( 0u, wproxy.number_of_changes_from_writer());
    ASSERT_EQ( 0u, wproxy.unknown_missing_changes_up_to( SequenceNumber_t( 0, 5 )));
    ASSERT_EQ(2, current_sample_lost);

    // 3. Simulate reception of a faulty HEARTBEAT with a lower first sequence number (4)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 4),
        SequenceNumber_t(0, 5),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    ASSERT_THAT(SequenceNumberSet_t( SequenceNumber_t(0, 6)), wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 5), wproxy.available_changes_max());
    ASSERT_EQ(0u, wproxy.unknown_missing_changes_up_to( SequenceNumber_t(0, 5)));
    ASSERT_EQ(0, current_sample_lost);

    // 4. Simulate reception of a DATA(7)
    // According to the RTPS standard, sequence number 5 would be missing and 6 would be unknown,
    // but henceforth we don't differentiate between unknown and missing thus we add 6 to the SequenceNumberSet_t
    wproxy.received_change_set( SequenceNumber_t(0, 7));

    SequenceNumberSet_t t4(SequenceNumber_t(0, 6));
    t4.add(SequenceNumber_t(0, 6));
    ASSERT_THAT(t4, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 5), wproxy.available_changes_max());
    ASSERT_EQ(2u, wproxy.number_of_changes_from_writer());
    ASSERT_EQ(1u, wproxy.unknown_missing_changes_up_to( SequenceNumber_t(0, 8)));

    // 5. Simulate reception of a HEARTBEAT(8,8)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 8),
        SequenceNumber_t(0, 8),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    SequenceNumberSet_t t5(SequenceNumber_t(0, 8));
    t5.add(SequenceNumber_t(0, 8));
    ASSERT_THAT(t5, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 7), wproxy.available_changes_max());
    ASSERT_EQ(1, current_sample_lost);

    // 6. Simulate reception of a HEARTBEAT(10,10)
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 10),
        SequenceNumber_t(0, 10),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    SequenceNumberSet_t t6(SequenceNumber_t(0, 10));
    t6.add(SequenceNumber_t(0, 10));
    ASSERT_THAT(t6, wproxy.missing_changes());
    ASSERT_EQ(SequenceNumber_t(0, 9), wproxy.available_changes_max());
    ASSERT_EQ(2, current_sample_lost);
}

TEST(WriterProxyTests, ReceivedChangeSet)
{
    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock,
            RemoteLocatorsAllocationAttributes(),
            ResourceLimitedContainerConfig());

    /// Tests that initial acknack timed event is updated with new interval
    /// Tests that heartbeat response timed event is updated with new interval
    /// Tests that initial acknack timed event is started

    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    wproxy.start(wattr, SequenceNumber_t());

    // 1. Writer proxy receives DATA with sequence number 3
    // Sequence number 1 should be UNKNOWN
    // Sequence number 2 should be UNKNOWN
    // Sequence number 3 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 3));

    // According to the RTPS standard, sequence numbers 1 and 2 would be
    // unknown, but henceforth we don't differentiate between unknown and missing
    SequenceNumberSet_t t1(SequenceNumber_t(0, 1));
    t1.add(SequenceNumber_t(0, 1));
    t1.add(SequenceNumber_t(0, 2));
    ASSERT_THAT(t1, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 3u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)), 2u);

    // 2. Writer proxy receives DATA with sequence number 6
    // Sequence number 1 should be UNKNOWN
    // Sequence number 2 should be UNKNOWN
    // Sequence number 3 should be RECEIVED
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 6));

    // According to the RTPS standard, sequence numbers 1,2, 4 and 5 would be
    // unknown, but henceforth we don't differentiate between unknown and missing
    t1.add(SequenceNumber_t(0, 4));
    t1.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t1, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 6u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)), 2u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 4u);

    // 3. Writer proxy receives DATA with sequence number 2
    // Sequence number 1 should be UNKNOWN
    // Sequence number 2 should be RECEIVED
    // Sequence number 3 should be RECEIVED
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 2));

    // According to the RTPS standard, sequence numbers 1, 4 and 5 would be
    // unknown, but henceforth we don't differentiate between unknown and missing
    SequenceNumberSet_t t3(SequenceNumber_t(0, 1));
    t3.add(SequenceNumber_t(0, 1));
    t3.add(SequenceNumber_t(0, 4));
    t3.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t3, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 6u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)), 1u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 3u);

    // 4. Writer proxy receives DATA with sequence number 1
    // Sequence number 1 should be RECEIVED
    // Sequence number 2 should be RECEIVED
    // Sequence number 3 should be RECEIVED
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 1));

    // According to the RTPS standard, sequence numbers 4 and 5 would be
    // unknown, but henceforth we don't differentiate between unknown and missing
    SequenceNumberSet_t t4(SequenceNumber_t(0, 4));
    t4.add(SequenceNumber_t(0, 4));
    t4.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t4, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 3u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 2u);

    // 5. Simulate reception of a HEARTBEAT(4,6)
    // Sequence number 1 should be LOST
    // Sequence number 2 should be LOST
    // Sequence number 3 should be LOST
    // Sequence number 4 should be MISSING
    // Sequence number 5 should be MISSING
    // Sequence number 6 should be RECEIVED
    bool assert_liveliness = false;
    uint32_t heartbeat_count = 1;
    int32_t current_sample_lost = 0;
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1u);
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 4),
        SequenceNumber_t(0, 6),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    ASSERT_THAT(t4, wproxy.missing_changes());
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 3u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 2u);
    ASSERT_EQ(0, current_sample_lost);

    // 6. Writer proxy receives DATA with sequence number 8
    // Sequence number 4 should be MISSING
    // Sequence number 5 should be MISSING
    // Sequence number 6 should be RECEIVED
    // Sequence number 7 should be UNKNOWN
    // Sequence number 8 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 8));

    // According to the RTPS standard, sequence numbers 4 and 5 should be MISSING and 7 should be UNKNOWN
    // but henceforth we don't differentiate between UNKNOWN and MISSING
    t4.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t4, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 5u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 2u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 3u);

    // 7. Writer proxy receives DATA with sequence number 4
    // Sequence number 4 should be RECEIVED
    // Sequence number 5 should be MISSING
    // Sequence number 6 should be RECEIVED
    // Sequence number 7 should be UNKNOWN
    // Sequence number 8 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 4));

    // According to the RTPS standard, sequence number 5 should be MISSING and 7 should be UNKNOWN
    // but henceforth we don't differentiate between UNKNOWN and MISSING
    SequenceNumberSet_t t7(SequenceNumber_t(0, 5));
    t7.add(SequenceNumber_t(0, 5));
    t7.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t7, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 4u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 1u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 2u);

    // 8. Writer proxy receives DATA with sequence number 5
    // Sequence number 5 should be RECEIVED
    // Sequence number 6 should be RECEIVED
    // Sequence number 7 should be UNKNOWN
    // Sequence number 8 should be RECEIVED
    wproxy.received_change_set(SequenceNumber_t(0, 5));

    // According to the RTPS standard, sequence number 7 should be UNKNOWN
    // but henceforth we don't differentiate between UNKNOWN and MISSING
    SequenceNumberSet_t t8(SequenceNumber_t(0, 7));
    t8.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t8, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 2u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 1u);

    // 9. Writer proxy receives DATA with sequence sequence number 7
    // No changes from writer
    wproxy.received_change_set(SequenceNumber_t(0, 7));

    ASSERT_THAT(SequenceNumberSet_t(), wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 0u);
}

TEST(WriterProxyTests, IrrelevantChangeSet)
{
    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    wproxy.start(wattr, SequenceNumber_t());

    auto test_step = [](
        WriterProxy& wproxy,
        const SequenceNumber_t& start,
        const SequenceNumberSet_t& gap_list)
            {
                SequenceNumber_t out_start;
                SequenceNumberSet_t out_gap_list;
                if (wproxy.process_gap(start, gap_list, out_start, out_gap_list))
                {
                    EXPECT_GE(out_start, start);
                    EXPECT_GT(out_gap_list.base(), start);
                    EXPECT_LE(out_gap_list.base(), gap_list.base());
                }
            };

    // A Heartbeat must precede every GAP for the reader to learn the writer's sequence number range
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(::testing::AnyNumber());
    bool assert_liveliness = false;
    uint32_t heartbeat_count = 1;
    int32_t current_sample_lost = 0;

    // Heartbeat announcing the writer has data up to sequence number 3.
    wproxy.process_heartbeat(heartbeat_count++, SequenceNumber_t(0, 1), SequenceNumber_t(0, 3),
            false, false, false, assert_liveliness, current_sample_lost);

    // 1. Simulate reception of a GAP message for sequence number 3.
    // Sequence number 1 should be UNKNOWN
    // Sequence number 2 should be UNKNOWN
    // Sequence number 3 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 3), SequenceNumberSet_t(SequenceNumber_t(0, 4)));

    // According to the RTPS standard, sequence numbers 1 and 2 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    SequenceNumberSet_t t1(SequenceNumber_t(0, 1));
    t1.add(SequenceNumber_t(0, 1));
    t1.add(SequenceNumber_t(0, 2));
    ASSERT_THAT(t1, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 3u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)), 2u);

    // Heartbeat announcing the writer has data up to sequence number 6.
    wproxy.process_heartbeat(heartbeat_count++, SequenceNumber_t(0, 1), SequenceNumber_t(0, 6),
            false, false, false, assert_liveliness, current_sample_lost);

    // 2. Simulate reception of a GAP message for sequence number 6.
    // Sequence number 1 should be UNKNOWN
    // Sequence number 2 should be UNKNOWN
    // Sequence number 3 should be RECEIVED with is_relevant = false
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 6), SequenceNumberSet_t(SequenceNumber_t(0, 7)));

    // According to the RTPS standard, sequence numbers 1, 2, 4 and 5 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    t1.add(SequenceNumber_t(0, 4));
    t1.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t1, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 6u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)), 2u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 4u);

    // 3. Simulate reception of a GAP message for sequence number 2.
    // Sequence number 1 should be UNKNOWN
    // Sequence number 2 should be RECEIVED with is_relevant = false
    // Sequence number 3 should be RECEIVED with is_relevant = false
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 2), SequenceNumberSet_t(SequenceNumber_t(0, 3)));

    // According to the RTPS standard, sequence numbers 1, 4 and 5 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    SequenceNumberSet_t t3(SequenceNumber_t(0, 1));
    t3.add(SequenceNumber_t(0, 1));
    t3.add(SequenceNumber_t(0, 4));
    t3.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t3, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 6u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 4)), 1u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 3u);

    // 4. Simulate reception of a GAP message for sequence number 1.
    // Sequence numbers 1, 2, and 3 should be removed from writer proxy
    // Sequence number 1 should be RECEIVED with is_relevant = false
    // Sequence number 2 should be RECEIVED with is_relevant = false
    // Sequence number 3 should be RECEIVED with is_relevant = false
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 1), SequenceNumberSet_t(SequenceNumber_t(0, 2)));

    // According to the RTPS standard, sequence numbers 4 and 5 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    SequenceNumberSet_t t4(SequenceNumber_t(0, 4));
    t4.add(SequenceNumber_t(0, 4));
    t4.add(SequenceNumber_t(0, 5));
    ASSERT_THAT(t4, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 3u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 2u);

    // Heartbeat announcing the writer has data up to sequence number 8.
    wproxy.process_heartbeat(heartbeat_count++, SequenceNumber_t(0, 1), SequenceNumber_t(0, 8),
            false, false, false, assert_liveliness, current_sample_lost);

    // 5. Simulate reception of a GAP message for sequence number 8.
    // Sequence number 4 should be UNKNOWN
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED with is_relevant = false
    // Sequence number 7 should be UNKNOWN
    // Sequence number 8 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 8), SequenceNumberSet_t(SequenceNumber_t(0, 9)));

    // According to the RTPS standard, sequence numbers 4, 5 and 7 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    t4.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t4, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 5u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 2u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 3u);

    // 6. Simulate reception of a GAP message for sequence number 4.
    // Sequence number 4 should be RECEIVED with is_relevant = false
    // Sequence number 5 should be UNKNOWN
    // Sequence number 6 should be RECEIVED with is_relevant = false
    // Sequence number 7 should be UNKNOWN
    // Sequence number 8 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 4), SequenceNumberSet_t(SequenceNumber_t(0, 5)));

    // According to the RTPS standard, sequence numbers 5 and 7 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    SequenceNumberSet_t t6(SequenceNumber_t(0, 1));
    t6.add(SequenceNumber_t(0, 5));
    t6.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t6, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 4u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 7)), 1u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 2u);

    // 7. Simulate reception of a GAP message for sequence number 5.
    // Sequence number 5 should be RECEIVED with is_relevant = false
    // Sequence number 6 should be RECEIVED with is_relevant = false
    // Sequence number 7 should be UNKNOWN
    // Sequence number 8 should be RECEIVED with is_relevant = false
    test_step(wproxy, SequenceNumber_t(0, 5), SequenceNumberSet_t(SequenceNumber_t(0, 6)));

    // According to the RTPS standard, sequence number 7 should be UNKNOWN,
    // but henceforth we don't differentiate between UNKNOWN and MISSING.
    SequenceNumberSet_t t7(SequenceNumber_t(0, 7));
    t7.add(SequenceNumber_t(0, 7));
    ASSERT_THAT(t7, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 2u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 1u);

    // 8. Simulate reception of a GAP message for sequence number 7.
    // All sequence numbers received, no changes from writer
    test_step(wproxy, SequenceNumber_t(0, 7), SequenceNumberSet_t(SequenceNumber_t(0, 8)));

    ASSERT_THAT(SequenceNumberSet_t(), wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 0u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), false);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 9)), 0u);

    // 9. Simulate reception of a HEARTBEAT(1,10008) after all changes have been marked as irrelevant
    wproxy.process_heartbeat(
        heartbeat_count++,
        SequenceNumber_t(0, 1),
        SequenceNumber_t(0, 10008),
        false,
        false,
        false,
        assert_liveliness,
        current_sample_lost);

    SequenceNumberSet_t t9(SequenceNumber_t(0, 9));
    t9.add_range(SequenceNumber_t(0, 9), SequenceNumber_t(0, 10008));
    ASSERT_THAT(t9, wproxy.missing_changes());
    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 10000u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 10009)), 10000u);

    // From here on max_sequence_number_ == 10008 and changes_from_writer_low_mark_ == 8.
    // GAP processing is capped to max_sequence_number_ (the last sequence announced by a Heartbeat)

    // 10. GAP for 5000..5002, far above the low mark but within the announced range
    test_step(wproxy, SequenceNumber_t(0, 5000), SequenceNumberSet_t(SequenceNumber_t(0, 5003)));

    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 10000u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 10009)), 9997u);
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 5000)));
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 5002)));
    ASSERT_FALSE(wproxy.change_was_received(SequenceNumber_t(0, 5003)));

    // 11. GAP for 10007..10010, partially beyond the announced max (10008).
    // Only 10007 and 10008 are marked irrelevant. 10009 and 10010 are capped out.
    test_step(wproxy, SequenceNumber_t(0, 10007), SequenceNumberSet_t(SequenceNumber_t(0, 10011)));

    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 10000u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 10009)), 9995u);
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 10008)));
    ASSERT_FALSE(wproxy.change_was_received(SequenceNumber_t(0, 10009)));

    // 12. GAP entirely beyond the announced max. Ignored: gap_start > max_sequence_number_.
    test_step(wproxy, SequenceNumber_t(0, 20000), SequenceNumberSet_t(SequenceNumber_t(0, 20003)));

    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 10000u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 10009)), 9995u);
    ASSERT_FALSE(wproxy.change_was_received(SequenceNumber_t(0, 20000)));

    // 13. A new Heartbeat raises the announced max to 20002. The same GAP is now processed.
    wproxy.process_heartbeat(heartbeat_count++, SequenceNumber_t(0, 1), SequenceNumber_t(0, 20002),
            false, false, false, assert_liveliness, current_sample_lost);
    test_step(wproxy, SequenceNumber_t(0, 20000), SequenceNumberSet_t(SequenceNumber_t(0, 20003)));

    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 19994u);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 20003)), 19986u);
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 20000)));
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 20002)));

    // 14. A contiguous GAP starting at the low mark advances it with O(1) storage and
    // absorbs the previously stored out-of-order changes (5000..5002).
    test_step(wproxy, SequenceNumber_t(0, 9), SequenceNumberSet_t(SequenceNumber_t(0, 5000)));

    ASSERT_EQ(wproxy.number_of_changes_from_writer(), 15000u);
    ASSERT_EQ(wproxy.are_there_missing_changes(), true);
    ASSERT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 20003)), 14995u);
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 9)));
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 5002)));
}

// A GAP received before any Heartbeat advances nothing (the writer's range is unknown),
// and is fully applied once a Heartbeat announces the range
TEST(WriterProxyTests, GapIgnoredUntilHeartbeat)
{
    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(::testing::AnyNumber());
    wproxy.start(wattr, SequenceNumber_t());

    // No Heartbeat processed yet: max_sequence_number_ == low mark, so the GAP is ignored.
    SequenceNumber_t out_seq;
    SequenceNumberSet_t out_gap_list;
    EXPECT_FALSE(wproxy.process_gap(SequenceNumber_t(0, 5), SequenceNumberSet_t(SequenceNumber_t(0, 20)), out_seq,
            out_gap_list));
    ASSERT_EQ(wproxy.available_changes_max(), SequenceNumber_t(0, 0));
    ASSERT_FALSE(wproxy.change_was_received(SequenceNumber_t(0, 5)));
    ASSERT_FALSE(wproxy.change_was_received(SequenceNumber_t(0, 19)));

    // A Heartbeat announces the writer has data up to sequence number 30.
    bool assert_liveliness = false;
    int32_t current_sample_lost = 0;
    wproxy.process_heartbeat(1u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 30),
            false, false, false, assert_liveliness, current_sample_lost);

    // The same GAP is now applied, capped to the announced max (sequence 20 is excluded).
    EXPECT_TRUE(wproxy.process_gap(SequenceNumber_t(0, 5), SequenceNumberSet_t(SequenceNumber_t(0, 20)), out_seq,
            out_gap_list));
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 5)));
    ASSERT_TRUE(wproxy.change_was_received(SequenceNumber_t(0, 19)));
    ASSERT_FALSE(wproxy.change_was_received(SequenceNumber_t(0, 20)));
}

/**
 * Regression test for GHSA-6m2p-wjv5-386v: a malicious HEARTBEAT with lastSN == INT32_MAX, UINT32_MAX-1.
 *
 * Designed to fail even when assertions are disabled.
 */
TEST(WriterProxyTests, MaliciousHeartbeatHighSN)
{
    const SequenceNumber_t huge_SN{ std::numeric_limits<int32_t>::max(), std::numeric_limits<uint32_t>::max() - 1 };

    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(::testing::AnyNumber());
    wproxy.start(wattr, SequenceNumber_t());

    bool assert_liveliness = false;
    int32_t current_sample_lost = 0;
    wproxy.process_heartbeat(1u, huge_SN, huge_SN, false, false, false, assert_liveliness, current_sample_lost);

    // Using a lower base for the set so its internal maximum value does not overflow.
    SequenceNumberSet_t t1(huge_SN - 254UL);
    t1.add(huge_SN);

    EXPECT_EQ(huge_SN - 1, wproxy.available_changes_max());
    EXPECT_TRUE(wproxy.are_there_missing_changes());
    ASSERT_THAT(t1, wproxy.missing_changes());
}

/**
 * @test Regression for GHSA-5p67-m5f6-wqqh.
 *
 * The number of missing changes should be exact when it does not fit in 32 bits, and saturate when it does not fit in
 * size_t.
 */
TEST(WriterProxyTests, HugeNumberOfMissingChanges)
{
    // The count saturates where size_t has less than 64 bits
    auto expected = [](uint64_t count)
            {
                constexpr uint64_t max_count = (std::numeric_limits<size_t>::max)();
                return static_cast<size_t>((std::min)(count, max_count));
            };

    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), update_interval(readerMock.getTimes().initial_acknack_delay));
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), update_interval(readerMock.getTimes().heartbeat_response_delay));
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer());
    wproxy.start(wattr, SequenceNumber_t());

    // 1. One gap, after receiving DATA(1)
    ASSERT_TRUE(wproxy.received_change_set(SequenceNumber_t(0, 1)));
    EXPECT_EQ(expected(0xFFFFFFFEull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(1, 0)));
    EXPECT_EQ(expected(0xFFFFFFFFull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(1, 1)));
    EXPECT_EQ(expected(0x100000000ull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(1, 2)));
    EXPECT_EQ(expected(0x100000001ull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(1, 3)));
    EXPECT_EQ(expected(0x100000000000001ull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0x01000000, 3)));
    EXPECT_EQ(expected(0x7FFFFFFFFFFFFFFDull),
            wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0x7FFFFFFF, 0xFFFFFFFFu)));

    // 2. Two gaps that fit in 32 bits, but their sum does not. First one has 0x7FFFFFFF changes.
    ASSERT_TRUE(wproxy.received_change_set(SequenceNumber_t(0, 0x80000001u)));
    EXPECT_EQ(expected(0x7FFFFFFFull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 0x80000002u)));
    EXPECT_EQ(expected(0x100000001ull), wproxy.unknown_missing_changes_up_to(SequenceNumber_t(1, 4)));

    // 3. The number of changes from the writer is a multiple of 2^32
    ASSERT_TRUE(wproxy.received_change_set(SequenceNumber_t(1, 1)));
    EXPECT_EQ(expected(0x100000000ull), wproxy.number_of_changes_from_writer());
}

TEST(WriterProxyTests, HeartbeatCountWrapAround)
{
    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    wproxy.start(wattr, SequenceNumber_t());

    bool assert_liveliness = false;
    int32_t current_sample_lost = 0;

    // 1. Start near uint32_t maximum: 0xFFFFFFFE -> 0xFFFFFFFF
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(4u);
    EXPECT_TRUE(wproxy.process_heartbeat(0xFFFFFFFEu, SequenceNumber_t(0, 1), SequenceNumber_t(0, 1),
            false, false, false, assert_liveliness, current_sample_lost));
    EXPECT_TRUE(wproxy.process_heartbeat(0xFFFFFFFFu, SequenceNumber_t(0, 1), SequenceNumber_t(0, 2),
            false, false, false, assert_liveliness, current_sample_lost));

    // 2. Wrap around to 0 and 1: both must be accepted and restart heartbeat_response_
    EXPECT_TRUE(wproxy.process_heartbeat(0u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 3),
            false, false, false, assert_liveliness, current_sample_lost));
    EXPECT_TRUE(wproxy.process_heartbeat(1u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 4),
            false, false, false, assert_liveliness, current_sample_lost));

    // 3. Duplicate (1) and late pre-wrap (0, 0xFFFFFFFF, 0xFFFFFFFE) must be rejected without timer restart
    EXPECT_FALSE(wproxy.process_heartbeat(1u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 5),
            false, false, false, assert_liveliness, current_sample_lost));
    EXPECT_FALSE(wproxy.process_heartbeat(0u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 5),
            false, false, false, assert_liveliness, current_sample_lost));
    EXPECT_FALSE(wproxy.process_heartbeat(0xFFFFFFFFu, SequenceNumber_t(0, 1), SequenceNumber_t(0, 5),
            false, false, false, assert_liveliness, current_sample_lost));
    EXPECT_FALSE(wproxy.process_heartbeat(0xFFFFFFFEu, SequenceNumber_t(0, 1), SequenceNumber_t(0, 5),
            false, false, false, assert_liveliness, current_sample_lost));

    EXPECT_EQ(wproxy.unknown_missing_changes_up_to(SequenceNumber_t(0, 5)), 4u);
}

TEST(WriterProxyTests, HeartbeatCountInitialValuesAndHalfRange)
{
    const uint32_t initial_counts[] = {0u, 1u, 0xFFFFFFFFu};
    for (uint32_t initial : initial_counts)
    {
        WriterProxyData wattr(4u, 1u);
        TestStatefulReader readerMock;
        EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
        WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
        EXPECT_CALL(mock_of(wproxy.initial_acknack_),
                update_interval(readerMock.getTimes().initial_acknack_delay)).Times(2u);
        EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
                update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(2u);
        EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(2u);
        EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(3u);

        wproxy.start(wattr, SequenceNumber_t());

        bool assert_liveliness = false;
        int32_t current_sample_lost = 0;

        // First heartbeat is accepted regardless of initial count (including 0 and 0xFFFFFFFF)
        EXPECT_TRUE(wproxy.process_heartbeat(initial, SequenceNumber_t(0, 1), SequenceNumber_t(0, 1),
                false, false, false, assert_liveliness, current_sample_lost));

        // Duplicate of initial count is rejected
        EXPECT_FALSE(wproxy.process_heartbeat(initial, SequenceNumber_t(0, 1), SequenceNumber_t(0, 2),
                false, false, false, assert_liveliness, current_sample_lost));

        // Exact half-range tie (diff == 0x80000000) is rejected
        EXPECT_FALSE(wproxy.process_heartbeat(initial + 0x80000000u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 2),
                false, false, false, assert_liveliness, current_sample_lost));

        // Max forward distance (diff == 0x7FFFFFFF) is accepted
        EXPECT_TRUE(wproxy.process_heartbeat(initial + 0x7FFFFFFFu, SequenceNumber_t(0, 1), SequenceNumber_t(0, 2),
                false, false, false, assert_liveliness, current_sample_lost));

        // Rematch (stop + start) resets initialization so even a lower count like 0 is accepted again
        wproxy.stop();
        wproxy.start(wattr, SequenceNumber_t());
        EXPECT_TRUE(wproxy.process_heartbeat(0u, SequenceNumber_t(0, 1), SequenceNumber_t(0, 1),
                false, false, false, assert_liveliness, current_sample_lost));
    }
}

TEST(WriterProxyTests, HeartbeatCountRolloverScheduleMatrix)
{
    WriterProxyData wattr(4u, 1u);
    TestStatefulReader readerMock;
    EXPECT_CALL(mock::mock_of(&readerMock), getEventResource()).Times(1u);
    WriterProxy wproxy(&readerMock, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    EXPECT_CALL(mock_of(wproxy.initial_acknack_),
            update_interval(readerMock.getTimes().initial_acknack_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_),
            update_interval(readerMock.getTimes().heartbeat_response_delay)).Times(1u);
    EXPECT_CALL(mock_of(wproxy.initial_acknack_), restart_timer()).Times(1u);
    EXPECT_CALL(mock_of(wproxy.heartbeat_response_), restart_timer()).Times(1000u);
    wproxy.start(wattr, SequenceNumber_t());

    bool assert_liveliness = false;
    int32_t current_sample_lost = 0;

    // 1,000 forward steps straddling the uint32_t rollover, interleaved with duplicates and stale packets
    uint32_t current = 0xFFFFFE00u;
    for (uint32_t step = 0; step < 1000u; ++step)
    {
        EXPECT_TRUE(wproxy.process_heartbeat(current, SequenceNumber_t(0, 1), SequenceNumber_t(0, step + 1),
                false, false, false, assert_liveliness, current_sample_lost));
        // Duplicate and stale packets must never trigger extra timer restarts
        EXPECT_FALSE(wproxy.process_heartbeat(current, SequenceNumber_t(0, 1), SequenceNumber_t(0, step + 1),
                false, false, false, assert_liveliness, current_sample_lost));
        EXPECT_FALSE(wproxy.process_heartbeat(current - 1u, SequenceNumber_t(0, 1), SequenceNumber_t(0, step + 1),
                false, false, false, assert_liveliness, current_sample_lost));
        ++current;
    }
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
