// HPC application: demo / regression scenario runner.
// Uses ONLY the Signal API (signal_api::SignalClient) - no transport, URI
// or codec types appear here, exactly like a real application on the HPC.
//
//   hpc-app --config configs/hpc-app.conf            run the scenario
//   hpc-app --config configs/hpc-app.conf --probe <VSS path>
//                                                    single GetCurrent (prints availability)
//   hpc-app --config configs/hpc-app.conf --set <VSS path>=<value> [--set ...]
//                                                    SetTarget(s), e.g. to pose the vehicle
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "signal_api/client.hpp"
#include "transport_uprotocol/node_transport.hpp"

using namespace signal_api;

static int g_failures = 0;

static void Check(bool ok, const char* what) {
  std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) ++g_failures;
}

static void PrintResult(const char* op, const std::string& path, const SetTargetResult& r) {
  std::printf("%s %s -> %s (%s)\n", op, path.c_str(), ResultCodeName(r.code), r.reason.c_str());
}

static void Sleep(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static bool WaitSpeedAbove(SignalClient& client, double kmh, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    SignalUpdate u;
    if (client.GetCurrent("Vehicle.Speed", u, 1000) && u.has_value && u.value.d > kmh) return true;
    Sleep(200);
  }
  return false;
}

// The scenario's starting point: stopped, throttle 0, EPB engaged, gear P,
// steering centred. This is the plant's power-on state, but the scenario must
// not take it for granted: an earlier run (or any other client) may have left
// the vehicle in D with the EPB released. Every step goes through the Signal
// API and is confirmed on Current, i.e. on what the plant reports back.
static bool WaitCurrent(SignalClient& client, const char* path, int timeout_ms,
                        bool (*reached)(const SignalUpdate&)) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    SignalUpdate u;
    if (client.GetCurrent(path, u, 1000) && u.has_value && reached(u)) return true;
    Sleep(100);
  }
  return false;
}

static bool ParkVehicle(SignalClient& client) {
  bool ok = client.SetTarget("Vehicle.Powertrain.Throttle.Request", SignalValue::Double(0.0)).accepted;
  ok = client.SetTarget("Vehicle.Chassis.Brake.ParkingBrake.IsEngaged", SignalValue::Bool(true)).accepted && ok;
  // The EPB brings the vehicle to rest; P is only accepted once it stands.
  ok = WaitCurrent(client, "Vehicle.Speed", 10000,
                   [](const SignalUpdate& u) { return u.value.d == 0.0; }) && ok;
  ok = client.SetTarget("Vehicle.Powertrain.Transmission.SelectedGear", SignalValue::Text("P")).accepted && ok;
  ok = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Double(0.0)).accepted && ok;
  ok = WaitCurrent(client, "Vehicle.Powertrain.Transmission.SelectedGear", 3000,
                   [](const SignalUpdate& u) { return u.value.s == "P"; }) && ok;
  ok = WaitCurrent(client, "Vehicle.Chassis.Brake.ParkingBrake.IsEngaged", 3000,
                   [](const SignalUpdate& u) { return u.value.b; }) && ok;
  ok = WaitCurrent(client, "Vehicle.Chassis.SteeringWheel.Angle", 3000,
                   [](const SignalUpdate& u) { return u.value.d == 0.0; }) && ok;
  return ok;
}

