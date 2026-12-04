// vehicle-plant: the physical plant for the distributed vehicle-signal PoC.
//
// It stands in for the real sensors/actuators wired beyond the zone ECUs.
// Zone ECUs connect over a device channel (TCP, length-prefixed protobuf
// `poc::plant::Frame`, see pal/proto/plant.proto): their PAL sends actuator
// drive values, the plant integrates simple vehicle physics at ~50 Hz and
// streams measured physical state back for ALL five zones on every
// connection at ~20 Hz per zone (the ECU-side PAL filters by zone), so no
// handshake is needed. A raylib window renders a 3D car driven by the same
// physical state; `--dump-state` runs headless instead.
//
// Note: engine.running is modelled as constantly true (the plant has no
// ignition/start-stop concept in this PoC); rpm is derived from speed and
// throttle while the engine "runs".

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "plant.pb.h"
#include "raylib.h"
#include "rlgl.h"

namespace {

// ---------------------------------------------------------------------------
// Physical state (single struct guarded by one mutex; readers take a copy).
// ---------------------------------------------------------------------------

struct State {
  // Drive values (last value received per device key).
  double hvac_setpoint = 22.0;
  int64_t hvac_fan = 0;
  std::string headlight = "Off";  // Off / LowBeam / HighBeam
  bool indicator_left = false;
  bool indicator_right = false;
  std::string wiper = "Off";  // Off / Intermittent / Low / High
  bool door_open_drive = false;
  double steering_target = 0.0;  // deg
  bool epb_drive = true;
  std::string gear_request = "P";  // P / R / N / D
  double throttle_drive = 0.0;     // %
  bool taillight = false;
  bool trunk_open_drive = false;

  // Integrated physical state.
  double elapsed = 0.0;         // s since start
  double steering = 0.0;        // deg, actual
  std::string gear = "P";       // engaged gear
  std::string gear_pending;     // "" when no change is pending
  double gear_pending_time = 0.0;
  double v = 0.0;               // m/s, signed (forward positive)
  double brake_pedal = 0.0;     // %
  double cabin_temperature = 21.0;
  double odometer_km = 0.0;
  double fuel_level = 65.0;     // %
  double door_fraction = 0.0;   // 0 closed .. 1 open (kept for rendering)
  double trunk_fraction = 0.0;
  double wheel_angle = 0.0;     // rad, accumulated wheel spin (rendering)

  double SpeedKmh() const { return v * 3.6; }
  double ExteriorTemperature() const { return 18.0 + 2.0 * std::sin(elapsed / 600.0); }
  double EngineRpm() const {
    double rpm = 800.0 + std::fabs(SpeedKmh()) * 28.0 + throttle_drive * 12.0;
    return rpm < 800.0 ? 800.0 : (rpm > 6000.0 ? 6000.0 : rpm);
  }
};

double Clamp(double x, double lo, double hi) { return x < lo ? lo : (x > hi ? hi : x); }
double Sign(double x) { return x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0); }

// Move `cur` toward `target` by at most `max_step` (>= 0).
double MoveToward(double cur, double target, double max_step) {
  if (cur < target) return std::min(cur + max_step, target);
  if (cur > target) return std::max(cur - max_step, target);
  return cur;
}

