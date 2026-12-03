// One point-to-point L1 link between two neighboring nodes, carried by a
// dedicated Zenoh (zenoh-pico) peer session. uP-L2 messages ride on top as
// codec-encoded byte payloads on a single key expression.
//
// zenoh-pico is used purely as the L1 byte pipe (the uProtocol spec treats
// the transport as replaceable); all uProtocol addressing, RPC correlation
// and routing decisions live in the uP-L2 code of this project, mirroring
// the design in which Distributed Routers route uProtocol messages.
//
// Link readiness: a small HELLO/HELLO_ACK handshake runs over the link so
// nodes can start in any order; data sent before the handshake completes is
// queued briefly.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "transport_uprotocol/config.hpp"

namespace transport_uprotocol {

class ZenohLink {
 public:
  explicit ZenohLink(const LinkConfig& cfg);
  ~ZenohLink();
  ZenohLink(const ZenohLink&) = delete;
  ZenohLink& operator=(const ZenohLink&) = delete;

  bool Open();
  void Close();
  // Raw frame send (already codec-encoded). Returns false if the link is down.
  bool SendRaw(const uint8_t* data, size_t len);
  bool PeerSeen() const { return peer_seen_.load(); }
  const std::string& Name() const { return cfg_.name; }

  using RawHandler = std::function<void(const uint8_t* data, size_t len)>;
  void SetRawHandler(RawHandler h) { handler_ = h; }

  // Called from the zenoh read task via the subscriber closure.
  void OnSample(const uint8_t* data, size_t len);

 private:
  void HelloLoop();
  bool SendFrame(uint8_t kind, const uint8_t* data, size_t len);

  LinkConfig cfg_;
  RawHandler handler_;
  void* session_ = nullptr;  // z_owned_session_t (opaque; zenoh types stay in the .cpp)
  void* sub_ = nullptr;      // z_owned_subscriber_t
  std::atomic<bool> peer_seen_{false};
  std::atomic<bool> stop_{false};
  std::thread hello_thread_;
  std::mutex put_mu_;
  std::mutex queue_mu_;
  std::vector<std::vector<uint8_t>> pending_;
};

}  // namespace transport_uprotocol
