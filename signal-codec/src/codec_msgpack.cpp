#include "signal_codec/codec.hpp"

#include <msgpack.hpp>

namespace signal_codec {
namespace {

using namespace signal_api;
namespace tp = transport_port;

// Positional array encoding (schema is fixed by field order):
// [type, method, source, sink, correlation_id, signal_path,
//  has_value, value[5], has_target, target[5],
//  accepted, result_code, reason, availability, quality, sequence, timestamp_ms]
void PackValue(msgpack::packer<msgpack::sbuffer>& pk, const SignalValue& v) {
  pk.pack_array(5);
  pk.pack(static_cast<int>(v.type));
  pk.pack(v.b);
  pk.pack(v.i);
  pk.pack(v.d);
  pk.pack(v.s);
}

bool UnpackValue(const msgpack::object& o, SignalValue& v) {
  if (o.type != msgpack::type::ARRAY || o.via.array.size != 5) return false;
  auto* a = o.via.array.ptr;
  v.type = static_cast<ValueType>(a[0].as<int>());
  v.b = a[1].as<bool>();
  v.i = a[2].as<int64_t>();
  v.d = a[3].as<double>();
  v.s = a[4].as<std::string>();
  return true;
}

class MsgpackCodec : public ICodec {
 public:
  const char* Name() const override { return "msgpack"; }
  bool Encode(const tp::WireMessage& msg, std::vector<uint8_t>& out) const override {
    msgpack::sbuffer buf;
    msgpack::packer<msgpack::sbuffer> pk(buf);
    pk.pack_array(17);
    pk.pack(static_cast<int>(msg.type));
    pk.pack(static_cast<int>(msg.method));
    pk.pack(msg.source);
    pk.pack(msg.sink);
    pk.pack(msg.correlation_id);
    pk.pack(msg.signal_path);
    pk.pack(msg.has_value);
    PackValue(pk, msg.value);
    pk.pack(msg.has_target);
    PackValue(pk, msg.target);
    pk.pack(msg.accepted);
    pk.pack(static_cast<int>(msg.result_code));
    pk.pack(msg.reason);
    pk.pack(static_cast<int>(msg.availability));
    pk.pack(static_cast<int>(msg.quality));
    pk.pack(msg.sequence);
    pk.pack(msg.timestamp_ms);
    out.assign(buf.data(), buf.data() + buf.size());
    return true;
  }
  bool Decode(const uint8_t* data, size_t len, tp::WireMessage& out) const override {
    try {
      msgpack::object_handle oh = msgpack::unpack(reinterpret_cast<const char*>(data), len);
      msgpack::object o = oh.get();
      if (o.type != msgpack::type::ARRAY || o.via.array.size != 17) return false;
      auto* a = o.via.array.ptr;
      out.type = static_cast<tp::MsgType>(a[0].as<int>());
      out.method = static_cast<tp::Method>(a[1].as<int>());
      out.source = a[2].as<std::string>();
      out.sink = a[3].as<std::string>();
      out.correlation_id = a[4].as<uint64_t>();
      out.signal_path = a[5].as<std::string>();
      out.has_value = a[6].as<bool>();
      if (!UnpackValue(a[7], out.value)) return false;
      out.has_target = a[8].as<bool>();
      if (!UnpackValue(a[9], out.target)) return false;
      out.accepted = a[10].as<bool>();
      out.result_code = static_cast<ResultCode>(a[11].as<int>());
      out.reason = a[12].as<std::string>();
      out.availability = static_cast<Availability>(a[13].as<int>());
      out.quality = static_cast<Quality>(a[14].as<int>());
      out.sequence = a[15].as<uint64_t>();
      out.timestamp_ms = a[16].as<int64_t>();
      return true;
    } catch (...) {
      return false;
    }
  }
};

}  // namespace

std::unique_ptr<ICodec> MakeMsgpackCodec() { return std::unique_ptr<ICodec>(new MsgpackCodec()); }

}  // namespace signal_codec