class Plant {
 public:
  void ApplyDrive(const poc::plant::Drive& drive) {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& e : drive.entries()) {
      const auto& val = e.value();
      const std::string& key = e.key();
      auto num = [&val]() { return val.type() == 1 ? static_cast<double>(val.i()) : val.d(); };
      if (key == "hvac.setpoint") {
        st_.hvac_setpoint = Clamp(num(), 16.0, 32.0);
      } else if (key == "hvac.fan") {
        st_.hvac_fan = static_cast<int64_t>(Clamp(num(), 0.0, 8.0));
      } else if (key == "lamp.headlight") {
        st_.headlight = val.s();
      } else if (key == "lamp.indicator.left") {
        st_.indicator_left = val.b();
      } else if (key == "lamp.indicator.right") {
        st_.indicator_right = val.b();
      } else if (key == "wiper.front") {
        st_.wiper = val.s();
      } else if (key == "door.front_left.open") {
        st_.door_open_drive = val.b();
      } else if (key == "steering.angle") {
        st_.steering_target = Clamp(num(), -45.0, 45.0);
      } else if (key == "epb.engaged") {
        st_.epb_drive = val.b();
      } else if (key == "gear.request") {
        st_.gear_request = val.s();
      } else if (key == "throttle.request") {
        st_.throttle_drive = Clamp(num(), 0.0, 100.0);
      } else if (key == "lamp.taillight") {
        st_.taillight = val.b();
      } else if (key == "trunk.open") {
        st_.trunk_open_drive = val.b();
      }
      // Unknown keys are ignored: the catalog is fixed, anything else is a
      // wiring bug on the ECU side, not something the plant can act on.
    }
  }

  void Step(double dt) {
    std::lock_guard<std::mutex> lk(mu_);
    State& s = st_;
    s.elapsed += dt;

    // Steering actuator: slew toward the drive value at max 90 deg/s.
    s.steering = MoveToward(s.steering, s.steering_target, 90.0 * dt);

    // Gear engagement: a differing request becomes pending and engages after
    // 0.6 s, only if nearly stopped, or the target is N, or it is the gear
    // already engaged. Otherwise the current gear is kept (the request stays
    // pending while it is held, so it engages once the vehicle stops).
    if (s.gear_request != s.gear) {
      if (s.gear_pending != s.gear_request) {
        s.gear_pending = s.gear_request;
        s.gear_pending_time = 0.0;
      }
      s.gear_pending_time += dt;
      if (s.gear_pending_time >= 0.6 &&
          (std::fabs(s.SpeedKmh()) < 1.0 || s.gear_pending == "N" ||
           s.gear_pending == s.gear)) {
        s.gear = s.gear_pending;
        s.gear_pending.clear();
        s.gear_pending_time = 0.0;
      }
    } else {
      s.gear_pending.clear();
      s.gear_pending_time = 0.0;
    }

    // Longitudinal dynamics.
    const bool epb = s.epb_drive;
    const double throttle = s.throttle_drive;
    const bool epb_forcing = epb && s.v != 0.0;
    const bool braking =
        !epb && throttle == 0.0 && (s.gear == "D" || s.gear == "R") && s.v != 0.0;
    double a = 0.0;
    if (epb) {
      // EPB engaged: strong deceleration to 0 and no drive force.
      a = -Sign(s.v) * 6.0;
    } else {
      if (s.gear == "D") a += throttle / 100.0 * 4.5;
      if (s.gear == "R") a -= throttle / 100.0 * 2.0;
      // Drag: quadratic air drag + rolling resistance.
      a -= 0.02 * s.v * std::fabs(s.v) + 0.3 * Sign(s.v);
      // No throttle in D/R means the brakes slow the car toward 0.
      if (braking) a -= Sign(s.v) * 1.5;
    }
    double v_new = s.v + a * dt;
    // Crossing zero is only allowed under drive force in the new direction;
    // drag/braking/EPB stop the car at 0 instead of oscillating around it.
    if (s.v != 0.0 && Sign(v_new) != Sign(s.v)) {
      const bool driven = throttle > 0.0 &&
                          ((s.gear == "D" && v_new > 0.0) || (s.gear == "R" && v_new < 0.0));
      if (!driven) v_new = 0.0;
    }
    if (s.v == 0.0 && epb) v_new = 0.0;
    v_new = Clamp(v_new, -20.0 / 3.6, 120.0 / 3.6);  // caps: -20 .. 120 km/h
    const double decel = s.v != 0.0 ? (s.v - v_new) / dt : 0.0;  // m/s^2, >= 0 when slowing
    s.v = v_new;

    // Brake pedal reporting.
    if (s.v == 0.0) {
      s.brake_pedal = 0.0;
    } else if (epb_forcing) {
      s.brake_pedal = 60.0;
    } else if (braking) {
      s.brake_pedal = 25.0;
    } else {
      s.brake_pedal = Clamp(decel * 10.0, 0.0, 40.0);
    }

    // Bookkeeping.
    s.odometer_km += std::fabs(s.v) * dt / 1000.0;
    s.wheel_angle += s.v / 0.35 * dt;  // wheel radius 0.35 m
    s.fuel_level = Clamp(s.fuel_level - (0.0002 + throttle / 100.0 * 0.004) * dt, 0.0, 100.0);

    // Cabin temperature: first-order approach to the setpoint; the fan
    // moving air shortens the time constant.
    const double tau = s.hvac_fan > 0 ? 20.0 : 60.0;
    s.cabin_temperature += (s.hvac_setpoint - s.cabin_temperature) * (dt / tau);

    // Door / trunk lids move at 1.0 fraction/s toward the drive bool.
    s.door_fraction = MoveToward(s.door_fraction, s.door_open_drive ? 1.0 : 0.0, dt);
    s.trunk_fraction = MoveToward(s.trunk_fraction, s.trunk_open_drive ? 1.0 : 0.0, dt);
  }

  State Snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return st_;
  }

 private:
  mutable std::mutex mu_;
  State st_;
};

