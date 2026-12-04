// Node configuration (line-based text):
//   node <name>
//   codec <protobuf|msgpack|json>
//   l1 <zenoh|tcp|mqtt>                         node default L1 (default: zenoh)
//   link <name> connect <tcp/host:port> [l1 <name>]
//   link <name> listen  <tcp/host:port> [l1 <name>]
//   route <authority> <link-name>     ("*" authority = default route)
//
// The L1 (what carries the bytes of a link) is a per-link choice; both ends
// of a link must agree. Precedence, highest first:
//   1. environment POC_L1 = "<default>[,<port>=<l1>]..."  e.g. "tcp" or
//      "zenoh,9512=mqtt,9531=tcp" (the port is the link's endpoint port,
//      i.e. the one value both ends of a link share) — the demo switch;
//   2. the link line's own "l1 <name>";
//   3. the node's "l1 <name>" line;
//   4. zenoh.
// Environment POC_CODEC likewise overrides the codec for a whole run.
// The link/route table IS the topology enforcement: a node can only talk to
// the neighbors its config lists. Chassis, for example, has a single link to
// the Front router, so it physically cannot reach the backbone directly.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace transport_uprotocol {

struct LinkConfig {
  std::string name;
  std::string connect;  // endpoint to connect to ("" if listening)
  std::string listen;   // endpoint to listen on ("" if connecting)
  std::string l1;       // resolved L1 name for this link (see precedence above)
};

struct NodeConfig {
  std::string node_name;
  std::string codec = "protobuf";
  std::string l1 = "zenoh";  // node default
  std::vector<LinkConfig> links;
  std::map<std::string, std::string> routes;  // authority -> link name

  const LinkConfig* FindLink(const std::string& name) const {
    for (auto& l : links)
      if (l.name == name) return &l;
    return nullptr;
  }
  // Next-hop link name for an authority ("*" = default route).
  std::string RouteFor(const std::string& authority) const {
    auto it = routes.find(authority);
    if (it != routes.end()) return it->second;
    auto d = routes.find("*");
    return d != routes.end() ? d->second : std::string();
  }
};

bool LoadNodeConfig(const std::string& path, NodeConfig& out, std::string& error);

}  // namespace transport_uprotocol
