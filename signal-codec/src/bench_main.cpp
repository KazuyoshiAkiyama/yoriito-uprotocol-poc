// Codec comparison bench: encodes/decodes representative wire messages with
// every codec and prints size + encode/decode throughput.
#include <chrono>
#include <cstdio>
#include <vector>

#include "signal_codec/codec.hpp"

namespace tp = transport_port;
using namespace signal_api;

static tp::WireMessage Sample(int k) {
  tp::WireMessage m;
  m.type = tp::MsgType::Publish;
  m.method = tp::Method::NotifyCurrent;
  m.source = "chassis-ecu";
  m.signal_path = "Vehicle.Chassis.SteeringWheel.Angle";
  m.has_value = true;
  m.value = SignalValue::Double(-20.0 + k * 0.25);
  m.availability = Availability::Available;
  m.quality = Quality::Good;
  m.sequence = 1000 + k;
  m.timestamp_ms = tp::NowMs();
  return m;
}

int main() {
  std::vector<std::unique_ptr<signal_codec::ICodec>> codecs;
  codecs.push_back(signal_codec::MakeProtobufCodec());
  codecs.push_back(signal_codec::MakeMsgpackCodec());
  codecs.push_back(signal_codec::MakeJsonCodec());
  const int kN = 20000;
  std::printf("%-10s %10s %14s %14s\n", "codec", "bytes/msg", "encode msg/s", "decode msg/s");
  for (auto& c : codecs) {
    std::vector<uint8_t> buf;
    c->Encode(Sample(0), buf);
    auto t0 = std::chrono::steady_clock::now();
    size_t total = 0;
    for (int k = 0; k < kN; ++k) {
      c->Encode(Sample(k % 100), buf);
      total += buf.size();
    }
    auto t1 = std::chrono::steady_clock::now();
    tp::WireMessage out;
    int ok = 0;
    for (int k = 0; k < kN; ++k) ok += c->Decode(buf.data(), buf.size(), out) ? 1 : 0;
    auto t2 = std::chrono::steady_clock::now();
    double enc_s = std::chrono::duration<double>(t1 - t0).count();
    double dec_s = std::chrono::duration<double>(t2 - t1).count();
    std::printf("%-10s %10zu %14.0f %14.0f  (decoded %d/%d)\n", c->Name(), total / kN,
                kN / enc_s, kN / dec_s, ok, kN);
  }
  return 0;
}
