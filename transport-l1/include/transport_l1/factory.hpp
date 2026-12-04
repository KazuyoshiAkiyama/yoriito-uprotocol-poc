// L1 implementations behind transport_port::ILink.
//   "zenoh" — one zenoh-pico peer session per link (the original L1)
//   "tcp"   — one plain TCP connection per link, length-prefixed frames
//   "mqtt"  — MQTT 5 via a broker, one topic pair per link
// This factory is the only place that knows the concrete classes.
#pragma once

#include <memory>
#include <string>

#include "transport_port/link.hpp"

namespace transport_l1 {

// nullptr if the name is unknown or that L1 was not compiled in.
std::unique_ptr<transport_port::ILink> MakeLink(const std::string& l1,
                                                const transport_port::LinkEndpoint& ep);
// Space-separated names of the L1s compiled into this build.
const char* AvailableL1s();

}  // namespace transport_l1
