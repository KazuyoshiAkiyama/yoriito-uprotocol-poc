#include "transport_uprotocol/node_transport.hpp"

#include <cstdio>
#include <cstdlib>

#include <chrono>
#include <thread>

#include "transport_l1/factory.hpp"

namespace transport_uprotocol {
namespace tp = transport_port;

namespace {
// Create and open every link of a node. The L1 is chosen by name per link;
// this is the only place uP-L2 touches the L1 factory.
template <typename OnData>
bool OpenLinks(const NodeConfig& cfg, std::map<std::string, std::unique_ptr<tp::ILink>>& links,
               OnData on_data) {
  for (auto& lc : cfg.links) {
    tp::LinkEndpoint ep;
    ep.name = lc.name;
    ep.connect = lc.connect;
    ep.listen = lc.listen;
    std::unique_ptr<tp::ILink> link = transport_l1::MakeLink(lc.l1, ep);
    if (!link) {
      std::fprintf(stderr, "%s: link %s: unknown or unavailable L1 '%s' (built with: %s)\n",
                   cfg.node_name.c_str(), lc.name.c_str(), lc.l1.c_str(),
                   transport_l1::AvailableL1s());
      return false;
    }
    std::fprintf(stderr, "%s: link %s l1=%s %s %s\n", cfg.node_name.c_str(), lc.name.c_str(),
                 link->L1Name(), lc.listen.empty() ? "connect" : "listen",
                 lc.listen.empty() ? lc.connect.c_str() : lc.listen.c_str());
    link->SetRawHandler([on_data, name = lc.name](const uint8_t* d, size_t n) {
      on_data(name, d, n);
    });
    if (!link->Open()) {
      std::fprintf(stderr, "%s: link %s (l1=%s) failed to open\n", cfg.node_name.c_str(),
                   lc.name.c_str(), link->L1Name());
      return false;
    }
    links[lc.name] = std::move(link);
  }
  return true;
}
}  // namespace

NodeTransport::NodeTransport(const NodeConfig& cfg) : cfg_(cfg) {
  codec_ = signal_codec::MakeCodec(cfg_.codec);
}

NodeTransport::~NodeTransport() = default;

bool NodeTransport::Open() {
  return OpenLinks(cfg_, links_, [this](const std::string& name, const uint8_t* d, size_t n) {
    OnLinkData(name, d, n);
  });
}

bool NodeTransport::WaitReady(int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    bool all = !links_.empty();
    for (auto& kv : links_) all = all && kv.second->PeerSeen();
    if (all) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return false;
}

bool NodeTransport::Send(const tp::WireMessage& msg) {
  if (msg.sink == cfg_.node_name) {
    if (handler_) handler_(msg);
    return true;
  }
  std::string link_name = cfg_.RouteFor(msg.sink);
  if (link_name.empty() && !cfg_.links.empty()) link_name = cfg_.links[0].name;
  auto it = links_.find(link_name);
  if (it == links_.end()) return false;
  std::vector<uint8_t> buf;
  if (!codec_->Encode(msg, buf)) return false;
  return it->second->SendRaw(buf.data(), buf.size());
}

void NodeTransport::OnLinkData(const std::string& link_name, const uint8_t* data, size_t len) {
  tp::WireMessage msg;
  if (!codec_->Decode(data, len, msg)) {
    if (std::getenv("POC_TRACE")) std::fprintf(stderr, "[trace] %s: decode FAILED on link %s (%zu bytes)\n", cfg_.node_name.c_str(), link_name.c_str(), len);
    return;
  }
  if (std::getenv("POC_TRACE"))
    std::fprintf(stderr, "[trace] %s: recv type=%d method=%d path=%s sink=%s corr=%llu on link %s\n",
                 cfg_.node_name.c_str(), (int)msg.type, (int)msg.method, msg.signal_path.c_str(),
                 msg.sink.c_str(), (unsigned long long)msg.correlation_id, link_name.c_str());
  if (handler_) handler_(msg);
}

// ---------------- Router ----------------

Router::Router(const NodeConfig& cfg) : cfg_(cfg) {
  codec_ = signal_codec::MakeCodec(cfg_.codec);
}

bool Router::Open() {
  return OpenLinks(cfg_, links_, [this](const std::string& name, const uint8_t* d, size_t n) {
    OnLinkData(name, d, n);
  });
}

void Router::Run() {
  while (!stop_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

bool Router::Forward(const std::string& link_name, const tp::WireMessage& msg) {
  auto it = links_.find(link_name);
  if (it == links_.end()) return false;
  std::vector<uint8_t> buf;
  if (!codec_->Encode(msg, buf)) return false;
  return it->second->SendRaw(buf.data(), buf.size());
}

void Router::OnLinkData(const std::string& link_name, const uint8_t* data, size_t len) {
  tp::WireMessage msg;
  if (!codec_->Decode(data, len, msg)) {
    if (std::getenv("POC_TRACE")) std::fprintf(stderr, "[trace] router %s: decode FAILED on link %s\n", cfg_.node_name.c_str(), link_name.c_str());
    return;
  }
  if (std::getenv("POC_TRACE"))
    std::fprintf(stderr, "[trace] router %s: recv type=%d method=%d path=%s sink=%s corr=%llu on link %s\n",
                 cfg_.node_name.c_str(), (int)msg.type, (int)msg.method, msg.signal_path.c_str(),
                 msg.sink.c_str(), (unsigned long long)msg.correlation_id, link_name.c_str());

  // Learn / forget publish interest from transiting subscription RPCs.
  if (msg.type == tp::MsgType::RpcRequest && msg.method == tp::Method::SubscribeCurrent) {
    std::lock_guard<std::mutex> lk(interest_mu_);
    interest_[msg.signal_path][link_name] = true;
  } else if (msg.type == tp::MsgType::RpcRequest && msg.method == tp::Method::Unsubscribe) {
    std::lock_guard<std::mutex> lk(interest_mu_);
    auto it = interest_.find(msg.signal_path);
    if (it != interest_.end()) it->second.erase(link_name);
  }

  if (msg.type == tp::MsgType::Publish) {
    std::map<std::string, bool> targets;
    {
      std::lock_guard<std::mutex> lk(interest_mu_);
      auto it = interest_.find(msg.signal_path);
      if (it != interest_.end()) targets = it->second;
    }
    for (auto& kv : targets) {
      if (kv.first != link_name) Forward(kv.first, msg);
    }
    return;
  }

  // RPC request/response: static route by sink authority.
  if (msg.sink.empty() || msg.sink == cfg_.node_name) return;
  std::string next = cfg_.RouteFor(msg.sink);
  if (!next.empty() && next != link_name) Forward(next, msg);
}

}  // namespace transport_uprotocol
