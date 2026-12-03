// Vehicle signal catalog for the PoC: 21 signals.
// Owner assignment rule: VSS branch x physical placement of the device.
//   central (HPC) 3 / front 6 / chassis 5 / powertrain 4 / rear 3
// Front/rear lamps are split by physical position; the fuel level sensor is
// owned by Rear because the tank sits at the rear of the vehicle.
#pragma once

#include "signal_api/types.hpp"

namespace signal_api {

inline const SignalDef kCatalog[] = {
    // ---- Central HPC zone (cabin functions + vehicle-level bookkeeping) ----
    {"Vehicle.Cabin.HVAC.Temperature", "central", "central-ecu", ValueType::Double, true,
     16.0, 32.0, "", "degC", "hvac.setpoint", "cabin.temperature"},
    {"Vehicle.Cabin.HVAC.FanSpeed", "central", "central-ecu", ValueType::Int, true,
     0.0, 8.0, "", "level", "hvac.fan", "hvac.fan"},
    {"Vehicle.TraveledDistance", "central", "central-ecu", ValueType::Double, false,
     0.0, 0.0, "", "km", "", "vehicle.odometer"},
    // ---- Front zone ----
    {"Vehicle.Body.Lights.Headlights", "front", "front-ecu", ValueType::Text, true,
     0.0, 0.0, "Off,LowBeam,HighBeam", "", "lamp.headlight", "lamp.headlight"},
    {"Vehicle.Body.Lights.Indicators.Left", "front", "front-ecu", ValueType::Bool, true,
     0.0, 0.0, "", "", "lamp.indicator.left", "lamp.indicator.left"},
    {"Vehicle.Body.Lights.Indicators.Right", "front", "front-ecu", ValueType::Bool, true,
     0.0, 0.0, "", "", "lamp.indicator.right", "lamp.indicator.right"},
    {"Vehicle.Body.Windshield.Wipers.Front", "front", "front-ecu", ValueType::Text, true,
     0.0, 0.0, "Off,Intermittent,Low,High", "", "wiper.front", "wiper.front"},
    {"Vehicle.Cabin.Door.Row1.Left.IsOpen", "front", "front-ecu", ValueType::Bool, true,
     0.0, 0.0, "", "", "door.front_left.open", "door.front_left.open"},
    {"Vehicle.Exterior.AirTemperature", "front", "front-ecu", ValueType::Double, false,
     0.0, 0.0, "", "degC", "", "exterior.temperature"},
    // ---- Chassis zone (ECU placed in the engine room, behind the Front router) ----
    {"Vehicle.Chassis.SteeringWheel.Angle", "chassis", "chassis-ecu", ValueType::Double, true,
     -45.0, 45.0, "", "deg", "steering.angle", "steering.angle"},
    {"Vehicle.Chassis.Brake.ParkingBrake.IsEngaged", "chassis", "chassis-ecu", ValueType::Bool, true,
     0.0, 0.0, "", "", "epb.engaged", "epb.engaged"},
    {"Vehicle.Chassis.Brake.PedalPosition", "chassis", "chassis-ecu", ValueType::Double, false,
     0.0, 0.0, "", "percent", "", "brake.pedal"},
    {"Vehicle.Speed", "chassis", "chassis-ecu", ValueType::Double, false,
     0.0, 0.0, "", "km/h", "", "vehicle.speed"},
    {"Vehicle.Chassis.Wheel.FrontLeft.Speed", "chassis", "chassis-ecu", ValueType::Double, false,
     0.0, 0.0, "", "km/h", "", "wheel.front_left.speed"},
    // ---- Powertrain zone ----
    {"Vehicle.Powertrain.Transmission.SelectedGear", "powertrain", "powertrain-ecu", ValueType::Text, true,
     0.0, 0.0, "P,R,N,D", "", "gear.request", "gear.engaged"},
    {"Vehicle.Powertrain.Throttle.Request", "powertrain", "powertrain-ecu", ValueType::Double, true,
     0.0, 100.0, "", "percent", "throttle.request", "throttle.request"},
    {"Vehicle.Powertrain.Engine.Speed", "powertrain", "powertrain-ecu", ValueType::Double, false,
     0.0, 0.0, "", "rpm", "", "engine.rpm"},
    {"Vehicle.Powertrain.Engine.IsRunning", "powertrain", "powertrain-ecu", ValueType::Bool, false,
     0.0, 0.0, "", "", "", "engine.running"},
    // ---- Rear zone ----
    {"Vehicle.Powertrain.FuelSystem.Level", "rear", "rear-ecu", ValueType::Double, false,
     0.0, 0.0, "", "percent", "", "fuel.level"},
    {"Vehicle.Body.Lights.Taillights", "rear", "rear-ecu", ValueType::Bool, true,
     0.0, 0.0, "", "", "lamp.taillight", "lamp.taillight"},
    {"Vehicle.Body.Trunk.IsOpen", "rear", "rear-ecu", ValueType::Bool, true,
     0.0, 0.0, "", "", "trunk.open", "trunk.open"},
};

inline constexpr int kCatalogSize = sizeof(kCatalog) / sizeof(kCatalog[0]);

inline const SignalDef* FindSignal(const std::string& path) {
  for (int k = 0; k < kCatalogSize; ++k)
    if (path == kCatalog[k].path) return &kCatalog[k];
  return nullptr;
}

}  // namespace signal_api
