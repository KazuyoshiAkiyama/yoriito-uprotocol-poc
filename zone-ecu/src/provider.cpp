#include "zone_ecu/provider.hpp"

#include <chrono>
#include <cstring>

namespace zone_ecu {
namespace tp = transport_port;
using namespace signal_api;

ZoneProvider::ZoneProvider(std::string zone, tp::ITransport* transport, pal::IPal* pal)
    : zone_(zone), transport_(transport), pal_(pal) {
  for (int k = 0; k < kCatalogSize; ++k) {
    const SignalDef& def = kCatalog[k];
    if (zone_ == def.owner_zone) {
      Entry e;
      e.def = &def;
      e.current.path = def.path;
      e.current.availability = Availability::Unknown;
      e.current.quality = Quality::Invalid;
      entries_[def.path] = e;
    }
  }
}

ZoneProvider::~ZoneProvider() { Stop(); }

void ZoneProvider::Start() {
  transport_->SetHandler([this](const tp::WireMessage& m) { OnMessage(m); });
  run_.store(true);
  update_thread_ = std::thread([this] { UpdateLoop(); });
}

void ZoneProvider::Stop() {
  run_.store(false);
  if (update_thread_.joinable()) update_thread_.join();
}

void ZoneProvider::UpdateLoop() {
  while (run_.load()) {
    PollPlantOnce();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void ZoneProvider::PollPlantOnce() {
  std::map<std::string, SignalValue> values;
  pal::VehicleState veh;
  const bool up = pal_->Snapshot(values, veh) && pal_->LinkUp();
  std::vector<Entry> to_publish;
  {
    std::lock_guard<std::mutex> lk(mu_);
    vehicle_ = veh;
    const bool was_up = plant_up_;
    plant_up_ = up;
    for (auto& kv : entries_) {
      Entry& e = kv.second;
      const Availability new_avail = up ? Availability::Available : Availability::Unavailable;
      bool changed = false;
      auto it = values.find(e.def->state_key);
      if (up && it != values.end()) {
        if (!e.current.has_value || !e.current.value.Equals(it->second)) changed = true;
        e.current.has_value = true;
        e.current.value = it->second;
        e.current.quality = Quality::Good;
      }
      if (new_avail != e.current.availability) changed = true;
      if (!up) e.current.quality = Quality::Stale;
      e.current.availability = new_avail;
      if (changed) {
        e.current.sequence += 1;
        e.current.timestamp_ms = tp::NowMs();
        to_publish.push_back(e);
      }
      (void)was_up;
    }
  }
  for (auto& e : to_publish) Publish(e);
}

void ZoneProvider::Publish(const Entry& e) {
  tp::WireMessage m;
  m.type = tp::MsgType::Publish;
  m.method = tp::Method::NotifyCurrent;
  m.source = transport_->NodeName();
  m.signal_path = e.def->path;
  m.has_value = e.current.availability == Availability::Available && e.current.has_value;
  m.value = e.current.value;
  m.has_target = e.has_target;
  m.target = e.target;
  m.availability = e.current.availability;
  m.quality = e.current.quality;
  m.sequence = e.current.sequence;
  m.timestamp_ms = e.current.timestamp_ms;
  transport_->Send(m);
}

void ZoneProvider::Respond(const tp::WireMessage& req, tp::WireMessage& resp) {
  resp.type = tp::MsgType::RpcResponse;
  resp.method = req.method;
  resp.source = transport_->NodeName();
  resp.sink = req.source;
  resp.correlation_id = req.correlation_id;
  resp.signal_path = req.signal_path;
  transport_->Send(resp);
}

void ZoneProvider::OnMessage(const tp::WireMessage& msg) {
  if (msg.type != tp::MsgType::RpcRequest) return;
  if (msg.sink != transport_->NodeName()) return;
  switch (msg.method) {
    case tp::Method::GetCurrent: HandleGet(msg, false); break;
    case tp::Method::GetTarget: HandleGet(msg, true); break;
    case tp::Method::SetTarget: HandleSetTarget(msg); break;
    case tp::Method::SubscribeCurrent: HandleSubscribe(msg, true); break;
    case tp::Method::Unsubscribe: HandleSubscribe(msg, false); break;
    default: break;
  }
}

void ZoneProvider::HandleGet(const tp::WireMessage& req, bool target_only) {
  tp::WireMessage resp;
  std::lock_guard<std::mutex> lk(mu_);
  auto it = entries_.find(req.signal_path);
  if (it == entries_.end()) {
    resp.result_code = ResultCode::NotFound;
    resp.reason = "signal not owned by this ECU";
    Respond(req, resp);
    return;
  }
  const Entry& e = it->second;
  resp.result_code = ResultCode::Accepted;
  resp.accepted = true;
  resp.availability = e.current.availability;
  resp.quality = e.current.quality;
  resp.sequence = e.current.sequence;
  resp.timestamp_ms = e.current.timestamp_ms;
  if (target_only) {
    resp.has_target = e.has_target;
    resp.target = e.target;
    if (!e.has_target) {
      resp.result_code = ResultCode::NotFound;
      resp.accepted = false;
      resp.reason = "no target has been set";
    }
  } else {
    // A stale value must never be presented as the current value.
    resp.has_value = e.current.availability == Availability::Available && e.current.has_value;
    resp.value = e.current.value;
    resp.has_target = e.has_target;
    resp.target = e.target;
  }
  Respond(req, resp);
}

static bool EnumAllowed(const SignalDef& def, const std::string& v) {
  if (def.enum_values == nullptr || def.enum_values[0] == '\0') return true;
  std::string list = def.enum_values;
  size_t pos = 0;
  while (pos <= list.size()) {
    size_t comma = list.find(',', pos);
    std::string item = list.substr(pos, comma == std::string::npos ? comma : comma - pos);
    if (item == v) return true;
    if (comma == std::string::npos) break;
    pos = comma + 1;
  }
  return false;
}

void ZoneProvider::HandleSetTarget(const tp::WireMessage& req) {
  tp::WireMessage resp;
  auto reject = [&](ResultCode code, const std::string& reason) {
    resp.result_code = code;
    resp.reason = reason;
    resp.accepted = false;
    Respond(req, resp);
  };

  const SignalDef* def = FindSignal(req.signal_path);
  std::unique_lock<std::mutex> lk(mu_);
  auto it = entries_.find(req.signal_path);
  if (!def || it == entries_.end()) return reject(ResultCode::NotFound, "unknown signal for this ECU");
  if (!def->settable) return reject(ResultCode::NotSettable, "signal is a sensor and has no Target");
  if (!req.has_value) return reject(ResultCode::InvalidType, "request carries no value");
  if (req.value.type != def->type) return reject(ResultCode::InvalidType, "value type does not match signal definition");
  if (def->type == ValueType::Double || def->type == ValueType::Int) {
    const double v = req.value.AsNumber();
    if (v < def->min_value || v > def->max_value) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "value %.3f outside range [%.3f, %.3f]", v, def->min_value,
                    def->max_value);
      return reject(ResultCode::OutOfRange, buf);
    }
  }
  if (def->type == ValueType::Text && !EnumAllowed(*def, req.value.s)) {
    return reject(ResultCode::OutOfRange, "value '" + req.value.s + "' is not an allowed enum member");
  }
  if (!plant_up_) return reject(ResultCode::Unavailable, "plant link is down");

  // State-dependent validation against the plant-reported vehicle state.
  const std::string& path = req.signal_path;
  if (path == "Vehicle.Powertrain.Transmission.SelectedGear") {
    auto cur = entries_.find(path);
    const std::string engaged = vehicle_.gear;
    if (vehicle_.speed_kmh > 1.0 && req.value.s != engaged) {
      return reject(ResultCode::UnsafeState, "gear change while the vehicle is moving");
    }
  }
  if (path == "Vehicle.Powertrain.Throttle.Request") {
    if (vehicle_.epb_engaged && (vehicle_.gear == "D" || vehicle_.gear == "R") &&
        req.value.AsNumber() > 5.0) {
      return reject(ResultCode::EpbEngaged, "parking brake is engaged");
    }
  }
  if ((path == "Vehicle.Cabin.Door.Row1.Left.IsOpen" || path == "Vehicle.Body.Trunk.IsOpen") &&
      req.value.b && vehicle_.speed_kmh > 5.0) {
    return reject(ResultCode::UnsafeState, "cannot open while the vehicle is moving");
  }

  lk.unlock();
  if (!pal_->Drive(def->drive_key, req.value)) {
    return reject(ResultCode::Unavailable, "plant rejected the drive command (link down)");
  }
  lk.lock();
  Entry& e = entries_[req.signal_path];
  e.has_target = true;
  e.target = req.value;
  resp.accepted = true;
  resp.result_code = ResultCode::Accepted;
  resp.sequence = ++command_seq_;
  resp.reason = "accepted";
  if (path == "Vehicle.Powertrain.Throttle.Request" && vehicle_.gear == "P") {
    resp.reason = "accepted (no drive force while gear is P)";
  }
  Respond(req, resp);
}

void ZoneProvider::HandleSubscribe(const tp::WireMessage& req, bool subscribe) {
  tp::WireMessage resp;
  std::lock_guard<std::mutex> lk(mu_);
  auto it = entries_.find(req.signal_path);
  if (it == entries_.end()) {
    resp.result_code = ResultCode::NotFound;
    resp.reason = "signal not owned by this ECU";
    Respond(req, resp);
    return;
  }
  if (subscribe) subscribers_[req.signal_path].insert(req.source);
  else subscribers_[req.signal_path].erase(req.source);
  const Entry& e = it->second;
  resp.result_code = ResultCode::Accepted;
  resp.accepted = true;
  resp.availability = e.current.availability;
  resp.quality = e.current.quality;
  resp.sequence = e.current.sequence;
  resp.timestamp_ms = e.current.timestamp_ms;
  resp.has_value = e.current.availability == Availability::Available && e.current.has_value;
  resp.value = e.current.value;
  resp.has_target = e.has_target;
  resp.target = e.target;
  Respond(req, resp);
}

}  // namespace zone_ecu
