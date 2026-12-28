// Copyright 2023 Proyectos y Sistemas de Mantenimiento SL (eProsima).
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

#ifndef _TEST_BLACKBOX_DATAGRAMINJECTIONTRANSPORT_HPP_
#define _TEST_BLACKBOX_DATAGRAMINJECTIONTRANSPORT_HPP_

#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <vector>

#include <fastdds/rtps/transport/ChainingTransport.h>
#include <fastdds/rtps/transport/ChainingTransportDescriptor.h>
#include <fastdds/rtps/transport/SenderResource.h>
#include <fastdds/rtps/transport/TransportReceiverInterface.h>

using SenderResource = eprosima::fastrtps::rtps::SenderResource;

namespace eprosima {
namespace fastdds {
namespace rtps {

class DatagramInjectionTransportDescriptor : public ChainingTransportDescriptor
{

public:

    using DatagramMutator = std::function<void (std::vector<uint8_t>&)>;

    DatagramInjectionTransportDescriptor(
            std::shared_ptr<TransportDescriptorInterface> low_level);

    TransportInterface* create_transport() const override;

    void add_receiver(
            TransportReceiverInterface* receiver_interface);

    std::set<TransportReceiverInterface*> get_receivers();

    void update_send_resource_list(
            const SendResourceList& send_resource_list);

    std::set<SenderResource*> get_send_resource_list();

    // Sets a callback that edits every received datagram in place before it is processed.
    void set_datagram_mutator(
            DatagramMutator mutator);

    DatagramMutator get_datagram_mutator();

private:

    std::mutex mtx_;
    std::set<TransportReceiverInterface*> receivers_;
    std::set<SenderResource*> send_resource_list_;
    DatagramMutator datagram_mutator_;
};

class DatagramInjectionTransport : public ChainingTransport
{
public:

    DatagramInjectionTransport(
            DatagramInjectionTransportDescriptor* parent)
        : ChainingTransport(*parent)
        , parent_(parent)
    {
    }

    TransportDescriptorInterface* get_configuration() override
    {
        return parent_;
    }

    bool send(
            eprosima::fastrtps::rtps::SenderResource* low_sender_resource,
            const eprosima::fastrtps::rtps::octet* send_buffer,
            uint32_t send_buffer_size,
            eprosima::fastrtps::rtps::LocatorsIterator* destination_locators_begin,
            eprosima::fastrtps::rtps::LocatorsIterator* destination_locators_end,
            const std::chrono::steady_clock::time_point& timeout) override
    {
        return low_sender_resource->send(send_buffer, send_buffer_size, destination_locators_begin,
                       destination_locators_end, timeout);
    }

    void receive(
            TransportReceiverInterface* next_receiver,
            const eprosima::fastrtps::rtps::octet* receive_buffer,
            uint32_t receive_buffer_size,
            const eprosima::fastrtps::rtps::Locator_t& local_locator,
            const eprosima::fastrtps::rtps::Locator_t& remote_locator) override
    {
        auto mutator = parent_->get_datagram_mutator();
        if (mutator)
        {
            std::vector<uint8_t> mutable_buffer(receive_buffer, receive_buffer + receive_buffer_size);
            mutator(mutable_buffer);
            next_receiver->OnDataReceived(mutable_buffer.data(), static_cast<uint32_t>(mutable_buffer.size()),
                    local_locator, remote_locator);
        }
        else
        {
            next_receiver->OnDataReceived(receive_buffer, receive_buffer_size, local_locator, remote_locator);
        }
    }

    bool OpenInputChannel(
            const eprosima::fastrtps::rtps::Locator_t& loc,
            TransportReceiverInterface* receiver_interface,
            uint32_t max_message_size) override
    {
        bool ret_val = ChainingTransport::OpenInputChannel(loc, receiver_interface, max_message_size);
        if (ret_val)
        {
            parent_->add_receiver(receiver_interface);
        }
        return ret_val;
    }

    bool OpenOutputChannel(
            SendResourceList& send_resource_list,
            const Locator& loc) override
    {
        bool ret_val = ChainingTransport::OpenOutputChannel(send_resource_list, loc);
        parent_->update_send_resource_list(send_resource_list);
        return ret_val;
    }

    static std::vector<uint8_t> read_datagram_from_file(
            const char* filename)
    {
        std::basic_ifstream<char> file(filename, std::ios::binary | std::ios::in);

        file.seekg(0, file.end);
        size_t file_size = static_cast<size_t>(file.tellg());
        file.seekg(0, file.beg);

        std::vector<uint8_t> buf(file_size);
        file.read(reinterpret_cast<char*>(buf.data()), file_size);
        return buf;
    }

    static void deliver_datagram(
            const std::set<eprosima::fastdds::rtps::TransportReceiverInterface*>& receivers,
            const uint8_t* data,
            size_t size)
    {
        eprosima::fastdds::rtps::Locator loc;
        for (const auto& rec : receivers)
        {
            rec->OnDataReceived(data, static_cast<uint32_t>(size), loc, loc);
        }
    }

    static void deliver_datagram_from_file(
            const std::set<eprosima::fastdds::rtps::TransportReceiverInterface*>& receivers,
            const char* filename)
    {
        std::vector<uint8_t> buf = read_datagram_from_file(filename);
        deliver_datagram(receivers, buf.data(), buf.size());
    }

private:

    DatagramInjectionTransportDescriptor* parent_ = nullptr;
};

} // namespace rtps
} // namespace fastdds
} // namespace eprosima

#endif // _TEST_BLACKBOX_DATAGRAMINJECTIONTRANSPORT_HPP_
