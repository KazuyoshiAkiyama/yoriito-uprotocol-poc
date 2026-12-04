// net-bench: measurements THROUGH the communication path (uP-L2 + codec +
// L1 + Routers), as opposed to codec-bench, which measures the codec alone.
//
//   net-bench server --config <node.conf>
//       Echo node. Answers GetCurrent / SubscribeCurrent RPCs, and on a
//       SetTarget of "bench.pub" = "<count>,<pad>,<rate>" publishes <count>
//       NotifyCurrent messages on "bench.stream" (<rate> msgs/s, 0 = as fast
//       as possible), each stamped with the send time (CLOCK_MONOTONIC ns).
//
//   net-bench client --config <node.conf> --sink <server node> --label <text>
//       [--rpc N] [--pads a,b,c] [--pub N --rate R] [--flood N] [--flood-pad P]
//       Measures, in this order: link-up time, RPC round-trip latency per
//       payload padding, paced pub/sub latency, unthrottled pub/sub
//       throughput. One JSON object per line on stdout.
//
//   net-bench signal --config configs/hpc-app.conf [--n N] --label <text>
//       Cross-check through the real Signal API against the real demo stack
//       (SignalClient::GetCurrent / SetTarget against real Zone ECUs).
//
// Both ends run on one machine, so the monotonic clock is shared and one-way
// latencies need no clock synchronisation.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "signal_api/client.hpp"
#include "signal_codec/codec.hpp"
#include "transport_uprotocol/node_transport.hpp"

namespace tp = transport_port;
using signal_api::SignalValue;

namespace {

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct Stats {
  size_t n = 0;
  double min = 0, p50 = 0, p90 = 0, p99 = 0, p999 = 0, max = 0, mean = 0;
};

Stats Summarize(std::vector<int64_t>& ns) {
  Stats s;
  s.n = ns.size();
  if (ns.empty()) return s;
  std::sort(ns.begin(), ns.end());
  auto at = [&](double q) { return ns[std::min(ns.size() - 1, size_t(q * ns.size()))] / 1000.0; };
  s.min = ns.front() / 1000.0;
  s.p50 = at(0.50);
  s.p90 = at(0.90);
  s.p99 = at(0.99);
  s.p999 = at(0.999);
  s.max = ns.back() / 1000.0;
  double sum = 0;
  for (int64_t v : ns) sum += v;
  s.mean = sum / ns.size() / 1000.0;
  return s;
}

void PrintStats(const Stats& s) {
  std::printf("\"n\":%zu,\"min_us\":%.1f,\"p50_us\":%.1f,\"p90_us\":%.1f,\"p99_us\":%.1f,"
              "\"p999_us\":%.1f,\"max_us\":%.1f,\"mean_us\":%.1f",
              s.n, s.min, s.p50, s.p90, s.p99, s.p999, s.max, s.mean);
}

std::string Arg(int argc, char** argv, const char* name, const char* def) {
  for (int k = 2; k + 1 < argc; ++k)
    if (!std::strcmp(argv[k], name)) return argv[k + 1];
  return def;
}

bool LoadConfig(const std::string& path, transport_uprotocol::NodeConfig& cfg) {
  std::string err;
  if (!transport_uprotocol::LoadNodeConfig(path, cfg, err)) {
    std::fprintf(stderr, "config error: %s\n", err.c_str());
    return false;
  }
  return true;
}

// ----------------------------------------------------------------- server
int RunServer(int argc, char** argv) {
  transport_uprotocol::NodeConfig cfg;
  if (!LoadConfig(Arg(argc, argv, "--config", ""), cfg)) return 2;
  transport_uprotocol::NodeTransport transport(cfg);
  std::atomic<bool> publishing{false};
  transport.SetHandler([&](const tp::WireMessage& req) {
    if (req.type != tp::MsgType::RpcRequest) return;
    tp::WireMessage resp;
    resp.type = tp::MsgType::RpcResponse;
    resp.method = req.method;
    resp.source = cfg.node_name;
    resp.sink = req.source;
    resp.correlation_id = req.correlation_id;
    resp.signal_path = req.signal_path;
    resp.accepted = true;
    resp.result_code = signal_api::ResultCode::Accepted;
    resp.availability = signal_api::Availability::Available;
    resp.quality = signal_api::Quality::Good;
    resp.has_value = true;
    resp.value = SignalValue::Double(42.5);
    resp.sequence = req.correlation_id;
    resp.timestamp_ms = tp::NowMs();
    resp.reason = req.reason;  // echo the padding: request and response are the same size
    if (req.method == tp::Method::SetTarget && req.signal_path == "bench.pub") {
      long count = 0, pad = 0, rate = 0;
      std::sscanf(req.value.s.c_str(), "%ld,%ld,%ld", &count, &pad, &rate);
      resp.reason.clear();
      transport.Send(resp);
      if (publishing.exchange(true)) return;
      std::thread([&transport, &cfg, &publishing, count, pad, rate] {
        tp::WireMessage m;
        m.type = tp::MsgType::Publish;
        m.method = tp::Method::NotifyCurrent;
        m.source = cfg.node_name;
        m.signal_path = "bench.stream";
        m.has_value = true;
        m.value = SignalValue::Double(1.0);
        m.availability = signal_api::Availability::Available;
        m.quality = signal_api::Quality::Good;
        m.reason.assign(static_cast<size_t>(pad), 'x');
        const int64_t start = NowNs();
        const int64_t period = rate > 0 ? 1000000000LL / rate : 0;
        for (long k = 0; k < count; ++k) {
          if (period) {
            const int64_t due = start + k * period;
            while (NowNs() < due) std::this_thread::sleep_for(std::chrono::microseconds(50));
          }
          m.sequence = static_cast<uint64_t>(k + 1);
          m.timestamp_ms = NowNs();  // int64 field carries the send time in ns
          transport.Send(m);
        }
        publishing.store(false);
      }).detach();
      return;
    }
    transport.Send(resp);
  });
  if (!transport.Open()) return 1;
  std::printf("%s up\n", cfg.node_name.c_str());
  std::fflush(stdout);
  for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
}

// ----------------------------------------------------------------- client
struct Client {
  transport_uprotocol::NodeTransport* transport = nullptr;
  std::string me, sink;
  std::mutex mu;
  std::condition_variable cv;
  uint64_t want = 0;
  bool got = false;
  // pub/sub collection
  std::vector<int64_t> lat;
  std::atomic<long> received{0};
  std::atomic<long> out_of_order{0};
  std::atomic<int64_t> first_ns{0}, last_ns{0};
  uint64_t last_seq = 0;
  bool collect_latency = true;
  uint64_t corr = 1;

