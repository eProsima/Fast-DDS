#include <cstddef>
#include <limits>
#include <memory>
#include <vector>

#include <fastdds/subscriber/history/DataReaderHistory.hpp>
#include <fastdds/rtps/reader/RTPSReader.h>
#include <fastdds/dds/topic/TopicDataType.hpp>
#include <fastdds/dds/topic/Topic.hpp>
#include <fastrtps/utils/TimedMutex.hpp>
#include <fastdds/rtps/reader/StatelessReader.h>


#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace eprosima::fastdds::dds;
using namespace eprosima::fastdds::dds::detail;

// Auxiliary class
class TestType : public TopicDataType
{
public:

    MOCK_METHOD2(serialize, bool(
                void* data,
                eprosima::fastrtps::rtps::SerializedPayload_t* payload));

    MOCK_METHOD3(serialize, bool(
                void* data,
                eprosima::fastrtps::rtps::SerializedPayload_t* payload,
                DataRepresentationId_t data_representation));

    MOCK_METHOD2(deserialize, bool(
                eprosima::fastrtps::rtps::SerializedPayload_t* payload,
                void* data));

    MOCK_METHOD2(getSerializedSizeProvider, std::function<uint32_t()> (
                void* data, DataRepresentationId_t data_representation));

    MOCK_METHOD1(getSerializedSizeProvider, std::function<uint32_t()> (
                void* data));

    MOCK_METHOD0(createData, void* ());

    MOCK_METHOD1(deleteData, void(
                void* data));

    MOCK_METHOD3(getKey, bool(
                void* data,
                eprosima::fastdds::dds::InstanceHandle_t* ihandle,
                bool));
};

bool add_test_change(
        eprosima::fastdds::dds::detail::DataReaderHistory& history,
        eprosima::fastrtps::rtps::CacheChange_t& change,
        std::vector<std::unique_ptr<eprosima::fastrtps::rtps::CacheChange_t>>& test_changes)
{
    ++change.sequenceNumber;
    eprosima::fastrtps::rtps::Time_t::now(change.sourceTimestamp);
    eprosima::fastrtps::rtps::CacheChange_t* new_change = new eprosima::fastrtps::rtps::CacheChange_t();
    new_change->copy(&change);
    new_change->reader_info.writer_ownership_strength = change.reader_info.writer_ownership_strength;

    EXPECT_TRUE(history.received_change(new_change, 0));
    bool ret = history.update_instance_nts(new_change);
    test_changes.push_back(std::unique_ptr<eprosima::fastrtps::rtps::CacheChange_t>(new_change));
    return ret;
}

/*!
 * \test DDS-OWN-HIST-01 Tests `DataReaderInstance` handles successfully the reception of Non-Keyed samples with
 * different Ownership's strength.
 */
TEST(DataReaderHistory, exclusive_ownership_non_keyed_sample_reception)
{
    const TypeSupport type(new TestType());
    const Topic topic("test", "test");
    DataReaderQos qos;
    qos.ownership().kind = eprosima::fastdds::dds::EXCLUSIVE_OWNERSHIP_QOS;
    qos.history().kind = KEEP_ALL_HISTORY_QOS;
    DataReaderHistory history(type, topic, qos);
    eprosima::fastrtps::RecursiveTimedMutex mutex;
    eprosima::fastrtps::rtps::StatelessReader reader(&history, &mutex);
    std::vector<std::unique_ptr<eprosima::fastrtps::rtps::CacheChange_t>> changes;

    eprosima::fastrtps::rtps::CacheChange_t dw1_change;
    dw1_change.writerGUID = {{}, 1};
    dw1_change.reader_info.writer_ownership_strength = 1;
    eprosima::fastrtps::rtps::CacheChange_t dw2_change;
    dw2_change.writerGUID = {{}, 2};
    dw2_change.reader_info.writer_ownership_strength = 2;
    eprosima::fastrtps::rtps::CacheChange_t dw3_change;
    dw3_change.writerGUID = {{}, 3};
    dw3_change.reader_info.writer_ownership_strength = 3;

    // Receives a sample with seq 1 from DW1 and update instance with strength 1.
    ASSERT_TRUE(add_test_change(history, dw1_change, changes));

    // Receives a sample with seq 1 from DW2 and update instance with strength 2.
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    // Receives a sample with seq 2 from DW1 and update instance with strength 1.
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives a sample with seq 2 from DW2 and update instance with strength 2.
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    // Receives a sample with seq 1 from DW3 and update instance with strength 3.
    ASSERT_TRUE(add_test_change(history, dw3_change, changes));

    // Receives a sample with seq 3 from DW1 and update instance with strength 1.
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives a sample with seq 3 from DW2 and update instance with strength 2.
    ASSERT_FALSE(add_test_change(history, dw2_change, changes));

    // Receives a sample with seq 2 from DW3 and update instance with strength 1.
    dw3_change.reader_info.writer_ownership_strength = 1;
    ASSERT_TRUE(add_test_change(history, dw3_change, changes));

    // Receives a sample with seq 4 from DW2 and update instance with strength 2.
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    ASSERT_EQ(9u, history.getHistorySize());
}

