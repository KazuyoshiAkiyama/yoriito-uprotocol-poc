// Signal GUI: application-side HMI for the vehicle-signal PoC.
// A representative consumer application: it uses ONLY the Signal API
// (signal_api::SignalClient) — no transport/codec internals beyond creating
// the node transport, exactly like hpc-app — and it has no connection to
// the vehicle plant.
//
//   signal-gui [--config configs/signal-gui.conf] [--view top|side|rear|front]
//       --view picks the initial vehicle view (switchable in the UI).
//   signal-gui [--config <path>] --dump-state SECONDS
//       Headless: no Slint UI. Subscribe to all catalog signals, print each
//       update to stdout, exit after SECONDS.
//
// Threading: SignalClient callbacks arrive on transport threads; every UI
// update is marshalled through slint::invoke_from_event_loop. SetTarget is
// a blocking RPC, so it always runs on a detached worker thread and posts
// its result back to the event loop.
#include <atomic>
#include <csignal>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app.h"  // generated from ui/app.slint
#include "signal_api/client.hpp"
#include "transport_uprotocol/node_transport.hpp"

using namespace signal_api;

namespace {

std::string ShortName(const std::string& path) {
  // Last two dot-separated segments, e.g. "SteeringWheel.Angle".
  size_t last = path.rfind('.');
  if (last == std::string::npos) return path;
  if (last == 0) return path;
  size_t prev = path.rfind('.', last - 1);
  if (prev == std::string::npos) return path;
  return path.substr(prev + 1);
}

std::string FormatValue(const SignalDef* def, bool has, const SignalValue& v) {
  if (!has) return "-";
  std::string s = v.ToString();
  if (def && def->unit && def->unit[0]) {
    s += " ";
    s += def->unit;
  }
  return s;
}

// Shared state handed to subscription callbacks and SetTarget workers.
struct Shared {
  explicit Shared(slint::ComponentHandle<AppWindow> h) : ui(std::move(h)) {}
  slint::ComponentHandle<AppWindow> ui;
  std::shared_ptr<slint::VectorModel<SignalRow>> rows;
  std::shared_ptr<slint::VectorModel<slint::SharedString>> logs;
  std::map<std::string, int> index_of;  // path -> row index
  SignalClient* client = nullptr;

