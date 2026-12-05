// Load test for the "powertrain-route RPC timeout under load" weakness.
// A Signal API client (the hpc-app node) fires RPCs from several threads at
// once through central-router -> powertrain-router -> powertrain-ecu, while
// the SetTargets among them make the owner publish Current notifications
// back along the same route (throttle request and engine speed change with
// every accepted throttle value; the gear stays P, so the vehicle stands).
// RPCs to the chassis and rear routes are mixed in as a comparison.
//
// Every RPC uses the Signal API's default timeout (3000 ms). The test fails
// if a single RPC gets no response, on any route. Once kGiveUpAfter RPCs have
// timed out the workers stop early: the run has failed by then, and a dead
// route would otherwise cost 3 s per remaining RPC.
//
//   rpc-stress --config configs/hpc-app.conf --threads 8 --rpcs 500
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "signal_api/client.hpp"
#include "transport_uprotocol/node_transport.hpp"

using namespace signal_api;

namespace {
const char* const kThrottle = "Vehicle.Powertrain.Throttle.Request";
const char* const kGear = "Vehicle.Powertrain.Transmission.SelectedGear";
const char* const kRpm = "Vehicle.Powertrain.Engine.Speed";
const char* const kRunning = "Vehicle.Powertrain.Engine.IsRunning";
constexpr int kGiveUpAfter = 32;
std::atomic<int> g_timeouts{0};

struct RouteStats {
  const char* name;
  std::mutex mu;
  std::vector<double> latency_ms;  // answered RPCs
  int timeouts = 0;
  int wrong = 0;  // answered, but not with the expected result

  void Add(double ms, bool answered, bool expected) {
    std::lock_guard<std::mutex> lk(mu);
    if (!answered) {
      ++timeouts;
      g_timeouts.fetch_add(1);
      return;
    }
    latency_ms.push_back(ms);
    if (!expected) ++wrong;
  }
};

double MsSince(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
}  // namespace

int main(int argc, char** argv) {
  std::string config_path = "configs/hpc-app.conf";
  int threads = 8, rpcs = 500;
  for (int k = 1; k + 1 < argc; k += 2) {
    if (!std::strcmp(argv[k], "--config")) config_path = argv[k + 1];
    else if (!std::strcmp(argv[k], "--threads")) threads = std::atoi(argv[k + 1]);
    else if (!std::strcmp(argv[k], "--rpcs")) rpcs = std::atoi(argv[k + 1]);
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
    return 2;
  }
  SignalClient client(&transport);
  if (!client.WaitReady(15000)) {
    std::fprintf(stderr, "transport link did not come up\n");
    return 2;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));

  // The load must not move the vehicle: it only makes sense on a parked one.
  SignalUpdate u;
  if (!client.GetCurrent(kGear, u) || !u.has_value || u.value.s != "P") {
    std::fprintf(stderr, "precondition failed: gear is not P (or powertrain-ecu does not answer)\n");
    return 2;
  }
  if (!client.SetTarget(kThrottle, SignalValue::Double(0.0)).accepted) {
    std::fprintf(stderr, "precondition failed: initial throttle SetTarget not accepted\n");
    return 2;
  }

  std::atomic<long> notifications{0};
  auto count_cb = [&notifications](const SignalUpdate&) { notifications.fetch_add(1); };
  std::vector<uint64_t> subs;
  for (const char* path : {kThrottle, kGear, kRpm, kRunning}) {
    const uint64_t h = client.SubscribeCurrent(path, count_cb);
    if (h == 0) {
      std::fprintf(stderr, "SubscribeCurrent %s failed\n", path);
      return 2;
    }
    subs.push_back(h);
  }

  RouteStats powertrain{"powertrain"}, chassis{"chassis"}, rear{"rear"};
  const auto t_start = std::chrono::steady_clock::now();
  std::vector<std::thread> workers;
  for (int t = 0; t < threads; ++t) {
    workers.emplace_back([&, t] {
      for (int i = 0; i < rpcs && g_timeouts.load() < kGiveUpAfter; ++i) {
        SignalUpdate out;
        const auto t0 = std::chrono::steady_clock::now();
        switch ((t + i) % 6) {
          case 0: {
            SetTargetResult r = client.SetTarget(kThrottle, SignalValue::Double(1.0 + (t * 7 + i) % 90));
            powertrain.Add(MsSince(t0), r.code != ResultCode::Timeout, r.accepted);
            break;
          }
          case 1: {
            bool ok = client.GetCurrent(kRpm, out);
            powertrain.Add(MsSince(t0), ok, out.has_value);
            break;
          }
          case 2: {
            bool ok = client.GetTarget(kThrottle, out);
            powertrain.Add(MsSince(t0), ok, out.has_target);
            break;
          }
          case 3: {
            bool ok = client.GetCurrent(kGear, out);
            powertrain.Add(MsSince(t0), ok, out.has_value && out.value.s == "P");
            break;
          }
          case 4: {
            bool ok = client.GetCurrent("Vehicle.Speed", out);
            chassis.Add(MsSince(t0), ok, out.has_value && out.value.d == 0.0);
            break;
          }
          default: {
            bool ok = client.GetCurrent("Vehicle.Powertrain.FuelSystem.Level", out);
            rear.Add(MsSince(t0), ok, out.has_value);
            break;
          }
        }
      }
    });
  }
  for (auto& w : workers) w.join();
  const double wall_s = MsSince(t_start) / 1000.0;

  client.SetTarget(kThrottle, SignalValue::Double(0.0));
  for (uint64_t h : subs) client.Unsubscribe(h);

  int timeouts = 0, wrong = 0;
  size_t answered = 0;
  for (RouteStats* s : {&powertrain, &chassis, &rear}) {
    std::sort(s->latency_ms.begin(), s->latency_ms.end());
    const size_t n = s->latency_ms.size();
    std::printf("route %-10s answered=%zu timeouts=%d wrong=%d p50=%.2fms p99=%.2fms max=%.2fms\n",
                s->name, n, s->timeouts, s->wrong, n ? s->latency_ms[n / 2] : 0.0,
                n ? s->latency_ms[std::min(n - 1, n * 99 / 100)] : 0.0, n ? s->latency_ms[n - 1] : 0.0);
    timeouts += s->timeouts;
    wrong += s->wrong;
    answered += n;
  }
  std::printf("stress: threads=%d rpcs_per_thread=%d answered=%zu timeouts=%d wrong=%d "
              "notifications=%ld wall=%.1fs rate=%.0f rpc/s\n",
              threads, rpcs, answered, timeouts, wrong, notifications.load(), wall_s,
              wall_s > 0 ? (answered + timeouts) / wall_s : 0.0);
  const bool ok = timeouts == 0 && wrong == 0;
  std::printf("STRESS %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