/*!
 * \test DDS-OWN-HIST-02 Tests `DataReaderInstance` handles successfully the reception of Keyed samples with
 * different Ownership's strength.
 */
TEST(DataReaderHistory, exclusive_ownership_keyed_sample_reception)
{
    TestType* type_ = new TestType();
    // These functions was called due to the type is keyed.
    EXPECT_CALL(*type_, createData()).Times(1);
    EXPECT_CALL(*type_, deleteData(nullptr)).Times(1);

    const TypeSupport type(type_);
    type->m_isGetKeyDefined = true;
    const Topic topic("test", "test");
    DataReaderQos qos;
    qos.ownership().kind = eprosima::fastdds::dds::EXCLUSIVE_OWNERSHIP_QOS;
    qos.history().kind = KEEP_ALL_HISTORY_QOS;
    DataReaderHistory history(type, topic, qos);
    eprosima::fastrtps::RecursiveTimedMutex mutex;
    eprosima::fastrtps::rtps::StatelessReader reader(&history, &mutex);
    std::vector<std::unique_ptr<eprosima::fastrtps::rtps::CacheChange_t>> changes;

    const InstanceHandle_t instance_1 = eprosima::fastrtps::rtps::GUID_t{{}, 1};
    const InstanceHandle_t instance_2 = eprosima::fastrtps::rtps::GUID_t{{}, 2};
    const InstanceHandle_t instance_3 = eprosima::fastrtps::rtps::GUID_t{{}, 3};
    eprosima::fastrtps::rtps::CacheChange_t dw1_change;
    dw1_change.writerGUID = {{}, 1};
    dw1_change.reader_info.writer_ownership_strength = 1;
    eprosima::fastrtps::rtps::CacheChange_t dw2_change;
    dw2_change.writerGUID = {{}, 2};
    dw2_change.reader_info.writer_ownership_strength = 2;
    eprosima::fastrtps::rtps::CacheChange_t dw3_change;
    dw3_change.writerGUID = {{}, 3};
    dw3_change.reader_info.writer_ownership_strength = 3;

    // Receives instance 1 with seq 1 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_1;
    ASSERT_TRUE(add_test_change(history, dw1_change, changes));

    // Receives instance 2 with seq 2 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_2;
    ASSERT_TRUE(add_test_change(history, dw1_change, changes));

    // Receives instance 1 with seq 1 from DW2 and update instance with strength 2.
    dw2_change.instanceHandle = instance_1;
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    // Receives instance 1 with seq 3 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_1;
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives instance 2 with seq 4 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_2;
    ASSERT_TRUE(add_test_change(history, dw1_change, changes));

    // Receives instance 2 with seq 1 from DW3 and update instance with strength 3.
    dw3_change.instanceHandle = instance_2;
    ASSERT_TRUE(add_test_change(history, dw3_change, changes));

    // Receives instance 1 with seq 5 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_1;
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives instance 2 with seq 6 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_2;
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives instance 3 with seq 2 from DW3 and update instance with strength 3.
    dw3_change.instanceHandle = instance_3;
    ASSERT_TRUE(add_test_change(history, dw3_change, changes));

    // Receives instance 3 with seq 2 from DW2 and update instance with strength 2.
    dw2_change.instanceHandle = instance_3;
    ASSERT_FALSE(add_test_change(history, dw2_change, changes));

    // Receives instance 3 with seq 3 from DW3 and update instance with strength 1.
    dw3_change.instanceHandle = instance_3;
    dw3_change.reader_info.writer_ownership_strength = 1;
    ASSERT_TRUE(add_test_change(history, dw3_change, changes));

    // Receives instance 3 with seq 3 from DW2 and update instance with strength 2.
    dw2_change.instanceHandle = instance_3;
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    // Receives instance 1 with seq 7 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_1;
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives instance 2 with seq 8 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_2;
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives instance 3 with seq 9 from DW1 and update instance with strength 1.
    dw1_change.instanceHandle = instance_3;
    ASSERT_FALSE(add_test_change(history, dw1_change, changes));

    // Receives instance 1 with seq 4 from DW2 and update instance with strength 2.
    dw2_change.instanceHandle = instance_1;
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    // Receives instance 2 with seq 5 from DW2 and update instance with strength 2.
    dw2_change.instanceHandle = instance_2;
    ASSERT_FALSE(add_test_change(history, dw2_change, changes));

    // Receives instance 3 with seq 6 from DW2 and update instance with strength 2.
    dw2_change.instanceHandle = instance_3;
    ASSERT_TRUE(add_test_change(history, dw2_change, changes));

    ASSERT_EQ(18u, history.getHistorySize());
}

