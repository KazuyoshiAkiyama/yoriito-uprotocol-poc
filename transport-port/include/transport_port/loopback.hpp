// In-process loopback transport for unit tests: nodes register with a Hub
// and messages are delivered directly to the sink node's handler.
// Publish messages (empty sink) are delivered to every other node; the
// SignalClient filters by its own subscription table, mirroring what the
// routed network achieves with per-router subscription tables.
#pragma once

#include <map>
#include <mutex>

#include "transport_port/wire.hpp"

namespace transport_port {

class LoopbackHub {
 public:
  void Register(const std::string& node, ITransport::Handler h) {
    std::lock_guard<std::mutex> lk(mu_);
    handlers_[node] = h;
  }
  void Unregister(const std::string& node) {
    std::lock_guard<std::mutex> lk(mu_);
    handlers_.erase(node);
  }
  void Deliver(const WireMessage& msg) {
    std::map<std::string, ITransport::Handler> copy;
    {
      std::lock_guard<std::mutex> lk(mu_);
      copy = handlers_;
    }
    if (!msg.sink.empty()) {
      auto it = copy.find(msg.sink);
      if (it != copy.end() && it->second) it->second(msg);
      return;
    }
    for (auto& kv : copy) {
      if (kv.first != msg.source && kv.second) kv.second(msg);
    }
  }

 private:
  std::mutex mu_;
  std::map<std::string, ITransport::Handler> handlers_;
};

class LoopbackTransport : public ITransport {
 public:
  LoopbackTransport(LoopbackHub* hub, std::string node) : hub_(hub), node_(node) {}
  ~LoopbackTransport() override { hub_->Unregister(node_); }

  bool Send(const WireMessage& msg) override {
    hub_->Deliver(msg);
    return true;
  }
  void SetHandler(Handler h) override { hub_->Register(node_, h); }
  bool WaitReady(int /*timeout_ms*/) override { return true; }
  const std::string& NodeName() const override { return node_; }

 private:
  LoopbackHub* hub_;
  std::string node_;
};

}  // namespace transport_port
