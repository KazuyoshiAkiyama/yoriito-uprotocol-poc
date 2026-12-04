// Transport Port: the seam between the Signal API layer and the wire.
// Messages are addressed with uProtocol-style URIs: the authority is the
// node name (e.g. "front-ecu"), the resource is the VSS signal path.
// Implementations: transport-uprotocol (uP-L2; its L1 is swappable behind
// transport_port::ILink, see link.hpp), transport-loopback (in-process, for
// tests). A SOME/IP or gRPC adapter can implement the same interface later
// without touching the Signal API layer.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "signal_api/types.hpp"

namespace transport_port {

enum class MsgType { RpcRequest, RpcResponse, Publish };
enum class Method {
  None,
  GetCurrent,
  GetTarget,
  SetTarget,
  SubscribeCurrent,
  Unsubscribe,
  NotifyCurrent,  // used with MsgType::Publish
};

// Flat wire message. The Codec Port (signal-codec) serializes this struct;
// the same logical message exists in protobuf / MessagePack / JSON form.
struct WireMessage {
  MsgType type = MsgType::Publish;
  Method method = Method::None;
  std::string source;  // sender node name (uProtocol authority)
  std::string sink;    // destination node name; empty for Publish (fan-out by subscription)
  uint64_t correlation_id = 0;
  std::string signal_path;

  bool has_value = false;
  signal_api::SignalValue value;
  bool has_target = false;
  signal_api::SignalValue target;

  bool accepted = false;
  signal_api::ResultCode result_code = signal_api::ResultCode::InternalError;
  std::string reason;
  signal_api::Availability availability = signal_api::Availability::Unknown;
  signal_api::Quality quality = signal_api::Quality::Invalid;
  uint64_t sequence = 0;
  int64_t timestamp_ms = 0;
};

class ITransport {
 public:
  virtual ~ITransport() = default;
  // Route a message toward its sink (or fan it out, for Publish).
  virtual bool Send(const WireMessage& msg) = 0;
  using Handler = std::function<void(const WireMessage&)>;
  virtual void SetHandler(Handler h) = 0;
  // True once the node's link(s) are established.
  virtual bool WaitReady(int timeout_ms) = 0;
  virtual const std::string& NodeName() const = 0;
};

int64_t NowMs();

}  // namespace transport_port