/*!
 * Receive a change after another one, when there are missing changes in between.
 *
 * @return Whether the last change was accepted.
 */
static bool receive_after_missing_changes(
        const DataReaderQos& qos,
        size_t missing_changes,
        SampleRejectedStatusKind& rejection_reason)
{
    const TypeSupport type(new TestType());
    const Topic topic("test", "test");
    DataReaderHistory history(type, topic, qos);
    eprosima::fastrtps::RecursiveTimedMutex mutex;
    eprosima::fastrtps::rtps::StatelessReader reader(&history, &mutex);
    std::vector<std::unique_ptr<eprosima::fastrtps::rtps::CacheChange_t>> changes;

    eprosima::fastrtps::rtps::CacheChange_t change;
    change.writerGUID = {{}, 1};
    EXPECT_TRUE(add_test_change(history, change, changes));

    ++change.sequenceNumber;
    return history.received_change(&change, missing_changes, rejection_reason);
}

/**
 * @test Regression for GHSA-5p67-m5f6-wqqh.
 *
 * When there are resource limits, a change should only be accepted if there is room for it and for the missing changes
 * that precede it, no matter how many they are.
 */
TEST(DataReaderHistory, huge_number_of_missing_changes_with_limits)
{
    constexpr size_t max_count = (std::numeric_limits<size_t>::max)();
    SampleRejectedStatusKind reason;

    for (HistoryQosPolicyKind kind : {KEEP_LAST_HISTORY_QOS, KEEP_ALL_HISTORY_QOS})
    {
        DataReaderQos qos;
        qos.history().kind = kind;
        qos.history().depth = 10;
        qos.resource_limits().max_samples = 5000;
        qos.resource_limits().max_samples_per_instance = 5000;

        // There is room for 5000 changes: the one already received, the missing ones, and the last one.
        EXPECT_TRUE(receive_after_missing_changes(qos, 4998u, reason));
        EXPECT_EQ(NOT_REJECTED, reason);

        for (size_t missing_changes : {size_t(4999u), max_count - 1u, max_count})
        {
            EXPECT_FALSE(receive_after_missing_changes(qos, missing_changes, reason)) << missing_changes;
            EXPECT_EQ(REJECTED_BY_SAMPLES_LIMIT, reason) << missing_changes;
        }
    }
}

/**
 * @test Regression for GHSA-5p67-m5f6-wqqh.
 *
 * When there are no resource limits, a change should be accepted no matter how many missing changes precede it.
 */
TEST(DataReaderHistory, huge_number_of_missing_changes_without_limits)
{
    constexpr size_t max_count = (std::numeric_limits<size_t>::max)();
    SampleRejectedStatusKind reason;

    for (HistoryQosPolicyKind kind : {KEEP_LAST_HISTORY_QOS, KEEP_ALL_HISTORY_QOS})
    {
        DataReaderQos qos;
        qos.history().kind = kind;
        qos.history().depth = 10;
        qos.resource_limits().max_samples = LENGTH_UNLIMITED;
        qos.resource_limits().max_samples_per_instance = LENGTH_UNLIMITED;

        for (size_t missing_changes : {size_t(1u), size_t(0x7FFFFFFFu), max_count - 1u, max_count})
        {
            EXPECT_TRUE(receive_after_missing_changes(qos, missing_changes, reason)) << missing_changes;
            EXPECT_EQ(NOT_REJECTED, reason) << missing_changes;
        }
    }
}

int main(
        int argc,
        char** argv)
{
    testing::InitGoogleMock(&argc, argv);
    return RUN_ALL_TESTS();
}
