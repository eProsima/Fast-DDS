// Copyright 2022 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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

#include <chrono>
#include <future>
#include <thread>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <fastdds/rtps/reader/RTPSReader.hpp>

#include <rtps/builtin/data/WriterProxyData.hpp>
#include <rtps/participant/RTPSParticipantImpl.hpp>
#include <mock/rtps/reader/StatefulReaderMock.hpp>
#include <rtps/reader/StatefulReader.hpp>
#include <rtps/reader/WriterProxy.h>
#include <rtps/reader/WriterProxy.cpp>
#include <rtps/resources/ResourceEvent.h>
#include <rtps/resources/TimedEvent.h>

namespace eprosima {
namespace fastdds {
namespace rtps {

// Hold the selected callback inside send_acknack until the test releases it.
static void check_writer_proxy_stop(
        bool heartbeat)
{
    using namespace std::chrono;
    const auto timeout = seconds(5);
    ResourceEvent service;
    service.init_thread();
    WriterProxyData attributes(4u, 1u);
    TestStatefulReader reader;
    auto& reader_mock = mock::mock_of(&reader);
    ON_CALL(reader_mock, getEventResource()).WillByDefault(::testing::ReturnRef(service));

    std::promise<void> entered;
    std::promise<void> release;
    std::promise<void> reused;
    auto gate = release.get_future();
    auto block_callback = [&]()
            {
                entered.set_value();
                EXPECT_EQ(std::future_status::ready, gate.wait_for(timeout));
            };

    ::testing::InSequence sequence;
    if (heartbeat)
    {
        reader.getTimes().initial_acknack_delay = dds::Duration_t(30, 0);
        EXPECT_CALL(reader_mock, send_heartbeat_response()).WillOnce(::testing::InvokeWithoutArgs(block_callback));
    }
    else
    {
        EXPECT_CALL(reader_mock, simp_send_acknack(::testing::_))
                .WillOnce(::testing::InvokeWithoutArgs(block_callback));
    }
    EXPECT_CALL(reader_mock, simp_send_acknack(::testing::_)).WillOnce(::testing::InvokeWithoutArgs([&]()
            {
                reused.set_value();
            }));

    WriterProxy proxy(&reader, RemoteLocatorsAllocationAttributes(), ResourceLimitedContainerConfig());
    proxy.start(attributes, SequenceNumber_t());
    if (heartbeat)
    {
        bool liveliness = false;
        int32_t lost = 0;
        ASSERT_TRUE(proxy.process_heartbeat(1, SequenceNumber_t(1), SequenceNumber_t(1),
                false, false, false, liveliness, lost));
    }

    ASSERT_EQ(std::future_status::ready, entered.get_future().wait_for(timeout));
    std::promise<void> stopping;
    std::promise<void> stopped;
    auto stopped_future = stopped.get_future();
    std::thread stopper([&]()
            {
                stopping.set_value();
                proxy.stop();
                stopped.set_value();
            });
    EXPECT_EQ(std::future_status::ready, stopping.get_future().wait_for(timeout));
    EXPECT_EQ(std::future_status::timeout, stopped_future.wait_for(milliseconds(50)));
    release.set_value();
    stopper.join();

    // Reuse the same proxy immediately. The old ACKNACK callback requested an automatic restart.
    reader.getTimes().initial_acknack_delay = dds::Duration_t(0, 100000000);
    attributes.guid.entityId.value[0] = 1;
    proxy.start(attributes, SequenceNumber_t());
    EXPECT_EQ(std::future_status::ready, reused.get_future().wait_for(timeout));
    proxy.stop();
}

/**
 * @test Stopping a WriterProxy while its initial acknack callback is running waits for the callback to finish.
 * The proxy can then be started again and sends its initial acknack.
 */
TEST(WriterProxyTests, WriterProxyStop)
{
    check_writer_proxy_stop(false);
}

/**
 * @test Stopping a WriterProxy while its heartbeat response callback is running waits for the callback to finish.
 * The proxy can then be started again and sends its initial acknack.
 */
TEST(WriterProxyTests, WriterProxyStopDuringHeartbeatResponse)
{
    check_writer_proxy_stop(true);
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
