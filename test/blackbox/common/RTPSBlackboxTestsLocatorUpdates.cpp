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

/*
 * Regression tests for a known remote participant that announces new metatraffic locators with the same GUID.
 * A fake peer uses loopback sockets with different ports so the old and new locators remain distinguishable.
 */

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <vector>

#include <asio.hpp>
#include <gtest/gtest.h>

#include <fastdds/dds/publisher/qos/WriterQos.hpp>
#include <fastdds/dds/subscriber/qos/ReaderQos.hpp>
#include <fastdds/rtps/attributes/HistoryAttributes.hpp>
#include <fastdds/rtps/attributes/ReaderAttributes.hpp>
#include <fastdds/rtps/attributes/RTPSParticipantAttributes.hpp>
#include <fastdds/rtps/attributes/WriterAttributes.hpp>
#include <fastdds/rtps/builtin/data/ParticipantBuiltinTopicData.hpp>
#include <fastdds/rtps/builtin/data/TopicDescription.hpp>
#include <fastdds/rtps/common/EntityId_t.hpp>
#include <fastdds/rtps/common/GuidPrefix_t.hpp>
#include <fastdds/rtps/history/ReaderHistory.hpp>
#include <fastdds/rtps/history/WriterHistory.hpp>
#include <fastdds/rtps/participant/RTPSParticipant.hpp>
#include <fastdds/rtps/participant/RTPSParticipantListener.hpp>
#include <fastdds/rtps/reader/RTPSReader.hpp>
#include <fastdds/rtps/RTPSDomain.hpp>
#include <fastdds/rtps/transport/test_UDPv4TransportDescriptor.hpp>
#include <fastdds/rtps/writer/RTPSWriter.hpp>
#include <fastdds/utils/IPLocator.hpp>

#include "BlackboxTests.hpp"

using namespace eprosima::fastdds;
using namespace eprosima::fastdds::rtps;

