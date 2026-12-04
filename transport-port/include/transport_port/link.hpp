// L1 Link Port: the second seam of the Transport Port, below uP-L2.
//
// ITransport (wire.hpp) is the seam between the Signal API layer and the
// uProtocol layer. ILink is the seam between uP-L2 and whatever carries the
// bytes between two neighbouring nodes (uProtocol L1). uP-L2 — addressing,
// RPC correlation, routing, publish fan-out (transport-uprotocol) — only
// ever sees this interface; the concrete L1s (zenoh-pico, raw TCP, MQTT 5)
// live in transport-l1 and are picked per link by name at start-up.
//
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

// Where a link attaches. Exactly one of connect / listen is set. The
// endpoint string ("tcp/host:port") is the link's identity on the vehicle
// network: both ends are configured with the same port, whichever L1
// carries it (an L1 that has no notion of ports, like MQTT, derives its
// own address — a topic pair — from it).
struct LinkEndpoint {
  std::string name;     // local name of the link (routing table key)
  std::string connect;  // endpoint to connect to ("" if listening)
  std::string listen;   // endpoint to listen on ("" if connecting)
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

}  // namespace transport_port