  void OnMessage(const tp::WireMessage& m) {
    if (m.type == tp::MsgType::RpcResponse) {
      std::lock_guard<std::mutex> lk(mu);
      if (m.correlation_id == want) {
        got = true;
        cv.notify_one();
      }
      return;
    }
    if (m.type == tp::MsgType::Publish && m.signal_path == "bench.stream") {
      const int64_t now = NowNs();
      if (received.fetch_add(1) == 0) first_ns.store(now);
      last_ns.store(now);
      if (m.sequence < last_seq) out_of_order.fetch_add(1);
      last_seq = m.sequence;
      if (collect_latency) lat.push_back(now - m.timestamp_ms);
    }
  }

  bool Rpc(tp::Method method, const std::string& path, const SignalValue* value,
           const std::string& pad, int timeout_ms = 3000) {
    tp::WireMessage req;
    req.type = tp::MsgType::RpcRequest;
    req.method = method;
    req.source = me;
    req.sink = sink;
    req.signal_path = path;
    req.reason = pad;
    if (value) {
      req.has_value = true;
      req.value = *value;
    }
    std::unique_lock<std::mutex> lk(mu);
    req.correlation_id = want = corr++;
    got = false;
    lk.unlock();
    if (!transport->Send(req)) return false;
    lk.lock();
    return cv.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] { return got; });
  }
};