// ---------------------------------------------------------------------------
// Device channel: protobuf framing helpers + per-zone state frames.
// Scalar types mirror signal_api::ValueType: 0=Bool, 1=Int, 2=Double, 3=Text.
// ---------------------------------------------------------------------------

poc::plant::Scalar MkBool(bool v) {
  poc::plant::Scalar s;
  s.set_type(0);
  s.set_b(v);
  return s;
}
poc::plant::Scalar MkInt(int64_t v) {
  poc::plant::Scalar s;
  s.set_type(1);
  s.set_i(v);
  return s;
}
poc::plant::Scalar MkDouble(double v) {
  poc::plant::Scalar s;
  s.set_type(2);
  s.set_d(v);
  return s;
}
poc::plant::Scalar MkText(const std::string& v) {
  poc::plant::Scalar s;
  s.set_type(3);
  s.set_s(v);
  return s;
}

void AddEntry(poc::plant::State* st, const char* key, const poc::plant::Scalar& value) {
  auto* e = st->add_values();
  e->set_key(key);
  *e->mutable_value() = value;
}

const char* kZones[] = {"central", "front", "chassis", "powertrain", "rear"};

poc::plant::Frame BuildStateFrame(const std::string& zone, const State& s) {
  poc::plant::Frame f;
  auto* st = f.mutable_state();
  st->set_zone(zone);
  auto* veh = st->mutable_vehicle();
  veh->set_gear(s.gear);
  veh->set_epb_engaged(s.epb_drive);
  veh->set_speed_kmh(s.SpeedKmh());

  if (zone == "central") {
    AddEntry(st, "cabin.temperature", MkDouble(s.cabin_temperature));
    AddEntry(st, "hvac.fan", MkInt(s.hvac_fan));
    AddEntry(st, "vehicle.odometer", MkDouble(s.odometer_km));
  } else if (zone == "front") {
    AddEntry(st, "lamp.headlight", MkText(s.headlight));
    AddEntry(st, "lamp.indicator.left", MkBool(s.indicator_left));
    AddEntry(st, "lamp.indicator.right", MkBool(s.indicator_right));
    AddEntry(st, "wiper.front", MkText(s.wiper));
    AddEntry(st, "door.front_left.open", MkBool(s.door_fraction > 0.9));
    AddEntry(st, "exterior.temperature", MkDouble(s.ExteriorTemperature()));
  } else if (zone == "chassis") {
    AddEntry(st, "steering.angle", MkDouble(s.steering));
    AddEntry(st, "epb.engaged", MkBool(s.epb_drive));
    AddEntry(st, "brake.pedal", MkDouble(s.brake_pedal));
    AddEntry(st, "vehicle.speed", MkDouble(s.SpeedKmh()));
    AddEntry(st, "wheel.front_left.speed", MkDouble(s.SpeedKmh()));
  } else if (zone == "powertrain") {
    AddEntry(st, "gear.engaged", MkText(s.gear));
    AddEntry(st, "throttle.request", MkDouble(s.throttle_drive));
    AddEntry(st, "engine.rpm", MkDouble(s.EngineRpm()));
    AddEntry(st, "engine.running", MkBool(true));  // constant, see header note
  } else if (zone == "rear") {
    AddEntry(st, "fuel.level", MkDouble(s.fuel_level));
    AddEntry(st, "lamp.taillight", MkBool(s.taillight));
    AddEntry(st, "trunk.open", MkBool(s.trunk_fraction > 0.9));
  }
  return f;
}

bool ReadExact(int fd, uint8_t* buf, size_t len) {
  size_t got = 0;
  while (got < len) {
    ssize_t n = ::recv(fd, buf + got, len - got, 0);
    if (n <= 0) return false;
    got += static_cast<size_t>(n);
  }
  return true;
}

