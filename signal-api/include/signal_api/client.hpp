// Signal API client: the application-facing API. The contract is the five
// operations below; applications never see transports, URIs or codecs.
//
//   GetCurrent / GetTarget / SetTarget / SubscribeCurrent / Unsubscribe
//
// Implementation: uProtocol-style RPC (request/response) for the first
// three, publish/subscribe for Current notifications, over whatever
// transport_port::ITransport the application was given.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>

#include "signal_api/catalog.hpp"
#include "signal_api/types.hpp"
#include "transport_port/wire.hpp"

namespace signal_api {

class SignalClient {
 public:
  explicit SignalClient(transport_port::ITransport* transport)
      : transport_(transport) {
    transport_->SetHandler([this](const transport_port::WireMessage& m) { OnMessage(m); });
  }

  bool WaitReady(int timeout_ms) { return transport_->WaitReady(timeout_ms); }

  // --- the five contract operations ---
  bool GetCurrent(const std::string& path, SignalUpdate& out, int timeout_ms = 3000);
  bool GetTarget(const std::string& path, SignalUpdate& out, int timeout_ms = 3000);
  SetTargetResult SetTarget(const std::string& path, const SignalValue& value, int timeout_ms = 3000);

  using UpdateCallback = std::function<void(const SignalUpdate&)>;
  // Returns a subscription handle (>0) or 0 on failure.
  uint64_t SubscribeCurrent(const std::string& path, UpdateCallback cb, int timeout_ms = 3000);
  void Unsubscribe(uint64_t handle);

  // Catalog access (metadata; in the design this is the Catalog/Inspect side,
  // separate from the data-plane operations above).
  static const SignalDef* Find(const std::string& path) { return FindSignal(path); }

 private:
  void OnMessage(const transport_port::WireMessage& m);
  bool Rpc(const std::string& path, transport_port::Method method,
           const SignalValue* value, transport_port::WireMessage& resp, int timeout_ms);

  transport_port::ITransport* transport_;
  std::atomic<uint64_t> next_corr_{1};
  std::atomic<uint64_t> next_sub_{1};

  std::mutex mu_;
  std::condition_variable cv_;
  std::map<uint64_t, transport_port::WireMessage> responses_;
  std::map<uint64_t, bool> response_ready_;
  struct Sub {
    std::string path;
    UpdateCallback cb;
  };
  std::map<uint64_t, Sub> subs_;            // handle -> subscription
  std::map<std::string, uint64_t> by_path_; // path -> handle
};

}  // namespace signal_api
