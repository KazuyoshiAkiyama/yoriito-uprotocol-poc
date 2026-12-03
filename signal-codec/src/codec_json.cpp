#include "signal_codec/codec.hpp"

#include <nlohmann/json.hpp>

namespace signal_codec {
namespace {

using namespace signal_api;
namespace tp = transport_port;
using nlohmann::json;

json ValueToJson(const SignalValue& v) {
  return json{{"type", static_cast<int>(v.type)}, {"b", v.b}, {"i", v.i}, {"d", v.d}, {"s", v.s}};
}

bool ValueFromJson(const json& j, SignalValue& v) {
  if (!j.is_object()) return false;
  v.type = static_cast<ValueType>(j.value("type", 0));
  v.b = j.value("b", false);
  v.i = j.value("i", int64_t{0});
  v.d = j.value("d", 0.0);
  v.s = j.value("s", std::string());
  return true;
}

class JsonCodec : public ICodec {
 public:
  const char* Name() const override { return "json"; }
  bool Encode(const tp::WireMessage& msg, std::vector<uint8_t>& out) const override {
    json j;
    j["type"] = static_cast<int>(msg.type);
    j["method"] = static_cast<int>(msg.method);
    j["source"] = msg.source;
    j["sink"] = msg.sink;
    j["correlation_id"] = msg.correlation_id;
    j["signal_path"] = msg.signal_path;
    j["has_value"] = msg.has_value;
    j["value"] = ValueToJson(msg.value);
    j["has_target"] = msg.has_target;
    j["target"] = ValueToJson(msg.target);
    j["accepted"] = msg.accepted;
    j["result_code"] = static_cast<int>(msg.result_code);
    j["reason"] = msg.reason;
    j["availability"] = static_cast<int>(msg.availability);
    j["quality"] = static_cast<int>(msg.quality);
    j["sequence"] = msg.sequence;
    j["timestamp_ms"] = msg.timestamp_ms;
    std::string s = j.dump();
    out.assign(s.begin(), s.end());
    return true;
  }
  bool Decode(const uint8_t* data, size_t len, tp::WireMessage& out) const override {
    try {
      json j = json::parse(data, data + len);
      out.type = static_cast<tp::MsgType>(j.value("type", 0));
      out.method = static_cast<tp::Method>(j.value("method", 0));
      out.source = j.value("source", std::string());
      out.sink = j.value("sink", std::string());
      out.correlation_id = j.value("correlation_id", uint64_t{0});
      out.signal_path = j.value("signal_path", std::string());
      out.has_value = j.value("has_value", false);
      if (j.contains("value") && !ValueFromJson(j["value"], out.value)) return false;
      out.has_target = j.value("has_target", false);
      if (j.contains("target") && !ValueFromJson(j["target"], out.target)) return false;
      out.accepted = j.value("accepted", false);
      out.result_code = static_cast<ResultCode>(j.value("result_code", 0));
      out.reason = j.value("reason", std::string());
      out.availability = static_cast<Availability>(j.value("availability", 0));
      out.quality = static_cast<Quality>(j.value("quality", 0));
      out.sequence = j.value("sequence", uint64_t{0});
      out.timestamp_ms = j.value("timestamp_ms", int64_t{0});
      return true;
    } catch (...) {
      return false;
    }
  }
};

}  // namespace

std::unique_ptr<ICodec> MakeJsonCodec() { return std::unique_ptr<ICodec>(new JsonCodec()); }

std::unique_ptr<ICodec> MakeCodec(const std::string& name) {
  if (name == "msgpack") return MakeMsgpackCodec();
  if (name == "json") return MakeJsonCodec();
  return MakeProtobufCodec();
}

}  // namespace signal_codec
