// A link is point-to-point and message-oriented: SendRaw() hands over one
// whole codec-encoded uP-L2 message, the handler receives one whole message.
// Ordering is preserved per link. Reliability is whatever the L1 gives
// (see docs/l1-swap.md); uP-L2 does not retransmit.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace transport_port {

struct LinkEndpoint {
  std::string name;
  std::string connect;
  std::string listen;
};

class ILink {
 public:
  virtual ~ILink() = default;
  // Bring the link up. Peers may start in any order; false = cannot work at
  // all (bad endpoint, L1 not available, gave up waiting).
  virtual bool Open() = 0;
  virtual void Close() = 0;
  // Send one uP-L2 message. False if it was neither sent nor queued.
  virtual bool SendRaw(const uint8_t* data, size_t len) = 0;
  // True once the neighbour on this link has been seen (handshake done).
  virtual bool PeerSeen() const = 0;
  virtual const std::string& Name() const = 0;
  virtual const char* L1Name() const = 0;

  using RawHandler = std::function<void(const uint8_t* data, size_t len)>;
  // Called on an L1 receive thread, one call per received message.
  virtual void SetRawHandler(RawHandler h) = 0;
};

}