namespace {

using udp = asio::ip::udp;
using Bytes = std::vector<uint8_t>;
constexpr uint8_t ACKNACK = 0x06, HEARTBEAT = 0x07, INFO_DST = 0x0e, DATA = 0x15;
constexpr uint32_t PARTICIPANT_ANNOUNCER = 0x01, PARTICIPANT_DETECTOR = 0x02;
constexpr uint32_t PUBLICATION_ANNOUNCER = 0x04, PUBLICATION_DETECTOR = 0x08;
constexpr uint32_t SUBSCRIPTION_ANNOUNCER = 0x10, SUBSCRIPTION_DETECTOR = 0x20;
constexpr auto timeout = std::chrono::seconds(5);

void u16(
        Bytes& b,
        uint16_t v)
{
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}

void u32(
        Bytes& b,
        uint32_t v)
{
    for (int i = 0; i < 4; ++i)
    {
        b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
}

void prefix(
        Bytes& b,
        const GuidPrefix_t& p)
{
    b.insert(b.end(), p.value, p.value + GuidPrefix_t::size);
}

void entity(
        Bytes& b,
        const EntityId_t& e)
{
    b.insert(b.end(), e.value, e.value + EntityId_t::size);
}

void sequence(
        Bytes& b,
        uint32_t low)
{
    u32(b, 0);
    u32(b, low);
}

void locator(
        Bytes& b,
        const Locator_t& l)
{
    u32(b, static_cast<uint32_t>(l.kind));
    u32(b, l.port);
    b.insert(b.end(), l.address, l.address + 16);
}

void submessage(
        Bytes& m,
        uint8_t kind,
        uint8_t flags,
        const Bytes& body)
{
    m.push_back(kind);
    m.push_back(static_cast<uint8_t>(flags | 1));
    u16(m, static_cast<uint16_t>(body.size()));
    m.insert(m.end(), body.begin(), body.end());
}

void parameter(
        Bytes& b,
        uint16_t id,
        std::initializer_list<uint8_t> value)
{
    u16(b, id);
    u16(b, static_cast<uint16_t>(value.size()));
    b.insert(b.end(), value.begin(), value.end());
}

class MessageBuilder
{
public:

    explicit MessageBuilder(
            const GuidPrefix_t& sender)
        : bytes_{'R', 'T', 'P', 'S', 2, 3, 1, 0x0f}
    {
        prefix(bytes_, sender);
    }

    void participant(
            const GuidPrefix_t& id,
            uint32_t seq,
            const Locator_t& loc,
            uint32_t endpoints)
    {
        Bytes b;
        u16(b, 0);
        u16(b, 16);
        entity(b, c_EntityId_SPDPReader);
        entity(b, c_EntityId_SPDPWriter);
        sequence(b, seq);
        b.insert(b.end(), {0, 3, 0, 0});
        parameter(b, 0x0015, {2, 3, 0, 0});
        parameter(b, 0x0016, {1, 0x0f, 0, 0});
        u16(b, 0x0050); u16(b, 16); prefix(b, id); entity(b, c_EntityId_RTPSParticipant);
        u16(b, 0x0032); u16(b, 24); locator(b, loc);
        u16(b, 0x0031); u16(b, 24); locator(b, loc);
        u16(b, 0x0002); u16(b, 8); u32(b, 60); u32(b, 0);
        u16(b, 0x0058); u16(b, 4); u32(b, endpoints);
        u16(b, 1); u16(b, 0);
        submessage(bytes_, DATA, 4, b);
    }

    void destination(
            const GuidPrefix_t& id)
    {
        Bytes b;
        prefix(b, id);
        submessage(bytes_, INFO_DST, 0, b);
    }

    void heartbeat(
            const EntityId_t& reader,
            const EntityId_t& writer,
            uint32_t count)
    {
        Bytes b;
        entity(b, reader); entity(b, writer);
        sequence(b, 1); sequence(b, count + 2); u32(b, count);
        submessage(bytes_, HEARTBEAT, 0, b);
    }

    void acknack(
            const EntityId_t& reader,
            const EntityId_t& writer,
            uint32_t count)
    {
        Bytes b;
        entity(b, reader); entity(b, writer);
        sequence(b, 1); u32(b, 1); u32(b, 0x80000000); u32(b, count);
        submessage(bytes_, ACKNACK, 0, b);
    }

    const Bytes& bytes() const
    {
        return bytes_;
    }

private:

    Bytes bytes_;
};

Locator_t localhost(
        uint16_t port)
{
    Locator_t loc;
    loc.kind = LOCATOR_KIND_UDPv4;
    IPLocator::setIPv4(loc, 127, 0, 0, 1);
    loc.port = port;
    return loc;
}

uint16_t free_port(
        asio::io_context& io)
{
    udp::socket socket(io, udp::endpoint(asio::ip::address_v4::loopback(), 0));
    return socket.local_endpoint().port();
}

GuidPrefix_t fake_prefix()
{
    GuidPrefix_t p;
    for (uint8_t i = 0; i < GuidPrefix_t::size; ++i)
    {
        p.value[i] = static_cast<uint8_t>(0xa0 + i);
    }
    return p;
}

void send(
        udp::socket& socket,
        uint16_t port,
        const MessageBuilder& message)
{
    const auto& bytes = message.bytes();
    ASSERT_EQ(bytes.size(), socket.send_to(asio::buffer(bytes),
            udp::endpoint(asio::ip::address_v4::loopback(), port)));
}

class LocatorUpdateFixture : public RTPSParticipantListener
{
public:

    explicit LocatorUpdateFixture(
            bool with_endpoints)
        : old_socket_(io_, udp::endpoint(asio::ip::address_v4::loopback(), 0))
        , new_socket_(io_, udp::endpoint(asio::ip::address_v4::loopback(), 0))
        , peer_socket_(io_, udp::endpoint(asio::ip::address_v4::loopback(), 0))
        , old_port_(old_socket_.local_endpoint().port())
        , new_port_(new_socket_.local_endpoint().port())
        , remote_(fake_prefix())
    {
        local_port_ = free_port(io_);
        RTPSParticipantAttributes a;
        for (uint8_t i = 0; i < GuidPrefix_t::size; ++i)
        {
            a.prefix.value[i] = static_cast<uint8_t>(0x30 + i);
        }
        a.useBuiltinTransports = false;
        auto transport = std::make_shared<test_UDPv4TransportDescriptor>();
        transport->interfaceWhiteList.push_back("127.0.0.1");
        transport->locator_filter_ = [this](const Locator& l, int32_t)
                {
                    return filter(l);
                };
        a.userTransports.push_back(transport);
        a.builtin.use_WriterLivelinessProtocol = false;
        a.builtin.avoid_builtin_multicast = true;
        a.builtin.discovery_config.leaseDuration_announcementperiod = dds::Duration_t(0, 500000000);
        a.builtin.metatrafficUnicastLocatorList.push_back(localhost(local_port_));
        a.builtin.initialPeersList.push_back(localhost(peer_socket_.local_endpoint().port()));
        participant_ = RTPSDomain::createParticipant(static_cast<uint32_t>(GET_PID()) % 230, a, this);
        if (participant_ == nullptr || !with_endpoints)
        {
            return;
        }

        HistoryAttributes h;
        h.payloadMaxSize = 255;
        writer_history_.reset(new WriterHistory(h));
        reader_history_.reset(new ReaderHistory(h));
        WriterAttributes writer_attributes;
        ReaderAttributes reader_attributes;
        writer_ = RTPSDomain::createRTPSWriter(participant_, writer_attributes, writer_history_.get());
        reader_ = RTPSDomain::createRTPSReader(participant_, reader_attributes, reader_history_.get());
        TopicDescription topic;
        topic.topic_name = TEST_TOPIC_NAME;
        topic.type_name = "LocatorUpdatesType";
        endpoints_registered_ = writer_ != nullptr && reader_ != nullptr &&
                participant_->register_writer(writer_, topic, dds::WriterQos()) &&
                participant_->register_reader(reader_, topic, dds::ReaderQos());
    }

    ~LocatorUpdateFixture() override
    {
        if (participant_ != nullptr)
        {
            RTPSDomain::removeRTPSParticipant(participant_);
        }
    }

    void on_participant_discovery(
            RTPSParticipant*,
            ParticipantDiscoveryStatus,
            const ParticipantBuiltinTopicData& info,
            bool&) override
    {
        if (info.guid.guidPrefix == remote_ && !info.metatraffic_locators.unicast.empty())
        {
            std::lock_guard<std::mutex> lock(mutex_);
            discovered_port_ = info.metatraffic_locators.unicast.begin()->port;
            condition_.notify_all();
        }
    }

    bool valid(
            bool endpoints) const
    {
        return participant_ != nullptr && (!endpoints || endpoints_registered_);
    }

    uint16_t old_port() const
    {
        return old_port_;
    }

    uint16_t new_port() const
    {
        return new_port_;
    }

    size_t old_count() const
    {
        std::lock_guard<std::mutex> lock(mutex_); return old_sends_;
    }

    size_t new_count() const
    {
        std::lock_guard<std::mutex> lock(mutex_); return new_sends_;
    }

    bool wait_for_port(
            uint16_t port)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return condition_.wait_for(lock, timeout, [this, port]
                       {
                           return discovered_port_ == port;
                       });
    }

    bool wait_for_locator(
            bool old,
            size_t before,
            std::chrono::milliseconds duration)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return condition_.wait_for(lock, duration, [this, old, before]
                       {
                           return (old ? old_sends_ : new_sends_) > before;
                       });
    }

