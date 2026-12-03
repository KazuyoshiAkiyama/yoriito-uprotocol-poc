// Codec Port: serializes transport_port::WireMessage.
// Protocol Buffers is the default (the design reuses the Yoriito VISS
// protobuf premise); MessagePack and JSON are selectable alternatives so
// the PoC can compare size and encode/decode cost on identical payloads.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "transport_port/wire.hpp"

namespace signal_codec {

class ICodec {
 public:
  virtual ~ICodec() = default;
  virtual const char* Name() const = 0;
  virtual bool Encode(const transport_port::WireMessage& msg, std::vector<uint8_t>& out) const = 0;
  virtual bool Decode(const uint8_t* data, size_t len, transport_port::WireMessage& out) const = 0;
};

std::unique_ptr<ICodec> MakeProtobufCodec();
std::unique_ptr<ICodec> MakeMsgpackCodec();
std::unique_ptr<ICodec> MakeJsonCodec();
// "protobuf" | "msgpack" | "json" (default: protobuf)
std::unique_ptr<ICodec> MakeCodec(const std::string& name);

}  // namespace signal_codec
