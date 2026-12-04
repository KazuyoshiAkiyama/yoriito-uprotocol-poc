// uP-L2 endpoint transport: a node (ECU, application, GUI) has links to its
// router(s); in practice exactly one uplink. Everything not addressed to the
// node itself goes out over the configured route (default: the uplink).
//
// Links are transport_port::ILink objects. Which L1 carries a link (zenoh,
// tcp, mqtt) is a per-link name in the node config; nothing in this layer,
// or above it, depends on the choice.
#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <mutex>

#include "signal_codec/codec.hpp"
#include "transport_port/link.hpp"
#include "transport_port/wire.hpp"
#include "transport_uprotocol/config.hpp"

namespace transport_uprotocol {

class NodeTransport : public transport_port::ITransport {
 public:
  explicit NodeTransport(const NodeConfig& cfg);
  ~NodeTransport() override;

  bool Open();
  bool Send(const transport_port::WireMessage& msg) override;
  void SetHandler(Handler h) override { handler_ = h; }
  bool WaitReady(int timeout_ms) override;
  const std::string& NodeName() const override { return cfg_.node_name; }

 private:
  void OnLinkData(const std::string& link_name, const uint8_t* data, size_t len);

  NodeConfig cfg_;
  std::unique_ptr<signal_codec::ICodec> codec_;
  std::map<std::string, std::unique_ptr<transport_port::ILink>> links_;
  Handler handler_;
};

// Distributed Router: forwards uP-L2 messages between links.
//  - RPC requests/responses: static next-hop table keyed by sink authority
//    (the table comes from the node config, i.e. from the vehicle network
//    configuration).
//  - Publish (Current notifications): fan-out along reverse paths learned
//    from SubscribeCurrent requests as they transit the router.
// A router never interprets signal values and holds no signal state.
class Router {
 public:
  explicit Router(const NodeConfig& cfg);
  bool Open();
  void Run();  // blocks; call from main
  void Stop() { stop_ = true; }

 private:
  void OnLinkData(const std::string& link_name, const uint8_t* data, size_t len);
  bool Forward(const std::string& link_name, const transport_port::WireMessage& msg);

  NodeConfig cfg_;
  std::unique_ptr<signal_codec::ICodec> codec_;
  std::map<std::string, std::unique_ptr<transport_port::ILink>> links_;
  std::mutex interest_mu_;
  std::map<std::string, std::map<std::string, bool>> interest_;  // path -> set of link names
  std::atomic<bool> stop_{false};
};

}  // namespace transport_uprotocol