    bool wait_for_old_quiet(
            std::chrono::milliseconds maximum,
            std::chrono::milliseconds quiet)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        const auto deadline = std::chrono::steady_clock::now() + maximum;
        while (std::chrono::steady_clock::now() + quiet <= deadline)
        {
            const size_t before = old_sends_;
            if (!condition_.wait_for(lock, quiet, [this, before]
                    {
                        return old_sends_ != before;
                    }))
            {
                return true;
            }
        }
        return false;
    }

    size_t block_old_and_snapshot()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        drop_old_ = true;
        return old_sends_;
    }

    bool no_old_since(
            size_t before,
            std::chrono::milliseconds duration)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return !condition_.wait_for(lock, duration, [this, before]
                       {
                           return old_sends_ != before;
                       });
    }

    void announce(
            bool at_new,
            uint32_t sequence,
            uint32_t endpoints)
    {
        MessageBuilder message(remote_);
        message.participant(remote_, sequence, localhost(at_new ? new_port_ : old_port_), endpoints);
        send(at_new ? new_socket_ : old_socket_, local_port_, message);
    }

    void stimulate_sedp(
            bool at_new,
            const EntityId_t& reader,
            const EntityId_t& writer,
            uint32_t count)
    {
        MessageBuilder message(remote_);
        message.destination(participant_->getGuid().guidPrefix);
        message.heartbeat(reader, writer, count);
        message.acknack(reader, writer, count);
        send(at_new ? new_socket_ : old_socket_, local_port_, message);
    }