int main(int argc, char** argv) {
  std::string config_path = "configs/hpc-app.conf";
  std::string probe_path;
  std::vector<std::string> sets;  // "<VSS path>=<value>", applied in order
  for (int k = 1; k + 1 < argc; k += 2) {
    if (!std::strcmp(argv[k], "--config")) config_path = argv[k + 1];
    else if (!std::strcmp(argv[k], "--probe")) probe_path = argv[k + 1];
    else if (!std::strcmp(argv[k], "--set")) sets.push_back(argv[k + 1]);
  }
  transport_uprotocol::NodeConfig cfg;
  std::string err;
  if (!transport_uprotocol::LoadNodeConfig(config_path, cfg, err)) {
    std::fprintf(stderr, "config error: %s\n", err.c_str());
    return 2;
  }
  transport_uprotocol::NodeTransport transport(cfg);
  if (!transport.Open()) {
    std::fprintf(stderr, "failed to open transport\n");
    return 1;
  }
  SignalClient client(&transport);
  if (!client.WaitReady(15000)) {
    std::fprintf(stderr, "transport link did not come up\n");
    return 1;
  }
  Sleep(500);  // let providers publish initial state

  if (!sets.empty()) {
    // One SetTarget per --set; the value is typed from the catalog definition.
    int rejected = 0;
    for (const std::string& kv : sets) {
      const size_t eq = kv.find('=');
      const std::string path = kv.substr(0, eq);
      const std::string text = eq == std::string::npos ? "" : kv.substr(eq + 1);
      const SignalDef* def = FindSignal(path);
      if (!def) {
        std::printf("SetTarget %s -> unknown signal\n", path.c_str());
        ++rejected;
        continue;
      }
      SignalValue v;
      switch (def->type) {
        case ValueType::Bool: v = SignalValue::Bool(text == "true" || text == "1"); break;
        case ValueType::Int: v = SignalValue::Int(std::atoll(text.c_str())); break;
        case ValueType::Double: v = SignalValue::Double(std::atof(text.c_str())); break;
        case ValueType::Text: v = SignalValue::Text(text); break;
      }
      SetTargetResult r = client.SetTarget(path, v);
      PrintResult("SetTarget", kv, r);
      if (!r.accepted) ++rejected;
    }
    return rejected == 0 ? 0 : 1;
  }

  if (!probe_path.empty()) {
    SignalUpdate u;
    bool ok = client.GetCurrent(probe_path, u, 5000);
    if (!ok) {
      std::printf("GetCurrent %s -> no response\n", probe_path.c_str());
      return 1;
    }
    std::printf("GetCurrent %s -> value=%s availability=%s quality=%s seq=%llu\n", probe_path.c_str(),
                u.has_value ? u.value.ToString().c_str() : "(none)",
                AvailabilityName(u.availability), QualityName(u.quality),
                static_cast<unsigned long long>(u.sequence));
    return 0;
  }

  std::printf("== hpc-app scenario ==\n");
  // Subscribe to a few signals and show live notifications.
  auto sub_cb = [](const SignalUpdate& u) {
    std::printf("  [notify] %s = %s (%s, seq %llu)\n", u.path.c_str(),
                u.has_value ? u.value.ToString().c_str() : "(none)",
                AvailabilityName(u.availability), static_cast<unsigned long long>(u.sequence));
  };
  uint64_t sub_speed = client.SubscribeCurrent("Vehicle.Speed", sub_cb);
  uint64_t sub_gear = client.SubscribeCurrent("Vehicle.Powertrain.Transmission.SelectedGear", sub_cb);
  Check(sub_speed != 0 && sub_gear != 0, "SubscribeCurrent speed + gear");

  // 0) Establish the starting point instead of assuming a freshly started plant.
  Check(ParkVehicle(client), "vehicle parked: stopped, gear P, EPB engaged, steering centred");

  SignalUpdate u;
  bool ok = client.GetCurrent("Vehicle.Speed", u);
  std::printf("GetCurrent Vehicle.Speed -> %s (%s)\n", u.has_value ? u.value.ToString().c_str() : "(none)",
              AvailabilityName(u.availability));
  Check(ok && u.has_value, "GetCurrent Vehicle.Speed returns a value");

  // 1) Out-of-range steering request must be rejected by the owner.
  SetTargetResult r = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Double(90.0));
  PrintResult("SetTarget", "Vehicle.Chassis.SteeringWheel.Angle=90", r);
  Check(!r.accepted && r.code == ResultCode::OutOfRange, "steering 90deg rejected OUT_OF_RANGE");

  // 2) Valid steering request is accepted; Current follows (accept != arrival).
  r = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Double(20.0));
  PrintResult("SetTarget", "Vehicle.Chassis.SteeringWheel.Angle=20", r);
  Check(r.accepted, "steering 20deg accepted");
  Sleep(1200);
  ok = client.GetCurrent("Vehicle.Chassis.SteeringWheel.Angle", u);
  std::printf("GetCurrent SteeringWheel.Angle -> %s\n", u.has_value ? u.value.ToString().c_str() : "(none)");
  Check(ok && u.has_value && u.value.d > 15.0 && u.value.d <= 20.5, "steering Current followed Target");

  // 3) Throttle in P: accepted, but the plant produces no motion.
  r = client.SetTarget("Vehicle.Powertrain.Throttle.Request", SignalValue::Double(50.0));
  PrintResult("SetTarget", "Vehicle.Powertrain.Throttle.Request=50 (gear P)", r);
  Check(r.accepted, "throttle in P accepted");
  Sleep(800);
  ok = client.GetCurrent("Vehicle.Speed", u);
  Check(ok && u.has_value && u.value.d < 0.5, "no motion while gear is P");

  // 4) Select D, then throttle with EPB still engaged -> EPB_ENGAGED.
  r = client.SetTarget("Vehicle.Powertrain.Transmission.SelectedGear", SignalValue::Text("D"));
  PrintResult("SetTarget", "SelectedGear=D", r);
  Check(r.accepted, "gear D accepted");
  Sleep(800);
  r = client.SetTarget("Vehicle.Powertrain.Throttle.Request", SignalValue::Double(60.0));
  PrintResult("SetTarget", "Throttle=60 (EPB on)", r);
  Check(!r.accepted && r.code == ResultCode::EpbEngaged, "throttle with EPB on rejected EPB_ENGAGED");

  // 5) Release EPB, throttle again -> vehicle moves.
  r = client.SetTarget("Vehicle.Chassis.Brake.ParkingBrake.IsEngaged", SignalValue::Bool(false));
  PrintResult("SetTarget", "ParkingBrake=false", r);
  Check(r.accepted, "EPB release accepted");
  Sleep(400);
  r = client.SetTarget("Vehicle.Powertrain.Throttle.Request", SignalValue::Double(60.0));
  PrintResult("SetTarget", "Throttle=60", r);
  Check(r.accepted, "throttle accepted after EPB release");
  Check(WaitSpeedAbove(client, 5.0, 6000), "vehicle speed rises above 5 km/h");

  // 6) Gear change while moving -> UNSAFE_STATE.
  r = client.SetTarget("Vehicle.Powertrain.Transmission.SelectedGear", SignalValue::Text("R"));
  PrintResult("SetTarget", "SelectedGear=R (moving)", r);
  Check(!r.accepted && r.code == ResultCode::UnsafeState, "gear change while moving rejected UNSAFE_STATE");

  // 7) GetTarget reflects the last accepted target.
  ok = client.GetTarget("Vehicle.Powertrain.Transmission.SelectedGear", u);
  std::printf("GetTarget SelectedGear -> %s\n", u.has_target ? u.target.ToString().c_str() : "(none)");
  Check(ok && u.has_target && u.target.s == "D", "GetTarget returns D");

  // 8) Sensors have no Target; wrong types are rejected.
  r = client.SetTarget("Vehicle.Speed", SignalValue::Double(30.0));
  PrintResult("SetTarget", "Vehicle.Speed=30 (sensor)", r);
  Check(!r.accepted && r.code == ResultCode::NotSettable, "sensor SetTarget rejected NOT_SETTABLE");
  r = client.SetTarget("Vehicle.Body.Lights.Headlights", SignalValue::Bool(true));
  PrintResult("SetTarget", "Headlights=true (wrong type)", r);
  Check(!r.accepted && r.code == ResultCode::InvalidType, "wrong type rejected INVALID_TYPE");
  r = client.SetTarget("Vehicle.Body.Lights.Headlights", SignalValue::Text("LowBeam"));
  PrintResult("SetTarget", "Headlights=LowBeam", r);
  Check(r.accepted, "headlights LowBeam accepted");

  // 9) Leave the vehicle the way the scenario found it.
  Check(ParkVehicle(client), "vehicle parked again at the end");
  client.Unsubscribe(sub_speed);
  client.Unsubscribe(sub_gear);

  std::printf("== scenario done: %s ==\n", g_failures == 0 ? "ALL PASS" : "FAILURES PRESENT");
  return g_failures == 0 ? 0 : 1;
}
