#include "transport_uprotocol/node_transport.hpp"

#include <cstdio>
#include <cstdlib>

#include <chrono>
#include <thread>

namespace transport_uprotocol {
namespace tp = transport_port;

NodeTransport::NodeTransport(const NodeConfig& cfg) : cfg_(cfg) {
  codec_ = signal_codec::MakeCodec(cfg_.codec);
}

NodeTransport::~NodeTransport() = default;

bool NodeTransport::Open() {
  for (auto& lc : cfg_.links) {
    auto link = std::unique_ptr<ZenohLink>(new ZenohLink(lc));
    link->SetRawHandler([this, name = lc.name](const uint8_t* d, size_t n) {
      OnLinkData(name, d, n);
    });
    if (!link->Open()) return false;
    links_[lc.name] = std::move(link);
  }
  return true;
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
  for (auto& lc : cfg_.links) {
    auto link = std::unique_ptr<ZenohLink>(new ZenohLink(lc));
    link->SetRawHandler([this, name = lc.name](const uint8_t* d, size_t n) {
      OnLinkData(name, d, n);
    });
    if (!link->Open()) return false;
    links_[lc.name] = std::move(link);
  }
  return true;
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