int RunClient(int argc, char** argv) {
  transport_uprotocol::NodeConfig cfg;
  if (!LoadConfig(Arg(argc, argv, "--config", ""), cfg)) return 2;
  const std::string label = Arg(argc, argv, "--label", "");
  const int rpc_n = std::atoi(Arg(argc, argv, "--rpc", "0").c_str());
  const long pub_n = std::atol(Arg(argc, argv, "--pub", "0").c_str());
  const long pub_rate = std::atol(Arg(argc, argv, "--rate", "1000").c_str());
  const long flood_n = std::atol(Arg(argc, argv, "--flood", "0").c_str());
  const long flood_pad = std::atol(Arg(argc, argv, "--flood-pad", "0").c_str());
  std::vector<long> pads;
  {
    std::string p = Arg(argc, argv, "--pads", "0");
    size_t pos = 0;
    while (pos <= p.size()) {
      size_t c = p.find(',', pos);
      if (c == std::string::npos) c = p.size();
      pads.push_back(std::atol(p.substr(pos, c - pos).c_str()));
      pos = c + 1;
    }
  }
  const std::string l1 = cfg.links.empty() ? "?" : cfg.links[0].l1;
  auto codec = signal_codec::MakeCodec(cfg.codec);
  char head[256];
  std::snprintf(head, sizeof(head), "\"label\":\"%s\",\"l1\":\"%s\",\"codec\":\"%s\"", label.c_str(),
                l1.c_str(), cfg.codec.c_str());

  const int64_t t0 = NowNs();
  transport_uprotocol::NodeTransport transport(cfg);
  Client c;
  c.transport = &transport;
  c.me = cfg.node_name;
  c.sink = Arg(argc, argv, "--sink", "bench-server");
  transport.SetHandler([&c](const tp::WireMessage& m) { c.OnMessage(m); });
  if (!transport.Open() || !transport.WaitReady(20000)) {
    std::fprintf(stderr, "link did not come up\n");
    return 1;
  }
  const double link_up_ms = (NowNs() - t0) / 1e6;
  // End-to-end readiness: first successful RPC (every hop handshaken).
  bool ready = false;
  for (int k = 0; k < 100 && !ready; ++k) ready = c.Rpc(tp::Method::GetCurrent, "bench.ping", nullptr, "", 200);
  if (!ready) {
    std::fprintf(stderr, "server did not answer\n");
    return 1;
  }
  std::printf("{\"test\":\"startup\",%s,\"link_up_ms\":%.1f,\"first_rpc_ms\":%.1f}\n", head,
              link_up_ms, (NowNs() - t0) / 1e6);

  // --- RPC round trip, sequential, one outstanding request at a time ---
  for (long pad : pads) {
    if (rpc_n <= 0) break;
    const std::string padding(static_cast<size_t>(pad), 'x');
    tp::WireMessage probe;
    probe.type = tp::MsgType::RpcRequest;
    probe.method = tp::Method::GetCurrent;
    probe.source = c.me;
    probe.sink = c.sink;
    probe.correlation_id = 123456;
    probe.signal_path = "Vehicle.Chassis.SteeringWheel.Angle";
    probe.reason = padding;
    std::vector<uint8_t> enc;
    codec->Encode(probe, enc);
    int warm_fail = 0;
    for (int k = 0; k < std::max(200, rpc_n / 10) && warm_fail < 3; ++k)
      if (!c.Rpc(tp::Method::GetCurrent, "Vehicle.Chassis.SteeringWheel.Angle", nullptr, padding, 1000))
        ++warm_fail;
    if (warm_fail >= 3) {  // this size does not get through at all: report, do not wait it out
      std::printf("{\"test\":\"rpc\",%s,\"pad\":%ld,\"request_bytes\":%zu,\"failed\":%d,\"n\":0}\n",
                  head, pad, enc.size(), rpc_n);
      std::fflush(stdout);
      continue;
    }
    std::vector<int64_t> ns;
    ns.reserve(rpc_n);
    int failed = 0;
    const int64_t begin = NowNs();
    for (int k = 0; k < rpc_n; ++k) {
      const int64_t a = NowNs();
      if (c.Rpc(tp::Method::GetCurrent, "Vehicle.Chassis.SteeringWheel.Angle", nullptr, padding))
        ns.push_back(NowNs() - a);
      else
        ++failed;
    }
    const double secs = (NowNs() - begin) / 1e9;
    Stats s = Summarize(ns);
    std::printf("{\"test\":\"rpc\",%s,\"pad\":%ld,\"request_bytes\":%zu,\"failed\":%d,\"rps\":%.0f,", head,
                pad, enc.size(), failed, s.n / secs);
    PrintStats(s);
    std::printf("}\n");
    std::fflush(stdout);
  }

  auto run_pub = [&](const char* test, long count, long pad, long rate) {
    c.lat.clear();
    c.lat.reserve(static_cast<size_t>(count));
    c.received.store(0);
    c.out_of_order.store(0);
    c.last_seq = 0;
    if (!c.Rpc(tp::Method::SubscribeCurrent, "bench.stream", nullptr, "")) return;
    char spec[96];
    std::snprintf(spec, sizeof(spec), "%ld,%ld,%ld", count, pad, rate);
    SignalValue v = SignalValue::Text(spec);
    if (!c.Rpc(tp::Method::SetTarget, "bench.pub", &v, "")) return;
    // Wait until everything arrived, or nothing new for 1.5 s.
    long seen = -1;
    int idle = 0;
    while (c.received.load() < count && idle < 15) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      const long now = c.received.load();
      idle = now == seen ? idle + 1 : 0;
      seen = now;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // let the publisher finish
    const long got = c.received.load();
    const double span = (c.last_ns.load() - c.first_ns.load()) / 1e9;
    tp::WireMessage probe;
    probe.type = tp::MsgType::Publish;
    probe.method = tp::Method::NotifyCurrent;
    probe.source = c.sink;
    probe.signal_path = "bench.stream";
    probe.has_value = true;
    probe.value = SignalValue::Double(1.0);
    probe.sequence = 100000;
    probe.timestamp_ms = NowNs();
    probe.reason.assign(static_cast<size_t>(pad), 'x');
    std::vector<uint8_t> enc;
    codec->Encode(probe, enc);
    Stats s = Summarize(c.lat);
    std::printf("{\"test\":\"%s\",%s,\"pad\":%ld,\"message_bytes\":%zu,\"rate\":%ld,\"sent\":%ld,"
                "\"received\":%ld,\"lost\":%ld,\"out_of_order\":%ld,\"recv_msgs_per_s\":%.0f,",
                test, head, pad, enc.size(), rate, count, got, count - got, c.out_of_order.load(),
                got > 1 && span > 0 ? (got - 1) / span : 0.0);
    PrintStats(s);
    std::printf("}\n");
    std::fflush(stdout);
  };
  if (pub_n > 0) run_pub("pub_paced", pub_n, 0, pub_rate);
  if (flood_n > 0) run_pub("pub_flood", flood_n, flood_pad, 0);
  return 0;
}

