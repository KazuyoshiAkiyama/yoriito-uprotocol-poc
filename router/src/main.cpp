// Distributed Router process: routes uProtocol messages per its config.
//   router --config configs/central-router.conf
#include <csignal>
#include <cstdio>
#include <cstring>

#include "transport_uprotocol/node_transport.hpp"

static transport_uprotocol::Router* g_router = nullptr;
static void OnSig(int) {
  if (g_router) g_router->Stop();
}

int main(int argc, char** argv) {
  std::string config_path;
  for (int k = 1; k + 1 < argc; k += 2)
    if (!std::strcmp(argv[k], "--config")) config_path = argv[k + 1];
  if (config_path.empty()) {
    std::fprintf(stderr, "usage: router --config <node.conf>\n");
    return 2;
  }
  transport_uprotocol::NodeConfig cfg;
  std::string err;
  if (!transport_uprotocol::LoadNodeConfig(config_path, cfg, err)) {
    std::fprintf(stderr, "config error: %s\n", err.c_str());
    return 2;
  }
  transport_uprotocol::Router router(cfg);
  g_router = &router;
  std::signal(SIGINT, OnSig);
  std::signal(SIGTERM, OnSig);
  if (!router.Open()) {
    std::fprintf(stderr, "%s: failed to open links\n", cfg.node_name.c_str());
    return 1;
  }
  std::printf("%s up\n", cfg.node_name.c_str());
  std::fflush(stdout);
  router.Run();
  return 0;
}
