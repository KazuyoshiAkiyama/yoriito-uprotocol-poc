// Provider accept/reject tests over the loopback transport, with FakePal
// standing in for the plant. Exercises the real SignalClient and the real
// ZoneProvider, including state-dependent validation.
#include <chrono>
#include <cstdio>
#include <thread>

#include "pal/pal.hpp"
#include "signal_api/client.hpp"
#include "transport_port/loopback.hpp"
#include "zone_ecu/provider.hpp"

using namespace signal_api;
namespace tp = transport_port;

static int g_fail = 0;
#define CHECK(cond)                                       \
  do {                                                    \
    if (!(cond)) {                                        \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
      ++g_fail;                                           \
    }                                                     \
  } while (0)

static void Sleep(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int main() {
  tp::LoopbackHub hub;

  // Chassis provider with a fake plant.
  pal::FakePal chassis_pal;
  chassis_pal.SetSensor("vehicle.speed", SignalValue::Double(0.0));
  chassis_pal.SetSensor("steering.angle", SignalValue::Double(0.0));
  chassis_pal.SetSensor("epb.engaged", SignalValue::Bool(true));
  chassis_pal.SetVehicle({"P", true, 0.0});
  tp::LoopbackTransport chassis_tp(&hub, "chassis-ecu");
  zone_ecu::ZoneProvider chassis("chassis", &chassis_tp, &chassis_pal);
  chassis.Start();

  // Powertrain provider (for the EPB interlock on Throttle).
  pal::FakePal pt_pal;
  pt_pal.SetSensor("gear.engaged", SignalValue::Text("D"));
  pt_pal.SetSensor("throttle.request", SignalValue::Double(0.0));
  pt_pal.SetVehicle({"D", true, 0.0});  // gear D, EPB engaged
  tp::LoopbackTransport pt_tp(&hub, "powertrain-ecu");
  zone_ecu::ZoneProvider powertrain("powertrain", &pt_tp, &pt_pal);
  powertrain.Start();

  tp::LoopbackTransport app_tp(&hub, "test-app");
  SignalClient client(&app_tp);
  Sleep(300);  // let providers poll the plant once

  SignalUpdate u;
  CHECK(client.GetCurrent("Vehicle.Speed", u) && u.has_value && u.value.d == 0.0);
  CHECK(u.availability == Availability::Available);

  SetTargetResult r = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Double(90.0));
  CHECK(!r.accepted && r.code == ResultCode::OutOfRange);
  r = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Double(20.0));
  CHECK(r.accepted && r.code == ResultCode::Accepted);
  Sleep(300);
  CHECK(client.GetCurrent("Vehicle.Chassis.SteeringWheel.Angle", u) && u.has_value && u.value.d == 20.0);

  r = client.SetTarget("Vehicle.Speed", SignalValue::Double(10.0));
  CHECK(!r.accepted && r.code == ResultCode::NotSettable);
  r = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Text("x"));
  CHECK(!r.accepted && r.code == ResultCode::InvalidType);
  r = client.SetTarget("Vehicle.No.Such.Signal", SignalValue::Bool(true));
  CHECK(!r.accepted);  // client cannot even resolve an unknown path

  // EPB interlock: gear D + EPB engaged -> throttle rejected.
  r = client.SetTarget("Vehicle.Powertrain.Throttle.Request", SignalValue::Double(60.0));
  CHECK(!r.accepted && r.code == ResultCode::EpbEngaged);
  pt_pal.SetVehicle({"D", false, 0.0});
  Sleep(300);  // provider polls plant state at 100 ms; let it observe the change
  r = client.SetTarget("Vehicle.Powertrain.Throttle.Request", SignalValue::Double(60.0));
  CHECK(r.accepted);

  // Gear change while moving -> UNSAFE_STATE.
  pt_pal.SetVehicle({"D", false, 40.0});
  Sleep(300);
  r = client.SetTarget("Vehicle.Powertrain.Transmission.SelectedGear", SignalValue::Text("R"));
  CHECK(!r.accepted && r.code == ResultCode::UnsafeState);
  pt_pal.SetVehicle({"D", false, 0.0});

  // Subscribe and observe a plant-side change.
  std::atomic<int> notifies{0};
  double last_speed = -1;
  uint64_t h = client.SubscribeCurrent("Vehicle.Speed", [&](const SignalUpdate& up) {
    if (up.has_value) {
      last_speed = up.value.d;
      ++notifies;
    }
  });
  CHECK(h != 0);
  chassis_pal.SetSensor("vehicle.speed", SignalValue::Double(33.0));
  for (int k = 0; k < 20 && last_speed != 33.0; ++k) Sleep(100);
  CHECK(last_speed == 33.0);
  CHECK(notifies >= 1);
  client.Unsubscribe(h);

  // Plant down: SetTarget -> UNAVAILABLE, GetCurrent reports Unavailable
  // and does not present the stale value as current.
  chassis_pal.SetUp(false);
  Sleep(300);
  r = client.SetTarget("Vehicle.Chassis.SteeringWheel.Angle", SignalValue::Double(5.0));
  CHECK(!r.accepted && r.code == ResultCode::Unavailable);
  CHECK(client.GetCurrent("Vehicle.Speed", u));
  CHECK(u.availability == Availability::Unavailable);
  CHECK(!u.has_value);

  chassis.Stop();
  powertrain.Stop();
  std::printf(g_fail == 0 ? "provider-test: ALL PASS\n" : "provider-test: %d FAILURES\n", g_fail);
  return g_fail == 0 ? 0 : 1;
}
