// Node configuration (line-based text):
//   node <name>
//   codec <protobuf|msgpack|json>
//   link <name> connect <tcp/host:port>
//   link <name> listen  <tcp/host:port>
//   route <authority> <link-name>     ("*" authority = default route)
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
};

struct NodeConfig {
  std::string node_name;
  std::string codec = "protobuf";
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
