// PAL (Platform Abstraction Layer): the ECU-side boundary to the physical
// plant. The plant (vehicle-plant process) owns all physics; the PAL client
// only forwards actuator drive values to it and reports back the physical
// state it measures. POSIX/socket details stay inside this component.
#pragma once

#include <atomic>
#include <mutex>
#include <map>
#include <thread>
#include <string>

#include "signal_api/types.hpp"

namespace pal {

struct VehicleState {
  std::string gear = "P";
  bool epb_engaged = true;
  double speed_kmh = 0.0;
};

class IPal {
 public:
  virtual ~IPal() = default;
  // Send an actuator drive value to the plant. False if the link is down.
  virtual bool Drive(const std::string& device_key, const signal_api::SignalValue& v) = 0;
  // Latest physical state reported by the plant (device key -> value).
  virtual bool Snapshot(std::map<std::string, signal_api::SignalValue>& values,
                        VehicleState& vehicle) = 0;
  virtual bool LinkUp() const = 0;
};

// PAL client speaking the plant device-channel protocol over TCP.
class PlantPalClient : public IPal {
 public:
  PlantPalClient(std::string zone, std::string host, int port);
  ~PlantPalClient() override;
  bool Start();
  void Stop();
  bool Drive(const std::string& device_key, const signal_api::SignalValue& v) override;
  bool Snapshot(std::map<std::string, signal_api::SignalValue>& values,
                VehicleState& vehicle) override;
  bool LinkUp() const override { return link_up_; }

 private:
  void IoLoop();
  bool SendFrame(const std::string& bytes);

  std::string zone_, host_;
  int port_;
  int fd_ = -1;
  std::atomic<bool> run_{false};
  std::atomic<bool> link_up_{false};
  std::thread io_thread_;
  std::mutex send_mu_;
  std::mutex state_mu_;
  std::map<std::string, signal_api::SignalValue> values_;
  VehicleState vehicle_;
  int64_t last_state_ms_ = 0;
};

// In-memory fake plant for unit tests: Drive() records values as if the
// plant applied them instantly; tests can also inject sensor values and
// vehicle state.
class FakePal : public IPal {
 public:
  bool Drive(const std::string& device_key, const signal_api::SignalValue& v) override {
    if (!up_) return false;
    values_[device_key] = v;
    return true;
  }
  bool Snapshot(std::map<std::string, signal_api::SignalValue>& values,
                VehicleState& vehicle) override {
    values = values_;
    vehicle = vehicle_;
    return up_;
  }
  bool LinkUp() const override { return up_; }

  void SetUp(bool up) { up_ = up; }
  void SetSensor(const std::string& key, const signal_api::SignalValue& v) { values_[key] = v; }
  void SetVehicle(const VehicleState& v) { vehicle_ = v; }

 private:
  bool up_ = true;
  std::map<std::string, signal_api::SignalValue> values_;
  VehicleState vehicle_;
};

}  // namespace pal