bool SendFrame(int fd, const poc::plant::Frame& frame) {
  std::string bytes;
  if (!frame.SerializeToString(&bytes)) return false;
  uint32_t hdr = htonl(static_cast<uint32_t>(bytes.size()));
  if (::send(fd, &hdr, 4, MSG_NOSIGNAL) != 4) return false;
  size_t sent = 0;
  while (sent < bytes.size()) {
    ssize_t n = ::send(fd, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

// One connected ECU: a reader applying Drive frames, plus a sender cycling
// state frames for all five zones (~20 Hz per zone: 5 zones x 10 ms).
void HandleClient(int fd, Plant& plant) {
  auto alive = std::make_shared<std::atomic<bool>>(true);
  std::thread sender([fd, &plant, alive] {
    while (alive->load()) {
      for (const char* zone : kZones) {
        if (!alive->load()) break;
        if (!SendFrame(fd, BuildStateFrame(zone, plant.Snapshot()))) {
          alive->store(false);
          break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
    }
  });
  while (alive->load()) {
    uint8_t hdr[4];
    if (!ReadExact(fd, hdr, 4)) break;
    uint32_t len = ntohl(*reinterpret_cast<uint32_t*>(hdr));
    if (len > (1u << 20)) break;
    std::string bytes(len, '\0');
    if (len > 0 && !ReadExact(fd, reinterpret_cast<uint8_t*>(&bytes[0]), len)) break;
    poc::plant::Frame f;
    if (f.ParseFromString(bytes) && f.has_drive()) plant.ApplyDrive(f.drive());
  }
  alive->store(false);
  ::shutdown(fd, SHUT_RDWR);
  if (sender.joinable()) sender.join();
  ::close(fd);
}

std::atomic<bool> g_running{true};

void ServerLoop(int port, Plant& plant) {
  int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (listen_fd < 0) {
    std::fprintf(stderr, "vehicle-plant: socket() failed\n");
    return;
  }
  int opt = 1;
  ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  if (::bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    std::fprintf(stderr, "vehicle-plant: bind(port %d) failed\n", port);
    ::close(listen_fd);
    return;
  }
  ::listen(listen_fd, 8);
  while (g_running.load()) {
    int fd = ::accept(listen_fd, nullptr, nullptr);
    if (fd < 0) break;
    std::thread([fd, &plant] { HandleClient(fd, plant); }).detach();
  }
  ::close(listen_fd);
}

void PhysicsLoop(Plant& plant) {
  auto last = std::chrono::steady_clock::now();
  while (g_running.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));  // ~50 Hz
    auto now = std::chrono::steady_clock::now();
    double dt = std::chrono::duration<double>(now - last).count();
    last = now;
    plant.Step(Clamp(dt, 0.0, 0.05));
  }
}

// ---------------------------------------------------------------------------
// 3D rendering (raylib). The car stays near the origin; the road scrolls.
// Car frame: front toward -Z, left side at -X. Units are meters.
// ---------------------------------------------------------------------------

// GLB car models, generated with Forma from assets/body.forma and
// assets/wheel.forma (see docs/design.md). Loaded once after InitWindow;
// when they cannot be found or loaded, rendering falls back to the
// primitive car below so the plant still works anywhere.
//
// GLB frame (measured from the exported files): front toward +X, up +Y,
// right side at +Z, ground plane at y = 0, units meters. A +90 deg yaw
// maps it onto the plant frame (front -Z, left -X). The wheel GLB is
// centred on its rotation centre with its axle along GLB +Z, so the same
// +90 deg yaw (applied after the spin) puts the axle along plant X.
Model g_body_model{};
Model g_wheel_model{};
bool g_models_loaded = false;

// Camera. By default it orbits slowly; --camera-azimuth pins it (degrees,
// 0 = straight behind the car, 90 = right side, 180 = straight ahead,
// 270 = left side), which is what the documentation screenshots use.
bool g_camera_fixed = false;
double g_camera_azimuth_deg = 0.0;
double g_camera_distance = 9.0;
double g_camera_height = 3.5;

// Directional (lambert) lighting for the GLB models. raylib's default
// shader is unlit, which renders the single-colour body as a flat blob and
// hides the wheel arches. If the shader fails to compile, raylib hands back
// its default shader and the car is simply drawn unlit as before.
Shader g_lit_shader{};
bool g_lit_shader_loaded = false;

const char* kLitVertexShader = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matNormal;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
  fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
  fragColor = vertexColor;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

const char* kLitFragmentShader = R"(#version 330
in vec3 fragNormal;
in vec4 fragColor;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() {
  vec3 n = normalize(fragNormal);
  // Key light from above / front-left, plus a weak fill from the other side.
  float key = max(dot(n, normalize(vec3(-0.45, 0.80, -0.40))), 0.0);
  float fill = max(dot(n, normalize(vec3(0.60, 0.25, 0.75))), 0.0);
  float light = 0.42 + 0.62 * key + 0.16 * fill;
  finalColor = vec4(colDiffuse.rgb * fragColor.rgb * light, colDiffuse.a * fragColor.a);
}
)";

std::string FindAsset(const char* name) {
  std::vector<std::string> candidates;
  if (const char* dir = std::getenv("POC_ASSET_DIR")) {
    candidates.push_back(std::string(dir) + "/" + name);
  }
  char exe[4096];
  const ssize_t n = ::readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (n > 0) {
    exe[n] = '\0';
    std::string dir(exe);
    dir = dir.substr(0, dir.find_last_of('/'));
    candidates.push_back(dir + "/../../assets/" + name);  // <root>/build*/vehicle-plant/
    candidates.push_back(dir + "/../assets/" + name);
    candidates.push_back(dir + "/assets/" + name);
  }
  candidates.push_back(std::string("assets/") + name);
  candidates.push_back(std::string("../assets/") + name);
  candidates.push_back(std::string("../../assets/") + name);
  for (const auto& c : candidates) {
    if (::access(c.c_str(), R_OK) == 0) return c;
  }
  return "";
}

void LoadCarModels() {
  const std::string body_path = FindAsset("body.glb");
  const std::string wheel_path = FindAsset("wheel.glb");
  if (body_path.empty() || wheel_path.empty()) {
    std::fprintf(stderr, "vehicle-plant: GLB assets not found, using primitive car\n");
    return;
  }
  g_body_model = LoadModel(body_path.c_str());
  g_wheel_model = LoadModel(wheel_path.c_str());
  if (g_body_model.meshCount == 0 || g_wheel_model.meshCount == 0) {
    std::fprintf(stderr, "vehicle-plant: GLB load failed, using primitive car\n");
    if (g_body_model.meshCount > 0) UnloadModel(g_body_model);
    if (g_wheel_model.meshCount > 0) UnloadModel(g_wheel_model);
    g_body_model = Model{};
    g_wheel_model = Model{};
    return;
  }
  g_models_loaded = true;
  g_lit_shader = LoadShaderFromMemory(kLitVertexShader, kLitFragmentShader);
  g_lit_shader_loaded = g_lit_shader.id != rlGetShaderIdDefault();
  if (g_lit_shader_loaded) {
    for (int i = 0; i < g_body_model.materialCount; ++i) g_body_model.materials[i].shader = g_lit_shader;
    for (int i = 0; i < g_wheel_model.materialCount; ++i) g_wheel_model.materials[i].shader = g_lit_shader;
  } else {
    std::fprintf(stderr, "vehicle-plant: lighting shader unavailable, drawing GLB car unlit\n");
  }
  std::fprintf(stderr, "vehicle-plant: loaded GLB car body=%s wheel=%s\n",
               body_path.c_str(), wheel_path.c_str());
}

void DrawWheelModel(const State& s, float x, float z, bool front) {
  rlPushMatrix();
  rlTranslatef(x, 0.35f, z);
  if (front) rlRotatef(static_cast<float>(s.steering), 0.0f, 1.0f, 0.0f);
  rlRotatef(static_cast<float>(s.wheel_angle * 180.0 / 3.141592653589793), 1.0f, 0.0f,
            0.0f);
  rlRotatef(90.0f, 0.0f, 1.0f, 0.0f);  // GLB axle (Z) -> plant axle (X)
  DrawModel(g_wheel_model, {0, 0, 0}, 1.0f, WHITE);
  rlPopMatrix();
}

void DrawWheel(const State& s, float x, float z, bool front) {
  rlPushMatrix();
  rlTranslatef(x, 0.35f, z);
  if (front) rlRotatef(static_cast<float>(s.steering), 0.0f, 1.0f, 0.0f);
  rlRotatef(static_cast<float>(s.wheel_angle * 180.0 / 3.141592653589793), 1.0f, 0.0f, 0.0f);
  rlRotatef(90.0f, 0.0f, 0.0f, 1.0f);  // cylinder axis Y -> X (axle direction)
  DrawCylinder({0, 0, 0}, 0.35f, 0.35f, 0.25f, 20, DARKGRAY);
  DrawCylinder({0, 0, 0}, 0.18f, 0.18f, 0.27f, 12, GRAY);
  rlPopMatrix();
  // Spoke box, drawn in the same yaw/spin frame, makes rotation visible.
  rlPushMatrix();
  rlTranslatef(x, 0.35f, z);
  if (front) rlRotatef(static_cast<float>(s.steering), 0.0f, 1.0f, 0.0f);
  rlRotatef(static_cast<float>(s.wheel_angle * 180.0 / 3.141592653589793), 1.0f, 0.0f, 0.0f);
  DrawCube({0, 0, 0}, 0.27f, 0.56f, 0.09f, LIGHTGRAY);
  rlPopMatrix();
}

void Render(const State& s) {
  const double t = s.elapsed;
  Camera3D camera{};
  // Slow orbit starting at the front-right 3/4, or a pinned azimuth.
  const double orbit = g_camera_fixed ? g_camera_azimuth_deg * 3.141592653589793 / 180.0
                                      : t * 0.08 + 2.4;
  camera.position = {static_cast<float>(std::sin(orbit) * g_camera_distance),
                     static_cast<float>(g_camera_height),
                     static_cast<float>(std::cos(orbit) * g_camera_distance)};
  camera.target = {0.0f, 0.8f, 0.0f};
  camera.up = {0.0f, 1.0f, 0.0f};
  camera.fovy = 45.0f;
  camera.projection = CAMERA_PERSPECTIVE;

  BeginDrawing();
  ClearBackground({38, 42, 52, 255});
  BeginMode3D(camera);

  // Ground and road (road along Z, car faces -Z).
  DrawPlane({0, -0.01f, 0}, {120, 120}, {52, 58, 50, 255});
  DrawCube({0, 0.0f, 0}, 7.0f, 0.02f, 160.0f, {45, 45, 48, 255});
  // Dashed center line scrolling toward the car proportional to speed:
  // dashes move +Z as the travelled distance grows (car faces -Z).
  const double dash_offset = std::fmod(s.odometer_km * 1000.0, 6.0);
  for (int i = -14; i <= 14; ++i) {
    float z = static_cast<float>(i * 6.0 + dash_offset);
    DrawCube({0, 0.02f, z}, 0.18f, 0.02f, 3.0f, {230, 230, 220, 255});
  }

  const Color kBody = {36, 96, 190, 255};
  const Color kGlass = {120, 190, 235, 190};

  if (g_models_loaded) {
    // GLB body: +90 deg yaw maps GLB front (+X) onto plant front (-Z).
    rlPushMatrix();
    rlRotatef(90.0f, 0.0f, 1.0f, 0.0f);
    DrawModel(g_body_model, {0, 0, 0}, 1.0f, WHITE);
    rlPopMatrix();

    // Wheels: front pair yaws with the actual steering angle; all spin.
    // Track: the GLB body is 1.8 m wide and the wheel 0.25 m, so wheel
    // centres at +-0.78 m put the tyre's outer face flush with the body
    // side (the primitive car's +-0.85 m would stick out of the arches).
    DrawWheelModel(s, -0.78f, -1.35f, true);
    DrawWheelModel(s, 0.78f, -1.35f, true);
    DrawWheelModel(s, -0.78f, 1.35f, false);
    DrawWheelModel(s, 0.78f, 1.35f, false);
  } else {
    // Body + cabin.
    DrawCube({0, 0.62f, 0}, 1.8f, 0.55f, 4.4f, kBody);
    DrawCube({0, 0.42f, -1.55f}, 1.7f, 0.25f, 1.2f, kBody);  // hood slope hint
    DrawCube({0, 1.12f, 0.25f}, 1.6f, 0.5f, 2.0f, kGlass);   // cabin
    DrawCube({0, 1.40f, 0.25f}, 1.65f, 0.07f, 2.05f, kBody);  // roof

    // Wheels: front pair yaws with the actual steering angle; all spin.
    DrawWheel(s, -0.85f, -1.35f, true);
    DrawWheel(s, 0.85f, -1.35f, true);
    DrawWheel(s, -0.85f, 1.35f, false);
    DrawWheel(s, 0.85f, 1.35f, false);
  }

  // Headlights: emissive front lamp boxes; HighBeam adds light cones.
  const bool lights_on = s.headlight != "Off";
  const Color head_color =
      s.headlight == "HighBeam" ? YELLOW : (lights_on ? Color{255, 240, 180, 255} : DARKGRAY);
  DrawCube({-0.6f, 0.68f, -2.21f}, 0.42f, 0.16f, 0.05f, head_color);
  DrawCube({0.6f, 0.68f, -2.21f}, 0.42f, 0.16f, 0.05f, head_color);
  if (s.headlight == "HighBeam") {
    const Color cone = {255, 244, 170, 46};
    DrawCylinderEx({-0.6f, 0.68f, -2.25f}, {-0.9f, 0.35f, -9.0f}, 0.12f, 1.5f, 16, cone);
    DrawCylinderEx({0.6f, 0.68f, -2.25f}, {0.9f, 0.35f, -9.0f}, 0.12f, 1.5f, 16, cone);
  }

  // Taillights: red when on.
  const Color tail_color = s.taillight ? RED : Color{90, 25, 25, 255};
  DrawCube({-0.6f, 0.68f, 2.21f}, 0.42f, 0.16f, 0.05f, tail_color);
  DrawCube({0.6f, 0.68f, 2.21f}, 0.42f, 0.16f, 0.05f, tail_color);

  // Indicators: amber boxes blinking at ~1.6 Hz while switched on.
  const bool blink_on = std::fmod(t, 1.0 / 1.6) < 0.5 / 1.6;
  const Color amber_on = {255, 170, 0, 255};
  const Color amber_off = {90, 65, 20, 255};
  DrawCube({-0.95f, 0.68f, -2.05f}, 0.06f, 0.14f, 0.3f,
           (s.indicator_left && blink_on) ? amber_on : amber_off);
  DrawCube({0.95f, 0.68f, -2.05f}, 0.06f, 0.14f, 0.3f,
           (s.indicator_right && blink_on) ? amber_on : amber_off);

  // Front-left door: hinge at its front edge (z = -1.15), swings outward.
  rlPushMatrix();
  rlTranslatef(-0.92f, 0.85f, -1.15f);
  rlRotatef(static_cast<float>(-70.0 * s.door_fraction), 0.0f, 1.0f, 0.0f);
  rlTranslatef(0.0f, 0.0f, 0.55f);  // door panel extends rearward from hinge
  DrawCube({0, 0, 0}, 0.06f, 0.55f, 1.1f, kBody);
  DrawCube({0, 0.18f, 0}, 0.065f, 0.2f, 0.9f, kGlass);
  rlPopMatrix();

  // Trunk lid: hinge at its front edge (z = 1.25), rear edge lifts. Closed,
  // it rests on the rear deck (deck top y = 0.90, lid 0.07 thick).
  rlPushMatrix();
  rlTranslatef(0.0f, 0.94f, 1.25f);
  rlRotatef(static_cast<float>(-55.0 * s.trunk_fraction), 1.0f, 0.0f, 0.0f);
  rlTranslatef(0.0f, 0.0f, 0.45f);
  DrawCube({0, 0, 0}, 1.5f, 0.07f, 0.9f, kBody);
  rlPopMatrix();

  // Wiper: thin box on the windshield, sweeping while the mode is not Off.
  if (s.wiper != "Off") {
    const double freq = s.wiper == "High" ? 3.6 : (s.wiper == "Low" ? 2.2 : 1.1);
    const float sweep = static_cast<float>(std::sin(t * freq) * 42.0);
    rlPushMatrix();
    rlTranslatef(0.35f, 1.02f, -0.78f);       // pivot at windshield base
    rlRotatef(-28.0f, 1.0f, 0.0f, 0.0f);      // lie on the windshield slope
    rlRotatef(sweep, 0.0f, 0.0f, 1.0f);       // sweep in the windshield plane
    rlTranslatef(0.0f, 0.32f, 0.0f);
    DrawCube({0, 0, 0}, 0.045f, 0.64f, 0.03f, BLACK);
    rlPopMatrix();
  }

  EndMode3D();

  // HUD overlay.
  DrawText(TextFormat("%.0f km/h", s.SpeedKmh()), 24, 20, 42, RAYWHITE);
  DrawText(TextFormat("Gear: %s%s   EPB: %s", s.gear.c_str(),
                      s.gear_pending.empty() ? "" : " (changing...)",
                      s.epb_drive ? "ENGAGED" : "released"),
           24, 72, 22, RAYWHITE);
  DrawText(TextFormat("Steering: %.1f deg   Throttle: %.0f %%", s.steering, s.throttle_drive),
           24, 102, 22, RAYWHITE);
  DrawText(TextFormat("Fuel: %.1f %%   Odometer: %.2f km   Cabin: %.1f C   RPM: %.0f",
                      s.fuel_level, s.odometer_km, s.cabin_temperature, s.EngineRpm()),
           24, 132, 20, LIGHTGRAY);
  EndDrawing();
}

}  // namespace

int main(int argc, char** argv) {
  int port = 9600;
  int dump_seconds = 0;
  std::string screenshot_path;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
      port = std::atoi(argv[++i]);
    } else if (std::strcmp(argv[i], "--dump-state") == 0 && i + 1 < argc) {
      dump_seconds = std::atoi(argv[++i]);
    } else if (std::strcmp(argv[i], "--camera-azimuth") == 0 && i + 1 < argc) {
      g_camera_fixed = true;
      g_camera_azimuth_deg = std::atof(argv[++i]);
    } else if (std::strcmp(argv[i], "--camera-distance") == 0 && i + 1 < argc) {
      g_camera_distance = std::atof(argv[++i]);
    } else if (std::strcmp(argv[i], "--camera-height") == 0 && i + 1 < argc) {
      g_camera_height = std::atof(argv[++i]);
    } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
      // Render a few frames, write a PNG of the window, exit (docs / CI).
      screenshot_path = argv[++i];
    } else {
      std::fprintf(stderr,
                   "usage: vehicle-plant [--port N] [--dump-state SECONDS]\n"
                   "         [--camera-azimuth DEG] [--camera-distance M] [--camera-height M]\n"
                   "         [--screenshot FILE.png]\n");
      return 2;
    }
  }

  Plant plant;
  // Detached: both loops run for the process lifetime (they block in
  // sleep/accept, so they are never joined; the process exits directly).
  std::thread([&plant] { PhysicsLoop(plant); }).detach();
  std::thread([port, &plant] { ServerLoop(port, plant); }).detach();

  if (dump_seconds > 0) {
    // Headless: server + physics only, one JSON-ish line per second.
    for (int sec = 0; sec < dump_seconds; ++sec) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      State s = plant.Snapshot();
      std::printf(
          "{\"speed_kmh\": %.2f, \"gear\": \"%s\", \"epb\": %s, \"steering\": %.2f, "
          "\"throttle\": %.2f, \"fuel\": %.3f, \"odometer\": %.4f}\n",
          s.SpeedKmh(), s.gear.c_str(), s.epb_drive ? "true" : "false", s.steering,
          s.throttle_drive, s.fuel_level, s.odometer_km);
      std::fflush(stdout);
    }
    g_running.store(false);
    return 0;
  }

  InitWindow(1280, 720, "vehicle-plant");
  SetTargetFPS(60);
  LoadCarModels();
  int frames = 0;
  while (!WindowShouldClose()) {
    Render(plant.Snapshot());
    if (!screenshot_path.empty() && ++frames == 30) {
      Image shot = LoadImageFromScreen();
      const bool ok = ExportImage(shot, screenshot_path.c_str());
      UnloadImage(shot);
      std::fprintf(stderr, "vehicle-plant: screenshot %s %s\n", screenshot_path.c_str(),
                   ok ? "written" : "FAILED");
      break;
    }
  }
  if (g_models_loaded) {
    UnloadModel(g_body_model);  // also releases the shader shared via materials
    UnloadModel(g_wheel_model);
  }
  CloseWindow();
  g_running.store(false);
  // Physics/server threads are blocked in sleep/accept; exit directly rather
  // than joining them.
  std::_Exit(0);
}
