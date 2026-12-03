// Zone ECU process: one binary, parameterized by node config + zone name.
//   zone-ecu --config configs/front-ecu.conf --zone front --plant 127.0.0.1:9600
#include <csignal>
#include <cstdio>
#include <cstring>

#include "pal/pal.hpp"
#include "transport_uprotocol/node_transport.hpp"
#include "zone_ecu/provider.hpp"

static std::atomic<bool> g_stop{false};
static void OnSig(int) { g_stop.store(true); }

int main(int argc, char** argv) {
  std::string config_path, zone, plant_ep = "127.0.0.1:9600";
  for (int k = 1; k + 1 < argc; k += 2) {
    if (!std::strcmp(argv[k], "--config")) config_path = argv[k + 1];
    else if (!std::strcmp(argv[k], "--zone")) zone = argv[k + 1];
    else if (!std::strcmp(argv[k], "--plant")) plant_ep = argv[k + 1];
  }
  if (config_path.empty() || zone.empty()) {
    std::fprintf(stderr, "usage: zone-ecu --config <node.conf> --zone <zone> [--plant host:port]\n");
    return 2;
  }
  transport_uprotocol::NodeConfig cfg;
  std::string err;
  if (!transport_uprotocol::LoadNodeConfig(config_path, cfg, err)) {
    std::fprintf(stderr, "config error: %s\n", err.c_str());
    return 2;
  }
  std::string host = plant_ep.substr(0, plant_ep.find(':'));
  int port = std::stoi(plant_ep.substr(plant_ep.find(':') + 1));

  transport_uprotocol::NodeTransport transport(cfg);
  if (!transport.Open()) {
    std::fprintf(stderr, "%s: failed to open transport links\n", cfg.node_name.c_str());
    return 1;
  }
  pal::PlantPalClient pal_client(zone, host, port);
  pal_client.Start();
  zone_ecu::ZoneProvider provider(zone, &transport, &pal_client);
  provider.Start();
  std::signal(SIGINT, OnSig);
  std::signal(SIGTERM, OnSig);
  std::printf("%s (zone %s) up\n", cfg.node_name.c_str(), zone.c_str());
  std::fflush(stdout);
  while (!g_stop.load()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  provider.Stop();
  pal_client.Stop();
  return 0;
}