  std::mutex avail_mu;
  std::map<std::string, Availability> prev_availability;
};

void PushLog(const std::shared_ptr<Shared>& sh, const std::string& msg) {
  auto logs = sh->logs;
  slint::invoke_from_event_loop([logs, msg]() {
    logs->push_back(slint::SharedString(msg));
    while (logs->row_count() > 50) logs->erase(0);
  });
}

// Run SetTarget off the UI thread; post the result back to the event loop.
void DoSet(const std::shared_ptr<Shared>& sh, const std::string& path, const SignalValue& value) {
  std::string display = ShortName(path) + " = " + value.ToString();
  PushLog(sh, "SetTarget " + display + " ...");
  SignalClient* client = sh->client;
  auto ui = sh->ui;
  std::thread([client, ui, sh, path, value, display]() {
    SetTargetResult r = client->SetTarget(path, value);
    std::string text = display + " -> " + ResultCodeName(r.code) + " - " + r.reason;
    slint::invoke_from_event_loop([ui, sh, r, text]() {
      ui->set_last_result(slint::SharedString(text));
      ui->set_last_accepted(r.accepted);
    });
    PushLog(sh, text);
  }).detach();
}

std::string NextInEnum(const std::string& current, const std::vector<std::string>& values) {
  for (size_t k = 0; k < values.size(); ++k)
    if (values[k] == current) return values[(k + 1) % values.size()];
  return values.empty() ? current : values[0];
}

// Apply one SignalUpdate to the table row and the control-panel state.
// Runs on the event-loop thread (invoked from the subscription callback).
void ApplyUpdate(const std::shared_ptr<Shared>& sh, const SignalUpdate& u) {
  auto it = sh->index_of.find(u.path);
  if (it == sh->index_of.end()) return;
  const SignalDef* def = FindSignal(u.path);
  SignalRow row = sh->rows->row_data(it->second).value();
  row.current = slint::SharedString(FormatValue(def, u.has_value, u.value));
  row.target = slint::SharedString(FormatValue(def, u.has_target, u.target));
  row.availability = slint::SharedString(AvailabilityName(u.availability));
  row.quality = slint::SharedString(QualityName(u.quality));
  sh->rows->set_row_data(it->second, row);

  auto& ui = sh->ui;
  // Vehicle visualization follows Current (never Target): it shows what
  // the vehicle is actually doing right now.
  if (u.has_value) {
    const std::string& cp = u.path;
    if (cp == "Vehicle.Speed") {
      ui->set_viz_speed(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.Chassis.SteeringWheel.Angle") {
      ui->set_viz_steering(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.Powertrain.Throttle.Request") {
      ui->set_viz_throttle(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.Chassis.Brake.PedalPosition") {
      ui->set_viz_brake(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.Powertrain.Engine.Speed") {
      ui->set_viz_rpm(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.Powertrain.Engine.IsRunning") {
      ui->set_viz_engine_running(u.value.b);
    } else if (cp == "Vehicle.Powertrain.FuelSystem.Level") {
      ui->set_viz_fuel(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.TraveledDistance") {
      ui->set_viz_odometer(static_cast<float>(u.value.AsNumber()));
    } else if (cp == "Vehicle.Exterior.AirTemperature") {
      ui->set_viz_ext_temp(static_cast<float>(u.value.AsNumber()));
    }
  }
  // Control-panel state follows the accepted Target when present, else Current.
  const SignalValue& shown = u.has_target ? u.target : u.value;
  bool has_shown = u.has_target || u.has_value;
  if (!has_shown) return;
  const std::string& p = u.path;
  if (p == "Vehicle.Chassis.SteeringWheel.Angle") {
    ui->set_steering_value(static_cast<float>(shown.AsNumber()));
  } else if (p == "Vehicle.Powertrain.Throttle.Request") {
    ui->set_throttle_value(static_cast<float>(shown.AsNumber()));
  } else if (p == "Vehicle.Cabin.HVAC.Temperature") {
    ui->set_hvac_temp_value(static_cast<float>(shown.AsNumber()));
  } else if (p == "Vehicle.Cabin.HVAC.FanSpeed") {
    ui->set_hvac_fan_value(static_cast<float>(shown.AsNumber()));
  } else if (p == "Vehicle.Powertrain.Transmission.SelectedGear") {
    ui->set_gear_value(slint::SharedString(u.value.s));
  } else if (p == "Vehicle.Chassis.Brake.ParkingBrake.IsEngaged") {
    ui->set_epb_engaged(u.value.b);
  } else if (p == "Vehicle.Body.Lights.Headlights") {
    ui->set_headlights_value(slint::SharedString(u.value.s));
  } else if (p == "Vehicle.Body.Lights.Indicators.Left") {
    ui->set_indicator_left(u.value.b);
  } else if (p == "Vehicle.Body.Lights.Indicators.Right") {
    ui->set_indicator_right(u.value.b);
  } else if (p == "Vehicle.Body.Windshield.Wipers.Front") {
    ui->set_wipers_value(slint::SharedString(u.value.s));
  } else if (p == "Vehicle.Cabin.Door.Row1.Left.IsOpen") {
    ui->set_door_open(u.value.b);
  } else if (p == "Vehicle.Body.Trunk.IsOpen") {
    ui->set_trunk_open(u.value.b);
  } else if (p == "Vehicle.Body.Lights.Taillights") {
    ui->set_taillights_on(u.value.b);
  }
}

void OnUpdate(const std::shared_ptr<Shared>& sh, const SignalUpdate& u) {
  // Notable-event logging: availability transitions (e.g. an owner stopped).
  {
    std::lock_guard<std::mutex> lk(sh->avail_mu);
    auto it = sh->prev_availability.find(u.path);
    Availability prev = it == sh->prev_availability.end() ? Availability::Unknown : it->second;
    if (it == sh->prev_availability.end() || prev != u.availability) {
      sh->prev_availability[u.path] = u.availability;
      if (u.availability == Availability::Unavailable)
        PushLog(sh, "NOTE " + u.path + " became Unavailable");
      else if (prev == Availability::Unavailable && u.availability == Availability::Available)
        PushLog(sh, "NOTE " + u.path + " is Available again");
    }
  }
  auto copy = u;
  slint::invoke_from_event_loop([sh, copy]() { ApplyUpdate(sh, copy); });
}

int RunDumpState(SignalClient& client, int seconds, const std::atomic<bool>& quit) {
  std::mutex print_mu;
  std::vector<uint64_t> handles;
  for (int k = 0; k < kCatalogSize; ++k) {
    const std::string path = kCatalog[k].path;
    uint64_t h = client.SubscribeCurrent(path, [&print_mu](const SignalUpdate& u) {
      std::lock_guard<std::mutex> lk(print_mu);
      std::printf("%s = %s (%s, %s, seq %llu)\n", u.path.c_str(),
                  u.has_value ? u.value.ToString().c_str() : "(none)",
                  AvailabilityName(u.availability), QualityName(u.quality),
                  static_cast<unsigned long long>(u.sequence));
      std::fflush(stdout);
    });
    if (h == 0) std::fprintf(stderr, "warning: SubscribeCurrent %s failed\n", path.c_str());
    else handles.push_back(h);
  }
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
  while (!quit.load() && std::chrono::steady_clock::now() < until)
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  for (uint64_t h : handles) client.Unsubscribe(h);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string config_path = "configs/signal-gui.conf";
  int dump_seconds = -1;
  std::string initial_view = "top";
  for (int k = 1; k < argc; ++k) {
    if (!std::strcmp(argv[k], "--config") && k + 1 < argc) {
      config_path = argv[++k];
    } else if (!std::strcmp(argv[k], "--dump-state") && k + 1 < argc) {
      dump_seconds = std::atoi(argv[++k]);
    } else if (!std::strcmp(argv[k], "--view") && k + 1 < argc) {
      initial_view = argv[++k];
      if (initial_view != "top" && initial_view != "side" && initial_view != "rear" &&
          initial_view != "front") {
        std::fprintf(stderr, "signal-gui: --view must be top, side, rear or front\n");
        return 2;
      }
    } else {
      std::fprintf(stderr,
                   "usage: signal-gui [--config <path>] [--view top|side|rear|front] "
                   "[--dump-state SECONDS]\n");
      return 2;
    }
  }

  // SIGINT / SIGTERM end the program through the normal exit path (the
  // transport says goodbye on its link) instead of killing it mid-flight.
  // They are blocked here, before any thread exists, and collected by one
  // watcher thread.
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGINT);
  sigaddset(&sigs, SIGTERM);
  pthread_sigmask(SIG_BLOCK, &sigs, nullptr);
  static std::atomic<bool> g_quit{false};
  std::thread([sigs]() {
    int sig = 0;
    sigwait(&sigs, &sig);
    g_quit.store(true);
    slint::quit_event_loop();
  }).detach();

  transport_uprotocol::NodeConfig cfg;
  std::string err;
  if (!transport_uprotocol::LoadNodeConfig(config_path, cfg, err)) {
    std::fprintf(stderr, "signal-gui: config error: %s\n", err.c_str());
    return 2;
  }
  transport_uprotocol::NodeTransport transport(cfg);
  if (!transport.Open()) {
    std::fprintf(stderr,
                 "signal-gui: failed to open transport / establish the link "
                 "(config %s; is the router for this node running?)\n",
                 config_path.c_str());
    return 1;
  }
  SignalClient client(&transport);
  if (!client.WaitReady(15000)) {
    std::fprintf(stderr,
                 "signal-gui: transport link did not come up within 15s "
                 "(no connection to router at the configured endpoint; "
                 "is the rest of the stack running?)\n");
    return 1;
  }

  if (dump_seconds >= 0) return RunDumpState(client, dump_seconds, g_quit);

  // ---- GUI mode ----
  auto sh = std::make_shared<Shared>(AppWindow::create());
  sh->client = &client;
  sh->rows = std::make_shared<slint::VectorModel<SignalRow>>();
  sh->logs = std::make_shared<slint::VectorModel<slint::SharedString>>();
  for (int k = 0; k < kCatalogSize; ++k) {
    SignalRow row;
    row.name = slint::SharedString(ShortName(kCatalog[k].path));
    row.path = slint::SharedString(kCatalog[k].path);
    row.current = slint::SharedString("-");
    row.target = slint::SharedString("-");
    row.availability = slint::SharedString("Unknown");
    row.quality = slint::SharedString("Invalid");
    row.owner = slint::SharedString(kCatalog[k].owner_zone);
    sh->index_of[kCatalog[k].path] = k;
    sh->rows->push_back(row);
  }
  sh->ui->set_signals(sh->rows);
  sh->ui->set_log_lines(sh->logs);
  sh->ui->set_view(slint::SharedString(initial_view));
  sh->ui->set_connected(true);
  sh->ui->set_connection_status(
      slint::SharedString("Connected as " + cfg.node_name + " (" + config_path + ")"));

  sh->ui->on_set_double([sh](slint::SharedString path, float v) {
    std::string p(path.data(), path.size());
    const SignalDef* def = FindSignal(p);
    if (!def) return;
    SignalValue val = def->type == ValueType::Int
                          ? SignalValue::Int(static_cast<int64_t>(std::llround(v)))
                          : SignalValue::Double(static_cast<double>(v));
    DoSet(sh, p, val);
  });
  sh->ui->on_set_text([sh](slint::SharedString path, slint::SharedString v) {
    DoSet(sh, std::string(path.data(), path.size()),
          SignalValue::Text(std::string(v.data(), v.size())));
  });
  sh->ui->on_set_bool([sh](slint::SharedString path, bool v) {
    DoSet(sh, std::string(path.data(), path.size()), SignalValue::Bool(v));
  });
  sh->ui->on_cycle_headlights([sh]() {
    std::string cur(sh->ui->get_headlights_value().data(), sh->ui->get_headlights_value().size());
    DoSet(sh, "Vehicle.Body.Lights.Headlights",
          SignalValue::Text(NextInEnum(cur, {"Off", "LowBeam", "HighBeam"})));
  });
  sh->ui->on_cycle_wipers([sh]() {
    std::string cur(sh->ui->get_wipers_value().data(), sh->ui->get_wipers_value().size());
    DoSet(sh, "Vehicle.Body.Windshield.Wipers.Front",
          SignalValue::Text(NextInEnum(cur, {"Off", "Intermittent", "Low", "High"})));
  });

  PushLog(sh, "Connected; subscribing to all " + std::to_string(kCatalogSize) + " signals");
  std::vector<uint64_t> handles;
  for (int k = 0; k < kCatalogSize; ++k) {
    const std::string path = kCatalog[k].path;
    uint64_t h = client.SubscribeCurrent(path, [sh](const SignalUpdate& u) { OnUpdate(sh, u); });
    if (h == 0) PushLog(sh, "WARN SubscribeCurrent failed: " + path);
    else handles.push_back(h);
  }

  sh->ui->run();
  for (uint64_t h : handles) client.Unsubscribe(h);
  return 0;
}
