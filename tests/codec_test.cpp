// Codec Port round-trip tests: every codec must reproduce the same message.
#include <cstdio>
#include <cstring>
#include <vector>

#include "signal_codec/codec.hpp"

namespace tp = transport_port;
using namespace signal_api;

static int g_fail = 0;
#define CHECK(cond)                                       \
  do {                                                    \
    if (!(cond)) {                                        \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
      ++g_fail;                                           \
    }                                                     \
  } while (0)

static bool Same(const tp::WireMessage& a, const tp::WireMessage& b) {
  return a.type == b.type && a.method == b.method && a.source == b.source && a.sink == b.sink &&
         a.correlation_id == b.correlation_id && a.signal_path == b.signal_path &&
         a.has_value == b.has_value && (!a.has_value || a.value.Equals(b.value)) &&
         a.has_target == b.has_target && (!a.has_target || a.target.Equals(b.target)) &&
         a.accepted == b.accepted && a.result_code == b.result_code && a.reason == b.reason &&
         a.availability == b.availability && a.quality == b.quality && a.sequence == b.sequence &&
         a.timestamp_ms == b.timestamp_ms;
}

static tp::WireMessage Sample(int kind) {
  tp::WireMessage m;
  m.source = "front-ecu";
  m.sink = "hpc-app";
  m.correlation_id = 42;
  m.signal_path = "Vehicle.Body.Lights.Headlights";
  m.sequence = 7;
  m.timestamp_ms = 1735689600000LL;
  if (kind == 0) {
    m.type = tp::MsgType::RpcRequest;
    m.method = tp::Method::SetTarget;
    m.has_value = true;
    m.value = SignalValue::Text("LowBeam");
  } else if (kind == 1) {
    m.type = tp::MsgType::RpcResponse;
    m.method = tp::Method::SetTarget;
    m.accepted = false;
    m.result_code = ResultCode::EpbEngaged;
    m.reason = "parking brake is engaged";
  } else {
    m.type = tp::MsgType::Publish;
    m.method = tp::Method::NotifyCurrent;
    m.sink = "";
    m.has_value = true;
    m.value = SignalValue::Double(-12.5);
    m.has_target = true;
    m.target = SignalValue::Double(20.0);
    m.availability = Availability::Available;
    m.quality = Quality::Good;
  }
  return m;
}

int main() {
  std::vector<std::unique_ptr<signal_codec::ICodec>> codecs;
  codecs.push_back(signal_codec::MakeProtobufCodec());
  codecs.push_back(signal_codec::MakeMsgpackCodec());
  codecs.push_back(signal_codec::MakeJsonCodec());
  for (auto& c : codecs) {
    for (int k = 0; k < 3; ++k) {
      tp::WireMessage in = Sample(k);
      std::vector<uint8_t> buf;
      CHECK(c->Encode(in, buf));
      CHECK(!buf.empty());
      tp::WireMessage out;
      CHECK(c->Decode(buf.data(), buf.size(), out));
      if (!Same(in, out)) {
        std::printf("FAIL codec %s kind %d: round-trip mismatch\n", c->Name(), k);
        ++g_fail;
      }
    }
    // Cross-check: a truncated buffer must fail cleanly, not crash.
    std::vector<uint8_t> buf;
    c->Encode(Sample(0), buf);
    tp::WireMessage out;
    c->Decode(buf.data(), buf.size() / 2, out);  // result may vary; must not crash
  }
  std::printf(g_fail == 0 ? "codec-test: ALL PASS\n" : "codec-test: %d FAILURES\n", g_fail);
  return g_fail == 0 ? 0 : 1;
}