private:

    bool filter(
            const Locator& destination)
    {
        bool old = false, drop = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            old = is_target(destination, old_port_);
            if (old)
            {
                ++old_sends_;
            }
            else if (is_target(destination, new_port_))
            {
                ++new_sends_;
            }
            drop = old && drop_old_;
        }
        condition_.notify_all();
        return drop;
    }

    static bool is_target(
            const Locator& l,
            uint16_t port)
    {
        return l.kind == LOCATOR_KIND_UDPv4 && l.port == port && IPLocator::toIPv4string(l) == "127.0.0.1";
    }

    asio::io_context io_;
    udp::socket old_socket_, new_socket_, peer_socket_;
    uint16_t old_port_, new_port_, local_port_ = 0, discovered_port_ = 0;
    GuidPrefix_t remote_;
    RTPSParticipant* participant_ = nullptr;
    std::unique_ptr<WriterHistory> writer_history_;
    std::unique_ptr<ReaderHistory> reader_history_;
    RTPSWriter* writer_ = nullptr;
    RTPSReader* reader_ = nullptr;
    bool endpoints_registered_ = false, drop_old_ = false;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    size_t old_sends_ = 0, new_sends_ = 0;
};

void exercise_locator_update(
        bool sedp)
{
    LocatorUpdateFixture test(sedp);
    ASSERT_TRUE(test.valid(sedp));
    const uint32_t endpoints = sedp ?
            (PUBLICATION_ANNOUNCER | PUBLICATION_DETECTOR | SUBSCRIPTION_ANNOUNCER | SUBSCRIPTION_DETECTOR) :
            (PARTICIPANT_ANNOUNCER | PARTICIPANT_DETECTOR);
    test.announce(false, 1, endpoints);
    ASSERT_TRUE(test.wait_for_port(test.old_port()));

    if (sedp)
    {
        size_t before = test.old_count();
        test.stimulate_sedp(false, c_EntityId_SEDPPubReader, c_EntityId_SEDPPubWriter, 1);
        ASSERT_TRUE(test.wait_for_locator(true, before, timeout));
        before = test.old_count();
        test.stimulate_sedp(false, c_EntityId_SEDPSubReader, c_EntityId_SEDPSubWriter, 1);
        ASSERT_TRUE(test.wait_for_locator(true, before, timeout));
        ASSERT_TRUE(test.wait_for_old_quiet(std::chrono::seconds(5), std::chrono::milliseconds(500)));
    }
    else
    {
        ASSERT_TRUE(test.wait_for_locator(true, test.old_count(), 4 * std::chrono::milliseconds(500)));
    }

    const size_t new_before = test.new_count();
    test.announce(true, 2, endpoints);
    ASSERT_TRUE(test.wait_for_port(test.new_port()));
    const size_t old_after_update = test.block_old_and_snapshot();
    if (sedp)
    {
        size_t before = test.new_count();
        test.stimulate_sedp(true, c_EntityId_SEDPPubReader, c_EntityId_SEDPPubWriter, 2);
        EXPECT_TRUE(test.wait_for_locator(false, before,
                timeout)) << "SEDP publication traffic missed the new locator";
        before = test.new_count();
        test.stimulate_sedp(true, c_EntityId_SEDPSubReader, c_EntityId_SEDPSubWriter, 2);
        EXPECT_TRUE(test.wait_for_locator(false, before,
                timeout)) << "SEDP subscription traffic missed the new locator";
    }
    else
    {
        EXPECT_TRUE(test.wait_for_locator(false, new_before, 4 * std::chrono::milliseconds(500)))
            << "SPDP announcements missed the new locator";
    }
    EXPECT_TRUE(test.no_old_since(old_after_update,
            sedp ? std::chrono::seconds(2) : 5 * std::chrono::milliseconds(500)));
}

} // namespace

TEST(RTPSLocatorUpdates, sedp_follows_participant_metatraffic_locator)
{
    exercise_locator_update(true);
}

TEST(RTPSLocatorUpdates, spdp_follows_participant_metatraffic_locator)
{
    exercise_locator_update(false);
}
