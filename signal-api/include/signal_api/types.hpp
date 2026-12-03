// Signal API core types. Part of the application-facing contract:
// this header (and client.hpp) is the boundary applications code against.
// Written in a restricted C++ subset (no exceptions, no RTTI) so the same
// core can move to an AUTOSAR CP environment later.
#pragma once

#include <cstdint>
#include <string>

namespace signal_api {

enum class ValueType { Bool, Int, Double, Text };

struct SignalValue {
  ValueType type = ValueType::Bool;
  bool b = false;
  int64_t i = 0;
  double d = 0.0;
  std::string s;

  static SignalValue Bool(bool v) { SignalValue x; x.type = ValueType::Bool; x.b = v; return x; }
  static SignalValue Int(int64_t v) { SignalValue x; x.type = ValueType::Int; x.i = v; return x; }
  static SignalValue Double(double v) { SignalValue x; x.type = ValueType::Double; x.d = v; return x; }
  static SignalValue Text(const std::string& v) { SignalValue x; x.type = ValueType::Text; x.s = v; return x; }

  bool Equals(const SignalValue& o) const {
    if (type != o.type) return false;
    switch (type) {
      case ValueType::Bool: return b == o.b;
      case ValueType::Int: return i == o.i;
      case ValueType::Double: return d == o.d;
      case ValueType::Text: return s == o.s;
    }
    return false;
  }
  // Numeric view for range checks / physics. Only meaningful for Int/Double.
  double AsNumber() const { return type == ValueType::Int ? static_cast<double>(i) : d; }
  std::string ToString() const;
};

enum class Availability { Available, Unavailable, Unknown };
enum class Quality { Good, Stale, Invalid };

enum class ResultCode {
  Accepted,      // SetTarget accepted (does NOT mean the value was reached)
  OutOfRange,    // value outside the defined range / not an allowed enum member
  InvalidType,   // value type does not match the signal definition
  NotSettable,   // signal is a sensor (no Target)
  NotFound,      // unknown VSS path
  Unavailable,   // owner or its plant link is down
  GearPark,      // rejected because of gear state (reserved; see docs)
  EpbEngaged,    // drive request while the parking brake is engaged
  UnsafeState,   // vehicle state forbids the operation (e.g. gear change while moving)
  Timeout,       // no response from the owner within the deadline
  InternalError,
};

const char* ResultCodeName(ResultCode c);
const char* AvailabilityName(Availability a);
const char* QualityName(Quality q);

// A point-in-time view of one signal as reported by its owner.
struct SignalUpdate {
  std::string path;
  bool has_value = false;
  SignalValue value;
  bool has_target = false;
  SignalValue target;
  Availability availability = Availability::Unknown;
  Quality quality = Quality::Invalid;
  uint64_t sequence = 0;       // owner-local, monotonically increasing
  int64_t timestamp_ms = 0;    // owner-side observation time (unix ms)
};

struct SetTargetResult {
  bool accepted = false;
  ResultCode code = ResultCode::InternalError;
  std::string reason;
  uint64_t owner_sequence = 0;
};

// Static definition of one signal (from the vehicle signal catalog).
struct SignalDef {
  const char* path;
  const char* owner_zone;   // central | front | chassis | powertrain | rear
  const char* owner_node;   // uProtocol authority of the owning ECU node
  ValueType type;
  bool settable;
  double min_value;         // numeric range (Int/Double signals)
  double max_value;
  const char* enum_values;  // comma-separated allowed values for Text signals, "" otherwise
  const char* unit;
  const char* drive_key;    // PAL device key used to drive the actuator ("" for sensors)
  const char* state_key;    // PAL device key that reports the physical state
};

}  // namespace signal_api
