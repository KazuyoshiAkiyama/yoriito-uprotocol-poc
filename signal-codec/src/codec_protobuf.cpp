#include "signal_codec/codec.hpp"

#include "wire.pb.h"

namespace signal_codec {
namespace {

using namespace signal_api;
namespace tp = transport_port;

void ToProto(const SignalValue& v, poc::wire::SignalValueMsg* m) {
  m->set_type(static_cast<int32_t>(v.type));
  m->set_b(v.b);
  m->set_i(v.i);
  m->set_d(v.d);
  m->set_s(v.s);
}

SignalValue FromProto(const poc::wire::SignalValueMsg& m) {
  SignalValue v;
  v.type = static_cast<ValueType>(m.type());
  v.b = m.b();
  v.i = m.i();
  v.d = m.d();
  v.s = m.s();
  return v;
}

class ProtobufCodec : public ICodec {
 public:
  const char* Name() const override { return "protobuf"; }
  bool Encode(const tp::WireMessage& msg, std::vector<uint8_t>& out) const override {
    poc::wire::WireMessageMsg m;
    m.set_type(static_cast<int32_t>(msg.type));
    m.set_method(static_cast<int32_t>(msg.method));
    m.set_source(msg.source);
    m.set_sink(msg.sink);
    m.set_correlation_id(msg.correlation_id);
    m.set_signal_path(msg.signal_path);
    m.set_value_present(msg.has_value);
    if (msg.has_value) ToProto(msg.value, m.mutable_value());
    m.set_target_present(msg.has_target);
    if (msg.has_target) ToProto(msg.target, m.mutable_target());
    m.set_accepted(msg.accepted);
    m.set_result_code(static_cast<int32_t>(msg.result_code));
    m.set_reason(msg.reason);
    m.set_availability(static_cast<int32_t>(msg.availability));
    m.set_quality(static_cast<int32_t>(msg.quality));
    m.set_sequence(msg.sequence);
    m.set_timestamp_ms(msg.timestamp_ms);
    out.resize(m.ByteSizeLong());
    return m.SerializeToArray(out.data(), static_cast<int>(out.size()));
  }
  bool Decode(const uint8_t* data, size_t len, tp::WireMessage& out) const override {
    poc::wire::WireMessageMsg m;
    if (!m.ParseFromArray(data, static_cast<int>(len))) return false;
    out.type = static_cast<tp::MsgType>(m.type());
    out.method = static_cast<tp::Method>(m.method());
    out.source = m.source();
    out.sink = m.sink();
    out.correlation_id = m.correlation_id();
    out.signal_path = m.signal_path();
    out.has_value = m.value_present();
    if (m.has_value()) out.value = FromProto(m.value());
    out.has_target = m.target_present();
    if (m.has_target()) out.target = FromProto(m.target());
    out.accepted = m.accepted();
    out.result_code = static_cast<ResultCode>(m.result_code());
    out.reason = m.reason();
    out.availability = static_cast<Availability>(m.availability());
    out.quality = static_cast<Quality>(m.quality());
    out.sequence = m.sequence();
    out.timestamp_ms = m.timestamp_ms();
    return true;
  }
};

}  // namespace

std::unique_ptr<ICodec> MakeProtobufCodec() { return std::unique_ptr<ICodec>(new ProtobufCodec()); }

}  // namespace signal_codec
