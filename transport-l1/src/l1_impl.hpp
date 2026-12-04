// Internal: constructors of the concrete L1 links (see factory.cpp).
#pragma once

#include <memory>

#include "framed_link.hpp"

namespace transport_l1 {

std::unique_ptr<transport_port::ILink> MakeZenohLink(const transport_port::LinkEndpoint& ep);
std::unique_ptr<transport_port::ILink> MakeTcpLink(const transport_port::LinkEndpoint& ep);
std::unique_ptr<transport_port::ILink> MakeMqttLink(const transport_port::LinkEndpoint& ep);

}  // namespace transport_l1