// ------------------------------------------------- real stack, Signal API
int RunSignal(int argc, char** argv) {
  transport_uprotocol::NodeConfig cfg;
  if (!LoadConfig(Arg(argc, argv, "--config", "configs/hpc-app.conf"), cfg)) return 2;
  const std::string label = Arg(argc, argv, "--label", "");
  const int n = std::atoi(Arg(argc, argv, "--n", "2000").c_str());
  transport_uprotocol::NodeTransport transport(cfg);
  if (!transport.Open()) return 1;
  signal_api::SignalClient client(&transport);
  if (!client.WaitReady(20000)) return 1;
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  const std::string l1 = cfg.links.empty() ? "?" : cfg.links[0].l1;
  struct Case {
    const char* op;
    const char* path;
    const char* owner;
    int routers;
  } cases[] = {
      {"GetCurrent", "Vehicle.TraveledDistance", "central-ecu", 1},
      {"GetCurrent", "Vehicle.Speed", "chassis-ecu", 2},
      {"GetCurrent", "Vehicle.Powertrain.FuelSystem.Level", "rear-ecu", 2},
      {"SetTarget", "Vehicle.Cabin.HVAC.FanSpeed", "central-ecu", 1},
      {"SetTarget", "Vehicle.Body.Lights.Taillights", "rear-ecu", 2},
  };
  for (const Case& cs : cases) {
    const bool set = !std::strcmp(cs.op, "SetTarget");
    std::vector<int64_t> ns;
    int failed = 0;
    for (int k = -200; k < n; ++k) {
      const int64_t a = NowNs();
      bool ok;
      if (set) {
        SignalValue v = !std::strcmp(cs.path, "Vehicle.Cabin.HVAC.FanSpeed")
                            ? SignalValue::Int(k & 1 ? 3 : 4)
                            : SignalValue::Bool(k & 1);
        ok = client.SetTarget(cs.path, v).accepted;
      } else {
        signal_api::SignalUpdate u;
        ok = client.GetCurrent(cs.path, u);
      }
      if (k < 0) continue;  // warm-up
      if (ok) ns.push_back(NowNs() - a);
      else ++failed;
    }
    Stats s = Summarize(ns);
    std::printf("{\"test\":\"signal_api\",\"label\":\"%s\",\"l1\":\"%s\",\"codec\":\"%s\",\"op\":\"%s\","
                "\"path\":\"%s\",\"owner\":\"%s\",\"routers\":%d,\"failed\":%d,",
                label.c_str(), l1.c_str(), cfg.codec.c_str(), cs.op, cs.path, cs.owner, cs.routers,
                failed);
    PrintStats(s);
    std::printf("}\n");
    std::fflush(stdout);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && !std::strcmp(argv[1], "server")) return RunServer(argc, argv);
  if (argc >= 2 && !std::strcmp(argv[1], "client")) return RunClient(argc, argv);
  if (argc >= 2 && !std::strcmp(argv[1], "signal")) return RunSignal(argc, argv);
  std::fprintf(stderr, "usage: net-bench server|client|signal ... (see the header of net_bench.cpp)\n");
  return 2;
}
