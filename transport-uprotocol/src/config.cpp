#include "transport_uprotocol/config.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace transport_uprotocol {

static std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

// Endpoint port as text ("tcp/127.0.0.1:9501" -> "9501"); "" if absent.
static std::string EndpointPort(const LinkConfig& lc) {
  const std::string& ep = lc.listen.empty() ? lc.connect : lc.listen;
  const size_t colon = ep.rfind(':');
  return colon == std::string::npos ? std::string() : ep.substr(colon + 1);
}

// Apply the precedence documented in config.hpp to every link.
static void ResolveL1(NodeConfig& out) {
  std::string env_default;
  std::map<std::string, std::string> env_by_port;
  if (const char* e = std::getenv("POC_L1")) {
    std::istringstream ss(e);
    std::string item;
    while (std::getline(ss, item, ',')) {
      item = Trim(item);
      if (item.empty()) continue;
      const size_t eq = item.find('=');
      if (eq == std::string::npos) env_default = item;
      else env_by_port[Trim(item.substr(0, eq))] = Trim(item.substr(eq + 1));
    }
  }
  for (auto& lc : out.links) {
    auto it = env_by_port.find(EndpointPort(lc));
    if (it != env_by_port.end()) lc.l1 = it->second;
    else if (!env_default.empty()) lc.l1 = env_default;
    else if (lc.l1.empty()) lc.l1 = out.l1;
  }
}

bool LoadNodeConfig(const std::string& path, NodeConfig& out, std::string& error) {
  std::ifstream in(path);
  if (!in) {
    error = "cannot open config: " + path;
    return false;
  }
  std::string line;
  int lineno = 0;
  while (std::getline(in, line)) {
    ++lineno;
    std::string t = Trim(line);
    if (t.empty() || t[0] == '#') continue;
    std::istringstream ss(t);
    std::string kw;
    ss >> kw;
    if (kw == "node") {
      ss >> out.node_name;
    } else if (kw == "codec") {
      ss >> out.codec;
    } else if (kw == "l1") {
      ss >> out.l1;
    } else if (kw == "link") {
      LinkConfig lc;
      std::string mode, ep, opt;
      ss >> lc.name >> mode >> ep;
      if (ss >> opt) {
        if (opt != "l1" || !(ss >> lc.l1)) {
          error = "bad link option at line " + std::to_string(lineno);
          return false;
        }
      }
      if (mode == "connect") lc.connect = ep;
      else if (mode == "listen") lc.listen = ep;
      else { error = "bad link mode at line " + std::to_string(lineno); return false; }
      out.links.push_back(lc);
    } else if (kw == "route") {
      std::string auth, link;
      ss >> auth >> link;
      out.routes[auth] = link;
    } else {
      error = "unknown keyword '" + kw + "' at line " + std::to_string(lineno);
      return false;
    }
  }
  if (out.node_name.empty()) {
    error = "config has no node name";
    return false;
  }
  if (const char* c = std::getenv("POC_CODEC")) {
    if (c[0]) out.codec = c;
  }
  ResolveL1(out);
  return true;
}

}  // namespace transport_uprotocol
