#include "signal_api/types.hpp"

#include <cstdio>

namespace signal_api {

std::string SignalValue::ToString() const {
  char buf[64];
  switch (type) {
    case ValueType::Bool: return b ? "true" : "false";
    case ValueType::Int: std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(i)); return buf;
    case ValueType::Double: std::snprintf(buf, sizeof(buf), "%.3f", d); return buf;
    case ValueType::Text: return s;
  }
  return "";
}

const char* ResultCodeName(ResultCode c) {
  switch (c) {
    case ResultCode::Accepted: return "ACCEPTED";
    case ResultCode::OutOfRange: return "OUT_OF_RANGE";
    case ResultCode::InvalidType: return "INVALID_TYPE";
    case ResultCode::NotSettable: return "NOT_SETTABLE";
    case ResultCode::NotFound: return "NOT_FOUND";
    case ResultCode::Unavailable: return "UNAVAILABLE";
    case ResultCode::GearPark: return "GEAR_PARK";
    case ResultCode::EpbEngaged: return "EPB_ENGAGED";
    case ResultCode::UnsafeState: return "UNSAFE_STATE";
    case ResultCode::Timeout: return "TIMEOUT";
    case ResultCode::InternalError: return "INTERNAL_ERROR";
  }
  return "INTERNAL_ERROR";
}

const char* AvailabilityName(Availability a) {
  switch (a) {
    case Availability::Available: return "Available";
    case Availability::Unavailable: return "Unavailable";
    case Availability::Unknown: return "Unknown";
  }
  return "Unknown";
}

const char* QualityName(Quality q) {
  switch (q) {
    case Quality::Good: return "Good";
    case Quality::Stale: return "Stale";
    case Quality::Invalid: return "Invalid";
  }
  return "Invalid";
}

}  // namespace signal_api
