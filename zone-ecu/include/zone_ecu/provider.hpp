// Zone ECU core: Signal Provider + Local Signal Store + Local VSS Registry.
//
//  - The Local VSS Registry is the subset of the vehicle catalog owned by
//    this zone (signal_api::kCatalog filtered by owner).
//  - The Local Signal Store holds Current / Target / Availability / Quality /
//    sequence per owned signal. Current comes ONLY from PAL state reports
//    (i.e. from the plant), never from the ECU's own expectation.
//  - The Provider answers GetCurrent / GetTarget / SetTarget /
//    SubscribeCurrent / Unsubscribe, validates SetTarget (type, range,
//    settability, vehicle-state interlocks) and publishes Current changes.
#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "pal/pal.hpp"
#include "signal_api/catalog.hpp"
#include "transport_port/wire.hpp"

namespace zone_ecu {

class ZoneProvider {
 public:
  ZoneProvider(std::string zone, transport_port::ITransport* transport, pal::IPal* pal);
  ~ZoneProvider();

  void Start();
  void Stop();
  // Synchronously refresh the store from the PAL once (used by tests and by
  // the internal update loop).
  void PollPlantOnce();

 private:
  struct Entry {
    const signal_api::SignalDef* def = nullptr;
    signal_api::SignalUpdate current;
    bool has_target = false;
    signal_api::SignalValue target;
  };

  void OnMessage(const transport_port::WireMessage& msg);
  void Respond(const transport_port::WireMessage& req, transport_port::WireMessage& resp);
  void HandleGet(const transport_port::WireMessage& req, bool target_only);
  void HandleSetTarget(const transport_port::WireMessage& req);
  void HandleSubscribe(const transport_port::WireMessage& req, bool subscribe);
  void Publish(const Entry& e);
  void UpdateLoop();

  std::string zone_;
  transport_port::ITransport* transport_;
  pal::IPal* pal_;
  std::map<std::string, Entry> entries_;  // path -> entry (owned signals only)
  std::map<std::string, std::set<std::string>> subscribers_;  // path -> consumer nodes
  std::mutex mu_;
  pal::VehicleState vehicle_;
  bool plant_up_ = false;
  std::atomic<bool> run_{false};
  std::thread update_thread_;
  uint64_t command_seq_ = 0;
};

}  // namespace zone_ecu
